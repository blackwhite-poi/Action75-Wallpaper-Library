#include "Action75Wallpaper12.h"
#include "Simulation.hpp"

#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace {

using Microsoft::WRL::ComPtr;
using namespace opalfluid;

constexpr DXGI_FORMAT kOutputFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr DXGI_FORMAT kHdrFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
constexpr DXGI_FORMAT kVelFormat = DXGI_FORMAT_R16G16_FLOAT;
constexpr DXGI_FORMAT kScalarFormat = DXGI_FORMAT_R16_FLOAT;

constexpr uint32_t kRootCbFrame = 0;   // b0: FrameCB
constexpr uint32_t kRootCbEvents = 1;  // b1: FluidEventsCB
constexpr uint32_t kRootConstPass = 2; // b2: 4x 32-bit constants
constexpr uint32_t kRootTableTex = 3;  // t0..t3: 4 SRV descriptor table

constexpr size_t kOffsetFrameCb = 0;
constexpr size_t kOffsetEventsCb = 256;
constexpr size_t kUploadBytes = 2048;

// RTV indices
enum RtvSlot : uint32_t {
    kRtvVelA = 0,
    kRtvVelB,
    kRtvCurl,
    kRtvDiv,
    kRtvPressA,
    kRtvPressB,
    kRtvDyeA,
    kRtvDyeB,
    kRtvFgHdr,
    kRtvHalfA,
    kRtvHalfB,
    kRtvQtrA,
    kRtvQtrB,
    kRtvCount
};

// Contiguous 4-SRV descriptor table slots (t0..t3) for each pass!
// Putting each pass's exact (t0, t1, t2, t3) bundle in contiguous slots keeps D3D12 super clean & bug-free!
enum SrvTable : uint32_t {
    kTblVelA_Only       = 0,  // t0=VelA
    kTblVelB_Only       = 4,  // t0=VelB
    kTblVelB_Curl       = 8,  // t0=VelB,   t1=Curl
    kTblPressA_Div      = 12, // t0=PressA, t1=Div
    kTblPressB_Div      = 16, // t0=PressB, t1=Div
    kTblVelA_PressA     = 20, // t0=VelA,   t1=PressA
    kTblVelA_PressB     = 24, // t0=VelA,   t1=PressB
    kTblDyeA_VelB       = 28, // t0=DyeA,   t1=VelB
    kTblDyeB_VelB       = 32, // t0=DyeB,   t1=VelB
    kTblFg_Only         = 36, // t0=FgHdr
    kTblHalfA_Only      = 40, // t0=HalfA
    kTblHalfB_Only      = 44, // t0=HalfB
    kTblQtrA_Only       = 48, // t0=QtrA
    kTblQtrB_Only       = 52, // t0=QtrB
    kTblComposite       = 56, // t0=FgHdr,  t1=HalfA, t2=QtrA
    kSrvTotalCount      = 60
};

void checkHr(HRESULT hr, const char* what) {
    if (FAILED(hr)) throw std::runtime_error(what);
}

std::vector<char> loadShader(const std::filesystem::path& packDir, const wchar_t* name) {
    std::ifstream f(packDir / L"shaders" / name, std::ios::binary | std::ios::ate);
    if (!f) throw std::runtime_error("Cannot open shader file");
    const auto sz = f.tellg();
    if (sz <= 0 || sz > 4 * 1024 * 1024) throw std::runtime_error("Invalid shader size");
    std::vector<char> bytes(static_cast<size_t>(sz));
    f.seekg(0);
    if (!f.read(bytes.data(), sz)) throw std::runtime_error("Cannot read shader file");
    return bytes;
}

class OpalFluidRenderer {
public:
    explicit OpalFluidRenderer(const A75Create12& init)
        : device_(init.device) {
        sim_.settings.parseJson(init.settings_json);
        const std::filesystem::path packDir(init.pack_dir);
        createRootSignature();
        createPipelines(packDir);
        createHeapsAndUploadBuffer();
        createFluidGridTargets();
        ensureOutputTargets(init.width, init.height);
    }

    ~OpalFluidRenderer() {
        if (uploadMapped_ && uploadBuffer_) {
            uploadBuffer_->Unmap(0, nullptr);
            uploadMapped_ = nullptr;
        }
    }

    int32_t hitTest(float x, float y, uint32_t /*w*/, uint32_t /*h*/) const {
        return sim_.hitTestCanvas(x, y) ? 1 : 0;
    }

    void onEvent(const A75Event& e) {
        switch (e.type) {
        case A75_KEY_DOWN:
            sim_.onKeyDown(e.code, e.x, e.y, e.seconds);
            break;
        case A75_KEY_UP:
            sim_.onKeyUp(e.code, e.seconds);
            break;
        case A75_POINTER_DOWN:
            sim_.onPointerDown(e.x, e.y);
            break;
        case A75_POINTER_MOVE:
            sim_.onPointerMove(e.x, e.y);
            break;
        case A75_POINTER_UP:
            sim_.onPointerUp();
            break;
        case A75_SETTINGS: {
            const int prevPal = sim_.settings.fluidPalette;
            sim_.settings.parseJson(e.settings_json);
            sim_.onSettingsUpdated(prevPal);
            break;
        }
        case A75_PAUSE:
            sim_.paused = true;
            sim_.resetInput();
            break;
        case A75_RESUME:
            sim_.paused = false;
            lastFrameSec_ = -1.0;
            break;
        case A75_INPUT_RESET:
            sim_.resetInput();
            break;
        default:
            break;
        }
    }

    int32_t render(const A75Frame12& frame) {
        ensureOutputTargets(frame.width, frame.height);

        float dt = 1.0f / 60.0f;
        if (lastFrameSec_ >= 0.0) {
            dt = static_cast<float>(std::clamp(frame.seconds - lastFrameSec_, 0.0, 0.04));
        }
        lastFrameSec_ = frame.seconds;

        const bool needSeed = !seeded_ || sim_.consumeReseedRequest();
        const bool stepFluid = !sim_.paused && (sim_.hasContinuousMotion() || needSeed);
        if (!sim_.paused) {
            sim_.step(dt);
        }

        FrameCB cb{};
        FluidEventsCB ev{};
        sim_.fillGpuData(cb, ev, frame.width, frame.height, needSeed);
        std::memcpy(uploadMapped_ + kOffsetFrameCb, &cb, sizeof(cb));
        std::memcpy(uploadMapped_ + kOffsetEventsCb, &ev, sizeof(ev));

        auto* cmd = frame.commands;
        ID3D12DescriptorHeap* heaps[] = {srvHeap_.Get()};
        cmd->SetDescriptorHeaps(1, heaps);
        cmd->SetGraphicsRootSignature(rootSignature_.Get());

        const D3D12_GPU_VIRTUAL_ADDRESS baseAddr = uploadBuffer_->GetGPUVirtualAddress();
        cmd->SetGraphicsRootConstantBufferView(kRootCbFrame, baseAddr + kOffsetFrameCb);
        cmd->SetGraphicsRootConstantBufferView(kRootCbEvents, baseAddr + kOffsetEventsCb);
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        // --------------------------------------------------------------------
        // INITIAL SEED (Frame 1 or Palette Change): Fill DyeA & Clear Vel/Press
        // --------------------------------------------------------------------
        if (needSeed) {
            const float zeros[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            transitionRes(cmd, velA_.Get(), velAState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            transitionRes(cmd, velB_.Get(), velBState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            transitionRes(cmd, pressA_.Get(), pressAState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            transitionRes(cmd, pressB_.Get(), pressBState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            cmd->ClearRenderTargetView(rtvHandle(kRtvVelA), zeros, 0, nullptr);
            cmd->ClearRenderTargetView(rtvHandle(kRtvVelB), zeros, 0, nullptr);
            cmd->ClearRenderTargetView(rtvHandle(kRtvPressA), zeros, 0, nullptr);
            cmd->ClearRenderTargetView(rtvHandle(kRtvPressB), zeros, 0, nullptr);
            transitionRes(cmd, velA_.Get(), velAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            transitionRes(cmd, velB_.Get(), velBState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            transitionRes(cmd, pressA_.Get(), pressAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            transitionRes(cmd, pressB_.Get(), pressBState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            transitionRes(cmd, dyeA_.Get(), dyeAState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvDyeA), kDyeWidth, kDyeHeight);
            cmd->SetPipelineState(psSeedDye_.Get());
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, dyeA_.Get(), dyeAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            dyeFrontIsA_ = true;
            seeded_ = true;
        }

        // --------------------------------------------------------------------
        // REAL-TIME GPU NAVIER-STOKES FLUID STEP (Skipped cleanly when paused/settled!)
        // --------------------------------------------------------------------
        if (stepFluid && cb.simParams.x > 1e-5f) {
            // 1. AdvectVel: VelA -> VelB
            transitionRes(cmd, velA_.Get(), velAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            transitionRes(cmd, velB_.Get(), velBState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvVelB), kVelWidth, kVelHeight);
            cmd->SetPipelineState(psAdvectVel_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kTblVelA_Only));
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, velB_.Get(), velBState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            // 2. Curl: VelB -> Curl
            transitionRes(cmd, curl_.Get(), curlState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvCurl), kVelWidth, kVelHeight);
            cmd->SetPipelineState(psCurl_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kTblVelB_Only));
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, curl_.Get(), curlState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            // 3. Vorticity Confinement: (VelB, Curl) -> VelA
            transitionRes(cmd, velA_.Get(), velAState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvVelA), kVelWidth, kVelHeight);
            cmd->SetPipelineState(psVorticity_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kTblVelB_Curl));
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, velA_.Get(), velAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            // 4. Divergence: VelA -> Div
            transitionRes(cmd, div_.Get(), divState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvDiv), kVelWidth, kVelHeight);
            cmd->SetPipelineState(psDivergence_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kTblVelA_Only));
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, div_.Get(), divState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            // 5. 14-Iteration Jacobi Pressure Solve: PressA <-> PressB (always ends cleanly in PressA!)
            cmd->SetPipelineState(psPressure_.Get());
            for (int iter = 0; iter < 14; ++iter) {
                const bool srcIsA = ((iter & 1) == 0);
                if (srcIsA) {
                    transitionRes(cmd, pressA_.Get(), pressAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                    transitionRes(cmd, pressB_.Get(), pressBState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
                    setTarget(cmd, rtvHandle(kRtvPressB), kVelWidth, kVelHeight);
                    cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kTblPressA_Div));
                    cmd->DrawInstanced(3, 1, 0, 0);
                    transitionRes(cmd, pressB_.Get(), pressBState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                } else {
                    transitionRes(cmd, pressB_.Get(), pressBState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                    transitionRes(cmd, pressA_.Get(), pressAState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
                    setTarget(cmd, rtvHandle(kRtvPressA), kVelWidth, kVelHeight);
                    cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kTblPressB_Div));
                    cmd->DrawInstanced(3, 1, 0, 0);
                    transitionRes(cmd, pressA_.Get(), pressAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                }
            }

            // 6. Pressure Gradient Subtraction: (VelA, PressA) -> VelB (incompressible velocity!)
            transitionRes(cmd, velB_.Get(), velBState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvVelB), kVelWidth, kVelHeight);
            cmd->SetPipelineState(psGradSub_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kTblVelA_PressA));
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, velB_.Get(), velBState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            // Copy incompressible VelB -> VelA for next frame via GPU resource copy (zero shader overhead!)
            transitionRes(cmd, velB_.Get(), velBState_, D3D12_RESOURCE_STATE_COPY_SOURCE);
            transitionRes(cmd, velA_.Get(), velAState_, D3D12_RESOURCE_STATE_COPY_DEST);
            cmd->CopyResource(velA_.Get(), velB_.Get());
            transitionRes(cmd, velB_.Get(), velBState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            transitionRes(cmd, velA_.Get(), velAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            // 7. 2nd-Order MacCormack Dye Advection + Self-Healing + Key Pigment Injection: DyeSrc -> DyeDst
            if (dyeFrontIsA_) {
                transitionRes(cmd, dyeA_.Get(), dyeAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                transitionRes(cmd, dyeB_.Get(), dyeBState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
                setTarget(cmd, rtvHandle(kRtvDyeB), kDyeWidth, kDyeHeight);
                cmd->SetPipelineState(psAdvectDye_.Get());
                cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kTblDyeA_VelB));
                cmd->DrawInstanced(3, 1, 0, 0);
                transitionRes(cmd, dyeB_.Get(), dyeBState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                dyeFrontIsA_ = false;
            } else {
                transitionRes(cmd, dyeB_.Get(), dyeBState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                transitionRes(cmd, dyeA_.Get(), dyeAState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
                setTarget(cmd, rtvHandle(kRtvDyeA), kDyeWidth, kDyeHeight);
                cmd->SetPipelineState(psAdvectDye_.Get());
                cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kTblDyeB_VelB));
                cmd->DrawInstanced(3, 1, 0, 0);
                transitionRes(cmd, dyeA_.Get(), dyeAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                dyeFrontIsA_ = true;
            }
        }

        // --------------------------------------------------------------------
        // PASS 8: Full-Res 1920x720 Gallery Liquid-Resin & Holographic Opal Shading
        // --------------------------------------------------------------------
        transitionRes(cmd, fgHdr_.Get(), fgState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
        setTarget(cmd, rtvHandle(kRtvFgHdr), width_, height_);
        cmd->SetPipelineState(psShadeFluid_.Get());
        cmd->SetGraphicsRootDescriptorTable(kRootTableTex,
                                            srvGpuHandle(dyeFrontIsA_ ? kTblDyeA_VelB : kTblDyeB_VelB));
        cmd->DrawInstanced(3, 1, 0, 0);
        transitionRes(cmd, fgHdr_.Get(), fgState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        // --------------------------------------------------------------------
        // PASS 9: Soft 2-Level Optical Bloom
        // --------------------------------------------------------------------
        const bool activeFg = (sim_.settings.fluidOpacity > 0.01f);
        if (activeFg) {
            transitionRes(cmd, bloomHalfA_.Get(), halfAState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvHalfA), halfW_, halfH_);
            cmd->SetPipelineState(psBloomDown_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kTblFg_Only));
            setPassConstants(cmd, 1.0f / static_cast<float>(width_), 1.0f / static_cast<float>(height_), 1.0f, 0.0f);
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, bloomHalfA_.Get(), halfAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            transitionRes(cmd, bloomHalfB_.Get(), halfBState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvHalfB), halfW_, halfH_);
            cmd->SetPipelineState(psBloomBlurH_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kTblHalfA_Only));
            setPassConstants(cmd, 1.0f / static_cast<float>(halfW_), 1.0f / static_cast<float>(halfH_), 1.0f, 0.0f);
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, bloomHalfB_.Get(), halfBState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            transitionRes(cmd, bloomHalfA_.Get(), halfAState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvHalfA), halfW_, halfH_);
            cmd->SetPipelineState(psBloomBlurV_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kTblHalfB_Only));
            setPassConstants(cmd, 1.0f / static_cast<float>(halfW_), 1.0f / static_cast<float>(halfH_), 0.0f, 1.0f);
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, bloomHalfA_.Get(), halfAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            transitionRes(cmd, bloomQtrA_.Get(), qtrAState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvQtrA), qtrW_, qtrH_);
            cmd->SetPipelineState(psBloomDown_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kTblHalfA_Only));
            setPassConstants(cmd, 1.0f / static_cast<float>(halfW_), 1.0f / static_cast<float>(halfH_), 0.0f, 0.0f);
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, bloomQtrA_.Get(), qtrAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            transitionRes(cmd, bloomQtrB_.Get(), qtrBState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvQtrB), qtrW_, qtrH_);
            cmd->SetPipelineState(psBloomBlurH_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kTblQtrA_Only));
            setPassConstants(cmd, 1.0f / static_cast<float>(qtrW_), 1.0f / static_cast<float>(qtrH_), 1.0f, 0.0f);
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, bloomQtrB_.Get(), qtrBState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            transitionRes(cmd, bloomQtrA_.Get(), qtrAState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvQtrA), qtrW_, qtrH_);
            cmd->SetPipelineState(psBloomBlurV_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kTblQtrB_Only));
            setPassConstants(cmd, 1.0f / static_cast<float>(qtrW_), 1.0f / static_cast<float>(qtrH_), 0.0f, 1.0f);
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, bloomQtrA_.Get(), qtrAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        } else {
            transitionRes(cmd, bloomHalfA_.Get(), halfAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            transitionRes(cmd, bloomQtrA_.Get(), qtrAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        }

        // --------------------------------------------------------------------
        // PASS 10: Final ACES Filmic Premultiplied-Alpha Composite -> frame.rtv
        // --------------------------------------------------------------------
        setTarget(cmd, frame.rtv, frame.width, frame.height);
        cmd->SetPipelineState(psComposite_.Get());
        cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kTblComposite));
        cmd->DrawInstanced(3, 1, 0, 0);

        return sim_.hasContinuousMotion() ? 0 : -1;
    }

private:
    static void setTarget(ID3D12GraphicsCommandList* cmd, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                          uint32_t w, uint32_t h) {
        const D3D12_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
        const D3D12_RECT sc{0, 0, static_cast<LONG>(w), static_cast<LONG>(h)};
        cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        cmd->RSSetViewports(1, &vp);
        cmd->RSSetScissorRects(1, &sc);
    }

    static void transitionRes(ID3D12GraphicsCommandList* cmd, ID3D12Resource* res,
                              D3D12_RESOURCE_STATES& state, D3D12_RESOURCE_STATES next) {
        if (!res || state == next) return;
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition = {res, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, state, next};
        cmd->ResourceBarrier(1, &b);
        state = next;
    }

    static void setPassConstants(ID3D12GraphicsCommandList* cmd, float a, float b, float c, float d) {
        const float vals[4] = {a, b, c, d};
        cmd->SetGraphicsRoot32BitConstants(kRootConstPass, 4, vals, 0);
    }

    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle(uint32_t idx) const {
        auto h = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<SIZE_T>(idx) * rtvStride_;
        return h;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE srvCpuHandle(uint32_t idx) const {
        auto h = srvHeap_->GetCPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<SIZE_T>(idx) * srvStride_;
        return h;
    }

    D3D12_GPU_DESCRIPTOR_HANDLE srvGpuHandle(uint32_t idx) const {
        auto h = srvHeap_->GetGPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<UINT64>(idx) * srvStride_;
        return h;
    }

    void createRootSignature() {
        D3D12_DESCRIPTOR_RANGE texRange{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 4, 0, 0, 0};

        std::array<D3D12_ROOT_PARAMETER, 4> params{};
        params[kRootCbFrame].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[kRootCbFrame].Descriptor = {0, 0};
        params[kRootCbFrame].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        params[kRootCbEvents].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[kRootCbEvents].Descriptor = {1, 0};
        params[kRootCbEvents].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        params[kRootConstPass].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[kRootConstPass].Constants = {2, 0, 4};
        params[kRootConstPass].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        params[kRootTableTex].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[kRootTableTex].DescriptorTable = {1, &texRange};
        params[kRootTableTex].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxAnisotropy = 1;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        sampler.ShaderRegister = 0;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_ROOT_SIGNATURE_DESC desc{};
        desc.NumParameters = static_cast<UINT>(params.size());
        desc.pParameters = params.data();
        desc.NumStaticSamplers = 1;
        desc.pStaticSamplers = &sampler;
        desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

        ComPtr<ID3DBlob> blob, err;
        checkHr(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err),
                "Serialize root signature");
        checkHr(device_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                             IID_PPV_ARGS(&rootSignature_)),
                "Create root signature");
    }

    ComPtr<ID3D12PipelineState> makePso(const std::vector<char>& vs, const std::vector<char>& ps,
                                        DXGI_FORMAT fmt) {
        action75::InitTrace12::Phase trace(A75_INIT12_PIPELINE);
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = rootSignature_.Get();
        desc.VS = {vs.data(), vs.size()};
        desc.PS = {ps.data(), ps.size()};

        auto& rt = desc.BlendState.RenderTarget[0];
        rt.BlendEnable = FALSE;
        rt.SrcBlend = D3D12_BLEND_ONE;
        rt.DestBlend = D3D12_BLEND_ZERO;
        rt.BlendOp = D3D12_BLEND_OP_ADD;
        rt.SrcBlendAlpha = D3D12_BLEND_ONE;
        rt.DestBlendAlpha = D3D12_BLEND_ZERO;
        rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        rt.LogicOp = D3D12_LOGIC_OP_NOOP;
        rt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

        desc.SampleMask = UINT_MAX;
        desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        desc.RasterizerState.DepthClipEnable = TRUE;
        desc.DepthStencilState.DepthEnable = FALSE;
        desc.DepthStencilState.StencilEnable = FALSE;
        desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        desc.NumRenderTargets = 1;
        desc.RTVFormats[0] = fmt;
        desc.SampleDesc = {1, 0};

        ComPtr<ID3D12PipelineState> pso;
        checkHr(device_->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pso)), "Create PSO");
        return pso;
    }

    void createPipelines(const std::filesystem::path& packDir) {
        const auto vsScreen   = loadShader(packDir, L"VS_Screen.cso");
        psSeedDye_    = makePso(vsScreen, loadShader(packDir, L"PS_SeedDye.cso"),      kHdrFormat);
        psAdvectVel_  = makePso(vsScreen, loadShader(packDir, L"PS_AdvectVel.cso"),    kVelFormat);
        psCurl_       = makePso(vsScreen, loadShader(packDir, L"PS_Curl.cso"),         kScalarFormat);
        psVorticity_  = makePso(vsScreen, loadShader(packDir, L"PS_Vorticity.cso"),    kVelFormat);
        psDivergence_ = makePso(vsScreen, loadShader(packDir, L"PS_Divergence.cso"),   kScalarFormat);
        psPressure_   = makePso(vsScreen, loadShader(packDir, L"PS_Pressure.cso"),     kScalarFormat);
        psGradSub_    = makePso(vsScreen, loadShader(packDir, L"PS_GradSubtract.cso"), kVelFormat);
        psAdvectDye_  = makePso(vsScreen, loadShader(packDir, L"PS_AdvectDye.cso"),    kHdrFormat);
        psShadeFluid_ = makePso(vsScreen, loadShader(packDir, L"PS_ShadeFluid.cso"),   kHdrFormat);
        psBloomDown_  = makePso(vsScreen, loadShader(packDir, L"PS_BloomDown.cso"),    kHdrFormat);
        psBloomBlurH_ = makePso(vsScreen, loadShader(packDir, L"PS_BloomBlurH.cso"),   kHdrFormat);
        psBloomBlurV_ = makePso(vsScreen, loadShader(packDir, L"PS_BloomBlurV.cso"),   kHdrFormat);
        psComposite_  = makePso(vsScreen, loadShader(packDir, L"PS_Composite.cso"),    kOutputFormat);
    }

    void createHeapsAndUploadBuffer() {
        action75::InitTrace12::Phase trace(A75_INIT12_GPU_RESOURCES);

        D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
        rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvDesc.NumDescriptors = kRtvCount;
        checkHr(device_->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&rtvHeap_)), "Create RTV heap");
        rtvStride_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

        D3D12_DESCRIPTOR_HEAP_DESC srvDesc{};
        srvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        srvDesc.NumDescriptors = kSrvTotalCount;
        srvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        checkHr(device_->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&srvHeap_)), "Create SRV heap");
        srvStride_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        D3D12_HEAP_PROPERTIES upHeap{};
        upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC bufDesc{};
        bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bufDesc.Width = kUploadBytes;
        bufDesc.Height = 1;
        bufDesc.DepthOrArraySize = 1;
        bufDesc.MipLevels = 1;
        bufDesc.SampleDesc = {1, 0};
        bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        checkHr(device_->CreateCommittedResource(&upHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                                                 D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                 IID_PPV_ARGS(&uploadBuffer_)),
                "Create upload buffer");
        D3D12_RANGE empty{0, 0};
        checkHr(uploadBuffer_->Map(0, &empty, reinterpret_cast<void**>(&uploadMapped_)), "Map upload buffer");
    }

    ComPtr<ID3D12Resource> createRenderTargetTex(uint32_t w, uint32_t h, DXGI_FORMAT fmt,
                                                 D3D12_RESOURCE_STATES initState) {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = std::max(1u, w);
        desc.Height = std::max(1u, h);
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = fmt;
        desc.SampleDesc = {1, 0};
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

        ComPtr<ID3D12Resource> tex;
        checkHr(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                 initState, nullptr, IID_PPV_ARGS(&tex)),
                "Create render target texture");
        return tex;
    }

    void createSrv(ID3D12Resource* res, DXGI_FORMAT fmt, uint32_t slot) {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = fmt;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels = 1;
        device_->CreateShaderResourceView(res, &srv, srvCpuHandle(slot));
    }

    void fillSrvTable(uint32_t baseSlot,
                      ID3D12Resource* r0, DXGI_FORMAT f0,
                      ID3D12Resource* r1 = nullptr, DXGI_FORMAT f1 = kHdrFormat,
                      ID3D12Resource* r2 = nullptr, DXGI_FORMAT f2 = kHdrFormat,
                      ID3D12Resource* r3 = nullptr, DXGI_FORMAT f3 = kHdrFormat) {
        createSrv(r0, f0, baseSlot + 0);
        createSrv(r1 ? r1 : r0, r1 ? f1 : f0, baseSlot + 1);
        createSrv(r2 ? r2 : r0, r2 ? f2 : f0, baseSlot + 2);
        createSrv(r3 ? r3 : r0, r3 ? f3 : f0, baseSlot + 3);
    }

    void createFluidGridTargets() {
        action75::InitTrace12::Phase trace(A75_INIT12_GPU_RESOURCES);

        velA_   = createRenderTargetTex(kVelWidth, kVelHeight, kVelFormat,    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        velB_   = createRenderTargetTex(kVelWidth, kVelHeight, kVelFormat,    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        curl_   = createRenderTargetTex(kVelWidth, kVelHeight, kScalarFormat, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        div_    = createRenderTargetTex(kVelWidth, kVelHeight, kScalarFormat, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        pressA_ = createRenderTargetTex(kVelWidth, kVelHeight, kScalarFormat, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        pressB_ = createRenderTargetTex(kVelWidth, kVelHeight, kScalarFormat, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        dyeA_   = createRenderTargetTex(kDyeWidth, kDyeHeight, kHdrFormat,    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        dyeB_   = createRenderTargetTex(kDyeWidth, kDyeHeight, kHdrFormat,    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        velAState_ = velBState_ = curlState_ = divState_ = pressAState_ = pressBState_ =
            dyeAState_ = dyeBState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        device_->CreateRenderTargetView(velA_.Get(),   nullptr, rtvHandle(kRtvVelA));
        device_->CreateRenderTargetView(velB_.Get(),   nullptr, rtvHandle(kRtvVelB));
        device_->CreateRenderTargetView(curl_.Get(),   nullptr, rtvHandle(kRtvCurl));
        device_->CreateRenderTargetView(div_.Get(),    nullptr, rtvHandle(kRtvDiv));
        device_->CreateRenderTargetView(pressA_.Get(), nullptr, rtvHandle(kRtvPressA));
        device_->CreateRenderTargetView(pressB_.Get(), nullptr, rtvHandle(kRtvPressB));
        device_->CreateRenderTargetView(dyeA_.Get(),   nullptr, rtvHandle(kRtvDyeA));
        device_->CreateRenderTargetView(dyeB_.Get(),   nullptr, rtvHandle(kRtvDyeB));

        fillSrvTable(kTblVelA_Only,   velA_.Get(),   kVelFormat);
        fillSrvTable(kTblVelB_Only,   velB_.Get(),   kVelFormat);
        fillSrvTable(kTblVelB_Curl,   velB_.Get(),   kVelFormat,    curl_.Get(),   kScalarFormat);
        fillSrvTable(kTblPressA_Div,  pressA_.Get(), kScalarFormat, div_.Get(),    kScalarFormat);
        fillSrvTable(kTblPressB_Div,  pressB_.Get(), kScalarFormat, div_.Get(),    kScalarFormat);
        fillSrvTable(kTblVelA_PressA, velA_.Get(),   kVelFormat,    pressA_.Get(), kScalarFormat);
        fillSrvTable(kTblVelA_PressB, velA_.Get(),   kVelFormat,    pressB_.Get(), kScalarFormat);
        fillSrvTable(kTblDyeA_VelB,   dyeA_.Get(),   kHdrFormat,    velB_.Get(),   kVelFormat);
        fillSrvTable(kTblDyeB_VelB,   dyeB_.Get(),   kHdrFormat,    velB_.Get(),   kVelFormat);
    }

    void ensureOutputTargets(uint32_t w, uint32_t h) {
        if (w == width_ && h == height_ && fgHdr_) return;
        action75::InitTrace12::Phase trace(A75_INIT12_GPU_RESOURCES);

        width_  = std::max(1u, w);
        height_ = std::max(1u, h);
        halfW_  = std::max(1u, width_ / 2);
        halfH_  = std::max(1u, height_ / 2);
        qtrW_   = std::max(1u, width_ / 4);
        qtrH_   = std::max(1u, height_ / 4);

        fgHdr_      = createRenderTargetTex(width_, height_, kHdrFormat, D3D12_RESOURCE_STATE_RENDER_TARGET);
        bloomHalfA_ = createRenderTargetTex(halfW_, halfH_,  kHdrFormat, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        bloomHalfB_ = createRenderTargetTex(halfW_, halfH_,  kHdrFormat, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        bloomQtrA_  = createRenderTargetTex(qtrW_,  qtrH_,   kHdrFormat, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        bloomQtrB_  = createRenderTargetTex(qtrW_,  qtrH_,   kHdrFormat, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        fgState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;
        halfAState_ = halfBState_ = qtrAState_ = qtrBState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        device_->CreateRenderTargetView(fgHdr_.Get(),      nullptr, rtvHandle(kRtvFgHdr));
        device_->CreateRenderTargetView(bloomHalfA_.Get(), nullptr, rtvHandle(kRtvHalfA));
        device_->CreateRenderTargetView(bloomHalfB_.Get(), nullptr, rtvHandle(kRtvHalfB));
        device_->CreateRenderTargetView(bloomQtrA_.Get(),  nullptr, rtvHandle(kRtvQtrA));
        device_->CreateRenderTargetView(bloomQtrB_.Get(),  nullptr, rtvHandle(kRtvQtrB));

        fillSrvTable(kTblFg_Only,    fgHdr_.Get(),      kHdrFormat);
        fillSrvTable(kTblHalfA_Only, bloomHalfA_.Get(), kHdrFormat);
        fillSrvTable(kTblHalfB_Only, bloomHalfB_.Get(), kHdrFormat);
        fillSrvTable(kTblQtrA_Only,  bloomQtrA_.Get(),  kHdrFormat);
        fillSrvTable(kTblQtrB_Only,  bloomQtrB_.Get(),  kHdrFormat);
        fillSrvTable(kTblComposite,  fgHdr_.Get(),      kHdrFormat,
                     bloomHalfA_.Get(), kHdrFormat, bloomQtrA_.Get(), kHdrFormat);
    }

    ID3D12Device* device_ = nullptr;
    Simulation sim_;
    double lastFrameSec_ = -1.0;
    bool seeded_ = false;
    bool dyeFrontIsA_ = true;

    ComPtr<ID3D12RootSignature> rootSignature_;
    ComPtr<ID3D12PipelineState> psSeedDye_;
    ComPtr<ID3D12PipelineState> psAdvectVel_;
    ComPtr<ID3D12PipelineState> psCurl_;
    ComPtr<ID3D12PipelineState> psVorticity_;
    ComPtr<ID3D12PipelineState> psDivergence_;
    ComPtr<ID3D12PipelineState> psPressure_;
    ComPtr<ID3D12PipelineState> psGradSub_;
    ComPtr<ID3D12PipelineState> psAdvectDye_;
    ComPtr<ID3D12PipelineState> psShadeFluid_;
    ComPtr<ID3D12PipelineState> psBloomDown_;
    ComPtr<ID3D12PipelineState> psBloomBlurH_;
    ComPtr<ID3D12PipelineState> psBloomBlurV_;
    ComPtr<ID3D12PipelineState> psComposite_;

    ComPtr<ID3D12DescriptorHeap> rtvHeap_;
    ComPtr<ID3D12DescriptorHeap> srvHeap_;
    uint32_t rtvStride_ = 0;
    uint32_t srvStride_ = 0;

    ComPtr<ID3D12Resource> uploadBuffer_;
    uint8_t* uploadMapped_ = nullptr;

    ComPtr<ID3D12Resource> velA_, velB_, curl_, div_, pressA_, pressB_, dyeA_, dyeB_;
    ComPtr<ID3D12Resource> fgHdr_, bloomHalfA_, bloomHalfB_, bloomQtrA_, bloomQtrB_;

    D3D12_RESOURCE_STATES velAState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES velBState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES curlState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES divState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES pressAState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES pressBState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES dyeAState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES dyeBState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES fgState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;
    D3D12_RESOURCE_STATES halfAState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES halfBState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES qtrAState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES qtrBState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

    uint32_t width_ = 0, height_ = 0;
    uint32_t halfW_ = 0, halfH_ = 0;
    uint32_t qtrW_ = 0, qtrH_ = 0;
};

void* __cdecl createWallpaper(const A75Create12* init) noexcept {
    if (!init || init->size < sizeof(A75Create12) || !init->device || !init->pack_dir ||
        init->width == 0 || init->height == 0) {
        return nullptr;
    }
    try {
        action75::InitTrace12 traceScope(init);
        return new OpalFluidRenderer(*init);
    } catch (...) {
        return nullptr;
    }
}

void __cdecl onWallpaperEvent(void* instance, const A75Event* e) noexcept {
    if (!instance || !e || e->size < sizeof(A75Event)) return;
    try {
        static_cast<OpalFluidRenderer*>(instance)->onEvent(*e);
    } catch (...) {
    }
}

int32_t __cdecl renderWallpaper(void* instance, const A75Frame12* frame) noexcept {
    if (!instance || !frame || frame->size < sizeof(A75Frame12) ||
        !frame->commands || frame->width == 0 || frame->height == 0 ||
        !std::isfinite(frame->seconds)) {
        return -2;
    }
    try {
        return static_cast<OpalFluidRenderer*>(instance)->render(*frame);
    } catch (...) {
        return -2;
    }
}

void __cdecl destroyWallpaper(void* instance) noexcept {
    delete static_cast<OpalFluidRenderer*>(instance);
}

int32_t __cdecl hitTestWallpaper(void* instance, float x, float y, uint32_t w, uint32_t h) noexcept {
    if (!instance) return 0;
    try {
        return static_cast<OpalFluidRenderer*>(instance)->hitTest(x, y, w, h);
    } catch (...) {
        return 0;
    }
}

} // namespace

extern "C" const A75Wallpaper12* __cdecl Action75GetWallpaper12(uint32_t abi) {
    static const auto api = action75::withInitTrace12(A75Wallpaper12{
        sizeof(A75Wallpaper12),
        ACTION75_WALLPAPER_ABI12,
        createWallpaper,
        onWallpaperEvent,
        renderWallpaper,
        destroyWallpaper,
        hitTestWallpaper
    });
    return abi == ACTION75_WALLPAPER_ABI12 ? &api.api : nullptr;
}

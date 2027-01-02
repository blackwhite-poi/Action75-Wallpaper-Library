#include "Action75Wallpaper12.h"
#include "Simulation.hpp"

#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace {

using Microsoft::WRL::ComPtr;
using namespace sunlitripples;

constexpr DXGI_FORMAT kOutputFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr DXGI_FORMAT kHdrFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;

constexpr uint32_t kRootCbFrame = 0;   // b0: FrameCB
constexpr uint32_t kRootCbEvents = 1;  // b1: WaterEventsCB
constexpr uint32_t kRootConstPass = 2; // b2: 4x 32-bit root constants (PassCB)
constexpr uint32_t kRootTableTex = 3;  // t0..t3: Descriptor table (4 SRVs)

constexpr size_t kOffsetFrameCb = 0;
constexpr size_t kOffsetEventsCb = 256;
constexpr size_t kUploadBytes = 4096;

// RTV slots (7): 0=fgHdr, 1=bloomHalfA, 2=bloomHalfB, 3=bloomQtrA, 4=bloomQtrB, 5=starPeak, 6=starOut
constexpr uint32_t kRtvFg = 0;
constexpr uint32_t kRtvHalfA = 1;
constexpr uint32_t kRtvHalfB = 2;
constexpr uint32_t kRtvQtrA = 3;
constexpr uint32_t kRtvQtrB = 4;
constexpr uint32_t kRtvStarPeak = 5;
constexpr uint32_t kRtvStarOut = 6;
constexpr uint32_t kRtvCount = 7;

// SRV slots (14):
//   Composite [0..3]: 0=fgHdr(t0), 1=bloomHalfA(t1), 2=bloomQtrA(t2), 3=starOut(t3)
//   Pass single-tex t0 bindings (each reads t0 with 4-slot table staying strictly in bounds):
//     4=fgHdr, 5=bloomHalfA, 6=bloomHalfB, 7=bloomQtrA, 8=bloomQtrB, 9=starPeak, 10..13=padding
constexpr uint32_t kSrvCompositeBase = 0;
constexpr uint32_t kSrvFgOnly = 4;
constexpr uint32_t kSrvHalfAOnly = 5;
constexpr uint32_t kSrvHalfBOnly = 6;
constexpr uint32_t kSrvQtrAOnly = 7;
constexpr uint32_t kSrvQtrBOnly = 8;
constexpr uint32_t kSrvStarPeakOnly = 9;
constexpr uint32_t kSrvCount = 14;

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

class SunlitRipplesRenderer {
public:
    explicit SunlitRipplesRenderer(const A75Create12& init)
        : device_(init.device), host_(init.host), commitSettings_(init.commit_settings) {
        sim_.settings.parseJson(init.settings_json);
        const std::filesystem::path packDir(init.pack_dir);
        createRootSignature();
        createPipelines(packDir);
        createHeapsAndUploadBuffer();
        ensureTargets(init.width, init.height);
    }

    ~SunlitRipplesRenderer() {
        if (uploadMapped_ && uploadBuffer_) {
            uploadBuffer_->Unmap(0, nullptr);
            uploadMapped_ = nullptr;
        }
    }

    int32_t hitTest(float x, float y, uint32_t /*w*/, uint32_t /*h*/) const {
        return sim_.hitTestSunHorizon(x, y) ? 1 : 0;
    }

    void onEvent(const A75Event& e) {
        const float aspect = (e.width > 0 && e.height > 0)
                                 ? static_cast<float>(e.width) / static_cast<float>(e.height)
                                 : lastAspect_;
        if (e.width > 0 && e.height > 0) lastAspect_ = aspect;

        switch (e.type) {
        case A75_KEY_DOWN:
            sim_.onKeyDown(e.code, e.x, e.y, e.seconds, aspect);
            break;
        case A75_KEY_UP:
            sim_.onKeyUp(e.code, e.seconds);
            break;
        case A75_POINTER_DOWN:
            sim_.onPointerDown(e.x, e.y, aspect);
            break;
        case A75_POINTER_MOVE:
            sim_.onPointerMove(e.x, e.y);
            break;
        case A75_POINTER_UP:
            if (sim_.onPointerUp() && commitSettings_ && host_) {
                char patch[64]{};
                std::snprintf(patch, sizeof(patch), R"({"sunX":%.2f})", sim_.settings.sunX);
                commitSettings_(host_, patch);
            }
            break;
        case A75_SETTINGS:
            sim_.settings.parseJson(e.settings_json);
            break;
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
        ensureTargets(frame.width, frame.height);
        const float aspect = static_cast<float>(frame.width) / static_cast<float>(std::max(1u, frame.height));
        lastAspect_ = aspect;

        float dt = 1.0f / 60.0f;
        if (lastFrameSec_ >= 0.0) {
            dt = static_cast<float>(std::clamp(frame.seconds - lastFrameSec_, 0.0, 0.05));
        }
        lastFrameSec_ = frame.seconds;

        if (!sim_.paused) {
            sim_.step(dt, aspect);
        }

        FrameCB cb{};
        WaterEventsCB ev{};
        sim_.fillGpuData(cb, ev, frame.width, frame.height);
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

        // PASS 1: 3D Raymarched Sculptural Sunlit Prism Water Surface -> fgHdr_
        transitionRes(cmd, fgHdr_.Get(), fgState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
        setTarget(cmd, rtvHandle(kRtvFg), width_, height_);
        cmd->SetPipelineState(psWater_.Get());
        cmd->DrawInstanced(3, 1, 0, 0);
        transitionRes(cmd, fgHdr_.Get(), fgState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        // PASS 2: 2-Level Optical Bloom + 4-Point Diagonal Star-Glint Streaks!
        const bool activeFg = (sim_.settings.surfaceOpacity > 0.01f);
        if (activeFg) {
            // 2a. Soft bloom downsample: fgHdr_ -> bloomHalfA_
            transitionRes(cmd, bloomHalfA_.Get(), halfAState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvHalfA), halfW_, halfH_);
            cmd->SetPipelineState(psBloomDown_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kSrvFgOnly));
            setPassConstants(cmd, 1.0f / static_cast<float>(width_), 1.0f / static_cast<float>(height_), 1.0f, 0.0f);
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, bloomHalfA_.Get(), halfAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            // 2b. Half-res separable blur H & V
            transitionRes(cmd, bloomHalfB_.Get(), halfBState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvHalfB), halfW_, halfH_);
            cmd->SetPipelineState(psBloomBlurH_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kSrvHalfAOnly));
            setPassConstants(cmd, 1.0f / static_cast<float>(halfW_), 1.0f / static_cast<float>(halfH_), 1.0f, 0.0f);
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, bloomHalfB_.Get(), halfBState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            transitionRes(cmd, bloomHalfA_.Get(), halfAState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvHalfA), halfW_, halfH_);
            cmd->SetPipelineState(psBloomBlurV_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kSrvHalfBOnly));
            setPassConstants(cmd, 1.0f / static_cast<float>(halfW_), 1.0f / static_cast<float>(halfH_), 0.0f, 1.0f);
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, bloomHalfA_.Get(), halfAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            // 2c. Quarter-res soft bloom downsample + blur H & V
            transitionRes(cmd, bloomQtrA_.Get(), qtrAState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvQtrA), qtrW_, qtrH_);
            cmd->SetPipelineState(psBloomDown_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kSrvHalfAOnly));
            setPassConstants(cmd, 1.0f / static_cast<float>(halfW_), 1.0f / static_cast<float>(halfH_), 0.0f, 0.0f);
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, bloomQtrA_.Get(), qtrAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            transitionRes(cmd, bloomQtrB_.Get(), qtrBState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvQtrB), qtrW_, qtrH_);
            cmd->SetPipelineState(psBloomBlurH_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kSrvQtrAOnly));
            setPassConstants(cmd, 1.0f / static_cast<float>(qtrW_), 1.0f / static_cast<float>(qtrH_), 1.0f, 0.0f);
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, bloomQtrB_.Get(), qtrBState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            transitionRes(cmd, bloomQtrA_.Get(), qtrAState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvQtrA), qtrW_, qtrH_);
            cmd->SetPipelineState(psBloomBlurV_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kSrvQtrBOnly));
            setPassConstants(cmd, 1.0f / static_cast<float>(qtrW_), 1.0f / static_cast<float>(qtrH_), 0.0f, 1.0f);
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, bloomQtrA_.Get(), qtrAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            // 2d. Ultra-bright specular star-glint peak extraction (passParam.z = 2.0) + 4-point diagonal cross streaks!
            transitionRes(cmd, starPeak_.Get(), starPeakState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvStarPeak), halfW_, halfH_);
            cmd->SetPipelineState(psBloomDown_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kSrvFgOnly));
            setPassConstants(cmd, 1.0f / static_cast<float>(width_), 1.0f / static_cast<float>(height_), 2.0f, 0.0f);
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, starPeak_.Get(), starPeakState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            transitionRes(cmd, starOut_.Get(), starOutState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
            setTarget(cmd, rtvHandle(kRtvStarOut), halfW_, halfH_);
            cmd->SetPipelineState(psStarStreak_.Get());
            cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kSrvStarPeakOnly));
            setPassConstants(cmd, 1.0f / static_cast<float>(halfW_), 1.0f / static_cast<float>(halfH_), 0.0f, 0.0f);
            cmd->DrawInstanced(3, 1, 0, 0);
            transitionRes(cmd, starOut_.Get(), starOutState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        } else {
            transitionRes(cmd, bloomHalfA_.Get(), halfAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            transitionRes(cmd, bloomQtrA_.Get(), qtrAState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            transitionRes(cmd, starOut_.Get(), starOutState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        }

        // PASS 3: Final ACES Filmic Premultiplied-Alpha Composite -> frame.rtv
        setTarget(cmd, frame.rtv, frame.width, frame.height);
        cmd->SetPipelineState(psComposite_.Get());
        cmd->SetGraphicsRootDescriptorTable(kRootTableTex, srvGpuHandle(kSrvCompositeBase));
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
        D3D12_DESCRIPTOR_RANGE texRange{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 4, 0, 0, 0}; // t0..t3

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
        const auto vsScreen = loadShader(packDir, L"VS_Screen.cso");
        const auto psWater = loadShader(packDir, L"PS_WaterSurface.cso");
        const auto psDown = loadShader(packDir, L"PS_BloomDown.cso");
        const auto psBlurH = loadShader(packDir, L"PS_BloomBlurH.cso");
        const auto psBlurV = loadShader(packDir, L"PS_BloomBlurV.cso");
        const auto psStar = loadShader(packDir, L"PS_StarStreak.cso");
        const auto psComp = loadShader(packDir, L"PS_Composite.cso");

        psWater_ = makePso(vsScreen, psWater, kHdrFormat);
        psBloomDown_ = makePso(vsScreen, psDown, kHdrFormat);
        psBloomBlurH_ = makePso(vsScreen, psBlurH, kHdrFormat);
        psBloomBlurV_ = makePso(vsScreen, psBlurV, kHdrFormat);
        psStarStreak_ = makePso(vsScreen, psStar, kHdrFormat);
        psComposite_ = makePso(vsScreen, psComp, kOutputFormat);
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
        srvDesc.NumDescriptors = kSrvCount;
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

    ComPtr<ID3D12Resource> createHdrTarget(uint32_t w, uint32_t h, D3D12_RESOURCE_STATES initState) {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = std::max(1u, w);
        desc.Height = std::max(1u, h);
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = kHdrFormat;
        desc.SampleDesc = {1, 0};
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

        ComPtr<ID3D12Resource> tex;
        checkHr(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                 initState, nullptr, IID_PPV_ARGS(&tex)),
                "Create HDR render target");
        return tex;
    }

    void createSrv(ID3D12Resource* res, uint32_t slot) {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = kHdrFormat;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels = 1;
        device_->CreateShaderResourceView(res, &srv, srvCpuHandle(slot));
    }

    void ensureTargets(uint32_t w, uint32_t h) {
        if (w == width_ && h == height_ && fgHdr_) return;
        action75::InitTrace12::Phase trace(A75_INIT12_GPU_RESOURCES);

        width_ = std::max(1u, w);
        height_ = std::max(1u, h);
        halfW_ = std::max(1u, width_ / 2);
        halfH_ = std::max(1u, height_ / 2);
        qtrW_ = std::max(1u, width_ / 4);
        qtrH_ = std::max(1u, height_ / 4);

        fgHdr_ = createHdrTarget(width_, height_, D3D12_RESOURCE_STATE_RENDER_TARGET);
        bloomHalfA_ = createHdrTarget(halfW_, halfH_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        bloomHalfB_ = createHdrTarget(halfW_, halfH_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        bloomQtrA_ = createHdrTarget(qtrW_, qtrH_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        bloomQtrB_ = createHdrTarget(qtrW_, qtrH_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        starPeak_ = createHdrTarget(halfW_, halfH_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        starOut_ = createHdrTarget(halfW_, halfH_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        fgState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;
        halfAState_ = halfBState_ = qtrAState_ = qtrBState_ = starPeakState_ = starOutState_ =
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        device_->CreateRenderTargetView(fgHdr_.Get(), nullptr, rtvHandle(kRtvFg));
        device_->CreateRenderTargetView(bloomHalfA_.Get(), nullptr, rtvHandle(kRtvHalfA));
        device_->CreateRenderTargetView(bloomHalfB_.Get(), nullptr, rtvHandle(kRtvHalfB));
        device_->CreateRenderTargetView(bloomQtrA_.Get(), nullptr, rtvHandle(kRtvQtrA));
        device_->CreateRenderTargetView(bloomQtrB_.Get(), nullptr, rtvHandle(kRtvQtrB));
        device_->CreateRenderTargetView(starPeak_.Get(), nullptr, rtvHandle(kRtvStarPeak));
        device_->CreateRenderTargetView(starOut_.Get(), nullptr, rtvHandle(kRtvStarOut));

        // Composite table: t0=fgHdr, t1=bloomHalfA, t2=bloomQtrA, t3=starOut
        createSrv(fgHdr_.Get(), 0);
        createSrv(bloomHalfA_.Get(), 1);
        createSrv(bloomQtrA_.Get(), 2);
        createSrv(starOut_.Get(), 3);

        // Single-tex pass sources
        createSrv(fgHdr_.Get(), kSrvFgOnly);
        createSrv(bloomHalfA_.Get(), kSrvHalfAOnly);
        createSrv(bloomHalfB_.Get(), kSrvHalfBOnly);
        createSrv(bloomQtrA_.Get(), kSrvQtrAOnly);
        createSrv(bloomQtrB_.Get(), kSrvQtrBOnly);
        createSrv(starPeak_.Get(), kSrvStarPeakOnly);
        for (uint32_t s = 10; s < kSrvCount; ++s) {
            createSrv(starOut_.Get(), s);
        }
    }

    ID3D12Device* device_ = nullptr;
    void* host_ = nullptr;
    void (__cdecl* commitSettings_)(void*, const char*) = nullptr;

    Simulation sim_;
    double lastFrameSec_ = -1.0;
    float lastAspect_ = 1920.0f / 720.0f;

    ComPtr<ID3D12RootSignature> rootSignature_;
    ComPtr<ID3D12PipelineState> psWater_;
    ComPtr<ID3D12PipelineState> psBloomDown_;
    ComPtr<ID3D12PipelineState> psBloomBlurH_;
    ComPtr<ID3D12PipelineState> psBloomBlurV_;
    ComPtr<ID3D12PipelineState> psStarStreak_;
    ComPtr<ID3D12PipelineState> psComposite_;

    ComPtr<ID3D12DescriptorHeap> rtvHeap_;
    ComPtr<ID3D12DescriptorHeap> srvHeap_;
    uint32_t rtvStride_ = 0;
    uint32_t srvStride_ = 0;

    ComPtr<ID3D12Resource> uploadBuffer_;
    uint8_t* uploadMapped_ = nullptr;

    ComPtr<ID3D12Resource> fgHdr_;
    ComPtr<ID3D12Resource> bloomHalfA_;
    ComPtr<ID3D12Resource> bloomHalfB_;
    ComPtr<ID3D12Resource> bloomQtrA_;
    ComPtr<ID3D12Resource> bloomQtrB_;
    ComPtr<ID3D12Resource> starPeak_;
    ComPtr<ID3D12Resource> starOut_;

    D3D12_RESOURCE_STATES fgState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;
    D3D12_RESOURCE_STATES halfAState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES halfBState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES qtrAState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES qtrBState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES starPeakState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES starOutState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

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
        return new SunlitRipplesRenderer(*init);
    } catch (...) {
        return nullptr;
    }
}

void __cdecl onWallpaperEvent(void* instance, const A75Event* e) noexcept {
    if (!instance || !e || e->size < sizeof(A75Event)) return;
    try {
        static_cast<SunlitRipplesRenderer*>(instance)->onEvent(*e);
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
        return static_cast<SunlitRipplesRenderer*>(instance)->render(*frame);
    } catch (...) {
        return -2;
    }
}

void __cdecl destroyWallpaper(void* instance) noexcept {
    delete static_cast<SunlitRipplesRenderer*>(instance);
}

int32_t __cdecl hitTestWallpaper(void* instance, float x, float y, uint32_t w, uint32_t h) noexcept {
    if (!instance) return 0;
    try {
        return static_cast<SunlitRipplesRenderer*>(instance)->hitTest(x, y, w, h);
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

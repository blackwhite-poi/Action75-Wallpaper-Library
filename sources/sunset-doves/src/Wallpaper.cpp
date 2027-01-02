#include "Action75Wallpaper12.h"
#include "DoveMesh.hpp"
#include "Simulation.hpp"

#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {

using Microsoft::WRL::ComPtr;
using namespace sunsetdoves;

constexpr DXGI_FORMAT kOutputFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr DXGI_FORMAT kHdrFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
constexpr DXGI_FORMAT kDepthFormat = DXGI_FORMAT_D16_UNORM;
constexpr uint32_t kMsaaSamples = 4;
constexpr uint32_t kCloudTexCount = 3;

constexpr uint32_t kRootCbFrame = 0;
constexpr uint32_t kRootSrvDoves = 1;
constexpr uint32_t kRootSrvForeTex = 2;
constexpr uint32_t kRootSrvClouds = 3;

constexpr size_t kOffsetFrameCb = 0;
constexpr size_t kOffsetFarDoves = 256;
constexpr size_t kOffsetNearDoves = kOffsetFarDoves + kMaxDoves * sizeof(GpuDove);
constexpr size_t kUploadBytes = 16384;

void checkHr(HRESULT hr, const char* what) {
    if (FAILED(hr)) throw std::runtime_error(what);
}

std::vector<char> loadShader(const std::filesystem::path& packDir, const wchar_t* name) {
    std::ifstream f(packDir / L"shaders" / name, std::ios::binary | std::ios::ate);
    if (!f) throw std::runtime_error("Cannot open shader");
    const auto sz = f.tellg();
    if (sz <= 0 || sz > 4 * 1024 * 1024) throw std::runtime_error("Invalid shader size");
    std::vector<char> bytes(static_cast<size_t>(sz));
    f.seekg(0);
    if (!f.read(bytes.data(), sz)) throw std::runtime_error("Cannot read shader");
    return bytes;
}

struct DecodedImage {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> rgba;
};

DecodedImage loadPngPremulRgba(const std::filesystem::path& path) {
    action75::InitTrace12::Phase trace(A75_INIT12_ASSET_DECODE);
    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool uninit = SUCCEEDED(comHr);
    struct ComGuard {
        bool active;
        ~ComGuard() { if (active) CoUninitialize(); }
    } guard{uninit};
    if (FAILED(comHr) && comHr != RPC_E_CHANGED_MODE) {
        throw std::runtime_error("COM initialization failed");
    }

    ComPtr<IWICImagingFactory> factory;
    checkHr(CoCreateInstance(CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER,
                             IID_PPV_ARGS(&factory)),
            "Create WIC factory");

    ComPtr<IWICBitmapDecoder> decoder;
    checkHr(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                               WICDecodeMetadataCacheOnDemand, &decoder),
            "Decode cloud PNG");
    ComPtr<IWICBitmapFrameDecode> frame;
    checkHr(decoder->GetFrame(0, &frame), "Get PNG frame");

    UINT w = 0, h = 0;
    checkHr(frame->GetSize(&w, &h), "Get PNG dimensions");
    if (w == 0 || h == 0 || w > 4096 || h > 4096) {
        throw std::runtime_error("Invalid PNG dimensions");
    }

    // PNGs are already saved as clean premultiplied RGBA8; keep raw 32bppRGBA bytes untouched!
    ComPtr<IWICFormatConverter> conv;
    checkHr(factory->CreateFormatConverter(&conv), "Create WIC converter");
    checkHr(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA,
                             WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom),
            "Convert PNG to RGBA8");

    DecodedImage img;
    img.width = w;
    img.height = h;
    img.rgba.resize(static_cast<size_t>(w) * h * 4);
    checkHr(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(img.rgba.size()), img.rgba.data()),
            "Copy PNG pixels");
    return img;
}

class SunsetDovesRenderer {
public:
    explicit SunsetDovesRenderer(const A75Create12& init) : device_(init.device) {
        sim_.settings.parseJson(init.settings_json);
        const std::filesystem::path packDir(init.pack_dir);
        createRootSignature();
        createPipelines(packDir);
        createHeapsAndBuffers();
        loadCloudTextures(packDir);
        ensureScreenTargets(init.width, init.height);
    }

    ~SunsetDovesRenderer() {
        if (uploadMapped_ && uploadBuffer_) {
            uploadBuffer_->Unmap(0, nullptr);
            uploadMapped_ = nullptr;
        }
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
            sim_.onPointerDown(e.x, e.y);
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
        ensureScreenTargets(frame.width, frame.height);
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

        auto* cmd = frame.commands;

        // One-time GPU upload of the 3 painted oil-gouache cloud textures on frame 0
        if (!cloudsUploaded_) {
            uploadCloudTextures(cmd);
            cloudsUploaded_ = true;
        } else if (cloudStaging_) {
            // Previous frame's GPU commands have completed per ABI 2 contract; free staging RAM now!
            cloudStaging_.Reset();
        }

        FrameCB cb{};
        sim_.fillGpuData(cb, farDoves_, nearDoves_, frame.width, frame.height);
        std::memcpy(uploadMapped_ + kOffsetFrameCb, &cb, sizeof(cb));
        if (!farDoves_.empty()) {
            std::memcpy(uploadMapped_ + kOffsetFarDoves, farDoves_.data(),
                        farDoves_.size() * sizeof(GpuDove));
        }
        if (!nearDoves_.empty()) {
            std::memcpy(uploadMapped_ + kOffsetNearDoves, nearDoves_.data(),
                        nearDoves_.size() * sizeof(GpuDove));
        }

        ID3D12DescriptorHeap* heaps[] = {srvHeap_.Get()};
        cmd->SetDescriptorHeaps(1, heaps);
        cmd->SetGraphicsRootSignature(rootSignature_.Get());

        const D3D12_GPU_VIRTUAL_ADDRESS baseAddr = uploadBuffer_->GetGPUVirtualAddress();
        cmd->SetGraphicsRootConstantBufferView(kRootCbFrame, baseAddr + kOffsetFrameCb);

        auto cloudGpuHandle = srvHeap_->GetGPUDescriptorHandleForHeapStart();
        cloudGpuHandle.ptr += srvStride_; // Slots 1, 2, 3 = cloud_hero, cloud_companion, cloud_fore
        cmd->SetGraphicsRootDescriptorTable(kRootSrvClouds, cloudGpuHandle);

        // Render Clouds + 3D Doves into 4x MSAA HDR target for silky-smooth dove wings & feathers!
        transitionRes(cmd, foreMsaa_.Get(), foreMsaaState_, D3D12_RESOURCE_STATE_RENDER_TARGET);
        const auto foreRtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
        const auto dsv = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
        setTarget(cmd, foreRtv, &dsv, foreWidth_, foreHeight_);

        // Pass 1: Distant & Hero painted oil-gouache sunset cumulus clouds
        cmd->SetPipelineState(psFarClouds_.Get());
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmd->DrawInstanced(3, 1, 0, 0);

        // Pass 2: Far/Mid sunlit white doves gliding behind foreground painted cloud wisps
        if (!farDoves_.empty()) {
            cmd->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
            drawDoves(cmd, baseAddr + kOffsetFarDoves, static_cast<UINT>(farDoves_.size()));
        }

        // Pass 3: Foreground painted sunset cloud wisps drifting in front of far doves
        if (sim_.settings.cloudOpacity > 0.001f) {
            cmd->SetPipelineState(psForeClouds_.Get());
            cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            cmd->DrawInstanced(3, 1, 0, 0);
        }

        // Pass 4: Near hero sunlit white doves taking off vividly in front of the clouds!
        if (!nearDoves_.empty()) {
            cmd->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
            drawDoves(cmd, baseAddr + kOffsetNearDoves, static_cast<UINT>(nearDoves_.size()));
        }

        // Resolve 4x MSAA foreground HDR buffer into single-sample foreTex_ for PS_Composite
        transitionRes(cmd, foreMsaa_.Get(), foreMsaaState_, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
        transitionRes(cmd, foreTex_.Get(), foreState_, D3D12_RESOURCE_STATE_RESOLVE_DEST);
        cmd->ResolveSubresource(foreTex_.Get(), 0, foreMsaa_.Get(), 0, kHdrFormat);
        transitionRes(cmd, foreTex_.Get(), foreState_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        // Pass 5: Composite Clouds + Doves over Sunset Blue Sky onto worker's R8G8B8A8_UNORM RTV
        setTarget(cmd, frame.rtv, nullptr, frame.width, frame.height);
        cmd->SetPipelineState(psComposite_.Get());
        cmd->SetGraphicsRootDescriptorTable(kRootSrvForeTex, srvHeap_->GetGPUDescriptorHandleForHeapStart());
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmd->DrawInstanced(3, 1, 0, 0);

        return sim_.hasContinuousMotion() ? 0 : -1;
    }

private:
    static void setTarget(ID3D12GraphicsCommandList* cmd, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                          const D3D12_CPU_DESCRIPTOR_HANDLE* dsv, uint32_t w, uint32_t h) {
        const D3D12_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
        const D3D12_RECT sc{0, 0, static_cast<LONG>(w), static_cast<LONG>(h)};
        cmd->OMSetRenderTargets(1, &rtv, FALSE, dsv);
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

    void drawDoves(ID3D12GraphicsCommandList* cmd, D3D12_GPU_VIRTUAL_ADDRESS doveSrv, UINT count) {
        cmd->SetPipelineState(psDove_.Get());
        cmd->SetGraphicsRootShaderResourceView(kRootSrvDoves, doveSrv);
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmd->IASetVertexBuffers(0, 1, &vbView_);
        cmd->IASetIndexBuffer(&ibView_);
        cmd->DrawIndexedInstanced(indexCount_, count, 0, 0, 0);
    }

    void createRootSignature() {
        D3D12_DESCRIPTOR_RANGE foreRange{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};              // t0
        D3D12_DESCRIPTOR_RANGE cloudRange{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kCloudTexCount, 2, 0, 0}; // t2, t3, t4

        std::array<D3D12_ROOT_PARAMETER, 4> params{};
        params[kRootCbFrame].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[kRootCbFrame].Descriptor = {0, 0};
        params[kRootCbFrame].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        params[kRootSrvDoves].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        params[kRootSrvDoves].Descriptor = {1, 0}; // t1
        params[kRootSrvDoves].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        params[kRootSrvForeTex].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[kRootSrvForeTex].DescriptorTable = {1, &foreRange};
        params[kRootSrvForeTex].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        params[kRootSrvClouds].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[kRootSrvClouds].DescriptorTable = {1, &cloudRange};
        params[kRootSrvClouds].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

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
        desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

        ComPtr<ID3DBlob> blob, err;
        checkHr(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err),
                "Serialize root signature");
        checkHr(device_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                             IID_PPV_ARGS(&rootSignature_)),
                "Create root signature");
    }

    ComPtr<ID3D12PipelineState> makePso(const std::vector<char>& vs, const std::vector<char>& ps,
                                        DXGI_FORMAT rtvFmt, bool premulBlend, bool depthEnable,
                                        UINT sampleCount,
                                        const D3D12_INPUT_ELEMENT_DESC* elems, UINT elemCount) {
        action75::InitTrace12::Phase trace(A75_INIT12_PIPELINE);
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = rootSignature_.Get();
        desc.VS = {vs.data(), vs.size()};
        desc.PS = {ps.data(), ps.size()};
        desc.InputLayout = {elems, elemCount};

        auto& rt = desc.BlendState.RenderTarget[0];
        rt.BlendEnable = premulBlend ? TRUE : FALSE;
        rt.SrcBlend = D3D12_BLEND_ONE;
        rt.DestBlend = premulBlend ? D3D12_BLEND_INV_SRC_ALPHA : D3D12_BLEND_ZERO;
        rt.BlendOp = D3D12_BLEND_OP_ADD;
        rt.SrcBlendAlpha = D3D12_BLEND_ONE;
        rt.DestBlendAlpha = premulBlend ? D3D12_BLEND_INV_SRC_ALPHA : D3D12_BLEND_ZERO;
        rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        rt.LogicOp = D3D12_LOGIC_OP_NOOP;
        rt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

        desc.SampleMask = UINT_MAX;
        desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        desc.RasterizerState.DepthClipEnable = TRUE;
        desc.RasterizerState.MultisampleEnable = (sampleCount > 1) ? TRUE : FALSE;

        desc.DepthStencilState.DepthEnable = depthEnable ? TRUE : FALSE;
        desc.DepthStencilState.DepthWriteMask = depthEnable ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
        desc.DepthStencilState.DepthFunc = depthEnable ? D3D12_COMPARISON_FUNC_LESS : D3D12_COMPARISON_FUNC_ALWAYS;
        desc.DSVFormat = depthEnable ? kDepthFormat : DXGI_FORMAT_UNKNOWN;

        desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        desc.NumRenderTargets = 1;
        desc.RTVFormats[0] = rtvFmt;
        desc.SampleDesc.Count = sampleCount;

        ComPtr<ID3D12PipelineState> pso;
        checkHr(device_->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pso)), "Create PSO");
        return pso;
    }

    void createPipelines(const std::filesystem::path& packDir) {
        const auto vsScreen = loadShader(packDir, L"VS_Screen.cso");
        psFarClouds_ = makePso(vsScreen, loadShader(packDir, L"PS_SkyAndFarClouds.cso"),
                               kHdrFormat, false, false, kMsaaSamples, nullptr, 0);
        psForeClouds_ = makePso(vsScreen, loadShader(packDir, L"PS_ForeClouds.cso"),
                                kHdrFormat, true, false, kMsaaSamples, nullptr, 0);
        psComposite_ = makePso(vsScreen, loadShader(packDir, L"PS_Composite.cso"),
                               kOutputFormat, false, false, 1, nullptr, 0);

        const D3D12_INPUT_ELEMENT_DESC doveLayout[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        };
        psDove_ = makePso(loadShader(packDir, L"VS_Dove.cso"), loadShader(packDir, L"PS_Dove.cso"),
                          kHdrFormat, true, true, kMsaaSamples, doveLayout, 4);
    }

    ComPtr<ID3D12Resource> createUploadBuf(size_t bytes) {
        const D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_UPLOAD, D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
                                         D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = bytes;
        desc.Height = 1;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ComPtr<ID3D12Resource> buf;
        checkHr(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                 D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                 IID_PPV_ARGS(&buf)),
                "Create upload buffer");
        return buf;
    }

    void createHeapsAndBuffers() {
        // 4 SRVs: slot 0 = foreTex, slots 1..3 = cloud_hero, cloud_companion, cloud_fore
        D3D12_DESCRIPTOR_HEAP_DESC srvDesc{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1 + kCloudTexCount,
                                           D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
        checkHr(device_->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&srvHeap_)), "Create SRV heap");
        srvStride_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1,
                                           D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        checkHr(device_->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&rtvHeap_)), "Create RTV heap");

        D3D12_DESCRIPTOR_HEAP_DESC dsvDesc{D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1,
                                           D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        checkHr(device_->CreateDescriptorHeap(&dsvDesc, IID_PPV_ARGS(&dsvHeap_)), "Create DSV heap");

        uploadBuffer_ = createUploadBuf(kUploadBytes);
        const D3D12_RANGE noRead{0, 0};
        void* mapped = nullptr;
        checkHr(uploadBuffer_->Map(0, &noRead, &mapped), "Map upload buffer");
        uploadMapped_ = static_cast<uint8_t*>(mapped);

        const DoveMeshData mesh = buildDoveMesh();
        const size_t vbBytes = mesh.vertices.size() * sizeof(DoveVertex);
        const size_t ibBytes = mesh.indices.size() * sizeof(uint16_t);
        indexCount_ = static_cast<UINT>(mesh.indices.size());

        vertexBuffer_ = createUploadBuf(vbBytes);
        void* vDst = nullptr;
        checkHr(vertexBuffer_->Map(0, &noRead, &vDst), "Map dove VB");
        std::memcpy(vDst, mesh.vertices.data(), vbBytes);
        vertexBuffer_->Unmap(0, nullptr);
        vbView_ = {vertexBuffer_->GetGPUVirtualAddress(), static_cast<UINT>(vbBytes), sizeof(DoveVertex)};

        indexBuffer_ = createUploadBuf(ibBytes);
        void* iDst = nullptr;
        checkHr(indexBuffer_->Map(0, &noRead, &iDst), "Map dove IB");
        std::memcpy(iDst, mesh.indices.data(), ibBytes);
        indexBuffer_->Unmap(0, nullptr);
        ibView_ = {indexBuffer_->GetGPUVirtualAddress(), static_cast<UINT>(ibBytes), DXGI_FORMAT_R16_UINT};
    }

    void loadCloudTextures(const std::filesystem::path& packDir) {
        const std::array<const wchar_t*, kCloudTexCount> files = {
            L"cloud_hero.png",
            L"cloud_companion.png",
            L"cloud_fore.png"
        };

        std::array<DecodedImage, kCloudTexCount> imgs;
        const D3D12_HEAP_PROPERTIES defHeap{D3D12_HEAP_TYPE_DEFAULT, D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
                                            D3D12_MEMORY_POOL_UNKNOWN, 1, 1};

        UINT64 totalStaging = 0;
        for (uint32_t i = 0; i < kCloudTexCount; ++i) {
            imgs[i] = loadPngPremulRgba(packDir / L"textures" / files[i]);

            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = imgs[i].width;
            desc.Height = imgs[i].height;
            desc.DepthOrArraySize = 1;
            desc.MipLevels = 1;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.Flags = D3D12_RESOURCE_FLAG_NONE;

            action75::InitTrace12::Phase trace(A75_INIT12_GPU_RESOURCES);
            checkHr(device_->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &desc,
                                                     D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                     IID_PPV_ARGS(&cloudTex_[i])),
                    "Create cloud texture");

            UINT64 rowBytes = 0;
            device_->GetCopyableFootprints(&desc, 0, 1, totalStaging, &cloudFootprints_[i], nullptr, &rowBytes, nullptr);
            totalStaging = (cloudFootprints_[i].Offset +
                            static_cast<UINT64>(cloudFootprints_[i].Footprint.RowPitch) * imgs[i].height + 511ull) & ~511ull;

            D3D12_CPU_DESCRIPTOR_HANDLE srvCpu = srvHeap_->GetCPUDescriptorHandleForHeapStart();
            srvCpu.ptr += static_cast<SIZE_T>(1 + i) * srvStride_;
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
            srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2D.MipLevels = 1;
            device_->CreateShaderResourceView(cloudTex_[i].Get(), &srvDesc, srvCpu);
        }

        action75::InitTrace12::Phase prepTrace(A75_INIT12_UPLOAD_PREPARE);
        cloudStaging_ = createUploadBuf(static_cast<size_t>(totalStaging));
        const D3D12_RANGE noRead{0, 0};
        void* mapped = nullptr;
        checkHr(cloudStaging_->Map(0, &noRead, &mapped), "Map cloud staging buffer");
        auto* dstBase = static_cast<uint8_t*>(mapped);

        for (uint32_t i = 0; i < kCloudTexCount; ++i) {
            const auto& fp = cloudFootprints_[i];
            const size_t srcStride = static_cast<size_t>(imgs[i].width) * 4;
            for (uint32_t row = 0; row < imgs[i].height; ++row) {
                std::memcpy(dstBase + fp.Offset + static_cast<size_t>(row) * fp.Footprint.RowPitch,
                            imgs[i].rgba.data() + static_cast<size_t>(row) * srcStride,
                            srcStride);
            }
        }
        cloudStaging_->Unmap(0, nullptr);
    }

    void uploadCloudTextures(ID3D12GraphicsCommandList* cmd) {
        std::array<D3D12_RESOURCE_BARRIER, kCloudTexCount> barriers{};
        for (uint32_t i = 0; i < kCloudTexCount; ++i) {
            D3D12_TEXTURE_COPY_LOCATION dst{};
            dst.pResource = cloudTex_[i].Get();
            dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dst.SubresourceIndex = 0;

            D3D12_TEXTURE_COPY_LOCATION src{};
            src.pResource = cloudStaging_.Get();
            src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            src.PlacedFootprint = cloudFootprints_[i];

            cmd->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);

            barriers[i].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barriers[i].Transition = {cloudTex_[i].Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                      D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
        }
        cmd->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
    }

    void ensureScreenTargets(uint32_t width, uint32_t height) {
        const uint32_t w = std::clamp(width, 16u, 1920u);
        const uint32_t h = std::clamp(height, 16u, 1080u);
        if (w == foreWidth_ && h == foreHeight_) return;

        action75::InitTrace12::Phase trace(A75_INIT12_GPU_RESOURCES);
        const D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_DEFAULT, D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
                                         D3D12_MEMORY_POOL_UNKNOWN, 1, 1};

        // 4x MSAA foreground HDR render target (silky smooth anti-aliased dove wings!)
        D3D12_RESOURCE_DESC msaaDesc{};
        msaaDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        msaaDesc.Width = w;
        msaaDesc.Height = h;
        msaaDesc.DepthOrArraySize = 1;
        msaaDesc.MipLevels = 1;
        msaaDesc.Format = kHdrFormat;
        msaaDesc.SampleDesc.Count = kMsaaSamples;
        msaaDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        checkHr(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &msaaDesc,
                                                 D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr,
                                                 IID_PPV_ARGS(foreMsaa_.ReleaseAndGetAddressOf())),
                "Create MSAA HDR texture");
        foreMsaaState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;
        device_->CreateRenderTargetView(foreMsaa_.Get(), nullptr, rtvHeap_->GetCPUDescriptorHandleForHeapStart());

        // Single-sample resolved HDR texture read by PS_Composite
        D3D12_RESOURCE_DESC colorDesc = msaaDesc;
        colorDesc.SampleDesc.Count = 1;
        colorDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
        checkHr(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &colorDesc,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr,
                                                 IID_PPV_ARGS(foreTex_.ReleaseAndGetAddressOf())),
                "Create resolved HDR texture");
        foreState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = kHdrFormat;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Texture2D.MipLevels = 1;
        device_->CreateShaderResourceView(foreTex_.Get(), &srvDesc, srvHeap_->GetCPUDescriptorHandleForHeapStart());

        // 4x MSAA depth buffer for dove self-occlusion
        D3D12_RESOURCE_DESC depthDesc = msaaDesc;
        depthDesc.Format = kDepthFormat;
        depthDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL | D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
        D3D12_CLEAR_VALUE clearVal{};
        clearVal.Format = kDepthFormat;
        clearVal.DepthStencil.Depth = 1.0f;
        checkHr(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &depthDesc,
                                                 D3D12_RESOURCE_STATE_DEPTH_WRITE, &clearVal,
                                                 IID_PPV_ARGS(depthTex_.ReleaseAndGetAddressOf())),
                "Create MSAA depth texture");
        device_->CreateDepthStencilView(depthTex_.Get(), nullptr, dsvHeap_->GetCPUDescriptorHandleForHeapStart());

        foreWidth_ = w;
        foreHeight_ = h;
    }

    ID3D12Device* device_ = nullptr;
    Simulation sim_;
    double lastFrameSec_ = -1.0;
    float lastAspect_ = 1920.0f / 720.0f;

    ComPtr<ID3D12RootSignature> rootSignature_;
    ComPtr<ID3D12PipelineState> psFarClouds_;
    ComPtr<ID3D12PipelineState> psForeClouds_;
    ComPtr<ID3D12PipelineState> psDove_;
    ComPtr<ID3D12PipelineState> psComposite_;

    ComPtr<ID3D12DescriptorHeap> srvHeap_;
    ComPtr<ID3D12DescriptorHeap> rtvHeap_;
    ComPtr<ID3D12DescriptorHeap> dsvHeap_;
    uint32_t srvStride_ = 0;

    ComPtr<ID3D12Resource> uploadBuffer_;
    uint8_t* uploadMapped_ = nullptr;
    ComPtr<ID3D12Resource> vertexBuffer_;
    ComPtr<ID3D12Resource> indexBuffer_;
    D3D12_VERTEX_BUFFER_VIEW vbView_{};
    D3D12_INDEX_BUFFER_VIEW ibView_{};
    UINT indexCount_ = 0;

    std::array<ComPtr<ID3D12Resource>, kCloudTexCount> cloudTex_;
    std::array<D3D12_PLACED_SUBRESOURCE_FOOTPRINT, kCloudTexCount> cloudFootprints_{};
    ComPtr<ID3D12Resource> cloudStaging_;
    bool cloudsUploaded_ = false;

    ComPtr<ID3D12Resource> foreMsaa_;
    ComPtr<ID3D12Resource> foreTex_;
    ComPtr<ID3D12Resource> depthTex_;
    D3D12_RESOURCE_STATES foreMsaaState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;
    D3D12_RESOURCE_STATES foreState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    uint32_t foreWidth_ = 0;
    uint32_t foreHeight_ = 0;

    std::vector<GpuDove> farDoves_;
    std::vector<GpuDove> nearDoves_;
};

void* __cdecl createWallpaper(const A75Create12* init) noexcept {
    if (!init || init->size < sizeof(A75Create12) || !init->device || !init->pack_dir ||
        init->width == 0 || init->height == 0) {
        return nullptr;
    }
    try {
        action75::InitTrace12 traceScope(init);
        return new SunsetDovesRenderer(*init);
    } catch (...) {
        return nullptr;
    }
}

void __cdecl onWallpaperEvent(void* instance, const A75Event* e) noexcept {
    if (!instance || !e || e->size < sizeof(A75Event)) return;
    try {
        static_cast<SunsetDovesRenderer*>(instance)->onEvent(*e);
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
        return static_cast<SunsetDovesRenderer*>(instance)->render(*frame);
    } catch (...) {
        return -2;
    }
}

void __cdecl destroyWallpaper(void* instance) noexcept {
    delete static_cast<SunsetDovesRenderer*>(instance);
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
        nullptr
    });
    return abi == ACTION75_WALLPAPER_ABI12 ? &api.api : nullptr;
}

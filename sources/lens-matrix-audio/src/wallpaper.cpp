#include "Action75Wallpaper12.h"
#include "wasapi_lens.hpp"
#include <nlohmann/json.hpp>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace {

using Microsoft::WRL::ComPtr;

static constexpr DXGI_FORMAT kHdrFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
static constexpr size_t kMaxKeys = 96;
static constexpr size_t kBands = LensWasapiAudio::kBands;

struct alignas(16) SceneCB {
    float display[4];
    float modeParams[4];
    float opticsParams[4];
    float audioStats[4];
    float colPrimary[4];
    float colSecondary[4];
    float colAccent[4];
    float bands[kBands];
    float peaks[kBands];
    float squares[32]; // 8 x float4
};
static_assert(sizeof(SceneCB) == 752);

struct alignas(16) KeycapGpu {
    float rect[4];
    float state[4];
    float extra[4];
};
static_assert(sizeof(KeycapGpu) == 48);

struct KeyLayoutItem {
    std::string code;
    float cx1920 = 0.0f, cy720 = 0.0f;
    float w1920 = 112.0f, h720 = 112.0f;
    float pressLevel = 0.0f;
    bool held = false;
};

struct RefractionWave {
    float x1920 = 0.0f, y720 = 0.0f;
    float age = 0.0f, maxAge = 0.95f;
    float strength = 1.0f;
};

struct ResonanceSquare {
    float gx = 24.0f, gy = 9.0f;
    float age = 0.0f, maxAge = 0.52f;
    float maxRadius = 4.0f;
};

struct LensMatrixApp {
    ID3D12Device *device = nullptr;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> psoBg, psoKeycap, psoBloomDown, psoBloomBlur, psoComposite;
    ComPtr<ID3D12DescriptorHeap> rtvHeap, srvHeap;
    UINT rtvStride = 0, srvStride = 0;
    std::array<ComPtr<ID3D12Resource>, 3> hdr{};
    ComPtr<ID3D12Resource> cbBuf, keyBuf;
    uint8_t *cbMapped = nullptr, *keyMapped = nullptr;
    uint32_t width = 0, height = 0, bloomW = 0, bloomH = 0;

    LensWasapiAudio audio;
    std::vector<KeyLayoutItem> keys;
    std::vector<RefractionWave> waves;
    std::vector<ResonanceSquare> squares;
    std::array<float, kBands> keyAudioInject{};
    std::mt19937 rng{20261227u};

    // Author Settings
    int displayMode = 0;
    int lensType = 0;
    float brightness = 1.20f;
    float bloomStrength = 0.45f;
    int colorPreset = 0;
    std::array<float, 3> customPrimary{46.0f / 255.0f, 98.0f / 255.0f, 1.0f};
    std::array<float, 3> customSecondary{1.0f, 112.0f / 255.0f, 68.0f / 255.0f};
    std::array<float, 3> customAccent{132.0f / 255.0f, 1.0f, 224.0f / 255.0f};
    float influenceRadius = 540.0f;
    float zoomAmplitude = 2.6f;
    float dispersion = 1.15f;
    float ribbonSpeed = 1.35f;
    float audioGain = 1.4f;
    bool autoGain = true;
    float audioSmoothing = 0.65f;
    float audioRefraction = 1.2f;
    float bgOpacity = 1.0f;
    float lensSize = 1.0f;
    float cornerRadius = 14.0f;
    float offsetX = 0.0f;
    float offsetY = 0.0f;

    double lastTime = -1.0;
    float flowPhase = 0.0f;
    float beatSquareCooldown = 0.0f;
    bool paused = false;

    static float srgbToLinear(float c) {
        return std::pow(std::clamp(c, 0.0f, 1.0f), 2.2f);
    }

    static std::array<float, 3> parseColor(const nlohmann::json &j, const char *key, std::array<float, 3> cur) {
        if (!j.contains(key) || !j.at(key).is_array() || j.at(key).size() != 3) return cur;
        std::array<float, 3> out = cur;
        for (size_t i = 0; i < 3; ++i) {
            out[i] = std::clamp(j.at(key).at(i).get<float>(), 0.0f, 255.0f) / 255.0f;
        }
        return out;
    }

    void configure(const char *text) {
        if (!text || !*text) return;
        auto j = nlohmann::json::parse(text);
        displayMode = std::clamp(j.value("displayMode", displayMode), 0, 2);
        lensType = std::clamp(j.value("lensType", lensType), 0, 2);
        brightness = std::clamp(j.value("brightness", 120.0f), 20.0f, 220.0f) / 100.0f;
        bloomStrength = std::clamp(j.value("bloomStrength", bloomStrength), 0.0f, 1.5f);
        colorPreset = std::clamp(j.value("colorPreset", colorPreset), 0, 3);
        customPrimary = parseColor(j, "colorPrimary", customPrimary);
        customSecondary = parseColor(j, "colorSecondary", customSecondary);
        customAccent = parseColor(j, "colorAccent", customAccent);
        influenceRadius = std::clamp(j.value("influenceRadius", influenceRadius), 120.0f, 1620.0f);
        zoomAmplitude = std::clamp(j.value("zoomAmplitude", zoomAmplitude), 0.5f, 5.0f);
        dispersion = std::clamp(j.value("dispersion", dispersion), 0.0f, 2.5f);
        ribbonSpeed = std::clamp(j.value("ribbonSpeed", ribbonSpeed), 0.1f, 3.5f);
        audioGain = std::clamp(j.value("audioGain", audioGain), 0.2f, 3.5f);
        autoGain = j.value("autoGain", autoGain);
        audioSmoothing = std::clamp(j.value("audioSmoothing", audioSmoothing), 0.1f, 0.9f);
        audioRefraction = std::clamp(j.value("audioRefraction", audioRefraction), 0.0f, 2.5f);
        bgOpacity = std::clamp(j.value("backgroundOpacity", 100.0f), 0.0f, 100.0f) / 100.0f;
        lensSize = std::clamp(j.value("lensSize", 100.0f), 75.0f, 115.0f) / 100.0f;
        cornerRadius = std::clamp(j.value("cornerRadius", cornerRadius), 2.0f, 26.0f);
        offsetX = std::clamp(j.value("offsetX", offsetX), -80.0f, 80.0f);
        offsetY = std::clamp(j.value("offsetY", offsetY), -60.0f, 60.0f);
    }

    bool loadLayout(const std::filesystem::path &packDir) {
        std::ifstream in(packDir / L"layout.json");
        if (!in) return false;
        auto data = nlohmann::json::parse(in);
        if (!data.contains("keys") || !data.at("keys").is_array()) return false;
        keys.clear();
        for (const auto &k : data.at("keys")) {
            if (keys.size() >= kMaxKeys) break;
            KeyLayoutItem item{};
            item.code = k.at("code").get<std::string>();
            item.cx1920 = k.at("centerPx").at("x").get<float>();
            item.cy720  = k.at("centerPx").at("y").get<float>();
            item.w1920  = k.at("sizePx").at("width").get<float>();
            item.h720   = k.at("sizePx").at("height").get<float>();
            keys.push_back(std::move(item));
        }
        return !keys.empty();
    }

    bool createUploadBuffer(size_t bytes, ComPtr<ID3D12Resource> &out, uint8_t **mapped) {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_UPLOAD;
        heap.CreationNodeMask = 1;
        heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        d.Width = static_cast<UINT64>((std::max<size_t>(256, bytes) + 255u) & ~size_t(255u));
        d.Height = 1; d.DepthOrArraySize = 1; d.MipLevels = 1; d.SampleDesc.Count = 1;
        d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&out)))) return false;
        const D3D12_RANGE empty{0, 0};
        return SUCCEEDED(out->Map(0, &empty, reinterpret_cast<void **>(mapped)));
    }

    D3D12_CPU_DESCRIPTOR_HANDLE rtv(uint32_t i) const {
        auto h = rtvHeap->GetCPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<SIZE_T>(i) * rtvStride;
        return h;
    }

    D3D12_GPU_DESCRIPTOR_HANDLE srv(uint32_t i) const {
        auto h = srvHeap->GetGPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<UINT64>(i) * srvStride;
        return h;
    }

    bool resize(uint32_t w, uint32_t h) {
        if (!w || !h) return false;
        if (w == width && h == height && hdr[0]) return true;
        const uint32_t bw = std::max(1u, (w + 3u) / 4u);
        const uint32_t bh = std::max(1u, (h + 3u) / 4u);

        std::array<ComPtr<ID3D12Resource>, 3> next{};
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = 1; heap.VisibleNodeMask = 1;
        for (uint32_t i = 0; i < 3; ++i) {
            D3D12_RESOURCE_DESC d{};
            d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            d.Width = (i == 0) ? w : bw;
            d.Height = (i == 0) ? h : bh;
            d.DepthOrArraySize = 1; d.MipLevels = 1; d.SampleDesc.Count = 1;
            d.Format = kHdrFormat;
            d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            D3D12_CLEAR_VALUE cv{}; cv.Format = kHdrFormat;
            if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d,
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &cv, IID_PPV_ARGS(&next[i])))) return false;
        }
        hdr = std::move(next);
        width = w; height = h; bloomW = bw; bloomH = bh;

        auto srvCpu = srvHeap->GetCPUDescriptorHandleForHeapStart();
        for (uint32_t i = 0; i < 3; ++i) {
            device->CreateRenderTargetView(hdr[i].Get(), nullptr, rtv(i));
            D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
            sd.Format = kHdrFormat;
            sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            sd.Texture2D.MipLevels = 1;
            device->CreateShaderResourceView(hdr[i].Get(), &sd, srvCpu);
            srvCpu.ptr += srvStride;
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC nil{};
        nil.Format = kHdrFormat;
        nil.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        nil.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        nil.Texture2D.MipLevels = 1;
        device->CreateShaderResourceView(nullptr, &nil, srvCpu);
        return true;
    }

    bool init(const A75Create12 &c) {
        device = c.device;
        const std::filesystem::path packDir(c.pack_dir);
        if (!loadLayout(packDir)) return false;
        configure(c.settings_json);

        std::array<D3D12_ROOT_PARAMETER, 4> params{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[0].Descriptor = {0, 0};
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[1].Constants = {1, 0, 4};
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 2, 0, 0, 0};
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[2].DescriptorTable = {1, &range};
        params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        params[3].Descriptor = {2, 0};
        params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

        D3D12_STATIC_SAMPLER_DESC samp{};
        samp.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        samp.AddressU = samp.AddressV = samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samp.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        samp.MaxLOD = D3D12_FLOAT32_MAX;
        samp.ShaderRegister = 0;
        samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_ROOT_SIGNATURE_DESC rsDesc{static_cast<UINT>(params.size()), params.data(), 1, &samp, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> rsBlob;
        if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, nullptr)) ||
            FAILED(device->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(), IID_PPV_ARGS(&root)))) {
            return false;
        }

        auto loadCso = [&](const wchar_t *name) {
            std::ifstream f(packDir / L"shaders" / name, std::ios::binary);
            return std::vector<char>(std::istreambuf_iterator<char>(f), {});
        };
        const auto sVs  = loadCso(L"ScreenVS.cso");
        const auto bgPs = loadCso(L"BackgroundPS.cso");
        const auto kVs  = loadCso(L"KeycapVS.cso");
        const auto kPs  = loadCso(L"KeycapPS.cso");
        const auto dnPs = loadCso(L"BloomDownPS.cso");
        const auto blPs = loadCso(L"BloomBlurPS.cso");
        const auto cpPs = loadCso(L"CompositePS.cso");

        auto makePso = [&](const std::vector<char> &vs, const std::vector<char> &ps, DXGI_FORMAT fmt, bool alphaBlend, ComPtr<ID3D12PipelineState> &out) -> bool {
            if (vs.empty() || ps.empty()) return false;
            D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
            d.pRootSignature = root.Get();
            d.VS = {vs.data(), vs.size()};
            d.PS = {ps.data(), ps.size()};
            d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            d.RasterizerState.DepthClipEnable = TRUE;
            auto &rt = d.BlendState.RenderTarget[0];
            rt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            if (alphaBlend) {
                rt.BlendEnable = TRUE;
                rt.SrcBlend = D3D12_BLEND_ONE;
                rt.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
                rt.BlendOp = D3D12_BLEND_OP_ADD;
                rt.SrcBlendAlpha = D3D12_BLEND_ONE;
                rt.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
                rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            }
            d.SampleMask = UINT_MAX;
            d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            d.NumRenderTargets = 1;
            d.RTVFormats[0] = fmt;
            d.SampleDesc.Count = 1;
            return SUCCEEDED(device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&out)));
        };

        if (!makePso(sVs, bgPs, kHdrFormat, false, psoBg) ||
            !makePso(kVs, kPs,  kHdrFormat, true,  psoKeycap) ||
            !makePso(sVs, dnPs, kHdrFormat, false, psoBloomDown) ||
            !makePso(sVs, blPs, kHdrFormat, false, psoBloomBlur) ||
            !makePso(sVs, cpPs, DXGI_FORMAT_R8G8B8A8_UNORM, false, psoComposite)) {
            return false;
        }

        D3D12_DESCRIPTOR_HEAP_DESC rd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 3, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        D3D12_DESCRIPTOR_HEAP_DESC sd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 4, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
        if (FAILED(device->CreateDescriptorHeap(&rd, IID_PPV_ARGS(&rtvHeap))) ||
            FAILED(device->CreateDescriptorHeap(&sd, IID_PPV_ARGS(&srvHeap)))) return false;
        rtvStride = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        srvStride = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        if (!createUploadBuffer(sizeof(SceneCB), cbBuf, &cbMapped) ||
            !createUploadBuffer(sizeof(KeycapGpu) * kMaxKeys, keyBuf, &keyMapped)) return false;
        if (!resize(c.width, c.height)) return false;

        audio.start();
        return true;
    }

    ~LensMatrixApp() {
        audio.stop();
        if (cbBuf && cbMapped) cbBuf->Unmap(0, nullptr);
        if (keyBuf && keyMapped) keyBuf->Unmap(0, nullptr);
    }

    void triggerKey(float nx, float ny, const std::string &code, bool isDown) {
        float px = nx * 1920.0f;
        float py = ny * 720.0f;
        bool matched = false;
        for (auto &k : keys) {
            if (!code.empty() && k.code == code) {
                if (isDown) {
                    k.pressLevel = 1.0f;
                    k.held = true;
                    px = k.cx1920;
                    py = k.cy720;
                } else {
                    k.held = false;
                }
                matched = true;
                break;
            }
        }
        if (!isDown) return;

        // If triggered by pointer or unmapped key, also light closest keycap
        if (!matched && !keys.empty()) {
            size_t bestIdx = 0;
            float bestD = 1e9f;
            for (size_t i = 0; i < keys.size(); ++i) {
                const float d = std::hypot(keys[i].cx1920 - px, keys[i].cy720 - py);
                if (d < bestD) { bestD = d; bestIdx = i; }
            }
            if (bestD < 110.0f) keys[bestIdx].pressLevel = 1.0f;
        }

        const bool isSpace = (code == "Space");
        if (waves.size() < 12) {
            waves.push_back({px, py, 0.0f, isSpace ? 1.15f : 0.85f, isSpace ? 1.45f : 1.0f});
        } else {
            waves.erase(waves.begin());
            waves.push_back({px, py, 0.0f, isSpace ? 1.15f : 0.85f, isSpace ? 1.45f : 1.0f});
        }

        // Spawn quantized Octave resonance square frame at keycap grid position
        const float gx = std::clamp(std::floor((px / 1920.0f) * 48.0f), 1.0f, 46.0f);
        const float gy = std::clamp(std::floor((py / 720.0f) * 18.0f), 1.0f, 16.0f);
        if (squares.size() >= 8) squares.erase(squares.begin());
        squares.push_back({gx, gy, 0.0f, 0.48f, isSpace ? 6.0f : 3.5f});

        // Inject crisp localized audio impulse into the column under this keycap
        const int center = std::clamp(static_cast<int>((px / 1920.0f) * (kBands - 1)), 0, static_cast<int>(kBands - 1));
        const int span = isSpace ? 8 : 2;
        for (int d = -span; d <= span; ++d) {
            const int idx = center + d;
            if (idx >= 0 && idx < static_cast<int>(kBands)) {
                const float fall = std::exp(-static_cast<float>(d * d) / (isSpace ? 18.0f : 2.2f));
                keyAudioInject[idx] = std::min(1.4f, keyAudioInject[idx] + fall * 0.65f);
            }
        }
    }

    static void transition(ID3D12GraphicsCommandList *cmd, ID3D12Resource *res, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) {
        D3D12_RESOURCE_BARRIER v{};
        v.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        v.Transition = {res, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, a, b};
        cmd->ResourceBarrier(1, &v);
    }

    static void setViewport(ID3D12GraphicsCommandList *cmd, uint32_t w, uint32_t h) {
        const D3D12_VIEWPORT vp{0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
        const D3D12_RECT rc{0, 0, static_cast<LONG>(w), static_cast<LONG>(h)};
        cmd->RSSetViewports(1, &vp);
        cmd->RSSetScissorRects(1, &rc);
    }

    void runFilter(ID3D12GraphicsCommandList *cmd, ID3D12PipelineState *pso, uint32_t srcI, uint32_t dstI, const float p[4]) {
        transition(cmd, hdr[dstI].Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        const auto rt = rtv(dstI);
        cmd->OMSetRenderTargets(1, &rt, FALSE, nullptr);
        cmd->SetPipelineState(pso);
        cmd->SetGraphicsRoot32BitConstants(1, 4, p, 0);
        cmd->SetGraphicsRootDescriptorTable(2, srv(srcI));
        cmd->DrawInstanced(3, 1, 0, 0);
        transition(cmd, hdr[dstI].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }

    bool renderFrame(const A75Frame12 &f) {
        if (!resize(f.width, f.height)) return false;
        const float dt = (lastTime < 0.0) ? 0.016f : static_cast<float>(std::clamp(f.seconds - lastTime, 0.001, 0.05));
        lastTime = f.seconds;

        LensWasapiAudio::Snapshot snap{};
        audio.read(snap, dt, audioGain, audioSmoothing, autoGain);
        const float t = static_cast<float>(f.seconds);

        if (!paused) {
            flowPhase += dt * ribbonSpeed * (1.0f + snap.bass * 0.45f);
            beatSquareCooldown = std::max(0.0f, beatSquareCooldown - dt);

            // Auto-spawn crisp octave square resonance frames on musical beat hits!
            if (snap.hasSignal && snap.beatFlux > 0.35f && beatSquareCooldown <= 0.0f) {
                size_t peakCol = 0;
                float peakVal = 0.0f;
                for (size_t i = 0; i < kBands; ++i) {
                    if (snap.bands[i] > peakVal) { peakVal = snap.bands[i]; peakCol = i; }
                }
                const float gx = std::clamp(std::floor((static_cast<float>(peakCol) / static_cast<float>(kBands)) * 48.0f), 2.0f, 45.0f);
                const float gy = std::clamp(17.0f - std::floor(peakVal * 15.0f), 2.0f, 15.0f);
                if (squares.size() >= 8) squares.erase(squares.begin());
                squares.push_back({gx, gy, 0.0f, 0.45f, 3.2f});
                beatSquareCooldown = 0.16f;
            }

            // Update keystroke refraction waves
            size_t wWrite = 0;
            for (auto &w : waves) {
                w.age += dt;
                if (w.age < w.maxAge) waves[wWrite++] = w;
            }
            waves.resize(wWrite);

            // Update resonance squares
            size_t sWrite = 0;
            for (auto &sq : squares) {
                sq.age += dt;
                if (sq.age < sq.maxAge) squares[sWrite++] = sq;
            }
            squares.resize(sWrite);

            // Decay key press glow & key audio injections
            for (auto &k : keys) {
                if (k.held) k.pressLevel = std::min(1.0f, k.pressLevel + dt * 8.0f);
                else k.pressLevel *= std::exp(-dt * 4.8f);
            }
            for (float &v : keyAudioInject) v *= std::exp(-dt * 6.5f);
        }

        // Elegant standby breathing if desktop is silent
        if (!snap.hasSignal) {
            for (size_t i = 0; i < kBands; ++i) {
                const float u = static_cast<float>(i) / static_cast<float>(kBands - 1);
                const float idle = 0.09f + 0.075f * std::sin(u * 9.5f - t * 2.1f) * std::cos(u * 4.8f + t * 1.1f);
                snap.bands[i] = std::max(snap.bands[i], std::max(0.03f, idle));
                snap.peaks[i] = std::max(snap.peaks[i], snap.bands[i] + 0.03f);
            }
        }
        for (size_t i = 0; i < kBands; ++i) {
            snap.bands[i] = std::min(1.48f, snap.bands[i] + keyAudioInject[i]);
            snap.peaks[i] = std::max(snap.peaks[i], snap.bands[i]);
        }

        // Resolve 3-color designer palette in linear light
        std::array<float, 3> c1, c2, c3;
        if (colorPreset == 1) {
            c1 = {0.02f, 0.72f, 1.0f}; c2 = {1.0f, 0.25f, 0.08f}; c3 = {0.10f, 1.0f, 0.42f};
        } else if (colorPreset == 2) {
            c1 = {0.06f, 0.96f, 0.58f}; c2 = {0.58f, 0.22f, 1.0f}; c3 = {0.10f, 0.85f, 1.0f};
        } else if (colorPreset == 3) {
            c1 = customPrimary; c2 = customSecondary; c3 = customAccent;
        } else {
            // Iconic 透镜列阵 Ultramarine + Coral Orange + Mint Glow!
            c1 = {46.0f / 255.0f, 98.0f / 255.0f, 1.0f};
            c2 = {1.0f, 112.0f / 255.0f, 68.0f / 255.0f};
            c3 = {132.0f / 255.0f, 1.0f, 224.0f / 255.0f};
        }

        SceneCB cb{};
        cb.display[0] = static_cast<float>(width);
        cb.display[1] = static_cast<float>(height);
        cb.display[2] = t;
        cb.display[3] = flowPhase;
        cb.modeParams[0] = static_cast<float>(displayMode);
        cb.modeParams[1] = static_cast<float>(lensType);
        cb.modeParams[2] = brightness;
        cb.modeParams[3] = cornerRadius * (static_cast<float>(height) / 720.0f);
        cb.opticsParams[0] = zoomAmplitude;
        cb.opticsParams[1] = dispersion;
        cb.opticsParams[2] = audioRefraction;
        cb.opticsParams[3] = bgOpacity;
        cb.audioStats[0] = snap.bass;
        cb.audioStats[1] = snap.mid;
        cb.audioStats[2] = snap.treble;
        cb.audioStats[3] = snap.beatFlux;
        for (int i = 0; i < 3; ++i) {
            cb.colPrimary[i]   = srgbToLinear(c1[i]);
            cb.colSecondary[i] = srgbToLinear(c2[i]);
            cb.colAccent[i]    = srgbToLinear(c3[i]);
        }
        cb.colPrimary[3] = static_cast<float>(colorPreset);
        cb.colSecondary[3] = snap.hasSignal ? 1.0f : 0.0f;
        std::memcpy(cb.bands, snap.bands.data(), sizeof(cb.bands));
        std::memcpy(cb.peaks, snap.peaks.data(), sizeof(cb.peaks));
        for (size_t i = 0; i < 8; ++i) {
            if (i < squares.size()) {
                const auto &sq = squares[i];
                const float u = sq.age / sq.maxAge;
                cb.squares[i * 4 + 0] = sq.gx;
                cb.squares[i * 4 + 1] = sq.gy;
                cb.squares[i * 4 + 2] = 0.5f + u * sq.maxRadius;
                cb.squares[i * 4 + 3] = std::pow(std::max(0.0f, 1.0f - u), 1.3f);
            }
        }
        std::memcpy(cbMapped, &cb, sizeof(cb));

        // Build 84 per-keycap optical GPU instances from exact layout.json!
        const float sx = static_cast<float>(width) / 1920.0f;
        const float sy = static_cast<float>(height) / 720.0f;
        std::array<KeycapGpu, kMaxKeys> gpuKeys{};
        const uint32_t keyCount = static_cast<uint32_t>(std::min(keys.size(), kMaxKeys));

        for (uint32_t i = 0; i < keyCount; ++i) {
            const auto &k = keys[i];
            const float cx = (k.cx1920 + offsetX) * sx;
            const float cy = (k.cy720  + offsetY) * sy;
            const float kw = k.w1920 * lensSize * sx;
            const float kh = k.h720  * lensSize * sy;

            // Sample live audio band directly beneath this keycap's horizontal center!
            const float colU = std::clamp(k.cx1920 / 1920.0f, 0.0f, 0.999f);
            const size_t bIdx = std::min<size_t>(kBands - 1, static_cast<size_t>(colU * kBands));
            const float audioLv = snap.bands[bIdx];

            // Accumulate keystroke refraction wave zoom & directional tilt across neighboring keys!
            float waveZoom = 0.0f, tiltX = 0.0f, tiltY = 0.0f;
            for (const auto &w : waves) {
                const float dx = k.cx1920 - w.x1920;
                const float dy = k.cy720  - w.y720;
                const float dist = std::hypot(dx, dy);
                if (dist > influenceRadius * 1.35f) continue;
                const float u = w.age / w.maxAge;
                const float front = u * influenceRadius;
                const float bandW = std::max(140.0f, influenceRadius * 0.28f);
                const float ring = std::exp(-std::pow((dist - front) / bandW, 2.0));
                const float env = std::pow(std::max(0.0f, 1.0f - u), 1.35f) * w.strength;
                const float spatialFade = std::max(0.0f, 1.0f - dist / (influenceRadius * 1.35f));
                const float mag = ring * env * spatialFade;
                waveZoom += mag * zoomAmplitude;
                if (dist > 1.0f) {
                    tiltX += (dx / dist) * mag * 0.65f;
                    tiltY += (dy / dist) * mag * 0.65f;
                }
            }

            auto &g = gpuKeys[i];
            g.rect[0] = cx;
            g.rect[1] = cy;
            g.rect[2] = kw;
            g.rect[3] = kh;
            g.state[0] = k.pressLevel;
            g.state[1] = std::min(6.0f, waveZoom);
            g.state[2] = audioLv;
            g.state[3] = std::clamp(tiltX, -1.5f, 1.5f);
            g.extra[0] = std::clamp(tiltY, -1.5f, 1.5f);
            g.extra[1] = std::fmod(static_cast<float>(i) * 0.6180339f, 1.0f);
            g.extra[2] = colU;
            g.extra[3] = k.held ? 1.0f : 0.0f;
        }
        std::memcpy(keyMapped, gpuKeys.data(), keyCount * sizeof(KeycapGpu));

        auto *cmd = f.commands;
        cmd->SetGraphicsRootSignature(root.Get());
        cmd->SetGraphicsRootConstantBufferView(0, cbBuf->GetGPUVirtualAddress());
        cmd->SetGraphicsRootShaderResourceView(3, keyBuf->GetGPUVirtualAddress());
        ID3D12DescriptorHeap *heaps[] = {srvHeap.Get()};
        cmd->SetDescriptorHeaps(1, heaps);
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        // Pass 1: Background/Matrix + 84 Instanced Keycap Glass Lenses -> hdr[0]
        transition(cmd, hdr[0].Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        const auto rt0 = rtv(0);
        cmd->OMSetRenderTargets(1, &rt0, FALSE, nullptr);
        setViewport(cmd, width, height);
        cmd->SetPipelineState(psoBg.Get());
        cmd->DrawInstanced(3, 1, 0, 0);

        if (keyCount > 0) {
            cmd->SetPipelineState(psoKeycap.Get());
            cmd->DrawInstanced(6, keyCount, 0, 0);
        }
        transition(cmd, hdr[0].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        // Pass 2: Restrained High-Threshold Optical Highlight Bloom (keeps gaps razor crisp!)
        setViewport(cmd, bloomW, bloomH);
        const float pDown[4] = {1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height), 0.90f, 1.0f};
        runFilter(cmd, psoBloomDown.Get(), 0, 1, pDown);
        const float pH1[4] = {1.05f / static_cast<float>(bloomW), 0.0f, 0.0f, 0.0f};
        const float pV1[4] = {0.0f, 1.05f / static_cast<float>(bloomH), 0.0f, 0.0f};
        runFilter(cmd, psoBloomBlur.Get(), 1, 2, pH1);
        runFilter(cmd, psoBloomBlur.Get(), 2, 1, pV1);
        const float pH2[4] = {1.90f / static_cast<float>(bloomW), 0.0f, 0.0f, 0.0f};
        const float pV2[4] = {0.0f, 1.90f / static_cast<float>(bloomH), 0.0f, 0.0f};
        runFilter(cmd, psoBloomBlur.Get(), 1, 2, pH2);
        runFilter(cmd, psoBloomBlur.Get(), 2, 1, pV2);

        // Pass 3: ACES Filmic Composite + Strict Premultiplied Alpha -> Host RTV
        cmd->OMSetRenderTargets(1, &f.rtv, FALSE, nullptr);
        setViewport(cmd, width, height);
        const float pComp[4] = {1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height), bloomStrength, 1.05f};
        cmd->SetGraphicsRoot32BitConstants(1, 4, pComp, 0);
        cmd->SetGraphicsRootDescriptorTable(2, srv(0));
        cmd->SetPipelineState(psoComposite.Get());
        cmd->DrawInstanced(3, 1, 0, 0);
        return true;
    }
};

void *__cdecl create(const A75Create12 *c) noexcept {
    try {
        if (!c || c->size < sizeof(*c) || !c->device || !c->pack_dir) return nullptr;
        auto app = std::make_unique<LensMatrixApp>();
        return app->init(*c) ? app.release() : nullptr;
    } catch (...) {
        return nullptr;
    }
}

void __cdecl onEvent(void *ptr, const A75Event *e) noexcept {
    if (!ptr || !e || e->size < sizeof(*e)) return;
    auto &app = *static_cast<LensMatrixApp *>(ptr);
    try {
        switch (e->type) {
        case A75_KEY_DOWN:
            if (!app.paused) app.triggerKey(e->x, e->y, e->code ? e->code : "", true);
            break;
        case A75_KEY_UP:
            app.triggerKey(e->x, e->y, e->code ? e->code : "", false);
            break;
        case A75_POINTER_DOWN:
            if (!app.paused) app.triggerKey(e->x, e->y, "", true);
            break;
        case A75_SETTINGS:
            app.configure(e->settings_json);
            break;
        case A75_PAUSE:
            app.paused = true;
            break;
        case A75_RESUME:
            app.paused = false;
            app.lastTime = -1.0;
            break;
        case A75_INPUT_RESET:
            for (auto &k : app.keys) k.held = false;
            break;
        }
    } catch (...) {}
}

int32_t __cdecl render(void *ptr, const A75Frame12 *f) noexcept {
    if (!ptr || !f || f->size < sizeof(*f) || !f->commands || !f->width || !f->height) return -2;
    auto &app = *static_cast<LensMatrixApp *>(ptr);
    if (!app.renderFrame(*f)) return -2;
    return app.paused ? -1 : 0;
}

void __cdecl destroy(void *ptr) noexcept {
    delete static_cast<LensMatrixApp *>(ptr);
}

} // namespace

extern "C" const A75Wallpaper12 *__cdecl Action75GetWallpaper12(uint32_t abi) {
    static const A75Wallpaper12 api{sizeof(api), ACTION75_WALLPAPER_ABI12, create, onEvent, render, destroy, nullptr};
    return abi == api.abi ? &api : nullptr;
}

// MECHA COLLECTION — shared Action75 Wallpaper native author plugin (ABI 1, D3D11)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define ACTION75_WALLPAPER_EXPORTS
#include "Action75Wallpaper.h"

#include <nlohmann/json.hpp>
#include <windows.h>
#include <initguid.h>
#include "audio_tap.h"
#include "audio_spectrum.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace {

struct F4 {
    float x, y, z, w;
};

struct alignas(16) FrameConstants {
    F4 g[8];
    F4 aC[4];
    F4 aBG[2];
    F4 bC[4];
    F4 bBG[2];
    F4 pulseA[16];
    F4 pulseB[16];
    F4 holdA[8];
    F4 holdB[8];
    F4 peaksA[4];
    F4 fparams;
};
static_assert(sizeof(FrameConstants) == 73 * 16, "constant buffer layout drifted from the shaders");
static_assert(sizeof(F4) == 16, "F4 must match HLSL float4");

std::vector<char> readBinaryFile(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    in.seekg(0, std::ios::end);
    const std::streamoff length = in.tellg();
    if (length <= 0 || length > 16 * 1024 * 1024) return {};
    in.seekg(0, std::ios::beg);
    std::vector<char> data(static_cast<size_t>(length));
    in.read(data.data(), length);
    if (!in) return {};
    return data;
}

struct Settings {
    int moodPalette = 0;
    float sceneBrightness = 1.0f;
    float motionSpeed = 1.0f;
    bool heatColorEnabled = true;
    bool fieldEnabled = true;
    float fieldBrightness = 1.0f;
    float fieldResponse = 1.0f;
    bool burstEnabled = true;
    int burstStyle = 0;
    float burstBrightness = 1.0f;
    float burstReach = 1.0f;
    float burstSpeed = 1.0f;
    bool holdEnabled = true;
    float holdBrightness = 1.0f;
    float holdChargeTime = 0.55f;
    float holdPower = 1.0f;
    bool overdriveEnabled = true;
    float overdrivePower = 1.0f;
    int overdriveThreshold = 6;
    float overdriveWindow = 1.35f;
    bool audioEnabled = true;
    float audioGain = 1.0f;
    float audioTail = 1.0f;
    // 1.2 LENS PICKUP glass controls (existing constant buffer slots re-used: g5.w, g6.w, g7.xy)
    float lensPolish = 1.0f;
    float lensChroma = 1.0f;
    float lensBeam = 1.0f;
    float lensRipple = 1.0f;
    // 1.2.2 spectrum towers & peak lamps
    bool peakEnabled = true;
    float peakBrightness = 1.0f;
    float peakHold = 0.35f;
};

struct Pulse {
    bool used = false;
    double start = 0.0;
    float x = 0.0f, y = 0.0f;
    float strength = 0.0f;
    float seed = 0.0f;
    int kind = 0;
};

struct Hold {
    bool used = false;
    std::string code;
    double start = 0.0;
    float x = 0.0f, y = 0.0f;
    float seed = 0.0f;
};

class PrismRift {
public:
    PrismRift() = default;
    PrismRift(const PrismRift &) = delete;
    PrismRift &operator=(const PrismRift &) = delete;

    ~PrismRift() {
        audioTap_.stop();
        releaseCom(sampler_);
        releaseCom(backgroundView_);
        releaseCom(backgroundTexture_);
        releaseCom(vertexShader_);
        releaseCom(pixelShader_);
        releaseCom(constantBuffer_);
        releaseCom(rasterizer_);
        releaseCom(context_);
        releaseCom(device_);
    }

    bool initialize(const A75Create &cfg) {
        device_ = cfg.device;
        context_ = cfg.context;
        if (device_) device_->AddRef();
        if (context_) context_->AddRef();
        configure(cfg.settings_json);

        const std::filesystem::path shaderDir = std::filesystem::path(cfg.pack_dir) / L"shaders";
        const std::vector<char> vsBytes = readBinaryFile(shaderDir / L"rift-vs.cso");
        const std::vector<char> psBytes = readBinaryFile(shaderDir / L"rift-ps.cso");
        if (vsBytes.empty() || psBytes.empty()) return false;
        if (FAILED(device_->CreateVertexShader(vsBytes.data(), vsBytes.size(), nullptr, &vertexShader_)))
            return false;
        if (FAILED(device_->CreatePixelShader(psBytes.data(), psBytes.size(), nullptr, &pixelShader_)))
            return false;

        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.FrontCounterClockwise = FALSE;
        rd.DepthClipEnable = FALSE;
        rd.ScissorEnable = FALSE;
        rd.MultisampleEnable = FALSE;
        rd.AntialiasedLineEnable = FALSE;
        if (FAILED(device_->CreateRasterizerState(&rd, &rasterizer_))) return false;

        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = sizeof(FrameConstants);
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device_->CreateBuffer(&bd, nullptr, &constantBuffer_))) return false;

        // Optional 1920x720 RGBA8 visual layer. Image packs use it as the full-bleed scene;
        // procedural packs use it as a transparent HUD overlay.
        const std::vector<char> backgroundBytes =
            readBinaryFile(std::filesystem::path(cfg.pack_dir) / L"background.raw");
        if (!backgroundBytes.empty()) {
            if (backgroundBytes.size() != 1920u * 720u * 4u) return false;
            D3D11_TEXTURE2D_DESC td{};
            td.Width = 1920;
            td.Height = 720;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_IMMUTABLE;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA initial{};
            initial.pSysMem = backgroundBytes.data();
            initial.SysMemPitch = 1920u * 4u;
            if (FAILED(device_->CreateTexture2D(&td, &initial, &backgroundTexture_))) return false;
            D3D11_SHADER_RESOURCE_VIEW_DESC view{};
            view.Format = td.Format;
            view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            view.Texture2D.MipLevels = 1;
            if (FAILED(device_->CreateShaderResourceView(backgroundTexture_, &view, &backgroundView_)))
                return false;
            D3D11_SAMPLER_DESC sampler{};
            sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
            sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            sampler.MaxAnisotropy = 1;
            sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
            sampler.MaxLOD = FLT_MAX;
            if (FAILED(device_->CreateSamplerState(&sampler, &sampler_))) return false;
        }
        // Open WASAPI loopback on the default render endpoint. The capture thread is independent
        // from rendering; if there is no audio device the audio arrays simply stay at zero.
        audioTap_.start();
        return true;
    }

    void configure(const char *payload) {
        if (!payload) return;
        try {
            const nlohmann::json values = nlohmann::json::parse(payload, nullptr, false);
            if (!values.is_object()) return;
            const auto readFloat = [&](const char *key, float lo, float hi, float &target) {
                const auto it = values.find(key);
                if (it != values.end() && it->is_number())
                    target = static_cast<float>(std::clamp(it->get<double>(), double(lo), double(hi)));
            };
            const auto readInt = [&](const char *key, int lo, int hi, int &target) {
                const auto it = values.find(key);
                if (it != values.end() && it->is_number())
                    target = std::clamp(static_cast<int>(std::lround(it->get<double>())), lo, hi);
            };
            const auto readBool = [&](const char *key, bool &target) {
                const auto it = values.find(key);
                if (it != values.end() && it->is_boolean()) target = it->get<bool>();
            };

            readInt("moodPalette", 0, 3, settings_.moodPalette);
            readFloat("sceneBrightness", 0.0f, 2.0f, settings_.sceneBrightness);
            readFloat("motionSpeed", 0.0f, 2.0f, settings_.motionSpeed);
            readBool("heatColorEnabled", settings_.heatColorEnabled);
            readBool("fieldEnabled", settings_.fieldEnabled);
            readFloat("fieldBrightness", 0.0f, 2.0f, settings_.fieldBrightness);
            readFloat("fieldResponse", 0.0f, 2.0f, settings_.fieldResponse);
            readBool("burstEnabled", settings_.burstEnabled);
            readInt("burstStyle", 0, 3, settings_.burstStyle);
            readFloat("burstBrightness", 0.0f, 2.0f, settings_.burstBrightness);
            readFloat("burstReach", 0.45f, 1.80f, settings_.burstReach);
            readFloat("burstSpeed", 0.35f, 2.20f, settings_.burstSpeed);

            readBool("holdEnabled", settings_.holdEnabled);
            readFloat("holdBrightness", 0.0f, 2.0f, settings_.holdBrightness);
            readFloat("holdChargeTime", 0.20f, 1.50f, settings_.holdChargeTime);
            readFloat("holdPower", 0.40f, 2.00f, settings_.holdPower);

            readBool("overdriveEnabled", settings_.overdriveEnabled);
            readFloat("overdrivePower", 0.40f, 2.00f, settings_.overdrivePower);
            readInt("overdriveThreshold", 3, 16, settings_.overdriveThreshold);
            readFloat("overdriveWindow", 0.50f, 2.50f, settings_.overdriveWindow);
            readBool("audioEnabled", settings_.audioEnabled);
            readFloat("audioGain", 0.2f, 3.0f, settings_.audioGain);
            readFloat("audioTail", 0.25f, 2.0f, settings_.audioTail);
            readFloat("lensPolish", 0.0f, 2.0f, settings_.lensPolish);
            readFloat("lensChroma", 0.0f, 2.0f, settings_.lensChroma);
            readFloat("lensBeam", 0.0f, 2.0f, settings_.lensBeam);
            readFloat("lensRipple", 0.0f, 2.0f, settings_.lensRipple);
            readBool("peakEnabled", settings_.peakEnabled);
            readFloat("peakBrightness", 0.0f, 2.0f, settings_.peakBrightness);
            readFloat("peakHold", 0.05f, 1.50f, settings_.peakHold);
        } catch (...) {
            // Settings events must never tear down the wallpaper instance.
        }
    }

    void onEvent(const A75Event &e) {
        if (e.type == A75_SETTINGS) {
            configure(e.settings_json);
            return;
        }
        if (e.type == A75_PAUSE) {
            if (!paused_) {
                paused_ = true;
                pauseStart_ = e.seconds;
            }
            return;
        }
        if (e.type == A75_RESUME) {
            if (paused_ && pauseStart_ > -1e20) {
                const double delta = std::max(0.0, e.seconds - pauseStart_);
                if (timeOrigin_ > -1e20) timeOrigin_ += delta;
                for (Pulse &p : pulses_) if (p.used) p.start += delta;
                for (Hold &h : holds_) if (h.used) h.start += delta;
                for (double &t : hitTimes_) t += delta;
                if (overdriveStart_ > -1e20) overdriveStart_ += delta;
                if (heatAt_ > -1e20) heatAt_ += delta;
            }
            paused_ = false;
            pauseStart_ = -1e20;
            return;
        }
        if (e.type == A75_INPUT_RESET) {
            for (Hold &h : holds_) {
                h.used = false;
                h.code.clear();
            }
            hitTimes_.clear();
            heat_ = 0.0;
            heatAt_ = -1e30;
            return;
        }
        if (paused_) return;
        if (e.type != A75_KEY_DOWN && e.type != A75_KEY_UP) return;

        const double now = e.seconds;
        const std::string code = e.code ? e.code : "";
        if (e.type == A75_KEY_DOWN) {
            // Ignore auto-repeat while the same physical key is still down.
            if (findHold(code) >= 0) return;
            const float nx = std::clamp(e.x, 0.0f, 1.0f);
            const float ny = std::clamp(e.y, 0.0f, 1.0f);
            addHold(now, nx, ny, code);
            // Every new physical key hit feeds the pickup's heat envelope. It decays
            // continuously while the user pauses, so colour follows typing tempo rather
            // than a single combo window.
            updateHeat(now);
            heat_ = std::min(1.15, heat_ + 0.26);

            if (settings_.burstEnabled) addPulse(now, nx, ny, 0, 1.0f);

            if (settings_.overdriveEnabled) {
                pruneHits(now);
                hitTimes_.push_back(now);
                if (static_cast<int>(hitTimes_.size()) >= settings_.overdriveThreshold) {
                    hitTimes_.clear();
                    overdriveStart_ = now;
                    addPulse(now, nx, ny, 2, 1.0f + 0.35f * settings_.overdrivePower);
                }
            }
            timeOrigin_ = timeOrigin_ < -1e20 ? now : timeOrigin_;
        } else {
            const int index = findHold(code);
            if (index < 0) return;
            Hold &held = holds_[static_cast<size_t>(index)];
            const double duration = std::max(0.0, now - held.start);
            const float x = held.x, y = held.y;
            held.used = false;
            held.code.clear();
            if (settings_.holdEnabled && duration >= settings_.holdChargeTime) {
                const float extra = static_cast<float>(std::clamp(
                    (duration - settings_.holdChargeTime) / std::max(settings_.holdChargeTime, 0.05f),
                    0.0, 1.0));
                const float strength = 0.92f + settings_.holdPower * (0.28f + 0.10f * extra);
                addPulse(now, x, y, 1, strength);
            }
        }
    }

    int32_t render(const A75Frame &frame) {
        if (!frame.target || !frame.width || !frame.height || frame.width > 16384 || frame.height > 16384)
            return -2;
        if (paused_) return -1;

        const double now = frame.seconds;
        if (timeOrigin_ < -1e20) timeOrigin_ = now;
        const float relTime = static_cast<float>(std::max(0.0, now - timeOrigin_));
        pruneHits(now);
        updateHeat(now);
        spectrum_.update(audioTap_, settings_.audioEnabled, settings_.audioGain, settings_.audioTail,
                         settings_.peakHold, now);
        const float heat = std::clamp(static_cast<float>(heat_), 0.0f, 1.15f);

        int livePulses = 0;
        for (const Pulse &p : pulses_) if (pulseAlive(p, now)) ++livePulses;
        bool liveHolds = false;
        if (settings_.holdEnabled) {
            for (const Hold &h : holds_) if (h.used) { liveHolds = true; break; }
        }
        const float charge = settings_.overdriveEnabled
            ? std::clamp(static_cast<float>(hitTimes_.size()) /
                         static_cast<float>(std::max(settings_.overdriveThreshold, 1)), 0.0f, 1.0f)
            : 0.0f;
        float overdrive = 0.0f;
        if (settings_.overdriveEnabled && overdriveStart_ > -1e20) {
            overdrive = std::clamp(static_cast<float>(1.0 - (now - overdriveStart_) / 2.6), 0.0f, 1.0f);
        }

        const bool visualActivity = settings_.motionSpeed > 0.0001f || livePulses > 0 || liveHolds ||
                                    overdrive > 0.0001f || charge > 0.0001f ||
                                    (settings_.heatColorEnabled && heat_ > 0.002);

        const float width = static_cast<float>(frame.width);
        const float height = static_cast<float>(frame.height);
        const float aspect = width / height;
        FrameConstants c{};
        c.g[0] = F4{width, height, relTime, aspect};
        c.g[1] = F4{static_cast<float>(settings_.moodPalette),
                    static_cast<float>(settings_.burstStyle),
                    settings_.burstEnabled ? 1.0f : 0.0f,
                    settings_.fieldEnabled ? 1.0f : 0.0f};
        c.g[2] = F4{settings_.sceneBrightness, settings_.motionSpeed, settings_.fieldBrightness,
                    settings_.burstBrightness};
        c.g[3] = F4{settings_.burstReach, settings_.burstSpeed, charge, overdrive};
        c.g[4] = F4{settings_.holdEnabled ? 1.0f : 0.0f, settings_.holdChargeTime,
                    settings_.holdPower, settings_.holdBrightness};
        c.g[5] = F4{settings_.fieldResponse, settings_.overdrivePower,
                    backgroundView_ ? 1.0f : 0.0f, settings_.lensPolish};
        c.g[6] = F4{settings_.overdriveEnabled ? 1.0f : 0.0f, heat,
                    settings_.heatColorEnabled ? 1.0f : 0.0f, settings_.lensChroma};
        c.g[7] = F4{settings_.lensRipple, settings_.lensBeam, spectrum_.level,
                    audioTap_.connected() ? 1.0f : 0.0f};
        // Unused generic colour arrays are repurposed for audio: aC carries 16 smoothed bands,
        // aBG + bC + bBG carry the 32-point oscilloscope trace (see the pickup shader).
        for (int b = 0; b < 4; ++b) {
            c.aC[b] = F4{spectrum_.bands[b * 4], spectrum_.bands[b * 4 + 1],
                         spectrum_.bands[b * 4 + 2], spectrum_.bands[b * 4 + 3]};
        }
        c.aBG[0] = F4{spectrum_.wave[0], spectrum_.wave[1], spectrum_.wave[2], spectrum_.wave[3]};
        c.aBG[1] = F4{spectrum_.wave[4], spectrum_.wave[5], spectrum_.wave[6], spectrum_.wave[7]};
        for (int b = 0; b < 4; ++b) {
            c.bC[b] = F4{spectrum_.wave[8 + b * 4], spectrum_.wave[9 + b * 4],
                         spectrum_.wave[10 + b * 4], spectrum_.wave[11 + b * 4]};
        }
        c.bBG[0] = F4{spectrum_.wave[24], spectrum_.wave[25], spectrum_.wave[26], spectrum_.wave[27]};
        c.bBG[1] = F4{spectrum_.wave[28], spectrum_.wave[29], spectrum_.wave[30], spectrum_.wave[31]};

        for (size_t i = 0; i < pulses_.size(); ++i) {
            const Pulse &p = pulses_[i];
            if (!pulseAlive(p, now)) {
                c.pulseA[i] = F4{0.0f, 0.0f, 0.0f, 0.0f};
                c.pulseB[i] = F4{0.0f, 0.0f, 0.0f, 0.0f};
                continue;
            }
            const float age = std::max(0.0f, static_cast<float>(now - p.start));
            c.pulseA[i] = F4{(p.x - 0.5f) * aspect, p.y - 0.5f, age, p.strength};
            c.pulseB[i] = F4{p.seed, static_cast<float>(p.kind), 0.0f, 0.0f};
        }
        for (size_t i = 0; i < holds_.size(); ++i) {
            const Hold &h = holds_[i];
            if (!h.used) {
                c.holdA[i] = F4{0.0f, 0.0f, 0.0f, 0.0f};
                c.holdB[i] = F4{0.0f, 0.0f, 0.0f, 0.0f};
                continue;
            }
            const float age = std::max(0.0f, static_cast<float>(now - h.start));
            c.holdA[i] = F4{(h.x - 0.5f) * aspect, h.y - 0.5f, age, 1.0f};
            c.holdB[i] = F4{h.seed, 0.0f, 0.0f, 0.0f};
        }
        // 1.2.2: peak-hold lamps for the 16 spectrum towers + their settings
        for (int b = 0; b < 4; ++b) {
            c.peaksA[b] = F4{spectrum_.peaks[b * 4], spectrum_.peaks[b * 4 + 1],
                             spectrum_.peaks[b * 4 + 2], spectrum_.peaks[b * 4 + 3]};
        }
        c.fparams = F4{settings_.peakEnabled ? 1.0f : 0.0f, settings_.peakBrightness,
                       settings_.peakHold, 0.0f};

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context_->Map(constantBuffer_, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)) || !mapped.pData)
            return -2;
        std::memcpy(mapped.pData, &c, sizeof(c));
        context_->Unmap(constantBuffer_, 0);

        ID3D11RenderTargetView *rtv = frame.target;
        D3D11_VIEWPORT viewport{0.0f, 0.0f, width, height, 0.0f, 1.0f};
        context_->OMSetRenderTargets(1, &rtv, nullptr);
        context_->RSSetViewports(1, &viewport);
        context_->RSSetState(rasterizer_);
        context_->IASetInputLayout(nullptr);
        context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context_->VSSetShader(vertexShader_, nullptr, 0);
        context_->PSSetShader(pixelShader_, nullptr, 0);
        ID3D11Buffer *buffer = constantBuffer_;
        context_->PSSetConstantBuffers(0, 1, &buffer);
        ID3D11ShaderResourceView *view = backgroundView_;
        ID3D11SamplerState *sampler = sampler_;
        context_->PSSetShaderResources(0, 1, &view);
        context_->PSSetSamplers(0, 1, &sampler);
        context_->OMSetBlendState(nullptr, nullptr, 0xffffffffu);
        context_->OMSetDepthStencilState(nullptr, 0);
        context_->Draw(3, 0);
        // Draw even when this is the last still frame (for example while auroraFlow is zero),
        // then sleep until the next input or settings change. This keeps parameter changes live
        // without leaving the GPU busy on an intentionally static scene.
        return visualActivity ? 0 : -1;
    }

private:
    template <typename T>
    static void releaseCom(T *&pointer) {
        if (pointer) {
            pointer->Release();
            pointer = nullptr;
        }
    }

    float nextRandom() {
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        return static_cast<float>((rng_ & 0x00ffffffu)) / 16777216.0f;
    }

    bool pulseAlive(const Pulse &p, double now) const {
        if (!p.used) return false;
        const float lifeBase = p.kind == 2 ? 3.4f : (p.kind == 1 ? 2.5f : 2.15f);
        const float life = lifeBase / std::max(settings_.burstSpeed, 0.05f);
        const double age = now - p.start;
        return age >= 0.0 && age < static_cast<double>(life);
    }

    void updateHeat(double now) {
        if (heatAt_ > -1e20) {
            const double elapsed = std::max(0.0, now - heatAt_);
            heat_ *= std::exp(-elapsed / 1.15);
            if (heat_ < 0.0005) heat_ = 0.0;
        }
        heatAt_ = now;
    }

    void pruneHits(double now) {
        const double cutoff = now - static_cast<double>(settings_.overdriveWindow);
        hitTimes_.erase(std::remove_if(hitTimes_.begin(), hitTimes_.end(),
                                       [cutoff](double t) { return t < cutoff; }),
                        hitTimes_.end());
    }

    int findHold(const std::string &code) const {
        for (size_t i = 0; i < holds_.size(); ++i)
            if (holds_[i].used && holds_[i].code == code) return static_cast<int>(i);
        return -1;
    }

    void addHold(double now, float x, float y, const std::string &code) {
        size_t slot = holds_.size();
        for (size_t i = 0; i < holds_.size(); ++i) {
            if (!holds_[i].used) {
                slot = i;
                break;
            }
        }
        if (slot == holds_.size()) {
            double oldest = 1e100;
            for (size_t i = 0; i < holds_.size(); ++i) {
                if (holds_[i].start < oldest) {
                    oldest = holds_[i].start;
                    slot = i;
                }
            }
        }
        Hold &h = holds_[slot];
        h.used = true;
        h.code = code;
        h.start = now;
        h.x = x;
        h.y = y;
        h.seed = nextRandom();
    }

    void addPulse(double now, float x, float y, int kind, float strength) {
        size_t slot = pulses_.size();
        for (size_t i = 0; i < pulses_.size(); ++i) {
            if (!pulses_[i].used) {
                slot = i;
                break;
            }
        }
        if (slot == pulses_.size()) {
            for (size_t i = 0; i < pulses_.size(); ++i) {
                if (!pulseAlive(pulses_[i], now)) {
                    slot = i;
                    break;
                }
            }
        }
        if (slot == pulses_.size()) {
            double oldest = 1e100;
            for (size_t i = 0; i < pulses_.size(); ++i) {
                if (pulses_[i].start < oldest) {
                    oldest = pulses_[i].start;
                    slot = i;
                }
            }
        }
        Pulse &p = pulses_[slot];
        p.used = true;
        p.start = now;
        p.x = x;
        p.y = y;
        p.kind = kind;
        p.strength = strength;
        p.seed = nextRandom();
    }

    Settings settings_;
    std::array<Pulse, 16> pulses_{};
    std::array<Hold, 8> holds_{};
    std::vector<double> hitTimes_;
    bool paused_ = false;
    double pauseStart_ = -1e20;
    double timeOrigin_ = -1e30;
    double overdriveStart_ = -1e20;
    double heat_ = 0.0;
    double heatAt_ = -1e30;
    uint32_t rng_ = 0x9e3779b9u;
    AudioTap audioTap_;
    AudioSpectrum spectrum_;

    ID3D11Device *device_ = nullptr;
    ID3D11DeviceContext *context_ = nullptr;
    ID3D11VertexShader *vertexShader_ = nullptr;
    ID3D11PixelShader *pixelShader_ = nullptr;
    ID3D11Buffer *constantBuffer_ = nullptr;
    ID3D11RasterizerState *rasterizer_ = nullptr;
    ID3D11Texture2D *backgroundTexture_ = nullptr;
    ID3D11ShaderResourceView *backgroundView_ = nullptr;
    ID3D11SamplerState *sampler_ = nullptr;
};

void *__cdecl createInstance(const A75Create *cfg) {
    try {
        if (!cfg || cfg->size < sizeof(*cfg) || !cfg->device || !cfg->context || !cfg->pack_dir)
            return nullptr;
        auto instance = std::make_unique<PrismRift>();
        if (!instance->initialize(*cfg)) return nullptr;
        return instance.release();
    } catch (...) {
        return nullptr;
    }
}

void __cdecl eventInstance(void *instance, const A75Event *e) {
    if (!instance || !e || e->size < sizeof(*e)) return;
    try {
        static_cast<PrismRift *>(instance)->onEvent(*e);
    } catch (...) {
    }
}

int32_t __cdecl renderInstance(void *instance, const A75Frame *frame) {
    if (!instance || !frame || frame->size < sizeof(*frame)) return -2;
    try {
        return static_cast<PrismRift *>(instance)->render(*frame);
    } catch (...) {
        return -2;
    }
}

void __cdecl destroyInstance(void *instance) {
    delete static_cast<PrismRift *>(instance);
}

} // namespace

extern "C" const A75Wallpaper *__cdecl Action75GetWallpaper(uint32_t abi) {
    static const A75Wallpaper api{
        sizeof(A75Wallpaper), ACTION75_WALLPAPER_ABI,
        createInstance, eventInstance, renderInstance, destroyInstance, nullptr};
    return abi == api.abi ? &api : nullptr;
}

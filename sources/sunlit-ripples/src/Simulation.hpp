#pragma once

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace sunlitripples {

constexpr float kPi = 3.14159265359f;
constexpr float kTwoPi = 6.28318530718f;

// Shared exact 3D camera geometry (pitched 31 deg into deep P4 foreground bowls + sunlit top horizon!)
constexpr float kCamHeight = 3.40f;
constexpr float kCamPitchRad = 31.0f * (kPi / 180.0f);
constexpr float kTanHalfFovY = 0.44f;

constexpr uint32_t kMaxRipples = 24;
constexpr uint32_t kMaxUpwellings = 10;

struct Float4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
};

struct alignas(16) FrameCB {
    Float4 screenParams;  // w, h, aspect, simTime
    Float4 waveParams;    // wavePhase, waveHeight, waveScale, sunX (0..1)
    Float4 opticsA;       // sunlightIntensity, surfaceOpacity(0..1), prismDispersion, sparkleIntensity
    Float4 opticsB;       // sunbeamDepth, rippleAmplitude, rippleSparkle, sunburstEnergy
    Float4 bgParams;      // bgBrightness(0..2), bgOpacity(0..1), troughDepth, microGlitter
    Float4 bgHuePalette;  // waterHueRad, paletteIdx, swellPhase, swellStrength
    Float4 troughColor;   // deep concave bowl glossy tint (linear RGB)
    Float4 silverColor;   // liquid-chrome / turquoise-sky mid-reflection tint
    Float4 sunColor;      // overhead sunlit horizon & specular highlight tint
    Float4 causticColor;  // underwater sunbeam / refracted caustic tint
    Float4 eventCounts;   // rippleCount, upwellingCount, unused, unused
    Float4 bloomParams;   // softThresh, starThresh, exposure, unused
    Float4 pad0;
    Float4 pad1;
    Float4 pad2;
    Float4 pad3;
};
static_assert(sizeof(FrameCB) == 256, "FrameCB must be 256 bytes");

struct alignas(16) WaterEventsCB {
    std::array<Float4, kMaxRipples> rippleXZ{};    // worldX, worldZ, radius, wavelength
    std::array<Float4, kMaxRipples> rippleAmp{};   // amplitude, age01, sparkleFlash, depthScale
    std::array<Float4, kMaxUpwellings> upwell{};   // worldX, worldZ, radius, charge(0..1)
    std::array<Float4, 6> pad{};
};
static_assert(sizeof(WaterEventsCB) == 1024, "WaterEventsCB must be 1024 bytes");

struct WaterPalette {
    Float4 trough;
    Float4 silver;
    Float4 sun;
    Float4 caustic;
};

inline WaterPalette getPalette(int index) {
    switch (std::clamp(index, 0, 3)) {
    case 1: // Crystal Aqua Pool (Inspired by P2: sunlit crystal turquoise shallow water & crisp white caustics)
        return {
            {0.025f, 0.145f, 0.245f, 0.0f},
            {0.260f, 0.620f, 0.800f, 0.0f},
            {1.000f, 0.985f, 0.930f, 0.0f},
            {0.720f, 0.960f, 1.000f, 0.0f},
        };
    case 2: // Obsidian Glass Prism (Inspired by P1: ultra-deep jet liquid glass with razor-vivid prism rainbows & diamond dust)
        return {
            {0.004f, 0.005f, 0.008f, 0.0f},
            {0.240f, 0.275f, 0.340f, 0.0f},
            {1.000f, 0.960f, 0.920f, 0.0f},
            {0.560f, 0.720f, 1.000f, 0.0f},
        };
    case 3: // Abyssal Sunbeams (Inspired by P3: deep midnight ocean lit from above by dramatic teal-gold sunbeams)
        return {
            {0.004f, 0.014f, 0.024f, 0.0f},
            {0.105f, 0.365f, 0.460f, 0.0f},
            {1.000f, 0.900f, 0.720f, 0.0f},
            {0.220f, 0.860f, 0.920f, 0.0f},
        };
    case 0: // Sunlit Mercury Prism (Default — Faithful to P4: glossy liquid-silver/obsidian wave bowls, golden sunlight, vivid prism rims!)
    default:
        return {
            {0.014f, 0.018f, 0.026f, 0.0f},
            {0.340f, 0.395f, 0.465f, 0.0f},
            {1.000f, 0.955f, 0.840f, 0.0f},
            {0.760f, 0.880f, 1.000f, 0.0f},
        };
    }
}

struct Settings {
    int waterPalette = 0;
    float sunlightIntensity = 1.15f;
    float surfaceOpacity = 100.0f; // 0..100%
    float prismDispersion = 1.20f;
    float sparkleIntensity = 1.15f;
    float waveSpeed = 1.0f;
    float waveHeight = 1.0f;
    float waveScale = 1.0f;
    float sunX = 0.42f;
    float sunbeamDepth = 0.65f;

    float rippleAmplitude = 1.20f;
    float rippleSpeed = 1.0f;
    bool holdUpwelling = true;
    bool spaceSwell = true;
    float rippleSparkle = 1.15f;

    float backgroundBrightness = 100.0f; // 0..200%
    float backgroundOpacity = 100.0f;    // 0..100%
    float waterHue = 0.0f;               // 0..360 deg
    float troughDepth = 1.0f;
    float microGlitter = 0.85f;

    void parseJson(const char* jsonStr) {
        if (!jsonStr || !*jsonStr) return;
        try {
            const auto j = nlohmann::json::parse(jsonStr);
            if (!j.is_object()) return;

            auto readFloat = [&](const char* key, float& dst, float lo, float hi) {
                auto it = j.find(key);
                if (it != j.end() && it->is_number()) {
                    const float v = it->get<float>();
                    if (std::isfinite(v)) dst = std::clamp(v, lo, hi);
                }
            };
            auto readInt = [&](const char* key, int& dst, int lo, int hi) {
                auto it = j.find(key);
                if (it != j.end() && it->is_number()) {
                    dst = std::clamp(it->get<int>(), lo, hi);
                }
            };
            auto readBool = [&](const char* key, bool& dst) {
                auto it = j.find(key);
                if (it != j.end() && it->is_boolean()) {
                    dst = it->get<bool>();
                }
            };

            readInt("waterPalette", waterPalette, 0, 3);
            readFloat("sunlightIntensity", sunlightIntensity, 0.0f, 2.2f);
            readFloat("surfaceOpacity", surfaceOpacity, 0.0f, 100.0f);
            readFloat("prismDispersion", prismDispersion, 0.0f, 2.4f);
            readFloat("sparkleIntensity", sparkleIntensity, 0.0f, 2.2f);
            readFloat("waveSpeed", waveSpeed, 0.0f, 2.5f);
            readFloat("waveHeight", waveHeight, 0.4f, 1.7f);
            readFloat("waveScale", waveScale, 0.6f, 1.6f);
            readFloat("sunX", sunX, 0.05f, 0.95f);
            readFloat("sunbeamDepth", sunbeamDepth, 0.0f, 2.0f);

            readFloat("rippleAmplitude", rippleAmplitude, 0.0f, 2.2f);
            readFloat("rippleSpeed", rippleSpeed, 0.4f, 2.0f);
            readBool("holdUpwelling", holdUpwelling);
            readBool("spaceSwell", spaceSwell);
            readFloat("rippleSparkle", rippleSparkle, 0.0f, 2.0f);

            readFloat("backgroundBrightness", backgroundBrightness, 0.0f, 200.0f);
            readFloat("backgroundOpacity", backgroundOpacity, 0.0f, 100.0f);
            readFloat("waterHue", waterHue, 0.0f, 360.0f);
            readFloat("troughDepth", troughDepth, 0.2f, 1.8f);
            readFloat("microGlitter", microGlitter, 0.0f, 2.0f);
        } catch (...) {
        }
    }
};

struct WaterRipple3D {
    float wx = 0.0f;
    float wz = 6.0f;
    float depthScale = 1.0f;
    float age = 0.0f;
    float duration = 1.85f;
    float maxRadius = 4.2f;
    float wavelength = 0.95f;
    float amplitude = 0.36f;
    bool active = false;
};

struct HeldUpwelling {
    std::string code;
    float wx = 0.0f;
    float wz = 6.0f;
    float depthScale = 1.0f;
    float holdTime = 0.0f;
    bool active = false;
};

class Simulation {
public:
    Settings settings;
    bool paused = false;

    // Exact unprojection of normalized screen UV (0..1, Y down) onto the 3D water plane y = 0
    static void screenToWaterXZ(float normX, float normY, float aspect,
                                float& outX, float& outZ, float& outDepthScale) {
        const float sx = (normX - 0.5f) * 2.0f * aspect * kTanHalfFovY;
        const float sy = (0.5f - normY) * 2.0f * kTanHalfFovY;

        const float sp = std::sin(kCamPitchRad);
        const float cp = std::cos(kCamPitchRad);

        float rdx = sx;
        float rdy = -sp + sy * cp;
        float rdz = cp + sy * sp;
        const float invLen = 1.0f / std::max(1e-4f, std::sqrt(rdx * rdx + rdy * rdy + rdz * rdz));
        rdx *= invLen;
        rdy *= invLen;
        rdz *= invLen;

        // Clamp top-row keys slightly closer than infinite horizon so splashes stay visually luscious
        const float hitT = std::min(22.0f, kCamHeight / std::max(-rdy, 0.08f));
        outX = rdx * hitT;
        outZ = rdz * hitT;
        outDepthScale = std::clamp(hitT / 6.5f, 0.55f, 2.4f);
    }

    bool hitTestSunHorizon(float /*normX*/, float normY) const {
        return normY <= 0.24f;
    }

    bool onPointerDown(float normX, float normY, float aspect) {
        if (hitTestSunHorizon(normX, normY)) {
            draggingSun_ = true;
            settings.sunX = std::clamp(normX, 0.05f, 0.95f);
            return true;
        }
        float wx = 0.0f, wz = 6.0f, ds = 1.0f;
        screenToWaterXZ(normX, normY, aspect, wx, wz, ds);
        spawnRipple(wx, wz, ds, 0.34f, 1.55f);
        return false;
    }

    bool onPointerMove(float normX, float normY) {
        if (!draggingSun_) return false;
        settings.sunX = std::clamp(normX, 0.05f, 0.95f);
        (void)normY;
        return true;
    }

    bool onPointerUp() {
        const bool was = draggingSun_;
        draggingSun_ = false;
        return was;
    }

    void resetInput() {
        draggingSun_ = false;
        for (auto& u : upwellings_) {
            u.active = false;
        }
    }

    void onKeyDown(const char* code, float normX, float normY, double /*seconds*/, float aspect) {
        const std::string keyCode = code ? std::string(code) : std::string();
        const float x = std::clamp(normX, 0.02f, 0.98f);
        const float y = std::clamp(normY, 0.02f, 0.98f);
        lastAspect_ = aspect;

        // Spacebar: sweeping sunlit 3D swell rolling across the entire crystal ocean
        if (keyCode == "Space") {
            if (settings.spaceSwell) {
                swellPhase_ = 0.0f;
                swellStrength_ = 1.25f;
            }
            sunburstEnergy_ = std::min(1.6f, sunburstEnergy_ + 0.42f);
            return;
        }

        // Enter: dazzling overhead sunburst shimmer + radiating twin 3D splashes
        if (keyCode == "Enter" || keyCode == "NumpadEnter") {
            sunburstEnergy_ = std::min(1.85f, sunburstEnergy_ + 1.15f);
            float wx = 0.0f, wz = 6.0f, ds = 1.0f;
            screenToWaterXZ(0.50f, 0.52f, aspect, wx, wz, ds);
            spawnRipple(wx, wz, ds * 1.25f, 0.48f, 1.95f);
            return;
        }

        float wx = 0.0f, wz = 6.0f, ds = 1.0f;
        screenToWaterXZ(x, y, aspect, wx, wz, ds);
        spawnRipple(wx, wz, ds, 0.38f, 1.75f);
        sunburstEnergy_ = std::min(1.6f, sunburstEnergy_ + 0.06f);

        if (settings.holdUpwelling && !keyCode.empty()) {
            for (auto& u : upwellings_) {
                if (u.active && u.code == keyCode) {
                    u.wx = wx;
                    u.wz = wz;
                    u.depthScale = ds;
                    return;
                }
            }
            for (auto& u : upwellings_) {
                if (!u.active) {
                    u.active = true;
                    u.code = keyCode;
                    u.wx = wx;
                    u.wz = wz;
                    u.depthScale = ds;
                    u.holdTime = 0.0f;
                    break;
                }
            }
        }
    }

    void onKeyUp(const char* code, double /*seconds*/) {
        if (!code || !*code) return;
        const std::string keyCode(code);
        for (auto& u : upwellings_) {
            if (u.active && u.code == keyCode) {
                const float held = u.holdTime;
                u.active = false;
                if (held >= 0.16f) {
                    const float charge = std::clamp((held - 0.14f) / 0.70f, 0.35f, 1.0f);
                    spawnRipple(u.wx, u.wz, u.depthScale * (1.15f + 0.35f * charge),
                                0.44f + 0.20f * charge, 1.95f + 0.45f * charge);
                    sunburstEnergy_ = std::min(1.6f, sunburstEnergy_ + 0.22f * charge);
                }
                break;
            }
        }
    }

    void step(float dt, float aspect) {
        if (paused || dt <= 0.0f) return;
        dt = std::min(dt, 0.05f);
        lastAspect_ = aspect;
        simTime_ += dt;
        wavePhase_ += dt * (0.72f * settings.waveSpeed);

        sunburstEnergy_ *= std::exp(-dt * 2.10f);
        if (sunburstEnergy_ < 0.001f) sunburstEnergy_ = 0.0f;

        if (swellStrength_ > 0.001f) {
            swellPhase_ += dt * (1.45f * settings.rippleSpeed);
            swellStrength_ *= std::exp(-dt * 1.15f);
            if (swellStrength_ < 0.002f || swellPhase_ > 4.5f) {
                swellStrength_ = 0.0f;
            }
        }

        for (auto& r : ripples_) {
            if (!r.active) continue;
            r.age += dt * settings.rippleSpeed;
            if (r.age >= r.duration) {
                r.active = false;
            }
        }

        for (auto& u : upwellings_) {
            if (!u.active) continue;
            u.holdTime += dt;
        }
    }

    bool hasContinuousMotion() const {
        if (paused) return false;
        if (settings.waveSpeed > 0.001f) return true;
        if (sunburstEnergy_ > 0.002f || swellStrength_ > 0.002f) return true;
        for (const auto& r : ripples_) if (r.active) return true;
        for (const auto& u : upwellings_) if (u.active) return true;
        return false;
    }

    void fillGpuData(FrameCB& cb, WaterEventsCB& ev, uint32_t width, uint32_t height) const {
        const float w = static_cast<float>(std::max(1u, width));
        const float h = static_cast<float>(std::max(1u, height));
        const float aspect = w / h;
        const WaterPalette pal = getPalette(settings.waterPalette);

        uint32_t rippleCount = 0;
        for (const auto& r : ripples_) {
            if (!r.active || rippleCount >= kMaxRipples) continue;
            const float age01 = std::clamp(r.age / std::max(0.05f, r.duration), 0.0f, 1.0f);
            const float ease = 1.0f - std::pow(1.0f - age01, 1.65f);
            const float curRad = (0.18f + ease * r.maxRadius) * r.depthScale;
            const float env = std::sin(std::min(1.0f, age01 * 7.0f) * (kPi * 0.5f)) *
                              std::pow(1.0f - age01, 1.35f);
            const float flash = std::pow(std::clamp(1.0f - age01 * 3.8f, 0.0f, 1.0f), 1.4f);

            ev.rippleXZ[rippleCount] = {r.wx, r.wz, curRad, r.wavelength * r.depthScale};
            ev.rippleAmp[rippleCount] = {
                r.amplitude * env * settings.rippleAmplitude,
                age01,
                flash * settings.rippleSparkle,
                r.depthScale
            };
            ++rippleCount;
        }
        for (uint32_t i = rippleCount; i < kMaxRipples; ++i) {
            ev.rippleXZ[i] = {0.0f, 0.0f, 0.0f, 1.0f};
            ev.rippleAmp[i] = {0.0f, 1.0f, 0.0f, 1.0f};
        }

        uint32_t upwellCount = 0;
        for (const auto& u : upwellings_) {
            if (!u.active || upwellCount >= kMaxUpwellings) continue;
            const float charge = std::clamp(u.holdTime / 0.30f, 0.15f, 1.0f);
            ev.upwell[upwellCount] = {u.wx, u.wz, 1.35f * u.depthScale, charge};
            ++upwellCount;
        }
        for (uint32_t i = upwellCount; i < kMaxUpwellings; ++i) {
            ev.upwell[i] = {0.0f, 0.0f, 1.0f, 0.0f};
        }

        cb.screenParams = {w, h, aspect, hasContinuousMotion() ? simTime_ : 0.0f};
        cb.waveParams = {wavePhase_, settings.waveHeight, settings.waveScale, settings.sunX};
        cb.opticsA = {
            settings.sunlightIntensity,
            settings.surfaceOpacity * 0.01f,
            settings.prismDispersion,
            settings.sparkleIntensity
        };
        cb.opticsB = {
            settings.sunbeamDepth,
            settings.rippleAmplitude,
            settings.rippleSparkle,
            sunburstEnergy_
        };
        cb.bgParams = {
            settings.backgroundBrightness * 0.01f,
            settings.backgroundOpacity * 0.01f,
            settings.troughDepth,
            settings.microGlitter
        };
        cb.bgHuePalette = {
            settings.waterHue * (kPi / 180.0f),
            static_cast<float>(settings.waterPalette),
            swellPhase_,
            swellStrength_
        };
        cb.troughColor = pal.trough;
        cb.silverColor = pal.silver;
        cb.sunColor = pal.sun;
        cb.causticColor = pal.caustic;
        cb.eventCounts = {static_cast<float>(rippleCount), static_cast<float>(upwellCount), 0.0f, 0.0f};
        cb.bloomParams = {1.42f, 3.65f, 1.04f, 0.0f};
        cb.pad0 = cb.pad1 = cb.pad2 = cb.pad3 = {0.0f, 0.0f, 0.0f, 0.0f};
    }

    size_t activeRippleCount() const {
        size_t n = 0;
        for (const auto& r : ripples_) if (r.active) ++n;
        return n;
    }
    size_t activeUpwellingCount() const {
        size_t n = 0;
        for (const auto& u : upwellings_) if (u.active) ++n;
        return n;
    }
    float sunburstEnergy() const { return sunburstEnergy_; }
    float swellStrength() const { return swellStrength_; }

private:
    void spawnRipple(float wx, float wz, float depthScale, float amp, float duration) {
        size_t slot = 0;
        float oldest = -1.0f;
        for (size_t i = 0; i < ripples_.size(); ++i) {
            if (!ripples_[i].active) {
                slot = i;
                break;
            }
            if (ripples_[i].age > oldest) {
                oldest = ripples_[i].age;
                slot = i;
            }
        }
        auto& r = ripples_[slot];
        r.active = true;
        r.wx = wx;
        r.wz = wz;
        r.depthScale = depthScale;
        r.age = 0.0f;
        r.duration = duration;
        r.maxRadius = 4.6f;
        r.wavelength = 1.05f;
        r.amplitude = amp;
    }

    std::array<WaterRipple3D, kMaxRipples> ripples_{};
    std::array<HeldUpwelling, kMaxUpwellings> upwellings_{};

    float simTime_ = 0.0f;
    float wavePhase_ = 0.0f;
    float sunburstEnergy_ = 0.0f;
    float swellPhase_ = 0.0f;
    float swellStrength_ = 0.0f;
    float lastAspect_ = 1920.0f / 720.0f;
    bool draggingSun_ = false;
};

} // namespace sunlitripples

#pragma once

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace underwatercanopy {

constexpr float kPi = 3.14159265359f;
constexpr float kTwoPi = 6.28318530718f;

// Mid-water horizontal submerged camera sitting BETWEEN overhead water surface (+1.80) and sculpted seabed (-1.75)!
constexpr float kCamDepthY = 0.0f;
constexpr float kCeilBaseY = 1.80f;
constexpr float kFloorBaseY = -1.75f;
constexpr float kCamPitchRad = -0.020f; // slight -1.1 deg pitch -> balanced horizon right at uv.y ~ 0.48
constexpr float kTanHalfFovY = 0.52f;

constexpr uint32_t kMaxRipples = 20;
constexpr uint32_t kMaxPockets = 8;
constexpr uint32_t kMaxBubbles = 48;

struct Float4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
};

struct alignas(16) FrameCB {
    Float4 screenParams;  // w, h, aspect, simTime
    Float4 waveParams;    // wavePhase, waveHeight, waveScale, sunX (0..1)
    Float4 opticsA;       // sunlightIntensity, canopyOpacity(0..1), prismDispersion, sparkleIntensity
    Float4 opticsB;       // godRayIntensity, rippleAmplitude, bubbleAmount, sunburstEnergy
    Float4 bgParams;      // bgBrightness(0..2), bgOpacity(0..1), depthClarity, suspendedDust
    Float4 bgHuePalette;  // waterHueRad, paletteIdx, swellPhase, swellStrength
    Float4 abyssColor;    // deep underwater abyssal water / seabed shadow color (linear RGB)
    Float4 shallowColor;  // mid-water translucent cyan-silver scatter / TIR chrome color
    Float4 sunColor;      // blazing overhead Snell's Window sunlight & caustic crest highlight
    Float4 rayColor;      // volumetric underwater crepuscular god-ray & caustic tint
    Float4 eventCounts;   // rippleCount, pocketCount, bubbleCount, seabedCaustics
    Float4 bloomParams;   // softThresh, starThresh, exposure, seabedRelief
    Float4 seabedParams;  // seabedDetail, unused, unused, unused
    Float4 pad1;
    Float4 pad2;
    Float4 pad3;
};
static_assert(sizeof(FrameCB) == 256, "FrameCB must be 256 bytes");

struct alignas(16) CanopyEventsCB {
    std::array<Float4, kMaxRipples> rippleXZ{};  // wx, wz, radius, wavelength
    std::array<Float4, kMaxRipples> rippleAmp{}; // amp, age01, flash, signedDepthScale (>0 surface, <0 seabed)
    std::array<Float4, kMaxPockets> pockets{};   // wx, wz, radius, charge(0..1)
    std::array<Float4, kMaxBubbles> bubbles{};   // uvX, uvY, radiusNorm, alpha
};
static_assert(sizeof(CanopyEventsCB) == 1536, "CanopyEventsCB must be 1536 bytes");

struct CanopyPalette {
    Float4 abyss;
    Float4 shallow;
    Float4 sun;
    Float4 ray;
};

inline CanopyPalette getPalette(int index) {
    switch (std::clamp(index, 0, 3)) {
    case 1: // Sunlit Shallows (P2: crystal turquoise pool — sunlit ceiling + aqua god-rays + luminous caustic seabed!)
        return {
            {0.012f, 0.110f, 0.195f, 0.0f},
            {0.165f, 0.545f, 0.720f, 0.0f},
            {1.000f, 0.985f, 0.915f, 0.0f},
            {0.480f, 0.950f, 1.000f, 0.0f},
        };
    case 2: // Deep Cathedral (P3: deep abyssal midnight-teal ocean with dramatic vertical cyan-gold god-rays & blazing seabed!)
        return {
            {0.002f, 0.010f, 0.020f, 0.0f},
            {0.040f, 0.215f, 0.305f, 0.0f},
            {1.000f, 0.905f, 0.725f, 0.0f},
            {0.180f, 0.860f, 0.920f, 0.0f},
        };
    case 3: // Obsidian Reef (P1 + P4: jet-black liquid-obsidian underwater room where ONLY rainbows & caustics ignite!)
        return {
            {0.002f, 0.003f, 0.007f, 0.0f},
            {0.175f, 0.215f, 0.295f, 0.0f},
            {1.000f, 0.960f, 0.900f, 0.0f},
            {0.520f, 0.740f, 1.000f, 0.0f},
        };
    case 0: // Prism Abyss (Default — P3 dual-layer composition + P4 liquid-mercury rainbows & diamond caustic sparkles!)
    default:
        return {
            {0.004f, 0.011f, 0.022f, 0.0f},
            {0.205f, 0.310f, 0.420f, 0.0f},
            {1.000f, 0.945f, 0.815f, 0.0f},
            {0.520f, 0.855f, 0.985f, 0.0f},
        };
    }
}

struct Settings {
    int canopyPalette = 0;
    float sunlightIntensity = 1.15f;
    float canopyOpacity = 100.0f; // 0..100%
    float prismDispersion = 1.25f;
    float godRayIntensity = 1.15f;
    float sparkleIntensity = 1.15f;
    float waveSpeed = 1.0f;
    float waveHeight = 1.0f;
    float waveScale = 1.0f;
    float sunX = 0.48f;

    float seabedCaustics = 1.25f;
    float seabedRelief = 1.0f;
    float seabedDetail = 1.15f;

    float rippleAmplitude = 1.20f;
    float rippleSpeed = 1.0f;
    float bubbleAmount = 1.0f;
    bool holdAirPocket = true;
    bool spaceSwell = true;

    float backgroundBrightness = 100.0f; // 0..200%
    float backgroundOpacity = 100.0f;    // 0..100%
    float waterHue = 0.0f;               // 0..360 deg
    float depthClarity = 1.0f;
    float suspendedDust = 0.90f;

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

            readInt("canopyPalette", canopyPalette, 0, 3);
            readFloat("sunlightIntensity", sunlightIntensity, 0.0f, 2.2f);
            readFloat("canopyOpacity", canopyOpacity, 0.0f, 100.0f);
            readFloat("prismDispersion", prismDispersion, 0.0f, 2.4f);
            readFloat("godRayIntensity", godRayIntensity, 0.0f, 2.2f);
            readFloat("sparkleIntensity", sparkleIntensity, 0.0f, 2.2f);
            readFloat("waveSpeed", waveSpeed, 0.0f, 2.5f);
            readFloat("waveHeight", waveHeight, 0.4f, 1.7f);
            readFloat("waveScale", waveScale, 0.6f, 1.6f);
            readFloat("sunX", sunX, 0.08f, 0.92f);

            readFloat("seabedCaustics", seabedCaustics, 0.0f, 2.4f);
            readFloat("seabedRelief", seabedRelief, 0.3f, 1.8f);
            readFloat("seabedDetail", seabedDetail, 0.0f, 2.0f);

            readFloat("rippleAmplitude", rippleAmplitude, 0.0f, 2.2f);
            readFloat("rippleSpeed", rippleSpeed, 0.4f, 2.0f);
            readFloat("bubbleAmount", bubbleAmount, 0.0f, 2.0f);
            readBool("holdAirPocket", holdAirPocket);
            readBool("spaceSwell", spaceSwell);

            readFloat("backgroundBrightness", backgroundBrightness, 0.0f, 200.0f);
            readFloat("backgroundOpacity", backgroundOpacity, 0.0f, 100.0f);
            readFloat("waterHue", waterHue, 0.0f, 360.0f);
            readFloat("depthClarity", depthClarity, 0.3f, 1.8f);
            readFloat("suspendedDust", suspendedDust, 0.0f, 2.0f);
        } catch (...) {
        }
    }
};

struct CanopyRipple3D {
    float wx = 0.0f;
    float wz = 6.5f;
    float depthScale = 1.0f;
    bool seabedOrigin = false; // false = upper water surface impact, true = seabed impact
    float age = 0.0f;
    float duration = 1.90f;
    float maxRadius = 4.6f;
    float wavelength = 1.05f;
    float amplitude = 0.42f;
    bool active = false;
};

struct HeldAirPocket {
    std::string code;
    float normX = 0.5f;
    float normY = 0.5f;
    float wx = 0.0f;
    float wz = 6.5f;
    float depthScale = 1.0f;
    float holdTime = 0.0f;
    float bubbleEmitTimer = 0.0f;
    bool active = false;
};

struct RisingBubble {
    float x = 0.5f;
    float y = 0.85f;
    float vy = 0.22f;
    float radius = 0.008f;
    float wobblePhase = 0.0f;
    float wobbleAmp = 0.007f;
    float age = 0.0f;
    float life = 2.8f;
    bool ambient = false;
    bool active = false;
};

class Simulation {
public:
    Settings settings;
    bool paused = false;

    Simulation() {
        initAmbientBubbles();
    }

    // Exact dual-layer unprojection:
    // - Upper screen rays (rd.y >= 0) hit OVERHEAD water surface (y = +2.15)
    // - Lower screen rays (rd.y <  0) hit UNDERWATER seabed floor (y = -1.95)
    static bool screenToUnderwaterXZ(float normX, float normY, float aspect,
                                     float& outX, float& outZ, float& outDepthScale) {
        const float sx = (normX - 0.5f) * 2.0f * aspect * kTanHalfFovY;
        const float sy = (0.5f - normY) * 2.0f * kTanHalfFovY;

        const float sp = std::sin(kCamPitchRad);
        const float cp = std::cos(kCamPitchRad);

        float rdx = sx;
        float rdy = sp + sy * cp;
        float rdz = cp - sy * sp;
        const float invLen = 1.0f / std::max(1e-4f, std::sqrt(rdx * rdx + rdy * rdy + rdz * rdz));
        rdx *= invLen;
        rdy *= invLen;
        rdz *= invLen;

        const bool hitsSeabed = (rdy < 0.0f);
        const float planeDist = hitsSeabed ? (-kFloorBaseY) : kCeilBaseY;
        const float hitT = std::min(15.5f, planeDist / std::max(std::abs(rdy), 0.14f));
        outX = rdx * hitT;
        outZ = rdz * hitT;
        outDepthScale = std::clamp(hitT / 6.5f, 0.55f, 2.05f);
        return hitsSeabed;
    }

    bool hitTestSnellWindow(float /*normX*/, float normY) const {
        return normY <= 0.34f;
    }

    bool onPointerDown(float normX, float normY, float aspect) {
        if (hitTestSnellWindow(normX, normY)) {
            draggingSun_ = true;
            settings.sunX = std::clamp(normX, 0.08f, 0.92f);
            return true;
        }
        float wx = 0.0f, wz = 6.5f, ds = 1.0f;
        const bool seabedHit = screenToUnderwaterXZ(normX, normY, aspect, wx, wz, ds);
        spawnRipple(wx, wz, ds, seabedHit, 0.40f, 1.75f);
        spawnBubbleCluster(normX, std::max(normY, 0.55f), 5);
        return false;
    }

    bool onPointerMove(float normX, float normY) {
        if (!draggingSun_) return false;
        settings.sunX = std::clamp(normX, 0.08f, 0.92f);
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
        for (auto& p : pockets_) p.active = false;
    }

    void onKeyDown(const char* code, float normX, float normY, double /*seconds*/, float aspect) {
        const std::string keyCode = code ? std::string(code) : std::string();
        const float x = std::clamp(normX, 0.02f, 0.98f);
        const float y = std::clamp(normY, 0.02f, 0.98f);
        lastAspect_ = aspect;

        // Spacebar: sweeping underwater tide swell rolling across BOTH surface waves & seabed caustics + rising bubble wall
        if (keyCode == "Space") {
            if (settings.spaceSwell) {
                swellPhase_ = 0.0f;
                swellStrength_ = 1.35f;
            }
            sunburstEnergy_ = std::min(1.6f, sunburstEnergy_ + 0.45f);
            for (int i = 0; i < 6; ++i) {
                spawnBubbleCluster(0.14f + 0.145f * static_cast<float>(i), 0.90f, 2);
            }
            return;
        }

        // Enter: overhead sunbreak pouring dazzling sunbeams straight down onto the seabed!
        if (keyCode == "Enter" || keyCode == "NumpadEnter") {
            sunburstEnergy_ = std::min(1.85f, sunburstEnergy_ + 1.25f);
            float wx = 0.0f, wz = 6.5f, ds = 1.0f;
            screenToUnderwaterXZ(settings.sunX, 0.24f, aspect, wx, wz, ds);
            spawnRipple(wx, wz, ds * 1.25f, false, 0.52f, 2.0f);
            spawnBubbleCluster(settings.sunX, 0.84f, 6);
            return;
        }

        // Regular key: upper keys ripple overhead water surface (projecting caustic rings onto seabed);
        // lower keys ignite seabed caustic pulse & launch rising bubbles all the way up to the surface!
        float wx = 0.0f, wz = 6.5f, ds = 1.0f;
        const bool seabedHit = screenToUnderwaterXZ(x, y, aspect, wx, wz, ds);
        spawnRipple(wx, wz, ds, seabedHit, 0.42f, 1.85f);
        spawnBubbleCluster(x, seabedHit ? y : std::min(0.92f, y + 0.36f), 4);
        sunburstEnergy_ = std::min(1.6f, sunburstEnergy_ + 0.06f);

        if (settings.holdAirPocket && !keyCode.empty()) {
            for (auto& p : pockets_) {
                if (p.active && p.code == keyCode) {
                    p.normX = x;
                    p.normY = y;
                    p.wx = wx;
                    p.wz = wz;
                    p.depthScale = ds;
                    return;
                }
            }
            for (auto& p : pockets_) {
                if (!p.active) {
                    p.active = true;
                    p.code = keyCode;
                    p.normX = x;
                    p.normY = y;
                    p.wx = wx;
                    p.wz = wz;
                    p.depthScale = ds;
                    p.holdTime = 0.0f;
                    p.bubbleEmitTimer = 0.0f;
                    break;
                }
            }
        }
    }

    void onKeyUp(const char* code, double /*seconds*/) {
        if (!code || !*code) return;
        const std::string keyCode(code);
        for (auto& p : pockets_) {
            if (p.active && p.code == keyCode) {
                const float held = p.holdTime;
                p.active = false;
                if (held >= 0.16f) {
                    const float charge = std::clamp((held - 0.14f) / 0.70f, 0.35f, 1.0f);
                    spawnRipple(p.wx, p.wz, p.depthScale * (1.15f + 0.35f * charge), p.normY >= 0.46f,
                                0.48f + 0.22f * charge, 2.0f + 0.45f * charge);
                    spawnBubbleCluster(p.normX, std::max(p.normY, 0.65f), 6);
                    sunburstEnergy_ = std::min(1.6f, sunburstEnergy_ + 0.25f * charge);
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
        wavePhase_ += dt * (0.76f * settings.waveSpeed);

        sunburstEnergy_ *= std::exp(-dt * 2.10f);
        if (sunburstEnergy_ < 0.001f) sunburstEnergy_ = 0.0f;

        if (swellStrength_ > 0.001f) {
            swellPhase_ += dt * (1.45f * settings.rippleSpeed);
            swellStrength_ *= std::exp(-dt * 1.15f);
            if (swellStrength_ < 0.002f || swellPhase_ > 4.8f) {
                swellStrength_ = 0.0f;
            }
        }

        for (auto& r : ripples_) {
            if (!r.active) continue;
            r.age += dt * settings.rippleSpeed;
            if (r.age >= r.duration) r.active = false;
        }

        for (auto& p : pockets_) {
            if (!p.active) continue;
            p.holdTime += dt;
            p.bubbleEmitTimer += dt;
            if (p.bubbleEmitTimer >= 0.13f) {
                p.bubbleEmitTimer = 0.0f;
                spawnBubbleCluster(p.normX, std::max(p.normY, 0.72f), 1);
            }
        }

        // Advance rising underwater crystal air bubbles from seabed up through the water surface!
        for (auto& b : bubbles_) {
            if (!b.active) continue;
            if (b.ambient) {
                if (settings.waveSpeed > 0.0001f) {
                    const float sp = settings.waveSpeed;
                    b.y -= b.vy * dt * sp;
                    b.wobblePhase += dt * (2.6f * sp);
                    b.age += dt * sp;
                    if (b.y < 0.04f) {
                        b.y = 0.96f;
                        b.x = 0.06f + 0.88f * nextRand();
                    }
                }
                continue;
            }
            b.age += dt;
            b.y -= b.vy * dt;
            b.wobblePhase += dt * 4.4f;
            if (b.age >= b.life || b.y < 0.02f) {
                b.active = false;
            }
        }
    }

    bool hasContinuousMotion() const {
        if (paused) return false;
        if (settings.waveSpeed > 0.001f) return true;
        if (sunburstEnergy_ > 0.002f || swellStrength_ > 0.002f) return true;
        for (const auto& r : ripples_) if (r.active) return true;
        for (const auto& p : pockets_) if (p.active) return true;
        for (const auto& b : bubbles_) if (b.active && !b.ambient) return true;
        return false;
    }

    void fillGpuData(FrameCB& cb, CanopyEventsCB& ev, uint32_t width, uint32_t height) const {
        const float w = static_cast<float>(std::max(1u, width));
        const float h = static_cast<float>(std::max(1u, height));
        const float aspect = w / h;
        const CanopyPalette pal = getPalette(settings.canopyPalette);

        uint32_t rippleCount = 0;
        for (const auto& r : ripples_) {
            if (!r.active || rippleCount >= kMaxRipples) continue;
            const float age01 = std::clamp(r.age / std::max(0.05f, r.duration), 0.0f, 1.0f);
            const float ease = 1.0f - std::pow(1.0f - age01, 1.65f);
            const float curRad = (0.18f + ease * r.maxRadius) * r.depthScale;
            const float env = std::sin(std::min(1.0f, age01 * 7.0f) * (kPi * 0.5f)) *
                              std::pow(1.0f - age01, 1.32f);
            const float flash = std::pow(std::clamp(1.0f - age01 * 3.6f, 0.0f, 1.0f), 1.4f);

            ev.rippleXZ[rippleCount] = {r.wx, r.wz, curRad, r.wavelength * r.depthScale};
            ev.rippleAmp[rippleCount] = {
                r.amplitude * env * settings.rippleAmplitude,
                age01,
                flash * settings.rippleAmplitude,
                r.seabedOrigin ? -r.depthScale : r.depthScale
            };
            ++rippleCount;
        }
        for (uint32_t i = rippleCount; i < kMaxRipples; ++i) {
            ev.rippleXZ[i] = {0.0f, 0.0f, 0.0f, 1.0f};
            ev.rippleAmp[i] = {0.0f, 1.0f, 0.0f, 1.0f};
        }

        uint32_t pocketCount = 0;
        for (const auto& p : pockets_) {
            if (!p.active || pocketCount >= kMaxPockets) continue;
            const float charge = std::clamp(p.holdTime / 0.30f, 0.15f, 1.0f);
            ev.pockets[pocketCount] = {p.wx, p.wz, 1.35f * p.depthScale, charge};
            ++pocketCount;
        }
        for (uint32_t i = pocketCount; i < kMaxPockets; ++i) {
            ev.pockets[i] = {0.0f, 0.0f, 1.0f, 0.0f};
        }

        uint32_t bubbleCount = 0;
        if (settings.bubbleAmount > 0.005f) {
            for (const auto& b : bubbles_) {
                if (!b.active || bubbleCount >= kMaxBubbles) continue;
                const float bx = b.x + std::sin(b.wobblePhase) * b.wobbleAmp;
                float alpha = 1.0f;
                if (b.ambient) {
                    alpha = std::sin(std::clamp(b.y, 0.0f, 1.0f) * kPi) * 0.72f;
                } else {
                    const float t01 = std::clamp(b.age / std::max(0.1f, b.life), 0.0f, 1.0f);
                    alpha = std::sin(std::min(1.0f, t01 * 5.0f) * (kPi * 0.5f)) *
                            std::pow(1.0f - t01, 0.65f);
                }
                ev.bubbles[bubbleCount++] = {
                    bx,
                    b.y,
                    b.radius,
                    alpha * settings.bubbleAmount
                };
            }
        }
        for (uint32_t i = bubbleCount; i < kMaxBubbles; ++i) {
            ev.bubbles[i] = {-1.0f, -1.0f, 0.001f, 0.0f};
        }

        cb.screenParams = {w, h, aspect, hasContinuousMotion() ? simTime_ : 0.0f};
        cb.waveParams = {wavePhase_, settings.waveHeight, settings.waveScale, settings.sunX};
        cb.opticsA = {
            settings.sunlightIntensity,
            settings.canopyOpacity * 0.01f,
            settings.prismDispersion,
            settings.sparkleIntensity
        };
        cb.opticsB = {
            settings.godRayIntensity,
            settings.rippleAmplitude,
            settings.bubbleAmount,
            sunburstEnergy_
        };
        cb.bgParams = {
            settings.backgroundBrightness * 0.01f,
            settings.backgroundOpacity * 0.01f,
            settings.depthClarity,
            settings.suspendedDust
        };
        cb.bgHuePalette = {
            settings.waterHue * (kPi / 180.0f),
            static_cast<float>(settings.canopyPalette),
            swellPhase_,
            swellStrength_
        };
        cb.abyssColor = pal.abyss;
        cb.shallowColor = pal.shallow;
        cb.sunColor = pal.sun;
        cb.rayColor = pal.ray;
        cb.eventCounts = {
            static_cast<float>(rippleCount),
            static_cast<float>(pocketCount),
            static_cast<float>(bubbleCount),
            settings.seabedCaustics
        };
        cb.bloomParams = {1.42f, 3.45f, 1.04f, settings.seabedRelief};
        cb.seabedParams = {settings.seabedDetail, 0.0f, 0.0f, 0.0f};
        cb.pad1 = cb.pad2 = cb.pad3 = {0.0f, 0.0f, 0.0f, 0.0f};
    }

    size_t activeRippleCount() const {
        size_t n = 0;
        for (const auto& r : ripples_) if (r.active) ++n;
        return n;
    }
    size_t activePocketCount() const {
        size_t n = 0;
        for (const auto& p : pockets_) if (p.active) ++n;
        return n;
    }
    size_t activeBubbleCount() const {
        size_t n = 0;
        for (const auto& b : bubbles_) if (b.active) ++n;
        return n;
    }
    float sunburstEnergy() const { return sunburstEnergy_; }
    float swellStrength() const { return swellStrength_; }

private:
    float nextRand() {
        rngState_ = rngState_ * 1664525u + 1013904223u;
        return static_cast<float>((rngState_ >> 8) & 0x00FFFFFFu) / 16777216.0f;
    }

    void initAmbientBubbles() {
        for (size_t i = 0; i < 18; ++i) {
            auto& b = bubbles_[i];
            b.active = true;
            b.ambient = true;
            b.x = 0.06f + 0.88f * nextRand();
            b.y = 0.08f + 0.86f * nextRand();
            b.vy = 0.07f + 0.11f * nextRand();
            b.radius = 0.0042f + 0.0078f * nextRand();
            b.wobblePhase = nextRand() * kTwoPi;
            b.wobbleAmp = 0.004f + 0.007f * nextRand();
        }
    }

    void spawnBubbleCluster(float normX, float normY, int count) {
        int spawned = 0;
        for (size_t i = 18; i < bubbles_.size() && spawned < count; ++i) {
            if (bubbles_[i].active) continue;
            auto& b = bubbles_[i];
            b.active = true;
            b.ambient = false;
            b.x = std::clamp(normX + (nextRand() - 0.5f) * 0.07f, 0.02f, 0.98f);
            b.y = std::clamp(normY + (nextRand() - 0.3f) * 0.08f, 0.15f, 0.96f);
            b.vy = 0.19f + 0.25f * nextRand();
            b.radius = 0.0052f + 0.0110f * nextRand();
            b.wobblePhase = nextRand() * kTwoPi;
            b.wobbleAmp = 0.005f + 0.009f * nextRand();
            b.age = 0.0f;
            b.life = 1.8f + 1.4f * nextRand();
            ++spawned;
        }
    }

    void spawnRipple(float wx, float wz, float depthScale, bool seabedOrigin, float amp, float duration) {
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
        r.seabedOrigin = seabedOrigin;
        r.age = 0.0f;
        r.duration = duration;
        r.maxRadius = 4.6f;
        r.wavelength = 1.05f;
        r.amplitude = amp;
    }

    std::array<CanopyRipple3D, kMaxRipples> ripples_{};
    std::array<HeldAirPocket, kMaxPockets> pockets_{};
    std::array<RisingBubble, kMaxBubbles> bubbles_{};

    float simTime_ = 0.0f;
    float wavePhase_ = 0.0f;
    float sunburstEnergy_ = 0.0f;
    float swellPhase_ = 0.0f;
    float swellStrength_ = 0.0f;
    float lastAspect_ = 1920.0f / 720.0f;
    bool draggingSun_ = false;
    uint32_t rngState_ = 0x91E4A73Bu;
};

} // namespace underwatercanopy

#pragma once

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace opalfluid {

constexpr float kPi = 3.14159265359f;
constexpr float kTwoPi = 6.28318530718f;

constexpr uint32_t kVelWidth = 384;
constexpr uint32_t kVelHeight = 144;
constexpr uint32_t kDyeWidth = 1280;
constexpr uint32_t kDyeHeight = 480;

constexpr uint32_t kMaxSplats = 16;
constexpr uint32_t kMaxVortices = 8;

struct Float4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
};

struct alignas(16) FrameCB {
    Float4 screenParams;   // outW, outH, aspect, simTime
    Float4 simParams;      // dt, flowSpeed, turbulence, viscosity
    Float4 styleParams;    // paletteIdx, opalBrightness, fluidOpacity(0..1), iridescence
    Float4 materialParams; // glitterAmount, reliefGloss, veinSharpness, opalHueRad
    Float4 bgParams;       // bgBrightness(0..2), bgOpacity(0..1), surgeStrength, surgePhase
    Float4 eventCounts;    // splatCount, vortexCount, sunburstEnergy, seedFlag
    Float4 gridInv;        // invVelW, invVelH, invDyeW, invDyeH
    Float4 bloomParams;    // bloomThresh, bloomGain, exposure, unused
    Float4 pad0;
    Float4 pad1;
    Float4 pad2;
    Float4 pad3;
    Float4 pad4;
    Float4 pad5;
    Float4 pad6;
    Float4 pad7;
};
static_assert(sizeof(FrameCB) == 256, "FrameCB must be 256 bytes");

struct alignas(16) FluidEventsCB {
    std::array<Float4, kMaxSplats> splatPosDir{}; // uvX, uvY, velX, velY
    std::array<Float4, kMaxSplats> splatParam{};  // radius, forceGain, pigmentGain, huePhase
    std::array<Float4, kMaxVortices> vortices{};  // uvX, uvY, radius, spinCharge (signed)
    // 16 + 16 + 8 = 40 float4s = 640 bytes; pad to 768 bytes (multiple of 256 bytes!)
    std::array<Float4, 8> pad{};
};
static_assert(sizeof(FluidEventsCB) == 768, "FluidEventsCB must be 768 bytes");

struct Settings {
    int fluidPalette = 0; // 0=Obsidian Opal, 1=Porcelain Opal, 2=Smokey Ink Rift, 3=Liquid Prism
    float opalBrightness = 1.45f;
    float fluidOpacity = 100.0f; // 0..100%
    float iridescence = 1.15f;
    float glitterAmount = 1.10f;
    float reliefGloss = 1.05f;
    float veinSharpness = 1.15f;
    float flowSpeed = 1.0f;
    float turbulence = 1.10f;
    float viscosity = 1.0f;

    float keyForce = 1.25f;
    float keyPigment = 1.15f;
    bool holdVortex = true;
    bool spaceSurge = true;

    float backgroundBrightness = 100.0f; // 0..200%
    float backgroundOpacity = 100.0f;    // 0..100%
    float opalHue = 0.0f;                // 0..360 deg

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

            readInt("fluidPalette", fluidPalette, 0, 3);
            readFloat("opalBrightness", opalBrightness, 0.0f, 3.0f);
            readFloat("fluidOpacity", fluidOpacity, 0.0f, 100.0f);
            readFloat("iridescence", iridescence, 0.0f, 2.2f);
            readFloat("glitterAmount", glitterAmount, 0.0f, 2.2f);
            readFloat("reliefGloss", reliefGloss, 0.0f, 2.0f);
            readFloat("veinSharpness", veinSharpness, 0.3f, 2.0f);
            readFloat("flowSpeed", flowSpeed, 0.0f, 2.5f);
            readFloat("turbulence", turbulence, 0.0f, 2.2f);
            readFloat("viscosity", viscosity, 0.3f, 2.2f);

            readFloat("keyForce", keyForce, 0.0f, 2.4f);
            readFloat("keyPigment", keyPigment, 0.0f, 2.2f);
            readBool("holdVortex", holdVortex);
            readBool("spaceSurge", spaceSurge);

            readFloat("backgroundBrightness", backgroundBrightness, 0.0f, 200.0f);
            readFloat("backgroundOpacity", backgroundOpacity, 0.0f, 100.0f);
            readFloat("opalHue", opalHue, 0.0f, 360.0f);
        } catch (...) {
        }
    }
};

struct FluidSplat {
    float x = 0.5f;
    float y = 0.5f;
    float dirX = 1.0f;
    float dirY = 0.0f;
    float radius = 0.065f;
    float force = 1.0f;
    float pigment = 1.0f;
    float huePhase = 0.0f;
    float age = 0.0f;
    float duration = 0.28f;
    bool active = false;
};

struct HeldVortex {
    std::string code;
    float x = 0.5f;
    float y = 0.5f;
    float holdTime = 0.0f;
    float spinSign = 1.0f;
    bool active = false;
};

class Simulation {
public:
    Settings settings;
    bool paused = false;

    bool consumeReseedRequest() {
        const bool req = reseedRequested_;
        reseedRequested_ = false;
        return req;
    }

    void requestReseed() {
        reseedRequested_ = true;
    }

    void onSettingsUpdated(int prevPalette) {
        if (settings.fluidPalette != prevPalette) {
            reseedRequested_ = true;
        }
    }

    bool hitTestCanvas(float /*normX*/, float /*normY*/) const {
        return true; // Allow live fluid stirring & painting anywhere on the wallpaper!
    }

    void onPointerDown(float normX, float normY) {
        dragging_ = true;
        lastPtrX_ = std::clamp(normX, 0.01f, 0.99f);
        lastPtrY_ = std::clamp(normY, 0.01f, 0.99f);
        const float angle = nextRand() * kTwoPi;
        spawnSplat(lastPtrX_, lastPtrY_, std::cos(angle) * 0.75f, std::sin(angle) * 0.75f,
                   0.072f, 1.15f, 1.10f, nextHuePhase(), 0.24f);
    }

    void onPointerMove(float normX, float normY) {
        if (!dragging_) return;
        const float x = std::clamp(normX, 0.01f, 0.99f);
        const float y = std::clamp(normY, 0.01f, 0.99f);
        const float dx = x - lastPtrX_;
        const float dy = y - lastPtrY_;
        const float dist = std::sqrt(dx * dx + dy * dy);
        if (dist > 0.004f) {
            const float invD = 1.0f / dist;
            const float speedScale = std::clamp(dist * 24.0f, 0.45f, 2.2f);
            spawnSplat(x, y, dx * invD * speedScale, dy * invD * speedScale,
                       0.068f, 1.35f, 1.05f, nextHuePhase(), 0.16f);
            lastPtrX_ = x;
            lastPtrY_ = y;
        }
    }

    void onPointerUp() {
        dragging_ = false;
    }

    void resetInput() {
        dragging_ = false;
        for (auto& v : vortices_) v.active = false;
    }

    void onKeyDown(const char* code, float normX, float normY, double /*seconds*/) {
        const std::string keyCode = code ? std::string(code) : std::string();
        const float x = std::clamp(normX, 0.02f, 0.98f);
        const float y = std::clamp(normY, 0.02f, 0.98f);

        // Spacebar: full-width diagonal river surge sweeping marble veins across the keyboard!
        if (keyCode == "Space") {
            if (settings.spaceSurge) {
                surgeStrength_ = 1.45f;
                surgePhase_ = 0.0f;
            }
            for (int i = 0; i < 4; ++i) {
                const float fx = 0.16f + 0.22f * static_cast<float>(i);
                const float fy = 0.22f + 0.18f * static_cast<float>(i);
                spawnSplat(fx, fy, 1.25f, 0.55f, 0.095f, 1.35f, 0.95f, nextHuePhase(), 0.34f);
            }
            return;
        }

        // Enter: twin-vortex central opal bloom fountain!
        if (keyCode == "Enter" || keyCode == "NumpadEnter") {
            sunburstEnergy_ = std::min(1.8f, sunburstEnergy_ + 1.25f);
            const float h0 = nextHuePhase();
            spawnSplat(0.46f, 0.46f, -1.15f, -0.65f, 0.095f, 1.55f, 1.45f, h0, 0.36f);
            spawnSplat(0.54f, 0.54f,  1.15f,  0.65f, 0.095f, 1.55f, 1.45f, std::fmod(h0 + 0.35f, 1.0f), 0.36f);
            return;
        }

        // Regular key: directional fluid ribbon impulse following typing motion from previous key!
        float dx = x - lastKeyX_;
        float dy = y - lastKeyY_;
        const float d2 = dx * dx + dy * dy;
        if (hasLastKey_ && d2 > 0.0004f && d2 < 0.36f) {
            const float inv = 1.0f / std::sqrt(d2);
            dx *= inv;
            dy *= inv;
        } else {
            // Diagonal river swirl fallback alternating smoothly
            const float ang = (keyCounter_ & 1) ? 0.52f : -2.62f;
            dx = std::cos(ang + (nextRand() - 0.5f) * 0.65f);
            dy = std::sin(ang + (nextRand() - 0.5f) * 0.65f);
        }
        lastKeyX_ = x;
        lastKeyY_ = y;
        hasLastKey_ = true;
        ++keyCounter_;

        spawnSplat(x, y, dx * 1.15f, dy * 1.15f, 0.075f, 1.25f, 1.20f, nextHuePhase(), 0.28f);
        sunburstEnergy_ = std::min(1.6f, sunburstEnergy_ + 0.08f);

        if (settings.holdVortex && !keyCode.empty()) {
            for (auto& v : vortices_) {
                if (v.active && v.code == keyCode) {
                    v.x = x;
                    v.y = y;
                    return;
                }
            }
            for (auto& v : vortices_) {
                if (!v.active) {
                    v.active = true;
                    v.code = keyCode;
                    v.x = x;
                    v.y = y;
                    v.holdTime = 0.0f;
                    v.spinSign = (keyCounter_ & 1) ? 1.0f : -1.0f;
                    break;
                }
            }
        }
    }

    void onKeyUp(const char* code, double /*seconds*/) {
        if (!code || !*code) return;
        const std::string keyCode(code);
        for (auto& v : vortices_) {
            if (v.active && v.code == keyCode) {
                const float held = v.holdTime;
                v.active = false;
                if (held >= 0.16f) {
                    const float charge = std::clamp((held - 0.14f) / 0.65f, 0.35f, 1.0f);
                    const float ang = nextRand() * kTwoPi;
                    spawnSplat(v.x, v.y, std::cos(ang) * (1.2f + 0.6f * charge),
                               std::sin(ang) * (1.2f + 0.6f * charge),
                               0.085f + 0.025f * charge, 1.45f * charge, 1.35f * charge,
                               nextHuePhase(), 0.34f);
                }
                break;
            }
        }
    }

    void step(float dt) {
        if (paused || dt <= 0.0f) return;
        dt = std::min(dt, 0.04f);
        lastDt_ = dt;

        const bool activeMotion = hasContinuousMotion();
        if (!activeMotion) return;

        simTime_ += dt;
        fluidTime_ += dt * std::max(settings.flowSpeed, 0.0f);

        sunburstEnergy_ *= std::exp(-dt * 2.15f);
        if (sunburstEnergy_ < 0.001f) sunburstEnergy_ = 0.0f;

        if (surgeStrength_ > 0.001f) {
            surgePhase_ += dt * 1.90f;
            surgeStrength_ *= std::exp(-dt * 1.55f);
            if (surgeStrength_ < 0.002f) surgeStrength_ = 0.0f;
        }

        for (auto& s : splats_) {
            if (!s.active) continue;
            s.age += dt;
            if (s.age >= s.duration) s.active = false;
        }

        for (auto& v : vortices_) {
            if (!v.active) continue;
            v.holdTime += dt;
        }

        // Keep fluid coasting briefly after impulses expire so Navier-Stokes velocity settles gracefully!
        if (hasActiveImpulses()) {
            settleTimer_ = 2.6f;
        } else if (settleTimer_ > 0.0f) {
            settleTimer_ = std::max(0.0f, settleTimer_ - dt);
        }
    }

    bool hasActiveImpulses() const {
        if (dragging_) return true;
        if (surgeStrength_ > 0.002f || sunburstEnergy_ > 0.002f) return true;
        for (const auto& s : splats_) if (s.active) return true;
        for (const auto& v : vortices_) if (v.active) return true;
        return false;
    }

    bool hasContinuousMotion() const {
        if (paused) return false;
        if (reseedRequested_) return true;
        if (settings.flowSpeed > 0.001f) return true;
        if (hasActiveImpulses() || settleTimer_ > 0.001f) return true;
        return false;
    }

    void fillGpuData(FrameCB& cb, FluidEventsCB& ev, uint32_t width, uint32_t height, bool doSeed) const {
        const float w = static_cast<float>(std::max(1u, width));
        const float h = static_cast<float>(std::max(1u, height));
        const float aspect = w / h;

        uint32_t splatCount = 0;
        for (const auto& s : splats_) {
            if (!s.active || splatCount >= kMaxSplats) continue;
            const float t01 = std::clamp(s.age / std::max(0.05f, s.duration), 0.0f, 1.0f);
            const float env = std::sin(std::min(1.0f, t01 * 5.0f) * (kPi * 0.5f)) *
                              std::pow(1.0f - t01, 1.25f);
            ev.splatPosDir[splatCount] = {s.x, s.y, s.dirX, s.dirY};
            ev.splatParam[splatCount] = {
                s.radius,
                s.force * env * settings.keyForce,
                s.pigment * env * settings.keyPigment,
                s.huePhase
            };
            ++splatCount;
        }
        for (uint32_t i = splatCount; i < kMaxSplats; ++i) {
            ev.splatPosDir[i] = {0.0f, 0.0f, 0.0f, 0.0f};
            ev.splatParam[i] = {0.05f, 0.0f, 0.0f, 0.0f};
        }

        uint32_t vortexCount = 0;
        for (const auto& v : vortices_) {
            if (!v.active || vortexCount >= kMaxVortices) continue;
            const float charge = std::clamp(v.holdTime / 0.25f, 0.20f, 1.0f);
            ev.vortices[vortexCount++] = {
                v.x,
                v.y,
                0.095f + 0.025f * charge,
                v.spinSign * charge * settings.keyForce
            };
        }
        for (uint32_t i = vortexCount; i < kMaxVortices; ++i) {
            ev.vortices[i] = {0.0f, 0.0f, 0.05f, 0.0f};
        }
        for (auto& p : ev.pad) p = {0.0f, 0.0f, 0.0f, 0.0f};

        const bool motion = hasContinuousMotion();
        cb.screenParams = {w, h, aspect, motion ? simTime_ : 0.0f};
        cb.simParams = {
            motion ? std::clamp(lastDt_, 1.0f / 120.0f, 0.033f) : 0.0f,
            settings.flowSpeed,
            settings.turbulence,
            settings.viscosity
        };
        cb.styleParams = {
            static_cast<float>(settings.fluidPalette),
            settings.opalBrightness,
            settings.fluidOpacity * 0.01f,
            settings.iridescence
        };
        cb.materialParams = {
            settings.glitterAmount,
            settings.reliefGloss,
            settings.veinSharpness,
            settings.opalHue * (kPi / 180.0f)
        };
        cb.bgParams = {
            settings.backgroundBrightness * 0.01f,
            settings.backgroundOpacity * 0.01f,
            surgeStrength_,
            surgePhase_
        };
        cb.eventCounts = {
            static_cast<float>(splatCount),
            static_cast<float>(vortexCount),
            sunburstEnergy_,
            doSeed ? 1.0f : 0.0f
        };
        cb.gridInv = {
            1.0f / static_cast<float>(kVelWidth),
            1.0f / static_cast<float>(kVelHeight),
            1.0f / static_cast<float>(kDyeWidth),
            1.0f / static_cast<float>(kDyeHeight)
        };
        cb.bloomParams = {0.82f, 0.25f, 1.18f, fluidTime_};
        cb.pad0 = cb.pad1 = cb.pad2 = cb.pad3 = cb.pad4 = cb.pad5 = cb.pad6 = cb.pad7 = {0.0f, 0.0f, 0.0f, 0.0f};
    }

    size_t activeSplatCount() const {
        size_t n = 0;
        for (const auto& s : splats_) if (s.active) ++n;
        return n;
    }
    size_t activeVortexCount() const {
        size_t n = 0;
        for (const auto& v : vortices_) if (v.active) ++n;
        return n;
    }
    float surgeStrength() const { return surgeStrength_; }
    float sunburstEnergy() const { return sunburstEnergy_; }

private:
    float nextRand() {
        rngState_ = rngState_ * 1664525u + 1013904223u;
        return static_cast<float>((rngState_ >> 8) & 0x00FFFFFFu) / 16777216.0f;
    }

    float nextHuePhase() {
        hueCursor_ = std::fmod(hueCursor_ + 0.19f + 0.12f * nextRand(), 1.0f);
        return hueCursor_;
    }

    void spawnSplat(float x, float y, float dx, float dy, float radius,
                    float force, float pigment, float huePhase, float duration) {
        size_t slot = 0;
        float oldest = -1.0f;
        for (size_t i = 0; i < splats_.size(); ++i) {
            if (!splats_[i].active) {
                slot = i;
                break;
            }
            if (splats_[i].age > oldest) {
                oldest = splats_[i].age;
                slot = i;
            }
        }
        auto& s = splats_[slot];
        s.active = true;
        s.x = x;
        s.y = y;
        s.dirX = dx;
        s.dirY = dy;
        s.radius = radius;
        s.force = force;
        s.pigment = pigment;
        s.huePhase = huePhase;
        s.age = 0.0f;
        s.duration = duration;
        settleTimer_ = std::max(settleTimer_, 2.6f);
    }

    std::array<FluidSplat, kMaxSplats> splats_{};
    std::array<HeldVortex, kMaxVortices> vortices_{};

    float simTime_ = 0.0f;
    float fluidTime_ = 0.0f;
    float lastDt_ = 1.0f / 60.0f;
    float surgeStrength_ = 0.0f;
    float surgePhase_ = 0.0f;
    float sunburstEnergy_ = 0.0f;
    float settleTimer_ = 0.0f;
    float hueCursor_ = 0.12f;

    float lastKeyX_ = 0.5f;
    float lastKeyY_ = 0.5f;
    bool hasLastKey_ = false;
    uint32_t keyCounter_ = 0;

    bool dragging_ = false;
    float lastPtrX_ = 0.5f;
    float lastPtrY_ = 0.5f;
    bool reseedRequested_ = true;
    uint32_t rngState_ = 0x5B2E94C1u;
};

} // namespace opalfluid

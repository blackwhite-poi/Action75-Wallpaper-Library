#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace sunsetdoves {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr uint32_t kMaxDoves = 96;

struct Float4 {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 0.0f;
};

struct FrameCB {
    Float4 screenParams; // screenW, screenH, aspect, time
    Float4 cloudParams;  // cloudPhase, cloudScale, cloudBrightness, cloudOpacity
    Float4 cloudStyle;   // iridescenceGlint, painterlyGrain, gustBoost, skyPalette
    Float4 skyParams;    // bgBrightness, bgOpacity, sunsetWarmth, skyStars
    Float4 skyColor;     // skyHueCos, skyHueSin, cadenceWarmth, reserved
    Float4 doveParams;   // doveBrightness, doveOpacity, sunsetRimGlow, doveScale
    Float4 sunDir;       // xyz = normalized sun vector (upper-left sunset), w = reserved
    Float4 pad[9];       // exact 256-byte alignment
};
static_assert(sizeof(FrameCB) == 256);

struct GpuDove {
    Float4 posScale; // xyz = screen-uv (x,y) + depth z in [0.15, 1.0], w = worldScale
    Float4 dirRoll;  // xyz = 3D unit velocity direction, w = bank roll (radians)
    Float4 wing;     // x = flapPhase, y = glideBlend (0=flap, 1=soar), z = alpha, w = sunWarmTint
};
static_assert(sizeof(GpuDove) == 48);

struct Settings {
    bool dovesEnabled = true;
    float doveBrightness = 1.1f;
    float doveOpacity = 1.0f;
    float sunsetRimGlow = 1.1f;
    float doveScale = 1.0f;
    float flightSpeed = 1.0f;
    int flockPerKey = 2;
    bool holdFlock = true;
    bool ambientDoves = true;

    float cloudBrightness = 1.0f;
    float cloudOpacity = 1.0f;
    float iridescenceGlint = 0.75f;
    float cloudSpeed = 1.0f;
    float cloudScale = 1.0f;
    float painterlyGrain = 1.0f;

    float backgroundBrightness = 1.0f;
    float backgroundOpacity = 1.0f;
    int skyPalette = 0;
    float sunsetWarmth = 1.0f;
    float skyHue = 0.0f;
    float skyStars = 0.65f;

    void parseJson(const char* text) {
        if (!text || !*text) return;
        const auto doc = nlohmann::json::parse(text, nullptr, false);
        if (!doc.is_object()) return;

        auto readFloat = [&](const char* id, float& target, float lo, float hi) {
            const auto it = doc.find(id);
            if (it != doc.end() && it->is_number()) {
                const double v = it->get<double>();
                if (std::isfinite(v)) {
                    target = static_cast<float>(std::clamp(v, static_cast<double>(lo), static_cast<double>(hi)));
                }
            }
        };
        auto readInt = [&](const char* id, int& target, int lo, int hi) {
            const auto it = doc.find(id);
            if (it != doc.end() && it->is_number()) {
                const double v = it->get<double>();
                if (std::isfinite(v)) {
                    target = std::clamp(static_cast<int>(std::lround(v)), lo, hi);
                }
            }
        };
        auto readBool = [&](const char* id, bool& target) {
            const auto it = doc.find(id);
            if (it != doc.end() && it->is_boolean()) {
                target = it->get<bool>();
            }
        };
        auto readPercent = [&](const char* id, float& target, float lo, float hi) {
            const auto it = doc.find(id);
            if (it != doc.end() && it->is_number()) {
                const double v = it->get<double>();
                if (std::isfinite(v)) {
                    target = static_cast<float>(std::clamp(v, static_cast<double>(lo), static_cast<double>(hi)) / 100.0);
                }
            }
        };

        readBool("dovesEnabled", dovesEnabled);
        readFloat("doveBrightness", doveBrightness, 0.0f, 2.0f);
        readPercent("doveOpacity", doveOpacity, 0.0f, 100.0f);
        readFloat("sunsetRimGlow", sunsetRimGlow, 0.0f, 2.0f);
        readFloat("doveScale", doveScale, 0.5f, 1.8f);
        readFloat("flightSpeed", flightSpeed, 0.4f, 2.0f);
        readInt("flockPerKey", flockPerKey, 1, 5);
        readBool("holdFlock", holdFlock);
        readBool("ambientDoves", ambientDoves);

        readFloat("cloudBrightness", cloudBrightness, 0.0f, 1.8f);
        readPercent("cloudOpacity", cloudOpacity, 0.0f, 100.0f);
        readFloat("iridescenceGlint", iridescenceGlint, 0.0f, 1.5f);
        readFloat("cloudSpeed", cloudSpeed, 0.0f, 2.5f);
        readFloat("cloudScale", cloudScale, 0.7f, 1.4f);
        readFloat("painterlyGrain", painterlyGrain, 0.0f, 1.5f);

        readPercent("backgroundBrightness", backgroundBrightness, 0.0f, 200.0f);
        readPercent("backgroundOpacity", backgroundOpacity, 0.0f, 100.0f);
        readInt("skyPalette", skyPalette, 0, 3);
        readFloat("sunsetWarmth", sunsetWarmth, 0.4f, 1.6f);
        readFloat("skyHue", skyHue, 0.0f, 360.0f);
        readFloat("skyStars", skyStars, 0.0f, 1.5f);
    }
};

struct Dove {
    float x = 0.5f;      // normalized UV x
    float y = 0.5f;      // normalized UV y
    float z = 0.4f;      // depth: 0.18 = near foreground, 0.95 = deep distant haze
    float vx = 0.25f;    // velocity in aspect-corrected units/s
    float vy = -0.15f;
    float vz = 0.04f;
    float roll = 0.0f;
    float baseScale = 0.07f;
    float flapPhase = 0.0f;
    float flapFreq = 5.5f;
    float glideBlend = 0.0f;
    float age = 0.0f;
    float maxAge = 6.5f;
    float turnCurve = 0.0f;
    float warmBias = 0.0f;
    bool ambient = false;
};

struct HeldKey {
    std::string code;
    float x = 0.5f;
    float y = 0.5f;
    float age = 0.0f;
};

class Simulation {
public:
    Simulation() {
        resetScene();
    }

    Settings settings;
    bool paused = false;

    void resetScene() {
        rng_ = 0x504E5375u;
        doves_.clear();
        held_.clear();
        simTime_ = 0.0f;
        cloudPhase_ = 0.0f;
        gustBoost_ = 0.0f;
        cadence_ = 0.0f;
        ambientTimer_ = 0.35f;
        hasLastKey_ = false;

        // Seed 4 peaceful distant sunlit doves gliding gracefully across the sunset clouds on startup
        for (int i = 0; i < 4; ++i) {
            spawnAmbientDove(0.18f + 0.22f * static_cast<float>(i), 0.28f + 0.14f * std::sin(i * 1.9f));
        }
    }

    void resetInput() {
        held_.clear();
        hasLastKey_ = false;
        cadence_ = 0.0f;
        gustBoost_ = 0.0f;
    }

    void onKeyDown(const char* code, float x, float y, double now, float aspect) {
        if (paused || !std::isfinite(x) || !std::isfinite(y)) return;
        x = std::clamp(x, 0.0f, 1.0f);
        y = std::clamp(y, 0.0f, 1.0f);
        const std::string keyCode = code ? code : "";

        if (!keyCode.empty()) {
            for (const auto& h : held_) {
                if (h.code == keyCode) return;
            }
        }

        // Compute natural horizontal flow bias from typing trajectory
        float flowDirX = (x > 0.62f) ? -0.65f : 0.78f;
        const double dt = hasLastKey_ ? std::max(0.01, now - lastKeyTime_) : 99.0;
        if (hasLastKey_ && dt < 0.75) {
            const float dx = (x - lastKeyX_) * aspect;
            if (std::abs(dx) > 0.04f) {
                flowDirX = (dx > 0.0f) ? 0.88f : -0.82f;
            }
        }
        const float rate = static_cast<float>(std::clamp(1.0 / std::max(0.08, dt), 0.0, 10.0) / 8.0);
        cadence_ = std::clamp(cadence_ * 0.70f + rate * 0.35f + 0.12f, 0.0f, 1.0f);

        if (settings.dovesEnabled && settings.doveOpacity > 0.0f) {
            if (keyCode == "Space") {
                // Spacebar sends a gentle warm sunset updraft lifting all airborne doves + 2 graceful soaring doves
                gustBoost_ = std::min(1.5f, gustBoost_ + 0.85f);
                for (auto& d : doves_) {
                    d.vy -= 0.16f * settings.flightSpeed;
                    d.glideBlend = std::max(0.0f, d.glideBlend - 0.5f);
                }
                spawnFlock(x, y, 2, 0.75f, true);
            } else if (keyCode == "Enter" || keyCode == "NumpadEnter") {
                // Enter releases a majestic sweeping sunset flock arc across the golden cumulus!
                spawnFlock(x, y, std::min(8, settings.flockPerKey + 4), -0.85f, true);
            } else {
                spawnFlock(x, y, settings.flockPerKey, flowDirX, false);
            }
        }

        if (held_.size() >= 16) held_.erase(held_.begin());
        held_.push_back(HeldKey{keyCode, x, y, 0.0f});

        lastKeyX_ = x;
        lastKeyY_ = y;
        lastKeyTime_ = now;
        hasLastKey_ = true;
    }

    void onKeyUp(const char* code, double /*now*/) {
        if (!code || !*code) return;
        const std::string keyCode = code;
        auto it = std::find_if(held_.begin(), held_.end(),
                               [&](const HeldKey& h) { return h.code == keyCode; });
        if (it != held_.end()) {
            // Releasing a held key launches a gathered sunlit flock fanning across depths!
            if (!paused && settings.dovesEnabled && settings.holdFlock && it->age > 0.16f) {
                const int extra = std::clamp(2 + static_cast<int>(it->age * 3.5f), 2, 6);
                const float dirX = (it->x > 0.55f) ? -0.78f : 0.82f;
                spawnFlock(it->x, it->y, extra, dirX, true);
            }
            held_.erase(it);
        }
    }

    void onPointerDown(float x, float y) {
        if (paused || !settings.dovesEnabled || !std::isfinite(x) || !std::isfinite(y)) return;
        spawnFlock(std::clamp(x, 0.0f, 1.0f), std::clamp(y, 0.0f, 1.0f),
                   std::max(2, settings.flockPerKey), (x > 0.55f) ? -0.8f : 0.8f, false);
    }

    void step(float dt, float aspect) {
        dt = std::clamp(dt, 0.0f, 0.05f);
        simTime_ += dt;
        gustBoost_ *= std::exp(-dt * 1.4f);
        cadence_ *= std::exp(-dt * 0.65f);

        // Smooth continuous anime cloud drift (with gentle gust swell on Spacebar)
        cloudPhase_ += dt * settings.cloudSpeed * (1.0f + 0.55f * gustBoost_);

        for (auto& h : held_) {
            h.age += dt;
        }

        // Maintain serene ambient distant doves drifting across the sunset clouds
        if (settings.dovesEnabled && settings.ambientDoves && settings.doveOpacity > 0.0f) {
            ambientTimer_ -= dt;
            size_t ambCount = 0;
            for (const auto& d : doves_) {
                if (d.ambient) ++ambCount;
            }
            if (ambientTimer_ <= 0.0f && ambCount < 4) {
                const bool fromLeft = rand01() > 0.35f;
                spawnAmbientDove(fromLeft ? -0.06f : 1.06f, 0.18f + 0.44f * rand01(), fromLeft ? 1.0f : -1.0f);
                ambientTimer_ = 2.4f + 2.8f * rand01();
            }
        }

        const float spdMul = settings.flightSpeed;
        const size_t n = doves_.size();

        // Lightweight Boids flocking (gentle alignment + separation so flocks flow poetically without clumping!)
        for (size_t i = 0; i < n; ++i) {
            auto& d = doves_[i];
            d.age += dt;

            float sepX = 0.0f, sepY = 0.0f;
            float alignX = 0.0f, alignY = 0.0f;
            int neighbors = 0;
            if (!d.ambient) {
                for (size_t j = 0; j < n; ++j) {
                    if (i == j || doves_[j].ambient) continue;
                    const float dx = (d.x - doves_[j].x) * aspect;
                    const float dy = (d.y - doves_[j].y);
                    const float dz = (d.z - doves_[j].z) * 0.6f;
                    const float d2 = dx * dx + dy * dy + dz * dz;
                    if (d2 > 1e-5f && d2 < 0.065f) {
                        const float dist = std::sqrt(d2);
                        if (dist < 0.11f) {
                            const float push = (0.11f - dist) / 0.11f;
                            sepX += (dx / dist) * push;
                            sepY += (dy / dist) * push;
                        }
                        alignX += doves_[j].vx;
                        alignY += doves_[j].vy;
                        ++neighbors;
                    }
                }
            }

            // Natural aerodynamic flight arc: strong initial climb -> smooth thermal glide
            const float prevVx = d.vx;
            const float prevVy = d.vy;
            if (!d.ambient) {
                const float climbDecay = std::exp(-d.age * 1.15f);
                // Smooth curving trajectory across the sky
                d.vx += (d.turnCurve * 0.14f + sepX * 0.42f) * dt;
                d.vy += (-0.09f * climbDecay + 0.045f * std::sin(d.age * 1.4f + d.warmBias * 6.0f) + sepY * 0.42f) * dt;
                if (neighbors > 0) {
                    const float invN = 1.0f / static_cast<float>(neighbors);
                    d.vx += (alignX * invN - d.vx) * 0.65f * dt;
                    d.vy += (alignY * invN - d.vy) * 0.45f * dt;
                }
                // Gentle depth drift into the sunset clouds
                d.z = std::clamp(d.z + d.vz * spdMul * dt, 0.16f, 0.96f);
            } else {
                // Peaceful undulating distant glide
                d.vy += 0.022f * std::sin(simTime_ * 0.9f + d.warmBias * 12.0f) * dt;
                d.vy *= std::exp(-dt * 0.4f);
            }

            // Keep flight velocity in a graceful dove airspeed envelope
            const float targetSpd = (d.ambient ? 0.14f : (0.34f + 0.16f * (1.0f - d.z))) * spdMul;
            const float curSpd = std::max(0.05f, std::sqrt(d.vx * d.vx + d.vy * d.vy));
            const float nextSpd = curSpd + (targetSpd - curSpd) * std::min(1.0f, dt * 2.4f);
            d.vx = (d.vx / curSpd) * nextSpd;
            d.vy = (d.vy / curSpd) * nextSpd;

            // Natural banking roll proportional to lateral curvature / vertical acceleration
            const float accelCross = (d.vx * (d.vy - prevVy) - d.vy * (d.vx - prevVx)) / std::max(0.001f, dt);
            const float desiredRoll = std::clamp(
                (d.vx >= 0.0f ? 0.24f : -0.24f) + accelCross * 0.85f + 0.16f * std::sin(d.age * 1.5f + d.warmBias * 5.0f),
                -0.82f, 0.82f);
            d.roll += (desiredRoll - d.roll) * std::min(1.0f, dt * 4.5f);

            // Advance position
            d.x += (d.vx * dt) / std::max(0.5f, aspect);
            d.y += d.vy * dt;

            // Real bird wingbeat rhythm: energetic rapid wingbeats on takeoff -> alternating serene soar/flap!
            const float takeoffEnergy = std::exp(-d.age * 0.9f);
            const float cycle = std::sin(d.age * 1.05f + d.warmBias * 9.0f);
            const float desiredGlide = d.ambient
                ? (cycle > -0.15f ? 0.82f : 0.10f)
                : ((d.age > 0.75f && cycle > 0.15f && d.vy > -0.16f) ? 0.85f : 0.0f);
            d.glideBlend += (desiredGlide - d.glideBlend) * std::min(1.0f, dt * 3.8f);

            const float activeFreq = d.flapFreq * (1.0f + 0.42f * takeoffEnergy) * (0.85f + 0.25f * spdMul);
            d.flapPhase += dt * activeFreq * kTwoPi * (1.0f - 0.65f * d.glideBlend);
            if (d.flapPhase > kTwoPi) d.flapPhase -= kTwoPi;
        }

        // Cull doves that have soared gracefully past the horizon / screen bounds
        for (size_t i = 0; i < doves_.size();) {
            const auto& d = doves_[i];
            const bool outOfBounds = (d.x < -0.18f || d.x > 1.18f || d.y < -0.24f || d.y > 1.24f);
            if (d.age >= d.maxAge || (d.age > 0.45f && outOfBounds)) {
                doves_.erase(doves_.begin() + static_cast<ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
    }

    bool hasContinuousMotion() const {
        if (paused) return false;
        if (!doves_.empty()) return true;
        if (settings.cloudSpeed > 0.001f && settings.cloudOpacity > 0.0f) return true;
        if (settings.dovesEnabled && settings.ambientDoves && settings.doveOpacity > 0.0f) return true;
        return false;
    }

    void fillGpuData(FrameCB& cb,
                     std::vector<GpuDove>& farDoves,
                     std::vector<GpuDove>& nearDoves,
                     uint32_t width, uint32_t height) const {
        const float aspect = static_cast<float>(width) / static_cast<float>(std::max(1u, height));
        const float hueRad = settings.skyHue * (kPi / 180.0f);

        std::memset(&cb, 0, sizeof(cb));
        cb.screenParams = {static_cast<float>(width), static_cast<float>(height), aspect, simTime_};
        cb.cloudParams = {cloudPhase_, settings.cloudScale, settings.cloudBrightness, settings.cloudOpacity};
        cb.cloudStyle = {settings.iridescenceGlint, settings.painterlyGrain, gustBoost_,
                         static_cast<float>(settings.skyPalette)};
        cb.skyParams = {settings.backgroundBrightness, settings.backgroundOpacity,
                        settings.sunsetWarmth, settings.skyStars};
        cb.skyColor = {std::cos(hueRad), std::sin(hueRad), cadence_, 0.0f};
        cb.doveParams = {settings.doveBrightness, settings.doveOpacity,
                         settings.sunsetRimGlow, settings.doveScale};
        // Iconic upper-left golden sunset lighting matching the user's reference painting!
        cb.sunDir = {-0.76f, -0.54f, 0.36f, 0.0f};

        farDoves.clear();
        nearDoves.clear();
        if (!settings.dovesEnabled || settings.doveOpacity <= 0.001f) return;

        for (const auto& d : doves_) {
            const float fadeIn = std::clamp(d.age / 0.14f, 0.0f, 1.0f);
            const float fadeOut = std::clamp((d.maxAge - d.age) / 0.95f, 0.0f, 1.0f);
            const float edgeFade =
                std::clamp((d.x + 0.14f) / 0.14f, 0.0f, 1.0f) *
                std::clamp((1.14f - d.x) / 0.14f, 0.0f, 1.0f) *
                std::clamp((d.y + 0.18f) / 0.18f, 0.0f, 1.0f);
            const float alpha = fadeIn * fadeOut * edgeFade * settings.doveOpacity;
            if (alpha <= 0.005f) continue;

            // Perspective depth scaling: near doves look bold & majestic, distant doves look delicate in sunset haze
            const float perspScale = d.baseScale * settings.doveScale * (1.28f - 0.72f * d.z);
            const float v3Len = std::max(0.001f, std::sqrt(d.vx * d.vx + d.vy * d.vy + (d.vz * 0.55f) * (d.vz * 0.55f)));

            GpuDove gd{
                {d.x, d.y, d.z, perspScale},
                {d.vx / v3Len, d.vy / v3Len, (d.vz * 0.55f) / v3Len, d.roll},
                {d.flapPhase, d.glideBlend, alpha, d.warmBias}
            };

            if (d.z >= 0.50f) {
                farDoves.push_back(gd);
            } else {
                nearDoves.push_back(gd);
            }
        }
    }

    size_t doveCount() const { return doves_.size(); }
    size_t heldCount() const { return held_.size(); }
    float cloudPhase() const { return cloudPhase_; }

private:
    float rand01() {
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        return static_cast<float>(rng_ >> 8) * (1.0f / 16777216.0f);
    }

    void spawnFlock(float x, float y, int count, float flowDirX, bool wideFan) {
        for (int i = 0; i < count; ++i) {
            if (doves_.size() >= kMaxDoves) {
                // Evict oldest non-ambient dove first, else oldest
                auto oldest = std::find_if(doves_.begin(), doves_.end(),
                                           [](const Dove& d) { return !d.ambient; });
                doves_.erase(oldest != doves_.end() ? oldest : doves_.begin());
            }
            const float spread = wideFan ? 0.11f : 0.048f;
            const float ox = (rand01() - 0.5f) * spread + (wideFan ? (static_cast<float>(i) - 0.5f * (count - 1)) * 0.022f : 0.0f);
            const float oy = (rand01() - 0.5f) * spread * 1.55f - (wideFan ? static_cast<float>(i % 3) * 0.024f : 0.0f);

            const float depth = wideFan
                ? (0.20f + 0.58f * (static_cast<float>(i) / std::max(1, count - 1)) + (rand01() - 0.5f) * 0.10f)
                : (0.24f + 0.42f * rand01());

            const float fanAngle = (rand01() - 0.5f) * (wideFan ? 0.95f : 0.56f);
            const float baseSpeed = (0.34f + 0.18f * rand01()) * settings.flightSpeed;
            const float vx = flowDirX * baseSpeed * (0.76f + 0.46f * rand01()) + std::sin(fanAngle) * 0.16f;
            const float vy = -(0.13f + 0.22f * rand01()) * settings.flightSpeed;
            const float vz = (0.04f + 0.08f * rand01()) * (rand01() > 0.25f ? 1.0f : -0.5f);

            doves_.push_back(Dove{
                std::clamp(x + ox, 0.02f, 0.98f),
                std::clamp(y + oy, 0.05f, 0.95f),
                std::clamp(depth, 0.18f, 0.88f),
                vx, vy, vz,
                (vx >= 0.0f ? 0.26f : -0.26f) + (rand01() - 0.5f) * 0.34f,
                0.068f + 0.022f * rand01(),
                rand01() * kTwoPi,
                4.2f + 1.5f * rand01(),
                0.0f,
                0.0f,
                5.5f + 2.8f * rand01(),
                (rand01() - 0.5f) * 0.85f,
                rand01(),
                false
            });
        }
    }

    void spawnAmbientDove(float x, float y, float dirSign = 1.0f) {
        if (doves_.size() >= kMaxDoves) return;
        const float depth = 0.56f + 0.34f * rand01();
        doves_.push_back(Dove{
            x, y, depth,
            dirSign * (0.12f + 0.06f * rand01()) * settings.flightSpeed,
            -(0.015f + 0.025f * rand01()),
            (rand01() - 0.5f) * 0.01f,
            dirSign * 0.15f,
            0.056f + 0.014f * rand01(),
            rand01() * kTwoPi,
            3.6f + 0.9f * rand01(),
            0.45f,
            0.0f,
            15.0f + 5.0f * rand01(),
            0.0f,
            rand01(),
            true
        });
    }

    uint32_t rng_ = 0x504E5375u;
    float simTime_ = 0.0f;
    float cloudPhase_ = 0.0f;
    float gustBoost_ = 0.0f;
    float cadence_ = 0.0f;
    float ambientTimer_ = 0.35f;

    bool hasLastKey_ = false;
    float lastKeyX_ = 0.5f;
    float lastKeyY_ = 0.5f;
    double lastKeyTime_ = 0.0;

    std::vector<Dove> doves_;
    std::vector<HeldKey> held_;
};

} // namespace sunsetdoves

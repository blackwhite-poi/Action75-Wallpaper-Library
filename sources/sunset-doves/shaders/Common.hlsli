#ifndef SUNSET_DOVES_COMMON_HLSLI
#define SUNSET_DOVES_COMMON_HLSLI

static const float PI = 3.14159265359;
static const float TWO_PI = 6.28318530718;

cbuffer FrameCB : register(b0) {
    float4 screenParams; // screenW, screenH, aspect, time
    float4 cloudParams;  // cloudPhase, cloudScale, cloudBrightness, cloudOpacity
    float4 cloudStyle;   // iridescenceGlint, painterlyGrain, gustBoost, skyPalette
    float4 skyParams;    // bgBrightness, bgOpacity, sunsetWarmth, skyStars
    float4 skyColor;     // skyHueCos, skyHueSin, cadenceWarmth, reserved
    float4 doveParams;   // doveBrightness, doveOpacity, sunsetRimGlow, doveScale
    float4 sunDir;       // xyz = normalized sun vector, w = reserved
    float4 pad0;
    float4 pad1;
    float4 pad2;
    float4 pad3;
    float4 pad4;
    float4 pad5;
    float4 pad6;
    float4 pad7;
    float4 pad8;
};

SamplerState sampClamp : register(s0);

float sq(float x) {
    return x * x;
}

float hash21(float2 p) {
    p = frac(p * float2(127.1, 311.7));
    p += dot(p, p.yx + 34.12);
    return frac(p.x * p.y);
}

float2 hash22(float2 p) {
    float3 p3 = frac(float3(p.xyx) * float3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.xx + p3.yz) * p3.zy);
}

float valueNoise(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + float2(1.0, 0.0));
    float c = hash21(i + float2(0.0, 1.0));
    float d = hash21(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

// Smooth periodic noise along X (periodPx) so drifting clouds wrap seamlessly forever!
float periodicNoiseX(float2 p, float periodX) {
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0 - 2.0 * f);
    float x0 = i.x - periodX * floor(i.x / periodX);
    float x1 = (i.x + 1.0) - periodX * floor((i.x + 1.0) / periodX);
    float a = hash21(float2(x0, i.y));
    float b = hash21(float2(x1, i.y));
    float c = hash21(float2(x0, i.y + 1.0));
    float d = hash21(float2(x1, i.y + 1.0));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

// Cauliflower billow noise (inverted Worley-like cellular puffs + smooth fbm) periodic in X
float periodicBillow(float2 p, float periodX) {
    float sum = 0.0;
    float amp = 0.52;
    float freq = 1.0;
    [unroll]
    for (int i = 0; i < 4; ++i) {
        float n = periodicNoiseX(p * freq + float2(0.0, (float)i * 7.3), periodX * freq);
        // Sculpt rounded billowy cauliflower domes (1 - |2n-1|)
        float puff = 1.0 - abs(n * 2.0 - 1.0);
        sum += amp * (puff * 0.65 + n * 0.35);
        freq *= 2.0;
        amp *= 0.48;
    }
    return sum;
}

float3 applyHueSat(float3 col, float cosH, float sinH, float sat) {
    float lum = dot(col, float3(0.2126, 0.7152, 0.0722));
    float3 k = float3(0.57735027, 0.57735027, 0.57735027);
    float3 rotated = col * cosH + cross(k, col) * sinH + k * dot(k, col) * (1.0 - cosH);
    return max(0.0, lerp(lum.xxx, rotated, sat));
}

float3 spectrumRainbow(float t) {
    return saturate(0.5 + 0.5 * cos(TWO_PI * (t + float3(0.0, 0.33, 0.67))));
}

// Curated anime / oil-gouache sky & cloud palettes matched directly to the reference artwork!
void getSkyAndCloudPalette(
    int preset,
    out float3 skyZenith, out float3 skyMid, out float3 skyHorizon,
    out float3 cloudGold, out float3 cloudCoral, out float3 cloudLavender, out float3 cloudShadowBlue, out float3 cloudDeepShadow)
{
    if (preset == 1) {
        // Golden Apricot: richer amber-honey twilight sunset
        skyZenith       = float3(0.16, 0.28, 0.52);
        skyMid          = float3(0.42, 0.45, 0.64);
        skyHorizon      = float3(0.95, 0.64, 0.44);
        cloudGold       = float3(1.00, 0.94, 0.62);
        cloudCoral      = float3(0.99, 0.58, 0.36);
        cloudLavender   = float3(0.62, 0.52, 0.68);
        cloudShadowBlue = float3(0.28, 0.42, 0.68);
        cloudDeepShadow = float3(0.18, 0.27, 0.50);
    } else if (preset == 2) {
        // Rose Twilight: dreamy sakura-pink & indigo dusk
        skyZenith       = float3(0.18, 0.24, 0.48);
        skyMid          = float3(0.48, 0.42, 0.64);
        skyHorizon      = float3(0.96, 0.62, 0.66);
        cloudGold       = float3(1.00, 0.90, 0.78);
        cloudCoral      = float3(0.98, 0.54, 0.64);
        cloudLavender   = float3(0.64, 0.52, 0.78);
        cloudShadowBlue = float3(0.30, 0.38, 0.68);
        cloudDeepShadow = float3(0.19, 0.24, 0.49);
    } else if (preset == 3) {
        // Clear Azure: crisp daytime blue sky with golden afternoon cumulus
        skyZenith       = float3(0.12, 0.40, 0.78);
        skyMid          = float3(0.32, 0.62, 0.88);
        skyHorizon      = float3(0.84, 0.86, 0.90);
        cloudGold       = float3(1.00, 0.98, 0.90);
        cloudCoral      = float3(0.98, 0.84, 0.76);
        cloudLavender   = float3(0.66, 0.76, 0.90);
        cloudShadowBlue = float3(0.38, 0.56, 0.82);
        cloudDeepShadow = float3(0.25, 0.42, 0.68);
    } else {
        // 0: Painterly Sunset (EXACT match to reference artwork!)
        skyZenith       = float3(0.20, 0.31, 0.52); // serene deep cerulean-slate blue top
        skyMid          = float3(0.39, 0.47, 0.66); // dusty periwinkle twilight air
        skyHorizon      = float3(0.92, 0.64, 0.54); // glowing warm sunset apricot-rose horizon
        cloudGold       = float3(1.00, 0.94, 0.64); // luminous sunlit buttercream lemon-gold top
        cloudCoral      = float3(0.98, 0.57, 0.50); // painterly coral-peach & sunset rose slopes
        cloudLavender   = float3(0.58, 0.58, 0.78); // soft twilight lavender bridge
        cloudShadowBlue = float3(0.31, 0.49, 0.79); // iconic anime periwinkle-cobalt shadow lobes
        cloudDeepShadow = float3(0.20, 0.33, 0.62); // deep cobalt underside crevices
    }
}

#endif

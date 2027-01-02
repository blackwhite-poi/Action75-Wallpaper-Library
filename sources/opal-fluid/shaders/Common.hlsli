#ifndef OPAL_FLUID_COMMON_HLSLI
#define OPAL_FLUID_COMMON_HLSLI

static const float PI = 3.14159265359;
static const float TWO_PI = 6.28318530718;

cbuffer FrameCB : register(b0) {
    float4 gScreenParams;  // outW, outH, aspect, simTime
    float4 gSimParams;     // dt, flowSpeed, turbulence, viscosity
    float4 gStyleParams;   // paletteIdx, opalBrightness, fluidOpacity(0..1), iridescence
    float4 gMaterialParams;// glitterAmount, reliefGloss, veinSharpness, opalHueRad
    float4 gBgParams;      // bgBrightness(0..2), bgOpacity(0..1), surgeStrength, surgePhase
    float4 gEventCounts;   // splatCount, vortexCount, sunburstEnergy, seedFlag
    float4 gGridInv;       // invVelW, invVelH, invDyeW, invDyeH
    float4 gBloomParams;   // bloomThresh, bloomGain, exposure, unused
    float4 gPad0;
    float4 gPad1;
    float4 gPad2;
    float4 gPad3;
    float4 gPad4;
    float4 gPad5;
    float4 gPad6;
    float4 gPad7;
};

cbuffer FluidEventsCB : register(b1) {
    float4 gSplatPosDir[16];  // uvX, uvY, velX, velY
    float4 gSplatParam[16];   // radius, forceGain, pigmentGain, huePhase
    float4 gVortices[8];      // uvX, uvY, radius, spinCharge (signed spin direction)
};

cbuffer PassCB : register(b2) {
    float4 gPassParams;       // invTexW, invTexH, paramA, paramB
};

float sq(float x) {
    return x * x;
}

float safePow(float x, float e) {
    return pow(max(x, 1e-5), e);
}

float3 safePow3(float3 x, float e) {
    return pow(max(x, float3(1e-5, 1e-5, 1e-5)), e);
}

float hash12(float2 p) {
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

float vnoise2D(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0 - 2.0 * f);
    float a = hash12(i);
    float b = hash12(i + float2(1.0, 0.0));
    float c = hash12(i + float2(0.0, 1.0));
    float d = hash12(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float fbm3(float2 p) {
    static const float2x2 kRot = float2x2(0.80, -0.60, 0.60, 0.80);
    float v = 0.0;
    float a = 0.52;
    [unroll]
    for (int i = 0; i < 3; ++i) {
        v += a * vnoise2D(p);
        p = mul(kRot, p) * 2.03 + float2(13.7, 7.9);
        a *= 0.48;
    }
    return v;
}

float3 rotateHue(float3 col, float angleRad) {
    if (abs(angleRad) < 1e-4) return col;
    float c = cos(angleRad);
    float s = sin(angleRad);
    const float3 k = float3(0.57735, 0.57735, 0.57735);
    return col * c + cross(k, col) * s + k * dot(k, col) * (1.0 - c);
}

// True Linear-Space Calibrated Holographic Opal / Mother-of-Pearl Spectrum!
// Deep linear chroma ensures ACES + sRGB yields EXACT luminous pastel turquoise, blush pink, champagne gold & lavender (ZERO white washout!)
float3 evalOpalSpectrum(float phase, float satGain, float vividMode) {
    float t = frac(phase);
    float3 c0 = float3(0.95, 0.56, 0.05); // Warm buttercream champagne gold -> sRGB luminous gold-cream
    float3 c1 = float3(0.90, 0.14, 0.54); // Vibrant blush orchid magenta-pink -> sRGB glossy rose pink
    float3 c2 = float3(0.24, 0.14, 0.90); // Ethereal opal violet-periwinkle -> sRGB dreamy lavender
    float3 c3 = float3(0.02, 0.64, 0.86); // Electric turquoise aqua-mint -> sRGB vivid opal cyan
    float3 c4 = float3(0.30, 0.78, 0.44); // Silky pearlescent mint-jade -> sRGB luminous mint

    float s = t * 5.0;
    float3 col;
    if (s < 1.0)      col = lerp(c0, c1, smoothstep(0.0, 1.0, s));
    else if (s < 2.0) col = lerp(c1, c2, smoothstep(0.0, 1.0, s - 1.0));
    else if (s < 3.0) col = lerp(c2, c3, smoothstep(0.0, 1.0, s - 2.0));
    else if (s < 4.0) col = lerp(c3, c4, smoothstep(0.0, 1.0, s - 3.0));
    else              col = lerp(c4, c0, smoothstep(0.0, 1.0, s - 4.0));

    // High-chroma linear opal base -> stays juicy turquoise/pink/gold even at high brightness under ACES!
    float3 pearlSoft = lerp(float3(0.42, 0.46, 0.54), col, lerp(0.92, 1.0, vividMode));
    float luma = dot(pearlSoft, float3(0.299, 0.587, 0.114));
    float3 outCol = lerp(luma.xxx, pearlSoft, saturate(satGain));
    if (satGain > 1.0) {
        outCol = lerp(outCol, safePow3(saturate(col), 1.25) * 1.12, saturate((satGain - 1.0) * 0.60));
    }
    return max(outCol, 0.0);
}

float3 acesFilm(float3 x) {
    x = max(x, 0.0);
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

float3 linearToSrgb(float3 c) {
    c = saturate(c);
    float3 lo = c * 12.92;
    float3 hi = 1.055 * pow(max(c, 1e-6), 1.0 / 2.4) - 0.055;
    return lerp(lo, hi, step(0.0031308, c));
}

#endif

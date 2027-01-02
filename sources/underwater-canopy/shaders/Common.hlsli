#ifndef UNDERWATER_CANOPY_COMMON_HLSLI
#define UNDERWATER_CANOPY_COMMON_HLSLI

static const float PI = 3.14159265359;
static const float TWO_PI = 6.28318530718;

// Mid-water horizontal submerged camera sitting BETWEEN overhead water surface (+1.80) and sculpted seabed (-1.75)!
static const float CAM_DEPTH_Y = 0.0;
static const float CEIL_BASE_Y = 1.80;
static const float FLOOR_BASE_Y = -1.75;
static const float CAM_PITCH = -0.020; // slight -1.1 deg pitch -> balanced horizon right at uv.y ~ 0.48!
static const float TAN_HALF_FOV_Y = 0.52;

cbuffer FrameCB : register(b0) {
    float4 gScreenParams;  // w, h, aspect, simTime
    float4 gWaveParams;    // wavePhase, waveHeight, waveScale, sunX (0..1)
    float4 gOpticsA;       // sunlightIntensity, canopyOpacity(0..1), prismDispersion, sparkleIntensity
    float4 gOpticsB;       // godRayIntensity, rippleAmplitude, bubbleAmount, sunburstEnergy
    float4 gBgParams;      // bgBrightness(0..2), bgOpacity(0..1), depthClarity, suspendedDust
    float4 gBgHuePalette;  // waterHueRad, paletteIdx, swellPhase, swellStrength
    float4 gAbyssColor;
    float4 gShallowColor;
    float4 gSunColor;
    float4 gRayColor;
    float4 gEventCounts;   // rippleCount, pocketCount, bubbleCount, seabedCaustics
    float4 gBloomParams;   // softThresh, starThresh, exposure, seabedRelief
    float4 gSeabedParams;  // seabedDetail, unused, unused, unused
    float4 gPad1;
    float4 gPad2;
    float4 gPad3;
};

cbuffer CanopyEventsCB : register(b1) {
    float4 gRippleXZ[20];  // wx, wz, radius, wavelength
    float4 gRippleAmp[20]; // amp, age01, flash, signedDepthScale (>0 surface origin, <0 seabed origin)
    float4 gPockets[8];    // wx, wz, radius, charge(0..1)
    float4 gBubbles[48];   // uvX, uvY, radiusNorm, alpha
};

cbuffer PassCB : register(b2) {
    float4 gPassParams;    // invTexW, invTexH, paramA, paramB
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

float safeAtan2(float y, float x) {
    return (abs(x) + abs(y) > 1e-6) ? atan2(y, x) : 0.0;
}

float hash12(float2 p) {
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

float3 spectralRainbow(float phase) {
    float3 c = 0.5 + 0.5 * cos(TWO_PI * (phase + float3(0.00, 0.33, 0.67)));
    return safePow3(saturate(c), 1.36);
}

float3 rotateHue(float3 col, float angleRad) {
    if (abs(angleRad) < 1e-4) return col;
    float c = cos(angleRad);
    float s = sin(angleRad);
    const float3 k = float3(0.57735, 0.57735, 0.57735);
    return col * c + cross(k, col) * s + k * dot(k, col) * (1.0 - c);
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

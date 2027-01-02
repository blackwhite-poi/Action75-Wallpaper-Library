#include "Common.hlsli"

Texture2D<float4> gTex0 : register(t0);
Texture2D<float4> gTex1 : register(t1);
Texture2D<float4> gTex2 : register(t2);
Texture2D<float4> gTex3 : register(t3);
SamplerState gLinearClamp : register(s0);

struct VSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

VSOut VS_Screen(uint vid : SV_VertexID) {
    VSOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    o.uv = uv;
    return o;
}

// ============================================================================
// Lightweight C2 Value Noise & Analytical Marine Sand-Ripple Primitives
// ============================================================================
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

float fbm2(float2 p) {
    static const float2x2 kRot = float2x2(0.80, -0.60, 0.60, 0.80);
    float v = 0.65 * vnoise2D(p);
    p = mul(kRot, p) * 2.05 + float2(13.7, 7.3);
    v += 0.35 * vnoise2D(p);
    return v;
}

// Physically authentic asymmetric ocean-current sand ripple (gentle windward slope, crisp leeward crest!)
float asymSandRipple(float phase) {
    return sin(phase) + 0.34 * sin(2.0 * phase - 0.55) + 0.10 * sin(3.0 * phase - 1.12);
}

float asymSandRippleDeriv(float phase) {
    return cos(phase) + 0.68 * cos(2.0 * phase - 0.55) + 0.30 * cos(3.0 * phase - 1.12);
}

// ============================================================================
// 1. OVERHEAD 3D LIQUID-CRYSTAL WATER SURFACE HEIGHTFIELD (水面: y = CEIL_BASE_Y + h)
// ============================================================================
float evalCeilingHeight(float2 xz, float wavePhase, float waveHeight, float waveScale,
                        int rippleCount, int pocketCount, out float rippleEnergy) {
    static const float2 kDirs[6] = {
        float2( 0.18,  0.984),
        float2(-0.62,  0.785),
        float2( 0.72,  0.694),
        float2(-0.86, -0.510),
        float2( 0.48, -0.877),
        float2(-0.28,  0.960)
    };
    static const float kSpeeds[6] = { 0.90, 1.12, 1.28, 1.04, 1.38, 1.54 };
    static const float kPhases[6] = { 0.4, 2.0, 3.5, 4.9, 1.2, 4.2 };

    float2 p = xz * (1.28 * waveScale);
    float freq = 1.04;
    float amp = 1.0;
    float sumH = 0.0;
    float sumW = 0.0;

    [unroll]
    for (int i = 0; i < 6; ++i) {
        float2 d = kDirs[i];
        float ph = dot(p, d) * freq + wavePhase * kSpeeds[i] + kPhases[i];
        float w = exp(sin(ph) - 1.0);
        float dw = w * cos(ph);
        sumH += w * amp;
        sumW += amp;
        p += d * (-dw * amp * 0.54);
        freq *= 1.16;
        amp *= 0.74;
    }

    float h = (0.37 - sumH / sumW) * 0.80 * waveHeight;

    // Spacebar sweeping underwater tide swell rolling overhead
    float swellStr = gBgHuePalette.w;
    if (swellStr > 0.002) {
        float swellZ = 2.8 + gBgHuePalette.z * 4.8;
        float dz = (xz.y - swellZ) / 2.05;
        h += cos(dz * 2.6) * exp(-sq(dz) * 0.82) * swellStr * 0.42 * waveHeight;
    }

    // Coupled 3D keystroke ripples perturbing the overhead water surface
    rippleEnergy = 0.0;
    [loop]
    for (int rIdx = 0; rIdx < 20; ++rIdx) {
        if (rIdx >= rippleCount) break;
        float4 rp = gRippleXZ[rIdx];
        float4 ra = gRippleAmp[rIdx];
        float originGain = (ra.w < 0.0) ? 0.65 : 1.0;
        float2 dVec = xz - rp.xy;
        float dist = length(dVec);
        float x = (dist - rp.z) / max(rp.w * 0.70, 0.18);
        if (abs(x) < 3.4) {
            float env = exp(-sq(x) * 1.12);
            float waveR = cos(x * 3.80) * env * ra.x * originGain;
            h += waveR * 0.54;
            rippleEnergy += exp(-sq(x) * 3.2) * ra.x * originGain;
        }
        if (ra.z > 0.01 && dist < rp.w * 1.2) {
            float poke = exp(-sq(dist / (0.34 * max(abs(ra.w), 0.4)))) * ra.z * 0.22 * originGain;
            h += poke;
            rippleEnergy += poke * 1.2;
        }
    }

    // Held-key buoyant plume pressing upward into the overhead water surface
    [loop]
    for (int pIdx = 0; pIdx < 8; ++pIdx) {
        if (pIdx >= pocketCount) break;
        float4 pk = gPockets[pIdx];
        float dist = length(xz - pk.xy);
        if (dist < pk.z * 2.2) {
            float normD = dist / max(pk.z * 0.82, 0.22);
            float dome = exp(-sq(normD) * 1.65) * pk.w * 0.40;
            float ringlet = cos(normD * 7.4 - wavePhase * 4.2) * exp(-sq(normD) * 1.4) * pk.w * 0.10;
            h += dome + ringlet;
            rippleEnergy += (dome + abs(ringlet)) * 0.85;
        }
    }

    return h;
}

float sampleCeilH(float2 xz, float wavePhase, float waveHeight, float waveScale, int rc, int pc) {
    float dummy;
    return evalCeilingHeight(xz, wavePhase, waveHeight, waveScale, rc, pc, dummy);
}

// ============================================================================
// 2. FAST ANALYTICAL GEOLOGICAL SEABED HEIGHTFIELD (水底: y = FLOOR_BASE_Y + h)
// Zero loops inside raymarch -> ultra-fast compile & 60 FPS, with sweeping sandbars,
// asymmetric ocean-current sand ripples, and sculpted reef terrace ridges!
// ============================================================================
float evalSeabedField(float2 xz, float relief, float detailGain, out float rockShelf, out float rippleCrest) {
    // 1. Macro sweeping sunlit underwater sandbar corridor + organic multi-axis dunes (scaled smoothly -> ZERO flat clamping!)
    float valley = 0.22 * (1.0 - exp(-sq(xz.x * 0.135))) - 0.11 * exp(-sq((xz.y - 6.8) * 0.16));
    float dune1 = 0.27 * sin(xz.x * 0.27 + xz.y * 0.15 + 0.45) * cos(xz.y * 0.21 - xz.x * 0.11);
    float dune2 = 0.15 * sin(xz.x * 0.54 - xz.y * 0.33 + 1.35);
    float dune3 = 0.10 * cos(xz.x * 0.41 + xz.y * 0.47 - 0.72);
    float sandBase = valley + dune1 + dune2 + dune3;

    // 2. Sculpted submerged reef bedrock & stratified basalt shelves emerging naturally along dune flanks!
    float flank = smoothstep(0.75, 4.4, abs(xz.x + sin(xz.y * 0.25) * 1.50));
    float shelfWave = 0.48 + 0.26 * sin(xz.x * 0.48 + xz.y * 0.36 + 0.8)
                    + 0.22 * cos(xz.x * 0.76 - xz.y * 0.62 - 0.5)
                    + 0.10 * sin(xz.x * 1.15 + xz.y * 0.92);
    rockShelf = smoothstep(0.62, 0.88, shelfWave + flank * 0.22) * smoothstep(0.05, 0.45, detailGain);

    // Smooth terraced reef rock elevation + horizontal sedimentary strata steps
    float rockElev = rockShelf * 0.26 * saturate(detailGain * 0.85);
    float strataStep = sin((sandBase + rockElev) * 20.0 + xz.x * 0.7) * 0.014 * rockShelf;

    // 3. Asymmetric ocean-current marine sand ripples (gentle windward slope, crisp leeward crest!)
    float flowWarp = sin(xz.x * 0.52 + xz.y * 0.21) * 1.35 + cos(xz.y * 0.44 - xz.x * 0.18) * 0.65;
    float ripPh1 = xz.y * 2.45 + xz.x * 0.38 + flowWarp;
    float ripPh2 = xz.y * 4.55 - xz.x * 0.78 + flowWarp * 1.28;
    float r1 = asymSandRipple(ripPh1);
    float r2 = asymSandRipple(ripPh2);
    float sandRipples = (0.062 * r1 + 0.018 * r2) * (0.45 + 0.55 * saturate(detailGain));
    rippleCrest = saturate(0.5 + 0.40 * r1);

    // Smooth C-infinity soft saturation instead of hard clamp -> ZERO flat chopped tabletops EVER!
    float totalH = sandBase + sandRipples * (1.0 - rockShelf * 0.78) + rockElev + strataStep;
    float softH = 0.92 * (totalH / sqrt(0.92 * 0.92 + totalH * totalH));
    return softH * relief;
}

float evalSeabedHeight(float2 xz, float relief, float detailGain) {
    float dummyRock, dummyCrest;
    return evalSeabedField(xz, relief, detailGain, dummyRock, dummyCrest);
}

// ============================================================================
// 2B. POST-HIT PHOTOREALISTIC OCEAN FLOOR MICRO-GEOMETRY & TACTILE TEXTURE!
// Zero circular dot stamps! Combines:
//   - Organic domain-warped ridged reef bedrock & fractured wet strata
//   - Fine asymmetric current micro-sand-ripples (TRUE convex normal!)
//   - Tactile multi-scale wet ocean sand grain & reef-skirt mineral gravel
// ============================================================================
void evalSeabedSurfaceDetail(float2 xz, float rockShelf, float detailFade, float tHit,
                             out float rockMask, out float gravelMask, out float microAO,
                             out float sandGrainVal, out float2 bumpGrad) {
    bumpGrad = float2(0.0, 0.0);
    rockMask = rockShelf;
    gravelMask = 0.0;
    microAO = 1.0;
    sandGrainVal = 0.5;

    if (detailFade <= 0.01) return;

    // A. Domain-warped organic ridged reef rock outcrops (ZERO artificial circular dots!)
    float2 rWarp = float2(fbm2(xz * 0.55 + float2(2.1, 5.7)), fbm2(xz * 0.55 + float2(9.3, 1.4))) - 0.5;
    float2 rPos = xz * 0.85 + rWarp * 1.15;
    float n1 = vnoise2D(rPos);
    float n2 = vnoise2D(rPos * 2.15 + float2(7.3, 3.1));
    float ridged = (1.0 - abs(n1 * 2.0 - 1.0)) * 0.65 + (1.0 - abs(n2 * 2.0 - 1.0)) * 0.35;

    // Natural organic rock patches emerging along reef shelves & occasional scattered rocky outcrops
    float patchRaw = ridged * 0.68 + rockShelf * 0.58 - 0.52;
    float organicRock = smoothstep(0.06, 0.30, patchRaw);
    rockMask = saturate(max(rockShelf * 0.85, organicRock));

    // Grounding contact AO right where submerged reef rock meets the ocean sand!
    float rockSkirt = exp(-sq((rockMask - 0.22) / 0.18));
    microAO *= (1.0 - rockSkirt * 0.28);

    // B. Natural irregular mineral gravel / crushed coral silt settled in ripple troughs & rock skirts
    float nearGrainFade = smoothstep(14.5, 3.2, tHit);
    float gHigh1 = vnoise2D(xz * 18.0 + rWarp * 2.2);
    float gHigh2 = vnoise2D(xz * 38.0 + float2(4.7, 9.2));
    sandGrainVal = lerp(0.5, gHigh1 * 0.58 + gHigh2 * 0.42, nearGrainFade);
    gravelMask = smoothstep(0.60, 0.86, gHigh1 * 0.72 + gHigh2 * 0.28) * (0.28 + 0.72 * rockSkirt) * nearGrainFade;

    // C. Fine asymmetric current micro-sand-ripples (EXACT analytical convex slope dH/dx, dH/dz!)
    float warpN = vnoise2D(xz * 1.55) * 1.55 + sin(xz.x * 0.7) * 0.35;
    float finePh = xz.y * 8.8 + xz.x * 1.55 + warpN;
    float fineR = asymSandRipple(finePh);
    float fineDeriv = asymSandRippleDeriv(finePh);
    float2 sandRippleGrad = float2(1.55, 8.8) * (fineDeriv * 0.033);
    // Crisp dark crevice shadow inside fine asymmetric sand-ripple troughs!
    microAO *= lerp(0.76, 1.0, saturate(0.5 + 0.46 * fineR) * (1.0 - rockMask * 0.85) + rockMask * 0.85);

    // D. Tactile fine wet sand micro-grain normal (gives real velvety sunlit ocean sand feel like P2!)
    float gEps = 0.022;
    float gC = vnoise2D(xz * 24.0 + rWarp * 0.8);
    float gX = vnoise2D((xz + float2(gEps, 0.0)) * 24.0 + rWarp * 0.8);
    float gZ = vnoise2D((xz + float2(0.0, gEps)) * 24.0 + rWarp * 0.8);
    float2 sandGrainGrad = float2(gX - gC, gZ - gC) / gEps * (0.011 * nearGrainFade * (1.0 + gravelMask * 1.8));

    // E. Sculpted stratified wet basalt / limestone rock normals (fractured ledges + layered mineral strata!)
    float rkEps = 0.045;
    float rkC = fbm2(xz * 3.4 + rWarp * 1.4);
    float rkX = fbm2((xz + float2(rkEps, 0.0)) * 3.4 + rWarp * 1.4);
    float rkZ = fbm2((xz + float2(0.0, rkEps)) * 3.4 + rWarp * 1.4);
    float strataPh = xz.y * 11.5 + xz.x * 3.2 + rkC * 6.5;
    float2 rockStrataGrad = float2(3.2, 11.5) * (cos(strataPh) * 0.024)
                          + float2(rkX - rkC, rkZ - rkC) / rkEps * 0.24;
    // Deepen rock strata crevices subtly
    microAO *= lerp(1.0, 0.78 + 0.22 * (0.5 + 0.5 * sin(strataPh)), rockMask);

    bumpGrad = lerp(sandRippleGrad + sandGrainGrad, rockStrataGrad + sandGrainGrad * 0.45, rockMask);
    bumpGrad *= detailFade;
}

// ============================================================================
// 3. SKY ABOVE WATER (Snell's Window) & TIR LIQUID-MERCURY UNDERSIDE (P4 Optics)
// ============================================================================
float3 evalSkyAboveWater(float3 airDir, float3 sunDir, float3 shallowCol, float3 sunCol, float paletteIdx, float sunburst) {
    float elev = saturate(airDir.y);
    float sunDot = max(dot(airDir, sunDir), 0.0);

    float3 zenith, horiz;
    if (abs(paletteIdx - 1.0) < 0.5) {
        zenith = float3(0.14, 0.54, 0.84);
        horiz  = float3(0.64, 0.90, 0.98);
    } else if (abs(paletteIdx - 2.0) < 0.5) {
        zenith = float3(0.03, 0.16, 0.24);
        horiz  = float3(0.20, 0.52, 0.62);
    } else if (abs(paletteIdx - 3.0) < 0.5) {
        zenith = float3(0.02, 0.03, 0.07);
        horiz  = float3(0.24, 0.30, 0.42);
    } else {
        zenith = float3(0.08, 0.18, 0.32);
        horiz  = float3(0.52, 0.64, 0.78);
    }

    float3 sky = lerp(horiz, zenith, safePow(elev, 0.48));
    float cloudBand = exp(-sq((elev - 0.30) / 0.14)) * (0.5 + 0.5 * sin(airDir.x * 5.0 + airDir.z * 2.5));
    sky += shallowCol * cloudBand * 0.42;

    float sunAura = safePow(sunDot, 22.0) * (0.80 + 0.75 * sunburst);
    float sunCore = safePow(sunDot, 140.0) * (3.40 + 2.20 * sunburst);
    float sunPin  = safePow(sunDot, 640.0) * (12.0 + 5.5 * sunburst);
    sky += sunCol * (sunAura + sunCore + sunPin);

    return max(sky, 0.0);
}

float3 evalTirMirrorEnv(float3 reflDir, float3 sunDir, float3 abyssCol, float3 shallowCol, float3 sunCol, float paletteIdx) {
    float downElev = -reflDir.y;
    float isObsidian = (abs(paletteIdx - 3.0) < 0.5) ? 1.0 : 0.0;
    float isAbyssal  = (abs(paletteIdx - 2.0) < 0.5) ? 1.0 : 0.0;
    float isAqua     = (abs(paletteIdx - 1.0) < 0.5) ? 1.0 : 0.0;

    float3 env = abyssCol * lerp(0.20, 0.68, isAqua);

    float azSweep = 0.52 + 0.48 * cos(reflDir.x * 3.6 - 0.3);
    float chromeRib1 = exp(-sq((downElev - 0.10) / 0.055)) * 1.15;
    float chromeRib2 = exp(-sq((downElev - 0.32) / 0.048)) * 0.68;
    float chromeRib3 = exp(-sq((downElev - 0.56) / 0.062)) * 0.38;

    float ribGain = lerp(0.95, 0.52, isObsidian) * lerp(1.0, 0.65, isAbyssal);
    env += shallowCol * (chromeRib1 + chromeRib2 + chromeRib3) * azSweep * ribGain;

    float sunSide = max(dot(normalize(float3(reflDir.x, 0.0, reflDir.z) + float3(0, 0, 0.001)),
                            normalize(float3(sunDir.x, 0.0, sunDir.z) + float3(0, 0, 0.001))), 0.0);
    env += sunCol * safePow(sunSide, 22.0) * exp(-sq((downElev - 0.14) / 0.10)) * 0.55;

    return max(env, 0.0);
}

// ============================================================================
// 4. SINGLE-PASS ZERO-ARRAY C-INFINITY SMOOTH FLUID LIQUID-LENS CAUSTICS!
// Exact 1-pass log-sum-exp smooth minimum -> ZERO straight polygon corners, ZERO register spill!
// ============================================================================
float evalFluidCaustic(float2 uv, float phase, float distSoft) {
    // Dual-frequency organic fluid curl bends cell boundaries into natural undulating water ribbons
    float2 warp1 = float2(
        sin(uv.y * 1.55 + phase * 0.64) * 0.34 + cos(uv.x * 1.08 - phase * 0.46) * 0.22,
        cos(uv.x * 1.48 - phase * 0.58) * 0.34 + sin(uv.y * 1.14 + phase * 0.50) * 0.22
    );
    float2 p = uv + warp1;
    p += float2(sin(p.y * 2.4 - phase * 0.72), cos(p.x * 2.3 + phase * 0.68)) * 0.11;

    float2 g = floor(p);
    float2 f = frac(p);

    float kSharp = 10.6 / distSoft;
    float dMin = 8.0;
    float sumExp = 0.0;

    [loop]
    for (int j = -1; j <= 1; ++j) {
        [loop]
        for (int i = -1; i <= 1; ++i) {
            float2 lattice = float2((float)i, (float)j);
            float2 cell = g + lattice;
            float h1 = hash12(cell * 1.13 + 7.13);
            float h2 = hash12(cell * 2.37 + 19.71);
            float2 offset = 0.5 + 0.38 * sin(phase * float2(0.82, 1.04) + TWO_PI * float2(h1, h2));
            float2 diff = lattice + offset - f;
            float d = sqrt(max(dot(diff, diff), 1e-5));
            dMin = min(dMin, d);
            sumExp += exp(-kSharp * d);
        }
    }

    // Smooth fluid liquid-lens web: razor-graceful curved arcs + pinpoint jewel cusps!
    float smoothComp = max(0.0, kSharp * dMin + log(max(sumExp, 1e-7)));
    float ridgeVal = saturate(smoothComp / 1.02);
    float ribbon = safePow(ridgeVal, 2.75) * (1.26 / (0.68 + 0.32 * distSoft));
    float cusp   = safePow(ridgeVal, 7.20) * (1.65 / (distSoft * distSoft));
    return ribbon + cusp;
}

// High-contrast sunlit focusing lens on overhead waves -> crisp zero-grain 3D volumetric underwater sunbeams!
float evalCeilingSunFocus(float2 xz, float wavePhase, float waveScale) {
    float2 p = xz * (1.22 * waveScale);
    float s1 = sin(dot(p, float2( 0.18, 0.984)) * 1.04 + wavePhase * 0.88 + 0.4);
    float s2 = sin(dot(p, float2(-0.62, 0.785)) * 1.18 + wavePhase * 1.10 + 2.0);
    float s3 = sin(dot(p, float2( 0.72, 0.694)) * 1.34 + wavePhase * 1.24 + 3.5);
    float focus = saturate((s1 * 0.46 + s2 * 0.34 + s3 * 0.20) * 0.5 + 0.5);
    float beam = smoothstep(0.57, 0.96, focus);
    return beam * beam;
}

// ============================================================================
// PASS 1: TRUE MID-WATER DUAL-LAYER 3D UNDERWATER REALM
// ============================================================================
float4 PS_UnderwaterCeiling(VSOut input) : SV_Target {
    float canopyOpacity = saturate(gOpticsA.y);
    if (canopyOpacity <= 0.001) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    float aspect = gScreenParams.z;
    float wavePhase = gWaveParams.x;
    float waveHeight = gWaveParams.y;
    float waveScale = gWaveParams.z;
    float sunX = gWaveParams.w;

    float sunGain = gOpticsA.x;
    float dispGain = gOpticsA.z;
    float sparkleGain = gOpticsA.w;
    float godRayGain = gOpticsB.x;
    float sunburst = gOpticsB.w;
    float depthClarity = gBgParams.z;
    float paletteIdx = gBgHuePalette.y;

    int rippleCount = (int)gEventCounts.x;
    int pocketCount = (int)gEventCounts.y;
    int bubbleCount = (int)gEventCounts.z;
    float seabedCausticGain = gEventCounts.w;
    float seabedRelief = gBloomParams.w;
    float seabedDetail = gSeabedParams.x;

    float sx = (input.uv.x - 0.5) * 2.0 * aspect * TAN_HALF_FOV_Y;
    float sy = (0.5 - input.uv.y) * 2.0 * TAN_HALF_FOV_Y;
    float sp = sin(CAM_PITCH);
    float cp = cos(CAM_PITCH);

    float3 camPos = float3(0.0, CAM_DEPTH_Y, 0.0);
    float3 rd = normalize(float3(sx, sp + sy * cp, cp - sy * sp));
    float3 V = -rd;

    float3 sunDirAir = normalize(float3((sunX - 0.5) * 1.15, 0.78, 0.58));
    float3 sunUnderDir = normalize(float3((sunX - 0.5) * 0.72, 0.94, 0.34));

    float3 sceneLuminous = 0.0;
    float tHit = 36.0;
    float localSlopeWarp = 0.0;
    float surfaceMask = 0.0;

    // ========================================================================
    // BRANCH A: UPPER HALF (rd.y > 0.002) -> OVERHEAD WATER SURFACE (水面)
    // ========================================================================
    if (rd.y > 0.002) {
        float maxAmp = 0.95 * max(waveHeight, 1.0) + 0.55;
        float yMin = CEIL_BASE_Y - maxAmp;
        float yMax = CEIL_BASE_Y + maxAmp;
        float tStart = max(0.25, (yMin - CAM_DEPTH_Y) / rd.y);
        float tEnd = min(38.0, (yMax - CAM_DEPTH_Y) / rd.y);

        float tCur = tStart;
        float tPrev = tStart;
        bool hit = false;

        if (tStart < 37.0) {
            [loop]
            for (int stepIdx = 0; stepIdx < 76; ++stepIdx) {
                float3 pos = camPos + rd * tCur;
                float h = CEIL_BASE_Y + sampleCeilH(pos.xz, wavePhase, waveHeight, waveScale, rippleCount, pocketCount);
                if (pos.y >= h) {
                    hit = true;
                    break;
                }
                tPrev = tCur;
                float clearance = max(h - pos.y, 0.025);
                float minStep = 0.048 + tCur * 0.016;
                tCur += clamp(clearance * 0.54, minStep, 0.55 + tCur * 0.055);
                if (tCur >= tEnd) {
                    if (tEnd < 37.5) {
                        tPrev = max(tStart, tEnd - 0.8);
                        tCur = tEnd;
                        hit = true;
                    }
                    break;
                }
            }
            if (!hit && tEnd < 37.0) {
                tPrev = tCur;
                tCur = tEnd;
                hit = true;
            }
        }

        if (hit) {
            float lo = tPrev;
            float hi = tCur;
            [loop]
            for (int b = 0; b < 5; ++b) {
                float mid = 0.5 * (lo + hi);
                float3 pm = camPos + rd * mid;
                float hm = CEIL_BASE_Y + sampleCeilH(pm.xz, wavePhase, waveHeight, waveScale, rippleCount, pocketCount);
                if (pm.y >= hm) hi = mid; else lo = mid;
            }
            tHit = 0.5 * (lo + hi);
            float3 hitPos = camPos + rd * tHit;

            float rippleEnergy = 0.0;
            float hC = evalCeilingHeight(hitPos.xz, wavePhase, waveHeight, waveScale, rippleCount, pocketCount, rippleEnergy);
            float eps = max(0.015, tHit * 0.0042);
            float hL = sampleCeilH(hitPos.xz - float2(eps, 0.0), wavePhase, waveHeight, waveScale, rippleCount, pocketCount);
            float hR = sampleCeilH(hitPos.xz + float2(eps, 0.0), wavePhase, waveHeight, waveScale, rippleCount, pocketCount);
            float hD = sampleCeilH(hitPos.xz - float2(0.0, eps), wavePhase, waveHeight, waveScale, rippleCount, pocketCount);
            float hU = sampleCeilH(hitPos.xz + float2(0.0, eps), wavePhase, waveHeight, waveScale, rippleCount, pocketCount);

            float3 N = normalize(float3(hR - hL, -2.0 * eps, hU - hD));
            float laplacian = (hL + hR + hD + hU - 4.0 * hC) / max(eps * eps, 1e-4);
            float ridgeMask = saturate(abs(laplacian) * 0.14);
            float slopeMag = length(N.xz);
            localSlopeWarp = N.x;

            float cosI = max(dot(N, V), 0.001);
            float3 R_tir = reflect(rd, N);
            float3 slopeAxis = normalize(float3(N.x, 0.0, N.z) + float3(0.001, 0.0, 0.001));

            float3 ceilingRgb = 0.0;
            float3 wSum = 0.0;
            float avgSnellMask = 0.0;

            [unroll]
            for (int k = 0; k < 7; ++k) {
                float u = ((float)k / 6.0) * 2.0 - 1.0;
                float3 bandW = spectralRainbow(0.68 - u * 0.38);
                wSum += bandW;

                float etaK = 1.24 + u * (0.088 * dispGain);
                float3 Nk = normalize(N + slopeAxis * (u * 0.13 * dispGain));
                float cosIk = max(dot(Nk, V), 0.001);
                float sin2Tk = etaK * etaK * (1.0 - cosIk * cosIk);

                float snellTrans = 1.0 - smoothstep(0.82, 1.03, sin2Tk);
                avgSnellMask += snellTrans;

                float3 Rk = reflect(rd, Nk);
                float3 tirCol = evalTirMirrorEnv(Rk, sunDirAir, gAbyssColor.rgb, gShallowColor.rgb, gSunColor.rgb, paletteIdx);

                float3 skyCol = 0.0;
                if (snellTrans > 0.001) {
                    float cosTk = sqrt(max(0.0, 1.0 - min(sin2Tk, 0.999)));
                    float3 refrAir = normalize(etaK * rd + (etaK * cosIk - cosTk) * Nk);
                    skyCol = evalSkyAboveWater(refrAir, sunDirAir, gShallowColor.rgb, gSunColor.rgb, paletteIdx, sunburst);
                    float fresInside = 0.05 + 0.95 * safePow(1.0 - cosIk, 2.8);
                    skyCol = lerp(skyCol, tirCol, fresInside * 0.65);
                }

                ceilingRgb += lerp(tirCol, skyCol, snellTrans) * bandW;
            }
            ceilingRgb /= max(wSum, float3(1e-4, 1e-4, 1e-4));
            avgSnellMask /= 7.0;

            float snellRim = exp(-sq((avgSnellMask - 0.44) / 0.19));
            float bowlRim  = exp(-sq((cosI - 0.46) / 0.105)) * smoothstep(0.24, 0.58, slopeMag);
            float tirRim   = exp(-sq((-R_tir.y - 0.12) / 0.065)) * smoothstep(0.22, 0.54, slopeMag);
            float rippleRim = saturate(rippleEnergy * 1.05) * smoothstep(0.12, 0.44, slopeMag);
            float skyPortalGuard = smoothstep(0.95, 0.36, avgSnellMask);

            float prismMask = saturate((snellRim * 0.92 + bowlRim * 0.90 + tirRim * 0.80 + ridgeMask * 0.52) * (0.28 + 0.72 * skyPortalGuard) + rippleRim);
            float opdPhase = (1.0 - cosI) * 3.15 + avgSnellMask * 1.45 + dot(-N, sunDirAir) * 0.88 + hC * 0.72;
            float3 prismCol = spectralRainbow(opdPhase);
            float palPrism = (abs(paletteIdx - 1.0) < 0.5) ? 0.58 : ((abs(paletteIdx - 3.0) < 0.5) ? 1.38 : 1.02);
            float3 meniscusRainbow = prismCol * prismMask * (0.38 + 0.74 * ridgeMask + 0.50 * snellRim) * (0.78 * dispGain * palPrism);

            float3 sunRefrAxis = normalize(sunDirAir + float3(0.0, 0.14, 0.0));
            float3 H_glint = normalize(V + sunDirAir);
            float3 H_crest = normalize(V + normalize(float3(sunDirAir.x * 0.55, 0.92, sunDirAir.z * 0.45)));
            float peakAmp = 0.72 + 2.35 * ridgeMask + 2.40 * rippleEnergy;
            float starGlints = (safePow(max(dot(-N, sunRefrAxis), 0.0), 170.0) * 8.4 * (0.32 + 0.92 * avgSnellMask)
                              + safePow(max(dot(-N, H_glint), 0.0), 260.0) * 9.8
                              + safePow(max(dot(-N, H_crest), 0.0), 380.0) * 10.5 * (0.40 + 0.60 * snellRim))
                              * peakAmp * sparkleGain * (1.0 + 0.75 * sunburst);
            float3 glintRgb = gSunColor.rgb * starGlints;

            float attenRate = 0.064 / max(depthClarity, 0.30);
            float farDissolve = smoothstep(37.0, 13.0, tHit);
            float waterTrans = exp(-max(0.0, tHit - 2.4) * attenRate) * farDissolve;
            surfaceMask = waterTrans;

            sceneLuminous = (max(ceilingRgb - gAbyssColor.rgb * 0.18, 0.0) + meniscusRainbow + glintRgb) * waterTrans;
        }
    }
    // ========================================================================
    // BRANCH B: LOWER HALF (rd.y < -0.002) -> MULTI-SCALE PBR SEABED (水底) + FLUID CAUSTICS!
    // ========================================================================
    else if (rd.y < -0.002) {
        float maxFloorAmp = 0.96 * max(seabedRelief, 0.3);
        float yMax = min(-0.18, FLOOR_BASE_Y + maxFloorAmp);
        float yMin = FLOOR_BASE_Y - maxFloorAmp;
        float posDown = -rd.y;
        float tStart = max(0.25, (CAM_DEPTH_Y - yMax) / posDown);
        float tEnd = min(38.0, (CAM_DEPTH_Y - yMin) / posDown);

        float tCur = tStart;
        float tPrev = tStart;
        bool hit = false;

        if (tStart < 37.0) {
            [loop]
            for (int stepIdx = 0; stepIdx < 76; ++stepIdx) {
                float3 pos = camPos + rd * tCur;
                float fh = FLOOR_BASE_Y + evalSeabedHeight(pos.xz, seabedRelief, seabedDetail);
                if (pos.y <= fh) {
                    hit = true;
                    break;
                }
                tPrev = tCur;
                float clearance = max(pos.y - fh, 0.025);
                float minStep = 0.050 + tCur * 0.017;
                tCur += clamp(clearance * 0.58, minStep, 0.62 + tCur * 0.062);
                if (tCur >= tEnd) {
                    if (tEnd < 37.5) {
                        tPrev = max(tStart, tEnd - 0.8);
                        tCur = tEnd;
                        hit = true;
                    }
                    break;
                }
            }
            if (!hit && tEnd < 37.0) {
                tPrev = tCur;
                tCur = tEnd;
                hit = true;
            }
        }

        if (hit) {
            float lo = tPrev;
            float hi = tCur;
            [loop]
            for (int b = 0; b < 5; ++b) {
                float mid = 0.5 * (lo + hi);
                float3 pm = camPos + rd * mid;
                float fhm = FLOOR_BASE_Y + evalSeabedHeight(pm.xz, seabedRelief, seabedDetail);
                if (pm.y <= fhm) hi = mid; else lo = mid;
            }
            tHit = 0.5 * (lo + hi);
            float3 floorPos = camPos + rd * tHit;

            // 1. Macro geological normal + curvature crevice AO (using the 4 normal samples for FREE!)
            float rockShelf = 0.0;
            float rippleCrest = 0.5;
            float fC = evalSeabedField(floorPos.xz, seabedRelief, seabedDetail, rockShelf, rippleCrest);

            float feps = max(0.020, tHit * 0.0048);
            float fL = evalSeabedHeight(floorPos.xz - float2(feps, 0.0), seabedRelief, seabedDetail);
            float fR = evalSeabedHeight(floorPos.xz + float2(feps, 0.0), seabedRelief, seabedDetail);
            float fD = evalSeabedHeight(floorPos.xz - float2(0.0, feps), seabedRelief, seabedDetail);
            float fU = evalSeabedHeight(floorPos.xz + float2(0.0, feps), seabedRelief, seabedDetail);
            float3 FN_macro = normalize(float3(fL - fR, 2.0 * feps, fD - fU));

            // Analytical macro concavity AO + wider-radius valley occlusion
            float aoW = 0.42;
            float avgWide = 0.5 * (
                evalSeabedHeight(floorPos.xz + float2( aoW,  aoW * 0.5), seabedRelief, seabedDetail) +
                evalSeabedHeight(floorPos.xz + float2(-aoW, -aoW * 0.5), seabedRelief, seabedDetail)
            );
            float macroConcavity = max(0.0, (0.25 * (fL + fR + fD + fU) - fC) / max(feps, 0.015)) * 1.4
                                 + max(0.0, avgWide - fC) * 2.2;
            float macroAO = lerp(0.46, 1.0, saturate(1.0 - macroConcavity * (0.65 + 0.30 * seabedDetail)));

            // 2. Single-pass post-hit organic ridged reef rock, tactile ocean sand grain & TRUE CONVEX micro-normals!
            float detailFade = smoothstep(20.0, 4.0, tHit) * saturate(seabedDetail);
            float rockMask = rockShelf;
            float gravelMask = 0.0;
            float microAO = 1.0;
            float sandGrainVal = 0.5;
            float2 bumpGrad = float2(0.0, 0.0);
            evalSeabedSurfaceDetail(floorPos.xz, rockShelf, detailFade, tHit, rockMask, gravelMask, microAO, sandGrainVal, bumpGrad);

            float slopeRock = smoothstep(0.36, 0.66, length(FN_macro.xz)) * smoothstep(0.15, 0.6, seabedDetail);
            rockMask = saturate(max(rockMask, slopeRock * 0.75));
            float seabedAO = saturate(macroAO * microAO);
            // TRUE convex surface normal: N = normalize(N_macro - (dH/dx, 0, dH/dz))!
            float3 FN = normalize(FN_macro + float3(-bumpGrad.x, 0.0, -bumpGrad.y));
            float stoneMix = saturate(max(rockMask, gravelMask * 0.55));

            // ----------------------------------------------------------------
            // 3. PHYSICALLY COUPLED OVERHEAD WAVE -> SEABED FLUID PRISMATIC CAUSTICS!
            // ----------------------------------------------------------------
            float tUp = max(0.5, (CEIL_BASE_Y - floorPos.y) / max(sunUnderDir.y, 0.35));
            float2 surfXZ = floorPos.xz + sunUnderDir.xz * tUp;

            float surfRippleE = 0.0;
            float hS = evalCeilingHeight(surfXZ, wavePhase, waveHeight, waveScale, rippleCount, pocketCount, surfRippleE);
            float seps = 0.095;
            float hSL = sampleCeilH(surfXZ - float2(seps, 0.0), wavePhase, waveHeight, waveScale, rippleCount, pocketCount);
            float hSR = sampleCeilH(surfXZ + float2(seps, 0.0), wavePhase, waveHeight, waveScale, rippleCount, pocketCount);
            float hSD = sampleCeilH(surfXZ - float2(0.0, seps), wavePhase, waveHeight, waveScale, rippleCount, pocketCount);
            float hSU = sampleCeilH(surfXZ + float2(0.0, seps), wavePhase, waveHeight, waveScale, rippleCount, pocketCount);

            float2 gradH = float2(hSR - hSL, hSU - hSD) / (2.0 * seps);
            float lapH = (hSL + hSR + hSD + hSU - 4.0 * hS) / max(seps * seps, 1e-4);
            float macroFocus = saturate(0.52 + (-lapH) * 0.28 + surfRippleE * 0.90);

            // Direct seabed-origin keystroke shockwaves & held plumes right at floorPos.xz
            float floorShock = 0.0;
            float2 floorGrad = float2(0.0, 0.0);
            [loop]
            for (int rIdx = 0; rIdx < 20; ++rIdx) {
                if (rIdx >= rippleCount) break;
                float4 rp = gRippleXZ[rIdx];
                float4 ra = gRippleAmp[rIdx];
                float2 dVec = floorPos.xz - rp.xy;
                float dist = length(dVec);
                float ringW = max(rp.w * 0.65, 0.22);
                float x = (dist - rp.z) / ringW;
                if (abs(x) < 3.0) {
                    float wBoost = (ra.w < 0.0) ? 1.45 : 0.75;
                    float ring = exp(-sq(x) * 2.4) * ra.x * wBoost;
                    floorShock += ring;
                    if (dist > 1e-3) {
                        floorGrad += (dVec / dist) * (sin(x * 3.4) * ring * 0.85);
                    }
                }
                if (ra.w < 0.0 && ra.z > 0.01 && dist < rp.w * 1.4) {
                    floorShock += exp(-sq(dist / (0.45 * max(abs(ra.w), 0.4)))) * ra.z * 0.95;
                }
            }
            [loop]
            for (int pIdx = 0; pIdx < 8; ++pIdx) {
                if (pIdx >= pocketCount) break;
                float4 pk = gPockets[pIdx];
                float dist = length(floorPos.xz - pk.xy);
                if (dist < pk.z * 2.0) {
                    float normD = dist / max(pk.z * 0.75, 0.22);
                    floorShock += exp(-sq(normD) * 1.8) * pk.w * 0.75;
                }
            }

            // Two-octave RGB-dispersed 1-pass C-infinity fluid liquid-lens caustics!
            float distSoft = 1.0 + max(0.0, tHit - 5.8) * 0.16;
            float fineFade = smoothstep(21.0, 7.2, tHit);

            float2 dispDir = gradH + floorGrad + float2(sunUnderDir.x * 0.35, 0.12);
            float dispSpread = 0.28 * dispGain;
            float2 cBase = surfXZ * (0.56 * waveScale);

            float2 uvR = cBase + dispDir * (0.42 - dispSpread * 0.46);
            float2 uvG = cBase + dispDir * (0.42);
            float2 uvB = cBase + dispDir * (0.42 + dispSpread * 0.48);

            float cR1 = evalFluidCaustic(uvR, wavePhase * 1.04, distSoft);
            float cG1 = evalFluidCaustic(uvG, wavePhase * 1.04, distSoft);
            float cB1 = evalFluidCaustic(uvB, wavePhase * 1.04, distSoft);

            float2x2 rotC = float2x2(0.80, -0.60, 0.60, 0.80);
            float2 uvFineBase = mul(rotC, cBase * 1.54) + float2(wavePhase * 0.14, -wavePhase * 0.11);
            float2 uvFineR = uvFineBase + dispDir * (0.54 - dispSpread * 0.52);
            float2 uvFineB = uvFineBase + dispDir * (0.54 + dispSpread * 0.56);
            float distSoftFine = distSoft * 1.35;
            float cFineR = evalFluidCaustic(uvFineR, wavePhase * 1.36 + 2.1, distSoftFine) * fineFade;
            float cFineB = evalFluidCaustic(uvFineB, wavePhase * 1.36 + 2.1, distSoftFine) * fineFade;
            float cFineG = 0.5 * (cFineR + cFineB);

            float3 causticNet = float3(
                cR1 * 0.78 + cFineR * 0.38,
                cG1 * 0.78 + cFineG * 0.38,
                cB1 * 0.78 + cFineB * 0.38
            );

            float causticPeak = max(causticNet.r, max(causticNet.g, causticNet.b));
            float chromaDiff = length(causticNet - causticPeak.xxx);
            float3 rainbowEdge = spectralRainbow(dot(floorPos.xz, float2(0.28, 0.20)) + length(gradH) * 0.90 + wavePhase * 0.16);
            float palPrismFloor = (abs(paletteIdx - 1.0) < 0.5) ? 0.34 : ((abs(paletteIdx - 3.0) < 0.5) ? 1.45 : 1.02);
            float3 causticTint = lerp(lerp(gRayColor.rgb, gSunColor.rgb, 0.54), rainbowEdge,
                                      saturate(chromaDiff * 0.62 + 0.34) * saturate(dispGain * 0.58) * palPrismFloor);

            // 4. DUAL-MATERIAL PBR SEABED SHADING (Tailored per Palette!)
            float isAqua = (abs(paletteIdx - 1.0) < 0.5) ? 1.0 : 0.0;
            float isCathedral = (abs(paletteIdx - 2.0) < 0.5) ? 1.0 : 0.0;
            float isObsidian = (abs(paletteIdx - 3.0) < 0.5) ? 1.0 : 0.0;

            float grainVar = fbm2(floorPos.xz * 2.8 + float2(5.1, 2.3));
            float strataCol = 0.5 + 0.5 * sin(floorPos.y * 22.0 + grainVar * 5.0);

            float3 sandCrest = float3(0.044, 0.068, 0.104);  // Prism Abyss: cool silver-slate volcanic sand
            float3 sandTrough = float3(0.011, 0.022, 0.040);
            float3 rockDark = float3(0.009, 0.014, 0.025);   // Wet dark polished basalt-slate outcrops
            float3 rockVein = float3(0.046, 0.064, 0.096);

            if (isAqua > 0.5) {
                // Sunlit Shallows (P2): warm sunlit ivory-coral sandbars + wet turquoise-limestone reef rocks!
                sandCrest  = float3(0.245, 0.375, 0.410);
                sandTrough = float3(0.065, 0.195, 0.270);
                rockDark   = float3(0.038, 0.115, 0.168);
                rockVein   = float3(0.150, 0.240, 0.260);
            } else if (isCathedral > 0.5) {
                // Deep Cathedral (P3): deep abyssal teal volcanic sand + sculpted dark basalt canyon ledges!
                sandCrest  = float3(0.024, 0.072, 0.088);
                sandTrough = float3(0.005, 0.022, 0.032);
                rockDark   = float3(0.004, 0.012, 0.018);
                rockVein   = float3(0.018, 0.056, 0.070);
            } else if (isObsidian > 0.5) {
                // Obsidian Reef (P1 + P4): black volcanic crystal sand + wet mirror-obsidian volcanic glass!
                sandCrest  = float3(0.018, 0.022, 0.036);
                sandTrough = float3(0.004, 0.005, 0.010);
                rockDark   = float3(0.003, 0.004, 0.008);
                rockVein   = float3(0.028, 0.034, 0.054);
            }

            float sandToneMix = saturate(rippleCrest * 0.58 + grainVar * 0.24 + (sandGrainVal - 0.5) * 0.55);
            float3 sandAlbedo = lerp(sandTrough, sandCrest, sandToneMix);
            float3 rockAlbedo = lerp(rockDark, rockVein, strataCol * 0.55 + grainVar * 0.28);
            float3 gravelAlbedo = lerp(rockDark * 1.35, sandCrest * 1.12, sandGrainVal);

            float3 floorAlbedo = lerp(sandAlbedo, rockAlbedo, rockMask);
            floorAlbedo = lerp(floorAlbedo, gravelAlbedo, gravelMask * (1.0 - rockMask * 0.6));

            float sunPool = 0.38 + 0.88 * exp(-sq((floorPos.x - (sunX - 0.5) * 7.8) / 7.2)) * exp(-sq((floorPos.z - 6.2) / 8.0));
            float NdotSun = saturate(dot(FN, sunUnderDir));
            float NdotUp = saturate(FN.y);
            float NdotV = max(dot(FN, V), 0.001);

            // Energy-conserving caustic shadow modulation: troughs between bright ribbons dip deeper!
            float causticShadow = lerp(0.56, 1.0, saturate(causticPeak * 0.85 + 0.20));
            float ridgeShading = (0.18 + 0.82 * safePow(NdotSun, 1.45)) * causticShadow * seabedAO;

            // Dual PBR specular: matte granular sand sheen vs crisp glossy wet basalt/pebble specular & Fresnel!
            float3 H_floor = normalize(V + sunUnderDir);
            float NdotH_f = max(dot(FN, H_floor), 0.0);
            float sandSpec = safePow(NdotH_f, 28.0) * 0.22;
            float rockSpec = safePow(NdotH_f, 78.0) * (0.88 + 0.68 * causticPeak);
            float wetFresnel = safePow(1.0 - NdotV, 3.6) * (0.18 + 0.82 * stoneMix) * seabedAO;

            float3 wetReflTint = lerp(gShallowColor.rgb, lerp(gRayColor.rgb, rainbowEdge, 0.36 * saturate(dispGain * 0.5)), stoneMix);
            float3 seabedBase = floorAlbedo * (ridgeShading * (0.56 + 0.82 * sunPool) + 0.14 * NdotUp * seabedAO)
                              + wetReflTint * (lerp(sandSpec, rockSpec, stoneMix) * 0.46 + wetFresnel * 0.36) * sunPool;

            // 5. Blazing Fluid Caustic Web draped over sand ripples, boulders & pebbles!
            float shockGain = 1.0 + floorShock * 1.65 + surfRippleE * 1.05;
            float matCausticResp = lerp(1.08, 0.82, rockMask * 0.72);
            float3 seabedCausticRgb = causticNet * causticTint * seabedCausticGain * matCausticResp
                                    * (0.42 + 0.78 * macroFocus) * (0.42 + 0.88 * NdotSun) * (0.45 + 0.55 * seabedAO)
                                    * sunPool * shockGain * (1.0 + 0.75 * sunburst);
            seabedCausticRgb += rainbowEdge * floorShock * (0.58 + 0.52 * dispGain) * seabedCausticGain;

            // 6. WET CRYSTALLINE QUARTZ SAND MICRO-GLITTER (round pinpoint crystal facets — ZERO square grid cells!)
            float glitterFade = smoothstep(13.5, 3.0, tHit) * saturate(seabedDetail) * (1.0 - rockMask * 0.68);
            float3 quartzGlitterRgb = 0.0;
            if (glitterFade > 0.01 && sparkleGain > 0.01) {
                float2 qUv = floorPos.xz * 32.0;
                float2 qCell = floor(qUv);
                float2 qFrac = frac(qUv);
                float qRnd = hash12(qCell * 1.37 + 19.3);
                if (qRnd > 0.78) {
                    float2 qCtr = float2(hash12(qCell + 7.1), hash12(qCell + 23.7)) * 0.56 + 0.22;
                    float qDot = exp(-dot(qFrac - qCtr, qFrac - qCtr) * 46.0);
                    float qTwinkle = safePow(0.5 + 0.5 * sin(wavePhase * (2.4 + 3.2 * qRnd) + qRnd * 48.0 + dot(gradH, float2(5.0, 4.0))), 6.0);
                    float qGate = saturate((causticPeak - 0.28) * 1.50) * NdotSun * seabedAO;
                    float qAmp = qDot * qTwinkle * qGate * glitterFade * sparkleGain * (1.65 + 1.3 * floorShock);
                    float3 qCol = lerp(gSunColor.rgb, rainbowEdge, 0.42 * saturate(dispGain * 0.5));
                    quartzGlitterRgb = qCol * qAmp * 2.25;
                }
            }

            // 7. Delicate Razor-Pinpoint 4-Point Diamond Star Sparkles (✦) — zero chunky white blobs!
            float nodeGlint = safePow(saturate((causticPeak - 1.36) * 0.62), 4.4) * (0.45 + 1.45 * NdotSun) * seabedAO
                            * (1.0 + floorShock * 1.3) * fineFade * sparkleGain * seabedCausticGain * (1.0 + 0.65 * sunburst);
            float rockEdgeGlint = safePow(NdotH_f, 240.0) * stoneMix * saturate(causticPeak * 0.85) * fineFade * sparkleGain * 3.8;
            float3 floorStarRgb = gSunColor.rgb * (nodeGlint * 5.2 + rockEdgeGlint);

            float attenRate = 0.080 / max(depthClarity, 0.30);
            float farDissolve = smoothstep(32.0, 9.5, tHit);
            float waterTrans = exp(-max(0.0, tHit - 2.0) * attenRate) * farDissolve;

            sceneLuminous = (seabedBase + seabedCausticRgb + quartzGlitterRgb + floorStarRgb) * waterTrans;
            localSlopeWarp = FN.x * 0.4;
        }
    }

    // ========================================================================
    // 5. FULL-COLUMN SILKY ZERO-GRAIN 3D VOLUMETRIC CREPUSCULAR GOD-RAYS (丁达尔阳光光柱)
    // ========================================================================
    float3 godRayRgb = 0.0;
    if (godRayGain > 0.005) {
        float maxVolT = min(tHit, 16.0);
        float cosTheta = dot(rd, sunUnderDir);
        float gHG = 0.62;
        float phaseHG = (1.0 - gHG * gHG) / (4.0 * PI * safePow(1.0 + gHG * gHG - 2.0 * gHG * cosTheta, 1.5));
        float phaseBoost = 0.32 + min(phaseHG * 2.0, 2.3);

        float shaftSum = 0.0;
        static const int kVolSteps = 16;
        float dtVol = (maxVolT - 0.55) / (float)kVolSteps;

        [loop]
        for (int vIdx = 0; vIdx < kVolSteps; ++vIdx) {
            float tV = 0.55 + ((float)vIdx + 0.5) * dtVol;
            float3 pv = camPos + rd * tV;
            float tToSurf = max(0.0, CEIL_BASE_Y - pv.y) / max(sunUnderDir.y, 0.35);
            float2 surfXZ = pv.xz + sunUnderDir.xz * tToSurf;

            float focus = evalCeilingSunFocus(surfXZ, wavePhase, waveScale);
            float depthFade = exp(-tV * (0.115 / max(depthClarity, 0.35))) * exp(-max(0.0, CEIL_BASE_Y - pv.y) * 0.16);
            shaftSum += focus * depthFade * dtVol;
        }

        float2 fromSun = input.uv - float2(sunX, -0.26);
        float rayAng = safeAtan2(fromSun.x, max(fromSun.y, 0.06)) + localSlopeWarp * 0.06 * surfaceMask;
        float curtain1 = 0.5 + 0.5 * sin(rayAng * 16.5 + sin(wavePhase * 0.46 + rayAng * 2.3) * 0.85);
        float curtain2 = 0.5 + 0.5 * sin(rayAng * 28.0 - wavePhase * 0.64 + cos(rayAng * 3.1) * 0.45);
        float verticalBridge = smoothstep(0.02, 0.22, input.uv.y) * smoothstep(0.98, 0.52, input.uv.y);
        float horizCone = exp(-sq((input.uv.x - sunX - input.uv.y * (sunX - 0.5) * 0.4) * 1.95));
        float softCurtains = safePow(curtain1 * 0.62 + curtain2 * 0.38, 3.6) * smoothstep(0.36, 0.86, curtain1)
                           * (0.35 + 0.65 * horizCone) * exp(-length(fromSun) * 1.05) * verticalBridge;

        float palRayScale = (abs(paletteIdx - 2.0) < 0.5) ? 0.92
                          : ((abs(paletteIdx - 1.0) < 0.5) ? 0.44
                          : ((abs(paletteIdx - 3.0) < 0.5) ? 0.32 : 0.48));
        float totalRay = (shaftSum * 0.36 * phaseBoost + softCurtains * 0.64) * godRayGain * palRayScale * (1.0 + 0.85 * sunburst);
        godRayRgb = lerp(gRayColor.rgb, gSunColor.rgb, 0.42) * totalRay;
    }

    // ========================================================================
    // 6. PHOTO-REALISTIC 3D GLASSY RISING AIR BUBBLES
    // ========================================================================
    float3 bubbleRgb = 0.0;
    float bubbleAlpha = 0.0;
    if (bubbleCount > 0 && gOpticsB.z > 0.005) {
        float2 pAsp = float2(input.uv.x * aspect, input.uv.y);
        [loop]
        for (int bIdx = 0; bIdx < 48; ++bIdx) {
            if (bIdx >= bubbleCount) break;
            float4 bb = gBubbles[bIdx];
            if (bb.w <= 0.005) continue;
            float2 dB = pAsp - float2(bb.x * aspect, bb.y);
            float rB = max(bb.z, 0.0025);
            float d2 = dot(dB, dB);
            if (d2 < rB * rB * 1.35) {
                float rNorm2 = d2 / (rB * rB);
                if (rNorm2 < 1.0) {
                    float dist = sqrt(rNorm2);
                    float nz = sqrt(max(0.0, 1.0 - rNorm2));
                    float2 n2 = dB / rB;
                    float3 n3 = float3(n2.x, -n2.y, nz);
                    float sphereMask = smoothstep(1.0, 0.84, dist);

                    float fresB = safePow(1.0 - nz, 2.3);
                    float3 lightB = normalize(float3((sunX - bb.x) * 1.2, 0.92, 0.55));
                    float topSpec = safePow(max(dot(n3, lightB), 0.0), 22.0);
                    float botBounce = safePow(max(dot(n3, normalize(float3(-lightB.x * 0.5, -0.88, 0.45))), 0.0), 10.0) * 0.45;

                    float3 bTint = lerp(gRayColor.rgb, spectralRainbow(n2.x * 0.45 + n2.y * 0.35 + 0.55), 0.55 * dispGain);
                    float3 bCol = (bTint * (fresB * 0.74 + botBounce) + gSunColor.rgb * (topSpec * 2.20 + fresB * 0.25)) * sphereMask * bb.w;
                    bubbleRgb += bCol;
                    bubbleAlpha = max(bubbleAlpha, saturate((fresB * 0.65 + topSpec * 0.92 + botBounce * 0.45) * sphereMask * bb.w));
                }
            }
        }
    }

    float3 fgHdr = (sceneLuminous + godRayRgb) * sunGain + bubbleRgb;
    fgHdr = max(fgHdr, 0.0);

    float peak = max(fgHdr.r, max(fgHdr.g, fgHdr.b));
    float fgAlpha = saturate(max(1.0 - exp(-max(0.0, peak - 0.045) * 1.55), bubbleAlpha)) * canopyOpacity;
    return float4(fgHdr * canopyOpacity, fgAlpha);
}

// ============================================================================
// PASS 2A: Optical Bloom Downsample (soft halo OR razor star-glint peak extract)
// ============================================================================
float4 PS_BloomDown(VSOut input) : SV_Target {
    float2 texel = gPassParams.xy;
    float3 c0 = clamp(gTex0.Sample(gLinearClamp, input.uv + float2(-texel.x, -texel.y)).rgb, 0.0, 24.0);
    float3 c1 = clamp(gTex0.Sample(gLinearClamp, input.uv + float2( texel.x, -texel.y)).rgb, 0.0, 24.0);
    float3 c2 = clamp(gTex0.Sample(gLinearClamp, input.uv + float2(-texel.x,  texel.y)).rgb, 0.0, 24.0);
    float3 c3 = clamp(gTex0.Sample(gLinearClamp, input.uv + float2( texel.x,  texel.y)).rgb, 0.0, 24.0);
    float3 cc = clamp(gTex0.Sample(gLinearClamp, input.uv).rgb, 0.0, 24.0);

    float3 col = cc * 0.36 + (c0 + c1 + c2 + c3) * 0.16;

    if (gPassParams.z > 1.5) {
        float thresh = gBloomParams.y;
        float br = max(col.r, max(col.g, col.b));
        float excess = max(0.0, br - thresh);
        col *= excess / max(br, 1e-4);
    } else if (gPassParams.z > 0.5) {
        float thresh = gBloomParams.x;
        float knee = 0.40;
        float br = max(col.r, max(col.g, col.b));
        float soft = clamp(br - thresh + knee, 0.0, 2.0 * knee);
        soft = sq(soft) / (4.0 * knee + 1e-4);
        float contrib = max(soft, br - thresh) / max(br, 1e-4);
        col *= saturate(contrib);
    }

    return float4(max(col, 0.0), 1.0);
}

// ============================================================================
// PASS 2B/C: Separable 9-Tap Optical Gaussian Blur
// ============================================================================
float4 evalBlur(float2 uv, float2 stepVec) {
    static const float w[5] = { 0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216 };
    float3 sum = clamp(gTex0.Sample(gLinearClamp, uv).rgb, 0.0, 20.0) * w[0];
    [unroll]
    for (int i = 1; i < 5; ++i) {
        float2 off = stepVec * (float)i * 1.25;
        sum += clamp(gTex0.Sample(gLinearClamp, uv + off).rgb, 0.0, 20.0) * w[i];
        sum += clamp(gTex0.Sample(gLinearClamp, uv - off).rgb, 0.0, 20.0) * w[i];
    }
    return float4(max(sum, 0.0), 1.0);
}

float4 PS_BloomBlurH(VSOut input) : SV_Target {
    return evalBlur(input.uv, float2(gPassParams.x, 0.0));
}

float4 PS_BloomBlurV(VSOut input) : SV_Target {
    return evalBlur(input.uv, float2(0.0, gPassParams.y));
}

// ============================================================================
// PASS 2D: Razor-Sharp 4-Point Diagonal Camera Diffraction Star Sparkles (✦)
// ============================================================================
float4 PS_StarStreak(VSOut input) : SV_Target {
    float2 texel = gPassParams.xy;
    float2 d1 = float2(texel.x,  texel.y) * 1.05;
    float2 d2 = float2(texel.x, -texel.y) * 1.05;

    float3 sum = clamp(gTex0.Sample(gLinearClamp, input.uv).rgb, 0.0, 18.0) * 0.18;
    float atten = 0.74;
    [unroll]
    for (int i = 1; i <= 14; ++i) {
        float fi = (float)i;
        float w = atten * 0.115;
        float3 tint = lerp(float3(1.06, 0.94, 0.74), float3(0.82, 0.95, 1.08), fi / 14.0);
        sum += clamp(gTex0.Sample(gLinearClamp, input.uv + d1 * fi).rgb, 0.0, 18.0) * (w * tint);
        sum += clamp(gTex0.Sample(gLinearClamp, input.uv - d1 * fi).rgb, 0.0, 18.0) * (w * tint);
        sum += clamp(gTex0.Sample(gLinearClamp, input.uv + d2 * fi).rgb, 0.0, 18.0) * (w * tint);
        sum += clamp(gTex0.Sample(gLinearClamp, input.uv - d2 * fi).rgb, 0.0, 18.0) * (w * tint);
        atten *= 0.77;
    }

    return float4(max(sum, 0.0), 1.0);
}

// ============================================================================
// Deep Mid-Water Ocean Volume Backdrop + Rich Abyssal Horizon + Marine Motes
// ============================================================================
float3 evalAbyssBackdrop(float2 uv) {
    float clarity = gBgParams.z;
    float dustGain = gBgParams.w;
    float sunX = gWaveParams.w;
    float t = gWaveParams.x;
    float paletteIdx = gBgHuePalette.y;

    float isAqua = (abs(paletteIdx - 1.0) < 0.5) ? 1.0 : 0.0;
    float isCathedral = (abs(paletteIdx - 2.0) < 0.5) ? 1.0 : 0.0;
    float isObsidian = (abs(paletteIdx - 3.0) < 0.5) ? 1.0 : 0.0;

    float horizonGlow = exp(-sq((uv.y - 0.47) / 0.22));
    float3 deepCol = gAbyssColor.rgb * lerp(0.85, 1.35, isAqua);
    float3 horizonTint = lerp(
        lerp(float3(0.011, 0.034, 0.065), gShallowColor.rgb * 0.42, isAqua),
        float3(0.002, 0.003, 0.007),
        isObsidian
    );
    horizonTint = lerp(horizonTint, float3(0.005, 0.032, 0.048), isCathedral);

    float3 base = lerp(deepCol * 1.15, deepCol * 0.55, smoothstep(0.10, 0.92, uv.y));
    base = lerp(base, horizonTint * lerp(0.70, 1.25, saturate(clarity * 0.65)), horizonGlow * 0.85);

    float sunScatter = exp(-sq((uv.x - sunX) / 0.34)) * exp(-sq((uv.y - 0.36) / 0.38));
    float scatterGain = lerp(0.022, 0.055, isAqua) * lerp(1.0, 0.45, isObsidian);
    base += gRayColor.rgb * sunScatter * scatterGain;

    if (dustGain > 0.005) {
        float2 aspectUv = float2(uv.x * gScreenParams.z, uv.y);
        float2 gUv = aspectUv * 34.0 + float2(t * 0.08, t * 0.22);
        float2 cell = floor(gUv);
        float2 f = frac(gUv);
        float rnd = hash12(cell * 1.73 + 11.3);
        if (rnd > 0.948) {
            float2 pt = float2(hash12(cell + 17.1), hash12(cell + 31.9)) * 0.6 + 0.2;
            float d2 = dot(f - pt, f - pt);
            float tw = 0.45 + 0.55 * sin(gScreenParams.w * (1.8 + 2.8 * rnd) + rnd * 40.0);
            float mote = exp(-d2 * 260.0) * tw * dustGain * 0.36 * (0.45 + 0.70 * horizonGlow);
            base += lerp(gSunColor.rgb, gRayColor.rgb, hash12(cell + 4.7)) * mote;
        }
    }

    base = max(rotateHue(base, gBgHuePalette.x), 0.0);
    return base;
}

// ============================================================================
// PASS 3: Final ACES Filmic Premultiplied-Alpha Composite -> R8G8B8A8_UNORM
// ============================================================================
float4 PS_Composite(VSOut input) : SV_Target {
    float2 uv = input.uv;
    float exposure = gBloomParams.z;

    float4 fgSample  = gTex0.Sample(gLinearClamp, uv);
    float3 bloomHalf = clamp(gTex1.Sample(gLinearClamp, uv).rgb, 0.0, 14.0);
    float3 bloomQtr  = clamp(gTex2.Sample(gLinearClamp, uv).rgb, 0.0, 14.0);
    float3 starGlint = clamp(gTex3.Sample(gLinearClamp, uv).rgb, 0.0, 14.0);

    float canopyOpacity = saturate(gOpticsA.y);
    float sparkleGain = gOpticsA.w * canopyOpacity;
    float3 bloomLin = (bloomHalf * 0.20 + bloomQtr * 0.22) * canopyOpacity + starGlint * (0.76 * sparkleGain);

    float3 fgHdr = max(fgSample.rgb, 0.0) + max(bloomLin, 0.0);
    float3 fgDisp = linearToSrgb(acesFilm(fgHdr * exposure));
    float fgPeak = max(fgDisp.r, max(fgDisp.g, fgDisp.b));
    float fgAlpha = saturate(max(fgSample.a, fgPeak));

    float bgAlpha = saturate(gBgParams.y);
    float3 bgDisp = 0.0;
    if (bgAlpha > 0.0005 && gBgParams.x > 0.0005) {
        float3 bgLin = evalAbyssBackdrop(uv) * gBgParams.x;
        bgDisp = linearToSrgb(acesFilm(bgLin * exposure));
    }

    float3 outRgb = fgDisp + bgDisp * bgAlpha * (1.0 - fgAlpha);
    float outAlpha = saturate(fgAlpha + bgAlpha * (1.0 - fgAlpha));

    float maxLum = max(outRgb.r, max(outRgb.g, outRgb.b));
    if (maxLum > 0.004 && outAlpha > 0.004) {
        float2 px = uv * gScreenParams.xy;
        float tSeed = frac(gScreenParams.w * 0.37) * 19.0;
        float n1 = hash12(px + tSeed);
        float n2 = hash12(px + 37.3 + tSeed * 1.3);
        float tri = (n1 - n2) * (1.0 / 255.0);
        outRgb = clamp(outRgb + tri, 0.0, outAlpha);
    }

    outRgb = min(saturate(outRgb), outAlpha.xxx);
    return float4(outRgb, outAlpha);
}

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
// Deep Sculptural P4 Liquid-Mercury Concave Wave Bowls & Pinched Crescent Crests
// 6 intersecting exponential Gerstner swells at authentic P4 bowl density!
// ============================================================================
float evalWaterHeight(float2 xz, float wavePhase, float waveHeight, float waveScale,
                      int rippleCount, int upwellCount, out float rippleEnergy) {
    static const float2 kDirs[6] = {
        float2( 0.14,  0.990),
        float2(-0.66,  0.751),
        float2( 0.72,  0.694),
        float2(-0.89, -0.456),
        float2( 0.52, -0.854),
        float2(-0.28,  0.960)
    };
    static const float kSpeeds[6] = { 0.95, 1.18, 1.36, 1.08, 1.48, 1.62 };
    static const float kPhases[6] = { 0.5, 2.1, 3.6, 5.0, 1.3, 4.1 };

    // P4 scale: 5-6 distinct glossy sculptural bowls across bottom foreground, 30+ sparkling ripples at top horizon!
    float2 p = xz * (1.42 * waveScale);
    float freq = 1.04;
    float amp = 1.0;
    float sumH = 0.0;
    float sumW = 0.0;

    [unroll]
    for (int i = 0; i < 6; ++i) {
        float2 d = kDirs[i];
        float ph = dot(p, d) * freq + wavePhase * kSpeeds[i] + kPhases[i];
        // Exponential Gerstner profile: wide velvety concave basins (0.135) + sharp pinched ridges (1.0)!
        float w = exp(sin(ph) - 1.0);
        float dw = w * cos(ph);
        sumH += w * amp;
        sumW += amp;
        // Nonlinear orbital wave pull bends ridges into P4's iconic curved overlapping liquid-chrome crescents!
        p += d * (-dw * amp * 0.54);
        freq *= 1.15;
        amp *= 0.74;
    }

    // Crisp steep-walled 3D liquid relief!
    float h = (sumH / sumW - 0.36) * 0.92 * waveHeight;

    // Spacebar sweeping sunlit ocean swell rolling forward across the water surface
    float swellStr = gBgHuePalette.w;
    if (swellStr > 0.002) {
        float swellZ = 2.2 + gBgHuePalette.z * 5.2;
        float dz = (xz.y - swellZ) / 1.8;
        float swellWave = cos(dz * 2.8) * exp(-sq(dz) * 0.85) * swellStr * 0.44 * waveHeight;
        h += swellWave;
    }

    // True 3D physical circular capillary-gravity ripples spawned by keystrokes!
    rippleEnergy = 0.0;
    [loop]
    for (int rIdx = 0; rIdx < 24; ++rIdx) {
        if (rIdx >= rippleCount) break;
        float4 rp = gRippleXZ[rIdx];  // wx, wz, radius, wavelength
        float4 ra = gRippleAmp[rIdx]; // amp, age01, flash, depthScale
        float2 dVec = xz - rp.xy;
        float dist = length(dVec);
        float x = (dist - rp.z) / max(rp.w * 0.72, 0.16);
        if (abs(x) < 3.4) {
            float env = exp(-sq(x) * 1.15);
            float waveR = cos(x * 3.9) * env * ra.x;
            h += waveR * 0.58;
            rippleEnergy += exp(-sq(x) * 3.4) * ra.x;
        }
        if (ra.z > 0.01 && dist < rp.w * 1.2) {
            float centerDrop = exp(-sq(dist / (0.30 * ra.w))) * ra.z * 0.24;
            h += centerDrop;
            rippleEnergy += centerDrop * 1.3;
        }
    }

    // Interactive held-key buoyant 3D upwellings
    [loop]
    for (int uIdx = 0; uIdx < 10; ++uIdx) {
        if (uIdx >= upwellCount) break;
        float4 up = gUpwell[uIdx];
        float dist = length(xz - up.xy);
        if (dist < up.z * 2.2) {
            float normD = dist / max(up.z * 0.80, 0.20);
            float dome = exp(-sq(normD) * 1.65) * up.w * 0.44;
            float ringlet = cos(normD * 7.8 - wavePhase * 4.4) * exp(-sq(normD) * 1.4) * up.w * 0.12;
            h += dome + ringlet;
            rippleEnergy += (dome + abs(ringlet)) * 0.9;
        }
    }

    return h;
}

float sampleH(float2 xz, float wavePhase, float waveHeight, float waveScale, int rc, int uc) {
    float dummy;
    return evalWaterHeight(xz, wavePhase, waveHeight, waveScale, rc, uc, dummy);
}

// ============================================================================
// High-Contrast Liquid-Chrome & Sunlit Sky HDR Reflection Map (P4 Studio Look!)
// Deep glossy obsidian dark zones contrasted against razor-clean silver light arcs!
// ============================================================================
float3 evalStudioWaterEnv(float3 dir, float3 sunDir, float3 troughCol, float3 silverCol, float3 sunCol, float paletteIdx) {
    float elev = dir.y;
    float sunDot = max(dot(dir, sunDir), 0.0);

    // Palette 1 (P2 Crystal Aqua Pool): sunlit clear turquoise sky dome + bright cloud bands
    if (abs(paletteIdx - 1.0) < 0.5) {
        float skyGrad = smoothstep(-0.05, 0.65, elev);
        float cloudBand = exp(-sq((elev - 0.26) / 0.12)) * (0.5 + 0.5 * sin(dir.x * 4.5 + dir.z * 2.0));
        float3 aquaSky = lerp(troughCol * 0.85, silverCol * 0.95, skyGrad) + float3(0.45, 0.52, 0.58) * cloudBand;
        float sunGlow = safePow(sunDot, 90.0) * 1.8 + safePow(sunDot, 650.0) * 8.5;
        return aquaSky + sunCol * sunGlow;
    }

    // Palette 0 (P4 Mercury Prism), Palette 2 (P1 Obsidian Glass), Palette 3 (P3 Abyssal):
    // Ultra-crisp dark obsidian negative space + razor-clean gleaming brushed-silver sky arcs!
    float isObsidian = (abs(paletteIdx - 2.0) < 0.5) ? 1.0 : 0.0;
    float darkFactor = lerp(1.0, 0.22, isObsidian);

    // Deep glossy charcoal-obsidian trough reflections!
    float3 env = troughCol * (0.20 * darkFactor);

    // Narrow, razor-clean gleaming chrome-silver horizon rib + secondary & upper sky-dome sheen (lights up foreground P4 bowls!)
    float azSweep = 0.58 + 0.42 * cos(dir.x * 3.6 - 0.5);
    float silverRib1 = exp(-sq((elev - 0.13) / 0.072)) * 1.25;
    float silverRib2 = exp(-sq((elev - 0.36) / 0.062)) * 0.82;
    float silverRib3 = exp(-sq((elev - 0.60) / 0.095)) * 0.72;

    env += silverCol * (silverRib1 + silverRib2 + silverRib3) * azSweep * lerp(1.0, 0.68, isObsidian);

    // Tight, jewel-sharp sun disc & golden sunlit rim (NEVER blows out big flat slopes!)
    float sunAura = safePow(sunDot, 110.0) * 0.85;
    float sunDisc = safePow(sunDot, 480.0) * 4.20;
    float sunPinpoint = safePow(sunDot, 1400.0) * 14.0;
    env += sunCol * (sunAura + sunDisc + sunPinpoint);

    return max(env, 0.0);
}

// Organic domain-warped underwater sunlit caustic web (used ONLY in Aqua Pool P2 & Abyssal Sunbeams P3!)
float evalOrganicCaustics(float2 xz, float wavePhase) {
    float2 p = xz * 0.85;
    float wx = sin(p.y * 1.9 + wavePhase * 0.62) * 0.65 + cos(p.x * 1.4 - p.y * 1.6 - wavePhase * 0.48) * 0.45;
    float wy = cos(p.x * 1.8 - wavePhase * 0.55) * 0.65 - sin(p.y * 1.5 + p.x * 1.3 + wavePhase * 0.42) * 0.45;
    float2 q = p + float2(wx, wy);
    float v1 = sin(q.x * 2.6 + cos(q.y * 2.4 + wavePhase * 0.7) * 1.3) + cos(q.y * 2.5 - sin(q.x * 2.2 - wavePhase * 0.6) * 1.3);
    float v2 = sin(q.x * 3.8 - q.y * 3.1 - wavePhase * 0.85) + cos(q.y * 3.4 + q.x * 2.9 + wavePhase * 0.72);
    float c1 = safePow(0.11 / (abs(v1) + 0.11), 2.5);
    float c2 = safePow(0.13 / (abs(v2) + 0.13), 2.4);
    return saturate(c1 * 0.78 + c2 * 0.48);
}

// ============================================================================
// PASS 1: True 3D Raymarched Sculptural Sunlit Prism Water Surface
// ============================================================================
float4 PS_WaterSurface(VSOut input) : SV_Target {
    float surfaceOpacity = saturate(gOpticsA.y);
    if (surfaceOpacity <= 0.001) {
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
    float sunbeamGain = gOpticsB.x;
    float sunburst = gOpticsB.w;
    float paletteIdx = gBgHuePalette.y;

    int rippleCount = (int)gEventCounts.x;
    int upwellCount = (int)gEventCounts.y;

    // 1. Exact 3D perspective camera ray (pitched 31 deg into deep P4 foreground bowls + sparkling top horizon!)
    float sx = (input.uv.x - 0.5) * 2.0 * aspect * TAN_HALF_FOV_Y;
    float sy = (0.5 - input.uv.y) * 2.0 * TAN_HALF_FOV_Y;
    float sp = sin(CAM_PITCH);
    float cp = cos(CAM_PITCH);

    float3 camPos = float3(0.0, CAM_HEIGHT, 0.0);
    float3 rd = normalize(float3(sx, -sp + sy * cp, cp + sy * sp));

    // Overhead/horizon sunlight + crisp secondary cross-glint key light catching pinched foreground wave tips!
    float3 sunDir = normalize(float3((sunX - 0.5) * 1.40, 0.34, 0.92));
    float3 sunHigh = normalize(float3((sunX - 0.5) * 0.55 - 0.18, 0.68, 0.70));

    // 2. Fast Exact 3D Ray-Heightfield March + 5-Step Binary Refinement
    float yMax = 0.85 * max(waveHeight, 1.0) + 0.42;
    float yMin = -0.85 * max(waveHeight, 1.0) - 0.35;
    float negRdY = max(-rd.y, 0.05);
    float tStart = max(0.25, (CAM_HEIGHT - yMax) / negRdY);
    float tEnd = min(46.0, (CAM_HEIGHT - yMin) / negRdY);

    float tCur = tStart;
    float tPrev = tStart;
    bool hit = false;

    [loop]
    for (int stepIdx = 0; stepIdx < 68; ++stepIdx) {
        float3 pos = camPos + rd * tCur;
        float h = sampleH(pos.xz, wavePhase, waveHeight, waveScale, rippleCount, upwellCount);
        if (pos.y <= h) {
            hit = true;
            break;
        }
        tPrev = tCur;
        float clearance = max(pos.y - h, 0.018);
        tCur += max(0.026, min(clearance * 0.60, tCur * 0.021));
        if (tCur > tEnd) break;
    }

    float tHit = tEnd;
    if (hit) {
        float lo = tPrev;
        float hi = tCur;
        [unroll]
        for (int b = 0; b < 5; ++b) {
            float mid = 0.5 * (lo + hi);
            float3 pm = camPos + rd * mid;
            float hm = sampleH(pm.xz, wavePhase, waveHeight, waveScale, rippleCount, upwellCount);
            if (pm.y <= hm) {
                hi = mid;
            } else {
                lo = mid;
            }
        }
        tHit = 0.5 * (lo + hi);
    } else {
        tHit = min(46.0, CAM_HEIGHT / negRdY);
    }

    float3 hitPos = camPos + rd * tHit;

    // 3. Analytical-Smooth 3D Surface Normal & Local Wave Curvature
    float rippleEnergy = 0.0;
    float hC = evalWaterHeight(hitPos.xz, wavePhase, waveHeight, waveScale, rippleCount, upwellCount, rippleEnergy);
    float eps = max(0.014, tHit * 0.0034);
    float hL = sampleH(hitPos.xz - float2(eps, 0.0), wavePhase, waveHeight, waveScale, rippleCount, upwellCount);
    float hR = sampleH(hitPos.xz + float2(eps, 0.0), wavePhase, waveHeight, waveScale, rippleCount, upwellCount);
    float hD = sampleH(hitPos.xz - float2(0.0, eps), wavePhase, waveHeight, waveScale, rippleCount, upwellCount);
    float hU = sampleH(hitPos.xz + float2(0.0, eps), wavePhase, waveHeight, waveScale, rippleCount, upwellCount);

    float3 N = normalize(float3(hL - hR, 2.0 * eps, hD - hU));
    float laplacian = (4.0 * hC - hL - hR - hD - hU) / max(eps * eps, 1e-4);
    float ridgeMask = saturate(laplacian * 0.14);
    float slopeMag = length(N.xz);

    float3 V = -rd;
    float NdotV = max(dot(N, V), 0.001);
    float3 R = reflect(-V, N);
    float horizonFactor = smoothstep(10.0, 26.0, tHit);

    // 4. Crisp High-Contrast Liquid-Mercury Fresnel Reflection
    float fresnel = 0.04 + 0.96 * safePow(1.0 - NdotV, 3.0);
    float3 reflCol = evalStudioWaterEnv(R, sunDir, gTroughColor.rgb, gSilverColor.rgb, gSunColor.rgb, paletteIdx);

    // 5. TRUE 7-WAVELENGTH CHROMATIC DISPERSION + RAZOR-CRISP P4 CURVED-BOWL RAINBOW ARCS!
    float3 slopeAxis = normalize(float3(N.x, 0.0, N.z) + float3(0.001, 0.0, 0.001));
    float3 dispRefl = 0.0;
    float3 specSum = 0.0;
    [unroll]
    for (int k = 0; k < 7; ++k) {
        float u = ((float)k / 6.0) * 2.0 - 1.0;
        float3 bandW = spectralRainbow(0.68 - u * 0.38);
        specSum += bandW;
        float3 Nk = normalize(N + slopeAxis * (u * 0.18 * dispGain));
        float3 Rk = reflect(-V, Nk);
        float3 envK = evalStudioWaterEnv(Rk, sunDir, gTroughColor.rgb, gSilverColor.rgb, gSunColor.rgb, paletteIdx);
        dispRefl += envK * bandW;
    }
    dispRefl /= max(specSum, float3(1e-4, 1e-4, 1e-4));

    // P4 Curved Bowl Meniscus Prism Rainbows:
    // Hugs strictly along the steep curved rim contour of every liquid-mercury bowl —
    // leaving bowl centers pure, glossy, ultra-clean liquid obsidian/chrome!
    float bowlRim1 = exp(-sq((NdotV - 0.52) / 0.095)) * smoothstep(0.28, 0.62, slopeMag);
    float bowlRim2 = exp(-sq((R.y - 0.15) / 0.068)) * smoothstep(0.24, 0.55, slopeMag);
    float crestPrism = ridgeMask * smoothstep(0.26, 0.62, slopeMag) * 0.65;
    float ripplePrism = saturate(rippleEnergy * 0.90) * smoothstep(0.16, 0.45, slopeMag);

    float prismMask = saturate(bowlRim1 * 0.92 + bowlRim2 * 0.85 + crestPrism + ripplePrism);
    float opdPhase = (1.0 - NdotV) * 3.15 + R.y * 1.85 + dot(N, sunDir) * 0.90 + hC * 0.72;
    float3 prismCol = spectralRainbow(opdPhase);
    float prismDrive = (0.32 + 0.78 * fresnel + 0.58 * ridgeMask);
    float palPrismScale = (abs(paletteIdx - 1.0) < 0.5) ? 0.58 : ((abs(paletteIdx - 2.0) < 0.5) ? 1.25 : 0.92);
    float3 meniscusRainbow = prismCol * prismMask * prismDrive * (0.76 * dispGain * palPrismScale) * (1.0 - horizonFactor * 0.42);

    // 6. Refracted Underwater Caustic Web (OFF for pure P4/P1 mirror chrome; LUSH for P2 Aqua Pool & P3 Abyssal!)
    float3 underCausticRgb = 0.0;
    float caustWeight = (abs(paletteIdx - 1.0) < 0.5) ? 0.72
                      : ((abs(paletteIdx - 3.0) < 0.5) ? 0.58 : 0.0);
    if (caustWeight > 0.001) {
        float3 T = refract(-V, N, 0.75);
        float2 underXZ = hitPos.xz + T.xz * (1.65 / max(-T.y, 0.25));
        float cG = evalOrganicCaustics(underXZ, wavePhase);
        float cR = evalOrganicCaustics(underXZ + slopeAxis.xz * (0.06 * dispGain), wavePhase);
        float cB = evalOrganicCaustics(underXZ - slopeAxis.xz * (0.06 * dispGain), wavePhase);
        float3 caustRgb = float3(cR, cG, cB) * gCausticColor.rgb;
        float caustVis = (1.0 - fresnel * 0.72) * (1.0 - horizonFactor * 0.65);
        underCausticRgb = caustRgb * caustVis * caustWeight * (0.60 + 0.40 * sunbeamGain);
    }

    // 7. Razor-Sharp Sunlit Specular Rim Sweeps & Pinpoint 4-Point Star Glints (✦) on Wave Peaks!
    float3 H1 = normalize(V + sunDir);
    float3 H2 = normalize(V + sunHigh);
    float NdotH1 = max(dot(N, H1), 0.0);
    float NdotH2 = max(dot(N, H2), 0.0);

    // Crisp narrow liquid-chrome highlights along sunlit ridges (zero broad flat white wash!)
    float specCrisp = safePow(NdotH1, 210.0) * 0.85 + safePow(NdotH2, 260.0) * 0.55;
    // Pinpoint high-HDR glints concentrated strictly at pinched wave crests & active key ripples -> 4-point star sparkles!
    float peakAmplify = 0.50 + 1.85 * ridgeMask + 2.10 * rippleEnergy * gOpticsB.z;
    float starGlintPinpoint = (safePow(NdotH1, 780.0) * 8.5 + safePow(NdotH2, 950.0) * 7.2) * peakAmplify * sparkleGain;

    float3 specularRgb = gSunColor.rgb * (specCrisp + starGlintPinpoint) * (1.0 + 0.65 * sunburst);

    // 8. Underwater Crepuscular Sunbeams streaming softly from overhead sunlit horizon
    float3 sunbeamRgb = 0.0;
    if (sunbeamGain > 0.005) {
        float2 rayFromSun = input.uv - float2(sunX, -0.08);
        float rayAng = safeAtan2(rayFromSun.x, max(rayFromSun.y, 0.02));
        float rayDist = length(rayFromSun);
        float shaft1 = 0.5 + 0.5 * sin(rayAng * 24.0 + sin(wavePhase * 0.55 + rayAng * 5.0) * 0.7);
        float shaft2 = 0.5 + 0.5 * sin(rayAng * 39.0 - wavePhase * 0.80);
        float shafts = safePow(shaft1 * 0.62 + shaft2 * 0.38, 4.0);
        float shaftEnv = exp(-rayDist * 2.25) * smoothstep(0.82, 0.02, input.uv.y);
        float palRayScale = (abs(paletteIdx - 3.0) < 0.5) ? 0.45
                          : ((abs(paletteIdx - 1.0) < 0.5) ? 0.20 : 0.11);
        sunbeamRgb = lerp(gCausticColor.rgb, gSunColor.rgb, 0.60) * shafts * shaftEnv * sunbeamGain * palRayScale * (1.0 + 0.65 * sunburst);
    }

    // Warm golden sunlit glitter tightly hugging ONLY the top horizon edge (uv.y < 0.15, identical to P4 top!)
    float topSunGlow = exp(-sq((input.uv.x - sunX) / 0.24)) * exp(-input.uv.y * 15.0) * (0.62 + 0.75 * sunburst);
    float3 horizonSheen = gSunColor.rgb * topSunGlow;

    // 9. Combine Luminous Foreground Water Optics (Deep concave hollows stay dark glossy liquid-mercury!)
    float3 mirrorBlend = lerp(reflCol, dispRefl, saturate(dispGain * 0.58));
    // High-contrast liquid-chrome transfer: steep dark concave interiors, gleaming silver curved rims!
    float3 fgMirror = max(mirrorBlend - gTroughColor.rgb * 0.22, 0.0) * (0.20 + 0.92 * fresnel);

    float3 fgHdr = (fgMirror * 0.96 + meniscusRainbow + underCausticRgb + specularRgb + horizonSheen + sunbeamRgb) * sunGain;
    fgHdr = max(fgHdr, 0.0);

    // Clean foreground alpha: gleaming silver rims, curved prism rainbows & 4-point star sparkles stay vivid,
    // while deep dark liquid-mercury bowl interiors fade cleanly toward 0 alpha when backgroundOpacity = 0%!
    float peak = max(fgHdr.r, max(fgHdr.g, fgHdr.b));
    float fgAlpha = saturate(1.0 - exp(-max(0.0, peak - 0.055) * 1.55)) * surfaceOpacity;
    return float4(fgHdr * surfaceOpacity, fgAlpha);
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
        float3 tint = lerp(float3(1.06, 0.94, 0.74), float3(0.84, 0.94, 1.08), fi / 14.0);
        sum += clamp(gTex0.Sample(gLinearClamp, input.uv + d1 * fi).rgb, 0.0, 18.0) * (w * tint);
        sum += clamp(gTex0.Sample(gLinearClamp, input.uv - d1 * fi).rgb, 0.0, 18.0) * (w * tint);
        sum += clamp(gTex0.Sample(gLinearClamp, input.uv + d2 * fi).rgb, 0.0, 18.0) * (w * tint);
        sum += clamp(gTex0.Sample(gLinearClamp, input.uv - d2 * fi).rgb, 0.0, 18.0) * (w * tint);
        atten *= 0.77;
    }

    return float4(max(sum, 0.0), 1.0);
}

// ============================================================================
// Deep Glossy Water Trough Base + Delicate Suspended Underwater Diamond Dust
// ============================================================================
float3 evalDeepWaterBackdrop(float2 uv) {
    float troughDepth = gBgParams.z;
    float glitterGain = gBgParams.w;
    float sunX = gWaveParams.w;
    float t = gWaveParams.x;
    float paletteIdx = gBgHuePalette.y;

    float depthGrad = smoothstep(0.0, 0.85, uv.y);
    float3 topTint = (abs(paletteIdx - 1.0) < 0.5)
        ? lerp(gTroughColor.rgb * 1.4, gSilverColor.rgb * 0.65, 0.45)
        : lerp(gTroughColor.rgb * 1.6, gSilverColor.rgb * 0.16, 0.30);
    float3 botTint = gTroughColor.rgb / max(troughDepth, 0.35);
    float3 base = lerp(topTint, botTint, depthGrad);

    float underSun = exp(-sq((uv.x - sunX) / 0.35)) * exp(-uv.y * 3.2);
    base += gCausticColor.rgb * underSun * 0.025;

    // Fine pinprick underwater suspended micro-bubbles / diamond dust (inspired by P1 & P3)
    if (glitterGain > 0.005) {
        float2 aspectUv = float2(uv.x * gScreenParams.z, uv.y);
        float2 gUv = aspectUv * 36.0 + float2(t * 0.14, -t * 0.20);
        float2 cell = floor(gUv);
        float2 f = frac(gUv);
        float rnd = hash12(cell * 1.73 + 7.1);
        if (rnd > 0.960) {
            float2 pt = float2(hash12(cell + 13.7), hash12(cell + 29.3)) * 0.6 + 0.2;
            float d2 = dot(f - pt, f - pt);
            float tw = 0.45 + 0.55 * sin(gScreenParams.w * (2.0 + 3.0 * rnd) + rnd * 40.0);
            float dotSpark = exp(-d2 * 300.0) * tw * glitterGain * 0.26;
            base += lerp(gSunColor.rgb, gCausticColor.rgb, hash12(cell + 5.2)) * dotSpark;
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

    float surfaceOpacity = saturate(gOpticsA.y);
    float sparkleGain = gOpticsA.w * surfaceOpacity;
    float3 bloomLin = (bloomHalf * 0.20 + bloomQtr * 0.22) * surfaceOpacity + starGlint * (0.72 * sparkleGain);

    float3 fgHdr = max(fgSample.rgb, 0.0) + max(bloomLin, 0.0);
    float3 fgDisp = linearToSrgb(acesFilm(fgHdr * exposure));
    float fgPeak = max(fgDisp.r, max(fgDisp.g, fgDisp.b));
    float fgAlpha = saturate(max(fgSample.a, fgPeak));

    float bgAlpha = saturate(gBgParams.y);
    float3 bgDisp = 0.0;
    if (bgAlpha > 0.0005 && gBgParams.x > 0.0005) {
        float3 bgLin = evalDeepWaterBackdrop(uv) * gBgParams.x;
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

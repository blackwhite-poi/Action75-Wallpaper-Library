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
// Intricate 3-Stage Acrylic-Pour Fluid Marble Composition (Matches All 3 Ref Images!)
// Returns float4(opalRiver, iridPhase, pearlInk, reliefHeight)
// ============================================================================
float4 evalBaseMarbleField(float2 uv, float t, float paletteIdx) {
    float aspect = gScreenParams.z;
    float2 p = float2((uv.x - 0.5) * aspect, uv.y - 0.5);

    // Sweeping diagonal composition across 8:3 ultra-wide keyboard
    float cA = 0.90;
    float sA = 0.436;
    float2 dp = float2(p.x * cA + p.y * sA, -p.x * sA + p.y * cA);

    // 3-Stage Swirling Domain Warp -> authentic poured acrylic marble hooks, tongues & eddies!
    float2 drift = float2(t * 0.052, -t * 0.025);
    float2 w1 = float2(
        fbm3(dp * 1.25 + drift + float2(1.4, 3.2)) - 0.5,
        fbm3(dp * 1.25 - drift * 0.75 + float2(6.8, 1.7)) - 0.5
    );
    float2 q = dp + w1 * 0.85;

    float2 w2 = float2(
        fbm3(q * 2.35 + float2(t * 0.038, 4.1)) - 0.5,
        fbm3(q * 2.35 + float2(2.9, -t * 0.032)) - 0.5
    );
    float2 r = q + w2 * 0.46;

    // Fine turbulent acrylic-curl hook layer
    float2 w3 = float2(
        vnoise2D(r * 4.4 + float2(5.2, -t * 0.04)) - 0.5,
        vnoise2D(r * 4.4 + float2(-2.1, t * 0.05)) - 0.5
    );
    float2 s = r + w3 * 0.16;

    float spine = s.y + 0.18 * sin(s.x * 1.45 + t * 0.12) + 0.10 * cos(s.x * 2.7 - 0.8);
    float distRiver = abs(spine);
    float eddyField = fbm3(s * 1.95 + float2(0.0, t * 0.028));
    float fineCloud = fbm3(s * 3.80 + float2(3.7, -2.4));

    // Continuous UNWRAPPED multi-hue opal film phase -> ZERO bilinear wrap seam across 0..1!
    float iridPhase = r.x * 0.44 + s.y * 0.78 + eddyField * 1.15 + w2.x * 0.65 + t * 0.022;

    float opalRiver = 0.0;
    float pearlInk = 0.0;
    float reliefH = 0.0;

    if (abs(paletteIdx - 1.0) < 0.5) {
        // STYLE 1: Porcelain Opal (Ref Image 1!)
        // Sculpted swirling layered clay-porcelain contour streams weaving around sunken jewel opal pools!
        float poolNoise = fbm3(r * 1.48 + float2(2.6, 4.1));
        float poolBoost = exp(-sq((distRiver - 0.12) / 0.36)) * 0.24;
        opalRiver = smoothstep(0.56, 0.78, poolNoise + poolBoost);

        // Sweeping topographic porcelain ribbon field (drives deep plum-slate grooves vs pearl ridges!)
        float topo = spine * 1.65 + w1.y * 1.45 + w2.x * 0.85;
        pearlInk = saturate(0.5 + 0.5 * sin(topo * 9.5));
        reliefH = saturate(0.45 + 0.35 * cos(topo * 6.5) + 0.22 * opalRiver);
    } else if (abs(paletteIdx - 2.0) < 0.5) {
        // STYLE 2: Smokey Ink Rift (Ref Image 3!)
        // ~68% velvety curling dark charcoal smoke parting in turbulent fissures to reveal bright pastel opal rifts!
        float riftScore = eddyField * 0.74 + fineCloud * 0.26 + exp(-sq(distRiver / 0.34)) * 0.32 - 0.10;
        opalRiver = smoothstep(0.50, 0.72, riftScore);
        // Curling mid-grey & misty ash-smoke ribbons hugging the rifts against deep charcoal ink!
        float smokeBillow = smoothstep(0.36, 0.76, eddyField * 0.62 + fineCloud * 0.38 + exp(-sq(distRiver / 0.56)) * 0.20);
        pearlInk = saturate(smokeBillow * (1.0 - opalRiver * 0.68));
        reliefH = saturate(eddyField * 0.65 + fineCloud * 0.25 + opalRiver * 0.20);
    } else if (abs(paletteIdx - 3.0) < 0.5) {
        // STYLE 3: Liquid Prism — high-contrast sleek dark liquid-chrome folds with vivid twin bismuth/opal rivers!
        float twin = max(exp(-sq((spine - 0.16) / 0.15)), exp(-sq((spine + 0.18) / 0.14)));
        float branch = smoothstep(0.64, 0.82, eddyField) * exp(-sq(distRiver / 0.65)) * 0.75;
        opalRiver = smoothstep(0.30, 0.74, twin + branch);
        pearlInk = saturate(exp(-sq((opalRiver - 0.36) / 0.16)) * 0.90);
        reliefH = saturate(0.28 + 0.48 * twin + 0.28 * eddyField);
    } else {
        // STYLE 0: Obsidian Opal (Default — Ref Image 2!)
        // ~52% deep glossy jet-black obsidian ink flanks + dramatic sweeping sculpted opal river + feathery creamy white marble borders!
        // Dramatic dark ink fingers hook organically INTO the river edge!
        float riverWidth = 0.21 + 0.11 * eddyField - 0.08 * smoothstep(0.58, 0.84, fineCloud);
        float mainRiver = exp(-sq(distRiver / max(riverWidth, 0.08)));
        // Curled acrylic-pour opal tributary & island flecks in the dark flanks
        float hookBay = smoothstep(0.66, 0.84, eddyField) * exp(-sq((distRiver - 0.36) / 0.24)) * 0.82;
        float core = saturate(mainRiver + hookBay);

        opalRiver = smoothstep(0.36, 0.78, core);
        // Feathery creamy pearl-white marble ribbons & wispy acrylic tongues framing the opal river!
        float whiteBand = exp(-sq((core - 0.30) / 0.14)) * (0.68 + 0.52 * fineCloud);
        float outerWisp = smoothstep(0.10, 0.28, core) * smoothstep(0.42, 0.78, fineCloud) * 0.65;
        pearlInk = saturate(whiteBand + outerWisp);
        reliefH = saturate(core * 0.62 + pearlInk * 0.38 + (eddyField - 0.5) * 0.22);
    }

    return float4(opalRiver, iridPhase, pearlInk, reliefH);
}

// ============================================================================
// PASS 0: Seed Initial High-Res Fluid Dye Field
// ============================================================================
float4 PS_SeedDye(VSOut input) : SV_Target {
    return evalBaseMarbleField(input.uv, gBloomParams.w, gStyleParams.x);
}

// ============================================================================
// PASS 1: Navier-Stokes Velocity Advection + Ambient Shear + Key/Drag Impulses
// ============================================================================
float4 PS_AdvectVel(VSOut input) : SV_Target {
    float dt = gSimParams.x;
    float flowSpeed = gSimParams.y;
    float turb = gSimParams.z;
    float visc = gSimParams.w;
    float aspect = gScreenParams.z;
    float t = gBloomParams.w;

    float2 uv = input.uv;
    float2 curVel = gTex0.Sample(gLinearClamp, uv).xy;

    float2 backUv = clamp(uv - curVel * float2(1.0 / aspect, 1.0) * (dt * 0.44), 0.002, 0.998);
    float2 vel = gTex0.Sample(gLinearClamp, backUv).xy;

    vel *= exp(-dt * (0.58 + 0.90 * visc));

    if (flowSpeed > 0.001) {
        float2 p = float2((uv.x - 0.5) * aspect, uv.y - 0.5);
        float e = 0.04;
        float n0 = fbm3(p * 1.55 + float2(t * 0.14, -t * 0.08));
        float nX = fbm3((p + float2(e, 0.0)) * 1.55 + float2(t * 0.14, -t * 0.08));
        float nY = fbm3((p + float2(0.0, e)) * 1.55 + float2(t * 0.14, -t * 0.08));
        float2 curlDrift = float2((nY - n0) / e, -(nX - n0) / e) * (0.16 * turb * flowSpeed);
        float2 riverDrift = float2(0.26, 0.11 * cos(p.x * 1.6 + t * 0.3)) * (0.36 * flowSpeed);
        vel += (curlDrift + riverDrift) * dt;
    }

    float surgeStr = gBgParams.z;
    if (surgeStr > 0.002) {
        float wavePos = frac(gBgParams.w * 0.42) * 1.6 - 0.3;
        float dBand = (uv.x * 0.85 + uv.y * 0.35) - wavePos;
        float env = exp(-sq(dBand / 0.24));
        vel += float2(3.1, 1.15 * sin(uv.x * 8.0 - gBgParams.w * 3.0)) * (env * surgeStr * dt * 3.2);
    }

    int splatCount = (int)gEventCounts.x;
    [loop]
    for (int i = 0; i < 16; ++i) {
        if (i >= splatCount) break;
        float4 pd = gSplatPosDir[i];
        float4 pr = gSplatParam[i];
        if (pr.y <= 0.001) continue;
        float2 d = float2((uv.x - pd.x) * aspect, uv.y - pd.y);
        float r = max(pr.x, 0.02);
        float d2 = dot(d, d);
        if (d2 < r * r * 6.5) {
            float g = exp(-d2 / (r * r));
            float2 tang = float2(-d.y, d.x) / max(sqrt(d2), 0.018);
            float spinDir = ((i & 1) == 0) ? 0.95 : -0.95;
            vel += (pd.zw * 3.25 + tang * spinDir) * (g * pr.y * dt * 6.2);
        }
    }

    int vortexCount = (int)gEventCounts.y;
    [loop]
    for (int vIdx = 0; vIdx < 8; ++vIdx) {
        if (vIdx >= vortexCount) break;
        float4 vt = gVortices[vIdx];
        if (abs(vt.w) <= 0.001) continue;
        float2 d = float2((uv.x - vt.x) * aspect, uv.y - vt.y);
        float r = max(vt.z, 0.03);
        float d2 = dot(d, d);
        if (d2 < r * r * 7.5) {
            float dist = sqrt(max(d2, 1e-5));
            float ring = (dist / r) * exp(-d2 / (r * r * 1.45));
            float2 tang = float2(-d.y, d.x) / max(dist, 0.015);
            vel += tang * (ring * vt.w * dt * 8.8);
        }
    }

    // Smooth slip boundary containment -> fluid glides gracefully along screen edges with ZERO clamping streaks!
    float edgeX = smoothstep(0.0, 0.04, uv.x) * smoothstep(1.0, 0.96, uv.x);
    float edgeY = smoothstep(0.0, 0.08, uv.y) * smoothstep(1.0, 0.92, uv.y);
    vel.x *= lerp(0.15, 1.0, edgeX);
    vel.y *= lerp(0.08, 1.0, edgeY);
    vel = clamp(vel, -4.2, 4.2);
    return float4(vel, 0.0, 1.0);
}

// ============================================================================
// PASS 2-6: Curl, Vorticity Confinement, Divergence, Jacobi Pressure, GradSub
// ============================================================================
float4 PS_Curl(VSOut input) : SV_Target {
    float2 texel = gGridInv.xy;
    float vL = gTex0.Sample(gLinearClamp, input.uv - float2(texel.x, 0.0)).y;
    float vR = gTex0.Sample(gLinearClamp, input.uv + float2(texel.x, 0.0)).y;
    float uB = gTex0.Sample(gLinearClamp, input.uv - float2(0.0, texel.y)).x;
    float uT = gTex0.Sample(gLinearClamp, input.uv + float2(0.0, texel.y)).x;
    return float4(0.5 * ((vR - vL) - (uT - uB)), 0.0, 0.0, 1.0);
}

float4 PS_Vorticity(VSOut input) : SV_Target {
    float2 texel = gGridInv.xy;
    float dt = gSimParams.x;
    float turb = gSimParams.z;

    float cL = abs(gTex1.Sample(gLinearClamp, input.uv - float2(texel.x, 0.0)).x);
    float cR = abs(gTex1.Sample(gLinearClamp, input.uv + float2(texel.x, 0.0)).x);
    float cB = abs(gTex1.Sample(gLinearClamp, input.uv - float2(0.0, texel.y)).x);
    float cT = abs(gTex1.Sample(gLinearClamp, input.uv + float2(0.0, texel.y)).x);
    float cC = gTex1.Sample(gLinearClamp, input.uv).x;

    float2 grad = 0.5 * float2(cR - cL, cT - cB);
    float len = length(grad);
    float2 force = float2(0.0, 0.0);
    if (len > 1e-4) {
        float2 n = grad / len;
        force = float2(n.y, -n.x) * cC * (2.25 * turb);
    }

    float2 vel = gTex0.Sample(gLinearClamp, input.uv).xy + force * dt;
    return float4(clamp(vel, -4.2, 4.2), 0.0, 1.0);
}

float4 PS_Divergence(VSOut input) : SV_Target {
    float2 texel = gGridInv.xy;
    float2 vC = gTex0.Sample(gLinearClamp, input.uv).xy;
    float vL = (input.uv.x - texel.x < 0.0) ? -vC.x : gTex0.Sample(gLinearClamp, input.uv - float2(texel.x, 0.0)).x;
    float vR = (input.uv.x + texel.x > 1.0) ? -vC.x : gTex0.Sample(gLinearClamp, input.uv + float2(texel.x, 0.0)).x;
    float vB = (input.uv.y - texel.y < 0.0) ? -vC.y : gTex0.Sample(gLinearClamp, input.uv - float2(0.0, texel.y)).y;
    float vT = (input.uv.y + texel.y > 1.0) ? -vC.y : gTex0.Sample(gLinearClamp, input.uv + float2(0.0, texel.y)).y;
    return float4(0.5 * ((vR - vL) + (vT - vB)), 0.0, 0.0, 1.0);
}

float4 PS_Pressure(VSOut input) : SV_Target {
    float2 texel = gGridInv.xy;
    float pL = gTex0.Sample(gLinearClamp, input.uv - float2(texel.x, 0.0)).x;
    float pR = gTex0.Sample(gLinearClamp, input.uv + float2(texel.x, 0.0)).x;
    float pB = gTex0.Sample(gLinearClamp, input.uv - float2(0.0, texel.y)).x;
    float pT = gTex0.Sample(gLinearClamp, input.uv + float2(0.0, texel.y)).x;
    float div = gTex1.Sample(gLinearClamp, input.uv).x;
    return float4(clamp(0.25 * (pL + pR + pB + pT - div), -8.0, 8.0), 0.0, 0.0, 1.0);
}

float4 PS_GradSubtract(VSOut input) : SV_Target {
    float2 texel = gGridInv.xy;
    float pL = gTex1.Sample(gLinearClamp, input.uv - float2(texel.x, 0.0)).x;
    float pR = gTex1.Sample(gLinearClamp, input.uv + float2(texel.x, 0.0)).x;
    float pB = gTex1.Sample(gLinearClamp, input.uv - float2(0.0, texel.y)).x;
    float pT = gTex1.Sample(gLinearClamp, input.uv + float2(0.0, texel.y)).x;
    float2 vel = gTex0.Sample(gLinearClamp, input.uv).xy - 0.5 * float2(pR - pL, pT - pB);
    return float4(clamp(vel, -4.2, 4.2), 0.0, 1.0);
}

// ============================================================================
// PASS 7: 2nd-Order MacCormack Pigment/Opal Advection + Immiscible Self-Healing!
// ============================================================================
float4 PS_AdvectDye(VSOut input) : SV_Target {
    float dt = gSimParams.x;
    float flowSpeed = gSimParams.y;
    float visc = gSimParams.w;
    float aspect = gScreenParams.z;
    float paletteIdx = gStyleParams.x;
    float t = gBloomParams.w;
    float2 uv = input.uv;
    float2 invAspect = float2(1.0 / aspect, 1.0);
    float2 texel = gGridInv.zw;

    float2 vel = gTex1.Sample(gLinearClamp, uv).xy;
    float2 advStep = vel * invAspect * (dt * 0.46);
    float2 backUv = clamp(uv - advStep, 0.001, 0.999);
    float4 phiHat = gTex0.Sample(gLinearClamp, backUv);

    float2 velBack = gTex1.Sample(gLinearClamp, backUv).xy;
    float2 fwdUv = clamp(backUv + velBack * invAspect * (dt * 0.46), 0.001, 0.999);
    float4 phiFwd = gTex0.Sample(gLinearClamp, fwdUv);
    float4 phiCur = gTex0.Sample(gLinearClamp, uv);

    float4 n00 = gTex0.Sample(gLinearClamp, backUv + float2(-texel.x, -texel.y) * 0.5);
    float4 n10 = gTex0.Sample(gLinearClamp, backUv + float2( texel.x, -texel.y) * 0.5);
    float4 n01 = gTex0.Sample(gLinearClamp, backUv + float2(-texel.x,  texel.y) * 0.5);
    float4 n11 = gTex0.Sample(gLinearClamp, backUv + float2( texel.x,  texel.y) * 0.5);
    float4 lo = min(min(n00, n10), min(n01, n11));
    float4 hi = max(max(n00, n10), max(n01, n11));

    float4 dye = clamp(phiHat + 0.5 * (phiCur - phiFwd), lo, hi);

    // Gentle continuous replenishment toward flowing base marble field -> stays razor-sharp forever!
    float4 baseMarble = evalBaseMarbleField(uv, t, paletteIdx);
    float relaxRate = dt * (0.040 + 0.045 * visc) * (0.32 + 0.68 * flowSpeed);
    dye = lerp(dye, baseMarble, saturate(relaxRate));

    float sep = saturate(dt * 0.38);
    dye.r = lerp(dye.r, smoothstep(0.06, 0.94, dye.r), sep * 0.28);

    // Keystroke & Mouse-Drag Fresh Opal + Creamy Pearl-White Ink Swirl Injection!
    int splatCount = (int)gEventCounts.x;
    [loop]
    for (int i = 0; i < 16; ++i) {
        if (i >= splatCount) break;
        float4 pd = gSplatPosDir[i];
        float4 pr = gSplatParam[i];
        if (pr.z <= 0.001) continue;
        float2 d = float2((uv.x - pd.x) * aspect, uv.y - pd.y);
        float r = max(pr.x, 0.02);
        float d2 = dot(d, d);
        if (d2 < r * r * 6.5) {
            float gCore = exp(-d2 / (r * r * 0.72));
            float gRim  = exp(-sq((sqrt(max(d2, 1e-5)) - r * 0.80) / (r * 0.40)));
            float inj = saturate(gCore * pr.z * dt * 5.6);
            dye.r = saturate(dye.r + inj * 0.88);
            // Smooth continuous unwrapped phase shift -> ZERO sawtooth seam!
            float targetPhase = floor(dye.g) + pr.w;
            float phaseDiff = targetPhase - dye.g;
            if (phaseDiff > 0.5) phaseDiff -= 1.0;
            if (phaseDiff < -0.5) phaseDiff += 1.0;
            dye.g += phaseDiff * saturate(gCore * pr.z * dt * 5.2);
            dye.b = saturate(dye.b + gRim * pr.z * dt * 4.2);
            dye.a = saturate(dye.a + (gCore * 0.75 + gRim * 0.50) * pr.z * dt * 4.2);
        }
    }

    int vortexCount = (int)gEventCounts.y;
    [loop]
    for (int vIdx = 0; vIdx < 8; ++vIdx) {
        if (vIdx >= vortexCount) break;
        float4 vt = gVortices[vIdx];
        if (abs(vt.w) <= 0.001) continue;
        float2 d = float2((uv.x - vt.x) * aspect, uv.y - vt.y);
        float r = max(vt.z * 0.85, 0.025);
        float d2 = dot(d, d);
        if (d2 < r * r * 5.5) {
            float g = exp(-d2 / (r * r));
            float w = abs(vt.w);
            dye.r = saturate(dye.r + g * w * dt * 1.6);
            dye.g += g * dt * 0.42 * (vt.w > 0.0 ? 1.0 : -1.0);
            dye.b = saturate(dye.b + g * (1.0 - g) * w * dt * 2.8);
            dye.a = saturate(dye.a + g * w * dt * 2.0);
        }
    }

    return float4(saturate(dye.r), clamp(dye.g, -8.0, 8.0), saturate(dye.b), saturate(dye.a));
}

// ============================================================================
// PASS 8: Full-Res 1920x720 Gallery Liquid-Resin & Holographic Opal Shading!
// Pure 100% continuous silky fluid flow (ZERO blocky Voronoi tile seams!)
// ============================================================================
float4 PS_ShadeFluid(VSOut input) : SV_Target {
    float fluidOpacity = saturate(gStyleParams.z);
    if (fluidOpacity <= 0.001) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    float2 uv = input.uv;
    float aspect = gScreenParams.z;
    float paletteIdx = gStyleParams.x;
    float opalBright = gStyleParams.y;
    float iridSat = gStyleParams.w;

    float glitterGain = gMaterialParams.x;
    float glossGain = gMaterialParams.y;
    float veinSharp = gMaterialParams.z;
    float hueShift = gMaterialParams.w;
    float sunburst = gEventCounts.z;
    float t = gBloomParams.w;

    float isPorcelain = (abs(paletteIdx - 1.0) < 0.5) ? 1.0 : 0.0;
    float isSmokey    = (abs(paletteIdx - 2.0) < 0.5) ? 1.0 : 0.0;
    float isPrism     = (abs(paletteIdx - 3.0) < 0.5) ? 1.0 : 0.0;
    float isObsidian  = (paletteIdx < 0.5) ? 1.0 : 0.0;

    // 1. Sample live Navier-Stokes Dye + gradients
    float2 texel = gGridInv.zw * 1.15;
    float4 dyeC = gTex0.Sample(gLinearClamp, uv);
    float4 dyeL = gTex0.Sample(gLinearClamp, uv - float2(texel.x, 0.0));
    float4 dyeR = gTex0.Sample(gLinearClamp, uv + float2(texel.x, 0.0));
    float4 dyeB = gTex0.Sample(gLinearClamp, uv - float2(0.0, texel.y));
    float4 dyeT = gTex0.Sample(gLinearClamp, uv + float2(0.0, texel.y));
    float2 vel = gTex1.Sample(gLinearClamp, uv).xy;

    float opal = dyeC.r;
    float iridPhase = dyeC.g;
    float pearl = dyeC.b;
    float relief = dyeC.a;

    float2 gradOpal = float2(dyeR.r - dyeL.r, dyeT.r - dyeB.r) * 0.5;
    float2 gradPearl = float2(dyeR.b - dyeL.b, dyeT.b - dyeB.b) * 0.5;
    float2 gradH = float2(dyeR.a - dyeL.a, dyeT.a - dyeB.a) * 0.5;
    float shearMag = saturate(length(gradOpal) * 24.0 + length(gradPearl) * 16.0 + length(vel) * 0.55);

    // 2. Multi-Layer Stacked Acrylic-Pour Contour Striations (razor-sharp native 1920x720!)
    float contourPhase = opal * (28.0 * veinSharp) + pearl * (20.0 * veinSharp) + iridPhase * 6.5;
    float stri1 = 0.5 + 0.5 * sin(contourPhase);
    float stri2 = 0.5 + 0.5 * sin(contourPhase * 2.35 + relief * 8.0);
    float contourBands = stri1 * 0.65 + stri2 * 0.35;

    // 3. Delicate Hairline Dark Ink Veins meandering through the luminous opal core (Ref Image 2!)
    float veinWave1 = sin(opal * 13.5 - iridPhase * 9.2 + pearl * 5.8);
    float veinWave2 = sin(opal * 23.0 + iridPhase * 12.0 - relief * 7.5);
    float hairlineVein = saturate(
        exp(-sq(veinWave1 * (22.0 + 10.0 * veinSharp))) * 0.85 +
        exp(-sq(veinWave2 * (28.0 + 12.0 * veinSharp))) * 0.45
    ) * smoothstep(0.18, 0.58, opal);

    // 4. Calibrated Rich Linear Holographic Opal Color (Champagne Gold -> Blush Pink -> Lavender -> Electric Cyan!)
    float phaseShift = iridPhase + (contourBands - 0.5) * 0.16 + dot(gradOpal, float2(3.2, 2.4));
    float3 opalCol = evalOpalSpectrum(phaseShift, iridSat, isPrism);
    opalCol = max(rotateHue(opalCol, hueShift), 0.0);

    // 5. 3D Sculpted Liquid-Resin / Silky Liquid-Porcelain Normal & Gallery Lighting!
    float2 gradDir = normalize(gradOpal + gradPearl + float2(1e-4, 1e-4));
    float striDeriv = (cos(contourPhase) * 0.65 + cos(contourPhase * 2.35 + relief * 8.0) * 0.82) * veinSharp;
    float2 totalGrad = gradH * 7.5 + gradOpal * (5.2 * (0.35 + 0.65 * contourBands))
                     + gradPearl * (4.4 * veinSharp)
                     + gradDir * striDeriv * (isPorcelain > 0.5 ? 0.78 : 0.34);

    float3 N = normalize(float3(-totalGrad.x * (0.60 + 0.72 * glossGain),
                                -totalGrad.y * (0.60 + 0.72 * glossGain),
                                1.0));
    float3 V = float3(0.0, 0.0, 1.0);
    float3 L1 = normalize(float3(-0.48, -0.52, 0.70));
    float3 L2 = normalize(float3( 0.56,  0.42, 0.71));
    float3 H1 = normalize(L1 + V);
    float3 H2 = normalize(L2 + V);

    float diff1 = 0.50 + 0.50 * saturate(dot(N, L1));
    float spec1 = safePow(max(dot(N, H1), 0.0), lerp(36.0, 68.0, isObsidian + isPrism));
    float spec2 = safePow(max(dot(N, H2), 0.0), 28.0);
    float fresnel = safePow(1.0 - max(dot(N, V), 0.0), 2.8);

    // 6. Compose Radiant Continuous Fluid Material by Selected Style!
    float3 fgCol = 0.0;
    float fgAlpha = 0.0;

    if (isPorcelain > 0.5) {
        // STYLE 1: Porcelain Opal — bright radiant liquid-pearl silk + rich sculpted contour valleys + juicy opal pools (ZERO cell cracks!)
        float3 grooveDark  = float3(0.032, 0.026, 0.072); // Sculpted plum-slate fluid valleys for unmistakable 3D depth!
        float3 clayMid     = float3(0.25, 0.27, 0.36);
        float3 clayPearl   = float3(0.72, 0.75, 0.85);    // Bright luminous liquid pearl-porcelain crests

        float ridgeProf = smoothstep(0.06, 0.92, contourBands);
        float grooveMask = smoothstep(0.05, 0.76, shearMag * 0.76 + (1.0 - pearl) * 0.54);
        float3 porcelainLayer = lerp(clayPearl, lerp(grooveDark, clayMid, ridgeProf), grooveMask * 0.88) * diff1;

        // Radiant holographic opal pools & liquid pearlescent ridge glints
        float opalMix = smoothstep(0.20, 0.74, opal);
        float ridgeIrid = smoothstep(0.50, 0.92, ridgeProf) * shearMag * 0.56;
        float3 opalPoolCol = opalCol * (0.86 + 0.36 * diff1);
        float3 surface = lerp(porcelainLayer, opalPoolCol, saturate(opalMix + ridgeIrid));

        // Glossy wet liquid-porcelain highlights & iridescent pearlescent rim sheen
        float3 specCol = float3(1.00, 0.98, 0.95) * (spec1 * 1.05 + spec2 * 0.42) * glossGain
                       + opalCol * fresnel * (0.65 * glossGain);
        fgCol = (surface * opalBright * 0.98 + specCol) * (1.0 + 0.32 * sunburst);

        float reliefVis = saturate(opalMix * 1.15 + grooveMask * 0.86 + spec1 * 1.4);
        fgAlpha = saturate(reliefVis * 0.96);
    } else if (isSmokey > 0.5) {
        // STYLE 2: Smokey Ink Rift — velvety charcoal clouds parting over radiant luminous opal rifts!
        float3 ashDark  = float3(0.010, 0.012, 0.016);
        float3 ashMid   = float3(0.052, 0.058, 0.068);
        float3 ashLight = float3(0.250, 0.270, 0.305);

        float smokeLayerVal = saturate(pearl * 0.72 + contourBands * 0.30);
        float3 smokeCol = lerp(ashDark, lerp(ashMid, ashLight, smoothstep(0.48, 0.95, smokeLayerVal)), smoothstep(0.16, 0.74, smokeLayerVal));
        smokeCol *= (0.68 + 0.48 * diff1);

        float riftMask = smoothstep(0.26, 0.68, opal);
        float3 opalCore = opalCol * (1.08 + 0.34 * diff1) * (1.0 - hairlineVein * 0.50);
        float riftRim = exp(-sq((opal - 0.38) / 0.12));
        float3 surface = lerp(smokeCol, opalCore, riftMask);
        surface += float3(0.26, 0.28, 0.32) * riftRim * (0.4 + 0.6 * contourBands);

        float3 specCol = lerp(float3(0.75, 0.80, 0.88), opalCol, 0.65) * (spec1 * 0.48 + spec2 * 0.22 + fresnel * 0.34) * glossGain;
        fgCol = (surface * opalBright * 1.08 + specCol) * (1.0 + 0.35 * sunburst);
        fgAlpha = saturate(max(riftMask * 1.15, smoothstep(0.20, 0.88, pearl) * 0.78) + spec1 * 0.75);
    } else if (isPrism > 0.5) {
        // STYLE 3: Liquid Prism — sleek dark molten liquid-obsidian chrome & blazing iridescent ribbons!
        float ribbonMask = smoothstep(0.18, 0.72, opal);
        float chromeBand = smoothstep(0.22, 0.90, contourBands);
        float3 chromeFold = lerp(float3(0.014, 0.017, 0.028), float3(0.38, 0.44, 0.56), chromeBand * chromeBand);
        float3 surface = lerp(chromeFold * (0.40 + 0.88 * pearl), opalCol * (1.08 + 0.40 * diff1), ribbonMask);
        surface *= (1.0 - hairlineVein * 0.62);

        float activeMetal = saturate(ribbonMask + pearl * 0.85);
        float3 specCol = float3(1.0, 0.98, 0.94) * (spec1 * 1.45 + spec2 * 0.58) * glossGain * (0.28 + 0.72 * activeMetal)
                       + opalCol * fresnel * (1.05 * glossGain * activeMetal);
        fgCol = (surface * opalBright * 1.08 + specCol) * (1.0 + 0.38 * sunburst);
        fgAlpha = saturate(max(ribbonMask * 1.18, pearl * 0.75) + spec1 * 1.15 + fresnel * 0.48);
    } else {
        // STYLE 0: Obsidian Opal (Default) — deep jet-black obsidian flanks + radiant pearl-white ribbons & glowing opal river!
        float opalMask = smoothstep(0.26, 0.72, opal);
        float pearlMask = smoothstep(0.16, 0.80, pearl) * (1.0 - opalMask * 0.42);

        float3 whiteInk = lerp(float3(0.18, 0.21, 0.27), float3(0.88, 0.92, 0.98), smoothstep(0.12, 0.86, contourBands));
        float3 opalCore = opalCol * (1.04 + 0.36 * diff1);
        opalCore = lerp(opalCore, float3(0.015, 0.018, 0.025), hairlineVein * 0.78);

        float flankWisp = smoothstep(0.42, 0.86, contourBands) * smoothstep(0.03, 0.28, opal + pearl * 0.65) * (1.0 - opalMask);

        float3 surface = whiteInk * (pearlMask * 0.95 + flankWisp * 0.52) * diff1;
        surface = lerp(surface, opalCore, opalMask);

        float activeResin = saturate(opalMask + pearlMask * 0.88 + flankWisp * 0.68);
        float3 specCol = float3(1.00, 0.99, 0.96) * (spec1 * 1.25 + spec2 * 0.42) * glossGain * (0.20 + 0.80 * activeResin)
                       + opalCol * fresnel * (0.65 * glossGain * activeResin);

        fgCol = (surface * opalBright * 1.08 + specCol) * (1.0 + 0.35 * sunburst);
        fgAlpha = saturate(max(opalMask * 1.15, max(pearlMask * 0.94, flankWisp * 0.68)) + spec1 * 0.90);
    }

    // 7. CRISP PINPOINT STARLIGHT & HOLOGRAPHIC PRISM GLITTER FLECKS (Ref Image 2 & 3!)
    if (glitterGain > 0.005) {
        float2 pAsp = float2(uv.x * aspect, uv.y) - vel * 0.025 + float2(t * 0.008, -t * 0.004);
        float2 gUv1 = pAsp * 46.0;
        float2 cell1 = floor(gUv1);
        float2 f1 = frac(gUv1);
        float rnd1 = hash12(cell1 * 1.73 + 11.7);
        float speck = 0.0;
        float3 speckCol = float3(0.95, 0.97, 1.0);

        float seamBoost = exp(-sq((opal - 0.22) / 0.22)) * 0.055 + (1.0 - opal) * 0.032;
        if (rnd1 > (0.942 - seamBoost)) {
            float2 pt = float2(hash12(cell1 + 19.1), hash12(cell1 + 37.3)) * 0.64 + 0.18;
            float r2 = dot(f1 - pt, f1 - pt);
            float sz = 180.0 + 260.0 * hash12(cell1 + 53.1);
            float tw = 0.55 + 0.45 * sin(gScreenParams.w * (1.8 + 3.2 * rnd1) + rnd1 * 55.0);
            speck = exp(-r2 * sz) * tw * (0.95 + 0.90 * hash12(cell1 + 7.9));
            float prismPick = hash12(cell1 + 91.3);
            if (prismPick > 0.58) {
                speckCol = evalOpalSpectrum(prismPick * 3.0 + iridPhase, 1.55, 1.0) * 1.45;
            }
        }

        float2 gUv2 = pAsp * 21.0 + float2(7.3, 4.1);
        float2 cell2 = floor(gUv2);
        float2 f2 = frac(gUv2);
        float rnd2 = hash12(cell2 * 2.31 + 29.1);
        if (rnd2 > (0.966 - seamBoost * 0.60)) {
            float2 pt2 = float2(hash12(cell2 + 13.3), hash12(cell2 + 41.7)) * 0.60 + 0.20;
            float r2 = dot(f2 - pt2, f2 - pt2);
            float dotCore = smoothstep(0.0095, 0.0018, r2);
            float tw2 = 0.68 + 0.32 * sin(gScreenParams.w * (1.4 + 2.2 * rnd2) + rnd2 * 38.0);
            speck = max(speck, dotCore * tw2 * 1.45);
            if (hash12(cell2 + 61.7) > 0.68) {
                speckCol = evalOpalSpectrum(rnd2 * 5.0 + iridPhase, 1.45, 1.0) * 1.45;
            }
        }

        float palGlitter = (isPorcelain > 0.5) ? 0.38 : ((isSmokey > 0.5) ? 0.68 : 1.15);
        float3 glitterRgb = speckCol * (speck * glitterGain * palGlitter * 1.25);
        fgCol += glitterRgb;
        fgAlpha = max(fgAlpha, saturate(speck * glitterGain * palGlitter));
    }

    fgCol = max(fgCol, 0.0);
    fgAlpha = saturate(fgAlpha) * fluidOpacity;
    return float4(fgCol * fluidOpacity, fgAlpha);
}

// ============================================================================
// PASS 9: Soft Optical Bloom
// ============================================================================
float4 PS_BloomDown(VSOut input) : SV_Target {
    float2 texel = gPassParams.xy;
    float3 c0 = clamp(gTex0.Sample(gLinearClamp, input.uv + float2(-texel.x, -texel.y)).rgb, 0.0, 14.0);
    float3 c1 = clamp(gTex0.Sample(gLinearClamp, input.uv + float2( texel.x, -texel.y)).rgb, 0.0, 14.0);
    float3 c2 = clamp(gTex0.Sample(gLinearClamp, input.uv + float2(-texel.x,  texel.y)).rgb, 0.0, 14.0);
    float3 c3 = clamp(gTex0.Sample(gLinearClamp, input.uv + float2( texel.x,  texel.y)).rgb, 0.0, 14.0);
    float3 cc = clamp(gTex0.Sample(gLinearClamp, input.uv).rgb, 0.0, 14.0);

    float3 col = cc * 0.36 + (c0 + c1 + c2 + c3) * 0.16;

    if (gPassParams.z > 0.5) {
        float thresh = gBloomParams.x;
        float knee = 0.30;
        float br = max(col.r, max(col.g, col.b));
        float soft = clamp(br - thresh + knee, 0.0, 2.0 * knee);
        soft = sq(soft) / (4.0 * knee + 1e-4);
        float contrib = max(soft, br - thresh) / max(br, 1e-4);
        col *= saturate(contrib);
    }

    return float4(max(col, 0.0), 1.0);
}

float4 evalBlur(float2 uv, float2 stepVec) {
    static const float w[5] = { 0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216 };
    float3 sum = clamp(gTex0.Sample(gLinearClamp, uv).rgb, 0.0, 12.0) * w[0];
    [unroll]
    for (int i = 1; i < 5; ++i) {
        float2 off = stepVec * (float)i * 1.30;
        sum += clamp(gTex0.Sample(gLinearClamp, uv + off).rgb, 0.0, 12.0) * w[i];
        sum += clamp(gTex0.Sample(gLinearClamp, uv - off).rgb, 0.0, 12.0) * w[i];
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
// Deep Calibrated Obsidian / Porcelain / Smokey Charcoal Resin Backdrop!
// ============================================================================
float3 evalResinBackdrop(float2 uv) {
    float paletteIdx = gStyleParams.x;
    float aspect = gScreenParams.z;
    float2 p = float2((uv.x - 0.5) * aspect, uv.y - 0.5);
    float subtleCloud = fbm3(p * 1.85 + float2(2.3, 5.1));

    if (abs(paletteIdx - 1.0) < 0.5) {
        // Porcelain Opal: luminous bright liquid alabaster-pearl backdrop
        return lerp(float3(0.46, 0.49, 0.58), float3(0.72, 0.75, 0.84), subtleCloud);
    } else if (abs(paletteIdx - 2.0) < 0.5) {
        // Smokey Ink Rift: deep velvety charcoal black-slate
        return lerp(float3(0.012, 0.014, 0.018), float3(0.042, 0.046, 0.054), subtleCloud);
    } else if (abs(paletteIdx - 3.0) < 0.5) {
        // Liquid Prism: ultra-deep metallic midnight black
        return lerp(float3(0.002, 0.003, 0.007), float3(0.012, 0.016, 0.028), subtleCloud);
    } else {
        // Obsidian Opal (Default — Ref Image 2!): pure glossy jet-black obsidian resin!
        return lerp(float3(0.002, 0.003, 0.005), float3(0.010, 0.012, 0.016), subtleCloud);
    }
}

// ============================================================================
// PASS 10: Final ACES Filmic Premultiplied-Alpha Composite -> R8G8B8A8_UNORM
// ============================================================================
float4 PS_Composite(VSOut input) : SV_Target {
    float2 uv = input.uv;
    float exposure = gBloomParams.z;
    float bloomGain = gBloomParams.y;

    float4 fgSample  = gTex0.Sample(gLinearClamp, uv);
    float3 bloomHalf = clamp(gTex1.Sample(gLinearClamp, uv).rgb, 0.0, 12.0);
    float3 bloomQtr  = clamp(gTex2.Sample(gLinearClamp, uv).rgb, 0.0, 12.0);

    float fluidOpacity = saturate(gStyleParams.z);
    float3 bloomLin = (bloomHalf * 0.52 + bloomQtr * 0.48) * (bloomGain * fluidOpacity);

    float3 fgHdr = max(fgSample.rgb, 0.0) + max(bloomLin, 0.0);
    float3 fgDisp = linearToSrgb(acesFilm(fgHdr * exposure));
    float fgPeak = max(fgDisp.r, max(fgDisp.g, fgDisp.b));
    float fgAlpha = saturate(max(fgSample.a, fgPeak));

    float bgAlpha = saturate(gBgParams.y);
    float3 bgDisp = 0.0;
    if (bgAlpha > 0.0005 && gBgParams.x > 0.0005) {
        float3 bgLin = evalResinBackdrop(uv) * gBgParams.x;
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

cbuffer SceneCB : register(b0) {
    float4 display;        // width, height, seconds, flowPhase
    float4 modeParams;     // displayMode(0..2), lensType(0..2), brightness, cornerRadiusPx
    float4 opticsParams;   // zoomAmp, dispersion, audioRefract, bgOpacity
    float4 audioStats;     // bass, mid, treble, beatFlux
    float4 colPrimary;     // linear RGB primary, presetId
    float4 colSecondary;   // linear RGB secondary, hasAudio
    float4 colAccent;      // linear RGB accent, pad
    float4 bands[16];      // 64 real-time audio spectrum bands
    float4 peaks[16];      // 64 gravity peak-hold caps
    float4 squares[8];     // Octave resonance squares: gridX, gridY, halfSizeCells, alpha
};

cbuffer FilterCB : register(b1) {
    float4 filterParam;    // xy = step, z = thresh/bloom, w = exposure
};

struct KeycapGpu {
    float4 rect;   // centerPx.x, centerPx.y, widthPx, heightPx
    float4 state;  // keyPressPulse, refractWaveZoom, audioColLevel, tiltX
    float4 extra;  // tiltY, keySeed, colU, held
};
StructuredBuffer<KeycapGpu> keycaps : register(t2);

Texture2D<float4> srcTex   : register(t0);
Texture2D<float4> bloomTex : register(t1);
SamplerState linearClamp   : register(s0);

struct ScreenVsOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

ScreenVsOut ScreenVS(uint id : SV_VertexID) {
    ScreenVsOut o;
    o.uv = float2((id << 1u) & 2u, id & 2u);
    o.pos = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

float sampleBand(float u) {
    float idx = clamp(u, 0.0, 0.999) * 63.0;
    int i0 = (int)floor(idx);
    int i1 = min(63, i0 + 1);
    float f = frac(idx);
    return lerp(bands[i0 >> 2][i0 & 3], bands[i1 >> 2][i1 & 3], f);
}

float samplePeak(float u) {
    float idx = clamp(u, 0.0, 0.999) * 63.0;
    int i0 = (int)floor(idx);
    int i1 = min(63, i0 + 1);
    float f = frac(idx);
    return lerp(peaks[i0 >> 2][i0 & 3], peaks[i1 >> 2][i1 & 3], f);
}

float3 octaveMatrixColor(float heightFrac, float colU, int preset) {
    float h = saturate(heightFrac);
    if (preset == 1) {
        // Authentic Octave Thermal ramp: cyan -> emerald -> electric lime -> amber -> red-coral
        float3 c0 = float3(0.02, 0.68, 1.08);
        float3 c1 = float3(0.04, 1.04, 0.38);
        float3 c2 = float3(0.92, 1.08, 0.04);
        float3 c3 = float3(1.18, 0.22, 0.05);
        if (h < 0.33) return lerp(c0, c1, h / 0.33);
        if (h < 0.68) return lerp(c1, c2, (h - 0.33) / 0.35);
        return lerp(c2, c3, (h - 0.68) / 0.32);
    }
    float t = saturate(h * 0.85 + colU * 0.22);
    return (t < 0.5) ? lerp(colPrimary.rgb, colAccent.rgb, t * 2.0)
                     : lerp(colAccent.rgb, colSecondary.rgb, (t - 0.5) * 2.0);
}

// =========================================================================
// FIELD A: High-Contrast Liquid-Silk Optical Ribbons against Deep Obsidian
// =========================================================================
float3 evalRibbonField(float2 uv, float flowT) {
    float bCol = sampleBand(uv.x);
    float bass = audioStats.x;
    float mid = audioStats.y;
    float beat = audioStats.w;

    // Sculpted high-contrast S-curved ribbons separated in space so deep dark glass contrasts with luminous silk!
    float aPush = (bCol - 0.18) * 0.28;
    float y1 = 0.44 + 0.24 * sin(uv.x * 4.8 - flowT * 0.85) + 0.09 * cos(uv.x * 9.2 + flowT * 0.52) - aPush;
    float y2 = 0.56 + 0.26 * sin(uv.x * 4.0 + flowT * 0.72 + 2.35) - 0.08 * sin(uv.x * 7.8 - flowT * 0.46) + aPush * 0.82;
    float y3 = 0.50 + 0.22 * cos(uv.x * 6.0 - flowT * 1.05 + 1.15) + 0.06 * sin(uv.x * 11.4 + flowT * 0.65) - aPush * 0.60;

    float d1 = abs(uv.y - y1);
    float d2 = abs(uv.y - y2);
    float d3 = abs(uv.y - y3);

    // Tight, vivid silk ribbon profiles so colors stay rich and saturated instead of washing to pastel
    float wScale = 1.0 + bass * 0.28 + beat * 0.18;
    float body1 = exp(-pow(d1 / (0.082 * wScale), 2.0));
    float body2 = exp(-pow(d2 / (0.068 * wScale), 2.0));
    float body3 = exp(-pow(d3 / (0.062 * wScale), 2.0));

    // Incandescent razor-sharp specular filament along each ribbon spine
    float core1 = exp(-pow(d1 / 0.015, 2.0)) * (0.95 + bCol * 1.25);
    float core2 = exp(-pow(d2 / 0.013, 2.0)) * (0.90 + mid * 1.15);
    float core3 = exp(-pow(d3 / 0.014, 2.0)) * (0.85 + bCol * 1.35);

    // Subtle deep cobalt-indigo velvet void so dark areas stay truly luxurious and deep
    float3 base = float3(0.005, 0.008, 0.022) + colPrimary.rgb * 0.032 * exp(-pow((uv.y - 0.52) * 1.8, 2.0));
    float3 c = base;
    c += colPrimary.rgb   * (body1 * (1.25 + 0.75 * bCol) + core1 * 0.65);
    c += colSecondary.rgb * (body2 * (1.20 + 0.70 * bCol) + core2 * 0.65);
    c += colAccent.rgb    * (body3 * (1.05 + 0.80 * bCol) + core3 * 0.60);

    // Clean pearl-white highlight strictly at the spine crest
    float crest = max(core1, max(core2, core3));
    c += float3(1.15, 1.12, 1.22) * pow(saturate(crest * 0.72), 1.6) * 0.62;

    // Subtle live audio equalizer glow rising cleanly from bottom edge
    float barH = clamp(bCol * 0.58, 0.0, 0.75);
    float barEdge = exp(-pow((1.0 - uv.y - barH) / 0.028, 2.0)) * (0.45 * bCol);
    float barBody = smoothstep(barH + 0.04, barH - 0.12, 1.0 - uv.y) * (0.16 * bCol);
    c += lerp(colPrimary.rgb, colAccent.rgb, saturate((1.0 - uv.y) * 1.4)) * (barBody + barEdge);

    return c;
}

// =========================================================================
// FIELD B: Hyper-Crisp Octave Micro-LED Pixel Matrix
// =========================================================================
float3 evalPixelMatrixField(float2 uv, int preset, out float cellAlpha) {
    const float cols = 48.0;
    const float rows = 18.0;

    float2 gridPos = uv * float2(cols, rows);
    float2 cellIdx = floor(gridPos);
    float2 cellUv  = frac(gridPos);

    // Crisp square micro-LED cell SDF with clean dark hardware gutter
    float2 q = abs(cellUv - 0.5) - float2(0.37, 0.37);
    float cellSdf = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - 0.04;
    float cellMask = smoothstep(0.035, -0.025, cellSdf);
    float dieSpec = 0.84 + 0.16 * smoothstep(0.45, 0.05, length(cellUv - float2(0.42, 0.38)));

    float colU = (cellIdx.x + 0.5) / cols;
    float rowFromBot = (rows - 1.0) - cellIdx.y;
    float rowFrac = (rowFromBot + 0.5) / rows;

    float level = sampleBand(colU);
    float peak  = samplePeak(colU);

    float litRows = clamp(level * rows * 0.96, 0.0, rows);
    float peakRow = clamp(floor(peak * rows * 0.96), 0.0, rows - 1.0);

    float3 col = float3(0.0, 0.0, 0.0);
    float litStrength = 0.0;
    float3 unlitCell = float3(0.016, 0.020, 0.030) * (0.65 + 0.35 * (1.0 - rowFrac));

    if (rowFromBot < litRows) {
        float topSoft = saturate(litRows - rowFromBot);
        float3 ledCol = octaveMatrixColor(rowFrac, colU, preset);
        float crestBoost = 0.78 + 0.52 * saturate(1.0 - (litRows - rowFromBot) / 4.2);
        col = ledCol * (crestBoost * topSoft * dieSpec);
        litStrength = max(litStrength, topSoft);
    }

    if (abs(rowFromBot - peakRow) < 0.45 && peak > 0.05) {
        float3 pkCol = octaveMatrixColor(saturate(rowFrac + 0.12), colU, preset);
        col = max(col, lerp(pkCol, float3(1.20, 1.12, 0.96), 0.45) * 1.18 * dieSpec);
        litStrength = max(litStrength, 0.95);
    }

    // Quantized Square Resonance Frames triggered on beats & keystrokes
    [unroll]
    for (int s = 0; s < 8; ++s) {
        float4 sq = squares[s];
        if (sq.w <= 0.005) continue;
        float2 dCell = abs(cellIdx - sq.xy);
        float cheb = max(dCell.x, dCell.y);
        float ringD = abs(cheb - floor(sq.z));
        if (ringD < 0.55) {
            float3 sqCol = octaveMatrixColor(saturate(1.0 - sq.y / rows), sq.x / cols, preset);
            float3 brightSq = lerp(sqCol, float3(1.25, 1.28, 1.18), 0.55) * (1.35 * sq.w);
            col += brightSq * dieSpec;
            litStrength = max(litStrength, sq.w);
        }
    }

    float bgOp = saturate(opticsParams.w);
    float3 finalCell = lerp(unlitCell * bgOp, col, saturate(litStrength)) * cellMask;
    cellAlpha = saturate(max(bgOp, litStrength * cellMask));
    return finalCell;
}

// =========================================================================
// PASS 1A: Background / Matrix Base Pass
// =========================================================================
float4 BackgroundPS(ScreenVsOut i) : SV_TARGET {
    int mode = (int)round(modeParams.x);
    int preset = (int)round(colPrimary.w);
    float bright = modeParams.z;
    float bgOp = saturate(opticsParams.w);

    if (mode == 1) {
        float cellAlpha = 0.0;
        float3 col = evalPixelMatrixField(i.uv, preset, cellAlpha) * bright;
        return float4(col, cellAlpha);
    }

    // Deep obsidian anodized chassis floor behind the 84 glass keycaps
    float3 plate = float3(0.004, 0.006, 0.012) * bgOp;
    return float4(plate, bgOp);
}

// =========================================================================
// PASS 1B: 84 Instanced Precision Keycap Optical Lenses from layout.json
// =========================================================================
struct KeycapVsOut {
    float4 pos       : SV_POSITION;
    float2 localPx   : TEXCOORD0;
    nointerpolation float4 shape : TEXCOORD1;
    nointerpolation float4 state : TEXCOORD2;
    nointerpolation float2 tilt  : TEXCOORD3;
    float2 screenUv  : TEXCOORD4;
};

KeycapVsOut KeycapVS(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
    static const float2 quad[6] = {
        float2(-1.0, -1.0), float2( 1.0, -1.0), float2(-1.0,  1.0),
        float2(-1.0,  1.0), float2( 1.0, -1.0), float2( 1.0,  1.0)
    };
    KeycapGpu kc = keycaps[instance];
    float2 q = quad[vertex];
    float2 halfPx = kc.rect.zw * 0.5;
    float2 localPx = q * (halfPx + 2.0);
    float2 screenPx = kc.rect.xy + localPx;
    float2 uv = screenPx / display.xy;

    KeycapVsOut o;
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    o.localPx = localPx;
    o.shape = float4(halfPx.x, halfPx.y, modeParams.w, kc.extra.z);
    o.state = float4(kc.state.x, kc.state.y, kc.state.z, kc.extra.y);
    o.tilt  = float2(kc.state.w, kc.extra.x);
    o.screenUv = uv;
    return o;
}

float4 KeycapPS(KeycapVsOut i) : SV_TARGET {
    int mode = (int)round(modeParams.x);
    int lensType = (int)round(modeParams.y);
    int preset = (int)round(colPrimary.w);
    float bright = modeParams.z;
    float dispersion = opticsParams.y;
    float audioRefr = opticsParams.z;
    float bgOp = saturate(opticsParams.w);
    float flowT = display.w;

    float2 halfSize = i.shape.xy;
    float radius = min(i.shape.z, min(halfSize.x, halfSize.y) * 0.48);

    float2 q = abs(i.localPx) - (halfSize - radius);
    float sdf = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
    float capMask = 1.0 - smoothstep(-1.35, 0.25, sdf);
    if (capMask < 0.002) discard;

    float depthPx = max(0.0, -sdf);
    float minHalf = min(halfSize.x, halfSize.y);
    float2 nuv = i.localPx / max(halfSize, 1.0);

    float pressPulse = i.state.x;
    float waveZoom = i.state.y;
    float audioLv = i.state.z;

    if (mode == 1) {
        if (pressPulse < 0.01) discard;
        float rim = exp(-pow((depthPx - 2.2) / 1.8, 2.0));
        float3 rimCol = lerp(octaveMatrixColor(saturate(audioLv), i.shape.w, preset), float3(1.2, 1.25, 1.3), 0.55);
        float3 rgb = rimCol * (rim * pressPulse * 1.15 * bright);
        float a = saturate(max(rgb.r, max(rgb.g, rgb.b)));
        return float4(rgb, a);
    }

    // 3D Optical Glass Lens Surface Normal
    float rLoc = length(nuv);
    float2 domeGrad = nuv;
    float seamHighlight = 0.0;

    if (lensType == 0) {
        // 1.0.2 — ONLY CHANGE: the small bifocal seam ring is gone.  Keep the 1.0.0 per-key
        // lens: strong centre curvature -> soft outer curvature (same 1.65 / 0.65 powers),
        // but the hand-off is a smooth gradient with no circular line and no ring highlight.
        float innerMask = 1.0 - smoothstep(0.30, 0.98, rLoc);
        float zonePower = lerp(0.65, 1.65, innerMask);
        domeGrad = nuv * zonePower;
        seamHighlight = 0.0;
    } else if (lensType == 1) {
        // Spherical Convex Dome (1.0.0 unchanged; it has no seam ring to begin with)
        float domeCurve = 0.75 + 0.95 * saturate(1.0 - rLoc * rLoc * 0.65);
        domeGrad = nuv * domeCurve;
    } else {
        // Fresnel in 1.0.0 drew concentric circles.  1.0.2 keeps a smooth prism dome here so
        // this mode also has no small circles; the per-key lens refraction stays active.
        float domeCurve = 0.70 + 1.00 * saturate(1.0 - rLoc * rLoc * 0.60);
        domeGrad = nuv * domeCurve;
        seamHighlight = 0.0;
    }

    // Thick crystal bevel refraction along keycap walls
    float bevelWidth = clamp(minHalf * 0.28, 9.0, 20.0);
    float bevelT = saturate(1.0 - depthPx / bevelWidth);
    float2 edgeNormal = (rLoc > 1e-3) ? normalize(nuv) : float2(0.0, 0.0);
    float2 glassNormal = domeGrad + edgeNormal * (bevelT * bevelT * 1.95);

    // Stronger physical magnification + audio breathing + keystroke refraction wave
    float totalZoom = 1.0 + waveZoom + audioLv * 0.75 * audioRefr + pressPulse * 1.35;
    float2 baseRefr = -(glassNormal * (0.044 * totalZoom) + i.tilt * 0.055) * float2(1.0, display.x / max(display.y, 1.0) * 0.78);

    // Physical RGB Chromatic Dispersion
    float dispAmt = 0.14 * dispersion * (0.65 + 0.65 * bevelT + 0.35 * waveZoom);
    float2 uvR = i.screenUv + baseRefr * (1.0 + dispAmt);
    float2 uvG = i.screenUv + baseRefr;
    float2 uvB = i.screenUv + baseRefr * (1.0 - dispAmt);

    float3 refracted = float3(0.0, 0.0, 0.0);
    float innerContentAlpha = 1.0;

    if (mode == 0) {
        refracted.r = evalRibbonField(uvR, flowT).r;
        refracted.g = evalRibbonField(uvG, flowT).g;
        refracted.b = evalRibbonField(uvB, flowT).b;
    } else {
        float aR, aG, aB;
        refracted.r = evalPixelMatrixField(uvR, preset, aR).r;
        refracted.g = evalPixelMatrixField(uvG, preset, aG).g;
        refracted.b = evalPixelMatrixField(uvB, preset, aB).b;
        refracted += evalRibbonField(uvG, flowT) * 0.12;
        innerContentAlpha = max(aR, max(aG, aB));
    }

    // Crisp optical glass surface lighting: outer rim, inner bevel caustic, studio specular, Fresnel
    float outerRim = exp(-pow((depthPx - 2.0) / 1.4, 2.0));
    float innerBevel = exp(-pow((depthPx - bevelWidth * 0.68) / 2.2, 2.0)) * 0.22;
    float3 N = normalize(float3(glassNormal.x * 0.55, glassNormal.y * 0.55, 1.0));
    float3 L = normalize(float3(-0.45, -0.68, 0.85));
    float3 H = normalize(L + float3(0.0, 0.0, 1.0));
    float spec = pow(saturate(dot(N, H)), 32.0) * 0.38;
    float fresnel = pow(1.0 - saturate(N.z), 3.2) * 0.52;

    float3 pressGlow = lerp(colAccent.rgb, float3(1.15, 1.18, 1.25), 0.55) * (pressPulse * (0.48 + outerRim * 1.15));

    // Rim takes its color gently from refracted local light so dark keycaps stay dark-framed and lit caps blaze!
    float localLum = saturate(max(refracted.r, max(refracted.g, refracted.b)));
    float3 rimTint = lerp(float3(0.28, 0.38, 0.65), lerp(refracted, float3(0.95, 0.98, 1.15), 0.45), saturate(localLum * 1.4));
    float3 glassCol = refracted
                    + rimTint * (outerRim * (0.28 + 0.45 * localLum + 0.30 * audioLv + 0.25 * waveZoom) + innerBevel + seamHighlight + fresnel * 0.32)
                    + float3(1.05, 1.08, 1.15) * spec * (0.35 + 0.65 * localLum)
                    + pressGlow;

    // Dark recessed physical keycap groove shadow at very perimeter
    float grooveShadow = smoothstep(0.0, 3.8, depthPx);
    glassCol *= (0.22 + 0.78 * grooveShadow);
    glassCol *= bright;

    float lightCov = saturate(max(glassCol.r, max(glassCol.g, glassCol.b)) * 1.15);
    float capAlpha = capMask * saturate(max(bgOp * innerContentAlpha, lightCov));
    return float4(glassCol * capMask, capAlpha);
}

// =========================================================================
// PASS 2 & 3: Restrained High-Threshold Optical Bloom + ACES Filmic Composite
// =========================================================================
float4 BloomDownPS(ScreenVsOut i) : SV_TARGET {
    float2 d = filterParam.xy * 1.2;
    float3 c0 = srcTex.SampleLevel(linearClamp, i.uv + float2(-d.x, -d.y), 0).rgb;
    float3 c1 = srcTex.SampleLevel(linearClamp, i.uv + float2( d.x, -d.y), 0).rgb;
    float3 c2 = srcTex.SampleLevel(linearClamp, i.uv + float2(-d.x,  d.y), 0).rgb;
    float3 c3 = srcTex.SampleLevel(linearClamp, i.uv + float2( d.x,  d.y), 0).rgb;
    float3 c = (c0 + c1 + c2 + c3) * 0.25;

    float lum = max(c.r, max(c.g, c.b));
    float thresh = max(filterParam.z, 0.2);
    float knee = thresh * 0.45;
    float soft = clamp(lum - thresh + knee, 0.0, 2.0 * knee);
    soft = (soft * soft) / max(4.0 * knee, 1e-4);
    float contrib = max(soft, lum - thresh) / max(lum, 1e-4);
    float3 bright = c * saturate(contrib);
    return float4(bright, saturate(max(bright.r, max(bright.g, bright.b))));
}

float4 BloomBlurPS(ScreenVsOut i) : SV_TARGET {
    static const float offsets[5] = { 0.0, 1.38461538, 3.23076923, 5.14285714, 7.05882353 };
    static const float weights[5] = { 0.19648255, 0.29690696, 0.09447039, 0.01038136, 0.00025915 };
    float2 stepUv = filterParam.xy;
    float4 acc = srcTex.SampleLevel(linearClamp, i.uv, 0) * weights[0];
    [unroll]
    for (int k = 1; k < 5; ++k) {
        float2 off = stepUv * offsets[k];
        acc += srcTex.SampleLevel(linearClamp, i.uv + off, 0) * weights[k];
        acc += srcTex.SampleLevel(linearClamp, i.uv - off, 0) * weights[k];
    }
    return acc;
}

float3 ACESFilm(float3 x) {
    float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

float4 CompositePS(ScreenVsOut i) : SV_TARGET {
    float4 scene = srcTex.SampleLevel(linearClamp, i.uv, 0);
    float3 bloom = bloomTex.SampleLevel(linearClamp, i.uv, 0).rgb * filterParam.z;

    float3 hdr = max(scene.rgb, 0.0) + max(bloom, 0.0);
    hdr *= max(filterParam.w, 0.05);

    float3 mapped = ACESFilm(hdr);
    float3 srgb = pow(max(mapped, 0.0), 1.0 / 2.2);

    float lightCov = max(srgb.r, max(srgb.g, srgb.b));
    float outAlpha = saturate(max(scene.a, lightCov));
    if (outAlpha <= 0.002) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    float dither = frac(sin(dot(i.pos.xy, float2(12.9898, 78.233))) * 43758.5453) - 0.5;
    srgb = saturate(srgb + dither / 255.0);
    float3 premul = min(srgb, outAlpha.xxx);
    return float4(premul, outAlpha);
}

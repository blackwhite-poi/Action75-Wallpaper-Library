// LENS PICKUP 1.2 — a 32 x 12 glass-lens pickup array (Action75, ABI 1, SM 5.0)
// Pixel Pickup's listening matrix, fused with Lenticular's glass/lens language:
//   * every tile is a rounded glass lens with bevel, cool rim, specular sheen and a refracted
//     light ribbon passing through it;
//   * WASAPI loopback's 16 bands become a 32-column spectrum behind the lenses, and the 32-point
//     scope is the mint/coral light ribbon crossing them;
//   * key presses send a refraction ripple through the lens array (in addition to the four
//     Pixel Pickup key reactions), moving highlights and bending the ribbons near the key.
// No external textures: all glass, light, caustics and panels are procedural.
cbuffer Frame : register(b0)
{
    float4 g[8];
    float4 aC[4]; float4 aBG[2]; float4 bC[4]; float4 bBG[2];
    float4 pulseA[16]; float4 pulseB[16]; float4 holdA[8]; float4 holdB[8];
    float4 peaksA[4]; float4 fparams;
};
static const int COLS = 96;
static const int ROWS = 36;
static const float OLD_COLS = 32.0;
static const float OLD_ROWS = 12.0;
static const float PI = 3.14159265359;

struct VSOut { float4 pos : SV_Position; };
VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o; float2 v = float2((id << 1) & 2, id & 2);
    o.pos = float4(v * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

float hash21(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}
float vnoise(float2 p)
{
    float2 i = floor(p), f = frac(p), u = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(hash21(i), hash21(i + float2(1, 0)), u.x),
                lerp(hash21(i + float2(0, 1)), hash21(i + float2(1, 1)), u.x), u.y);
}
float sdRoundBox(float2 p, float2 b, float r)
{
    float2 q = abs(p) - b + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

// ------------------------------------------------------------------ colour
float3 ramp(float t, float3 a, float3 b, float3 c, float3 d, float3 e)
{
    t = saturate(t);
    float3 o = lerp(a, b, smoothstep(0.00, 0.28, t));
    o = lerp(o, c, smoothstep(0.28, 0.55, t));
    o = lerp(o, d, smoothstep(0.55, 0.80, t));
    return lerp(o, e, smoothstep(0.80, 1.00, t));
}

float3 palette(float t, int mood)
{
    if (mood == 1) // 暖琥珀 · Amber
        return ramp(t, float3(0.11, 0.045, 0.030), float3(0.43, 0.14, 0.045),
                    float3(0.95, 0.45, 0.10), float3(1.00, 0.75, 0.33), float3(1.00, 0.94, 0.74));
    if (mood == 2) // 莓果夜色 · Berry
        return ramp(t, float3(0.055, 0.030, 0.14), float3(0.26, 0.11, 0.50),
                    float3(0.76, 0.24, 0.61), float3(1.00, 0.57, 0.71), float3(1.00, 0.88, 0.83));
    if (mood == 3) // 橄榄磁带 · Olive
        return ramp(t, float3(0.055, 0.070, 0.032), float3(0.20, 0.30, 0.095),
                    float3(0.53, 0.70, 0.25), float3(0.91, 0.87, 0.41), float3(0.99, 0.97, 0.79));
    // 棱镜蓝 · Prism (default, Lenticular palette: ultramarine -> cobalt -> cyan -> mint)
    return ramp(t, float3(0.040, 0.058, 0.26), float3(0.055, 0.18, 0.70),
                float3(0.085, 0.43, 1.00), float3(0.34, 0.82, 1.00), float3(0.82, 0.99, 0.97));
}

float3 heatColor(float h, int mood) { return palette(saturate(h), mood); }

float3 hotColor(float heat, int mood)
{
    float3 cream = float3(1.00, 0.95, 0.83);
    float3 warm;
    if (mood == 1) warm = float3(1.00, 0.80, 0.50);
    else if (mood == 2) warm = float3(1.00, 0.70, 0.78);
    else if (mood == 3) warm = float3(1.00, 0.88, 0.58);
    else warm = float3(1.00, 0.68, 0.36);
    return lerp(warm, cream, 0.26 + 0.20 * heat);
}

float3 spectrumColor(float heat, int mood, float rise)
{
    float t = 0.28 + rise * 0.64 + heat * 0.22;
    float3 c = palette(t, mood);
    if (mood == 0)
    {
        // keep the pickup clearly greener/cyan than the indigo glass and violet/pink beams
        c = lerp(c, float3(0.24, 0.98, 0.89),
                 0.26 + 0.38 * smoothstep(0.24, 0.90, rise));
    }
    float hk = saturate(heat * 1.05) * smoothstep(0.60, 1.0, t);
    return lerp(c, float3(1.00, 0.72, 0.64), 0.34 * hk);
}

// 1.2.2 — Octave-inspired thermal ramp for the spectrum towers: cool base, lime middle,
// amber/coral hot peak.  The glass/beam/wave palette stays intact around it.
float3 towerColor(int mood, float rise, float heat)
{
    float t = saturate(rise);
    float3 a, b, c, d, e;
    if (mood == 1) { // molten: umber → amber → gold → ivory
        a = float3(0.24, 0.060, 0.018); b = float3(0.66, 0.20, 0.035); c = float3(1.00, 0.52, 0.10);
        d = float3(1.00, 0.82, 0.34); e = float3(1.00, 0.96, 0.80);
    } else if (mood == 2) { // berry: violet → magenta → rose → peach
        a = float3(0.20, 0.05, 0.34); b = float3(0.50, 0.12, 0.52); c = float3(0.88, 0.28, 0.62);
        d = float3(1.00, 0.58, 0.62); e = float3(1.00, 0.90, 0.82);
    } else if (mood == 3) { // olive: deep green → chartreuse → amber → cream
        a = float3(0.06, 0.22, 0.18); b = float3(0.28, 0.46, 0.12); c = float3(0.68, 0.82, 0.28);
        d = float3(0.96, 0.84, 0.36); e = float3(0.99, 0.97, 0.82);
    } else { // prism blue (default): azure → cyan → mint/lime → gold → coral
        a = float3(0.03, 0.26, 0.80); b = float3(0.02, 0.62, 0.94); c = float3(0.24, 0.90, 0.68);
        d = float3(0.84, 0.96, 0.36); e = float3(1.00, 0.46, 0.26);
    }
    // thresholds pulled lower so tall towers actually reach lime / amber / coral (Octave-like)
    float3 o = lerp(a, b, smoothstep(0.00, 0.22, t));
    o = lerp(o, c, smoothstep(0.22, 0.40, t));
    o = lerp(o, d, smoothstep(0.40, 0.57, t));
    o = lerp(o, e, smoothstep(0.57, 0.82, t));
    float hk = saturate(heat * 1.05) * smoothstep(0.55, 1.0, t);
    return lerp(o, float3(1.00, 0.70, 0.56), 0.28 * hk);
}

float3 waveColor(float heat, int mood, float signedDy, float core)
{
    // warm ivory / coral scope ribbon against the cool glass bars — the Lens Array's white-pink
    // ribbon reads instantly as "the trace" while the spectrum stays ultramarine/cyan.
    float3 base = lerp(float3(1.00, 0.86, 0.62), float3(1.00, 0.72, 0.44), 0.35 * heat);
    float3 fringe = signedDy < 0.0 ? float3(1.00, 0.48, 0.32) : float3(1.00, 0.69, 0.40);
    float3 c = lerp(base, fringe, saturate(abs(signedDy) * 0.7) * 0.55);
    return lerp(c, float3(1.00, 0.97, 0.86), core * 0.62);
}

void beamPalette(int mood, float heat, out float3 core, out float3 warm, out float3 cool)
{
    float3 cream = float3(1.00, 0.96, 0.88);
    if (mood == 1) { core = cream; warm = float3(1.00, 0.57, 0.36); cool = float3(1.00, 0.83, 0.42); }
    else if (mood == 2) { core = float3(1.00, 0.92, 0.95); warm = float3(1.00, 0.42, 0.64); cool = float3(0.63, 0.53, 1.00); }
    else if (mood == 3) { core = float3(0.94, 1.00, 0.80); warm = float3(1.00, 0.58, 0.36); cool = float3(0.58, 0.90, 0.48); }
    else { core = float3(0.82, 1.00, 0.96); warm = float3(1.00, 0.42, 0.49); cool = float3(0.42, 0.46, 1.00); }
    warm = lerp(warm, float3(1.00, 0.48, 0.52), 0.35 * heat);
}

// Wide milky caustic ribbons that cross the entire lens array.  They are sampled directly in the
// gaps and at a shifted address inside each lens, so the glass visibly bends them.
float3 beamField(float2 p, float t, int mood, float heat)
{
    float3 c0, w0, k0; beamPalette(mood, heat, c0, w0, k0);
    float x = p.x;
    float c1 = 5.9 - 0.105 * (x - 16.0) + 1.45 * sin(x * 0.245 - t * 0.245 + 0.8)
             + 0.60 * sin(x * 0.57 + t * 0.16 + 2.4);
    float w1 = 0.93 + 0.22 * sin(x * 0.19 - t * 0.18 + 1.3);
    float d1 = (p.y - c1) / w1;
    float m1 = exp(-d1 * d1);
    float u1 = exp(-pow((p.y - c1 - 0.86 * w1) / (1.05 * w1), 2.0));
    float l1 = exp(-pow((p.y - c1 + 0.86 * w1) / (1.05 * w1), 2.0));
    float3 col = c0 * m1 * 0.18 + w0 * u1 * 1.22 + k0 * l1 * 1.05;

    float c2 = 2.8 + 0.12 * (x - 16.0) + 0.72 * sin(x * 0.31 - t * 0.21 + 2.2)
             + 0.22 * sin(x * 0.81 + t * 0.29);
    float w2 = 0.42 + 0.10 * sin(x * 0.27 + t * 0.19 + 0.4);
    float d2 = (p.y - c2) / w2;
    col += w0 * exp(-d2 * d2) * 1.30 + c0 * exp(-pow((p.y - c2 + 0.29 * w2) / (0.80 * w2), 2.0)) * 0.18;

    float c3 = 9.4 - 0.12 * (x - 16.0) - 0.56 * sin(x * 0.27 + t * 0.22 + 4.4);
    float w3 = 0.34 + 0.08 * sin(x * 0.24 - t * 0.17 + 2.8);
    float d3 = (p.y - c3) / w3;
    col += k0 * exp(-d3 * d3) * 1.15 + c0 * exp(-pow(d3 * 1.7, 2.0)) * 0.14;

    col *= 0.74 + 0.26 * sin(x * 0.20 + t * 0.27 + 0.5);
    return col;
}

// The plugin repurposes the unused generic colour arrays for real audio:
// aC[0..3] = 16 smoothed FFT bands; aBG + bC + bBG = 32 oscilloscope samples.
float getBand(int k)
{
    return aC[k >> 2][k & 3];
}
float getWave(int k)
{
    if (k < 0) k = 0;
    if (k > 31) k = 31;
    if (k < 8) return aBG[k >> 2][k & 3];
    if (k < 24) return bC[(k - 8) >> 2][(k - 8) & 3];
    return bBG[(k - 24) >> 2][(k - 24) & 3];
}
float getPeak(int k) { return peaksA[clamp(k, 0, 15) >> 2][clamp(k, 0, 15) & 3]; }

// Smooth Catmull-Rom sampling across the 16 bands: one continuous skyline, never 16 hard blocks.
float bandSmooth(float u)
{
    u = clamp(u, 0.0, 15.0);
    int i = (int)floor(u); float f = u - float(i);
    float p0 = getBand(clamp(i - 1, 0, 15)), p1 = getBand(clamp(i, 0, 15));
    float p2 = getBand(clamp(i + 1, 0, 15)), p3 = getBand(clamp(i + 2, 0, 15));
    float v = 0.5 * ((2.0 * p1) + (-p0 + p2) * f + (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * f * f
                     + (-p0 + 3.0 * p1 - 3.0 * p2 + p3) * f * f * f);
    return saturate(v);
}
float peakSmooth(float u)
{
    u = clamp(u, 0.0, 15.0);
    int i = (int)floor(u); float f = u - float(i);
    float p0 = getPeak(clamp(i - 1, 0, 15)), p1 = getPeak(clamp(i, 0, 15));
    float p2 = getPeak(clamp(i + 1, 0, 15)), p3 = getPeak(clamp(i + 2, 0, 15));
    float v = 0.5 * ((2.0 * p1) + (-p0 + p2) * f + (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * f * f
                     + (-p0 + 3.0 * p1 - 3.0 * p2 + p3) * f * f * f);
    return saturate(v);
}

float4 PSMain(VSOut input) : SV_Target
{
    float2 res = g[0].xy; float time = g[0].z, aspect = g[0].w;
    float2 uv = input.pos.xy / res;
    float t = time * g[2].y;
    int mood = (int)(g[1].x + 0.5);
    int style = (int)(g[1].y + 0.5);
    float burstEnabled = g[1].z;
    float fieldEnabled = g[1].w;
    float sceneBright = max(g[2].x, 0.0), fieldBright = max(g[2].z, 0.0), burstBright = max(g[2].w, 0.0);
    float reach = g[3].x, speed = max(g[3].y, 0.05), charge = saturate(g[3].z), over = saturate(g[3].w);
    float overS = over * over * (3.0 - 2.0 * over);
    float holdEnabled = g[4].x, chargeTime = g[4].y, holdPower = g[4].z, holdBright = g[4].w;
    float fieldResp = g[5].x, overdrivePower = g[5].y;
    float lensPolish = saturate(g[5].w), lensChroma = saturate(g[6].w);
    float lensRipple = saturate(g[7].x), lensBeam = saturate(g[7].y);
    float peakEnabled = fparams.x > 0.5 ? 1.0 : 0.0;
    float peakBright = max(fparams.y, 0.0);
    float heat = saturate(g[6].y / 1.15);
    float heatMix = g[6].z > 0.5 ? heat : 0.0;
    float audioLevel = saturate(g[7].z);
    float audioVis = saturate(audioLevel * 2.6);

    float3 accent = palette(0.42 + 0.32 * heatMix, mood);
    float3 hot = hotColor(heatMix, mood);
    float3 coolRim = lerp(palette(0.66 + 0.08 * heatMix, mood), float3(0.55, 0.92, 1.00), 0.22);
    float3 warmRim = lerp(float3(1.00, 0.53, 0.54), palette(0.70 + 0.05 * heatMix, mood), 0.22);

    // ------------------------------------------------------------------ grid + lens SDF
    // 1.2.1 micro-lens array: 96 x 36 cells (20 x 20 hardware px, 16 px lens, 4 px seam).
    // Every coordinate is normalised to one cell, so the optical shading stays identical in
    // proportion while resolution triples.  g3 / oldCell convert to the 32 x 12 design-space
    // used by the caustic ribbons and the key-refraction ripple (physical sizes stay the same).
    float2 gp = uv * float2(float(COLS), float(ROWS));
    int cc = (int)clamp(floor(gp.x), 0.0, float(COLS - 1));
    int rr = (int)clamp(floor(gp.y), 0.0, float(ROWS - 1));
    float2 f = frac(gp) - 0.5;
    float2 q = f;                                // cell-normalised, -0.5..0.5
    float sd = sdRoundBox(q, float2(0.40, 0.40), 0.18);
    float lensMask = 1.0 - smoothstep(-0.05, 0.05, sd);
    float dep = max(-sd, 0.0);
    float rise = 1.0 - float(rr) / float(ROWS - 1);
    float2 g3 = uv * float2(OLD_COLS, OLD_ROWS);
    float2 oldCell = (float2(cc, rr) + 0.5) * float2(OLD_COLS / float(COLS), OLD_ROWS / float(ROWS));
    float rowScale = float(ROWS) / OLD_ROWS;

    // ------------------------------------------------------------------ audio: scope first
    float3 Eaudio = float3(0.0, 0.0, 0.0);
    float waveAmt = 0.0;
    if (fieldEnabled > 0.5)
    {
        float xold = oldCell.x;
        float ampIdle = (0.96 + 0.60 * heatMix) * fieldResp;
        float wvIdle = 5.7 + sin(xold * 0.29 + t * 0.84) * ampIdle
                     + sin(xold * 0.55 - t * 0.48 + 1.1) * (0.40 + 0.26 * fieldResp)
                     + (vnoise(float2(xold * 0.55, t * 1.9)) - 0.5) * 0.44 * fieldResp;
        // 32 scope samples, smoothly interpolated across the 96 micro-lens columns
        float u = (float(cc) + 0.5) / float(COLS) * OLD_COLS - 0.5;
        int u0 = (int)floor(u);
        float uf = u - floor(u);
        float sAmp = lerp(getWave(clamp(u0, 0, 31)), getWave(clamp(u0 + 1, 0, 31)), uf);
        float wvAudio = 5.7 + sAmp * (1.78 + 1.18 * fieldResp)
                      + sin(xold * 0.29 + t * 0.84) * (0.18 + 0.22 * heatMix);
        float wv = lerp(wvIdle, wvAudio, audioVis) * rowScale;
        float d = (float(rr) + 0.5 - wv) / rowScale;   // design-space rows for the soft halo
        int wr = (int)clamp(floor(wv), 0.0, float(ROWS - 1));
        float core = rr == wr ? 1.0 : 0.0;
        float halo = exp(-d * d * 2.20) * 0.16;
        float e = (core + halo) * fieldBright * (0.42 + 0.10 * heatMix) * (1.0 + 0.82 * audioVis);
        float3 wc = waveColor(heatMix, mood, d, core);
        Eaudio += wc * e;
        waveAmt = e;
    }

    // ------------------------------------------------------------------ audio: 16 bands -> 96 continuous columns
    // 1.2.3 — no towers, no vertical seams: 16 FFT bands are Catmull-Rom interpolated across all 96
    // lenses into one flowing thermal skyline.  The height ramp (cold cyan -> mint -> lime -> coral),
    // the floating peak-hold lamps and the key square ring are kept from 1.2.2.
    float3 Ekey = float3(0.0, 0.0, 0.0);
    float3 Ehold = float3(0.0, 0.0, 0.0);
    if (audioVis > 0.002)
    {
        float u = ((float(cc) + 0.5) / float(COLS)) * 16.0 - 0.5;
        float band = bandSmooth(u);
        float baseRows = 1.0 + 1.5 * audioVis;
        float ah = baseRows + pow(band, 0.74) * 8.25 * rowScale
                 + 0.055 * rowScale * sin((float(cc) + 0.5) * 0.55 + time * 1.35);
        float ak = float(ROWS - 1 - rr);
        float3 audioE = float3(0.0, 0.0, 0.0);
        if (ak < ah)
        {
            float up = saturate(ak / max(ah, 1.0));
            float3 tc = towerColor(mood, rise, heatMix);
            float ae = (0.30 + 0.54 * audioVis) * (0.55 + 0.45 * up);
            audioE += tc * ae * (1.0 + 0.25 * audioVis);
            if (ak > ah - 1.20 * rowScale)
                audioE += towerColor(mood, 0.87, heatMix) * 0.22 * audioVis;
        }
        // the oscilloscope ribbon still cuts a clean channel through the bars
        audioE *= 1.0 - 0.60 * saturate(waveAmt * 1.8);
        Eaudio += audioE;

        // peak-hold lamps: a dotted skyline hovering above the flowing towers (one lens per column)
        if (peakEnabled > 0.5)
        {
            float pv = peakSmooth(u);
            float pkH = baseRows + pow(pv, 0.74) * 8.25 * rowScale;
            if (pkH > ah + 0.85)
            {
                int pr = clamp(ROWS - 1 - int(round(pkH)), 0, ROWS - 1);
                if (rr == pr)
                {
                    float3 pc = lerp(towerColor(mood, 0.98, heatMix), float3(1.0, 0.96, 0.84), 0.10);
                    float dotm = 0.78 + 0.22 * cos((float(cc) + 0.5) * 0.92);
                    Eaudio += pc * (peakBright * 1.55 * dotm) * (0.75 + 0.25 * saturate(pv));
                }
            }
        }
    }

    // ------------------------------------------------------------------ keys: lens refraction ripple + spark
    // Fused interaction: a key press does not stamp a separate VFX on top of the audio.  It taps a
    // lens, sending a refraction wave through the glass array: a coral-white spark, a travelling
    // ring that bends the ribbons and slides highlights across neighbouring lenses, and a warm
    // thin light along the ring itself.  (Lenticular's key-refraction language, wearing Pixel
    // Pickup's keyboard-heat colours.)
    float ripple = 0.0;
    float keyAmt = burstEnabled > 0.5 ? 1.0 : 0.0;
    float3 keyCol = lerp(float3(1.00, 0.60, 0.32), hot, 0.42);
    float3 keyWhite = float3(1.00, 0.95, 0.84);
    [loop] for (int i = 0; i < 16; ++i)
    {
        float4 A = pulseA[i];
        if (A.w <= 0.0) continue;
        float age = A.z;
        if (age < 0.0) continue;
        float2 kc = float2((A.x / aspect + 0.5) * OLD_COLS, (A.y + 0.5) * OLD_ROWS);
        float2 dc = oldCell - kc;
        float dx = dc.x;
        float dy = dc.y;
        float dist = length(float2(dx, dy * 1.08));

        float spread = 0.72 + 0.38 * reach;
        float wf = 0.30 + age * speed * 8.8 * spread;
        float rwidth = 1.12 + 0.34 * (1.0 - saturate((reach - 0.45) / 1.35));
        float ringArg = (dist - wf) / rwidth;
        float ring = exp(-ringArg * ringArg) * exp(-age * 1.28) * A.w;
        ripple += ring;

        // one coral-white spark at the pressed lens, plus its immediate neighbours
        float spark = exp(-age * 4.8) * A.w;
        Ekey += keyCol * spark * exp(-dist * dist * 2.10) * 1.22;
        Ekey += keyWhite * spark * exp(-dist * dist * 7.5) * 0.85;
        Ekey += keyCol * exp(-age * 1.9) * exp(-dist * dist * 2.4) * 0.18 * A.w;

        // Octave-inspired hollow square ring around the pressed key (expands a little, fades)
        float2 newCell = float2(float(cc), float(rr)) + 0.5;
        float2 keyN = float2((A.x / aspect + 0.5) * float(COLS), (A.y + 0.5) * float(ROWS));
        float2 nd = abs(newCell - keyN);
        float cheb = max(nd.x, nd.y);
        float rrRing = 3.0 + 1.2 * saturate(age * 1.2);
        float rls = (cheb - rrRing) / 0.58;
        float sq = exp(-rls * rls) * exp(-age * 2.5) * A.w;
        float3 ringCol = lerp(float3(0.66, 1.00, 0.86), hot, 0.12);
        Ekey += ringCol * sq * 1.35;
    }
    float crowd = 1.0 / (1.0 + 1.50 * charge);
    ripple = min(ripple, 2.0) * lensRipple * (1.0 - 0.50 * charge);
    Ekey *= keyAmt * crowd;
    Ekey += keyCol * ripple * 0.18 * keyAmt;

    // Overheat: an overload wave blooms through the glass; ribbons turn warm and rims flare.
    float overW = overS * (0.55 + 0.45 * overdrivePower) * crowd;
    float overSweep = exp(-pow((g3.x - (4.0 + 30.0 * frac(t * 0.17 + 0.13))) / 3.2, 2.0));
    ripple = min(ripple + overW * 0.24 * (0.55 + 0.45 * overSweep), 1.9);
    Ekey += hot * overW * (0.06 + 0.14 * overSweep);

    // ------------------------------------------------------------------ hold: fill the pressed column
    if (holdEnabled > 0.5)
    {
        [loop] for (int h = 0; h < 8; ++h)
        {
            float4 HA = holdA[h];
            if (HA.w <= 0.0) continue;
            float hx = (HA.x / aspect + 0.5) * float(COLS);
            float hy = (HA.y + 0.5) * float(ROWS);
            int hC = (int)clamp(floor(hx), 0.0, float(COLS - 1));
            int hR = (int)clamp(floor(hy), 0.0, float(ROWS - 1));
            float g = saturate(HA.z / max(chargeTime, 0.05));
            g = g * g * (3.0 - 2.0 * g);
            int colFill = (int)floor(g * float(ROWS - hR));
            if (cc == hC && rr >= hR)
            {
                if (rr - hR < colFill)
                {
                    float e = (0.40 + 0.40 * holdPower) * (0.60 + 0.40 * float(rr - hR) / max(float(ROWS - 1 - hR), 1.0));
                    Ehold += lerp(accent, hot, 0.62) * e * 0.96;
                }
                else if (rr - hR == colFill && (frac(HA.z * 3.0) < 0.55 || g >= 0.999))
                {
                    Ehold += hot * 0.48;
                }
            }
            if ((cc == hC - 1 || cc == hC + 1) && rr >= hR && rr - hR < colFill / 2)
                Ehold += accent * 0.14;
        }
    }

    // a key clears a local pocket in the audio field so its spark/ring never disappears into a bar
    Eaudio *= 1.0 - 0.62 * saturate(ripple * 1.35);
    float beamAmt = lensBeam * (0.28 + 0.20 * audioVis + 0.05 * heatMix + 0.10 * overS)
                  * (1.0 - 0.24 * saturate(ripple));
    float3 E = Eaudio + Ekey * burstBright + Ehold * holdBright;
    float emitLum = max(E.r, max(E.g, E.b));

    // ------------------------------------------------------------------ glass optical constants for this lens
    float2 n = q / 0.40;                          // -1..1 inside lens
    float rn2 = dot(n, n);
    float hgt = sqrt(max(0.0, 1.0 - 0.64 * rn2));
    float rim = exp(-pow(dep / 0.072, 1.45));
    float rimInner = exp(-pow((dep - 0.125) / 0.032, 2.0));
    float diag = dot(n, float2(0.62, 0.78)) + (hash21(float2(float(cc) * 13.7, float(rr) * 7.3)) - 0.5) * 0.22;
    // ripple nudges the highlight arcs around the glass
    float sheen = exp(-pow((diag + 0.40 - 0.24 * ripple) / 0.30, 2.0));
    float sheenSharp = exp(-pow((diag + 0.35 - 0.30 * ripple) / 0.075, 2.0));
    float3 n3 = normalize(float3(n.x, n.y, 0.60 + 0.40 * hgt));
    float spec = pow(saturate(dot(n3, normalize(float3(-0.48, -0.62, 0.62)))), 22.0);
    float rw = saturate(n.x * 0.55 + n.y * 0.80);

    // beams: sampled plainly in the gap, at a bent address inside the glass
    float3 beamGap = beamField(g3, t, mood, heatMix);
    float2 bent = n * 0.70 + float2(0.16 * ripple, 0.85 * ripple);
    float3 beamLens = beamField(g3 + bent, t, mood, heatMix);

    // ------------------------------------------------------------------ background: bezel, dark glass gaps, ribbons
    float3 gapBase = lerp(float3(0.014, 0.022, 0.085), palette(0.08, mood) * 0.32, 0.55) * sceneBright;
    float3 gapCol = gapBase + beamGap * beamAmt * 0.62;
    // light spilling out of this lens into the surrounding bezel
    gapCol += E * (0.10 + 0.22 * rim) * exp(-max(sd, 0.0) * 8.0);
    gapCol += float3(0.20, 0.44, 1.00) * ripple * 0.14 * exp(-max(sd, 0.0) * 9.0);

    // ------------------------------------------------------------------ unlit glass body
    float3 deepGlass = palette(0.06, mood) * 0.60;
    float3 blueGlass = palette(0.32 + 0.08 * heatMix, mood) * 0.78;
    float3 baseGlass = lerp(deepGlass, blueGlass, saturate(0.18 + 0.42 * sheen + 0.26 * hgt));
    baseGlass *= (0.55 + 0.50 * hgt);
    baseGlass *= 1.0 + 0.03 * (hash21(float2(float(cc) * 17.0, float(rr) * 31.0)) - 0.5);
    // lens body refracts the ribbons: brighter than the gap, stretched toward the centre
    baseGlass += beamLens * beamAmt * (0.72 + 0.30 * sheen);
    baseGlass += beamLens * rim * beamAmt * 0.80;
    // glass highlights
    baseGlass += float3(0.45, 0.72, 1.00) * sheen * 0.08 * lensPolish;
    baseGlass += float3(0.82, 0.94, 1.00) * (sheenSharp * 0.12 + spec * 0.12) * lensPolish;
    baseGlass += coolRim * rim * (0.14 + 0.10 * lensPolish) * (0.70 + 0.30 * hgt);
    // chromatic rim: cyan on the upper-left, coral on the lower-right
    baseGlass += coolRim * rim * (1.0 - rw) * 0.20 * lensChroma;
    baseGlass += warmRim * rim * rw * 0.24 * lensChroma;
    // ripple ring sliding over the glass
    baseGlass += ripple * (rim * 0.32 + sheen * 0.10) * lerp(coolRim, warmRim, saturate(rw));
    baseGlass *= (sceneBright * 0.92 + 0.08) * 0.62; // dark passive glass: the pickup light must read clear of it

    // ------------------------------------------------------------------ lit lens: light inside the glass
    float litProfile = 0.62 + 0.46 * hgt + 0.25 * sheen;
    float3 lit = E * litProfile;
    lit += E * rim * 0.65;
    lit += E * rimInner * 0.22;
    // hot core & specular bloom: the lens catches a white-hot highlight on its upper-left shoulder
    lit += float3(1.00, 0.95, 0.86) * emitLum * (0.04 + 0.12 * sheenSharp + 0.12 * spec) * (0.40 + 0.60 * hgt);
    // prismatic edge of lit lenses
    lit += coolRim * (1.0 - rw) * rim * emitLum * 0.38 * lensChroma;
    lit += warmRim * rw * rim * emitLum * 0.44 * lensChroma;
    // ripple adds a cool caustic flash on the rim
    lit += ripple * rim * (coolRim * 0.30 + float3(1.0, 0.62, 0.55) * 0.16);

    // when a lens is lit, its own light takes over from the cool passive glass body
    float3 lensCol = baseGlass * (1.0 - 0.86 * saturate(emitLum * 1.8)) + lit;
    float3 col = lerp(gapCol, lensCol, lensMask);

    // ------------------------------------------------------------------ finishing
    // soft vignette, allowing the ultramarine field to stay luminous in the middle
    float2 vc = uv - 0.5;
    col *= 1.0 - 0.30 * saturate(dot(vc, vc) * 2.0);
    // gentle highlight shoulder (keeps saturated blues, rolls off hot whites)
    col = max(col, 0.0);
    col = col / (1.0 + max(col - 0.82, 0.0) * 0.62);
    col = saturate(col);
    // 1-LSB dithering for the soft glass gradients (no banding on the large lenses)
    float dn = hash21(input.pos.xy + float2(time * 13.0, time * 7.0));
    col += (dn - 0.5) / 255.0;
    return float4(saturate(col), 1.0);
}

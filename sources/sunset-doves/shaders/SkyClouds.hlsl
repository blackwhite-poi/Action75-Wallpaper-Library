#include "Common.hlsli"

Texture2D<float4> foreTex        : register(t0);
Texture2D<float4> cloudHeroTex   : register(t2); // 1260x636 premul RGBA8 towering Makoto Shinkai cumulus
Texture2D<float4> cloudCompTex   : register(t3); // 1200x424 premul RGBA8 windswept companion cumulus
Texture2D<float4> cloudForeTex   : register(t4); // 1200x262 premul RGBA8 3-puff foreground cloud strip

struct ScreenOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

ScreenOut VS_Screen(uint id : SV_VertexID) {
    float2 uv = float2((id << 1) & 2, id & 2);
    ScreenOut o;
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    o.uv = uv;
    return o;
}

float wrapPeriod(float x, float period) {
    return x - period * floor(x / period);
}

// Premultiplied "src over dst" composite
float4 premulOver(float4 src, float4 dst) {
    return float4(src.rgb + dst.rgb * (1.0 - src.a), saturate(src.a + dst.a * (1.0 - src.a)));
}

// Sample a single painted cloud sprite placed at drifting periodic coordinates in aspect space
// Adds gentle breathing wind-billow deformation so painted clouds float organically in the evening breeze!
float4 sampleCloudInstance(
    Texture2D<float4> tex,
    float2 screenAspectP,
    float centerX, float centerY,
    float widthAspect, float heightAspect,
    float period,
    float2 subUvMin, float2 subUvMax,
    float breatheSeed,
    bool flipX)
{
    float wx = wrapPeriod(centerX, period);
    float dx = screenAspectP.x - wx;
    if (dx > period * 0.5) dx -= period;
    if (dx < -period * 0.5) dx += period;

    // Gentle buoyant vertical float + subtle billowing breeze sway
    float bobY = sin(screenParams.w * 0.24 + breatheSeed) * 0.012;
    float dy = screenAspectP.y - (centerY + bobY);

    float2 local = float2(dx / widthAspect + 0.5, dy / heightAspect + 0.5);
    if (local.x <= 0.002 || local.x >= 0.998 || local.y <= 0.002 || local.y >= 0.998) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    // Subtle organic cloud billowing micro-drift (keeps painted brushwork crisp while feeling alive!)
    float t = screenParams.w * 0.42 + breatheSeed;
    float2 sway = float2(
        sin(local.y * 5.2 + t) * 0.0045,
        cos(local.x * 4.5 - t * 0.85) * 0.0035
    ) * sin(local.x * PI) * sin(local.y * PI);

    float2 sampleLocal = saturate(local + sway);
    if (flipX) sampleLocal.x = 1.0 - sampleLocal.x;
    float2 texUv = lerp(subUvMin, subUvMax, sampleLocal);

    // Soft feather on sub-rect edges when slicing the 3-puff foreground sheet
    float subMask = smoothstep(0.0, 0.03, local.x) * smoothstep(1.0, 0.97, local.x) *
                    smoothstep(0.0, 0.03, local.y) * smoothstep(1.0, 0.97, local.y);
    return tex.SampleLevel(sampClamp, texUv, 0) * subMask;
}

// Harmonize the painted oil-gouache clouds smoothly with the user's selected sky palette & warmth
float4 gradePaintedCloud(float4 premul, int preset, float warmth, float hazeMix, float3 hazeColor) {
    if (premul.a <= 0.0005) return float4(0.0, 0.0, 0.0, 0.0);
    float3 c = premul.rgb / max(premul.a, 1e-4);

    if (preset == 1) {
        // Golden Apricot: deeper honey-amber glow
        c = c * float3(1.06, 0.96, 0.84) + float3(0.03, 0.01, 0.0) * smoothstep(0.4, 0.9, c.r);
    } else if (preset == 2) {
        // Rose Twilight: dreamy magenta-sakura dusk
        c = c * float3(1.04, 0.89, 1.02) + float3(0.04, -0.01, 0.04) * (1.0 - c.g * 0.5);
    } else if (preset == 3) {
        // Clear Azure: crisp sun-bleached daytime white crowns + fresh cerulean shadows
        float lum = dot(c, float3(0.299, 0.587, 0.114));
        float warmMask = saturate((c.r - c.b) * 1.4);
        c = lerp(c * float3(0.95, 1.04, 1.12), lerp(lum.xxx * float3(1.03, 1.02, 1.00), c, 0.35), warmMask);
    }

    // Subtle sunset warmth slider adjustment (warms sunlit gold/coral while keeping blue shadows clean)
    float litMask = saturate((c.r - c.b) * 1.1 + 0.25);
    float3 warmScale = lerp(float3(0.90, 0.96, 1.07), float3(1.10, 0.98, 0.85), saturate((warmth - 0.4) / 1.2));
    c = lerp(c, c * warmScale, litMask);

    // Optional atmospheric depth mist for distant drifting cloud banks
    if (hazeMix > 0.001) {
        c = lerp(c, hazeColor, hazeMix);
    }

    // Subtle painterly gouache brushwork enhancement when slider > 1
    float grain = cloudStyle.y;
    if (grain > 0.001) {
        c = max(0.0, c);
    }

    c = saturate(c);
    return float4(c * premul.a, premul.a);
}

// Pass 1: Distant Atmospheric Clouds + Hero Towering Anime Oil-Gouache Cumulus Banks (endless parallax drift!)
float4 PS_SkyAndFarClouds(ScreenOut i) : SV_TARGET {
    float cOpacity = cloudParams.w;
    if (cOpacity <= 0.0001) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    float aspect = screenParams.z;
    float phase = cloudParams.x;
    float cScale = max(0.55, cloudParams.y);
    float cBright = cloudParams.z;
    float iridAmt = cloudStyle.x;
    int preset = (int)round(cloudStyle.w);
    float warmth = skyParams.z + skyColor.z * 0.12;

    float3 skyZ, skyM, skyH, cGold, cCoral, cLav, cBlue, cDeep;
    getSkyAndCloudPalette(preset, skyZ, skyM, skyH, cGold, cCoral, cLav, cBlue, cDeep);

    float2 p = float2(i.uv.x * aspect, i.uv.y);
    float4 accum = float4(0.0, 0.0, 0.0, 0.0);

    // -------------------------------------------------------------------------
    // Layer 0 (Far Parallax, slow majestic 0.018 drift): Soft dusty twilight clouds deep in the sky
    // -------------------------------------------------------------------------
    float farPeriod = 3.8 * cScale;
    float farDrift = phase * 0.018;
    float3 farHaze = lerp(skyM, skyH, 0.42);

    float4 far1 = sampleCloudInstance(
        cloudCompTex, p,
        0.52 * cScale + farDrift, 0.62,
        1.65 * cScale, 0.60 * cScale,
        farPeriod, float2(0.0, 0.0), float2(1.0, 1.0), 1.1, false);
    far1 = gradePaintedCloud(far1, preset, warmth, 0.44, farHaze) * 0.72;
    accum = premulOver(far1, accum);

    float4 far2 = sampleCloudInstance(
        cloudForeTex, p,
        2.38 * cScale + farDrift, 0.56,
        0.95 * cScale, 0.52 * cScale,
        farPeriod, float2(0.0, 0.0), float2(0.30, 1.0), 3.7, false);
    far2 = gradePaintedCloud(far2, preset, warmth, 0.48, farHaze) * 0.66;
    accum = premulOver(far2, accum);

    // -------------------------------------------------------------------------
    // Layer 1 (Hero Parallax, stately 0.036 drift): Towering Makoto Shinkai Sunset Cumulus Cathedral + Companion Bank!
    // -------------------------------------------------------------------------
    float heroPeriod = 4.2 * cScale;
    float heroDrift = phase * 0.036;

    // Companion sweeping sunset cloud bank trailing behind the hero tower
    float4 comp = sampleCloudInstance(
        cloudCompTex, p,
        3.22 * cScale + heroDrift, 0.68,
        1.78 * cScale, 0.64 * cScale,
        heroPeriod, float2(0.0, 0.0), float2(1.0, 1.0), 2.4, false);
    comp = gradePaintedCloud(comp, preset, warmth, 0.10, farHaze);
    accum = premulOver(comp, accum);

    // Hero towering cumulus formation (centered majestically in frame at t=0, gliding slowly rightward!)
    float heroCenterX = 1.38 * cScale + heroDrift;
    float heroCenterY = 0.57;
    float heroW = 1.92 * cScale;
    float heroH = 0.96 * cScale;
    float4 hero = sampleCloudInstance(
        cloudHeroTex, p,
        heroCenterX, heroCenterY,
        heroW, heroH,
        heroPeriod, float2(0.0, 0.0), float2(1.0, 1.0), 0.5, false);
    hero = gradePaintedCloud(hero, preset, warmth, 0.0, farHaze);
    accum = premulOver(hero, accum);

    // Subtle magical cloud-edge pastel rainbow halo (彩云) nestled gently on the hero cumulus shoulder (like the reference!)
    if (iridAmt > 0.001) {
        float wx = wrapPeriod(heroCenterX + 0.20 * heroW, heroPeriod);
        float dx = p.x - wx;
        if (dx > heroPeriod * 0.5) dx -= heroPeriod;
        if (dx < -heroPeriod * 0.5) dx += heroPeriod;
        float2 rp = float2(dx, p.y - (heroCenterY - 0.16 * heroH));
        float rDist = length(rp);
        float arcBand = exp(-sq((rDist - 0.16 * cScale) / (0.042 * cScale)));
        float upperRight = smoothstep(-0.04, 0.10, -rp.y) * smoothstep(-0.14, 0.14, rp.x);
        float edgeGlow = arcBand * upperRight * iridAmt * 0.52;
        if (edgeGlow > 0.001) {
            float3 rb = spectrumRainbow((rDist / max(0.2, cScale)) * 5.8 - 0.55);
            float3 glowCol = lerp(cGold, rb, 0.85) * edgeGlow;
            accum.rgb += glowCol * (1.0 - accum.a * 0.35);
            accum.a = saturate(accum.a + edgeGlow * 0.55 * (1.0 - accum.a));
        }
    }

    accum.rgb *= cBright * cOpacity;
    accum.a *= cOpacity;
    return accum;
}

// Pass 3: Foreground Drifting Lower Painted Sunset Puffs (drifts at 0.062 in FRONT of distant doves, BEHIND near doves!)
float4 PS_ForeClouds(ScreenOut i) : SV_TARGET {
    float cOpacity = cloudParams.w;
    if (cOpacity <= 0.0001) discard;

    float aspect = screenParams.z;
    float phase = cloudParams.x;
    float cScale = max(0.55, cloudParams.y);
    float cBright = cloudParams.z;
    int preset = (int)round(cloudStyle.w);
    float warmth = skyParams.z + skyColor.z * 0.12;

    float3 skyZ, skyM, skyH, cGold, cCoral, cLav, cBlue, cDeep;
    getSkyAndCloudPalette(preset, skyZ, skyM, skyH, cGold, cCoral, cLav, cBlue, cDeep);

    float2 p = float2(i.uv.x * aspect, i.uv.y);
    float forePeriod = 4.6 * cScale;
    float foreDrift = phase * 0.062;
    float4 foreAccum = float4(0.0, 0.0, 0.0, 0.0);

    // Lower-left drifting foreground sunset puff (slice 1 of cloud_fore.png)
    float4 p1 = sampleCloudInstance(
        cloudForeTex, p,
        0.38 * cScale + foreDrift, 0.92,
        0.78 * cScale, 0.44 * cScale,
        forePeriod, float2(0.0, 0.0), float2(0.305, 1.0), 4.2, false);
    p1 = gradePaintedCloud(p1, preset, warmth, 0.0, skyH);
    foreAccum = premulOver(p1, foreAccum);

    // Lower-right drifting foreground sunset puff (slice 3 of cloud_fore.png)
    float4 p2 = sampleCloudInstance(
        cloudForeTex, p,
        2.56 * cScale + foreDrift, 0.94,
        0.82 * cScale, 0.44 * cScale,
        forePeriod, float2(0.695, 0.0), float2(1.0, 1.0), 6.8, false);
    p2 = gradePaintedCloud(p2, preset, warmth, 0.0, skyH);
    foreAccum = premulOver(p2, foreAccum);

    if (foreAccum.a <= 0.001) discard;
    foreAccum.rgb *= cBright * cOpacity * 0.92;
    foreAccum.a *= cOpacity * 0.92;
    return foreAccum;
}

// Evaluate serene anime sunset blue sky with warm horizon airglow and naturally jittered dusk stars!
float3 evalSunsetSky(float2 uv) {
    int preset = (int)round(cloudStyle.w);
    float warmth = skyParams.z + skyColor.z * 0.10;
    float starAmt = skyParams.w;

    float3 skyZ, skyM, skyH, cGold, cCoral, cLav, cBlue, cDeep;
    getSkyAndCloudPalette(preset, skyZ, skyM, skyH, cGold, cCoral, cLav, cBlue, cDeep);

    // Lush vertical anime twilight sky gradient (serene slate-cerulean top -> warm dusty lavender -> apricot-rose horizon)
    float t1 = smoothstep(0.0, 0.56, uv.y);
    float t2 = smoothstep(0.45, 1.02, uv.y);
    float3 sky = lerp(skyZ, skyM, t1);
    sky = lerp(sky, skyH, pow(max(t2, 1e-5), 1.18));

    // Soft sunset golden-peach atmospheric airglow from left-horizon
    float aspect = screenParams.z;
    float2 pAspect = float2(uv.x * aspect, uv.y);
    float2 sunAnchor = float2(0.22 * aspect, 0.78);
    float sunGlow = exp(-dot(pAspect - sunAnchor, pAspect - sunAnchor) * 0.44);
    sky += lerp(cCoral, cGold, 0.52) * sunGlow * (0.24 * warmth);

    // Naturally jittered subtle evening star specks in upper blue twilight sky (ZERO regular grid!)
    if (starAmt > 0.001 && uv.y < 0.52) {
        float2 gridCoord = uv * float2(aspect * 58.0, 58.0);
        float2 cell = floor(gridCoord);
        float2 local = frac(gridCoord);
        float2 jitter = 0.15 + 0.70 * hash22(cell + float2(17.3, 41.9));
        float rnd = hash21(cell + float2(3.1, 9.7));
        if (rnd > 0.88) {
            float d2 = dot(local - jitter, local - jitter);
            float twinkle = 0.62 + 0.38 * sin(screenParams.w * (1.2 + rnd * 2.5) + rnd * 120.0);
            float starDot = exp(-d2 * 185.0);
            float highMask = smoothstep(0.50, 0.04, uv.y);
            sky += float3(0.96, 0.95, 1.00) * starDot * twinkle * highMask * starAmt * 0.48;
        }
    }

    // Subtle painterly paper/oil wash grain
    float grain = cloudStyle.y;
    if (grain > 0.001) {
        float g1 = valueNoise(uv * float2(aspect * 18.0, 18.0));
        sky *= (1.0 + (g1 - 0.5) * 0.025 * grain);
    }

    sky = applyHueSat(sky, skyColor.x, skyColor.y, 1.0);
    return sky * skyParams.x;
}

// Pass 5: Composite Foreground (Painted Clouds + 3D Sunlit White Doves) over Sunset Blue Sky with gentle golden halation
float4 PS_Composite(ScreenOut i) : SV_TARGET {
    float2 uv = i.uv;
    float bgOpacity = saturate(skyParams.y);
    float3 bgCol = (bgOpacity > 0.0001) ? evalSunsetSky(uv) : float3(0.0, 0.0, 0.0);

    float4 fg = foreTex.SampleLevel(sampClamp, uv, 0);

    // Delicate sunset halation around luminous sunlit dove wingtips & golden cloud crests
    float2 ts = float2(1.0 / max(1.0, screenParams.x), 1.0 / max(1.0, screenParams.y)) * 3.0;
    float3 halo =
        foreTex.SampleLevel(sampClamp, uv + float2( ts.x,  ts.y), 0).rgb +
        foreTex.SampleLevel(sampClamp, uv + float2(-ts.x,  ts.y), 0).rgb +
        foreTex.SampleLevel(sampClamp, uv + float2( ts.x, -ts.y), 0).rgb +
        foreTex.SampleLevel(sampClamp, uv + float2(-ts.x, -ts.y), 0).rgb;
    halo *= 0.25;
    float haloLuma = max(halo.r, max(halo.g, halo.b));
    float3 goldenGlow = max(0.0, halo - 0.78) * smoothstep(0.75, 1.18, haloLuma) * 0.24 * doveParams.z;

    float3 fgRgb = max(0.0, fg.rgb) + goldenGlow;
    float fgAlpha = saturate(max(fg.a, max(goldenGlow.r, max(goldenGlow.g, goldenGlow.b))));
    if (fgAlpha < (1.0 / 255.0)) {
        fgAlpha = 0.0;
        fgRgb = float3(0.0, 0.0, 0.0);
    }

    float3 bgPremul = saturate(bgCol) * bgOpacity;
    float3 fgPremul = min(saturate(fgRgb / (1.0 + max(0.0, fgRgb - 0.90) * 0.30)), fgAlpha.xxx);

    float outAlpha = saturate(bgOpacity + fgAlpha * (1.0 - bgOpacity));
    float3 outRgb = bgPremul * (1.0 - fgAlpha) + fgPremul;
    outRgb = min(saturate(outRgb), outAlpha.xxx);

    // Subtle painterly canvas grain & anti-banding dither (only on lit pixels, strictly bounded within outAlpha)
    float maxLum = max(outRgb.r, max(outRgb.g, outRgb.b));
    if (outAlpha > 0.004 && maxLum > 0.004) {
        float d1 = hash21(floor(i.pos.xy) + frac(screenParams.w * 7.1));
        float d2 = hash21(floor(i.pos.xy) + 19.3);
        float grainGate = smoothstep(0.004, 0.05, maxLum);
        float canvasTex = (d2 - 0.5) * 0.011 * cloudStyle.y * outAlpha * grainGate;
        float dither = (d1 - 0.5) * (0.9 / 255.0) * outAlpha * grainGate;
        outRgb = clamp(outRgb + canvasTex + dither, 0.0, outAlpha);
    }

    return float4(outRgb, outAlpha);
}

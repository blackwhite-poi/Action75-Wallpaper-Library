#include "Common.hlsli"

struct GpuDove {
    float4 posScale; // xy = screen uv, z = depth [0.15..1.0], w = worldScale
    float4 dirRoll;  // xyz = 3D unit velocity direction, w = bank roll (radians)
    float4 wing;     // x = flapPhase, y = glideBlend (0=flap, 1=soar), z = alpha, w = sunWarmTint
};

StructuredBuffer<GpuDove> doves : register(t1);

struct DoveIn {
    float3 pos   : POSITION;
    float3 norm  : NORMAL;
    float2 uv    : TEXCOORD0;
    float4 rig   : TEXCOORD1;
};

struct DoveOut {
    float4 pos       : SV_POSITION;
    float3 worldNorm : TEXCOORD0;
    float2 uv        : TEXCOORD1;
    float4 meta      : TEXCOORD2; // x=part, y=span, z=depth, w=alpha
    float2 extra     : TEXCOORD3; // x=featherIdx, y=warmBias
};

float2 rot2(float2 v, float angle) {
    float c = cos(angle);
    float s = sin(angle);
    return float2(v.x * c - v.y * s, v.x * s + v.y * c);
}

DoveOut VS_Dove(DoveIn v, uint instId : SV_InstanceID) {
    GpuDove d = doves[instId];

    float3 lp = v.pos;
    float3 ln = v.norm;

    float flapPhase = d.wing.x;
    float glide = d.wing.y;
    float side = v.rig.x;
    float span = v.rig.y;
    float part = v.rig.z;

    // Anatomical 2-joint wingbeat kinematics (power downstroke + graceful folding upstroke + serene dihedral glide)
    float powerWave = sin(flapPhase) + 0.22 * sin(2.0 * flapPhase - 0.35);
    float wristLag  = sin(flapPhase - 0.88) + 0.16 * sin(2.0 * (flapPhase - 0.88));

    float shoulderAngle = lerp(powerWave * 0.68 + 0.16, 0.24 + 0.04 * sin(flapPhase), glide);
    float wristBend     = lerp(wristLag * 0.50 - 0.12, -0.05, glide);
    float bodyBob       = lerp(-powerWave * 0.05, 0.015 * sin(flapPhase), glide);

    if (abs(side) > 0.5) {
        float ax = abs(lp.x);
        float ay = lp.y;
        float shoulderX = 0.06;
        float wristX = 0.56;

        if (ax > wristX) {
            float2 relW = float2(ax - wristX, ay - 0.03);
            float tipFlex = (part > 1.5) ? (0.12 * saturate(-powerWave) * (1.0 - glide)) : 0.0;
            relW = rot2(relW, wristBend + tipFlex);
            ax = wristX + relW.x;
            ay = 0.03 + relW.y;

            float2 nxy = rot2(float2(ln.x * side, ln.y), wristBend + tipFlex);
            ln.x = nxy.x * side;
            ln.y = nxy.y;

            lp.z -= max(0.0, powerWave) * 0.13 * (1.0 - glide) * saturate((span - 0.45) * 1.3);
        }

        float2 relS = float2(ax - shoulderX, ay - 0.02);
        relS = rot2(relS, shoulderAngle);
        lp.x = side * (shoulderX + relS.x);
        lp.y = 0.02 + relS.y + bodyBob;

        float2 nxyS = rot2(float2(ln.x * side, ln.y), shoulderAngle);
        ln.x = nxyS.x * side;
        ln.y = nxyS.y;
    } else if (part > 2.5) {
        lp.y += bodyBob - 0.028 * (1.0 - glide) * (-powerWave);
    } else {
        lp.y += bodyBob;
    }

    float3 fwd = normalize(float3(d.dirRoll.x, -d.dirRoll.y, d.dirRoll.z + 0.001));
    float3 worldUp = float3(0.0, 1.0, 0.0);
    float3 right = (length(cross(worldUp, fwd)) < 0.05) ? float3(1.0, 0.0, 0.0) : normalize(cross(worldUp, fwd));
    float3 up = normalize(cross(fwd, right));

    float roll = d.dirRoll.w;
    float cr = cos(roll);
    float sr = sin(roll);
    float3 bankedRight = right * cr + up * sr;
    float3 bankedUp    = -right * sr + up * cr;

    float3 wPos = bankedRight * lp.x + bankedUp * lp.y + fwd * lp.z;
    float3 wNorm = normalize(bankedRight * ln.x + bankedUp * ln.y + fwd * ln.z);

    float aspect = screenParams.z;
    float scale = d.posScale.w;
    float2 screenUv = d.posScale.xy + float2((wPos.x * scale) / aspect, -wPos.y * scale);
    float ndcZ = saturate(d.posScale.z * 0.72 + 0.14 - wPos.z * scale * 0.35);

    DoveOut o;
    o.pos = float4(screenUv.x * 2.0 - 1.0, 1.0 - screenUv.y * 2.0, ndcZ, 1.0);
    o.worldNorm = wNorm;
    o.uv = v.uv;
    o.meta = float4(part, span, d.posScale.z, d.wing.z);
    o.extra = float2(v.rig.w, d.wing.w);
    return o;
}

// Painterly Sunset-Lit White Dove Shading: luminous warm white & golden sunlit edges + soft twilight blue shadow underside!
float4 PS_Dove(DoveOut i, bool isFrontFace : SV_IsFrontFace) : SV_TARGET {
    float alpha = i.meta.w;
    if (alpha <= 0.001) discard;

    float part = i.meta.x;
    float span = i.meta.y;
    float depth = i.meta.z;
    float u = i.uv.x;
    float v = i.uv.y;

    float3 N = normalize(i.worldNorm);
    if (!isFrontFace) N = -N;

    // Warm sunset sun shining from upper-left-front so sunlit doves stay unmistakably glowing WHITE-GOLD,
    // with cool twilight periwinkle-blue reserved gracefully for shadowed undersides and banking folds!
    float3 L = normalize(float3(-0.68, 0.58, -0.44));
    float3 V = float3(0.0, 0.0, -1.0);

    int preset = (int)round(cloudStyle.w);
    float3 skyZ, skyM, skyH, cGold, cCoral, cLav, cBlue, cDeep;
    getSkyAndCloudPalette(preset, skyZ, skyM, skyH, cGold, cCoral, cLav, cBlue, cDeep);

    float ndotl = dot(N, L);
    float wrapLit = saturate((ndotl + 0.58) / 1.58);

    // Pure white dove plumage sculpted with rich anime sunset modeling (warm cream-ivory lit top,
    // soft peach cloud bounce, cool twilight sky-blue undersides, and golden backlit wingtips!)
    float3 shadowBlue  = lerp(float3(0.36, 0.54, 0.78), cBlue, 0.45);
    float3 midWarm     = lerp(float3(0.95, 0.88, 0.84), cCoral, 0.20);
    float3 doveIvory   = float3(0.99, 0.96, 0.91);
    float3 sunGold     = lerp(cGold, float3(1.00, 0.86, 0.46), 0.52);

    // Rich 3-band gouache modeling so doves pop clearly against BOTH blue sky AND bright yellow clouds!
    float3 col = lerp(shadowBlue, midWarm, smoothstep(0.08, 0.48, wrapLit));
    col = lerp(col, doveIvory, smoothstep(0.36, 0.72, wrapLit));
    col = lerp(col, sunGold, smoothstep(0.68, 0.98, wrapLit) * 0.62);

    // Warm sunset coral-apricot bounce light softly tinting lower undersides facing the sunset clouds
    float cloudBounce = saturate(-N.y * 0.65 + 0.35) * (1.0 - smoothstep(0.45, 0.85, wrapLit));
    col = lerp(col, lerp(col, cCoral * 1.05, 0.42), cloudBounce * 0.55);

    // Luminous warm golden backlit rim on sun-facing edges & translucent outer wing feathers
    float thinness = (part > 1.5) ? 0.88 : (part > 0.5 ? smoothstep(0.38, 1.0, v) * 0.65 + smoothstep(0.58, 1.0, span) * 0.32 : 0.14);
    float rimFresnel = pow(max(1.0 - abs(dot(N, V)), 1e-5), 2.2);
    float rimGain = doveParams.z * (0.72 + 0.28 * skyParams.z);

    float sunRimMask = smoothstep(-0.15, 0.55, ndotl);
    col += lerp(cCoral, sunGold, 0.68) * (thinness * 0.24 + rimFresnel * sunRimMask * 0.48) * rimGain;
    // Delicate cool-indigo contour edge on shadow-facing side so white birds read crisply over bright yellow clouds!
    float shadowEdge = rimFresnel * (1.0 - sunRimMask) * 0.35;
    col = lerp(col, shadowBlue * 0.88, shadowEdge);

    // Subtle feather covert layering & silky tip shaping
    if (part > 0.5 && part < 1.5) {
        float barb = sin(u * 32.0) * 0.5 + 0.5;
        col *= (1.0 - 0.055 * smoothstep(0.42, 0.95, v) * barb);
        // Subtle darker warm-blue covert shadow tucked near body/leading bend
        col = lerp(col, shadowBlue * 1.05, (1.0 - v) * (1.0 - u) * 0.20);
    } else if (part > 1.5) {
        float edgeDist = abs(v - 0.5) * 2.0;
        float featherShape = smoothstep(1.0, 0.62, edgeDist) * smoothstep(1.0, 0.80, u);
        alpha *= featherShape;
        if (alpha <= 0.02) discard;
        col += sunGold * smoothstep(0.50, 0.96, edgeDist) * 0.24 * rimGain;
    }

    // Soft sunset aerial perspective as doves glide deeper into the sky
    float haze = saturate((depth - 0.48) * 0.72);
    float3 airTint = lerp(cCoral, cGold, 0.42);
    col = lerp(col, lerp(skyM, airTint, 0.55) * 1.08, haze * 0.42);

    col *= doveParams.x;
    return float4(col * alpha, alpha);
}

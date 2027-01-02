#pragma once

#include <cmath>
#include <cstdint>
#include <vector>

namespace sunsetdoves {

struct DoveVertex {
    float px, py, pz;     // Local rest position (+Z forward, +X right wing, +Y up)
    float nx, ny, nz;     // Local rest normal
    float u, v;           // u = span/fan coordinate, v = chord/length coordinate
    float side;           // -1 left wing, 0 body/tail, +1 right wing
    float span;           // 0..1+ distance from shoulder along wing
    float part;           // 0 = body/head, 1 = wing membrane, 2 = splayed primary feather, 3 = tail fan
    float featherIdx;     // feather index / splay angle for individual tip curl
};
static_assert(sizeof(DoveVertex) == 48);

struct DoveMeshData {
    std::vector<DoveVertex> vertices;
    std::vector<uint16_t> indices;
};

inline void addTri(DoveMeshData& m, uint16_t a, uint16_t b, uint16_t c) {
    m.indices.push_back(a);
    m.indices.push_back(b);
    m.indices.push_back(c);
}

inline void addQuad(DoveMeshData& m, uint16_t a, uint16_t b, uint16_t c, uint16_t d) {
    addTri(m, a, b, c);
    addTri(m, a, c, d);
}

inline DoveMeshData buildDoveMesh() {
    DoveMeshData mesh;
    mesh.vertices.reserve(700);
    mesh.indices.reserve(2200);

    constexpr float pi = 3.14159265358979323846f;
    constexpr float twoPi = 6.28318530717958647692f;

    // -------------------------------------------------------------------------
    // 1. Sculpted Graceful White Dove Body, Slender Neck, Rounded Head & Beak
    // -------------------------------------------------------------------------
    struct Ring {
        float z;
        float cy;
        float rx;
        float ry;
        float v;
    };
    const Ring rings[] = {
        {-0.38f, -0.004f, 0.024f, 0.018f, 0.00f},
        {-0.26f, -0.010f, 0.060f, 0.050f, 0.14f},
        {-0.11f, -0.015f, 0.098f, 0.084f, 0.30f},
        { 0.04f, -0.016f, 0.112f, 0.096f, 0.48f},
        { 0.17f,  0.006f, 0.090f, 0.082f, 0.64f},
        { 0.27f,  0.046f, 0.055f, 0.052f, 0.76f},
        { 0.35f,  0.082f, 0.054f, 0.052f, 0.86f},
        { 0.41f,  0.086f, 0.036f, 0.034f, 0.93f},
        { 0.48f,  0.076f, 0.007f, 0.006f, 1.00f},
    };
    constexpr int numRings = static_cast<int>(sizeof(rings) / sizeof(rings[0]));
    constexpr int segs = 14;
    const uint16_t bodyStart = static_cast<uint16_t>(mesh.vertices.size());

    for (int r = 0; r < numRings; ++r) {
        const auto& rg = rings[r];
        for (int s = 0; s <= segs; ++s) {
            const float ang = (static_cast<float>(s) / segs) * twoPi;
            const float ca = std::cos(ang);
            const float sa = std::sin(ang);
            const float px = ca * rg.rx;
            const float py = rg.cy + sa * rg.ry;
            float nx = ca / std::max(0.01f, rg.rx);
            float ny = sa / std::max(0.01f, rg.ry);
            float nz = (r == numRings - 1) ? 1.5f : (r == 0 ? -1.2f : 0.0f);
            const float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
            nx /= nl; ny /= nl; nz /= nl;
            mesh.vertices.push_back(DoveVertex{
                px, py, rg.z,
                nx, ny, nz,
                static_cast<float>(s) / segs, rg.v,
                0.0f, 0.0f, 0.0f, 0.0f
            });
        }
    }
    const int ringStride = segs + 1;
    for (int r = 0; r < numRings - 1; ++r) {
        for (int s = 0; s < segs; ++s) {
            const uint16_t i0 = static_cast<uint16_t>(bodyStart + r * ringStride + s);
            const uint16_t i1 = static_cast<uint16_t>(i0 + 1);
            const uint16_t i2 = static_cast<uint16_t>(i0 + ringStride + 1);
            const uint16_t i3 = static_cast<uint16_t>(i0 + ringStride);
            addQuad(mesh, i0, i1, i2, i3);
        }
    }

    // -------------------------------------------------------------------------
    // 2. Broad, Graceful Sweeping Dove Wings + Overlapping Feathered Wingtips
    // -------------------------------------------------------------------------
    constexpr int spanCols = 14;
    constexpr int chordRows = 5;

    for (int sideIdx = 0; sideIdx < 2; ++sideIdx) {
        const float side = (sideIdx == 0) ? 1.0f : -1.0f;
        const uint16_t wingStart = static_cast<uint16_t>(mesh.vertices.size());

        for (int col = 0; col <= spanCols; ++col) {
            const float u = static_cast<float>(col) / spanCols; // 0 = shoulder, 1 = wingtip
            const float xMag = 0.055f + u * 1.12f;

            // Classic elegant sweeping anime dove silhouette: arched leading edge sweeping smoothly into pointed tip
            const float leadZ = 0.17f + 0.11f * std::sin(u * pi * 0.84f) - 0.22f * u * u;
            // Broad lush secondary wing narrowing cleanly at outer hand
            const float chord = 0.44f * std::pow(1.0f - 0.72f * u * u, 0.72f) * (0.88f + 0.12f * std::sin(u * pi));
            const float trailZ = leadZ - chord;

            for (int row = 0; row <= chordRows; ++row) {
                const float v = static_cast<float>(row) / chordRows;
                const float z = leadZ + (trailZ - leadZ) * v;
                const float camber = std::sin(v * pi) * (0.045f * (1.0f - 0.48f * u));
                const float y = 0.030f + camber;

                float nx = 0.0f;
                float ny = 1.0f;
                float nz = (0.45f - v) * 0.35f;
                const float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
                mesh.vertices.push_back(DoveVertex{
                    side * xMag, y, z,
                    nx / nl, ny / nl, nz / nl,
                    u, v,
                    side, u, 1.0f, 0.0f
                });
            }
        }
        const int colStride = chordRows + 1;
        for (int col = 0; col < spanCols; ++col) {
            for (int row = 0; row < chordRows; ++row) {
                const uint16_t i0 = static_cast<uint16_t>(wingStart + col * colStride + row);
                const uint16_t i1 = static_cast<uint16_t>(i0 + colStride);
                const uint16_t i2 = static_cast<uint16_t>(i1 + 1);
                const uint16_t i3 = static_cast<uint16_t>(i0 + 1);
                addQuad(mesh, i0, i1, i2, i3);
            }
        }

        // 5 broad, softly overlapping primary wingtip feathers (no spiky stick gaps — painterly rounded tips!)
        constexpr int numPrimaries = 5;
        for (int f = 0; f < numPrimaries; ++f) {
            const float ft = static_cast<float>(f) / (numPrimaries - 1);
            const uint16_t fStart = static_cast<uint16_t>(mesh.vertices.size());

            const float rootX = 0.90f + (1.0f - ft) * 0.22f;
            const float rootZ = 0.02f - ft * 0.20f;
            const float fLen = 0.26f - ft * 0.045f;
            const float fWidth = 0.056f - ft * 0.006f; // generous feather breadth for natural overlap
            const float splayRad = -0.10f - ft * 0.42f;
            const float dirX = std::cos(splayRad);
            const float dirZ = std::sin(splayRad);
            const float perpX = -dirZ;
            const float perpZ = dirX;

            constexpr int fSteps = 3;
            for (int k = 0; k <= fSteps; ++k) {
                const float kt = static_cast<float>(k) / fSteps;
                const float w = fWidth * (0.65f + 0.45f * std::sin(kt * pi * 0.85f)) * (1.0f - 0.55f * kt * kt);
                const float cx = rootX + dirX * fLen * kt;
                const float cz = rootZ + dirZ * fLen * kt;
                const float cy = 0.026f + 0.032f * kt * kt * (1.0f - 0.4f * ft);
                const float spanCoord = std::min(1.26f, 0.85f + (cx - 0.90f) * 0.72f);

                for (int edge = 0; edge < 2; ++edge) {
                    const float eSign = (edge == 0) ? -1.0f : 1.0f;
                    const float px = cx + perpX * w * eSign;
                    const float pz = cz + perpZ * w * eSign;
                    mesh.vertices.push_back(DoveVertex{
                        side * px, cy, pz,
                        0.0f, 1.0f, 0.05f,
                        kt, static_cast<float>(edge),
                        side, spanCoord, 2.0f, ft
                    });
                }
            }
            for (int k = 0; k < fSteps; ++k) {
                const uint16_t i0 = static_cast<uint16_t>(fStart + k * 2);
                const uint16_t i1 = static_cast<uint16_t>(i0 + 1);
                const uint16_t i2 = static_cast<uint16_t>(i0 + 3);
                const uint16_t i3 = static_cast<uint16_t>(i0 + 2);
                addQuad(mesh, i0, i1, i2, i3);
            }
        }
    }

    // -------------------------------------------------------------------------
    // 3. Broad, Graceful Fanned White Dove Tail (overlapping silky tail wedge!)
    // -------------------------------------------------------------------------
    constexpr int tailFeathers = 7;
    for (int t = 0; t < tailFeathers; ++t) {
        const float ft = (static_cast<float>(t) / (tailFeathers - 1)) * 2.0f - 1.0f;
        const uint16_t tStart = static_cast<uint16_t>(mesh.vertices.size());
        const float fanAngle = ft * 0.42f;
        const float tLen = 0.48f * (1.0f - 0.12f * ft * ft);
        const float dirX = std::sin(fanAngle);
        const float dirZ = -std::cos(fanAngle);
        const float perpX = std::cos(fanAngle);
        const float perpZ = std::sin(fanAngle);

        constexpr int tSteps = 3;
        for (int k = 0; k <= tSteps; ++k) {
            const float kt = static_cast<float>(k) / tSteps;
            const float w = 0.054f * (0.55f + 0.55f * std::sin((0.15f + 0.85f * kt) * pi * 0.85f));
            const float cx = ft * 0.020f + dirX * tLen * kt;
            const float cz = -0.32f + dirZ * tLen * kt;
            const float cy = -0.008f - 0.026f * kt + 0.008f * ft * ft;
            for (int edge = 0; edge < 2; ++edge) {
                const float eSign = (edge == 0) ? -1.0f : 1.0f;
                mesh.vertices.push_back(DoveVertex{
                    cx + perpX * w * eSign, cy, cz + perpZ * w * eSign,
                    0.0f, 0.98f, -0.15f,
                    kt, static_cast<float>(edge),
                    0.0f, 0.0f, 3.0f, ft
                });
            }
        }
        for (int k = 0; k < tSteps; ++k) {
            const uint16_t i0 = static_cast<uint16_t>(tStart + k * 2);
            const uint16_t i1 = static_cast<uint16_t>(i0 + 1);
            const uint16_t i2 = static_cast<uint16_t>(i0 + 3);
            const uint16_t i3 = static_cast<uint16_t>(i0 + 2);
            addQuad(mesh, i0, i1, i2, i3);
        }
    }

    return mesh;
}

} // namespace sunsetdoves

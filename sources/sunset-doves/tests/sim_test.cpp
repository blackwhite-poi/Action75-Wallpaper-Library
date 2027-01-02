#include "DoveMesh.hpp"
#include "Simulation.hpp"

#include <cassert>
#include <cmath>
#include <iostream>

int main() {
    const auto mesh = sunsetdoves::buildDoveMesh();
    assert(!mesh.vertices.empty());
    assert(mesh.indices.size() >= 600);
    for (uint16_t idx : mesh.indices) {
        if (idx >= mesh.vertices.size()) return 1;
    }

    sunsetdoves::Simulation sim;
    const float aspect = 1920.0f / 720.0f;
    assert(sim.doveCount() == 4); // ambient sunlit doves seeded on startup

    sim.onKeyDown("KeyD", 0.25f, 0.58f, 1.0, aspect);
    assert(sim.doveCount() == 6);
    assert(sim.heldCount() == 1);

    for (int i = 0; i < 20; ++i) {
        sim.step(1.0f / 60.0f, aspect);
    }
    assert(sim.cloudPhase() > 0.2f);

    // Release held key -> staggered flock burst!
    const size_t beforeRelease = sim.doveCount();
    sim.onKeyUp("KeyD", 1.35);
    if (sim.doveCount() <= beforeRelease) return 2;
    assert(sim.heldCount() == 0);

    // Spacebar updraft + Enter flock wave
    sim.onKeyDown("Space", 0.42f, 0.92f, 1.45, aspect);
    sim.onKeyDown("Enter", 0.88f, 0.58f, 1.55, aspect);

    sunsetdoves::FrameCB cb{};
    std::vector<sunsetdoves::GpuDove> farDoves, nearDoves;
    sim.fillGpuData(cb, farDoves, nearDoves, 1920, 720);
    assert(farDoves.size() + nearDoves.size() > 6);

    // Settings parse & pause sleep
    sim.settings.parseJson(R"({"backgroundOpacity":0,"cloudSpeed":0,"ambientDoves":false,"skyPalette":2})");
    assert(std::abs(sim.settings.backgroundOpacity) < 1e-5f);
    assert(sim.settings.skyPalette == 2);
    sim.paused = true;
    assert(!sim.hasContinuousMotion());

    std::cout << "Sunset Doves simulation & mesh tests passed ("
              << mesh.vertices.size() << " verts, "
              << mesh.indices.size() / 3 << " tris).\n";
    return 0;
}

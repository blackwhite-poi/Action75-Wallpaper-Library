#include "Simulation.hpp"

#include <cmath>
#include <iostream>

using namespace opalfluid;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "FAIL: " << msg << " (line " << __LINE__ << ")\n";                        \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

int main() {
    // 1. Settings JSON parsing
    {
        Simulation sim;
        const int prevPal = sim.settings.fluidPalette;
        sim.settings.parseJson(R"({
            "fluidPalette": 2,
            "opalBrightness": 1.6,
            "fluidOpacity": 75,
            "iridescence": 1.85,
            "glitterAmount": 1.5,
            "reliefGloss": 1.4,
            "veinSharpness": 1.6,
            "flowSpeed": 1.25,
            "turbulence": 1.5,
            "viscosity": 0.85,
            "keyForce": 1.75,
            "keyPigment": 1.6,
            "holdVortex": false,
            "spaceSurge": false,
            "backgroundBrightness": 140,
            "backgroundOpacity": 0,
            "opalHue": 120
        })");
        sim.onSettingsUpdated(prevPal);
        CHECK(sim.settings.fluidPalette == 2, "fluidPalette parsed");
        CHECK(sim.consumeReseedRequest(), "palette change triggers reseed");
        CHECK(std::abs(sim.settings.backgroundOpacity - 0.0f) < 1e-4f, "backgroundOpacity parsed");
        CHECK(!sim.settings.holdVortex, "holdVortex false parsed");
        CHECK(!sim.settings.spaceSurge, "spaceSurge false parsed");
    }

    // 2. Typing sequence injects directional splats & hold vortex; release triggers radial burst
    {
        Simulation sim;
        sim.consumeReseedRequest();
        sim.onKeyDown("KeyA", 0.18f, 0.56f, 1.0);
        sim.onKeyDown("KeyS", 0.24f, 0.56f, 1.08);
        CHECK(sim.activeSplatCount() == 2, "typing injects fluid splats");
        CHECK(sim.activeVortexCount() == 2, "held keys register fluid vortices");

        for (int i = 0; i < 22; ++i) sim.step(1.0f / 60.0f);
        sim.onKeyUp("KeyA", 1.5);
        sim.onKeyUp("KeyS", 1.5);
        CHECK(sim.activeVortexCount() == 0, "release clears held vortices");
        CHECK(sim.activeSplatCount() >= 2, "release spawns expanding swirl splats");
    }

    // 3. Space surge, Enter twin fountain, pointer drag painting & pause/settle sleep
    {
        Simulation sim;
        sim.consumeReseedRequest();
        sim.onKeyDown("Space", 0.5f, 0.9f, 2.0);
        CHECK(sim.surgeStrength() > 1.0f, "Space triggers diagonal river surge");
        sim.onKeyDown("Enter", 0.9f, 0.5f, 2.1);
        CHECK(sim.sunburstEnergy() > 1.0f, "Enter triggers central opal bloom");

        sim.onPointerDown(0.30f, 0.40f);
        sim.onPointerMove(0.42f, 0.48f);
        sim.onPointerUp();
        CHECK(sim.activeSplatCount() >= 3, "pointer drag paints fluid splats");

        FrameCB cb{};
        FluidEventsCB ev{};
        sim.fillGpuData(cb, ev, 1920, 720, false);
        CHECK(cb.eventCounts.x >= 3.0f, "splats packed to GPU CB");

        sim.paused = true;
        CHECK(!sim.hasContinuousMotion(), "paused sleeps");
        sim.paused = false;
        sim.settings.flowSpeed = 0.0f;
        for (int i = 0; i < 420; ++i) sim.step(1.0f / 60.0f);
        CHECK(!sim.hasContinuousMotion(), "settled fluid sleeps cleanly when flowSpeed == 0");
    }

    std::cout << "All opal-fluid simulation tests passed!\n";
    return 0;
}

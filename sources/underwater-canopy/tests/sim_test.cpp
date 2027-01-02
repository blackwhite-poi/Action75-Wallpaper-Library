#include "Simulation.hpp"

#include <cmath>
#include <iostream>

using namespace underwatercanopy;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "FAIL: " << msg << " (line " << __LINE__ << ")\n";                        \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

int main() {
    constexpr float kAspect = 1920.0f / 720.0f;

    // 1. Settings JSON parsing (including seabedCaustics & seabedRelief)
    {
        Simulation sim;
        sim.settings.parseJson(R"({
            "canopyPalette": 2,
            "sunlightIntensity": 1.65,
            "canopyOpacity": 80,
            "prismDispersion": 1.75,
            "godRayIntensity": 1.6,
            "sparkleIntensity": 1.4,
            "waveSpeed": 1.3,
            "waveHeight": 1.25,
            "waveScale": 1.15,
            "sunX": 0.62,
            "seabedCaustics": 1.85,
            "seabedRelief": 1.45,
            "seabedDetail": 1.65,
            "rippleAmplitude": 1.6,
            "rippleSpeed": 1.2,
            "bubbleAmount": 1.5,
            "holdAirPocket": false,
            "spaceSwell": false,
            "backgroundBrightness": 150,
            "backgroundOpacity": 0,
            "waterHue": 160,
            "depthClarity": 1.2,
            "suspendedDust": 1.3
        })");
        CHECK(sim.settings.canopyPalette == 2, "canopyPalette parsed");
        CHECK(std::abs(sim.settings.seabedCaustics - 1.85f) < 1e-4f, "seabedCaustics parsed");
        CHECK(std::abs(sim.settings.seabedRelief - 1.45f) < 1e-4f, "seabedRelief parsed");
        CHECK(std::abs(sim.settings.seabedDetail - 1.65f) < 1e-4f, "seabedDetail parsed");
        CHECK(std::abs(sim.settings.backgroundOpacity - 0.0f) < 1e-4f, "backgroundOpacity parsed");
        CHECK(!sim.settings.holdAirPocket, "holdAirPocket false parsed");
        CHECK(!sim.settings.spaceSwell, "spaceSwell false parsed");
    }

    // 2. Dual-layer underwater unprojection: upper screen hits WATER SURFACE, lower screen hits SEABED!
    {
        float xTop, zTop, dTop, xBot, zBot, dBot;
        const bool topIsFloor = Simulation::screenToUnderwaterXZ(0.5f, 0.14f, kAspect, xTop, zTop, dTop);
        const bool botIsFloor = Simulation::screenToUnderwaterXZ(0.5f, 0.84f, kAspect, xBot, zBot, dBot);
        CHECK(!topIsFloor, "upper screen ray hits overhead water surface");
        CHECK(botIsFloor, "lower screen ray hits underwater seabed floor");
        CHECK(zTop > 2.5f && zTop < 12.0f, "overhead surface hit Z is reasonable");
        CHECK(zBot > 2.5f && zBot < 12.0f, "seabed floor hit Z is reasonable");
        CHECK(std::abs(xTop) < 1e-3f && std::abs(xBot) < 1e-3f, "center X unprojects to 0");
    }

    // 3. Key tap spawns coupled ripple + rising crystal bubbles; hold creates plume; release pops it!
    {
        Simulation sim;
        const size_t baseBubbles = sim.activeBubbleCount();
        sim.onKeyDown("KeyR", 0.32f, 0.28f, 1.0, kAspect); // upper row -> water surface
        sim.onKeyDown("KeyV", 0.44f, 0.78f, 1.1, kAspect); // lower row -> seabed floor
        CHECK(sim.activeRippleCount() == 2, "taps spawn surface and seabed ripples");
        CHECK(sim.activePocketCount() == 2, "holds register buoyant plumes");
        CHECK(sim.activeBubbleCount() > baseBubbles, "taps spawn rising air bubbles");
        for (int i = 0; i < 28; ++i) sim.step(1.0f / 60.0f, kAspect);
        sim.onKeyUp("KeyR", 1.6);
        sim.onKeyUp("KeyV", 1.6);
        CHECK(sim.activePocketCount() == 0, "release clears held plumes");
        CHECK(sim.activeRippleCount() == 4, "release pops held plumes into expanding waves");
    }

    // 4. Space swell + Enter sunburst + GPU packing + pause/settle sleep
    {
        Simulation sim;
        sim.onKeyDown("Space", 0.5f, 0.9f, 2.0, kAspect);
        CHECK(sim.swellStrength() > 1.0f, "Space triggers ocean swell");
        sim.onKeyDown("Enter", 0.9f, 0.5f, 2.1, kAspect);
        CHECK(sim.sunburstEnergy() > 1.0f, "Enter triggers overhead sunbreak");

        FrameCB cb{};
        CanopyEventsCB ev{};
        sim.fillGpuData(cb, ev, 1920, 720);
        CHECK(cb.eventCounts.x >= 1.0f, "ripples packed");
        CHECK(cb.eventCounts.z >= 1.0f, "bubbles packed");
        CHECK(std::abs(cb.eventCounts.w - sim.settings.seabedCaustics) < 1e-4f, "seabedCaustics packed");
        CHECK(std::abs(cb.bloomParams.w - sim.settings.seabedRelief) < 1e-4f, "seabedRelief packed");
        CHECK(std::abs(cb.seabedParams.x - sim.settings.seabedDetail) < 1e-4f, "seabedDetail packed");

        sim.paused = true;
        CHECK(!sim.hasContinuousMotion(), "paused sleeps");
        sim.paused = false;
        sim.settings.waveSpeed = 0.0f;
        for (int i = 0; i < 420; ++i) sim.step(1.0f / 60.0f, kAspect);
        CHECK(!sim.hasContinuousMotion(), "settled underwater frame sleeps cleanly");
    }

    // 5. Dragging upper Snell's window steers overhead sunX
    {
        Simulation sim;
        CHECK(sim.onPointerDown(0.70f, 0.15f, kAspect), "upper Snell's window hit test");
        CHECK(sim.onPointerMove(0.32f, 0.18f), "drag updates sunX");
        CHECK(std::abs(sim.settings.sunX - 0.32f) < 1e-4f, "sunX updated");
        CHECK(sim.onPointerUp(), "pointer up finishes drag");
    }

    std::cout << "All underwater-canopy dual-layer simulation tests passed!\n";
    return 0;
}

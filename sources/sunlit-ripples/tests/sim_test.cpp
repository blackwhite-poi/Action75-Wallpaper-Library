#include "Simulation.hpp"

#include <cmath>
#include <iostream>

using namespace sunlitripples;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "FAIL: " << msg << " (line " << __LINE__ << ")\n";                        \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

int main() {
    constexpr float kAspect = 1920.0f / 720.0f;

    // 1. Settings JSON parsing
    {
        Simulation sim;
        sim.settings.parseJson(R"({
            "waterPalette": 1,
            "sunlightIntensity": 1.6,
            "surfaceOpacity": 80,
            "prismDispersion": 1.8,
            "sparkleIntensity": 1.5,
            "waveSpeed": 1.35,
            "waveHeight": 1.3,
            "waveScale": 1.2,
            "sunX": 0.65,
            "sunbeamDepth": 1.4,
            "rippleAmplitude": 1.7,
            "rippleSpeed": 1.2,
            "holdUpwelling": false,
            "spaceSwell": false,
            "rippleSparkle": 1.5,
            "backgroundBrightness": 150,
            "backgroundOpacity": 0,
            "waterHue": 180,
            "troughDepth": 1.3,
            "microGlitter": 1.4
        })");
        CHECK(sim.settings.waterPalette == 1, "waterPalette parsed");
        CHECK(std::abs(sim.settings.prismDispersion - 1.8f) < 1e-4f, "prismDispersion parsed");
        CHECK(std::abs(sim.settings.backgroundOpacity - 0.0f) < 1e-4f, "backgroundOpacity parsed");
        CHECK(!sim.settings.holdUpwelling, "holdUpwelling false parsed");
        CHECK(!sim.settings.spaceSwell, "spaceSwell false parsed");
    }

    // 2. Unprojection maps bottom row closer in Z than top row
    {
        float xBot, zBot, dBot, xTop, zTop, dTop;
        Simulation::screenToWaterXZ(0.5f, 0.90f, kAspect, xBot, zBot, dBot);
        Simulation::screenToWaterXZ(0.5f, 0.12f, kAspect, xTop, zTop, dTop);
        CHECK(zBot > 1.5f && zTop > zBot * 2.5f, "perspective depth ordering holds");
        CHECK(std::abs(xBot) < 1e-3f && std::abs(xTop) < 1e-3f, "center X unprojects to 0");
    }

    // 3. Key tap -> 3D ripple; hold -> upwelling; release -> boosted ring splash
    {
        Simulation sim;
        sim.onKeyDown("KeyD", 0.30f, 0.62f, 1.0, kAspect);
        CHECK(sim.activeRippleCount() == 1, "tap spawns 3D ripple");
        CHECK(sim.activeUpwellingCount() == 1, "hold registers upwelling");
        for (int i = 0; i < 28; ++i) sim.step(1.0f / 60.0f, kAspect);
        sim.onKeyUp("KeyD", 1.5);
        CHECK(sim.activeUpwellingCount() == 0, "release clears upwelling");
        CHECK(sim.activeRippleCount() == 2, "release spawns boosted ring splash");
    }

    // 4. Space swell + Enter sunburst + pause/settle sleep
    {
        Simulation sim;
        sim.onKeyDown("Space", 0.5f, 0.9f, 2.0, kAspect);
        CHECK(sim.swellStrength() > 1.0f, "Space triggers sunlit swell");
        sim.onKeyDown("Enter", 0.9f, 0.5f, 2.1, kAspect);
        CHECK(sim.sunburstEnergy() > 1.0f, "Enter triggers sunburst surge");

        FrameCB cb{};
        WaterEventsCB ev{};
        sim.fillGpuData(cb, ev, 1920, 720);
        CHECK(cb.eventCounts.x >= 1.0f, "ripples packed into WaterEventsCB");

        sim.paused = true;
        CHECK(!sim.hasContinuousMotion(), "paused sleeps");
        sim.paused = false;
        sim.settings.waveSpeed = 0.0f;
        for (int i = 0; i < 360; ++i) sim.step(1.0f / 60.0f, kAspect);
        CHECK(!sim.hasContinuousMotion(), "settled water sleeps cleanly");
    }

    // 5. Dragging top horizon steers sunX
    {
        Simulation sim;
        CHECK(sim.onPointerDown(0.75f, 0.10f, kAspect), "top horizon hit test");
        CHECK(sim.onPointerMove(0.28f, 0.12f), "drag updates sunX");
        CHECK(std::abs(sim.settings.sunX - 0.28f) < 1e-4f, "sunX updated");
        CHECK(sim.onPointerUp(), "pointer up finishes drag");
    }

    std::cout << "All sunlit-ripples simulation tests passed!\n";
    return 0;
}

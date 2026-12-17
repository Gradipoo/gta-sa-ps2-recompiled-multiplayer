// The 30-a-second step of the engine sounds (src/game/sa_timing_engine_core.h): how often it is due at every frame rate,
// and what that does to the game's wait of 10 frames after a gear change; what a script's constant per frame adds up to
// at every frame rate (src/game/sa_timing_scripts_core.h). Run: python3 tools/engine_tick_check.py
#include "game/sa_timing_engine_core.h"
#include "game/sa_timing_scripts_core.h"

#include <cmath>
#include <cstdio>

using gtasa::timing::Ps2FrameTick;

namespace
{
    int g_failed = 0;

    // dup-ok: a headless check's own assert, no shared test header
    void expect(bool ok, const char *what, int fps)
    {
        if (!ok)
        {
            std::printf("FAIL: %s (at %d fps)\n", what, fps);
            ++g_failed;
        }
    }
}

int main()
{
    for (const int fps : {20, 25, 30, 33, 40, 50, 60, 90, 100, 120, 144, 165, 240, 480, 1000})
    {
        const double fraction = fps <= 30 ? 1.0 : 30.0 / fps;
        Ps2FrameTick tick;
        int due = 0, last = 0, longest = 0;
        for (int f = 0; f < fps * 60; ++f)
        {
            const bool d = tick.due(static_cast<uint32_t>(f), fraction);
            expect(tick.due(static_cast<uint32_t>(f), fraction) == d, "every vehicle of a frame gets one answer", fps);
            if (d)
            {
                longest = std::max(longest, f - last);
                last = f;
                ++due;
            }
        }
        expect(std::abs(due / 60.0 - std::min(fps, 30)) < 0.05, "due 30 times a second, in every frame below that", fps);
        expect(longest <= std::ceil(std::max(1.0, fps / 30.0)) + 1, "evenly spread", fps);

        // ten runs after a gear change: never sooner than the sound interface needs to report the new sound (about 0.1 s)
        Ps2FrameTick gear;
        int runs = 0, frame = 0;
        while (runs < 10)
            runs += gear.due(static_cast<uint32_t>(frame++), fraction) ? 1 : 0;
        expect(1000.0 * frame / fps > 280.0, "the wait after a gear change is the PS2's third of a second", fps);
    }
    namespace scripts = gtasa::timing::scripts;
    for (const int fps : {30, 60, 120, 144, 240})
    {
        const float r = 30.0f / fps;
        double fuel = 360000.0, keep = 1.0, way = 1.0;
        for (int f = 0; f < fps; ++f)
        {
            fuel -= scripts::perFrame(scripts::kRate, 45.0f, r);
            keep *= scripts::perFrame(scripts::kKeep, 0.9f, r);
            way -= way * scripts::perFrame(scripts::kEase, 0.2f, r);
        }
        expect(std::abs(fuel - (360000.0 - 45.0 * 30)) < 0.1, "Supply Lines: 1350 of fuel a second", fps);
        expect(std::abs(keep - std::pow(0.9, 30)) < 1e-4, "a damped value after a second", fps);
        expect(std::abs(way - std::pow(0.8, 30)) < 1e-4, "an eased value after a second", fps);
    }
    expect(scripts::perFrame(scripts::kRate, 45.0f, 1.0f) == 45.0f && scripts::perFrame(scripts::kKeep, 0.9f, 1.0f) == 0.9f,
           "the script's own constants", 30);
    std::printf(g_failed ? "%d failed\n" : "engine tick: all passed\n", g_failed);
    return g_failed ? 1 : 0;
}

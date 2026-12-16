// [sa] Engine sounds of cars and bikes at frame rates above 30 fps (SLUS_209.46 v1.03).
//
// The vehicle audio entity picks the engine sound once per game FRAME: 0x570740 for the player's vehicle (idle / rev /
// accelerate through the gears / cruise), 0x5703E0 for everybody else's (a cross-fade of two loops). Both count frames:
// - 0x575530 (has the accelerate sound played to its end?) waits 10 frames after a gear change before it looks at the play
//   position again, because the sound interface reports the old sound's position for about 0.1 s more. 10 frames are
//   333 ms at 30 fps, but 83 ms at 120: it read the old position (3498 of 3501 ms), took the new sound for finished too and
//   went up a second gear at once. Each gear has a lower pitch, after the last one comes the flat cruise loop: the engine
//   ran out of gears early (Greenwood, full throttle: cruise after 8.4 s in place of 11.3 s).
// - cruise goes back to accelerate, and a climb from accelerate to cruise, by the speed gained since the last frame
//   (0.0015 / 0.001; the last frame's speed is at car + 0x90C, bike + 0x808): four times the acceleration needed at 120 fps.
// - cruise gets louder and higher over 150 frames (5 s), the cross-fade of the other vehicles takes 10 or 20 frames.
//
// So below the 30 fps step both run 30 times a game second, and the player's one is given the speed of its last run.
// The sounds keep playing and follow the vehicle in every frame (that is done elsewhere, 0x56EAF0). Nothing changes at a
// step of 50/30 or more. SA_TIMING_ENGINE=0: as is. `timing engine [0|1|reset]`: switch live / the numbers.
#include "game/sa_timing.h"
#include "game/sa_addr.h" // game addresses (SLUS_209.46)
#include "game/sa_guest.h"
#include "game/sa_timing_engine_core.h"
#include "util/env.h" // environment switches: the one parser (docs/HELPERS.md)

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"

#include <array>
#include <cstdio>
#include <string>

namespace gtasa::timing
{
    namespace
    {
        constexpr float kRefStep = 50.0f / 30.0f; // the PS2's 30 fps frame (ms_fTimeStep of 1 = 20 ms)
        constexpr uint32_t kParamsKind = 0x04u;   // the functions' second argument: the kind of vehicle (9 = bike)
        constexpr uint32_t kParamsVehicle = 0x10u, kParamsSpeed = 0x1Cu;
        constexpr uint32_t kKindBike = 9u;
        constexpr uint32_t kCarLastSpeed = 0x90Cu, kBikeLastSpeed = 0x808u;

        PS2Runtime::RecompiledFunction g_origPlayer = nullptr, g_origOther = nullptr;
        bool g_on = true;
        Ps2FrameTick g_tick;
        struct LastSpeed
        {
            uint32_t vehicle = 0, frame = 0;
            float speed = 0.0f;
        };
        std::array<LastSpeed, 4> g_last{}; // the vehicles of the players (co-op / multiplayer: more than one)
        size_t g_lastNext = 0;
        uint32_t g_run = 0, g_kept = 0;

        bool dueNow()
        {
            const float s = sa_guest::rdf(addr::kTimerTimeStep);
            const double fraction = !g_on || !(s > 0.0f) || s >= kRefStep * 0.999f ? 1.0 : static_cast<double>(s) / kRefStep;
            const bool due = g_tick.due(sa_guest::rd32(addr::kFrameCounter), fraction);
            ++(due ? g_run : g_kept);
            return due;
        }

        void skip(R5900Context *ctx) { ctx->pc = GPR_U32(ctx, 31); }

        // 0x570740 (entity, params)
        PS2_GUEST_CC void playerEngine(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (!dueNow())
                return skip(ctx);
            const uint32_t params = GPR_U32(ctx, 5) & PS2_RAM_MASK;
            const uint32_t vehicle = sa_guest::rd32(params + kParamsVehicle) & PS2_RAM_MASK;
            if (g_on && vehicle)
            {
                const uint32_t frame = sa_guest::rd32(addr::kFrameCounter);
                const float speed = sa_guest::rdf(params + kParamsSpeed);
                LastSpeed *slot = nullptr;
                for (LastSpeed &l : g_last)
                    if (l.vehicle == vehicle)
                        slot = &l;
                // the speed of the last run, if that was a moment ago (not a vehicle that was left and entered again)
                if (slot && frame - slot->frame < 60u)
                {
                    const uint32_t at = vehicle + (sa_guest::rd32(params + kParamsKind) == kKindBike ? kBikeLastSpeed : kCarLastSpeed);
                    sa_guest::wrf(at, slot->speed);
                }
                if (!slot)
                    slot = &g_last[g_lastNext++ % g_last.size()];
                *slot = {vehicle, frame, speed};
            }
            g_origPlayer(rdram, ctx, runtime);
        }

        // 0x5703E0 (entity, params)
        PS2_GUEST_CC void otherEngine(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (!dueNow())
                return skip(ctx);
            g_origOther(rdram, ctx, runtime);
        }
    }

    std::string engineSoundCommand(const std::string &args)
    {
        if (args == "0" || args == "1")
            g_on = args == "1";
        char buf[160];
        std::snprintf(buf, sizeof buf, "ok engine=%d hooked=%d%d run=%u kept=%u", g_on ? 1 : 0, g_origPlayer ? 1 : 0, g_origOther ? 1 : 0, g_run, g_kept);
        if (args == "reset")
            g_run = g_kept = 0;
        return buf;
    }

    void installEngineSoundFix(PS2Runtime &runtime)
    {
        if (sa_env::off("SA_TIMING_ENGINE"))
            g_on = false;
        hookIfFound(runtime, addr::kFnPlayerEngineSound, g_origPlayer, &playerEngine);
        hookIfFound(runtime, addr::kFnOtherEngineSound, g_origOther, &otherEngine);
        std::fprintf(stderr, "[timing] engine sounds below the 30 fps step: %s\n", g_on && g_origPlayer && g_origOther ? "on" : "off (SA_TIMING_ENGINE=0)");
    }
}

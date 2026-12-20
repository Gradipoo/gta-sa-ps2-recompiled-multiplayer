// Faster frames (graphics.draw_ahead, SA_PARDRAW): the drawing half of a frame runs on a second thread, on a copy of guest RAM,
// while the game thread runs the next tick. See sa_pardraw.cpp.
#pragma once

#include <string>

#include "ps2_runtime.h"
#include "runtime/ps2_side_executor.h"

namespace gtasa::pardraw
{
    void registerSettings();           // graphics.draw_ahead: a row only in a build that can do it
    std::string wanted();              // what SA_PARDRAW or the setting asks for: "" or "0" off, "auto" as the setting, "1", "verify", "sync"
    void install(PS2Runtime &runtime); // last of all hooks; nothing without the switch or the setting

    // the drawing thread's runtime: a pending flip is taken by that thread. False: not that runtime
    inline bool g_deferredRuns = false; // the game thread runs the calls drawing left for it, with its interrupts nested
    bool flipOnSideSlow(uint8_t *rdram);
    inline bool flipOnSide(uint8_t *rdram, PS2Runtime *runtime) { return (ps2IsSide(runtime) || g_deferredRuns) && flipOnSideSlow(rdram); }
    bool handsOver(); // the next frame will be handed over, as far as is known now
    inline bool g_out = false; // game thread: a frame was handed over and not taken back
    inline bool frameIsOut() { return g_out; }
    // the compare run: shows nothing
    inline bool muted(PS2Runtime *runtime) { return ps2IsSide(runtime) && g_ps2Side->muteKicks; }
}

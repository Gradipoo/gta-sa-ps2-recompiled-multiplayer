// [sa] Performance profiles for phones and tablets (docs/ANDROID.md "Speed on phones"), San Andreas' part: what Battery, Balanced and
// High set (settings keys of sa.ini) and the External frame generation preset. The levels and the pick for a device know no game:
// src/core/display/gpu_pick.h (the launcher's Setup uses them too). Plain C++ without the game, the settings registry or SDL, so
// tests/profile checks it on a computer (tools/profile_check.py). sa_profile.h applies them.
#pragma once

#include "core/display/gpu_pick.h"

#include <vector>

namespace gtasa::profile
{
    using namespace ::core::profile; // Level, Pick, name, recommend, isKnownLowEndGpu, startScale

    struct Value
    {
        const char *key; // a settings key (sa.ini)
        int value;
    };

    // The settings a profile sets; the same keys for every profile.
    const std::vector<Value> &values(Level level);

    // External frame generation / scaling (Display > External frame generation; docs/ANDROID.md "Using Lossless Scaling or
    // similar apps"): the settings that give a third-party screen-capture app the steadiest input. A fixed frame rate
    // (30 or 60, `cap`) on the panel's v-sync, none of the game's own in-between frames or upscaler, the original
    // resolution; `hideTouch` also turns the on-screen controls off (a gamepad plays; the top row stays).
    std::vector<Value> extFramegenValues(int cap, bool hideTouch);
}

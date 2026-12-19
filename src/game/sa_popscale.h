// [sa] What the population settings do to the game's numbers for people on foot (sa_population.cpp), apart from the hooks so that a headless
// test can run it (tools/popscale_check.py). Standard C++ only.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace gtasa::population
{
    struct PedScale
    {
        float amount;   // x the caps and the zone's group numbers
        float tries;    // calls of AddToPopulation per 1/30 s (realistic spawning's pacing)
        float distance; // x GenerationDistMultiplier while peds are made and removed
    };
    // `density` and `distance`: the settings as factors; `area`: CGame::currArea, 0 = outside (the test AddToPopulation itself makes before it
    // takes the interior's cap). Indoors everything is the game's own; `indoorPs2` false (SA_PED_INDOOR_PS2=0): the settings count there too.
    inline PedScale pedScale(float density, float distance, bool raiseTries, uint32_t area, bool indoorPs2)
    {
        if (area != 0u && indoorPs2)
            return {1.0f, 1.0f, 1.0f};
        return {density, raiseTries ? std::max(1.0f, density) : 1.0f, distance};
    }

    // One of the game's whole-number caps, scaled for the length of a call. `written` is what was put there last: a call that an EE
    // checkpoint cut short never puts the cap back, and the next one must not take the scaled number for the game's and scale it again.
    struct ScaledCount
    {
        int32_t base = 0, written = 0;
        bool have = false;
        uint32_t leftovers = 0; // how often a scaled number was found still standing

        // the number to write for the call, from the one that stands there
        int32_t enter(int32_t now, float k)
        {
            if (now <= 0 || now >= 1000) // switched off by the game (an interior's door sets 0), or nothing we know
            {
                have = false;
                return now;
            }
            if (!have || now != written)
                base = now;
            else if (written != base)
                ++leftovers;
            have = true;
            return written = static_cast<int32_t>(std::lround(static_cast<float>(base) * k));
        }
        // the number to write after the call: the game's, or what stands there when the game changed it meanwhile
        int32_t leave(int32_t now)
        {
            if (!have || now != written)
                return now;
            return written = base;
        }
    };
}

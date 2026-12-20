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

    // [sa] How far people on foot are kept and made (sa_population.cpp "far people"), as a factor on the game's distances. `distance`: the
    // Spawn distance setting; `draw`: the detail distance, which also is how far the game draws a person (60 units x it, RenderPedCB 0x291BF0).
    // `walk`: CPopulation::PedCreationDistMultiplier, 1..1.5 by the player's speed: the game multiplies by it once more.
    inline float pedRange(float distance, float draw, float walk)
    {
        return std::max(distance, draw / std::clamp(walk, 1.0f, 1.5f));
    }
    // The people beyond the old distance, as a share of the cap for those within it: less dense than near the player, since only the
    // part in view is filled, and never more than 0.6 caps: those who walk out of the near streets stay too, and every person costs time (on
    // the Strip 54 people instead of 29, 6% of a frame; with 1.25 caps 72).
    inline float farShare(float range, float distance)
    {
        const float k = range / std::max(distance, 0.01f);
        return k <= 1.0f ? 0.0f : std::min(0.6f, 0.55f * (k * k - 1.0f));
    }
    // What the generator is told of a count: in a call for the streets near the player nobody beyond the old distance, so that they take
    // no place there; in a call for the far streets those alone, against the cap x `share`.
    inline int countShown(int all, int far, bool farCall, float share)
    {
        const int f = std::clamp(far, 0, std::max(all, 0));
        return farCall ? static_cast<int>(std::ceil(static_cast<float>(f) / std::max(share, 0.01f))) : all - f;
    }
    // [sa] The police's own count. From three stars on AddToPopulation makes a policeman whenever there are fewer than the stars allow (CWanted
    // +0x19: 1, 3, 4, 6, 8, 10), and it puts him 42 to 50 units from the player whatever distances it was called with (0x1AA6D0). A call for
    // the far streets, shown only the few police far away, so added one near the player each time: 60 in 30 s at four stars. So every one of
    // them counts, wherever he is, and a call for the far streets makes none.
    inline int policeShown(int all, bool farCall) { return farCall ? std::max(all, 0) + 1000 : all; }
    // From this many stars on the game sends police on foot after the player (AddToPopulation 0x1AA5AC): they then go at the old distance, or
    // somebody far away who cannot get here would hold a place.
    constexpr int kHuntStars = 3;

    // [sa] A person far out comes and goes over kFarFadeMs of game time (the game: 16 frames in, 32 out). One step: `level` 0..255 moves
    // on and is what the next picture shows; `write` is the opacity to store for that, since the game still adds 16 (or takes 8) before it draws.
    constexpr float kFarFadeMs = 2500.0f;
    struct FadeStep
    {
        float level;
        int write;
    };
    inline FadeStep farFade(float level, bool out, float ms, float whole = kFarFadeMs)
    {
        const float d = 255.0f * std::clamp(ms, 0.0f, 200.0f) / whole, l = std::clamp(level + (out ? -d : d), 0.0f, 255.0f);
        return {l, l <= 0.0f ? 0 : std::clamp(static_cast<int>(l) + (out ? 8 : -16), 0, 255)};
    }

    // The opacity to store for somebody `left` units inside the distance people are drawn to: the last kEdge units fade him out.
    inline int edgeOpacity(float left)
    {
        constexpr float kEdge = 10.0f;
        return static_cast<int>(271.0f * std::clamp(left / kEdge, 0.0f, 1.0f)) - 16;
    }

    // [sa] The same for cars (sa_population.cpp "far cars"): x the game's distances for making cars in view (110 units), keeping them (120) and
    // drawing them at all (150). Up to a detail distance of 125% the Spawn distance alone, at 300% 1.8: made at 198 units, kept to 216.
    inline float carRange(float distance, float draw) { return std::max(distance, 1.0f + std::max(draw - 1.25f, 0.0f) * 0.457f); }
    // The cars beyond the old distance that take no place in the cap, as a share of it: the streets near the player keep their own number.
    constexpr float kFarCarShare = 0.4f;
    inline float carCapFactor(int far, float cap)
    {
        return cap > 0.5f ? 1.0f + std::min(static_cast<float>(std::max(far, 0)) / cap, kFarCarShare) : 1.0f;
    }
    constexpr float kCarFadeMs = 1500.0f; // a car passes sooner than a person
    // From this many stars on the car generator sends police cars (0x1C07B8): they come from the old distance.
    constexpr int kPoliceCarStars = 2;

    // [sa] Nobody is made in view near the player (53 units at 125%) while this share of the near cap is there: the far streets and those out of
    // view send the rest.
    constexpr float kNearEnough = 0.65f;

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

// [sa] When realistic spawning (sa_popspawn.cpp) asks the game again whether the map hides a car or a person, and how long one that
// was in view is held back from removal. Pure arithmetic, no game and no clock of its own: tests/popsight/check.cpp.
// The old rules count frames (8 and 150), so at 120 fps they asked four times as often and forgot four times as fast as at 30.
#pragma once

#include <cmath>
#include <cstdint>

namespace gtasa
{
namespace population
{
namespace sight
{
    constexpr uint32_t kReuseFrames = 8;                     // an answer is used again for this many frames ...
    constexpr double kReuseMs = kReuseFrames * 1000.0 / 30.0; // ... and this much game time: the same at 30 fps
    constexpr uint32_t kHoldFrames = 150;                    // seen in view: not removed for this many frames ...
    constexpr double kHoldMs = kHoldFrames * 1000.0 / 30.0;  // ... and this much game time (5 s)

    // Is an answer of this age too old? stepMs: this frame's game time (the frame nearest to kReuseMs asks). first: the answer is
    // the first since the entity came into view; it is used for half to all of the time, by pool slot, so that entities which came
    // into view together do not ask together from then on. Never sooner than the old rule's 8 frames, but for that first answer.
    inline bool answerDue(bool byTime, uint32_t ageFrames, double ageMs, double stepMs, int slot, bool first)
    {
        if (!byTime)
            return ageFrames >= kReuseFrames;
        double part = 1.0;
        if (first)
        {
            const double x = slot * 0.6180339887498949; // golden ratio: neighbouring slots land far apart
            part = 0.5 + 0.5 * (x - std::floor(x));
        }
        return ageFrames >= kReuseFrames * part && ageMs + stepMs * 0.5 >= kReuseMs * part;
    }

    // Seen in view this long ago: still held back from removal? By time never shorter than the old rule.
    inline bool heldInView(bool byTime, uint32_t ageFrames, double ageMs)
    {
        return ageFrames < kHoldFrames || (byTime && ageMs < kHoldMs);
    }

    // The 2D distance from the player under which PossiblyRemoveVehicle 0x1C5D80 does not remove a car for being far away: 120 x
    // GenerationDistMultiplier on the game's screen, 45 off it, 70 either way while the camera looks steeply down (0x1C5FE4: its
    // forward z below -0.9). 5 units less, because the car moved since our camera data were read.
    inline float carKeepDistance(bool onGameScreen, float camForwardZ, float genMult)
    {
        const float d = camForwardZ < -0.9f ? 70.0f : onGameScreen ? 120.0f * genMult : 45.0f;
        return d - 5.0f;
    }
}
}
}

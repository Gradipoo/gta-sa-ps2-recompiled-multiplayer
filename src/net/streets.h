// [sa fork] Whose game fills the streets where (sa_net_crowd.cpp chooseOwner). Players who are near each other share one traffic: the first of them
// makes it, the others make none. Every game works it out for every player from the same places, and must come to the same answer: when one
// takes a player for the leader who follows somebody else, nobody fills the streets there. So the part that remembers ("shares until it is
// farther away") is told by each player of themself (PlayerState::follows): who joins later knows it as well.
#pragma once

#include "net/protocol.h"

#include <cmath>
#include <cstdint>

namespace sa_net::streets
{
    // Metres between players who have one traffic. The game makes people only some 50 m around its player: who shared it from 55 to 110 m away
    // had 4 people around them instead of 20. Height counts more: who flies over the others does not make their streets.
    constexpr float kShareWithin = 42.0f, kShareUntil = 54.0f, kHeightCounts = 2.5f;
    // A part of a Crowd that was overtaken on its way: `time` and `last`, the newest had of that car or person, are on its owner's clock. Far
    // below, that clock was set anew.
    constexpr int32_t kClockAnewMs = 5000;
    inline bool overtaken(uint32_t time, uint32_t last)
    {
        const int32_t ahead = static_cast<int32_t>(time - last);
        return ahead <= 0 && ahead > -kClockAnewMs;
    }
    // What a copy lost here and its owner has not said yet: the hits are on their way. Taken off the owner's word meanwhile, or who is shot
    // quickly is whole again after each bullet. An owner who takes no notice of them (a mission protects that person) has the last word.
    struct Unsaid
    {
        float lost = 0;
        double until = 0;
        void hurt(float by, double now, double waitMs) { lost = (now < until ? lost : 0) + by, until = now + waitMs; }
        void told(float was, float is) { lost = is < was ? std::fmax(0.0f, lost - (was - is)) : lost; } // the owner's word went down
        float left(float health, double now) const { return now < until ? health - lost : health; }
    };
    struct Seat
    {
        bool here = false, wanted = false, still = false; // still: its game makes nobody now (the pause menu, a race)
        uint8_t area = 0;
        float pos[3] = {};
        bool job = false; // on a side job: a taxi's fares are people of its own game's streets, not copies
    };
    // with[p]: whose traffic player p shares, -1: p's own game makes it (or nobody is there). Going in: what p said last.
    // Wanted players come first (shared police: the police after a player are made by that player's game), then who is on a side job, then the lower number.
    inline void choose(const Seat (&seats)[kMaxPlayers], int (&with)[kMaxPlayers])
    {
        int order[kMaxPlayers], count = 0, now[kMaxPlayers];
        bool leads[kMaxPlayers] = {};
        const auto rank = [](const Seat &s) { return s.wanted ? 0 : s.job ? 1 : 2; };
        for (const int r : {0, 1, 2})
            for (int p = 0; p < kMaxPlayers; ++p)
                if (seats[p].here && rank(seats[p]) == r)
                    order[count++] = p;
        for (int &q : now)
            q = -1;
        for (int k = 0; k < count; ++k)
        {
            const int p = order[k];
            if (seats[p].still)
                continue;
            leads[p] = true;
            for (int j = 0; j < k && leads[p]; ++j)
            {
                const int q = order[j];
                if (!leads[q] || seats[p].area != seats[q].area)
                    continue;
                const float *x = seats[p].pos, *y = seats[q].pos;
                if (std::hypot(x[0] - y[0], x[1] - y[1], kHeightCounts * (x[2] - y[2])) < (with[p] == q ? kShareUntil : kShareWithin))
                    leads[p] = false, now[p] = q;
            }
        }
        for (int p = 0; p < kMaxPlayers; ++p)
            with[p] = now[p];
    }
}

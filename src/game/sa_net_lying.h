// [sa fork] The copies of players who were thrown off their feet in their own game (sa_net.cpp layDown): they fly through the air as that player does,
// and the game would answer that with a fall of its own, on their feet. sa_trainer.cpp's event hook leaves that event out for them. Game thread.
#pragma once

#include "game/sa_addr.h"
#include "net/protocol.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <vector>

namespace gtasa::net::lying
{
    inline uint32_t g_peds[sa_net::kMaxPlayers] = {}; // addresses, by player; 0: none
    inline std::vector<uint32_t> g_people;            // the copies of the streets that lie there now, as of this frame
    // the events that would take it out of what it shows: in the air, in the water
    inline bool unwanted(uint32_t vtable)
    {
        return vtable == addr::kInAirEventVtbl || vtable == addr::kInWaterEventVtbl;
    }
    inline bool is(uint32_t ped) { return ped && (std::find(std::begin(g_peds), std::end(g_peds), ped) != std::end(g_peds) || std::find(g_people.begin(), g_people.end(), ped) != g_people.end()); }
}

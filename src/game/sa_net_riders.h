// [sa fork] The game's own people in a car another player sits in: recruited friends, a mission's passengers, and whoever drives when the player only
// rides along (a taxi, a story character). The shared streets leave a player's own car out, so each game tells of it here: a body per change and
// every few seconds, over sa_coop_bridge. The passengers of the streets' cars travel here too (sa_net_crowd).
// The others seat copies in their copy of that car; nothing can hurt these, their own game decides.
#pragma once

#include "net/protocol.h"

#include <cstdint>
#include <vector>

namespace gtasa::net::riders
{
    using Body = std::vector<uint8_t>;
    // once a frame while connected. `players`: the script handles of the people here that stand for players; `cars`: per player the copy of their car, 0: none
    void frame(int own, const int32_t (&players)[sa_net::kMaxPlayers], const int32_t (&cars)[sa_net::kMaxPlayers], double now, std::vector<Body> &out);
    void heard(int from, const Body &b);
    void carGoes(int32_t car); // just before a copy of a player's car is deleted or stands alone: they go first
    void forget(int player);   // -1: everybody
    void worldGone();
}

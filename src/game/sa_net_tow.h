// [sa fork] Multiplayer: trailers and towed cars. The cab and what it pulls are two vehicles, told of by two ways with their own delays, so
// a friend's trailer trailed metres behind the cab or stood inside it. The game that owns both says which vehicle pulls which and where they
// are joined; the others keep the trailer's own direction and put it on the hook of the cab as they show it. A copy that this player hooks up, or
// whose cab they take, becomes this game's. The bodies ride the look messages (sa_coop_bridge.cpp type 25). Game thread.
#pragma once

#include "net/protocol.h"

#include <cstdint>
#include <string>
#include <vector>

namespace gtasa::net::tow
{
    using Body = std::vector<uint8_t>;
    constexpr uint8_t kTow = 3; // the first byte of a body (sa_net_carlook.h has 1 and 2)

    void tell(double now, std::vector<Body> &out);
    void heard(int from, const Body &b, double now);
    // once a frame, after every copy got its place; `cars`: the copies of the cars the other players drive, 0: none
    void place(const int32_t (&cars)[sa_net::kMaxPlayers], double now);
    void forget(int player); // -1: everybody
    std::string report();    // for `net`: links told and heard, the copies held on a hook, how far the last ones were moved for it
}

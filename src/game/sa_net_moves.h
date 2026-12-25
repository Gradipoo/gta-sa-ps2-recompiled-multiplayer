// [sa fork] Multiplayer: what moves on the vehicle a player drives, besides wheels and doors: nitro flames, the fork / bed / ramp / ladder the
// second stick moves, a tank's or fire engine's turret, an aircraft's landing gear, the flash of its guns, and the water of a fire engine or a SWAT
// tank. Pictures only: nothing is hit or pushed by a copy's; but the water is the game's own, so it does here what water does. The bodies ride the look messages (sa_coop_bridge.cpp type 25). Game thread.
#pragma once

#include "net/protocol.h"

#include <cstdint>
#include <string>
#include <vector>

class PS2Runtime;

namespace gtasa::net::moves
{
    using Body = std::vector<uint8_t>;
    constexpr uint8_t kMoves = 4; // the first byte of a body (sa_net_carlook.h has 1 and 2, sa_net_tow.h 3)

    void install(PS2Runtime &runtime);
    void tell(double now, std::vector<Body> &out);
    void heard(int from, const Body &b, double now);
    // once a frame, after the copies got their place; `cars`: the copies of the cars the other players drive, 0: none
    void show(const int32_t (&cars)[sa_net::kMaxPlayers], double now);
    void forget(int player); // -1: everybody
    bool gearUp(uint32_t veh); // an aircraft whose wheels are folded away: the game counts them as lost
    std::string report(const int32_t (&cars)[sa_net::kMaxPlayers]);
}

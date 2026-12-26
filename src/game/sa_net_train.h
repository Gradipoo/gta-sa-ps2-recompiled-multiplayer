// [sa fork] Multiplayer: the trains and trams. The game makes one at random near its own player, so two friends at the same crossing saw different
// ones. Now the player with the lowest number of those who are near each other has them made, everybody tells of the trains of their own game, and the
// others show those as trains without a driver, which are kept where their owner has them. Who drives one away has it from then on. The bodies are of their own type (sa_coop_bridge.cpp
// kTrain). Game thread.
#pragma once

#include "net/protocol.h"

#include <cstdint>
#include <string>
#include <vector>

namespace gtasa::net::train
{
    using Body = std::vector<uint8_t>;
    struct Player // as this frame knows them
    {
        bool here = false, still = false; // still: its game stands still (the pause menu)
        float pos[3] = {};
        uint8_t area = 0;
    };
    // once a frame while connected: shows the others' trains, and tells of this game's
    void frame(int own, const Player (&players)[sa_net::kMaxPlayers], double now, std::vector<Body> &out);
    void heard(int from, const Body &b, double now);
    void forget(int player); // -1: everybody, and the game makes its own again
    std::string report();    // for `net`: trains told and shown, times one was put back in its place
}

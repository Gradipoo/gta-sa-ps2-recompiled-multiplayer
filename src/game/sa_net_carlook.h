// [sa fork] Multiplayer: how a car looks, on its copies in the other games: the four colours, the paint job, the parts of the mod shops, and for a
// car of the streets its dents, lights and tyres (those of the car a player drives travel by themselves, sa_coop_bridge.cpp). The car a player
// drives is named by the player; one that stands or drives in the streets by its number there (sa_net_crowd.h), so that it keeps its look when
// the driver gets out, and when another player takes it. Only cars that differ from a plain one are told of, on a change and every few seconds.
// The bodies ride the co-op events (type 25). Game thread.
#pragma once

#include "net/protocol.h"

#include <cstdint>
#include <vector>

namespace gtasa::net::carlook
{
    using Body = std::vector<uint8_t>;
    constexpr uint8_t kLook = 1, kTyre = 2; // the first byte of a body: a car's look; a copy's tyre that was shot

    struct Damage // what CDamageManager keeps, as NetCar's (sa_puppet.h)
    {
        bool known = false;
        uint8_t wheels[4] = {}, doors[6] = {};
        uint32_t lights = 0, panels = 0;
        bool operator==(const Damage &o) const;
        bool any() const;
    };
    bool hasDamage(uint32_t veh); // cars have it, not bikes, boats, trains
    bool hasTyres(uint32_t veh); // cars and bikes: what damageOf tells of a bike is its two tyres (wheels 0 and 1)
    Damage damageOf(uint32_t veh);
    struct Matching // one copy: what was tried on it
    {
        int32_t car = 0;
        uint8_t want[17] = {}, tries[17] = {};
        double next = 0;
    };
    // the game's own way (doors and panels change their models, tyres their state), a few commands at a time, each component tried at most twice
    void match(Matching &m, int32_t car, const Damage &want, double now);

    struct Theirs // another player at the wheel
    {
        int32_t car = 0; // the copy of their car here, 0: none
    };
    // once a frame while connected; `out`: what to tell everybody
    void frame(int own, const Theirs (&theirs)[sa_net::kMaxPlayers], double now, std::vector<Body> &out);
    // each frame, before match: a tyre of the car another player drives, shot on its copy here; its driver is told. `is`: what the driver last said;
    // `open`: the two can hurt each other, else the copy is mended and nobody is told
    void shotDriven(int player, int32_t car, bool open, Damage &is, std::vector<Body> &out);
    // the car this player sits in, if it is this game's: driven by the player, or by one of the game's own people. 0: none, or another player's
    uint32_t ownRide();
    void heard(int from, const Body &b, bool open);
    void forget(int player); // -1: everybody
}

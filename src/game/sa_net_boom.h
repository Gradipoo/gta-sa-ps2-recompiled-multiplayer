// [sa] Multiplayer's thrown and fired things: rockets, grenades, satchels, and what they blow up. Whoever throws one has the real thing; the
// others get a copy that flies the same way and never blows up by itself. Where and when it blows up is told by the thrower's game, and shown
// here without doing harm: what a blast costs is worked out once, in the thrower's game, like a bullet (sa_net_crowd.h, hurtGhost). Game thread.
#pragma once

#include "net/things.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class PS2Runtime;

namespace gtasa::net::boom
{
    struct Thrower // another player as this game has them
    {
        bool here = false;
        int32_t ped = 0; // the script handle of their person here, 0: none now
        float pos[3] = {};
    };
    struct Names // what a satchel sticks to has another address in every game
    {
        std::function<bool(uint32_t entity, sa_net::things::Thing &)> of; // sets `what` and `which`; false: part of the world
        std::function<uint32_t(const sa_net::things::Thing &)> find;      // the address here, 0: not (yet) there
    };

    void install(PS2Runtime &runtime);
    // what this player (`ped`: the address) has thrown and blown up since the last frame, for everybody
    std::vector<sa_net::ModEvent> newsOfOwn(uint32_t ped, const Names &names, double now);
    void showTheirs(const Thrower from[sa_net::kMaxPlayers], const std::vector<sa_net::ModEvent> &events, const Names &names, const float me[3], double now);
    // [sa fork] The fires on the ground around this player (of a flamethrower, of a Molotov once they spread, of a mission): a body when it is time to
    // tell of them, `others`: where the other players are. The others see them, and they burn nobody there: whom a fire hurts is worked out where it
    // is real, like a blast. What burns a person or a car is not among them, those have flames of their own.
    std::vector<uint8_t> tellFires(const std::vector<sa_net::things::Fire> &others, double now);
    void firesHeard(int from, const std::vector<uint8_t> &body, double now);
    void silent(uint32_t car); // [sa fork] this car (address) is a wreck already: it becomes one in this frame or the next, without the explosion
    bool anyCopies();
    void forgetThings(); // also the end of a session
    // tests (`net trace`): every thing in flight or lying there, and every explosion, as this game has them
    std::string report();
}

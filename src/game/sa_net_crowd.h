// [sa] Multiplayer: the same cars and people in the streets (docs/MULTIPLAYER.md "The streets").
//
// Every car and person belongs to the one game that made it: that game drives it, walks it and decides when it dies. It tells the others
// where it is (a Crowd message, about 15 a second), and they show a copy. Of players who are near each other only the one with the lowest
// number lets its game make new ones (makesOwn), so there is one traffic and not two on top of each other; who is alone has his own.
// What a player does to a copy - shoots it, gets into it - goes to the owner as an event: damage, or "I have taken it".
// Game thread, called by sa_net.cpp once a frame; makesOwn() from the game's own population code (sa_population.cpp).
#pragma once

#include "net/protocol.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gtasa::net::crowd
{
    constexpr uint32_t kOwnEvents = 256; // event numbers below this are the game's own, a mod cannot send or see them
    enum : uint32_t { kEventHurt = 1, kEventTaken = 2, kEventMap = 3, kEventHit = 4, kEventKilled = 5 }; // value 0: the owner's number for it (hurt: value 1 how much); map: mapmods::mapSum();
    // hit: this player's own body lost value 0 and their car value 1 (kCarGone: it blew up); killed: to all, by player value 0
    constexpr uint32_t kCarGone = 5000;

    struct Around
    {
        int own;                           // this player's number
        bool connected;
        const sa_net::PlayerState &me;
        const bool *seen;                  // per player
        const sa_net::PlayerState *others; // per player
        const int32_t *ghosts;             // the script handles of the people and cars that stand for players
        size_t ghostCount;
        bool enterPressed;                 // the "enter a car" button went down
        double now;
    };
    // One frame: takes what arrived, shows it; `send`: this game's cars and people when it is time for them. Returns the events to send.
    std::vector<sa_net::ModEvent> update(const Around &at, const std::vector<sa_net::CrowdPart> &parts, const std::vector<sa_net::ModEvent> &events,
                                         std::vector<sa_net::CrowdOne> &send);
    bool makesOwn();      // false: another player's game fills the streets here
    bool copiesLeft();          // copies are still in the world or being made
    void worldGone();        // the world they stood in is gone
    std::string report(); // for `net`: " streets=own|shared mine=N copies=N"
}

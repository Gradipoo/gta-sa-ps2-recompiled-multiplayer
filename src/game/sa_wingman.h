// [sa] Wingman: hype your buddy in front of someone on the street (online co-op mod; docs/mods/wingman.md).
//
// Face another CJ and press the Wingman key (Y): he gets "Player 1 wants to be your wingman: press Y". When he joins, the pair turns
// to the nearest person in front of him and plays three rounds of call and answer on the beat: the wingman calls a hype move with the
// move stick, the star answers with the matching pose, and the person reacts after every round. A good score makes them the star's
// fan for a minute (they follow only him), a perfect one brings a friend, a bad one gets both CJs slapped (15 health each; a CJ at 25
// or less can be knocked out for good), and a slap starts or heats up a CJ Trash Talk feud between the two.
//
// The same key facing somebody on the street (nobody else needed, offline too): they join this player's group and follow until the key
// is pressed at them again (recruitAnswer; net::crowd::recruit makes somebody of another player's streets this game's first).
//
// Its own mod, separate from the emotes mod: the mod folder `wingman` (examples/mods/wingman), off until its Enabled setting is on.
// The host's switch and settings count for the whole game (sa_coopmods.h): joiners need nothing installed, and a change reaches
// everyone already in the game. Each CJ's own game judges its own presses (lag never costs a point); the person's owner (the shared
// world's rule: whoever owns a ped moves it) scores the rounds and gives the verdict. Rules and wire: sa_wingman_core.h. Network:
// co-op message type 14 (sa_net.cpp). Works on its own; with the emotes mod also on, cheers and point-and-laughs of other CJs near
// count as backup and heckles, a rival gang member's slap is a step of that gang's heat, a cop's wave-off counts as a provocation.
// Control channel: `wingman [status] | invite ID | join | press perfect|bad|auto | leave | taste | force on|off|auto | health N`.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace gtasa::wingman
{
    void install(); // main thread, after net::install, emotes::install and trashtalk::install

    bool enabled(); // the mod runs on this game (any thread): offline or hosting its own switch, joined the host's

    // ---- the network layer (sa_net.cpp, its thread, its lock held) ----
    struct NetPlayer
    {
        bool active = false, inVehicle = false;
        float x = 0, y = 0, z = 0, health = 0;
        int puppet = -1; // the player's puppet on this game (-1: none, or this game's own player)
    };
    using Packet = std::vector<uint8_t>;
    // every tick: who is where; `out` gets the bodies to send (a joiner: to the host; the host: to every joiner)
    void netTick(bool online, bool host, int myId, const NetPlayer (&players)[8], std::vector<Packet> &out);
    // a body of type 14 from player `from` (the host also relays it while its mod is on, see sa_net.cpp)
    void netReceived(int from, const uint8_t *body, size_t n);
}

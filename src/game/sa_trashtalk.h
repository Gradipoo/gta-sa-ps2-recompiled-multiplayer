// [sa] CJ Trash Talk: a goofy social mod for online co-op (docs/TRASH_TALK.md).
//
// Near another CJ, the taunt key (T) makes your CJ throw a gesture and a line of the game's own speech at them. They can fire
// back. Every comeback turns up the heat, and a third or fourth CJ joining in turns it up faster; at the top the talk becomes a
// fistfight (fists only, in a ring). A CJ who steps into the ring jumps in; one who stays outside it hypes the crowd. Bystanders stop to watch, then gather around the ring, cheer, film it on a camera or run.
//
// Off unless the mod folder `trash-talk` is enabled and its "Enabled" setting is on, on the HOST's game: the host decides for the
// session (like its time and weather), so joiners need nothing installed. Off, the game sends no new messages and does nothing.
// Sync: one new co-op message type (12, sa_net.cpp) that older games ignore. The host is the referee (heat, the fight, who
// is out, who won: sa_trashtalk_core.h); every game plays what the host decided. Bystanders keep their shared-world owner and
// id (sa_networld.h), so the same one cheers, films or runs on every screen. Nothing is ever spawned and nothing is saved.
// Control channel: `trashtalk` (status), `trashtalk taunt ID`, `trashtalk hype`, `trashtalk force on|off|auto` (tests), `trashtalk punch on|off`.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace gtasa::trashtalk
{
    void install(); // main thread, after net::install and networld::install

    // [sa] Wingman (sa_wingman.h): ask the host's referee for a taunt of this game's CJ at player `to`, exactly as the taunt key does
    // (nothing when the session has Trash Talk off). Game thread.
    void requestTaunt(int to);

    // a co-op player as the network layer knows them this tick (index = player id; this game's own included)
    struct NetPlayer
    {
        bool active = false, inVehicle = false;
        float x = 0, y = 0, z = 0, health = 0;
        uint16_t buttons = 0; // puppet::Button bits of their pad
        int puppet = -1;      // their puppet on this game (-1: this game's own CJ, or none yet)
    };
    using Packet = std::vector<uint8_t>; // the body of a co-op message of type 12 (after the header)

    // Network thread, every tick (sa_net.cpp). toHost: to send to the host (a joiner); toAll: to send to every joiner (the host).
    void netTick(bool online, bool host, int myId, const NetPlayer (&players)[8] /* kMaxPlayers in the core header and sa_net.cpp */, std::vector<Packet> &toHost, std::vector<Packet> &toAll);
    // Network thread: a message of type 12 from player `from` (the host only hears joiners; a joiner only the host)
    void netReceived(int from, const uint8_t *body, size_t n);
}

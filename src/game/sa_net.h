// [sa] Online co-op (phase 2 of the online co-op plan): up to 10 players over UDP, one of them hosting.
//
// Every player plays their own CJ on their own machine; the others appear there as puppets (sa_puppet.h). Each machine
// sends its CJ's state about 30 times a second: position, controller, camera heading, health, and a look version; the
// whole look (clothes description, fat, muscle, starting character) goes out once a second and whenever it changes. The
// host relays what each client sends to the other clients. Packets carry whole state, so a lost one is replaced by the next.
// Not yet synced: vehicles, NPCs, damage between players, missions.
// Control channel: `net host [PORT] [CHARACTER]`, `net join ADDRESS[:PORT] [CHARACTER]`, `net leave`, `net status`.
#pragma once

namespace gtasa::net
{
    void install(); // main thread, after puppet::install
}

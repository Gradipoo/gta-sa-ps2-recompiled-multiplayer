// [sa] Online co-op (phase 2 of the online co-op plan): up to 8 players over UDP, one of them hosting.
//
// Every player plays their own CJ on their own machine; the others appear there as puppets (sa_puppet.h). Each machine
// sends its CJ's state about 30 times a second: position, controller, camera heading, health, and a look version; the
// whole look (clothes description, fat, muscle, starting character) goes out once a second and whenever it changes. The
// host relays what each client sends to the other clients. Packets carry whole state, so a lost one is replaced by the next.
// Cars, their radio and damage, the shared world (sa_networld.h) and health are synced too. [sa] Story missions: type 18 (sa_coopstory.h), the host's story for everyone.
// [sa] Message type 12 carries CJ Trash Talk (sa_trashtalk.h), sent only while the host has that mod on.
// [sa] Type 13 the emotes mod (sa_emotes.h), 14 Wingman (sa_wingman.h), 15 the host's list of co-op mods (sa_coopmods.h): the host's
// switches count for everyone in the game.
// Connecting needs no server and no router settings: the host's game asks the router to open its port (UPnP, NAT-PMP,
// PCP; sa_portmap.h) and shows a join code, which is the host's public address and port in 10 letters. Players on the
// same network find the game by themselves (a broadcast), with or without the code.
// Control channel: `net host [PORT] [CHARACTER]`, `net join CODE|local|ADDRESS[:PORT] [CHARACTER]`, `net leave`, `net status`.
// The in-game menu's Play online page uses the functions below.
#pragma once

#include <cstdint>
#include <string>

namespace gtasa::net
{
    void install(); // main thread, after puppet::install

    struct Status
    {
        bool running = false, hosting = false, joined = false;
        int myId = -1, others = 0;
        std::string code; // hosting: the join code once the router opened the port
        std::string note; // one sentence about the connection for the player
    };
    Status status();
    // each returns "ok ..." or "error <sentence>"; none blocks
    std::string host();
    std::string joinCode(const std::string &code);
    std::string joinLocal();
    void leave();
    int character();        // the starting look used when hosting or joining (puppet::characters())
    void setCharacter(int c);
    // [sa] the pad's buttons as the game will read them (active low): a passenger in another player's car has the radio buttons
    // (D-pad up / down, which the mouse wheel also presses) held back, so only the driver changes the station (sa_controls.cpp)
    void padFilter(uint16_t &buttons, uint16_t up, uint16_t down);
}

// [sa fork] The Open map mod: every part of the map the story still keeps closed is open, in single player and online. The mod is a
// folder with a settings page (examples/mods/open-map, docs/mods/open-map.md); this file is its switch. What opening means (no police
// for being there, no roadblocks, nothing written into the story or a save) is sa_net_map.h's, shared with multiplayer's rule "Whole
// map open".
// Who decides: alone and as the host, the mod or, online, the host's rule; as a guest, the host's rule alone. A host with the mod on
// sends the rule as on, so there is no message of its own.
// Control channel: `openmap` (status), `openmap force on|off|auto` (tests: whatever the mod's setting says).
#pragma once

#include <string>

namespace gtasa::openmap
{
    struct Situation
    {
        bool guest = false;     // in somebody else's game, or looking for it after the line was lost
        bool rule = false;      // "Whole map open" of the running session
        bool ownMission = false; // a mission of this player's own story runs (not the lock that keeps missions from starting online)
        bool mod = false;       // this player's Open map mod is on
    };
    // The rule stops for a mission of the own story, as before the mod; whoever switches the mod on wants the map open in missions too.
    constexpr bool mapOpen(const Situation &s) { return (s.rule && !s.ownMission) || (s.mod && !s.guest); }

    bool on();        // the mod's switch (any thread)
    bool installed(); // its folder is there and enabled in the mod list
    bool flip(bool want, std::string &why);
    void install(); // main thread, before net::install
}

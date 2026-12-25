// [sa fork] Our co-op mods on upstream's multiplayer (upstream merge, step 3). CJ Trash Talk (sa_trashtalk.h), Emotes (sa_emotes.h),
// Wingman (sa_wingman.h) and the host's co-op mod switches (sa_coopmods.h) were written for our old network (src/game/coop_legacy/):
// each hands over whole messages of a few dozen bytes ("bodies", our old message types 12 to 15) and takes the others'. Here those
// bodies ride upstream's mod events (net/protocol.h ModEvent: they always arrive, in order; the host passes a guest's on): one body
// is one or more events of the id kEventBase + its old type, 56 bytes each. No change to upstream's protocol.
//
// Where the mods asked our old puppets and shared streets (sa_puppet.h, sa_networld.h, out of the build), this file answers from
// upstream's: a player's puppet is that player's ghost (sa_net.cpp), a street person's copy is sa_net_crowd's (its sharedName()).
// Game thread, from sa_net.cpp's frame.
#pragma once

#include "net/protocol.h"
#include "net/standing.h"

#include <cstdint>

class PS2Runtime;
#include <vector>

namespace gtasa::net::coop
{
    constexpr uint32_t kEventBase = 0x53464300u; // "SFC" << 8: + our old message type (12 Trash Talk, 13 Emotes, 14 Wingman, 15 the mod list)
    // how an event waits while this game stands still (net/standing.h)
    sa_net::Standing::Kind waits(const sa_net::ModEvent &e, bool &firstPart, uint16_t &sub);
    inline bool isCoopEvent(uint32_t id) { return id >= kEventBase + 1 && id <= kEventBase + 31; }

    // a player as this frame knows them (index = player id; this game's own included)
    struct Seat
    {
        bool here = false;      // in the game and heard from
        bool inVehicle = false;
        float x = 0, y = 0, z = 0, health = 0;
        bool firing = false;    // their attack button (a punch on foot)
        int32_t ped = 0, car = 0; // the ghost's script handles on this game (0: none, or this game's own player)
        uint8_t area = 0;       // the interior (0: outside)
        bool still = false;     // their game stands still: the pause menu, a loading screen
        bool down = false;      // dead or arrested: the hospital or the police station comes next
        bool open = false;      // this player and they can hurt each other: the host's rule, or a fight against each other
        int32_t body = 0;       // their person here, also at the wheel (`ped` is 0 then): it wears their clothes
        bool member = false;    // in the session, also while nothing is heard of them (`here` is false then)
    };
    // `in`: hosting or joined; `own`: this game's player id. `arrived`: the coop events that came this frame. `send`: what to send.
    void frame(bool in, int own, const Seat (&seats)[sa_net::kMaxPlayers], const std::vector<sa_net::ModEvent> &arrived, std::vector<sa_net::ModEvent> &send);

    // for the puppet / street answers (game thread): a player's ghost on foot, its seat, this game's id (-1: not in a game)
    int32_t ghostPedOf(int player);
    const Seat &seatOf(int player);
    int ownId();
    std::vector<sa_net::ModEvent> modNamesFor(uint8_t player); // sa_net_modnames.h, to who has just come

    // ---- Story together (plan step 4) ----
    // The host's choice (Gameplay > Online co-op > Story together, coop.story_together / SA_NET_STORY=1, off by default): the host's
    // story missions stay open while connected and the group plays them (sa_coopstory: toasts, joiners put beside the host, cutscene
    // skip vote, "mission passed" for all). Without it upstream's rule stands: no missions while connected. A joiner's own story is
    // always held (upstream's mission lock). RetroAchievements are already off in any multiplayer game (sa_net startSession).
    void registerSettings(); // main thread, with the other settings
    void install(PS2Runtime &runtime); // the script hook sa_coopstory watches missions and cutscenes through (game thread)
    bool storyTogether();    // this game hosts with Story together on (any thread)
    bool storyWanted();      // the switch, also before this game hosts (any thread)

    // the parts of a body (exposed for tests): one ModEvent each
    std::vector<sa_net::ModEvent> split(uint8_t type, uint16_t seq, const std::vector<uint8_t> &body, uint8_t to);
}

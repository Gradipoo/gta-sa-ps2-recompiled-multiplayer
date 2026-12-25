// [sa fork] The copies of other players and of the people their games own do nothing of their own accord. The game tells everybody of what happens
// around them (a shot heard, a fire, a fight, a threat), and who reacts to that does nothing else: a reaction comes before every order, so a copy near
// a fight fled on the spot and showed no step, no aim, no shot and no throw, and the orders filled its list of 16 events, which is why it lasted.
// sa_trainer.cpp's event hook leaves those events out for them. Game thread.
#pragma once

#include "util/env.h"
#include "game/sa_net_world.h"
#include "game/sa_trainer.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <unordered_map>
#include <unordered_set>

namespace gtasa::net::calm
{
    using world::rd32;
    inline uint32_t g_players[sa_net::kMaxPlayers] = {}; // addresses, by player; 0: none
    inline std::unordered_set<uint32_t> g_people;        // the copies of the streets, as of this frame
    inline uint32_t g_refused = 0, g_freed = 0, g_tidied = 0;

    // The number of an event: one of the first functions of its table is "return this number" (li v0, N beside jr ra). 0: not known
    inline uint32_t typeOf(uint32_t event)
    {
        static std::unordered_map<uint32_t, uint32_t> known; // by the table
        const uint32_t vtable = sa_guest::inRam(event, 8u) ? rd32(event) : 0;
        if (!sa_guest::inRam(vtable, 0x20u) || vtable & 3u)
            return 0;
        const auto [it, fresh] = known.try_emplace(vtable, 0u);
        for (uint32_t k = 0; fresh && k < 8 && !it->second; ++k)
            if (const uint32_t fn = rd32(vtable + 4 * k); sa_guest::inRam(fn, 8u) && !(fn & 3u))
                for (uint32_t w = 0; w < 2 && !it->second; ++w)
                    if (const uint32_t is = rd32(fn + 4 * w), other = rd32(fn + 4 * (1 - w)); (is >> 16 == 0x2402u || is >> 16 == 0x3402u) && other == 0x03E00008u)
                        it->second = is & 0xFFFFu;
        return it->second;
    }
    // Dragged out, thrown off a bike, hurt (a car that runs it over as well), dead, a script's order, in the air, its vehicle destroyed: what happens to
    // it, not what it thinks of it. What it bumps into (0 to 6) is not among them: beside a car it would walk around it
    inline bool wanted(uint32_t type) { return (type >= 7 && type <= 10) || (type >= 32 && type <= 35) || type == 66; }
    inline bool is(uint32_t ped) { return ped && (std::find(std::begin(g_players), std::end(g_players), ped) != std::end(g_players) || g_people.count(ped)); }
    inline bool refuses(uint32_t ped, uint32_t event)
    {
        if (!is(ped))
            return false;
        const uint32_t type = typeOf(event);
        static const bool log = sa_env::is1("SA_NET_CALMLOG");
        if (log)
            std::fprintf(stderr, "[calm] %x event %u table %x %s\n", ped, type, rd32(event), wanted(type) ? "in" : "out");
        if (wanted(type))
            return false;
        return ++g_refused, true;
    }

    // The game throws out what is over only after it has answered something. A copy that is shot at while its player is safe keeps the hurts, which
    // nobody answers: with 16 of them no order got in any more, and it stood there for good
    inline void tidy(uint32_t ped, double now)
    {
        constexpr uint32_t kFnThrowOut = 0x003EDDC0u, kFnCloseGaps = 0x003EDD20u; // CEventGroup: what is not valid any more (1: but no script order); the empty places
        static std::unordered_map<uint32_t, double> next; // by address
        const uint32_t intel = rd32(ped + world::a::kPedIntelligence), group = intel + world::a::kIntelEventGroup;
        if (!intel || rd32(group + 8u) < 3u)
            return;
        if (next.size() > 300)
            next.clear();
        double &at = next[ped];
        if (now < at && at - now < 1000.0)
            return;
        at = now + 200.0, ++g_tidied;
        trainer::postGuest([ped, intel, group](uint32_t, uint32_t, int stage) {
            trainer::GuestStep step;
            if (stage > 1 || rd32(ped + world::a::kPedIntelligence) != intel || rd32(group + 4u) != ped)
                return step;
            step.done = false, step.addr = stage ? kFnCloseGaps : kFnThrowOut, step.a[0] = group, step.a[1] = stage ? 0u : 1u;
            return step;
        });
    }

    // A player's copy that this game has thrown over (an explosion) while its player stands: up again. `at`: since when, the caller's
    inline bool standUp(int32_t handle, bool fell, double &at, double now)
    {
        constexpr uint16_t kClearNow = 0x0792;
        constexpr double kNewsMs = 400.0; // so long the word that the player fell as well may take
        if (!fell)
            return at = 0, false;
        if (!at)
            at = now;
        if (now - at < kNewsMs)
            return false;
        return at = now + 600.0, world::run(kClearNow, {world::Arg::integer(handle)}), true;
    }

    // One that reacts already (it was made a moment before it was known here, or a co-op mod has let it go): all of it is taken from it, once
    inline void free(int32_t handle, uint32_t ped, bool falls, double now)
    {
        constexpr uint16_t kClearNow = 0x0792;
        tidy(ped, now);
        static std::unordered_map<uint32_t, double> since; // by address
        const uint32_t intel = rd32(ped + world::a::kPedIntelligence), reacts = intel ? rd32(intel + world::n::kIntelTasks + 8u) : 0;
        if (!reacts || falls)
            return void(since.erase(ped));
        if (since.size() > 300)
            since.clear();
        const auto [it, fresh] = since.try_emplace(ped, now);
        if (fresh || now - it->second < 400.0)
            return;
        static const bool log = sa_env::is1("SA_NET_CALMLOG");
        if (log)
            std::fprintf(stderr, "[calm] %x freed from %x\n", ped, sa_guest::inRam(reacts, 4u) ? rd32(reacts) : 0);
        it->second = now + 600.0; // not again before that
        ++g_freed, world::run(kClearNow, {world::Arg::integer(handle)});
    }
}

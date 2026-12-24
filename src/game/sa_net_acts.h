// [sa fork] What the game's scripts have a player do (net/acts.h), on the others' copy of them. The things they hold meanwhile (a burger, a can,
// the weights) are not shown. Over sa_coop_bridge's "gear" message, on a change and every few seconds. Game thread.
#pragma once

#include "game/sa_keygen.h"
#include "game/sa_net_world.h"
#include "net/acts.h"
#include "util/env.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace gtasa::net::acts
{
    using sa_guest::rd32;
    using sa_net::acts::Act, sa_net::acts::How, sa_net::acts::kActs, sa_net::acts::Now;
    enum : uint16_t { kAskAnims = 0x04ED, kHasAnims = 0x04EE, kAnimsDone = 0x04EF };
    constexpr uint32_t kTaskAnimName = 0x10u; // as in sa_net_pose.h
    constexpr double kLateMs = 1500.0;        // one that plays once is not begun later than this
    constexpr double kKeepMs = 30000.0;       // a block nobody needed this long goes

    // this player's; `ped` 0: none (in a vehicle, not there)
    inline Now own(uint32_t ped)
    {
        static Now now;
        static uint32_t was = 0;
        static char said[sa_net::acts::kLongestName + 1] = {};
        uint32_t task = 0;
        uint8_t is = 0;
        const uint32_t intel = ped ? rd32(ped + world::a::kPedIntelligence) : 0;
        for (uint32_t k = 0; intel && !is && k < world::n::kIntelTaskCount; ++k)
        {
            uint32_t t = rd32(intel + world::n::kIntelTasks + 4 * k);
            for (int deep = 0; deep < 5 && !is && sa_guest::inRam(t, 0x44u); ++deep, t = rd32(t + world::a::kTaskChild))
            {
                if (rd32(t) < 0x650000u || rd32(t) >= 0x680000u) // no task
                    break;
                if (rd32(t) != world::a::kNamedAnimVtbl)
                    continue;
                char name[sa_net::acts::kLongestName + 1] = {};
                for (uint32_t c = 0; c < sa_net::acts::kLongestName; ++c)
                    if (!(name[c] = static_cast<char>(sa_guest::rd8(t + kTaskAnimName + c))))
                        break;
                is = sa_net::acts::numberOf(name), task = t;
                static const bool log = sa_env::is1("SA_NET_POSELOG"); // also the names that are not in the list
                if (log && std::strcmp(name, said))
                    std::memcpy(said, name, sizeof said), std::fprintf(stderr, "[act] %s: %u\n", name, is);
            }
        }
        if (is && (is != now.is || task != was))
            ++now.count;
        now.is = is, was = is ? task : 0;
        return now;
    }

    // ---- what this game has: looked up in its tables, because asking a script command for a block or an animation that does not exist is not safe ----
    // The block of that name, -1: none. A block's name is at its beginning, an animation's key (CKeyGen, sa_keygen.h) as well: read off the PC
    // version, whose entries have the same size and the known fields at the same places. Were it otherwise, nothing would be found, and nothing shown.
    namespace t = ::gtasa::addr::worldrender::newids;
    constexpr int kBlocks = 180;
    inline int blockOf(const char *name)
    {
        for (int k = 0; k < kBlocks; ++k)
        {
            char is[17] = {};
            for (uint32_t c = 0; c < 16; ++c)
                if (!(is[c] = static_cast<char>(sa_guest::rd8(t::kAnimBlocks + t::kAnimBlockBytes * static_cast<uint32_t>(k) + c))))
                    break;
            if (is[0] && sa_net::acts::sameName(is, name))
                return k;
        }
        return -1;
    }
    // of a block that is loaded
    inline bool has(int block, const char *anim)
    {
        const uint32_t at = t::kAnimBlocks + t::kAnimBlockBytes * static_cast<uint32_t>(block), key = keygen::uppercaseKey(anim);
        const uint32_t first = rd32(at + t::kAnimBlockFirst), count = std::min(rd32(at + t::kAnimBlockCount), t::kAnimTableSize);
        for (uint32_t k = 0; k < count; ++k)
        {
            const uint32_t entry = t::kAnimTable + t::kAnimBytes * (first + k);
            if (!sa_guest::inRam(entry, t::kAnimBytes))
                return false;
            if (rd32(entry) == key)
                return true;
        }
        return false;
    }

    // the blocks this game holds for the copies
    inline double g_needed[kBlocks] = {}; // when last, 0: not held
    inline const char *g_held[kBlocks] = {};
    // `inside`: this player is in an interior, whose script may have asked for the same block: nothing is given back there. `all`: the game with the others is over
    inline void tidy(double now, bool inside, bool all)
    {
        for (int k = 0; k < kBlocks; ++k)
            if (g_held[k] && (all || now - g_needed[k] > kKeepMs) && !inside)
                world::run(kAnimsDone, {world::Arg::text(g_held[k])}), g_held[k] = nullptr;
            else if (all)
                g_held[k] = nullptr;
    }

    struct Heard // of a player
    {
        Now is;
        double at = -1e9; // when it began, as far as known
        bool known = false;
    };
    inline Heard g_heard[sa_net::kMaxPlayers];
    inline void heard(int from, Now is, double now)
    {
        Heard &h = g_heard[from];
        if (h.known && !(h.is == is))
            h.at = now;
        h.is = is, h.known = true;
    }
    inline void forget(int player) { g_heard[player] = {}; }

    struct Shown // on a copy
    {
        Now is;
        bool played = false, asking = false, missing = false;
        double again = 0;
        int block = -1;
        uint32_t turn = 0; // +1 at every change: an answer to an older question does nothing
    };
    // true: it does something of this kind, nothing else moves this copy
    template <class Find> // Find: the Shown again when the game has answered, nullptr: gone
    bool show(Shown &w, const Heard &h, int32_t ped, double now, Find find)
    {
        using world::Arg;
        if (!(h.is == w.is))
        {
            const bool was = w.played && !h.is.is;
            w = {h.is, false, false, false, 0, -1, w.turn + 1};
            if (was)
                world::run(world::kClearTasks, {Arg::integer(ped)});
        }
        if (!w.is.is || w.is.is > sa_net::acts::kLastAct || w.missing)
            return false;
        const Act &a = kActs[w.is.is];
        if (w.block >= 0)
            g_needed[w.block] = now;
        const uint32_t who = world::pedOf(ped);
        if (w.asking || now < w.again || !who || (a.how == How::Once ? w.played || now - h.at > kLateMs : w.played && (a.how == How::Stay || world::taskOf(who, world::a::kNamedAnimVtbl))))
            return w.played;
        w.again = now + 300.0;
        const int block = w.block = blockOf(a.block);
        if (block < 0)
        {
            w.missing = true, std::fprintf(stderr, "[act] this game has no animations %s\n", a.block);
            return false;
        }
        g_needed[block] = now, g_held[block] = a.block;
        w.asking = true;
        world::run(kAskAnims, {Arg::text(a.block)});
        if (!script::call(kHasAnims, {Arg::text(a.block)}, [find, ped, block, turn = w.turn, a](const script::Result &r) {
                Shown *s = find();
                if (!s || s->turn != turn)
                    return;
                s->asking = false;
                if (!r.ok || r.cond != 1)
                    return;
                if (!has(block, a.name))
                {
                    s->missing = true, std::fprintf(stderr, "[act] this game has no animation %s in %s\n", a.name, a.block);
                    return;
                }
                s->played = true;
                world::run(world::kPlayAnim, {Arg::integer(ped), Arg::text(a.name), Arg::text(a.block), Arg::real(8.0f), Arg::integer(a.how == How::Loop), Arg::integer(0), Arg::integer(0), Arg::integer(a.how == How::Stay), Arg::integer(-1)});
            }))
            w.asking = false;
        return w.played;
    }
}

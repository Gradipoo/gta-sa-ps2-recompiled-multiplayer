// [sa fork] What the game's scripts have a player do (net/acts.h), and how a player gets into and out of a vehicle, on the others' copy of them. The things they hold meanwhile (a burger, a can,
// the weights) are not shown. Over sa_coop_bridge's "gear" message, on a change and every few seconds. Game thread.
#pragma once

#include "game/sa_keygen.h"
#include "game/sa_net_world.h"
#include "net/acts.h"
#include "util/env.h"

#include <algorithm>
#include <array>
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
    // The game's way into and out of a vehicle: the whole task, whose child is the step it is at (the door from outside 0x6608A0, in 0x6607B0, the
    // door from inside 0x660810, out 0x660660, the door 0x6607E0). Each step keeps the association of its animation at +0xC (task probe 2026-12-24)
    constexpr uint32_t kLeaveVtbl = 0x0065FF90u, kStepAnim = 0xCu, kStepOutVtbl = 0x00660660u, kStepShutVtbl = 0x006607E0u;

    // the number of the animation of the step `ped` is at, 0: none. `way`: on the way in or out at all; `out`: it has left the seat, the door is still to come
    inline uint8_t rideStep(uint32_t ped, bool &way, bool &out)
    {
        way = out = false;
        const uint32_t intel = ped ? rd32(ped + world::a::kPedIntelligence) : 0;
        for (uint32_t k = 0; intel && k < 5; ++k)
        {
            uint32_t t = rd32(intel + world::n::kIntelTasks + 4 * k);
            bool here = false;
            for (int deep = 0; deep < 6 && sa_guest::inRam(t, 0x44u); ++deep, t = rd32(t + world::a::kTaskChild))
            {
                const uint32_t is = rd32(t);
                if (is < 0x650000u || is >= 0x680000u) // no task
                    break;
                if (is == world::n::kEnterAsDriverVtbl || is == world::n::kEnterAsPassengerVtbl || is == kLeaveVtbl)
                {
                    here = way = true;
                    continue;
                }
                if (!here)
                    continue;
                out = out || is == kStepOutVtbl || is == kStepShutVtbl;
                const uint32_t anim = rd32(t + kStepAnim), tree = sa_guest::inRam(anim, 0x30u) && !(anim & 3u) ? rd32(anim + world::a::kAnimHierarchy) : 0;
                if (!sa_guest::inRam(tree, 4u) || tree & 3u)
                    continue;
                static const auto keys = [] {
                    std::array<uint32_t, sa_net::acts::kLastRide + 1u> v{};
                    for (uint32_t q = sa_net::acts::kFirstRide; q < v.size(); ++q)
                        v[q] = keygen::uppercaseKey(kActs[q].name);
                    return v;
                }();
                for (uint32_t q = sa_net::acts::kFirstRide; q < keys.size(); ++q)
                    if (keys[q] == rd32(tree))
                        return static_cast<uint8_t>(q);
            }
            if (here)
                break;
        }
        return 0;
    }
    // It still counts as in the vehicle, but stands beside it already: the others show it there
    inline bool steppedOut(uint32_t ped)
    {
        bool way, out;
        return rideStep(ped, way, out) && out;
    }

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
        if (!is) // the way into or out of a vehicle
        {
            bool way, out;
            if ((is = rideStep(ped, way, out)) != 0)
                task = kActs[is].name[0] ? 1u : 0u;
            else if (way && sa_net::acts::rides(now.is)) // between two steps of it
                is = now.is, task = was;
        }
        if (is && (is != now.is || task != was))
            ++now.count;
        now.is = is, was = is ? task : 0;
        return now;
    }

    // ---- the door of the vehicle somebody gets into or out of, on the others' screens: open while they do, shut afterwards ----
    enum class Door : uint8_t { None, Open, Hold, Shut };
    inline Door doorOf(uint8_t act)
    {
        if (!sa_net::acts::rides(act))
            return Door::None;
        char name[24] = {};
        for (uint32_t k = 0; k + 1 < sizeof name && kActs[act].name[k]; ++k)
            name[k] = static_cast<char>(kActs[act].name[k] | 0x20); // small letters
        const auto part = [&name](const char *what) { return std::strstr(name, what) != nullptr; };
        return part("opn") || part("open") ? Door::Open : part("close") ? Door::Shut : part("getin") || part("getout") || part("h\x7fin") || part("h\x7fout") || part("pullout") || part("shuffle") ? Door::Hold : Door::None;
    }
    constexpr uint16_t kDoorABit = 0x08A6; // OPEN_CAR_DOOR_A_BIT (car, door, how far 0..1)
    constexpr double kDoorOpens = 350.0, kDoorFrom = 450.0, kDoorShuts = 280.0, kDoorShutFrom = 120.0; // ms, as the animations have it
    struct Leaf
    {
        int32_t car = 0;
        int door = 0;
        float far_ = 0; // how far open it is
        uint8_t act = 0;
        bool looked = false;
        double since = 0, last = 0;
    };
    inline Leaf g_leaves[sa_net::kMaxPlayers];
    // the vehicle beside them and its door, by the side the animation is for and where they stand
    inline bool findDoor(Leaf &l, uint8_t act, uint32_t ped)
    {
        float at[3], best = 5.0f;
        world::entityPosition(ped, at);
        l.car = 0;
        world::eachOf(world::a::kVehPoolPtr, world::a::kVehPoolStride, [&](uint32_t car, int32_t h) {
            const uint32_t m = rd32(car + world::n::kEntMatrix);
            if (!sa_guest::inRam(m, 0x40u))
                return;
            float to[3], v[3], right[3], ahead[3];
            world::entityPosition(car, to), world::readVec(m, right), world::readVec(m + 0x10u, ahead);
            for (int k = 0; k < 3; ++k)
                v[k] = at[k] - to[k];
            const float side = v[0] * right[0] + v[1] * right[1] + v[2] * right[2], along = v[0] * ahead[0] + v[1] * ahead[1] + v[2] * ahead[2];
            const float d = std::fabs(side) + 0.4f * std::fabs(along);
            if (std::fabs(side) > 3.2f || std::fabs(along) > 5.0f || std::fabs(v[2]) > 2.5f || d >= best)
                return;
            best = d, l.car = h;
            const bool rear = std::strstr(kActs[act].name, "ack") && kActs[act].block[0] == 'V' ? true : along < -1.0f && sa_guest::rd8(car + world::n::kVehMaxPassengers) >= 3;
            l.door = (rear ? 4 : 2) + (side > 0 ? 1 : 0); // front left, front right, rear left, rear right
        });
        return l.car != 0;
    }
    // `ped`: the copy on foot, 0: none. Once a frame for each player
    inline void doorFrame(int player, uint32_t ped, uint8_t act, double now)
    {
        Leaf &l = g_leaves[player];
        const Door does = ped ? doorOf(act) : Door::None;
        const double ms = std::clamp(now - l.last, 0.0, 100.0);
        l.last = now;
        if (act != l.act)
            l.act = act, l.since = now, l.looked = false;
        if (does != Door::None && !l.looked) // who gets out has a copy on foot a moment later than the news
        {
            if (!world::carOf(l.car))
                l.far_ = 0, findDoor(l, act, ped);
            l.looked = true;
        }
        if (!l.car)
            return;
        if (!world::carOf(l.car))
            return void(l.car = 0);
        const bool open = does == Door::Hold || (does == Door::Open && now - l.since > kDoorFrom), wait = (does == Door::Open && !open) || (does == Door::Shut && now - l.since < kDoorShutFrom);
        const float was = l.far_;
        if (!wait)
            l.far_ = std::clamp(l.far_ + static_cast<float>(open ? ms / kDoorOpens : -ms / kDoorShuts), 0.0f, 1.0f);
        if (l.far_ != was)
            world::run(kDoorABit, {world::Arg::integer(l.car), world::Arg::integer(l.door), world::Arg::real(l.far_)});
        if (!open && !wait && l.far_ <= 0.0f && does == Door::None)
            l.car = 0;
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

    // Who gets out, or is pulled out, begins in the seat, at once: a slow change from standing beside the door slides the copy into the car first
    inline float blendOf(const Act &a) { return std::strstr(a.name, "getout") || std::strstr(a.name, "jacked") || std::strstr(a.name, "getoff") || std::strstr(a.name, "_out") ? 1000.0f : 8.0f; }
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
        if (w.block >= 0 && g_held[w.block])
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
        if (std::strcmp(a.block, "PED") == 0) // always there, and the game stops for ever when a script asks for it
        {
            if ((w.missing = !has(block, a.name)))
                return false;
            w.played = true;
            world::run(world::kPlayAnim, {Arg::integer(ped), Arg::text(a.name), Arg::text(a.block), Arg::real(blendOf(a)), Arg::integer(a.how == How::Loop), Arg::integer(0), Arg::integer(0), Arg::integer(a.how == How::Stay), Arg::integer(-1)});
            return true;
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
                world::run(world::kPlayAnim, {Arg::integer(ped), Arg::text(a.name), Arg::text(a.block), Arg::real(blendOf(a)), Arg::integer(a.how == How::Loop), Arg::integer(0), Arg::integer(0), Arg::integer(a.how == How::Stay), Arg::integer(-1)});
            }))
            w.asking = false;
        return w.played;
    }
}

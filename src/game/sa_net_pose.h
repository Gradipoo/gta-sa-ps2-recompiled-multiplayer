// [sa fork] What a player does that is neither walking nor falling: swimming, climbing, the parachute, the jetpack. Their game tells it with their
// state (PlayerState::How, posed()); here their copy shows the animation and wears the canopy or the jetpack, as an object that hangs on it.
// Pictures only. A copy is a person of the streets for the game, which drowns those and lets them fall: made() switches the first off, and
// sa_trainer.cpp's event hook keeps the falls and the water away from who is posed (sa_net_lying.h). Game thread.
#pragma once

#include "game/sa_net_world.h"
#include "util/env.h"

#include <cstdio>
#include <cstring>
#include <strings.h>
#include <utility>

namespace gtasa::net::pose
{
    using sa_net::PlayerState;
    using sa_guest::rd32;
    namespace a = world::a;
    // tasks by their tables; which it is was seen live, 2026-12-23
    constexpr uint32_t kSwimVtbl = 0x00661580u, kSwimState = 0xEu, kJetpackVtbl = 0x00662280u, kClimbVtbl = 0x006622B0u, kAnimName = 0x10u;
    enum : uint16_t { kDrowns = 0x04D8, kClearNow = 0x0792, kAskAnims = 0x04ED, kHasAnims = 0x04EE, kAnimsDone = 0x04EF, kMakeObject = 0x0107, kDropObject = 0x0108, kHangOn = 0x069B, kObjectAnim = 0x075A };
    constexpr uint32_t kObjectStride = 0x19C;
    constexpr int kJetpackModel = 370, kCanopyModel = 3131;

    inline bool canopyOver(uint32_t ped)
    {
        float at[3];
        world::entityPosition(ped, at);
        bool is = false;
        world::eachOf(a::kObjPoolPtr, kObjectStride, [&](uint32_t object, int32_t) {
            if (is || sa_guest::rd16(object + a::kEntModelIndex) != kCanopyModel || !rd32(object + a::kEntRwObject) || // folded: it has no picture yet
                !sa_guest::inRam(rd32(object + world::n::kEntMatrix), 0x40u))
                return;
            float there[3];
            world::entityPosition(object, there);
            is = std::hypot(at[0] - there[0], at[1] - there[1], at[2] - there[2]) < 4.0f;
        });
        return is;
    }
    // this player's
    inline uint8_t own(uint32_t ped)
    {
        const uint32_t intel = rd32(ped + a::kPedIntelligence);
        static const bool log = sa_env::is1("SA_NET_POSELOG");
        static uint32_t said[8] = {};
        uint32_t chain[8] = {};
        uint8_t is = PlayerState::NoPose;
        for (uint32_t k = 0, n0 = 0; intel && k < 4 && k < world::n::kIntelTaskCount; ++k)
        {
            uint32_t t = rd32(intel + world::n::kIntelTasks + 4 * k);
            for (int deep = 0; deep < 5 && sa_guest::inRam(t, 0x44u); ++deep, t = rd32(t + a::kTaskChild))
            {
                const uint32_t v = rd32(t);
                if (v < 0x650000u || v >= 0x680000u)
                    break;
                if (n0 < 8)
                    chain[n0++] = v;
                if (v == kSwimVtbl)
                    is = sa_guest::rd16(t + kSwimState) == 3 || sa_guest::rd16(t + kSwimState) == 4 ? PlayerState::Diving : PlayerState::Swimming;
                else if (v == kJetpackVtbl)
                    is = PlayerState::Jetpack;
                else if (v == kClimbVtbl)
                    is = PlayerState::Climbing;
                else if (v == a::kNamedAnimVtbl)
                {
                    char name[8];
                    for (uint32_t c = 0; c < 8; ++c)
                        name[c] = static_cast<char>(sa_guest::rd8(t + kAnimName + c));
                    if (!strncasecmp(name, "FALL_SKY", 8))
                        is = PlayerState::Skydiving;
                    else if (!strncasecmp(name, "PARA_", 5))
                        is = PlayerState::Parachute;
                }
            }
        }
        if (is == PlayerState::Skydiving && canopyOver(ped)) // the script lets the falling animation's task stand
            is = PlayerState::Parachute;
        static uint8_t saidIs = 0;
        if (log && (is != saidIs || std::memcmp(said, chain, sizeof said)))
        {
            std::memcpy(said, chain, sizeof said), saidIs = is;
            std::fprintf(stderr, "[pose] %u:", is);
            for (const uint32_t v : chain)
                if (v)
                    std::fprintf(stderr, " %x", v);
            std::fprintf(stderr, "\n");
        }
        return is;
    }

    struct Shown // on a copy
    {
        uint8_t is = 0;
        const char *anim = nullptr;
        double again = 0;
        int32_t prop = 0; // the canopy or the jetpack
        uint32_t turn = 0; // +1 at every change: an answer to an older question does nothing
        bool asking = false;
        uint8_t kind = 0; // the object's own while a save is written (beforeSave), 0: it has it
    };
    constexpr uint32_t kObjectKind = 0x138u; // as in sa_storyprops.cpp
    inline uint32_t propOf(const Shown &w) { return world::entityOf(a::kObjPoolPtr, kObjectStride, w.prop); }
    // the canopy and the jetpack are not in a save: until the next frame they count as the map's
    inline void beforeSave(Shown &w)
    {
        if (const uint32_t e = propOf(w); e && !w.kind)
            w.kind = static_cast<uint8_t>(sa_guest::rd8(e + kObjectKind)), sa_guest::wr8(e + kObjectKind, 1);
    }
    inline void afterSave(Shown &w)
    {
        if (const uint8_t was = std::exchange(w.kind, uint8_t{0}))
            if (const uint32_t e = propOf(w))
                sa_guest::wr8(e + kObjectKind, was);
    }
    struct Look
    {
        const char *anim, *block;
    };
    inline Look lookOf(uint8_t pose, const float vel[3])
    {
        const float fast = std::hypot(vel[0], vel[1]);
        switch (pose)
        {
        case PlayerState::Swimming: return {fast < 0.6f ? "Swim_Tread" : fast < 3.0f ? "Swim_Breast" : "SWIM_crawl", "SWIM"};
        case PlayerState::Diving: return {"Swim_Under", "SWIM"};
        case PlayerState::Climbing: return {vel[2] > 0.8f ? "CLIMB_Pull" : "CLIMB_idle", "PED"};
        case PlayerState::Skydiving: return {"FALL_skyDive", "PARACHUTE"};
        case PlayerState::Parachute: return {"PARA_float", "PARACHUTE"};
        case PlayerState::Jetpack: return {"IDLE_stance", "PED"};
        }
        return {nullptr, nullptr};
    }
    inline void drop(Shown &w)
    {
        if (w.prop)
            world::run(kDropObject, {world::Arg::integer(w.prop)});
        w.prop = 0, ++w.turn;
    }
    // true: posed, nothing else moves this copy. `armed`: it holds a gun up; with a jetpack on that is all it shows, a stand played now would lower it
    template <class Find> // Find: the Shown again when the game has answered, nullptr: gone
    bool show(Shown &w, int32_t ped, uint8_t pose, const float vel[3], bool armed, double now, Find find)
    {
        using world::Arg;
        if (pose != w.is)
        {
            static const bool log = sa_env::is1("SA_NET_POSELOG");
            if (log)
                std::fprintf(stderr, "[pose] copy %d: %u -> %u\n", ped, w.is, pose);
            drop(w);
            if (pose) // it has begun to fall or to drown before this was known
                world::run(kClearNow, {Arg::integer(ped)});
            w.is = pose, w.anim = nullptr, w.again = 0, w.asking = false;
            if (!pose)
                world::run(world::kClearTasks, {Arg::integer(ped)});
        }
        if (!pose)
            return false;
        const uint32_t turn = w.turn;
        if (const int model = pose == PlayerState::Jetpack ? kJetpackModel : pose == PlayerState::Parachute ? kCanopyModel : 0; model && !w.prop && !w.asking && now >= w.again && world::askForModel(model))
        {
            w.asking = true;
            const auto stop = [find, turn] { if (Shown *s = find(); s && s->turn == turn) s->asking = false; };
            if (!script::call(world::kModelLoaded, {Arg::integer(model)}, [find, turn, model, ped, stop](const script::Result &r) {
                    Shown *s = find();
                    if (!s || s->turn != turn || !r.ok || r.cond != 1)
                        return stop();
                    float at[3];
                    const uint32_t who = world::pedOf(ped);
                    if (!who)
                        return stop();
                    world::entityPosition(who, at);
                    if (!script::call(kMakeObject, {Arg::integer(model), Arg::real(at[0]), Arg::real(at[1]), Arg::real(at[2] + 5.0f), Arg::out()}, [find, turn, model, ped](const script::Result &r2) {
                            if (!r2.ok)
                                return;
                            const int32_t made = r2.out[0].asInt();
                            Shown *s2 = find();
                            if (!s2 || s2->turn != turn) // no longer wanted
                                return world::run(kDropObject, {Arg::integer(made)});
                            s2->prop = made, s2->asking = false;
                            world::run(kHangOn, {Arg::integer(made), Arg::integer(ped), Arg::real(0), Arg::real(0), Arg::real(0), Arg::real(0), Arg::real(0), Arg::real(0)});
                            if (model == kCanopyModel) // folded away without it
                                world::run(kObjectAnim, {Arg::integer(made), Arg::text("PARA_Float_O"), Arg::text("PARACHUTE"), Arg::real(1000.0f), Arg::integer(1), Arg::integer(1)});
                            world::modelUsed(model);
                        }))
                        stop();
                }))
                stop();
        }
        if (armed && pose == PlayerState::Jetpack)
            return w.anim = nullptr, true;
        const Look l = lookOf(pose, vel);
        const uint32_t who = world::pedOf(ped);
        if (now < w.again || (w.anim == l.anim && who && world::taskOf(who, a::kNamedAnimVtbl)))
            return true;
        w.again = now + 150.0;
        const auto play = [ped, l] { world::run(world::kPlayAnim, {Arg::integer(ped), Arg::text(l.anim), Arg::text(l.block), Arg::real(8.0f), Arg::integer(1), Arg::integer(0), Arg::integer(0), Arg::integer(0), Arg::integer(-1)}); };
        if (!std::strcmp(l.block, "PED")) // always there; asked for, it stops the game
            return w.anim = l.anim, play(), true;
        world::run(kAskAnims, {Arg::text(l.block)});
        script::call(kHasAnims, {Arg::text(l.block)}, [find, turn, l, play](const script::Result &r) {
            Shown *s = find();
            if (s && s->turn == turn && r.ok && r.cond == 1)
                s->anim = l.anim, play();
        });
        return true;
    }
}

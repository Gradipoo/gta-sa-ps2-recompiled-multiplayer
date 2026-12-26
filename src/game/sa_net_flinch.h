// [sa fork] How a player flinches when something hits them: their own game plays one of a few animations on them, the others' copies show the same.
// What it costs is their own game's business. A body of three bytes beside the swings (sa_net_swing.h). Game thread.
#pragma once

#include "game/sa_keygen.h"
#include "game/sa_net_swing.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>
#include <vector>

namespace gtasa::net::flinch
{
    constexpr uint16_t kPlaySecondary = 0x0A1A; // over whatever the legs do
    constexpr double kLateMs = 400.0;
    struct Hit
    {
        const char *name, *block;
    };
    // Names of the PC version, looked up in this game's tables before they are played (acts::has); the place is the number on the line
    inline constexpr Hit kHits[] = {
        {"DAM_armL_frmBK", "PED"}, {"DAM_armL_frmFT", "PED"}, {"DAM_armL_frmLT", "PED"}, {"DAM_armR_frmBK", "PED"}, {"DAM_armR_frmFT", "PED"}, {"DAM_armR_frmRT", "PED"},
        {"DAM_LegL_frmBK", "PED"}, {"DAM_LegL_frmFT", "PED"}, {"DAM_LegL_frmLT", "PED"}, {"DAM_LegR_frmBK", "PED"}, {"DAM_LegR_frmFT", "PED"}, {"DAM_LegR_frmRT", "PED"},
        {"DAM_stomach_frmBK", "PED"}, {"DAM_stomach_frmFT", "PED"}, {"DAM_stomach_frmLT", "PED"}, {"DAM_stomach_frmRT", "PED"},
        {"HIT_back", "PED"}, {"HIT_behind", "PED"}, {"HIT_front", "PED"}, {"HIT_GUN_BUTT", "PED"}, {"HIT_L", "PED"}, {"HIT_R", "PED"}, {"HIT_walk", "PED"}, {"HIT_wall", "PED"},
        {"SHOT_leftP", "PED"}, {"SHOT_partial", "PED"}, {"SHOT_partial_B", "PED"}, {"SHOT_rightP", "PED"},
        {"FLOOR_hit", "PED"}, {"FLOOR_hit_f", "PED"}, // hit while they lie there: on the back, on the face
        {"HitA_1", "PED"}, {"HitA_2", "PED"}, {"HitA_3", "PED"},
        {"KO_skid_front", "PED"}, {"KO_skid_back", "PED"}, {"KO_shot_front", "PED"}, {"KO_shot_face", "PED"}, {"KO_shot_stom", "PED"}, {"KO_spin_L", "PED"}, {"KO_spin_R", "PED"}, // the falls
        {"HitB_1", "FIGHT_B"}, {"HitB_2", "FIGHT_B"}, {"HitB_3", "FIGHT_B"}, {"HitC_1", "FIGHT_C"}, {"HitC_2", "FIGHT_C"}, {"HitC_3", "FIGHT_C"},
        {"HitD_1", "FIGHT_D"}, {"HitD_2", "FIGHT_D"}, {"HitD_3", "FIGHT_D"}, {"Bat_Hit_1", "BASEBALL"}, {"Bat_Hit_2", "BASEBALL"}, {"Bat_Hit_3", "BASEBALL"},
        {"knife_hit_1", "KNIFE"}, {"knife_hit_2", "KNIFE"}, {"knife_hit_3", "KNIFE"}, {"Sword_Hit_1", "SWORD"}, {"Sword_Hit_2", "SWORD"}, {"Sword_Hit_3", "SWORD"},
        {"csaw_Hit_1", "CHAINSAW"}, {"csaw_Hit_2", "CHAINSAW"}, {"csaw_Hit_3", "CHAINSAW"}, {"Dildo_Hit_1", "DILDO"}, {"Dildo_Hit_2", "DILDO"}, {"Dildo_Hit_3", "DILDO"}, {"Flower_Hit", "FLOWERS"}};
    constexpr uint8_t kCount = static_cast<uint8_t>(std::size(kHits));
    constexpr int kFloor = 28, kFalls = 33, kFallsEnd = 40; // places in kHits
    inline bool ofLying(int k) { return (k >= kFloor && k < kFloor + 2) || (k >= kFalls && k < kFallsEnd); }
    constexpr uint8_t kMark = 0xF1; // the body's first byte

    struct Heard
    {
        uint8_t which = 0; // + 1, 0: none
        double at = 0;
    };
    inline Heard g_heard[sa_net::kMaxPlayers];

    // the first link of the animations that run on somebody: a list whose links are the first thing in each one (sa_net_legs.cpp animations())
    inline uint32_t firstOf(uint32_t ped)
    {
        const uint32_t clump = ped ? sa_guest::rd32(ped + world::a::kEntRwObject) : 0, data = clump ? sa_guest::rd32(clump + sa_guest::rd32(world::a::kGp + world::n::kClumpAnimsOfs)) : 0;
        return sa_guest::inRam(data, 4) ? sa_guest::rd32(data) : 0;
    }
    inline uint32_t keyOf(uint32_t anim)
    {
        const uint32_t tree = sa_guest::rd32(anim + world::a::kAnimHierarchy);
        return sa_guest::inRam(tree, 4u) && !(tree & 3u) ? sa_guest::rd32(tree) : 0;
    }
    inline const uint32_t kCower = keygen::uppercaseKey("DUCK_cower");
    inline bool runs(uint32_t ped, uint32_t key)
    {
        uint32_t at = firstOf(ped);
        for (int k = 0; k < 12 && sa_guest::inRam(at, 0x30u) && !(at & 3u); ++k, at = sa_guest::rd32(at))
            if (keyOf(at) == key)
                return true;
        return false;
    }

    struct Runs
    {
        uint32_t anim = 0;
        float at = 0;
    };
    using Watched = std::array<Runs, 12>;
    // the one of them that has just begun on somebody, -1: none
    inline int began(Watched &was, uint32_t ped)
    {
        static const auto keys = [] {
            std::array<uint32_t, kCount> v{};
            for (uint32_t k = 0; k < kCount; ++k)
                v[k] = keygen::uppercaseKey(kHits[k].name);
            return v;
        }();
        Watched now{};
        int found = -1;
        uint32_t link = firstOf(ped);
        for (Runs &r : now)
        {
            if (!sa_guest::inRam(link, 0x30u) || link & 3u)
                break;
            const uint32_t anim = link, key = keyOf(anim);
            link = sa_guest::rd32(link);
            for (uint32_t k = 0; key && k < kCount; ++k)
                if (keys[k] == key)
                {
                    r = {anim, world::rdf(anim + 0x1Cu)}; // how far it is
                    bool goesOn = false;
                    for (const Runs &w : was)
                        goesOn = goesOn || (w.anim == anim && r.at >= w.at);
                    if (!goesOn)
                        found = static_cast<int>(k);
                }
        }
        was = now;
        return found;
    }
    // this player's: a body when one of them has just begun
    inline std::vector<uint8_t> tell(uint32_t ped)
    {
        static Watched was{};
        static uint8_t count = 0;
        const int found = began(was, ped);
        if (found < 0)
            return {};
        static const bool log = sa_env::is1("SA_NET_POSELOG");
        if (log)
            std::fprintf(stderr, "[flinch] %s\n", kHits[found].name);
        return {kMark, static_cast<uint8_t>(found), ++count};
    }
    inline void heard(int from, const std::vector<uint8_t> &b, double now)
    {
        if (b.size() == 3 && b[0] == kMark && b[1] < kCount)
            g_heard[from] = {static_cast<uint8_t>(b[1] + 1), now};
    }
    inline bool play(int which, int32_t ped, bool busy)
    {
        using world::Arg;
        const Hit &a = kHits[which];
        const int block = acts::blockOf(a.block);
        if (block < 0 || !acts::has(block, a.name))
            return false;
        const bool stays = ofLying(which); // the last picture is somebody who lies there
        const bool part = !stays && (busy || a.name[0] == 'D' || a.name[0] == 'S'); // DAM_, SHOT_: made for it
        world::run(part ? kPlaySecondary : world::kPlayAnim, {Arg::integer(ped), Arg::text(a.name), Arg::text(a.block), Arg::real(8.0f), Arg::integer(0), Arg::integer(0), Arg::integer(0), Arg::integer(stays), Arg::integer(-1)});
        return !part;
    }
    // whether one of them runs on somebody already
    inline bool flinches(uint32_t ped)
    {
        Watched none{};
        return began(none, ped) >= 0;
    }
    // This player was hit in another player's game, whose damage comes as a number: nothing here would show it. From where the other one stands; the
    // legs go on. tell() finds it running and says so to everybody
    inline void feel(uint32_t ped, const sa_net::PlayerState &me, const sa_net::PlayerState &from, double now)
    {
        static double next = 0;
        if (world::vehicleOf(ped) || (now < next && next - now < 1000.0) || !(world::rdf(ped + world::n::kPedHealth) > 0.0f) || flinches(ped))
            return;
        next = now + 350.0;
        const float dx = from.pos[0] - me.pos[0], dy = from.pos[1] - me.pos[1];
        const float side = sa_net::Interpolator::wrapAngle(std::atan2(-dx, dy) - me.heading); // 0: from ahead, above 0: from the left
        const int q = std::fabs(side) < 0.785f ? 0 : std::fabs(side) > 2.356f ? 1 : side > 0 ? 2 : 3;
        static constexpr const char *kNear[] = {"HIT_front", "HIT_back", "HIT_L", "HIT_R"}, *kFar[] = {"DAM_stomach_frmFT", "DAM_stomach_frmBK", "DAM_stomach_frmLT", "DAM_stomach_frmRT"};
        const char *name = (std::hypot(dx, dy) < 3.0f ? kNear : kFar)[q];
        for (int k = 0; k < kCount; ++k)
            if (!std::strcmp(kHits[k].name, name))
                play(k, world::scriptHandleOf(world::a::kPedPoolPtr, world::n::kPedPoolStride, ped), true);
    }
    // on a copy on foot; true: it has begun one that takes the whole body. `busy`: it walks or aims, only the upper part flinches
    inline bool show(int player, int32_t ped, bool busy, double now)
    {
        Heard &h = g_heard[player];
        if (!h.which)
            return false;
        if (now - h.at > kLateMs || now < h.at || ofLying(h.which - 1)) // it stands here
            return h.which = 0, false;
        if (!swing::ready(kHits[h.which - 1].block, now))
            return false;
        if (flinches(world::pedOf(ped))) // this game has made it flinch: it was hit here
            return h.which = 0, false;
        return play(std::exchange(h.which, uint8_t{0}) - 1, ped, busy);
    }

    // [sa fork] The people of the streets: their last swing's place (net/protocol.h CrowdOne) tells of a flinch as well, with the combos that no blow has
    constexpr int kOfPed = kFallsEnd; // the first ones of kHits, which every game has at hand
    constexpr uint8_t kCombos[] = {0, 1, 2, 3, 15};
    static_assert(kOfPed <= 8 * static_cast<int>(std::size(kCombos)) && kCount >= kOfPed);
    inline int whichOf(uint8_t combo, uint8_t move)
    {
        for (int k = 0; k < static_cast<int>(std::size(kCombos)); ++k)
            if (kCombos[k] == combo && k * 8 + move < kOfPed)
                return k * 8 + move;
        return -1;
    }

    // [sa fork] Somebody who lies there in their own game: how they fell, and each hit they take on the ground
    struct Lying
    {
        int fell = -1;
        double at = 0;
        void begins(int32_t ped, double now) const
        {
            if (fell < 0 || now - at > 1500.0 || now < at || !play(fell, ped, false))
                play(kFalls, ped, false);
        }
        // `k`: what has just been told of them, -1: nothing. True: it plays now
        bool told(int k, int32_t ped, bool lies, double now)
        {
            if (k >= kFalls && k < kFallsEnd)
                fell = k, at = now;
            return lies && k >= 0 && ofLying(k) && play(k, ped, false);
        }
        // on the face after a push from behind
        const char *getsUp() const
        {
            const int block = fell == kFalls + 1 ? acts::blockOf("PED") : -1;
            return block >= 0 && acts::has(block, "getup_front") ? "getup_front" : "getup";
        }
    };
    // what a player's game has told of them lying there, once; -1: nothing
    inline int lyingOf(int player, double now)
    {
        Heard &h = g_heard[player];
        if (!h.which || !ofLying(h.which - 1))
            return -1;
        const int k = h.which - 1;
        const bool late = now - h.at > kLateMs || now < h.at;
        return h.which = 0, late ? -1 : k;
    }
}

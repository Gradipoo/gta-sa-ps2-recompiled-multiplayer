// [sa fork] The swing of a fist or a held weapon on the others' copies of this player. The blows themselves count through the health the copy loses
// in the attacker's own game (sa_net.cpp hurtGhost); this is only what the others see. A body per swing, over sa_coop_bridge. Game thread.
#pragma once

#include "game/sa_net_acts.h"
#include "game/sa_net_world.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace gtasa::net::swing
{
    // CTaskSimpleFight (seen live in CPedIntelligence's sixth slot): the attack's animation (0: none runs), the combo and which move of it
    constexpr uint32_t kFightVtbl = 0x0065EEA0u, kFightAnim = 0x1Cu, kFightCombo = 0x24u, kFightMove = 0x25u;
    constexpr uint32_t kStealthVtbl = 0x0065EAB0u; // CTaskSimpleStealthKill: the knife from behind
    constexpr uint8_t kKnife = 9, kFromBehind = 5; // told as the knife's sixth move
    constexpr double kLateMs = 700.0; // an older swing is not shown any more
    enum : uint16_t { kAskAnims = 0x04ED, kHasAnims = 0x04EE };

    struct Move
    {
        const char *name = nullptr, *block = nullptr;
    };
    constexpr Move kThrow{"WEAPON_throw", "GRENADE"}; // of a grenade and whatever else is thrown: shown once it has left the hand
    // combos 4 to 14 of the disc's melee data; moves: three in a row, at somebody on the ground, while running
    inline Move moveOf(int combo, int move)
    {
        if (combo == kKnife && move == kFromBehind)
            return {"KILL_Knife_Player", "KNIFE"};
        struct Set { const char *block, *moves[5]; };
        static constexpr Set kSets[] = {
            {"PED", {"FightA_1", "FightA_2", "FightA_3", "FightA_G", "FightA_M"}},
            {"FIGHT_B", {"FightB_1", "FightB_2", "FightB_3", "FightB_G", "FightB_M"}},
            {"FIGHT_C", {"FightC_1", "FightC_2", "FightC_3", "FightC_G", "FightC_M"}},
            {"FIGHT_D", {"FightD_1", "FightD_2", "FightD_3", "FightD_G", "FightD_M"}},
            {"BASEBALL", {"Bat_1", "Bat_2", "Bat_3", "Bat_4", "Bat_M"}},
            {"KNIFE", {"knife_1", "knife_2", "knife_3", "knife_G", "knife_1"}},
            {"BASEBALL", {"Bat_1", "Bat_2", "Bat_3", "Bat_4", "Bat_M"}}, // the golf club
            {"SWORD", {"sword_1", "sword_2", "sword_3", "sword_4", "sword_1"}},
            {"CHAINSAW", {"CSaw_1", "CSaw_2", "CSaw_3", "CSaw_G", "CSaw_1"}},
            {"DILDO", {"Dildo_1", "Dildo_2", "Dildo_3", "Dildo_G", "Dildo_1"}},
            {"FLOWERS", {"Flower_attack", "Flower_attack", "Flower_attack", "Flower_attack", "Flower_attack_M"}}};
        if (combo < 4 || combo > 14 || move < 0 || move > 4)
            return {};
        return {kSets[combo - 4].moves[move], kSets[combo - 4].block};
    }

    // [sa fork] The animations of what somebody holds, asked for when they take it and not at the first blow: reading them takes longer than a blow or
    // a throw may be late, and they were given back after each one, so on many computers none was ever seen. They stay for as long as the world.
    struct Block
    {
        std::string name;
        bool ready = false;
        double again = 0;
    };
    inline std::vector<Block> g_blocks;
    inline bool ready(const char *name, double now)
    {
        if (!std::strcmp(name, "PED"))
            return true;
        auto b = std::find_if(g_blocks.begin(), g_blocks.end(), [name](const Block &x) { return x.name == name; });
        if (b == g_blocks.end())
            b = g_blocks.insert(b, Block{name, false, acts::blockOf(name) < 0 ? 1e18 : 0.0}); // asking for one that does not exist is not safe
        if (now >= b->again)
        {
            b->again = now + (b->ready ? 1000.0 : 60.0); // also when it is there: a script of the game may give the same ones back
            world::run(kAskAnims, {world::Arg::text(name)});
            script::call(kHasAnims, {world::Arg::text(name)}, [is = b->name](const script::Result &r) {
                for (Block &x : g_blocks)
                    if (x.name == is)
                        x.ready = r.ok && r.cond == 1;
            });
        }
        return b->ready;
    }
    inline void worldGone() { g_blocks.clear(); }
    // whose animations a weapon needs that the game does not have at hand anyway; nullptr: none
    inline const char *blockFor(uint8_t weapon)
    {
        switch (weapon)
        {
        case 2: case 3: case 5: case 6: case 7: return "BASEBALL"; // golf club, nightstick, bat, shovel, cue
        case 4: return "KNIFE";
        case 8: return "SWORD";
        case 9: return "CHAINSAW";
        case 10: case 11: case 12: case 13: return "DILDO";
        case 14: case 15: return "FLOWERS";
        case 16: case 17: case 18: case 39: return "GRENADE"; // grenade, tear gas, Molotov, satchel
        default: return nullptr;
        }
    }

    struct Heard
    {
        Move move;
        double at = 0;
    };
    inline Heard g_heard[sa_net::kMaxPlayers];

    struct Watched // somebody who may hit
    {
        uint32_t anim = 0;
        int move = -1, combo = 0, shown = 0; // shown: the move whose animation it is
    };
    // [sa fork] Which swing it is by the animation that runs: the task's own count need not say that it goes at somebody on the ground
    inline void byName(Watched &w, uint32_t anim)
    {
        w.shown = w.move;
        const uint32_t tree = sa_guest::inRam(anim, 0x30u) ? sa_guest::rd32(anim + world::a::kAnimHierarchy) : 0, key = sa_guest::inRam(tree, 4u) ? sa_guest::rd32(tree) : 0;
        const auto is = [key](int combo, int move) {
            const Move m = moveOf(combo, move);
            return m.name && keygen::uppercaseKey(m.name) == key;
        };
        if (!key || is(w.combo, w.move))
            return;
        for (int c = 4; c <= 14; ++c)
            for (int m = 0; m < 5; ++m)
                if (is(c, m))
                    return void((w.combo = c, w.shown = m));
    }
    // true: a new swing has begun, `w` says which
    inline bool began(Watched &w, uint32_t ped)
    {
        const uint32_t task = world::taskOf(ped, kFightVtbl), anim = task ? sa_guest::rd32(task + kFightAnim) : 0;
        const int move = task ? sa_guest::rd8(task + kFightMove) : 0;
        const bool fresh = anim && (anim != w.anim || move != w.move);
        w.anim = anim, w.move = move, w.combo = task ? sa_guest::rd8(task + kFightCombo) : 0;
        if (fresh)
            byName(w, anim);
        return fresh && moveOf(w.combo, w.shown).name;
    }
    // this player's own: a body when a new swing begins
    inline std::vector<uint8_t> tell()
    {
        static Watched w;
        static uint32_t was = 0;
        const uint32_t kill = world::taskOf(sa_guest::rd32(world::a::kPlayersPed), kStealthVtbl);
        if (const bool fresh = kill && kill != was; was = kill, fresh)
            return {kKnife, kFromBehind};
        return began(w, sa_guest::rd32(world::a::kPlayersPed)) ? std::vector<uint8_t>{static_cast<uint8_t>(w.combo), static_cast<uint8_t>(w.shown)} : std::vector<uint8_t>{};
    }
    inline void heard(int from, const std::vector<uint8_t> &b, double now)
    {
        if (b.size() == 2)
            if (const Move m = moveOf(b[0], b[1]); m.name)
                g_heard[from] = {m, now};
    }
    // the swing to show on a copy now; an empty one: none, or its animations are still on their way
    inline Move take(Heard &h, double now)
    {
        if (!h.move.name)
            return {};
        if (now - h.at > kLateMs || now < h.at)
            return h = {}, Move{};
        if (!ready(h.move.block, now))
            return {};
        const Move m = h.move;
        h = {};
        return m;
    }
    inline Move take(int p, double now) { return take(g_heard[p], now); }
}

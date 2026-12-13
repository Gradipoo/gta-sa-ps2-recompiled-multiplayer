// [sa] What counts as a cheat for the achievements, in ONE table (docs/ACHIEVEMENTS.md "What counts"). A cheat locks the session:
// no unlock is processed or sent until the game is started again. Every source calls gtasa::achievements::ruleHit("<id>"); the
// table says whether that id counts and what the lock's reason reads. To change a rule, change `counts` here (and the docs'
// table is generated from the same rows by `ach rules`); nothing else needs touching. Rows with counts = false are listed so the
// decision is visible; their sources never call ruleHit (or the call is a no-op).
// Header-only, standard C++ (the headless check includes it).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gtasa::ach::rules
{
    struct Rule
    {
        const char *id;     // the name a source passes to ruleHit
        bool counts;        // true: using it locks the session
        const char *reason; // the lock's reason text (the first one is kept and shown); "" for rows that do not count
        const char *what;   // one line for the docs and the `ach rules` command
    };

    // Decisions marked (proposal) are the ones the user has still to confirm.
    inline constexpr Rule kRules[] = {
        // ---- counts --------------------------------------------------------------------------------------------------------------
        {"trainer-action", true, "trainer action", "a trainer job that changes the player, vehicles, weapons, world, time or position"},
        {"trainer-switch", true, "trainer switch on", "a trainer switch that keeps changing the game (god mode, no-clip, frozen clock, ...)"},
        {"button-cheat", true, "a game cheat code", "the game's own button cheats (the 92 functions of CCheat's table)"},
        {"cleo-script", true, "a CLEO script is running", "a CLEO script is loaded and running (it can write memory and run any command)"},
        {"lua-change", true, "a Lua mod changed the game", "a Lua mod calls a script command that changes the game (script::changesGame)"},
        {"tuning-garage", true, "the tuning garage was used", "parts, paint, nitro, hydraulics on the player's car from F5 > Tuning, anywhere"},
        {"mod-gameplay-data", true, "a mod replaces handling, weapon or ped data", "an enabled mod that replaces handling.cfg, weapon.dat, ped.dat or pedstats.dat"},
        // ---- does not count (decided / proposed) --------------------------------------------------------------------------------------
        {"population-density", false, "", "traffic and pedestrian density, spawn distance, realistic spawning"},
        {"coop", false, "", "two players / co-op, a second pad"},
        {"map-mods", false, "", "map mods (.ide / .ipl / new buildings)"},
        {"vehicle-model-mods", false, "", "vehicle and model mods that bring no handling, weapon or ped data"},
        {"aim-helpers", false, "", "auto lock-on off, the aimed ped's health bar, change weapon in vehicles"},
        {"pool-limits", false, "", "pool limits and Game memory"},
        {"frame-rate", false, "", "frame rate, frame generation, interpolation"},
        {"lua-set-player-control", false, "", "Lua SET_PLAYER_CONTROL (holds the player still or gives control back)"},
        {"lua-change-car-colour", false, "", "Lua CHANGE_CAR_COLOUR (paint)"},
        {"visual-mods", false, "", "textures, models, sounds, text and the camera, display and control settings; opening the trainer or F2 without using it"},
    };

    inline const Rule *ruleById(const char *id)
    {
        for (const Rule &r : kRules)
            if (std::strcmp(r.id, id) == 0)
                return &r;
        return nullptr;
    }
    // the lock's reason for `id`, or nullptr when the id does not count (or is not in the table)
    inline const char *lockReasonFor(const char *id)
    {
        const Rule *r = ruleById(id);
        return r && r->counts ? r->reason : nullptr;
    }

    // The disc files whose replacement by an enabled mod counts (row "mod-gameplay-data"); normalized disc paths
    inline constexpr const char *kDataFiles[] = {"DATA/HANDLING.CFG", "DATA/WEAPON.DAT", "DATA/PED.DAT", "DATA/PEDSTATS.DAT"};

    // The Lua commands that never count although a script calls them (rows "lua-set-player-control" and "lua-change-car-colour");
    // script::changesGame consults this on top of its own list of harmless commands
    struct LuaExempt
    {
        uint16_t opcode;
        const char *ruleId;
    };
    inline constexpr LuaExempt kLuaExempt[] = {{0x01B4, "lua-set-player-control"}, {0x0229, "lua-change-car-colour"}};
    inline bool luaOpcodeExempt(uint16_t opcode)
    {
        for (const LuaExempt &e : kLuaExempt)
            if (e.opcode == opcode)
            {
                const Rule *r = ruleById(e.ruleId);
                return r && !r->counts;
            }
        return false;
    }
}

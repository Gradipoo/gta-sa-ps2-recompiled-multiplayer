// [sa] Lua scripts in mods (docs/MODS.md "Scripts"): `<mods>/<mod>/scripts/main.lua` runs in a sandboxed Lua 5.4 state of
// its own, on the game thread, once per game frame (the trainer's frame hook). Script commands go through the native bridge
// (sa_script.h): a script that calls one yields, the command runs as a guest job in the same frame, the script resumes with
// the results. `wait(ms)` yields to later frames. A curated API (player, world, hud, events, keys ...) is a Lua prelude on
// top of `game.native`. Scripts reload when a .lua file of the mod changes; a script that runs too long without yielding
// is stopped (watchdog); each mod has a memory cap. No io / os / package / debug libraries; file access only inside the mod
// folder (read) and its save/ folder (write).
// Control commands: `lua list`, `lua reload [MOD]`, `lua log [MOD]`, `lua exec MOD CODE`. SA_LUA=0 turns it all off.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace gtasa::lua
{
    // After the trainer's hook is installed (it provides the frame callback and the guest job queue).
    void install();
    // Game thread, before the game writes a save: the scripts' blips are not in it (sa_mapsave.cpp); back with the next frame.
    void hideBlipsForSave();
    // Any thread: mods whose Lua script is running now (the F3 Info page).
    int runningCount();
    // Before install(): where the built-in races (sa_lua_builtin.h) keep the player's tracks and times: <data folder>/races; the modes their settings beside it, in <data folder>/modes.
    void setRacesFolder(const std::filesystem::path &dir);
    // Any thread: whether the races run now (the built-in ones or the player's copy of the example), and their menu opened with the next frame.
    bool racesHere();
    void openRaceMenu();
    bool fightsHere(); // the same for the fights: an older copy of the races in the mods folder has none
    void openFightMenu();
    // Any thread: the other multiplayer modes (the folders of modes/, sa_lua_modes.h, and the player's mods with players= in their mod.ini), name and
    // description in the language of the menus; known while this game is connected. The menu of one opens with the next frame.
    struct ModeRow
    {
        int32_t id = 0;
        std::string name, about, author;
        int least = 2, most = 8;
    };
    std::vector<ModeRow> modes();
    void openModeMenu(int32_t id);
    // Any thread: the mods whose script was started, and why it stopped if it did ("Does this mod work?", sa_mod_results.h).
    // luaStatesRevision() changes with the list.
    struct ModState
    {
        std::string mod;
        bool stopped = false;
        std::string why;
        bool operator==(const ModState &o) const { return mod == o.mod && stopped == o.stopped && why == o.why; }
    };
    std::vector<ModState> modStates();
    uint64_t luaStatesRevision();
    // Dear ImGui thread, once per frame: what the scripts drew with hud.text / hud.rect / ui.menu and the free-text messages (sa_lua_hud.cpp).
    void drawScriptHud();
}

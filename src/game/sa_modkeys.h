// [sa] Mod keys (F5 > Mods > Mod keys): the keys the enabled mods' scripts react to, next to the game's own keys, so a player
// sees which hotkeys a mod uses and where one clashes with Esc / F2 / F5 / a tool key (Plain mode) / a control binding.
//
// Two sources, each row says which:
//   - the file scan (sa_modkeys_scan.h): CLEO bytes (best-effort), Lua literals, ini settings (best-effort), on a helper thread
//     when the page opens and after the mods change;
//   - the run-time log (exact): every key a CLEO script tests with 0AB0 (and pad 3 digits) while it runs, noted by sa_cleo.cpp.
// Read only: nothing is remapped or blocked (a mod key never acts while a menu is open: sa_modscript.h keysForGame).
// SA_MODKEYS=0: no page, no run-time log (the old menus). Control command: `modkeys [list | reserved | rescan]`.
#pragma once

#include "core/mods/mod_keymap_core.h"
#include "core/mods/mod_keys_scan.h"

#include <cstdint>
#include <string>
#include <vector>

namespace gtasa::trainer::world
{
    struct Row;
}

namespace gtasa::modkeys
{
    using namespace ::core::modkeys; // the file scan and the key names (core/mods/mod_keys_scan.h, mod_keys_files.h)
    bool switchedOn(); // SA_MODKEYS (default on)
    // Game thread, from the CLEO key test: script `rel` of mod `mod` asked for virtual key `vk`. Cheap after the first time.
    void noteScriptKey(const std::string &mod, const std::string &rel, uint32_t vk);
    // Main thread, before the control channel starts: the `modkeys` command.
    void install();

    // The pages (main thread, built every frame from a cached list). keyRows: the mod keys, with a row that opens
    // `reservedPage` (the Mods tab's id of the page gameKeyRows fills: the game's own keys).
    void keyRows(std::vector<trainer::world::Row> &rows, int reservedPage, bool withItems = true); // withItems false: only the head (summary, game keys, scan again)
    void gameKeyRows(std::vector<trainer::world::Row> &rows);
    // [sa] The keyboard map (sa_keymap.*): every key a mod uses, one entry per mod and key as the page lists them (a key the scan cannot
    // name is left out). `exact`: seen while the game ran, or a Lua key name. scanNow: wait for the file scan (a test command).
    struct KeyUse
    {
        int key = 0;
        std::string mod, file;
        bool exact = false;
    };
    std::vector<KeyUse> keyUses(bool scanNow = false);

    // [sa] A key a mod's SETTING binds (sa_modsettings.h, F5 > Mods > the mod > Settings): the settings host claims it, so it shows on the Mod keys
    // page and the keyboard map next to the keys scripts use, with the same clash check against the game's own keys. `setClaims` replaces every
    // claim at once (the host publishes the enabled mods' key settings whenever one changes). Any thread.
    struct Claim
    {
        std::string mod, label; // the setting's label ("Open the menu")
        int key = 0;            // platform::Key
        std::string setting;    // the setting's key in the mod's declaration ("menu"): what changes it
    };
    void setClaims(std::vector<Claim> claims);
    // [sa] a Lua script named a key (keys.down / keys.on): the Mod keys list and the first-use notice (game thread)
    void noteLuaKey(const std::string &mod, int key);
    int keyOfName(const std::string &name); // platform::Key of a key's name ("F7", "k", "Numpad 4"), 0 when none

    // [sa] The keys of ONE mod (or every mod: `mod` empty), one entry per thing the player can change: a key a script asks for (per script file), a
    // typed word, a Lua key, a [settings] key; plus the keys the mod only names (its mod.ini, an ini) that no script was seen asking for. Re-built
    // from the scan and the run-time log each call (main thread).
    struct ModKey
    {
        enum class Type { Script, Word, Lua, Setting, Info } type = Type::Script;
        core::modkeymap::Kind kind = core::modkeymap::Kind::Key; // Script / Word / Lua: the rule it takes
        std::string mod, file;  // file: the script as the rule names it ("" for Lua)
        std::string shownFile;  // what the page shows ("scripts/main.lua", "garage.cs")
        std::string ask;        // "F7" / "HESOYAM": what the script asks for (the rule's `ask`)
        std::string label;      // "F7" / "Type HESOYAM" / "Any key"
        std::string note;       // what the mod itself says ("Open the garage menu", "ini setting HotKey"); "" when it says nothing
        std::string settingKey; // Setting: the key in the mod's declaration
        int key = 0;            // the asked key (platform::Key), 0 for a word
        bool seen = false, scanned = false;
    };
    std::vector<ModKey> modKeys(const std::string &mod = std::string());
    // Who else uses `key` (after a change: the key the player chose): the game's own (a control / a key of the port) and other mods.
    struct Clash
    {
        int tier = 0;            // 0 none, 1 a game control (CJ reacts too), 2 a key of the port (menu / tool), 3 another mod only
        std::string alsoUsedBy;  // "Horn, Garage Mod" ("" when nobody)
        std::vector<std::string> names; // the same, one by one
    };
    Clash clashOf(int key, const std::string &mod);
    // The Mods tab's row: "3 keys, 1 clash" ("" before the first scan finished); starts a scan when none was made.
    std::string homeValue();
}

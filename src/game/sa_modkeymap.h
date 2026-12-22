// [sa] Changing a mod's keys (F5 > Mods > the mod > Keys, F5 > Mods > Mod keys; docs/MODS.md "Changing a mod's keys"). The game's own script hosts
// answer a script's key test, so they translate there: "script S of mod M asks for key X" -> "true while the player's key Y (or pad buttons) is
// down". The mod's files are never edited. What the player chose is stored by core/mods/mod_keymap_core.* in modkeys.ini next to sa.ini.
//
// Covered: CLEO 0AB0 (also a key held in a variable: the value asked at run time is looked up), pad 3 digit zones (the digit key), 0ADC TEST_CHEAT
// (a typed word: one key / pad combination fires it for that script only, typing it still works), Lua keys.down / keys.on / events "key".
// A mod's own [settings] keys already have a place (sa_modsettings.h): the pages list them next to these, changed the same way they always were.
// Chords in a script (Ctrl+X, 2+6) keep working: each ask is answered on its own, so remapping one key leaves the other as it was.
// "Press now" (a button on the key's page) closes the menu and presses the asked key for that script for a moment, for pad and phone players.
// Cost: nothing is done per frame while no rule and no press exists beyond reading one atomic (anyChange()).
// SA_MODKEYMAP=0: no translating, no pages (the old read-only Mod keys). Control command: `modkeymap [list | set | word | pad | reset | press | state | ...]`.
#pragma once

#include "core/mods/mod_keymap_core.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace gtasa::modkeymap
{
    using namespace ::core::modkeymap; // the stored rules (core/mods/mod_keymap_core.h, shared with the launcher): Doc, Rule, Kind ...

    bool keymapOn(); // SA_MODKEYMAP (default on)
    // Any rule or any press exists: the script hosts look at their translation only then (one relaxed atomic load).
    bool anyChange();

    // ---- the stored rules (any thread) ----
    std::string storePath();        // modkeys.ini next to sa.ini (SA_MODKEYMAP_FILE overrides)
    Doc doc();                     // a copy of what is stored now (re-read when the file changed on disk)
    const Rule *ruleOf(const Doc &d, const std::string &mod, const std::string &file, Kind kind, const std::string &ask);
    // Saves a rule. `target`: a key name or "pad:..." text; false + `why` when the key cannot be used (Esc, the menu's keys, an unknown name).
    bool setRule(const std::string &mod, const std::string &file, Kind kind, const std::string &ask, const std::string &target, std::string &why);
    void resetRule(const std::string &mod, const std::string &file, Kind kind, const std::string &ask);
    void resetMod(const std::string &mod);
    // What a target is as the game reads it ("F7" -> key, "pad:l1+r1" -> bits); false: unusable here.
    struct Target
    {
        int key = 0;        // platform::Key
        uint32_t pad = 0;   // bit i = padButtonNames()[i]
        bool ok() const { return key || pad; }
    };
    Target targetOf(const std::string &target);
    // The refusal text for a key the player may not give a script ("" when it is fine).
    std::string refusalFor(int key);

    // ---- the script hosts (game thread) ----
    struct ScriptRules;
    struct Cache // one per script (CLEO) / per Lua mod: the rules of that script, re-read when something changed
    {
        std::shared_ptr<const ScriptRules> rules;
        uint64_t gen = ~0ull;
    };
    // CLEO 0AB0 and Lua keys.down: true when the ask is translated (`down` is then the answer). `key` is the platform::Key of the asked key.
    bool askKey(Cache &c, const std::string &mod, const std::string &file, bool lua, int key, bool &down);
    // CLEO 0ADC with the word in capitals: true when this script's trigger for the word was pressed since it last asked (one press, once).
    bool askWord(Cache &c, const std::string &mod, const std::string &file, const std::string &word);
    // Lua, once per frame per mod: `pressed` / `released` (platform::Key, what the game's physical keys did) become what the mod's handlers see.
    void luaEvents(Cache &c, const std::string &mod, std::vector<int> &pressed, std::vector<int> &released);

    // ---- "Press now" (main thread starts it, the hosts read it) ----
    // Closes nothing itself: the caller closes the menu; the press starts once the menu is gone and lasts ~0.35 s (a word: one press).
    void pressNow(const std::string &mod, const std::string &file, Kind kind, const std::string &ask);
    bool pressPending();

    // ---- the notice the first time a mod with keys runs ----
    // Game thread, a script of `mod` asked for key `keyName` (first sight per mod only): toasts "This mod uses F7. Change it in F5 > Mods > NAME > Keys".
    void noteUse(const std::string &mod, const std::string &keyName);

    // ---- waiting for the player's next key (the "Choose another key" row) ----
    struct Capture
    {
        std::string mod, file, ask, what; // what: "F7" / "Type HESOYAM" for the prompt
        Kind kind = Kind::Key;
        bool setting = false; // `ask` is a key of the mod's [settings] page (sa_modsettings.h): the key is stored there, not as a rule
    };
    void armCapture(Capture c); // main thread
    bool capturing();
    Capture capturingWhat();
    // Main thread, every frame the menu is up and `capturing()`: gives it the keys pressed this frame, the pad buttons held now (bit i = padButtonNames()[i])
    // and whether any key is held (the Enter that started it must be let go first). Returns true while it still waits or just took a key: the menu must
    // not act on this frame's keys.
    bool captureFrame(const std::vector<int> &pressedKeys, uint32_t padHeld, bool anyKeyHeld);
    void cancelCapture();

    // Main thread, before the control channel starts: the `modkeymap` command.
    void install();
}

// [sa] The port's own keys, kept from San Andreas' mod scripts (docs/MODS.md "Mod keys"): Esc, the settings menu key, F5 / Insert,
// the quick save keys, and the tool keys of the shared dispatcher (core/input/tool_keys.h) as its mode reads them. The Mod keys
// page, `modkeys reserved` and the scripts' key tests (sa_modscript.h) ask here. Split from sa_toolkeys when the dispatcher moved
// to src/core (docs/SHARED_CODE.md).
#pragma once

#include "core/input/tool_keys_core.h"

#include <string>
#include <vector>

namespace gtasa::portkeys
{
    // Any thread. A mod script may not see this key now: a key of the port (Esc, the settings menu key, F5, Insert; any mode) or
    // a tool's key held in a chord (Chord mode).
    bool hiddenFromMods(int key);

    // The setting is the settings menu key or one of the tools' keys (the Mod keys page lists them through reservedKeys()).
    bool isPortSetting(const std::string &settingKey);

    // The port's keys for the Mod keys page and `modkeys reserved`, built from the table: Esc, the menu key, F5 / Insert, and the
    // tool keys that are plain keys in Plain mode (in Chord mode they are Ctrl+Shift chords no mod script can bind; in Off
    // mode they are free). `control`: CJ reacts to it (Esc).
    using Reserved = core::toolkeys::Reserved; // core/input/tool_keys_core.h (the launcher builds the same list)
    std::vector<Reserved> reservedKeys();

    // Menus > Map (controls.map_key): San Andreas' pause-menu map key.
    void registerSettings();
}

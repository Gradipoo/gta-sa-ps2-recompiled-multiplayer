// [sa] San Andreas' part of the achievements (core/achievements/game.h, docs/ACHIEVEMENTS.md): its disc, its moved tables, the button
// cheats that lock the session and the mods that count. Everything the module offers is also here by its name.
#pragma once

#include "core/achievements/game.h"

#include <filesystem>

class PS2Runtime;

namespace gtasa::achievements
{
    using namespace ::core::achievements;

    // Main thread, after the ELF is loaded (the game's cheat table is data of the ELF). Every cheat source records itself from here
    // on, achievements on or not. `dir`, `executable`: as in core/achievements/game.h.
    void install(PS2Runtime &runtime, const std::filesystem::path &dir, const std::filesystem::path &executable);
    // Before the settings are read: the pop-ups' rows, and what the cards take from San Andreas (the HUD's places, the game's sound)
    void registerSettings();
    // The mods changed (installed at start, reloaded, enabled / disabled): an enabled mod that replaces handling, weapon or ped data
    // (row "mod-gameplay-data") locks the session. Main thread or game thread; cheap.
    void modsChanged();
}

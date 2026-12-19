// The Mods page's keys of one mod (docs/MODS.md "Changing a mod's keys"): the keys the player changed for the mod's scripts (modkeys.ini next to sa.ini),
// with a Reset and a step to another key. Read and written through src/game/sa_modkeymap_core.* - the same module the game uses, no copy of its rules.
// The keys themselves are found while the game runs, so a key is changed from the game's F5 > Mods > the mod > Keys; here are the changes. Internal to screens/.
#pragma once

#include "screens/shell.h"

#include <filesystem>
#include <string>

namespace screens::modkeys
{
    // in a mod's details: the section from y; the y under it
    float keysSection(App &app, Rect r, float y, const std::string &folder, const std::filesystem::path &dir);
}

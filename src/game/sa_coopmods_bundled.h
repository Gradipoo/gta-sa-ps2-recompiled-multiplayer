// [sa] The co-op mod folders the game ships: CJ Trash Talk, Wingman and Open map are built into the game, but their switch and settings
// live in a mod folder (mods/trash-talk, mods/wingman, mods/open-map: a mod.ini with a [settings] block, docs/MODS.md "Per-mod settings"). Without the folder
// the Play online page shows them "not installed". At start the game writes each missing folder (only its mod.ini, from
// examples/mods/<name>/mod.ini, built in) into the mods folder; Enabled is off in it, so nothing changes until someone switches it on.
// A folder that is already there (any letter case) is never touched: its settings, an older copy, one switched off in the Mod Manager.
// A deleted folder comes back at the next start (switch it off in F5 > Mods to keep it out). SA_COOPMODS_SEED=0: never write them.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace gtasa::coopmods
{
    // Main thread, before the mods folder's first scan. Returns the names of the folders it wrote (for the log and the check).
    std::vector<std::string> seedModFolders(const std::filesystem::path &modsRoot);
}

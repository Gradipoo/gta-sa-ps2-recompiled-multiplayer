// Mods > "Mod packs": one card per recipe (launcher/data/mod_packs, model/mod_packs.h) with three steps (get it from the author's
// page, choose the file, install), the progress of the install with real numbers (tools/mods.py --progress json) and a result with
// what to switch on or off. Any other pack or PC game folder goes through the same steps with no recipe. Internal to screens/.
#pragma once

#include "screens/shell.h"

#include <filesystem>
#include <string>
#include <vector>

namespace screens::modpacks
{
    // The page's content in r (it scrolls itself); the y under what it drew is not needed.
    // `catalogue`: the single mods (Mods > Catalogue) with a search box, not the packs
    void draw(App &app, Rect r, bool catalogue = false);
    // Files dropped on the window while the page is open: the choice of the first card that has no file, or the card the player
    // last touched. true: taken.
    bool dropped(const std::vector<std::filesystem::path> &files);
    // a mod pack install is running or its result is still shown (the Mods page keeps its place)
    bool installShown();
    // --demo packs[:card|chosen|unknown|installed|result|error]: canned state for pictures (no tool is asked)
    void cannedState(const std::string &state);
}

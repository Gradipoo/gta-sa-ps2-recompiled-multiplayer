// [sa] The pages for changing a mod's keys (sa_modkeymap.h): the Keys page of one mod (F5 > Mods > the mod > Keys), the Mod keys page for all mods,
// and the page of one key (what the script asks for, what it uses now, who else uses it, Choose another key, Press now, Reset). Rows only: the
// Mods tab (sa_menu_tabs.cpp) puts them on its pages.
#pragma once

#include "game/sa_trainer_world.h"

#include <functional>
#include <string>
#include <vector>

namespace gtasa::modkeymap::page
{
    using Row = trainer::world::Row;

    struct Summary
    {
        int keys = 0, changed = 0, clashes = 0;
        std::string text() const; // "3 keys, 1 changed, 1 clash"
    };
    Summary keysSummary(const std::string &mod); // "" = every mod

    // `mod` empty: every enabled mod (the Mod keys page). `readme`: the mod's readme text (the mod's own words for a key); `keyPage`: the Mods tab's id
    // of the one-key page; `closeMenu`: closes F5 (Press now).
    void keysRows(std::vector<Row> &rows, const std::string &mod, const std::string &readme, int keyPage);
    // The page of the key at `index` of modKeys(scope), scope = mod or "".
    void keyPageRows(std::vector<Row> &rows, const std::string &mod, int index, const std::string &readme, const std::function<void()> &closeMenu);
}

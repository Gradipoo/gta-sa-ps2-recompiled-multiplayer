// [sa] The Saves page (docs/SAVES.md "Quick saves and autosaves", docs/UX_MENUS.md "Saves page"): save now, the quick saves and
// autosaves with their date, place and last mission, and when the game saves by itself. Reached from F2's first page, F5 > Saves and the
// second screen's buttons. A row page (ui/row_page.h). Control channel: `savespage open|close|state|sel N|go|left|right`.
#pragma once

#include <string>

namespace ui::savespage
{
    void draw();       // main thread, once per host frame (settings_menu.cpp drawSettingsMenu)
    bool savesShown(); // it has the keyboard, the pad and the mouse: the game gets no input
    void showSaves(bool fromSettingsMenu); // true: closing goes back to F2's first page
    void showSavesFromTab(const std::string &tab); // F5: closing opens that tab again
    void install();    // before the control channel starts
}

// [sa] The Multiplayer page (docs/MULTIPLAYER.md, docs/UX_MENUS.md "Multiplayer page"): start a game for others, find and join one in the
// home network, who is here, leave. Reached from F2's first page, F5 > Multiplayer and the second screen's buttons.
//
// An overlay screen like the Achievements page: Esc, B / Circle and Start close it, the header's X too. Names, addresses and codes are
// typed in the text form (ui/text_form.h), which works with a keyboard, a phone's keyboard and a pad. What it remembers (sa.ini):
// net.name, net.players, net.code, net.codetime, net.address, net.joincode, net.who, net.online, net.ask, net.blocked, net.key.
//
// Control channel: `mppage open|close|state|sel N|go|left|right|back` (state lists the rows of the page shown, `view=` says which).
#pragma once

#include <string>

namespace ui::mppage
{
    void draw();      // main thread, once per host frame (settings_menu.cpp drawSettingsMenu)
    bool multiplayerShown(); // it has the keyboard, the pad and the mouse: the game gets no input
    void showMultiplayer(bool fromSettingsMenu);          // true: closing goes back to F2's first page
    void showMultiplayerFromTab(const std::string &tab); // F5: closing opens that tab again
    void install();   // before the control channel starts
}

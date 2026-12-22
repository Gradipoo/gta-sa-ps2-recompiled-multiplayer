// San Andreas' half of the settings menu (ui/menu_host.h): the menus and messages drawn with it, and its rows on F2's first page.
#include "ui/menu_host.h"

#include "game/sa_achievements.h" // hostFrame: idles the client while the whole game is halted
#include "game/sa_diag.h"         // the report page (F10)
#include "game/sa_keymap_view.h"  // the keyboard map page
#include "game/sa_lua.h"          // Lua mods draw text / boxes / menus (drawScriptHud)
#include "game/sa_modmgr.h"       // the mod manager card page
#include "game/sa_quicksave.h"
#include "game/sa_screen2.h"
#include "game/sa_trainer.h" // notify() = toast
#include "platform/second_screen.h"
#include "core/achievements/card.h" // achievement pop-ups
#include "core/achievements/page.h"
#include "game/sa_ask_card.h" // a question over the game
#include "ui/gametext.h"
#include "game/sa_multiplayer_page.h"
#include "ui/saves_page.h"
#include "ui/text_form.h"

namespace
{
    // a row that opens a page of its own, which brings F2 back when it closes
    settings::Spec pageSpec(const char *key, const char *label, const char *help, void (*open)())
    {
        settings::Spec e;
        e.key = key;
        e.label = label;
        e.button = "Open";
        e.type = settings::Type::Action;
        e.help = help;
        e.onChange = [open](int) { open(); };
        return e;
    }
}

namespace ui::host
{
    using namespace gtasa;

    // dup-ok: logs with this module's own prefix; each file logs to its own tag
    void say(const std::string &text) { trainer::notify(text); }
    bool onSecondScreen() { return screen2::menusThere(); }
    // dup-ok: true while this page's text box is active; the other typing() asks its own page
    bool typing() { return achpage::typing(); } // the Achievements sign-in box
    bool othersOpen()
    {
        return modmgr::blocksInput() || textform::blocksKeys() || diag::pageOpen() || keymap::view::pageIsOpen() || achpage::pageShown() ||
               mppage::multiplayerShown() || savespage::savesShown();
    }

    void drawOthers()
    {
        {
            platform::second::Scope there(screen2::menusThere()); // [sa] the second screen's menus (nothing without one)
            modmgr::draw(); // [sa] mod manager: drops, installs, the card page
            ui::textform::draw();  // [sa] the text form of the Mods pages (rename, find, install path)
        }
        lua::drawScriptHud(); // [sa] Lua mods: text, boxes and menus a script draws (sa_lua_hud.cpp)
        trainer::draw(); // [sa] G2: F5 trainer (own window, own key); a hidden run draws it only when opened
        achievements::hostFrame(); // [sa] achievements: idle only while the whole game is halted (one atomic load while off)
        ui::askcard::draw();    // [sa] a question over the game
        ui::achcard::draw();    // [sa] achievement pop-ups (after the toasts: they keep clear of them); nothing while the list is empty
        {
            platform::second::Scope there(screen2::menusThere());
            keymap::view::draw(); // [sa] F2 > Keyboard & mouse > Keyboard map
            ui::achpage::draw();         // [sa] the Achievements page (F2's first page, F5 > Achievements)
            ui::mppage::draw();          // [sa] the Multiplayer page (F2's first page, F5 > Multiplayer)
            ui::savespage::draw();       // [sa] the Saves page (F2's first page)
        }
        diag::frame(); // [sa] F10 report page, report toasts, plugins switched off after errors
    }

    // "Saves", "Multiplayer" and "Achievements" (there with the trainer off too)
    // dup-ok: the rows of this page; the other file builds the rows of its own page
    std::vector<const settings::Spec *> sessionRows()
    {
        static const settings::Spec saves = pageSpec("game.saves_page", TR_NOOP("Saves"),
                                                     TR_NOOP("Save where you stand, load a quick save or an autosave, and choose when the game saves by itself."),
                                                     [] { savespage::showSaves(true); });
        static const settings::Spec multiplayer = pageSpec("game.multiplayer_page", TR_NOOP("Multiplayer"),
                                                           TR_NOOP("Play with up to seven friends in your network: start a game for others or join one."),
                                                           [] { mppage::showMultiplayer(true); });
        static const settings::Spec achievements = achpage::settingsRow();
        if (quicksave::inUse())
            return {&saves, &multiplayer, &achievements};
        return {&multiplayer, &achievements};
    }

    const char *exitHelp(bool launcher)
    {
        return launcher ? TR_NOOP("Ends the game and goes back to the launcher. Settings are saved; the game itself is saved from the pause "
                                  "menu or at a save point.")
                        : TR_NOOP("Closes the game. Settings are saved; the game itself is saved from the pause menu or at a save point. "
                                  "On an iPhone or iPad the launcher comes back when you open the app again.");
    }
    void returnToTab(const std::string &tab) { trainer::openTab(tab); } // F5 (off: ui.trainer_menu, the page just closes)
}

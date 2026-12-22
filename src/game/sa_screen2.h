// [sa] The second screen of a two-screen handheld (docs/ANDROID.md "A second screen"): what it shows and the settings for it. The menus
// (F2, the F5 trainer, the achievements, the keyboard map, the mod pages) and, with no menu up, the game's HUD over a row of
// buttons that open them. The display and its window: platform/second_screen.h; its picture: render/second_screen.h; the HUD
// taken out of the main picture: render/gs_hud_second.h through sa_hud.cpp's classifier.
//
// No second display: frame() is one relaxed load, nothing is installed, every menu and the HUD are where they always were.
#pragma once

namespace gtasa::screen2
{
    // Display > Second screen (SA_SECOND_SCREEN_MODE for one run): rows shown only while there is a second display.
    void registerSettings();
    // Once at start: the test display SA_SECOND_SCREEN=WxH[@dpi], the `screen2` control command.
    void install();
    // Main thread, every host frame, before the HUD's placement and the menus.
    void frame();
    // The menus are drawn on the second screen (a platform::second::Scope for them does something).
    bool menusThere();
}

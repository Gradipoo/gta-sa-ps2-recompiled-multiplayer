// [sa] Lua HUD drawing: the one store (sa_lua_hud_model.h) the Lua host fills on the game thread and drawHud() paints on
// the Dear ImGui thread. Docs: docs/MODS.md "Drawing".
#pragma once

#include "game/sa_lua_hud_model.h"

namespace gtasa::luahud
{
    Model &scriptHudModel();
    // Game thread, once per frame: the frame number submissions are compared with.
    void setFrame(uint32_t frame);
    uint32_t frame(); // that number, for our own mods that draw here

    Buttons &scriptButtons();
    // In script units, as the last picture had them (any thread): what a finger needs (9 mm; 0: no touch screen is in use), and where the
    // touch controls' top row ends (0: none).
    float fingerSize();
    float topRowEnd();
    // Whether a place of the HUD lies under one of the touch controls.
    bool underControls(float x, float y, float w, float h, int anchor);
    // Any thread: how wide and high hud.text draws this text now, in script units (wrap 0: one line). False: no picture was drawn yet.
    bool textSize(const std::string &text, float size, float wrap, float &w, float &h);
    // Main thread, pixels: where something of ours `h` high can stand between x0 and x1, from y0 down, without covering a box a script drew
    // (the score list of a race or a fight).
    float belowScriptBoxes(float x0, float x1, float y0, float h);
}

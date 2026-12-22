// [sa] What the mission script draws itself: the texts of DISPLAY_TEXT and the script's menus, its sprites and rectangles (the
// result screens of the driving, flying, bike and boat schools, the gym, pool, the arcade games ...). sa_hud.cpp tells the HUD's
// elements by their place on the PS2 screen, glyph by glyph, and moves each to the edge it is near: a script text that crossed
// such a line was torn ("new certificate awar    ded", "10    0%"), and a button symbol in the minimap's place went to the left edge. The game thread notes here where the script's items are and
// the classifier leaves them where the script put them, as one picture in the middle. The mission's timer and counters (labels,
// values, bars) are noted the same way and go to the right edge as one block, under the money ("S    IGNAL" was torn, the line
// above it stayed in the middle). Clock, money and the rest of the HUD: not touched. SA_HUD_SCRIPT=0 / `hud script 0`: as before.
#pragma once

#include <cstdint>

class PS2Runtime;

namespace gtasa::hudscript
{
    void install(PS2Runtime &runtime);
    void keepWhole(bool on);
    enum class Owner : uint8_t
    {
        None,
        Screen,  // a text, menu, sprite or rectangle of the script
        Counter, // the mission's timer and counters
    };
    // The renderer's thread: whose the primitive is (count x,y pairs, the PS2's 640x448 pixels).
    Owner ownerOf(const float *xy, uint32_t count, bool text);
}

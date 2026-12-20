// [sa] PADLAYOUT: the Modern gamepad layout (controls.pad_layout, docs/CONTROLS.md "Gamepad layout"): in a car or on a motorbike the triggers are
// gas (R2 -> Cross) and brake (L2 -> Square), as in newer GTA games; Cross and Square take the triggers' old jobs (look right /
// left). Plain C++ (no game, no SDL): tests/pad_nav/pad_nav_check.cpp.
#pragma once

#include <cstdint>

namespace gtasa::padlayout
{
    // The pad report's bits (active low).
    constexpr uint16_t kL2 = 0x0100u, kR2 = 0x0200u, kCross = 0x4000u, kSquare = 0x8000u;

    constexpr uint16_t partner(uint16_t mask)
    {
        return mask == kR2 ? kCross : mask == kCross ? kR2 : mask == kL2 ? kSquare : kL2;
    }

    class Layout
    {
    public:
        // `btns`: the report; `keep`: bits (active high) the touch controls press, which show the PS2 buttons and keep them.
        // A button keeps the job it had when it went down until it is let go: getting out with the gas held does not change
        // the weapon, getting in with sprint held drives off.
        uint16_t apply(uint16_t btns, bool modern, uint16_t keep = 0)
        {
            constexpr uint16_t kAll[] = {kL2, kR2, kCross, kSquare};
            uint16_t out = btns | (kL2 | kR2 | kCross | kSquare);
            for (const uint16_t mask : kAll)
            {
                const bool down = (btns & mask) == 0 && (keep & mask) == 0;
                if (down && !(m_down & mask))
                    m_swapped = static_cast<uint16_t>(modern ? m_swapped | mask : m_swapped & ~mask);
                m_down = static_cast<uint16_t>(down ? m_down | mask : m_down & ~mask);
                if (down)
                    out &= static_cast<uint16_t>(~((m_swapped & mask) ? partner(mask) : mask));
                if (keep & mask)
                    out &= static_cast<uint16_t>(btns | ~mask);
            }
            return out;
        }

    private:
        uint16_t m_down = 0, m_swapped = 0;
    };
}

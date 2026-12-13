// The second screen's layout (src/game/sa_screen2_layout.h), headless. Built and run by tools/screen2_layout_check.py.
#include "game/sa_screen2_layout.h"

#include <cstdio>
#include <string>

using namespace gtasa::screen2;

namespace
{
    int g_fails = 0;
    void check(bool ok, const std::string &what)
    {
        if (!ok)
            std::printf("  FAIL %s\n", what.c_str()), ++g_fails;
    }
    bool boxFits(const Box &b, float w, float h) { return b.x0 >= 0.0f && b.y0 >= 0.0f && b.x1 <= w + 0.5f && b.y1 <= h + 0.5f; }
    bool noOverlap(const Box &a, const Box &b) { return a.x1 <= b.x0 + 0.5f || b.x1 <= a.x0 + 0.5f || a.y1 <= b.y0 + 0.5f || b.y1 <= a.y0 + 0.5f; }
}

int main()
{
    struct Size
    {
        float w, h, dpi;
    };
    int cases = 0;
    for (const Size &s : {Size{1240, 1080, 297}, {1080, 1240, 297}, {1920, 1080, 320}, {720, 1280, 260}, {640, 480, 220}, {1080, 2400, 420}, {3840, 2160, 160}})
        for (int buttons = 0; buttons <= 4; ++buttons)
            for (bool hud : {false, true})
            {
                ++cases;
                const std::string name = std::to_string(static_cast<int>(s.w)) + "x" + std::to_string(static_cast<int>(s.h)) + " buttons " +
                                         std::to_string(buttons) + (hud ? " hud" : "");
                const Plan p = layOut(s.w, s.h, std::min(s.w, s.h) * 0.012f, 48.0f * s.dpi / 160.0f, buttons, hud);
                check(p.buttonCount == buttons, name + ": a button each");
                for (int i = 0; i < p.buttonCount; ++i)
                {
                    const Box &b = p.buttons[i];
                    check(boxFits(b, s.w, s.h) && !b.empty(), name + ": a button leaves the screen");
                    check(b.h() >= s.dpi * 0.25f, name + ": a button lower than a quarter inch");
                    if (i)
                        check(noOverlap(p.buttons[i - 1], b), name + ": buttons overlap");
                    if (hud)
                        check(noOverlap(p.radar, b) && noOverlap(p.cluster, b), name + ": a button over the HUD");
                }
                check(hud == (p.radarK > 0.0f) && hud == (p.clusterK > 0.0f), name + ": the HUD when it is asked for");
                if (!hud)
                    continue;
                check(boxFits(p.radar, s.w, s.h) && boxFits(p.cluster, s.w, s.h), name + ": the HUD leaves the screen");
                check(noOverlap(p.radar, p.cluster), name + ": the radar over the cluster");
                check(std::fabs(p.radar.w() / p.radar.h() - kRadarPs2.w() * kPixelAspect / kRadarPs2.h()) < 0.01f, name + ": the radar's shape");
                check(p.radar.w() > std::min(s.w, s.h) * 0.4f, name + ": a small radar");
            }
    const Plan none = layOut(0.0f, 0.0f, 0.0f, 48.0f, 3, true);
    check(none.buttonCount == 0 && none.radarK == 0.0f, "no size: nothing");
    std::printf("screen2 layout: %d cases, %d failure(s)\n", cases, g_fails);
    return g_fails ? 1 : 0;
}

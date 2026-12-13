// [sa] What goes where on the second screen (docs/ANDROID.md "A second screen"), plain arithmetic (tests/screen2_layout): the game's radar
// as large as its side allows, the weapon / clock / bars / money / stars block beside it (a wide screen) or above it (a tall
// one), and a row of buttons for a thumb along the bottom.
#pragma once

#include <algorithm>
#include <cmath>

namespace gtasa::screen2
{
    struct Box
    {
        float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
        float w() const { return x1 - x0; }
        float h() const { return y1 - y0; }
        bool empty() const { return x1 <= x0 || y1 <= y0; }
    };

    // The two parts in the game's 640 x 448 picture, with what reaches over their edges (sa_hudplace.h kBox: the blips on the
    // radar's rim, the widest money).
    constexpr Box kRadarPs2{26.0f, 330.0f, 148.0f, 440.0f};
    constexpr Box kClusterPs2{480.0f, 12.0f, 622.0f, 134.0f};
    // A PS2 pixel of the 4:3 picture is narrower than tall.
    constexpr float kPixelAspect = (4.0f / 3.0f) / (640.0f / 448.0f);
    constexpr int kMaxButtons = 4;

    struct Plan
    {
        Box radar, cluster;              // on the screen, the parts' shape kept
        float radarK = 0.0f, clusterK = 0.0f; // screen pixels per PS2 line (0: no HUD)
        Box buttons[kMaxButtons];
        int buttonCount = 0;
    };

    // The largest `part` of the right shape in `area`, centred; its scale in `k`.
    inline Box fitPart(const Box &part, const Box &area, float &k)
    {
        const float pw = part.w() * kPixelAspect, ph = part.h();
        k = std::max(0.0f, std::min(area.w() / pw, area.h() / ph));
        const float w = pw * k, h = ph * k, x = (area.x0 + area.x1 - w) * 0.5f, y = (area.y0 + area.y1 - h) * 0.5f;
        return {x, y, x + w, y + h};
    }

    // `finger`: a comfortable touch target in pixels. `hud`: the HUD is drawn there (else the buttons get the middle).
    inline Plan layOut(float w, float h, float inset, float finger, int buttons, bool hud)
    {
        Plan p;
        if (w < 32.0f || h < 32.0f)
            return p;
        const float gap = std::max(4.0f, std::min(w, h) * 0.02f);
        const Box all{inset + gap, inset + gap, w - inset - gap, h - inset - gap};
        p.buttonCount = std::clamp(buttons, 0, kMaxButtons);
        Box rest = all;
        if (p.buttonCount > 0)
        {
            const float bh = std::clamp(finger * 1.5f, all.h() * 0.08f, all.h() * (hud ? 0.16f : 0.3f));
            const float y1 = hud ? all.y1 : (all.y0 + all.y1 + bh) * 0.5f, y0 = y1 - bh;
            const float bw = (all.w() - gap * static_cast<float>(p.buttonCount - 1)) / static_cast<float>(p.buttonCount);
            for (int i = 0; i < p.buttonCount; ++i)
            {
                const float x = all.x0 + (bw + gap) * static_cast<float>(i);
                p.buttons[i] = {x, y0, x + bw, y1};
            }
            rest.y1 = y0 - gap;
        }
        if (!hud || rest.h() < 16.0f)
            return p;
        if (rest.w() >= rest.h()) // beside each other: the radar's side is the wider one
        {
            const float split = rest.x0 + rest.w() * 0.58f;
            p.radar = fitPart(kRadarPs2, {rest.x0, rest.y0, split - gap * 0.5f, rest.y1}, p.radarK);
            p.cluster = fitPart(kClusterPs2, {split + gap * 0.5f, rest.y0, rest.x1, rest.y1}, p.clusterK);
        }
        else
        {
            const float split = rest.y0 + rest.h() * 0.42f;
            p.cluster = fitPart(kClusterPs2, {rest.x0, rest.y0, rest.x1, split - gap * 0.5f}, p.clusterK);
            p.radar = fitPart(kRadarPs2, {rest.x0, split + gap * 0.5f, rest.x1, rest.y1}, p.radarK);
        }
        return p;
    }
}

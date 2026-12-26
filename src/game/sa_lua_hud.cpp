// [sa] Paints what Lua scripts drew (hud.text, hud.rect, ui.menu, free-text hud.print / hud.big / hud.help): on Dear ImGui's
// foreground list, which is drawn after the upscaler and the frame generation at the window's resolution, like the
// toasts. It follows display.hud (Keep 4:3 / Stretch / Screen edges) and the safe area. SA_LUA_HUD=0 draws nothing.
#include "game/sa_lua_hud.h"

#include "game/sa_camview.h"
#include "game/sa_hud.h"
#include "game/sa_lua.h"
#include "game/sa_overlaysync.h"
#include "platform/platform.h"
#include "platform/touch/touch.h"
#include "render/presenter.h"
#include "runtime/ps2_control.h"
#include "ui/theme.h"
#include "util/clock.h"
#include "util/env.h"

#include "imgui.h"
#include "imgui_internal.h" // ImTextCharFromUtf8

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <memory>
#include <mutex>

namespace gtasa::luahud
{
    namespace
    {
        std::atomic<uint32_t> g_frame{0};
        Model g_model;
        Buttons g_buttons;
        std::atomic<float> g_finger{0.0f}, g_top{0.0f};
        std::mutex g_placeMutex;
        Box g_boxes[3];                             // where the HUD was drawn last
        std::vector<touch::KeepOut::Rect> g_filled; // main thread: the boxes scripts drew in the last picture
        std::vector<touch::KeepOut::Rect> g_controls; // and the touch controls, in the same coordinates
        std::shared_ptr<const std::vector<float>> g_letters; // the width of each letter in a text 1 high
        float g_pixel = 1.0f;                                // theme::Metrics::px of the last picture
        constexpr float kFingerUnits = 9.0f / 25.4f * 135.0f; // 9 mm in the touch controls' units (touch::uiUnit)
        constexpr uint64_t kMouse = 1ull << 60;               // the mouse as a finger of Buttons

        // what textSize needs on the game's thread: where the HUD is, and the font's widths (they grow evenly with the size)
        void noteText(const Box (&boxes)[3], ImFont *font, float pixel)
        {
            static ImFont *done = nullptr;
            static std::shared_ptr<const std::vector<float>> letters;
            if (done != font)
            {
                constexpr float kRef = 64.0f;
                ImFontBaked *baked = font->GetFontBaked(kRef);
                if (!baked)
                    return;
                const float missing = baked->GetCharAdvance(0xFFFF); // never a letter: what is drawn for one the font does not have
                const bool before = baked->LoadNoRenderOnLayout;
                baked->LoadNoRenderOnLayout = true; // widths only: no picture of every letter
                auto all = std::make_shared<std::vector<float>>(0x10000);
                for (uint32_t c = 1; c < 0x10000; ++c)
                {
                    const ImWchar letter = static_cast<ImWchar>(c);
                    const float wide = letter == '\t' || font->IsGlyphInFont(letter) ? baked->GetCharAdvance(letter) : missing;
                    (*all)[c] = wide / baked->Size;
                }
                baked->LoadNoRenderOnLayout = before;
                done = font, letters = std::move(all);
            }
            std::lock_guard<std::mutex> lock(g_placeMutex);
            std::copy(std::begin(boxes), std::end(boxes), g_boxes);
            g_letters = letters, g_pixel = pixel;
        }
        // the pixels a text of this size is drawn with: theme::snap, at least 6
        float textPixels(const Box &b, float size, float pixel) { return std::max(pixel, std::round(std::max(6.0f, mapSize(b, size)) / pixel) * pixel); }

        // how large a finger is on this screen, and what is taken
        void noteScreen(const Box (&boxes)[3], const ImVec2 &origin)
        {
            const Box &mid = boxes[AnchorCentre];
            const float unit = mid.h / kH;
            touch::KeepOut ko;
            const bool controls = touch::active() && touch::hudKeepOut(ko);
            g_finger = unit > 0.0f && (controls || touch::touchPrimary()) ? std::min(80.0f, kFingerUnits * touch::uiUnit() / unit) : 0.0f;
            const float row = controls ? touch::topRowReserve() : 0.0f;
            g_top = row > 0.0f && unit > 0.0f ? (origin.y + row - mid.y) / unit : 0.0f; // below 0 where the screen is higher than the HUD's picture
            for (touch::KeepOut::Rect &r : ko.boxes)
                r.l += origin.x, r.r += origin.x, r.t += origin.y, r.b += origin.y;
            std::lock_guard<std::mutex> lock(g_placeMutex);
            g_controls = std::move(ko.boxes);
        }
        // the mouse taps the buttons too, while the game does not use it to look around
        void mouse()
        {
            const ImGuiIO &io = ImGui::GetIO();
            if (io.MouseSource == ImGuiMouseSource_TouchScreen || ps2control::hiddenMode())
                return;
            if (io.MouseClicked[0] && !platform::mouseCaptured() && !ps2control::gameInputBlocked())
                g_buttons.down(kMouse, io.MousePos.x, io.MousePos.y, static_cast<uint64_t>(sa_clock::nowMs()));
            else if (io.MouseReleased[0])
                g_buttons.up(kMouse, io.MousePos.x, io.MousePos.y, false);
        }

        ImU32 rgbaOf(uint8_t r, uint8_t g, uint8_t b, float alpha)
        {
            return IM_COL32(r, g, b, static_cast<int>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f));
        }
        float messageAlpha(const Message &m, uint64_t age)
        {
            const float left = static_cast<float>(m.ms) - static_cast<float>(age);
            return std::clamp(left / 300.0f, 0.0f, 1.0f); // the last 0.3 s
        }
    } // namespace

    Model &scriptHudModel() { return g_model; }
    Buttons &scriptButtons() { return g_buttons; }
    float fingerSize() { return g_finger.load(std::memory_order_relaxed); }
    float topRowEnd() { return g_top.load(std::memory_order_relaxed); }
    bool underControls(float x, float y, float w, float h, int anchor)
    {
        std::lock_guard<std::mutex> lock(g_placeMutex);
        const Box &b = g_boxes[std::clamp(anchor, 0, 2)];
        const float x0 = mapX(b, x), x1 = mapX(b, x + w), y0 = mapY(b, y), y1 = mapY(b, y + h);
        return std::any_of(g_controls.begin(), g_controls.end(), [&](const auto &r) { return x0 < r.r && x1 > r.l && y0 < r.b && y1 > r.t; });
    }
    bool textSize(const std::string &text, float size, float wrap, float &w, float &h)
    {
        Box b;
        float pixel = 1.0f;
        std::shared_ptr<const std::vector<float>> letters;
        {
            std::lock_guard<std::mutex> lock(g_placeMutex);
            b = g_boxes[AnchorCentre], pixel = g_pixel, letters = g_letters; // (the three boxes differ in their place only)
        }
        if (!letters || b.w <= 0.0f || b.h <= 0.0f)
            return false;
        const float px = textPixels(b, size, pixel);
        const auto next = [](const char *&p, const char *end) {
            unsigned int c = 0;
            p += std::max(1, ImTextCharFromUtf8(&c, p, end));
            return static_cast<uint32_t>(c);
        };
        const TextExtent t = textExtent(text, px, wrap * b.w / kW, next, [&](uint32_t c) { return (*letters)[c < letters->size() ? c : IM_UNICODE_CODEPOINT_INVALID] * px; });
        w = t.w * kW / b.w, h = t.h * kH / b.h;
        return true;
    }
    float belowScriptBoxes(float x0, float x1, float y0, float h)
    {
        const float gap = h * 0.15f;
        for (size_t n = 0; n <= g_filled.size(); ++n) // each round leaves one box behind
        {
            const auto r = std::find_if(g_filled.begin(), g_filled.end(), [&](const auto &b) { return x0 < b.r && x1 > b.l && y0 < b.b && y0 + h > b.t; });
            if (r == g_filled.end())
                break;
            y0 = r->b + gap;
        }
        return y0;
    }
    void setFrame(uint32_t frame) { g_frame.store(frame, std::memory_order_relaxed); }
    uint32_t frame() { return g_frame.load(std::memory_order_relaxed); }
} // namespace gtasa::luahud

namespace gtasa::lua
{
    // Draws (or with no list only measures) a text in which every figure takes the place of the widest one, in its middle.
    static ImVec2 evenText(ImDrawList *dl, ImFont *font, float px, ImVec2 at, ImU32 col, const std::string &text)
    {
        const auto wide = [&](const char *from, const char *to) { return font->CalcTextSizeA(px, FLT_MAX, 0.0f, from, to).x; };
        float cell = 0.0f, x = 0.0f;
        for (const char *d = "0123456789"; *d; ++d)
            cell = std::max(cell, wide(d, d + 1));
        for (const char *p = text.c_str(), *end = p + text.size(); p < end;)
        {
            const bool figure = *p >= '0' && *p <= '9';
            const char *q = p + 1;
            while (!figure && q < end && !(*q >= '0' && *q <= '9'))
                ++q;
            const float w = wide(p, q), room = figure ? cell : w;
            if (dl)
                dl->AddText(font, px, ImVec2(at.x + x + (room - w) * 0.5f, at.y), col, p, q);
            x += room, p = q;
        }
        return ImVec2(x, px);
    }

    void drawScriptHud()
    {
        using namespace gtasa::luahud;
        static const bool enabled = sa_env::defaultOn("SA_LUA_HUD");
        g_filled.clear();
        const ui::theme::Metrics &m = ui::theme::metrics();
        const int layout = hud::layout();
        Box boxes[3];
        for (int a = 0; a < 3; ++a)
            boxes[a] = boxFor(m.x0, m.y0, m.x1, m.y1, layout, a);
        ImFont *font = ImGui::GetFont();
        noteText(boxes, font, m.px);
        if (!enabled || !hud::hudShown())
        {
            touch::setScriptMenu(false);
            return g_buttons.show({}, 0);
        }
        noteScreen(boxes, ImGui::GetMainViewport()->Pos);
        ImVec2 pic0, pic1; // the game's picture: on an upright phone at the top, while the HUD's box is in the middle of the screen
        {
            const ImGuiViewport *vp = ImGui::GetMainViewport();
            const float aspect = present::displayAspect(true);
            float x0 = 0, y0 = 0, w = 0, h = 0;
            present::fitRect(aspect, aspect, vp->Size.x, vp->Size.y, x0, y0, w, h);
            pic0 = ImVec2(vp->Pos.x + x0, vp->Pos.y + y0), pic1 = ImVec2(pic0.x + w, pic0.y + h);
        }
        static const bool touchTaps = (touch::setScriptFinger([](const touch::Finger &f) { // a finger on a script's button is not for the controls or the camera
                                           const uint64_t now = static_cast<uint64_t>(sa_clock::nowMs());
                                           const ImVec2 at = ImGui::GetMainViewport()->Pos;
                                           if (f.phase == touch::Phase::Down)
                                               return g_buttons.down(f.id, at.x + f.x, at.y + f.y, now);
                                           if (f.phase == touch::Phase::Move)
                                               return g_buttons.owns(f.id);
                                           return g_buttons.up(f.id, at.x + f.x, at.y + f.y, f.phase == touch::Phase::Cancel);
                                       }),
                                       true);
        (void)touchTaps;
        std::vector<Buttons::Area> areas;
        bool menuShown = false;
        ImDrawList *dl = ImGui::GetBackgroundDrawList(); // over the game, under our own menus and pages

        // one text: x, y script units; alpha scales the colour (messages fade)
        auto drawText = [&](const Box &b, float x, float y, float size, float wrapW, uint8_t align, bool shadow, ImU32 col, ImU32 shadowCol,
                            const std::string &text) {
            const float px = textPixels(b, size, m.px);
            const float wrap = wrapW > 0.0f ? wrapW * b.w / kW : 0.0f;
            const bool even = evenFigures(text, wrap);
            const ImVec2 ts = even ? evenText(nullptr, font, px, {}, 0, text) : font->CalcTextSizeA(px, FLT_MAX, wrap, text.c_str());
            float sx = mapX(b, x);
            sx -= align == AlignCentre ? ts.x * 0.5f : align == AlignRight ? ts.x : 0.0f;
            const float sy = mapY(b, y);
            if (shadow)
            {
                const float o = std::max(1.0f, m.px);
                if (even)
                    evenText(dl, font, px, ImVec2(sx + o, sy + o), shadowCol, text);
                else
                    dl->AddText(font, px, ImVec2(sx + o, sy + o), shadowCol, text.c_str(), nullptr, wrap);
            }
            if (even)
                return evenText(dl, font, px, ImVec2(sx, sy), col, text);
            dl->AddText(font, px, ImVec2(sx, sy), col, text.c_str(), nullptr, wrap);
            return ts;
        };

        // a way and the streets around it, as large as they fit; north is up
        const auto drawMap = [&](const MapPicture &map, ImVec2 p0, ImVec2 p1, float round, float unit, ImU32 colour) {
            dl->AddRectFilled(p0, p1, rgbaOf(10, 10, 14, 0.84f), round);
            const float edge = unit * 14.0f, scale = std::min((p1.x - p0.x - 2 * edge) / std::max(50.0f, map.x1 - map.x0), (p1.y - p0.y - 2 * edge) / std::max(50.0f, map.y1 - map.y0));
            const auto at = [&](const float *w) {
                return ImVec2((p0.x + p1.x) * 0.5f + (w[0] - (map.x0 + map.x1) * 0.5f) * scale, (p0.y + p1.y) * 0.5f - (w[1] - (map.y0 + map.y1) * 0.5f) * scale);
            };
            if (scale <= 0.0f || map.way.size() < 4)
                return;
            dl->PushClipRect(p0, p1, true);
            for (size_t i = 0; i + 3 < map.streets.size(); i += 4)
                dl->AddLine(at(&map.streets[i]), at(&map.streets[i + 2]), rgbaOf(150, 150, 160, 0.55f), std::max(1.0f, unit * 1.4f));
            std::vector<ImVec2> line;
            for (size_t i = 0; i + 1 < map.way.size(); i += 2)
                line.push_back(at(&map.way[i]));
            dl->AddPolyline(line.data(), static_cast<int>(line.size()), rgbaOf(0, 0, 0, 0.8f), 0, unit * 6.0f);
            dl->AddPolyline(line.data(), static_cast<int>(line.size()), colour, 0, unit * 3.5f);
            const auto dot = [&](ImVec2 c, ImU32 col) { dl->AddCircleFilled(c, unit * 6.0f, rgbaOf(0, 0, 0, 0.9f)), dl->AddCircleFilled(c, unit * 4.5f, col); };
            dot(line.back(), rgbaOf(232, 70, 60, 1.0f)), dot(line.front(), rgbaOf(110, 210, 110, 1.0f)); // the finish, and over it the start: a lap has both in one place
            dl->PopClipRect();
        };

        // a sign at a place in the world (hud.mark): a flag or a small triangle above it, below that the text and how far it is
        camview::View view;
        bool looked = false;
        const auto drawMark = [&](const Item &it) {
            if (!looked)
                view = overlaysync::shownView(), looked = true;
            const float at[3] = {it.x, it.y, it.w};
            float sx = 0, sy = 0;
            if (!view.ok || !camview::project(view, at, sx, sy) || sx < -0.05f || sx > 1.05f || sy < -0.05f || sy > 1.05f)
                return;
            const float away = std::sqrt((at[0] - view.pos[0]) * (at[0] - view.pos[0]) + (at[1] - view.pos[1]) * (at[1] - view.pos[1]) + (at[2] - view.pos[2]) * (at[2] - view.pos[2]));
            const float u = mapSize(boxes[AnchorCentre], 1.0f) * std::clamp(1.35f - away / 150.0f, 0.8f, 1.25f); // one script unit, larger when it is near
            const ImVec2 foot(pic0.x + sx * (pic1.x - pic0.x), pic0.y + sy * (pic1.y - pic0.y));
            const ImU32 col = rgbaOf(it.r, it.g, it.b, it.a / 255.0f), dark = rgbaOf(0, 0, 0, 0.75f * it.a / 255.0f);
            if (it.round > 0.0f)
            {
                const float pole = 30.0f * u, wide = 20.0f * u;
                dl->AddLine(ImVec2(foot.x, foot.y), ImVec2(foot.x, foot.y - pole), dark, 4.0f * u);
                dl->AddTriangleFilled(ImVec2(foot.x - u, foot.y - pole - 1.5f * u), ImVec2(foot.x + wide + 3.0f * u, foot.y - pole + 7.0f * u), ImVec2(foot.x - u, foot.y - pole + 15.5f * u), dark);
                dl->AddLine(ImVec2(foot.x, foot.y - u), ImVec2(foot.x, foot.y - pole), rgbaOf(235, 235, 235, it.a / 255.0f), 2.0f * u);
                dl->AddTriangleFilled(ImVec2(foot.x + u, foot.y - pole), ImVec2(foot.x + wide, foot.y - pole + 7.0f * u), ImVec2(foot.x + u, foot.y - pole + 14.0f * u), col);
            }
            else
            {
                dl->AddTriangleFilled(ImVec2(foot.x - 8.0f * u, foot.y - 12.0f * u), ImVec2(foot.x + 8.0f * u, foot.y - 12.0f * u), ImVec2(foot.x, foot.y + 1.5f * u), dark);
                dl->AddTriangleFilled(ImVec2(foot.x - 5.5f * u, foot.y - 10.5f * u), ImVec2(foot.x + 5.5f * u, foot.y - 10.5f * u), ImVec2(foot.x, foot.y - u), col);
            }
            if (it.text.empty())
                return;
            char far[32];
            std::snprintf(far, sizeof far, "  %.0f m", away);
            const std::string text = it.text + far;
            const float px = ui::theme::snap(std::max(6.0f, 12.0f * u));
            const ImVec2 size = evenText(nullptr, font, px, {}, 0, text), to(ui::theme::snap(foot.x - size.x * 0.5f), ui::theme::snap(foot.y + 3.0f * u));
            const float o = std::max(1.0f, m.px);
            for (const ImVec2 d : {ImVec2(-o, 0), ImVec2(o, 0), ImVec2(0, -o), ImVec2(o, o)})
                evenText(dl, font, px, ImVec2(to.x + d.x, to.y + d.y), dark, text);
            evenText(dl, font, px, to, col, text);
        };

        g_model.forEach(
            g_frame.load(std::memory_order_relaxed), static_cast<uint64_t>(sa_clock::nowMs()),
            [&](const Item &it) {
                if (it.kind == Item::Mark)
                    return drawMark(it);
                const Box &b = boxes[it.anchor > 2 ? 0 : it.anchor];
                const ImVec2 p0 = it.whole ? pic0 : ImVec2(mapX(b, it.x), mapY(b, it.y)), p1 = it.whole ? pic1 : ImVec2(mapX(b, it.x + it.w), mapY(b, it.y + it.h));
                if (it.kind == Item::Tap)
                {
                    areas.push_back({it.text, p0.x, p0.y, p1.x, p1.y});
                    if (it.round > 0.0f && g_buttons.pressed(it.text)) // round 0: a place without a button to see (unseen)
                        dl->AddRectFilled(p0, p1, rgbaOf(255, 255, 255, 0.25f), mapSize(b, it.round));
                }
                else if (it.kind == Item::Panel)
                {
                    menuShown = true;
                    ui::theme::panel(dl, p0.x, p0.y, p1.x, p1.y, mapSize(b, it.size));
                }
                else if (it.kind == Item::Selected)
                    ui::theme::selected(dl, p0.x, p0.y, p1.x, p1.y);
                else if (it.kind == Item::Title)
                {
                    const std::string title = ui::theme::capitals(it.text);
                    float px = ui::theme::snap(std::max(6.0f, mapSize(b, it.size)));
                    const float room = mapX(b, it.x + it.w) - mapX(b, it.x), need = font->CalcTextSizeA(px, FLT_MAX, 0.0f, title.c_str()).x;
                    if (need > room && room > 0.0f)
                        px = std::max(6.0f, px * room / need);
                    ui::theme::bold(dl, px, mapX(b, it.x), mapY(b, it.y), ui::theme::palette().accent, title.c_str());
                }
                else if (it.kind == Item::Arrow)
                {
                    // drawn pointing up in a square, then turned
                    const ImVec2 mid((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
                    const float u = std::min(p1.x - p0.x, p1.y - p0.y) * 0.5f;
                    const int way = static_cast<int>(it.size);
                    const auto at = [&](float x, float y) {
                        return way == 2 ? ImVec2(mid.x - x * u, mid.y - y * u) : way == 3 ? ImVec2(mid.x + y * u, mid.y - x * u) : way == 4 ? ImVec2(mid.x - y * u, mid.y + x * u) : ImVec2(mid.x + x * u, mid.y + y * u);
                    };
                    const ImU32 col = rgbaOf(it.r, it.g, it.b, it.a / 255.0f);
                    dl->AddTriangleFilled(at(0, -1), at(0.95f, 0.05f), at(-0.95f, 0.05f), col);
                    dl->AddQuadFilled(at(-0.36f, 0), at(0.36f, 0), at(0.36f, 1), at(-0.36f, 1), col);
                }
                else if (it.kind == Item::Map)
                {
                    if (it.map)
                        drawMap(*it.map, p0, p1, mapSize(b, it.round), mapSize(b, 1.0f), rgbaOf(it.r, it.g, it.b, it.a / 255.0f));
                }
                else if (it.kind == Item::Rect)
                {
                    const float r = mapSize(b, it.round);
                    if (!it.whole && it.size <= 0.0f && it.w < kW && it.a > 60) // (not a tint over the whole picture)
                        g_filled.push_back({p0.x, p0.y, p1.x, p1.y});
                    if (it.size > 0.0f)
                        dl->AddRect(p0, p1, rgbaOf(it.r, it.g, it.b, it.a / 255.0f), r, 0, std::max(1.0f, mapSize(b, it.size)));
                    else
                        dl->AddRectFilled(p0, p1, rgbaOf(it.r, it.g, it.b, it.a / 255.0f), r);
                }
                else
                    drawText(b, it.x, it.y, it.size, it.w, it.align, it.shadow, rgbaOf(it.r, it.g, it.b, it.a / 255.0f), rgbaOf(0, 0, 0, 0.75f * it.a / 255.0f), it.text);
            },
            [&](const Message &msg, uint64_t age) {
                const float a = messageAlpha(msg, age);
                if (a <= 0.0f)
                    return;
                if (msg.kind == Message::Print)
                    drawText(boxes[AnchorCentre], kW * 0.5f, 392.0f, 20.0f, 520.0f, AlignCentre, true, rgbaOf(255, 255, 255, a), rgbaOf(0, 0, 0, 0.8f * a), msg.text);
                else if (msg.kind == Message::Big)
                    drawText(boxes[AnchorCentre], kW * 0.5f, 150.0f, 38.0f, 560.0f, AlignCentre, true, rgbaOf(232, 190, 64, a), rgbaOf(0, 0, 0, 0.8f * a), msg.text);
                else
                {
                    const Box &b = boxes[AnchorLeft];
                    const float px = ui::theme::snap(std::max(6.0f, mapSize(b, 15.0f)));
                    const float wrap = 230.0f * b.w / kW;
                    const ImVec2 ts = font->CalcTextSizeA(px, FLT_MAX, wrap, msg.text.c_str());
                    const float pad = px * 0.6f, x0 = mapX(b, 22.0f), y0 = mapY(b, 24.0f);
                    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + ts.x + pad * 2.0f, y0 + ts.y + pad * 2.0f), rgbaOf(0, 0, 0, 0.72f * a), px * 0.4f);
                    dl->AddText(font, px, ImVec2(x0 + pad, y0 + pad), rgbaOf(255, 255, 255, a), msg.text.c_str(), nullptr, wrap);
                }
            });
        touch::setScriptMenu(menuShown);
        g_buttons.show(std::move(areas), static_cast<uint64_t>(sa_clock::nowMs()));
        mouse();
    }
} // namespace gtasa::lua

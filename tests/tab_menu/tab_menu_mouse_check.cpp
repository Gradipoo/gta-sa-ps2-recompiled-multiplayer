// The shared F5 menu (src/ui/tab_menu.cpp) under a simulated mouse: real menu code, real Dear ImGui, made-up pages. No SDL, no game:
//
//   python3 tools/tab_menu_mouse_check.py
//
// The pages have the trainer's kinds of rows. Every check finds what it clicks from what the menu says it drew (panelInfo, shellInfo).
#include "ui/tab_menu.h"

#include "core/input/prompt_device.h"
#include "platform/platform.h"
#include "platform/second_screen.h"
#include "platform/touch/touch.h"
#include "render/presenter.h"
#include "runtime/ps2_control.h"
#include "settings/settings.h"
#include "ui/gametext.h"

#include "imgui.h"

#include <chrono>
#include <cstdio>
#include <deque>
#include <map>
#include <string>
#include <thread>

// ---- what the menu asks of the rest of the port ----
namespace
{
    std::map<std::string, int> g_settings = {{"ui.scale", 100}, {"ui.menu_fit", 2}, {"ui.menu_sheet", 1}, {"ui.pad_nav", 1}, {"ui.tune_chips", 1}};
    bool g_keysDown[512] = {};
    bool g_captured = false;
}
namespace core::prompts
{
    Device active() { return Device::Keyboard; }
    std::string name(Button b, Device) { return b == Button::Cross ? "Enter" : b == Button::Circle ? "Backspace" : ""; }
    bool padPrompts() { return bool(); }
}
namespace platform
{
    float gamepadAxis(GamepadAxis) { return 0.0f; }
    bool gamepadButton(GamepadButton) { return false; }
    bool gamepadConnected() { return false; }
    bool keyDown(int k) { return g_keysDown[k]; }
    bool keyPressed(int) { return false; }
    const char *keyName(int) { return "F5"; }
    bool mouseDown(MouseButton) { return false; }
    bool mouseCaptured() { return g_captured; }
    UiScreen uiScreen() { return {}; }
    namespace second { bool inScope() { return false; } }
}
namespace present
{
    float displayAspect(bool) { return 16.0f / 9.0f; }
    void fitRect(float, float, float width, float height, float &x0, float &y0, float &w, float &h) { x0 = y0 = 0.0f, w = width, h = height; }
}
namespace ps2control
{
    void addCommand(const std::string &, CommandHandler) {}
    bool hiddenMode() { return false; }
    bool keyDown(int) { return false; }
    bool keyPressed(int) { return false; }
}
namespace settings
{
    void add(Spec) {}
    const Spec *byKey(const std::string &key)
    {
        static Spec scale;
        scale.choices = {{"90 %", 90}, {"100 %", 100}, {"110 %", 110}};
        return key == "ui.scale" ? &scale : nullptr;
    }
    bool set(const std::string &key, int v) { return g_settings[key] = v, true; }
    int value(const std::string &key) { return g_settings[key]; }
}
namespace touch
{
    float topRowBottom() { return 0.0f; }
    bool touchPrimary() { return false; }
    float uiUnit() { return 1.0f; }
}
namespace ui::gametext
{
    const EmbeddedLang kEmbedded[] = {{}};
    const int kEmbeddedCount = 0;
}

#ifdef TAB_MENU_SHOTS
void shot(const char *name); // a picture of the frame (not part of the check)
#else
static void shot(const char *) {}
#endif

namespace
{
    using ui::tabmenu::Row;
    int g_checks = 0, g_failures = 0;
    void check(bool ok, const std::string &what)
    {
        ++g_checks;
        if (!ok)
            ++g_failures, std::printf("FAIL %s\n", what.c_str());
    }

    // ---- the pages ----
    enum Page { Home, Skins, Spawn, Weather, Deep, Garage };
    struct Pages final : ui::tabmenu::Model
    {
        struct Level : ui::tabmenu::Cursor { Page id = Home; };
        std::deque<Level> stack;
        size_t at = kTop;
        bool open = false, god = false;
        int health = 100, money = 0, ran = 0, applied = 0, chipNow = 0, linked = 0;
        std::string picked;

        Level &cur() { return at < stack.size() ? stack[at] : stack.back(); }
        void push(Page p)
        {
            Level l;
            l.id = p;
            stack.push_back(l);
        }
        bool isOpen() const override { return open; }
        void close() override { open = false, ui::tabmenu::closed(); }
        void reset() override { stack.clear(), push(ui::tabmenu::nav().tab() == "vehicle" ? Spawn : Home); }
        size_t depth() const override { return at < stack.size() ? at + 1 : stack.size(); }
        ui::tabmenu::Cursor &cursor() override { return cur(); }
        void pop() override { stack.pop_back(); }
        bool cascades() const override { return true; }
        size_t stackDepth() const override { return stack.size(); }
        void view(size_t d) override { at = d; }
        Row sub(const char *label, Page p, bool peek = true)
        {
            Row r;
            r.kind = Row::Sub, r.label = label, r.peek = peek, r.enter = [this, p] { push(p); };
            return r;
        }
        void rows(std::vector<Row> &out) override
        {
            out.clear();
            const Page id = cur().id;
            if (id == Home)
            {
                Row g;
                g.kind = Row::Toggle, g.label = "God mode", g.on = god, g.enter = g.left = g.right = [this] { god = !god; };
                out.push_back(g);
                out.push_back(sub("Skin (player model)", Skins));
                Row a;
                a.label = "Refill health and armour", a.enter = [this] { ++ran; };
                out.push_back(a);
                Row h;
                h.kind = Row::Adjust, h.label = "Health", h.value = std::to_string(health);
                h.left = [this] { health -= 10; }, h.right = [this] { health += 10; }, h.enter = [this] { ++applied; };
                out.push_back(h);
                Row m;
                m.kind = Row::Adjust, m.label = "Money amount", m.value = std::to_string(money), m.longRange = true;
                m.left = [this] { money -= 1000; }, m.right = [this] { money += 1000; };
                out.push_back(m);
                out.push_back(sub("Weather", Weather));
                out.push_back(sub("Tuning garage", Garage, false));
                return;
            }
            const int n = id == Spawn ? 200 : id == Skins ? 40 : 6;
            if (id == Skins)
                out.push_back(sub("Mod peds", Deep));
            for (int i = 0; i < n; ++i)
            {
                Row r;
                r.label = (id == Spawn ? "Vehicle " : id == Skins ? "Ped " : id == Weather ? "Weather " : "Entry ") + std::to_string(i);
                r.item = i;
                out.push_back(r);
            }
        }
        void pick(const Row &r) override { picked = r.label; }
        void link(const std::string &) override { ++linked; }
        std::string help(const Row &r) override { return "What " + r.label + " does."; }
        std::string path() override { return depth() > 1 ? "Page" : ""; }
        std::string pageKey() override { return "/" + std::to_string(depth()) + "/" + std::to_string(cur().id); }
        int chipCount() override { return cur().id == Spawn || cur().id == Skins ? 14 : 0; }
        int chip() override { return chipNow; }
        std::string chipName(int i) override { return i ? "Category " + std::to_string(i) : "All"; }
        void chooseChip(int i) override { chipNow = (i + 14) % 14; }
    } g_pages;

    // ---- the mouse and the frames ----
    ImGuiIO &io() { return ImGui::GetIO(); }
    float g_x = 5.0f, g_y = 890.0f;
    void frames(int n = 1)
    {
        for (int i = 0; i < n; ++i)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
            io().DeltaTime = 1.0f / 120.0f;
            ImGui::NewFrame();
            ui::tabmenu::keys().begin(0);
            ui::tabmenu::follow(g_pages);
            if (g_pages.open)
                ui::tabmenu::frame(g_pages);
            ImGui::Render();
        }
    }
    void move(float x, float y, int steps = 1) // `steps` frames on the way
    {
        const float x0 = g_x, y0 = g_y;
        for (int i = 1; i <= steps; ++i)
        {
            g_x = x0 + (x - x0) * static_cast<float>(i) / static_cast<float>(steps), g_y = y0 + (y - y0) * static_cast<float>(i) / static_cast<float>(steps);
            io().AddMousePosEvent(g_x, g_y);
            frames();
        }
    }
    void button(bool down, int b = 0) { io().AddMouseButtonEvent(b, down), frames(2); }
    void click(int b = 0) { button(true, b), button(false, b); }
    void wheel(float notches) { io().AddMouseWheelEvent(0.0f, notches), frames(2); }
    void rest() { frames(45); } // longer than any dwell
    void tapKey(int k) { g_keysDown[k] = true, frames(2), g_keysDown[k] = false, frames(2); }

    float num(const std::string &s, const std::string &key) // "key=0.25"
    {
        const size_t i = s.find(" " + key + "=");
        return i == std::string::npos ? -1.0f : std::strtof(s.c_str() + i + key.size() + 2, nullptr);
    }
    const float W = 1600.0f, H = 900.0f;
    float g_scaleX = W; // the window's width now
    struct Panel { float x0, w, by, rowH, head; };
    Panel panel() // the last page
    {
        const std::string &s = ui::tabmenu::panelInfo();
        return {num(s, "x0") * g_scaleX, num(s, "w") * g_scaleX, num(s, "by") * H, num(s, "rowh") * H, num(s, "head") * H};
    }
    float rowY(const Panel &p, int i) { return p.by + p.rowH * (static_cast<float>(i) + 0.5f); }
    float tabY(int i) // the i-th tab; all in one group
    {
        const std::string &s = ui::tabmenu::shellInfo();
        return (num(s, "railtop") + num(s, "railsec") + num(s, "railrow") * (static_cast<float>(i) + 0.5f)) * H;
    }
    float railX() { return num(ui::tabmenu::shellInfo(), "rail") >= 0.0f ? 100.0f : -1.0f; }
    bool rail() { return ui::tabmenu::shellInfo().find(" rail=1,") != std::string::npos; }
    int sel() { return g_pages.stack.back().sel; }
    void fresh(const char *tab = "player", bool onRail = true) // the menu closed and opened again, the mouse away from it
    {
        if (g_pages.open)
            g_pages.close();
        frames(2);
        move(g_scaleX - 5.0f, H - 5.0f);
        g_pages.god = false, g_pages.health = 100, g_pages.money = g_pages.ran = g_pages.applied = g_pages.chipNow = 0, g_pages.picked.clear();
        g_pages.open = true;
        ui::tabmenu::nav().openAt(tab, onRail);
        frames(3);
    }

    void run()
    {
        // from the first screen (the tab list has the keys) one click on a row's label does what the row is for
        fresh();
        Panel p = panel();
        const float label = p.x0 + p.w * 0.25f;
        check(rail(), "the tab list is there");
        shot("1-opened");
        move(label, rowY(p, 0));
        check(!ui::tabmenu::nav().railFocus() && sel() == 0 && rail(), "the mouse on a row: the page has the keys, the tab list stays");
        check(panel().x0 == p.x0, "and the page does not move under the mouse");
        shot("2-hover");
        click();
        check(g_pages.god, "one click on an on / off row's label flips it");
        click();
        check(!g_pages.god, "one more flips it back");
        move(p.x0 + p.w - p.rowH, rowY(p, 0));
        click();
        check(g_pages.god, "a click on the switch flips it once");
        move(label, rowY(p, 2));
        click();
        check(g_pages.ran == 1, "one click runs an action");
        fresh();
        io().AddMousePosEvent(label, rowY(p, 2)), g_x = label, g_y = rowY(p, 2);
        io().AddMouseButtonEvent(0, true);
        frames(3);
        button(false);
        check(g_pages.ran == 1, "also when the pointer jumped there and clicked at once");
        // a click that slips a few pixels
        fresh();
        move(label, rowY(p, 2));
        button(true);
        move(label + 7.0f, rowY(p, 2) + 5.0f);
        button(false);
        check(g_pages.ran == 1, "a click that slips a few pixels is still a click");

        // a value: its arrows, held arrows, Go
        fresh();
        move(label, rowY(p, 3));
        const std::string info = ui::tabmenu::panelInfo();
        const float left = num(info, "left") * W, right = num(info, "right") * W, go = num(info, "go") * W;
        check(left > 0 && right > left && go > right, "a value with something to apply shows both arrows and Go to the mouse");
        shot("3-value");
        move(right, rowY(p, 3));
        click();
        check(g_pages.health == 110 && g_pages.applied == 0, "one click on an arrow is one step");
        move(left, rowY(p, 3));
        click();
        check(g_pages.health == 100, "and back");
        move(go, rowY(p, 3));
        click();
        check(g_pages.applied == 1 && g_pages.health == 100, "Go applies it");
        move(right, rowY(p, 3));
        button(true);
        frames(110); // about a second
        const int held = g_pages.health;
        button(false);
        check(held >= 150 && g_pages.health == held, "a held arrow repeats, and letting go adds no step: " + std::to_string(held) + " " + std::to_string(g_pages.health));
        move(label, rowY(p, 4));
        move(num(ui::tabmenu::panelInfo(), "right") * W, rowY(p, 4));
        button(true);
        frames(330);
        button(false);
        check(g_pages.money >= 100000, "a long range speeds up while held: " + std::to_string(g_pages.money));

        // the wheel scrolls the list under the mouse, and the row that comes under it is the one a click uses
        fresh("vehicle");
        p = panel();
        const float vx = p.x0 + p.w * 0.25f, vy = rowY(p, 4);
        move(vx, vy);
        check(sel() == 4, "hover selects");
        wheel(-1.0f);
        check(num(ui::tabmenu::panelInfo(), "top") == 3.0f && sel() == 7, "a notch of the wheel: three rows, the row under the mouse is highlighted");
        shot("4-wheel");
        click();
        check(g_pages.picked == "Vehicle 7", "and one click picks it: " + g_pages.picked);
        wheel(-100.0f);
        frames(5);
        check(num(ui::tabmenu::panelInfo(), "top") > 185.0f, "a fast wheel is not lost");
        wheel(100.0f);
        // the scroll bar
        const float barX = p.x0 + p.w - 3.0f, listH = num(ui::tabmenu::panelInfo(), "shown") * p.rowH;
        move(barX, p.by + 4.0f);
        button(true);
        move(barX + 40.0f, p.by + listH * 0.5f, 5); // slips off sideways
        const float mid = num(ui::tabmenu::panelInfo(), "top");
        move(barX - p.w * 1.5f, p.by + listH + 50.0f, 5);
        const float end = num(ui::tabmenu::panelInfo(), "top");
        g_pages.picked.clear();
        button(false);
        check(mid > 70 && mid < 120 && end > 185 && g_pages.stack.back().id == Spawn && g_pages.picked.empty(),
              "the scroll bar is pulled to the middle and the end, and clicks nothing: " + std::to_string(mid) + " " + std::to_string(end));
        // the categories
        const float chipY = p.by - p.rowH * 0.6f;
        move(p.x0 + p.w - 5.0f, chipY);
        click();
        move(p.x0 + p.w * 0.5f, chipY);
        click();
        check(g_pages.chipNow > 3, "the > beside the categories brings later ones, a click picks one: " + std::to_string(g_pages.chipNow));
        const int chip = g_pages.chipNow;
        wheel(-20.0f);
        click();
        check(g_pages.chipNow > chip, "the wheel over the categories scrolls them");
        shot("5-chips");

        // pages beside: hover opens one, its rows take the wheel and one click
        fresh();
        p = panel();
        move(label, rowY(p, 1));
        frames(2);
        check(g_pages.stack.size() == 2, "hovering a page row opens its page beside");
        const Panel q = panel();
        check(q.x0 > p.x0 + p.w * 0.9f, "to the right of it");
        shot("6-beside");
        move(q.x0 + q.w * 0.25f, rowY(q, 3), 12);
        check(g_pages.stack.size() == 2 && sel() == 3, "the way there across other rows keeps it open");
        wheel(-1.0f);
        check(g_pages.stack.size() == 2 && num(ui::tabmenu::panelInfo(), "top") == 3.0f, "the wheel scrolls it and does not close it");
        click();
        check(g_pages.picked == "Ped 5", "one click picks there: " + g_pages.picked);
        const float scale = static_cast<float>(g_settings["ui.scale"]);
        // the size buttons of the page beside: one button width left of the X
        {
            float fx = 0, fy = 0;
            ui::touchmenu::lastCloseButton(fx, fy);
            const float bs = 2.0f * (q.x0 + q.w - 4.0f - fx * W);
            move(fx * W - bs, fy * H);
            click();
            check(static_cast<float>(g_settings["ui.scale"]) > scale, "A+ works on the page beside too");
            g_settings["ui.scale"] = 100;
            frames(3);
        }
        // the right button goes back, page by page, then closes
        move(q.x0 + q.w * 0.25f, rowY(q, 3));
        click(1);
        check(g_pages.stack.size() == 1 && g_pages.open, "the right button closes the page under the mouse");
        move(label, rowY(p, 2));
        click(1);
        check(!g_pages.open, "and on the first page the menu");
        // three pages: a click in an earlier column acts on the row it was made on
        for (const float width : {W, 1300.0f}) // 1300: only the last two fit, the click makes the pages move under the mouse
        {
            io().DisplaySize.x = width;
            g_scaleX = width;
            fresh();
            const Panel first = panel();
            move(first.x0 + first.w * 0.25f, rowY(first, 1));
            frames(2);
            const Panel q = panel();
            move(q.x0 + q.w * 0.25f, rowY(q, 0), 12);
            frames(2);
            if (width != W)
            {
                check(g_pages.stack.size() == 2, "hovering does not open a page that would push the others along");
                click();
            }
            check(g_pages.stack.size() == 3, "a third page opens");
            shot(width == W ? "7-three" : "7-three-scrolled");
                const bool all = ui::tabmenu::shellInfo().find(" first=0") != std::string::npos;
                check(all == (width == W), "three pages fit only in the wide window");
                const Panel z = panel();
                const float x = z.x0 - (q.x0 - first.x0) + z.w * 0.25f; // the column left of the last: Skins
                io().AddMousePosEvent(x, rowY(q, 4)), g_x = x, g_y = rowY(q, 4);
                click();
                check(g_pages.stack.size() == 2 && g_pages.picked == "Ped 3", std::string("a click in the middle column picks there at once (") + (all ? "all fit" : "scrolled") + "): " + g_pages.picked);
        }
        io().DisplaySize.x = g_scaleX = W;

        // the tab list: a rest opens, crossing does not, a click opens at once
        fresh();
        move(railX(), tabY(1));
        rest();
        check(ui::tabmenu::nav().tab() == "vehicle", "resting on a tab shows its page");
        move(railX(), tabY(0));
        rest();
        p = panel();
        move(railX(), tabY(0));
        for (int i = 1; i <= 6; ++i) // quick, down across the others and right
            move(railX() + static_cast<float>(i) * (label - railX()) / 6.0f, tabY(0) + static_cast<float>(i) * 25.0f);
        check(ui::tabmenu::nav().tab() == "player", "the way from a tab to its page crosses other tabs and keeps it: " + ui::tabmenu::nav().tab());
        move(railX(), tabY(1));
        click();
        check(ui::tabmenu::nav().tab() == "vehicle", "a click on a tab opens it at once");
        move(railX(), tabY(2));
        rest();
        check(ui::tabmenu::nav().tab() == "vehicle" && g_pages.linked == 0, "resting on a tab that opens a window does nothing");
        click();
        check(g_pages.linked == 1, "a click does");

        // the keys still work, and the wheel of a captured mouse
        fresh("player", false);
        tapKey(platform::KEY_DOWN);
        tapKey(platform::KEY_DOWN);
        tapKey(platform::KEY_ENTER);
        check(sel() == 2 && g_pages.ran == 1, "Down, Down, Enter");
        g_captured = true;
        tapKey(platform::KEY_WHEEL_DOWN);
        check(sel() == 3, "a captured mouse's wheel moves the highlight");
        g_captured = false;
        tapKey(platform::KEY_WHEEL_DOWN);
        check(sel() == 3, "a free one's does not move it twice");

        // a small window: one page at a time, the tab list stays beside it
        io().DisplaySize = ImVec2(1000.0f, 700.0f);
        fresh();
        check(rail(), "a small window has the tab list");
        const std::string small = ui::tabmenu::panelInfo();
        const float sx = (num(small, "x0") + num(small, "w") * 0.25f) * 1000.0f, sy = (num(small, "by") + num(small, "rowh") * 0.5f) * 700.0f;
        move(sx, sy);
        check(rail(), "and keeps it when the mouse goes into the page");
        click();
        check(g_pages.god, "one click there too");
        shot("8-small");
        io().DisplaySize = ImVec2(W, H);
    }
}

int main()
{
    ImGui::CreateContext();
    io().DisplaySize = ImVec2(W, H);
    io().IniFilename = nullptr;
    io().BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io().ConfigInputTrickleEventQueue = false;
    if (const char *font = std::getenv("TAB_MENU_FONT"))
        io().Fonts->AddFontFromFileTTF(font, 16.0f);
    using ui::unified::TabKind;
    ui::unified::setTabs({{"player", "Player", "Game", "", "", TabKind::Page, nullptr},
                          {"vehicle", "Vehicle", "Game", "", "", TabKind::Page, nullptr},
                          {"multiplayer", "Multiplayer", "Game", "", "", TabKind::Link, nullptr},
                          {"world", "World", "Game", "", "", TabKind::Page, nullptr},
                          {"teleport", "Teleport", "Game", "", "", TabKind::Page, nullptr},
                          {"mods", "Mods", "Game", "", "", TabKind::Page, nullptr}});
    run();
    std::printf("tab menu mouse check: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}

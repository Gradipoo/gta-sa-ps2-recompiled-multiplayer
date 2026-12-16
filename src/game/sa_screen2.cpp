// [sa] See sa_screen2.h.
#include "game/sa_screen2.h"

#include "game/sa_hud.h"
#include "game/sa_screen2_layout.h"
#include "platform/second_screen.h"
#include "render/gs_hud_second.h"
#include "render/second_screen.h"
#include "runtime/ps2_control.h"
#include "settings/settings.h"
#include "ui/gametext.h"
#include "ui/menu_touch.h"
#include "ui/overlay_exit.h"
#include "ui/prompts_menus.h"
#include "ui/settings_menu.h"
#include "ui/theme.h"
#include "util/env.h"
#include "util/settings_rows.h"

#include "imgui.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace gtasa::screen2
{
    namespace
    {
        namespace ps = platform::second;
        namespace th = ui::theme;
        namespace tm = ui::touchmenu;

        enum Mode
        {
            Auto = 0, // menus and HUD, on a handheld's own second screen only (not on a TV or a monitor)
            Off = 1,
            Menus = 2,
            MenusHud = 3,
        };
        std::atomic<int> g_mode{Auto};

        // ---- the test display (SA_SECOND_SCREEN, `screen2 plug`) -----------------------------------------------------
        ps::Display g_test;
        std::atomic<bool> g_testPlugged{false};
        std::atomic<bool> g_testShown{false}; // its "window" was asked for
        std::mutex g_testMutex;

        void testShow(bool on)
        {
            ps::Display d;
            {
                std::lock_guard<std::mutex> lock(g_testMutex);
                d = g_test;
            }
            g_testShown = on;
            if (on && g_testPlugged.load())
                ps::surfaceReady(nullptr, d.width, d.height, d.dpi);
            else if (!on)
                ps::surfaceGone(0); // the main thread itself asks: it lets go at the next frame
        }

        bool plugTest(const std::string &spec)
        {
            int w = 0, h = 0;
            float dpi = 320.0f;
            if (std::sscanf(spec.c_str(), "%dx%d@%f", &w, &h, &dpi) < 2 || w < 64 || h < 64 || w > 8192 || h > 8192)
                return false;
            ps::Display d;
            d.present = true;
            d.builtIn = spec.find(" tv") == std::string::npos; // "... tv": a big display, which Auto leaves alone
            d.width = w, d.height = h, d.dpi = dpi;
            {
                std::lock_guard<std::mutex> lock(g_testMutex);
                g_test = d;
            }
            g_testPlugged = true;
            ps::setHost({&testShow, nullptr});
            ps::setDisplay(d);
            if (g_testShown.load()) // plugged in again while wanted: its surface comes back at once, as Android's does
                ps::surfaceReady(nullptr, w, h, dpi);
            return true;
        }

        void unplugTest() // from another thread than the main one, as Android's UI thread does
        {
            g_testPlugged = false;
            ps::setDisplay({});
            ps::surfaceGone(500);
        }

        // ---- the main thread ----------------------------------------------------------------------------------------
        bool g_live = false; // a display is there, or was at the last frame
        bool g_hudThere = false;
        uint32_t g_lostSeen = 0;
        int g_retries = 0;
        double g_lostAt = 0.0;
        Plan g_plan;
        int g_pressed = -1; // the button under the finger
        std::string g_note = "off";

        // the screens that are drawn there (settings_menu.cpp, sa_trainer.cpp); the others stay on the main one
        bool menuOpen()
        {
            static const char *const kThere[] = {"settings", "trainer", "modbay", "keymap", "textform", "achievements", "multiplayer", "saves", "report"};
            for (const ui::overlay::Info &i : ui::overlay::all())
                for (const char *id : kThere)
                    if (i.id == id && i.isOpen && i.isOpen())
                        return true;
            return false;
        }

        void openOverlay(const char *id)
        {
            for (const ui::overlay::Info &i : ui::overlay::all())
                if (i.id == id && i.open)
                    i.open();
        }

        struct Button
        {
            const char *label, *overlay;
        };
        std::vector<Button> homeButtons()
        {
            std::vector<Button> b;
            if (ui::prompts::trainerMenuOn())
                b.push_back({TR_NOOP("Trainer menu"), "trainer"});
            b.push_back({TR_NOOP("Settings"), "settings"});
            b.push_back({TR_NOOP("Multiplayer"), "multiplayer"});
            b.push_back({TR_NOOP("Achievements"), "achievements"});
            return b;
        }

        // Under the menus, into the texture: the game's HUD at the plan's places (present::second::setUnder)
        void drawUnder(rhi::Texture &target)
        {
            if (!g_hudThere || g_plan.radarK <= 0.0f)
                return;
            gs_hud_second::Place places[gs_hud_second::kParts];
            auto place = [](const Box &ps2, const Box &there, float k) {
                return gs_hud_second::Place{ps2.x0, ps2.y0, there.x0, there.y0, k * kPixelAspect, k};
            };
            places[gs_hud_second::Radar] = place(kRadarPs2, g_plan.radar, g_plan.radarK);
            places[gs_hud_second::Cluster] = place(kClusterPs2, g_plan.cluster, g_plan.clusterK);
            gs_hud_second::draw(target, places);
        }

        // No menu up: the buttons (the HUD is drawn under them)
        void homePage()
        {
            ps::Scope there;
            if (!ps::inScope())
                return;
            const th::Metrics &m = th::metrics();
            const th::Palette &pal = th::palette();
            int w = 0, h = 0;
            ps::size(w, h);
            const std::vector<Button> b = homeButtons();
            g_plan = layOut(static_cast<float>(w), static_cast<float>(h), ps::outputUiScreen().insetL, tm::targetSize(), static_cast<int>(b.size()), g_hudThere);
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            const tm::Pointer p = tm::pointer();
            const float px = p.x - ps::kOriginX;
            int over = -1;
            for (int i = 0; i < g_plan.buttonCount; ++i)
                if (const Box &r = g_plan.buttons[i]; px >= r.x0 && px < r.x1 && p.y >= r.y0 && p.y < r.y1)
                    over = i;
            static bool wasDown = false;
            if (p.down && !wasDown)
                g_pressed = over;
            const bool tapped = !p.down && wasDown && g_pressed >= 0 && over == g_pressed;
            for (int i = 0; i < g_plan.buttonCount; ++i)
            {
                const Box &r = g_plan.buttons[i];
                const ImVec2 a(ps::kOriginX + r.x0, r.y0), z(ps::kOriginX + r.x1, r.y1);
                const bool down = p.down && g_pressed == i && over == i;
                const float round = r.h() * 0.2f;
                dl->AddRectFilled(a, z, down ? pal.accent : pal.control, round);
                dl->AddRect(a, z, pal.controlLine, round, 0, std::max(1.0f, m.px * 1.5f));
                const float fs = th::snap(std::min(m.title, r.h() * 0.36f)), pad = fs * 0.5f;
                const std::string label = th::ellipsize(b[static_cast<size_t>(i)].label, fs, r.w() - pad * 2.0f);
                const float tw = th::font()->CalcTextSizeA(fs, 1e9f, 0.0f, label.c_str()).x;
                dl->AddText(th::font(), fs, ImVec2(a.x + (r.w() - tw) * 0.5f, (a.y + z.y - fs) * 0.5f), down ? pal.onAccent : pal.text, label.c_str());
            }
            if (!p.down)
                g_pressed = tapped ? g_pressed : -1;
            wasDown = p.down;
            if (tapped)
            {
                const char *id = b[static_cast<size_t>(g_pressed)].overlay;
                g_pressed = -1;
                wasDown = false;
                ui::overlay::setTouchOwned(true); // opened by a finger here: the pad stays with the game
                openOverlay(id);
                std::fprintf(stderr, "[screen2] opened %s\n", id);
            }
        }
    }

    bool menusThere() { return ps::outputActive() && g_mode.load(std::memory_order_relaxed) != Off; }

    void frame()
    {
        if (!ps::displayPresent() && !g_live)
            return;
        g_live = ps::displayPresent();
        const int mode = g_mode.load(std::memory_order_relaxed);
        const ps::Display d = ps::secondDisplay();
        bool want = g_live && mode != Off && (mode != Auto || d.builtIn) && present::second::supported();
        // the window was lost without the system saying so: asked for again, three times at most for one display
        if (!g_live)
            g_retries = 0;
        if (const uint32_t lost = present::second::lostCount(); lost != g_lostSeen)
        {
            g_lostSeen = lost;
            g_lostAt = ImGui::GetTime();
            if (g_retries++ < 3)
                ps::want(false); // and wanted again below
        }
        else if (g_retries && g_retries <= 3 && ps::outputActive() && ImGui::GetTime() > g_lostAt + 10.0)
            g_retries = 0; // it holds
        if (g_retries > 3)
            want = false;
        ps::want(want);

        const bool active = ps::outputActive();
        const bool menu = active && menuOpen();
        // a menu fills the screen: the HUD is back in the main picture for as long
        const bool hud = active && !menu && (mode == MenusHud || mode == Auto);
        if (hud != g_hudThere)
        {
            g_hudThere = hud;
            gs_hud_second::setOn(hud);
            hud::setSecondScreen(hud);
        }
        if (ui::overlay::touchOwned() && (!menu || ui::settingsMenuWaitingForKey()))
            ui::overlay::setTouchOwned(false); // closed; or a field that wants the keyboard or the pad
        if (!active)
        {
            g_note = "off";
            return;
        }
        present::second::setUnder(&drawUnder);
        present::second::setPeriodMs(menu || ps::secondFingerDown() ? 16.0 : 33.0);
        if (!menu)
            homePage();
        g_note = menu ? "menu" : hud ? "hud" : "buttons";
    }

    void registerSettings()
    {
        settings::Spec s = settings::Rows{"Display", "Second screen"}.spec(
            "display.second_screen", "Show there",
            "What a second display shows. Auto: menus and the HUD, on a handheld's own second screen.", settings::Type::Choice, Auto,
            "SA_SECOND_SCREEN_MODE");
        s.choices = {{"Auto", Auto}, {"Off", Off}, {"Menus", Menus}, {"Menus and HUD", MenusHud}};
        s.shown = [] { return ps::displayPresent(); };
        s.onChange = [](int v) { g_mode = v; };
        settings::add(s);
    }

    void install()
    {
        ps::installHost();
        if (const char *e = sa_env::nonEmpty("SA_SECOND_SCREEN"))
            if (!plugTest(e))
                std::fprintf(stderr, "[screen2] SA_SECOND_SCREEN=%s not understood (WxH or WxH@dpi)\n", e);
        ps2control::addCommand("screen2", [](const std::string &args, ps2control::Reply reply) {
            const size_t space = std::min(args.find(' '), args.size());
            const std::string verb = args.substr(0, space), rest = space < args.size() ? args.substr(space + 1) : "";
            if (verb.empty() || verb == "state")
            {
                int w = 0, h = 0;
                ps::size(w, h);
                const present::second::Stats s = present::second::outputStats();
                char b[320];
                std::snprintf(b, sizeof b,
                              "ok display=%d active=%d size=%dx%d shows=%s mode=%d hudverts=%u touchowned=%d drawn=%llu shown=%llu skipped=%llu "
                              "opened=%llu lost=%u draw_ms=%.3f show_ms=%.3f",
                              ps::displayPresent() ? 1 : 0, ps::outputActive() ? 1 : 0, w, h, g_note.c_str(), g_mode.load(), gs_hud_second::drawn(),
                              ui::overlay::touchOwned() ? 1 : 0, static_cast<unsigned long long>(s.drawn), static_cast<unsigned long long>(s.shown),
                              static_cast<unsigned long long>(s.skipped), static_cast<unsigned long long>(s.opened), present::second::lostCount(),
                              s.drawn ? s.drawMs / static_cast<double>(s.drawn) : 0.0, s.drawn ? s.showMs / static_cast<double>(s.drawn) : 0.0);
                return reply(b);
            }
            if (verb == "buttons") // their middles, 0..1 of the screen
            {
                int w = 0, h = 0;
                ps::size(w, h);
                std::string out = "ok";
                const std::vector<Button> b = homeButtons();
                for (int i = 0; i < g_plan.buttonCount && w && h && i < static_cast<int>(b.size()); ++i)
                {
                    const Box &r = g_plan.buttons[i];
                    char t[96];
                    std::snprintf(t, sizeof t, " %s=%.4f,%.4f", b[static_cast<size_t>(i)].overlay, (r.x0 + r.x1) * 0.5f / static_cast<float>(w),
                                  (r.y0 + r.y1) * 0.5f / static_cast<float>(h));
                    out += t;
                }
                return reply(out);
            }
            if (verb == "plug")
                return reply(plugTest(rest) ? "ok" : "error usage: screen2 plug WxH[@dpi] [tv]");
            if (verb == "unplug")
            {
                std::thread(unplugTest).detach(); // the control channel answers on the main thread, which must let go of it
                return reply("ok");
            }
            if (verb == "touch")
            {
                char what[16] = "";
                float fx = 0.0f, fy = 0.0f;
                int w = 0, h = 0;
                ps::size(w, h);
                if (std::sscanf(rest.c_str(), "%15s %f %f", what, &fx, &fy) != 3)
                    return reply("error usage: screen2 touch down|move|up|cancel FX FY (0..1)");
                const std::string k = what;
                const int phase = k == "down" ? 0 : k == "move" ? 1 : k == "up" ? 2 : 3;
                ps::touch(phase, 1, fx * static_cast<float>(w), fy * static_cast<float>(h));
                return reply("ok");
            }
            if (verb == "shot")
            {
                std::vector<uint8_t> rgb;
                int w = 0, h = 0;
                if (rest.empty() || !present::second::readOutput(rgb, w, h) || !platform::writePng(rest.c_str(), rgb.data(), w, h))
                    return reply("error no picture");
                return reply("ok " + std::to_string(w) + "x" + std::to_string(h));
            }
            reply("error usage: screen2 [state | buttons | plug WxH[@dpi] [tv] | unplug | touch down|move|up|cancel FX FY | shot FILE]");
        });
    }
}

// See multiplayer_page.h.
#include "ui/multiplayer_page.h"

#include "game/sa_net.h"
#include "game/sa_trainer.h"
#include "platform/platform.h"
#include "runtime/ps2_control.h"
#include "settings/settings.h"
#include "ui/gametext.h"
#include "ui/list_scroll.h"
#include "ui/menu_touch.h"
#include "ui/overlay_exit.h"
#include "ui/pad_nav.h"
#include "ui/settings_menu.h"
#include "ui/text_form.h"
#include "ui/theme.h"
#include "util/str.h"

#include "imgui.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace ui::mppage
{
    namespace
    {
        namespace tm = ui::touchmenu;
        namespace th = ui::theme;
        namespace net = gtasa::net;
        using gametext::tagged;

        std::atomic<bool> g_open{false};
        bool g_fromMenu = false;
        std::string g_backTab;
        int g_sel = 0;
        float g_off = 0.0f;
        tm::Gesture g_gesture;
        std::string g_notice; // why the last press did nothing
        double g_leaveUntil = 0.0;

        // the control channel's requests, taken by the next frame
        std::atomic<int> g_cmdOpen{0}, g_cmdSel{-1}, g_cmdGo{0};
        std::mutex g_stateMu;
        std::string g_state = "closed";

        // the reasons the session gives (net/session.cpp) and sa_net.cpp's own, looked up where they are shown
        [[maybe_unused]] constexpr const char *kReasons[] = {
            TR_NOOP("It ended."), TR_NOOP("The game is full."), TR_NOOP("The two games are different versions. Both need the same one."),
            TR_NOOP("The host ended the game."), TR_NOOP("No connection to the other game."), TR_NOOP("The join code is wrong."),
            TR_NOOP("That is no address. It looks like 192.168.1.20"), TR_NOOP("Finish or leave your mission first."),
            TR_NOOP("Multiplayer: you are in"), TR_NOOP("Multiplayer ended")};

        int savedPlayers()
        {
            const int n = std::atoi(settings::state("net.players").c_str());
            return n >= 2 && n <= sa_net::kMaxPlayers ? n : sa_net::kMaxPlayers;
        }
        // the code for this player's own games: made once, so friends can keep it; "off" when switched off
        std::string savedCode()
        {
            std::string c = settings::state("net.code");
            if (c.empty())
                settings::setState({{"net.code", c = net::newCode()}});
            return c == "off" ? std::string() : c;
        }
        void sayBelow(const std::string &why) { g_notice = why; }

        // ---- the forms ----
        void askName()
        {
            textform::Form f;
            f.title = TR_NOOP("Your name");
            f.note = TR_NOOP("The others see it over your head. Up to 15 letters.");
            f.fields = {{TR_NOOP("Name"), net::ownName(), 15}};
            f.onSave = [](const std::vector<std::string> &v) { net::setOwnName(v[0]); };
            textform::openForm(std::move(f));
        }
        void askJoin(const std::string &address, bool code)
        {
            textform::Form f;
            f.title = TR_NOOP("Join a game");
            f.note = code ? TR_NOOP("The host sees the address and the join code on this page. Leave the code empty when there is none.")
                          : TR_NOOP("The host sees the address on this page.");
            f.saveLabel = TR_NOOP("Join");
            f.fields = {{TR_NOOP("Address"), address.empty() ? settings::state("net.address") : address, 40},
                        {TR_NOOP("Join code"), settings::state("net.joincode"), 20}};
            f.onSave = [](const std::vector<std::string> &v) {
                settings::setState({{"net.address", v[0]}, {"net.joincode", v[1]}});
                sayBelow(net::joinGame(v[0], v[1]));
            };
            textform::openForm(std::move(f));
        }

        // ---- the rows ----
        struct Row
        {
            enum Kind { Heading, Info, Action, Choice } kind;
            std::string label, value, help;
            std::function<void()> go;       // Enter, a tap
            std::function<void(int)> turn; // left / right
            bool good = false;              // the value in green
        };
        void networkRows(std::vector<Row> &r, const net::Status &s)
        {
            r.push_back({Row::Heading, TR_NOOP("Join a game"), "", "", {}, {}});
            const std::vector<net::Found> found = net::foundGames();
            if (found.empty())
                r.push_back({Row::Info, TR_NOOP("Looking for games in your network..."), "", TR_NOOP("Games on the same Wi-Fi or cable network show up here by themselves."), {}, {}});
            for (const net::Found &g : found)
            {
                const bool full = g.players >= g.maxPlayers;
                const std::string note = !g.sameVersion ? std::string(TR_NOOP("Another version")) : full ? std::string(TR_NOOP("Full"))
                                         : g.code ? tagged("{0} of {1}, with a code", {std::to_string(g.players), std::to_string(g.maxPlayers)})
                                                  : tagged("{0} of {1}", {std::to_string(g.players), std::to_string(g.maxPlayers)});
                r.push_back({Row::Action, g.name.empty() ? g.address : tagged("Game of {0}", {g.name}), note, TR_NOOP("Joins this game. Your own world stays, the others appear in it."),
                             [g, full] {
                                 if (!g.sameVersion)
                                     return sayBelow("The two games are different versions. Both need the same one.");
                                 if (full)
                                     return sayBelow("The game is full.");
                                 g.code ? askJoin(g.address, true) : sayBelow(net::joinGame(g.address, ""));
                             },
                             {}, g.sameVersion && !full});
            }
            r.push_back({Row::Action, TR_NOOP("Join by address"), "", TR_NOOP("For a game that is not found by itself: type the address the host sees on this page."), [] { askJoin("", true); }, {}});
            (void)s;
        }
        // what the host chooses for everybody, before and during the game
        void ruleRows(std::vector<Row> &r)
        {
            const bool trainer = net::hostAllowsTrainer(), hurt = net::hostAllowsHurting();
            const auto flipTrainer = [=](int) { net::chooseRules(!trainer, hurt); };
            const auto flipHurt = [=](int) { net::chooseRules(trainer, !hurt); };
            r.push_back({Row::Choice, TR_NOOP("Trainer and cheats"), trainer ? TR_NOOP("Allowed") : TR_NOOP("Off for everybody"),
                         TR_NOOP("Off: nobody can use the trainer or the game's cheat codes, you included. Mods keep working."), [=] { flipTrainer(1); }, flipTrainer});
            r.push_back({Row::Choice, TR_NOOP("Players can hurt each other"), hurt ? TR_NOOP("On") : TR_NOOP("Off"),
                         TR_NOOP("On: bullets, fists, explosions and cars hurt the other players. God mode still protects whoever uses it."), [=] { flipHurt(1); }, flipHurt});
        }
        void hostRows(std::vector<Row> &r)
        {
            r.push_back({Row::Heading, TR_NOOP("Start a game"), "", "", {}, {}});
            const int n = savedPlayers();
            const auto players = [n](int d) { settings::setState({{"net.players", std::to_string(2 + (n - 2 + d + 3) % 3)}}); };
            r.push_back({Row::Choice, TR_NOOP("Players"), std::to_string(n), TR_NOOP("How many can play, you included."), [players] { players(1); }, players});
            const std::string code = savedCode();
            const auto flip = [code](int) { settings::setState({{"net.code", code.empty() ? net::newCode() : std::string("off")}}); };
            r.push_back({Row::Choice, TR_NOOP("Join code"), code.empty() ? std::string(TR_NOOP("Off")) : net::shownCode(code),
                         TR_NOOP("Only who has the code can join, and nobody else can read along. Off: everybody in your network can join. Off and on makes a new code."), [flip] { flip(1); }, flip});
            ruleRows(r);
            r.push_back({Row::Action, TR_NOOP("Start the game for others"), "", TR_NOOP("You keep playing as always. Others can join while your game runs."),
                         [n, code] { sayBelow(net::hostGame(n, code)); }, {}});
        }
        void sessionRows(std::vector<Row> &r, const net::Status &s)
        {
            r.push_back({Row::Heading, TR_NOOP("Players"), "", "", {}, {}});
            int others = 0;
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            {
                const net::Person &w = s.people[p];
                if (!w.here)
                    continue;
                others += p != s.id;
                const std::string where = p == s.id     ? std::string(TR_NOOP("You"))
                                          : w.riding    ? std::string(TR_NOOP("In your car"))
                                          : w.away >= 0 ? tagged("{0} m away", {std::to_string(static_cast<int>(w.away + 0.5f))})
                                                        : std::string(TR_NOOP("Not in the streets"));
                r.push_back({Row::Info, w.name, where, TR_NOOP("The radar and the map show the others. Next to a friend's car, the button that enters cars takes you along."), {}, {}, p == s.id});
            }
            if (s.phase == sa_net::Phase::Hosting)
            {
                r.push_back({Row::Heading, TR_NOOP("How others join"), "", "", {}, {}});
                const char *const help = TR_NOOP("In the same network your game is found by itself. Over the internet a VPN such as Tailscale or ZeroTier puts both in one network.");
                if (s.addresses.empty() && s.vpnAddresses.empty())
                    r.push_back({Row::Info, TR_NOOP("Your address"), TR_NOOP("No network"), help, {}, {}});
                for (size_t i = 0; i < s.addresses.size(); ++i)
                    r.push_back({Row::Info, i ? TR_NOOP("In another network") : TR_NOOP("Your address"), s.addresses[i],
                                 s.addresses.size() > 1 ? TR_NOOP("This device is in more than one network. Friends need the address of the one they are in too, such as your hotspot.") : help, {}, {}});
                for (const std::string &a : s.vpnAddresses)
                    r.push_back({Row::Info, TR_NOOP("In your VPN"), a, TR_NOOP("For friends in the same VPN, such as Tailscale. They type it under Join by address: games in a VPN are not found by themselves."), {}, {}});
                r.push_back({Row::Info, TR_NOOP("Join code"), s.code.empty() ? std::string(TR_NOOP("Off")) : net::shownCode(s.code), TR_NOOP("Tell it to the people you play with."), {}, {}});
            }
            if (s.phase == sa_net::Phase::Hosting)
                r.push_back({Row::Heading, TR_NOOP("Rules"), "", "", {}, {}}), ruleRows(r);
            else if (s.phase == sa_net::Phase::Joined)
            {
                r.push_back({Row::Heading, TR_NOOP("Rules"), "", "", {}, {}});
                r.push_back({Row::Info, TR_NOOP("Trainer and cheats"), s.rules & sa_net::NoTrainer ? TR_NOOP("Off for everybody") : TR_NOOP("Allowed"), TR_NOOP("The host chooses this."), {}, {}});
                r.push_back({Row::Info, TR_NOOP("Players can hurt each other"), s.rules & sa_net::PlayersHurt ? TR_NOOP("On") : TR_NOOP("Off"), TR_NOOP("The host chooses this."), {}, {}});
            }
            const bool ask = others > 0 && ImGui::GetTime() > g_leaveUntil;
            r.push_back({Row::Action, s.phase == sa_net::Phase::Hosting ? TR_NOOP("End the game") : TR_NOOP("Leave the game"), ask ? "" : others ? TR_NOOP("Press again") : "",
                         s.phase == sa_net::Phase::Hosting ? TR_NOOP("Ends it for everybody. Each player goes on alone.") : TR_NOOP("You go on alone in your own world."),
                         [ask] {
                             if (ask)
                                 g_leaveUntil = ImGui::GetTime() + 3.0;
                             else
                                 net::leaveGame(), g_notice.clear();
                         },
                         {}});
        }
        std::vector<Row> rowsOf(const net::Status &s)
        {
            std::vector<Row> r;
            const bool in = s.phase == sa_net::Phase::Hosting || s.phase == sa_net::Phase::Joined || s.phase == sa_net::Phase::Joining;
            if (in)
                sessionRows(r, s);
            const std::string name = net::ownName();
            if (in)
                r.push_back({Row::Heading, TR_NOOP("You"), "", "", {}, {}});
            r.push_back({Row::Action, TR_NOOP("Your name"), name, TR_NOOP("The others see it over your head."), askName, {}});
            if (!in)
                networkRows(r, s), hostRows(r);
            return r;
        }
        std::string headLine(const net::Status &s, ImU32 &col)
        {
            const th::Palette &P = th::palette();
            int n = 0;
            for (const net::Person &p : s.people)
                n += p.here;
            col = P.red;
            if (!g_notice.empty())
                return gametext::trs(g_notice);
            col = P.green;
            switch (s.phase)
            {
            case sa_net::Phase::Hosting: return gametext::trf("Your game is open. {0} of {1} players. No missions while you play together.", {std::to_string(n), std::to_string(s.maxPlayers)});
            case sa_net::Phase::Joined: return gametext::trf("You are in. {0} ms. No missions while you play together.", {std::to_string(static_cast<int>(std::max(0.0, s.ping) + 0.5))});
            case sa_net::Phase::Joining: return col = P.text, gametext::trs("Joining...");
            case sa_net::Phase::Ended:
                if (!s.why.empty())
                    return col = P.red, gametext::trs(s.why);
                break;
            default: break;
            }
            col = P.dim;
            return gametext::trs("Up to four people in one San Andreas: each on their own computer or phone, with their own disc.");
        }

        void leaveMultiplayer()
        {
            if (!g_open.exchange(false))
                return;
            g_notice.clear();
            ui::overlay::closed();
            if (g_fromMenu)
                ui::openSettingsMenu("");
            else if (!g_backTab.empty())
                gtasa::trainer::openTab(g_backTab);
            g_fromMenu = false;
            g_backTab.clear();
            std::lock_guard<std::mutex> l(g_stateMu);
            g_state = "closed";
        }
        bool pickable(const Row &r) { return r.kind != Row::Heading; }
        // the next row in that direction that is not a heading
        int moved(const std::vector<Row> &rows, int from, int d)
        {
            for (int k = from + d; k >= 0 && k < static_cast<int>(rows.size()); k += d)
                if (pickable(rows[static_cast<size_t>(k)]))
                    return k;
            return from;
        }
    }

    bool multiplayerShown() { return g_open.load(); }
    void showMultiplayer(bool fromSettingsMenu)
    {
        if (fromSettingsMenu)
            ui::closeSettingsMenu();
        g_fromMenu = fromSettingsMenu;
        g_backTab.clear();
        g_open = true;
    }
    void showMultiplayerFromTab(const std::string &tab)
    {
        g_fromMenu = false;
        g_backTab = tab;
        g_open = true;
    }

    void install()
    {
        ui::overlay::declare({"multiplayer", [] { return g_open.load(); }, [] { g_cmdOpen = 1; }, [] { g_cmdOpen = 2; }, nullptr});
        ps2control::addCommand("mppage", [](const std::string &args, ps2control::Reply reply) {
            std::string verb, rest;
            sa_util::splitVerb(args, verb, rest);
            if (verb == "open" || verb == "close")
                return g_cmdOpen = verb == "open" ? 1 : 2, reply("ok");
            if (verb == "sel")
                return g_cmdSel = std::atoi(rest.c_str()), reply("ok");
            if (verb == "go" || verb == "left" || verb == "right")
                return g_cmdGo = verb == "go" ? 1 : verb == "left" ? 2 : 3, reply("ok");
            std::lock_guard<std::mutex> l(g_stateMu);
            reply("ok " + g_state);
        });
    }

    void draw()
    {
        if (const int c = g_cmdOpen.exchange(0); c == 1 && !g_open.load())
            g_fromMenu = false, g_open = true;
        else if (c == 2)
            leaveMultiplayer();
        static bool wasOpen = false;
        const bool isUp = g_open.load(), fresh = isUp && !wasOpen;
        wasOpen = isUp;
        if (!isUp || ui::settingsMenuOpen())
            return;
        if (fresh)
        {
            ui::overlay::swallow(); // the press that opened it is not its close
            g_gesture.reset();
            g_off = 0.0f, g_sel = 0, g_leaveUntil = 0.0;
        }
        const net::Status s = net::status();
        std::vector<Row> rows = rowsOf(s);
        if (const int n = g_cmdSel.exchange(-1); n >= 0)
            g_sel = n;
        g_sel = std::clamp(g_sel, 0, static_cast<int>(rows.size()) - 1);
        if (!pickable(rows[static_cast<size_t>(g_sel)]))
            g_sel = moved(rows, g_sel, 1);

        const bool hidden = ps2control::hiddenMode(), form = ui::textform::blocksKeys(), touchy = tm::touchMode();
        ui::padnav::Tracker &pad = ui::padnav::tracker();
        const bool pn = ui::padnav::navOn();
        const auto key = [&](ImGuiKey k, int pk) { return !form && ((!hidden && ImGui::IsKeyPressed(k, true)) || ps2control::keyPressed(pk)); };
        const auto act = [&](ui::padnav::Act a) { return !form && pn && pad.repeat(a); };
        if (!form && !fresh && ui::overlay::keys().any())
        {
            leaveMultiplayer();
            wasOpen = false;
            return;
        }
        const int step = (key(ImGuiKey_DownArrow, platform::KEY_DOWN) || act(ui::padnav::Down)) - (key(ImGuiKey_UpArrow, platform::KEY_UP) || act(ui::padnav::Up));
        const int cmd = g_cmdGo.exchange(0);
        int turn = (key(ImGuiKey_RightArrow, platform::KEY_RIGHT) || act(ui::padnav::Right) || cmd == 3) - (key(ImGuiKey_LeftArrow, platform::KEY_LEFT) || act(ui::padnav::Left) || cmd == 2);
        bool go = cmd == 1 || (!form && !fresh && ((!hidden && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) ||
                                         ps2control::keyPressed(platform::KEY_ENTER) || (pn && pad.edge(ui::padnav::Accept))));
        if (step)
            g_sel = moved(rows, g_sel, step);
        tm::feed(g_gesture, tm::pointer());
        const tm::Pointer ptr = tm::pointer();
        const bool tapped = !form && !fresh && g_gesture.tapped();

        const th::Metrics &M = th::metrics();
        const th::Palette &P = th::palette();
        const float fs = M.small, body = M.body, line = th::lineAdvance(fs), inset = fs * 0.7f, margin = std::max(8.0f, fs * 0.6f);
        const float full = M.x1 - M.x0 - 2 * margin, width = touchy ? full : std::min(full, 48.0f * fs);
        const float x0 = (M.x0 + M.x1 - width) * 0.5f, x1 = x0 + width;
        const float y0 = std::max(M.y0, ImGui::GetMainViewport()->Pos.y + tm::topInset()) + margin, y1 = M.y1 - margin;
        ImGui::SetNextWindowPos(ImVec2(x0, y0), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(x1 - x0, y1 - y0), ImGuiCond_Always);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::ColorConvertU32ToFloat4(th::withAlpha(P.panel, 0.96f)));
        ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(P.controlLine));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
        bool close = false;
        if (ImGui::Begin("##mppage", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav))
        {
            ImDrawList *dl = ImGui::GetWindowDrawList();
            const float ix0 = x0 + inset, ix1 = x1 - inset;
            const float headH = touchy ? tm::targetSize() * 0.8f : body * 2.0f;
            tm::Rect back, shut;
            tm::headerButtons(x0, y0 + inset * 0.5f, x1, headH, false, P.accent, back, shut);
            th::bold(dl, body, ix0, y0 + inset * 0.5f + (headH - body) * 0.5f, P.accent, TR_NOOP("MULTIPLAYER"));
            close = tapped && shut.contains(g_gesture.downX(), g_gesture.downY());
            float y = y0 + headH + inset;
            ImU32 col = P.text;
            const std::string head = headLine(s, col);
            y += th::wrapped(dl, fs, ix0, y, ix1, y + line * 2.2f, col, head) + fs * 0.5f;
            const float helpH = line * (touchy ? 2.2f : 3.2f);
            const tm::Rect area{ix0, y, ix1, y1 - inset - helpH};

            const float rowH = std::max(line * 1.9f, touchy ? tm::targetSize() : 0.0f), headingH = line * 1.7f;
            ui::list::Layout layout;
            for (const Row &r : rows)
                layout.add(r.kind == Row::Heading ? headingH : rowH);
            ui::list::ListView view(area, layout, g_off);
            if (step || fresh)
                view.ensureVisible(g_sel > 0 && !pickable(rows[static_cast<size_t>(g_sel - 1)]) ? g_sel - 1 : g_sel, g_sel);
            if (!form)
                view.drag(g_gesture), view.wheel(ptr.wheel, rowH, ptr.x, ptr.y);
            view.clamp();
            if (tapped && area.contains(g_gesture.downX(), g_gesture.downY()))
                if (const int hit = view.itemAt(g_gesture.downX(), g_gesture.downY()); hit >= 0 && pickable(rows[static_cast<size_t>(hit)]))
                    g_sel = hit, go = true;
            int first = 0, last = -1;
            view.visible(first, last);
            dl->PushClipRect(ImVec2(area.x0, area.y0), ImVec2(area.x1, area.y1), true);
            for (int k = first; k <= last; ++k)
            {
                const Row &r = rows[static_cast<size_t>(k)];
                const float top = view.itemTop(k), bottom = view.itemBottom(k), mid = area.x0 + (area.x1 - area.x0) * 0.58f;
                if (r.kind == Row::Heading)
                {
                    th::text(dl, fs, area.x0 + fs * 0.2f, bottom - fs * 1.25f, area.x1, P.section, r.label);
                    continue;
                }
                if (k == g_sel)
                    th::selected(dl, area.x0, top, area.x1 - fs * 0.6f, bottom - 2.0f);
                const float ty = top + (bottom - top - body) * 0.5f, right = area.x1 - fs * 1.2f;
                const std::string value = gametext::trs(r.value);
                const std::string shown = r.kind == Row::Choice && k == g_sel ? "<  " + value + "  >" : value;
                const float vw = th::font()->CalcTextSizeA(body, 1e9f, 0.0f, shown.c_str()).x;
                th::text(dl, body, area.x0 + fs * 0.6f, ty, value.empty() ? right : std::max(mid, right - vw - fs), r.kind == Row::Info ? P.dim : P.text, r.label);
                if (!value.empty())
                    th::text(dl, body, std::max(mid, right - vw), ty, right + 1.0f, r.good ? P.green : r.kind == Row::Info ? P.text : P.accent, shown);
            }
            dl->PopClipRect();
            if (view.scrolls())
            {
                float a = 0, b = 0, c = 0;
                view.thumb(a, b, c);
                th::scrollbar(dl, area.x1 - fs * 0.3f, area.y0, area.y1, a, b, c, touchy ? fs * 0.5f : 0.0f);
            }
            dl->AddLine(ImVec2(ix0, area.y1 + fs * 0.2f), ImVec2(ix1, area.y1 + fs * 0.2f), P.separator);
            th::wrapped(dl, fs * 0.94f, ix0, area.y1 + fs * 0.45f, ix1, y1 - inset * 0.5f, P.help, rows[static_cast<size_t>(g_sel)].help);

            std::string t = "open=1 phase=" + std::to_string(static_cast<int>(s.phase)) + " sel=" + std::to_string(g_sel) + " head=" + gametext::plainText(head);
            for (size_t k = 0; k < rows.size(); ++k)
                t += " | " + std::to_string(k) + " " + gametext::plainText(rows[k].label) + (rows[k].value.empty() ? "" : ": " + gametext::plainText(rows[k].value));
            std::lock_guard<std::mutex> l(g_stateMu);
            g_state = std::move(t);
        }
        ImGui::End();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
        const Row r = rows[static_cast<size_t>(g_sel)]; // what it does may change the rows
        if (turn && r.turn)
            g_notice.clear(), r.turn(turn);
        else if (go && r.go)
            g_notice.clear(), r.go();
        if (close)
            leaveMultiplayer(), wasOpen = false;
    }
}

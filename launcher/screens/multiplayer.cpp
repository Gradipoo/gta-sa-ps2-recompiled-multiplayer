// The Multiplayer panel (docs/LAUNCHER.md "Multiplayer"), opened by the button beside Play: host or join, three steps each. It only
// starts the game, with the orders of model/netplay.h; hosting, joining and every rule are the game's (docs/MULTIPLAYER.md).
// Addresses are private: they are drawn here and go into the invite the player copies, never into a log. A picture made without a
// window (--screenshot) has made-up ones.
#include "shell.h"

#include "core/i18n.h"
#include "model/netplay.h"
#include "model/system.h"
#include "model/text_share.h"
#include "net/firewall.h"
#include "net/protocol.h"
#include "net/reach.h"
#include "platform/platform.h"
#include "ui/text_field.h"
#include "util/env.h"

#include <cmath>
#include <fstream>

namespace screens
{
    using namespace render;
    using core::mix;
    using core::withAlpha;
    using ui::ButtonStyle;
    namespace np = launcher::netplay;

    namespace
    {
        struct Page
        {
            int tab = 0; // 0 host, 1 join
            // host
            int players = sa_net::kUsualPlayers;
            std::string code; // "": asked for none (sa.ini net.code = off)
            std::vector<sa_net::Address> own;
            double ownAt = -100;
            // join
            std::string field;
            sa_net::Invite invite;
            bool understood = false, pasted = false;
            // a game chosen in the list: its address is the invite's then, only its code is asked
            bool picked = false;
            sa_net::FoundGame game;
            std::string code2; // what is typed as its code
            np::Search demo;   // pictures
        } g;

        sa_net::ReachCheck mpReach; // "Check connection"

        bool offscreen() { return shell.options.screenshot; }

        void readOwn()
        {
            g.ownAt = ui::state.wall;
            g.own = offscreen() ? std::vector<sa_net::Address>{{0xC0A80114u, sa_net::kDefaultPort}, {0x64656667u, sa_net::kDefaultPort}} // 192.168.1.20, 100.101.102.103
                                : np::inviteAddresses();
        }

        std::string mpOwnVersion(const App &app)
        {
            const std::string v = app.installedVersionText();
            return v.substr(0, v.find(' '));
        }

        std::string invite(const App &app) { return sa_net::inviteText({g.own, g.code, mpOwnVersion(app)}); }

        // A pasted or typed text: what is in it. An invite is shown short in the one-line field, its version is kept beside it.
        void takeInvite(const std::string &text)
        {
            mpReach.stop(); // its answer was another address's
            g.picked = false;
            const std::string kept = g.understood && text == np::shortText(g.invite) ? g.invite.version : std::string();
            g.understood = np::understand(text, g.invite);
            if (g.understood && !g.invite.version.empty())
                g.field = np::shortText(g.invite);
            else
                g.field = text;
            if (g.invite.version.empty())
                g.invite.version = kept;
        }

        void renewCode(App &app)
        {
            g.code = sa_net::freshCode();
            app.setGameKeys({{"net.code", g.code}});
        }

        // the circled number and the step's title; returns the column its content has
        Rect stepHead(Rect r, float &y, int number, std::string_view title)
        {
            const float d = px(24);
            circle(r.x + d * 0.5f, y + d * 0.5f, d * 0.5f, withAlpha(theme::kPink, 0.16f));
            ui::label(kFontSemibold, px(theme::smallText()), {r.x, y, d, d}, theme::kPink, std::to_string(number), ui::Align::Centre);
            const Rect in{r.x + d + px(12), y, r.w - d - px(12), 0};
            const float h = ui::paragraphHeight(kFontSemibold, px(theme::bodyText()), in.w, title, 1.3f);
            ui::paragraph(kFontSemibold, px(theme::bodyText()), {in.x, y + px(2), in.w, 0}, theme::kText, title, 1.3f);
            y += std::max(d, h + px(2)) + px(8);
            return in;
        }

        void startWith(App &app, np::Start how)
        {
            how.withoutMods = app.settings.mpWithoutMods;
            how.freeRoam = !app.settings.mpOwnSave;
            play(app, &how);
            if (app.gameRunning)
                shell.sheet = Sheet::None;
        }

        // wide, as tall as Home's: the panel's one main button
        bool mpStartButton(Rect in, float &y, const std::string &label, bool enabled)
        {
            const bool pressed = ui::button(label, {in.x, y, in.w, px(theme::tap(44))}, ButtonStyle::Primary, theme::icon::kPlay, enabled);
            y += px(theme::tap(44) + 10);
            return pressed;
        }

        void mpCopyInvite(const std::string &text)
        {
            bool ok = true;
            if (const std::string to = sa_env::strOr("SA_LAUNCHER_TEST_COPY"); !to.empty()) // a check: the real clipboard stays as it is
                ok = bool(std::ofstream(to, std::ios::binary) << text);
            else if (!offscreen())
                ok = launcher::copyText(text);
            toast(ok ? tr("Invite copied. Send it to your friends.") : tr("Couldn't reach the clipboard."), ok ? 0 : theme::kAmber);
        }

        // a point and one line, for what has to be known before starting
        void bulletLine(Rect r, float &y, std::string_view text)
        {
            const float s = px(theme::smallText());
            circle(r.x + px(3), y + s * 0.72f, px(2), theme::kFaint);
            y += ui::paragraph(kFontBody, s, {r.x + px(16), y, r.w - px(16), 0}, theme::kDim, text) + px(5);
        }

        // an icon and a text beside it
        void iconLine(Rect in, float &y, Color color, char32_t icon, std::string_view text, float gap)
        {
            const float s = px(theme::bodyText());
            drawIcon(kFontIcons, s, in.x + s * 0.6f, y + s * 0.75f, color, icon);
            para({in.x + s + px(10), y, in.w - s - px(10), 0}, y, text, color == theme::kTeal ? theme::kText : color, 0, gap);
        }

        // Windows can say whether its firewall lets friends in to the game. The other systems ask when the game starts: one line.
        void hostPermission(App &app, Rect in, float &y)
        {
            sa_net::Firewall f = sa_net::firewallNow(launcher::pathText(app.gameBuild() / app.gameExe()), sa_net::kDefaultPort);
            if (const int test = sa_env::intOr("SA_LAUNCHER_TEST_FIREWALL", 0); test && offscreen()) // a check, a picture
                f = static_cast<sa_net::Firewall>(test);
            if (f == sa_net::Firewall::Blocked || f == sa_net::Firewall::Partly)
            {
                iconLine(in, y, theme::kAmber, theme::icon::kWarning,
                         tr("Windows' firewall blocks the game, so friends cannot reach you. Find the game in the list there and tick it for private and public networks."), 8);
                const std::string open = tr("Open Windows' firewall page");
                if (ui::button(open, {in.x, y, std::min(in.w, ui::buttonWidth(open)), px(theme::tap(34))}, ButtonStyle::Secondary) && !offscreen())
                    sa_net::openFirewallPage();
                y += px(theme::tap(34) + 14);
            }
#if defined(_WIN32) || defined(__APPLE__)
            else if (f != sa_net::Firewall::Open)
                para(in, y, tr("If your device asks whether to allow the game in your network, say yes. Friends cannot join without it."), theme::kFaint);
#endif
        }

        void hostSteps(App &app, Rect r, float &y)
        {
            para(r, y, tr("Up to 8 people. Your game is the host: when you close it, the session ends."), theme::kDim, 0, 14);

            Rect in = stepHead(r, y, 1, tr("Choose how many play"));
            std::vector<std::string> counts;
            for (int n = 2; n <= sa_net::kMaxPlayers; ++n)
                counts.push_back(std::to_string(n));
            int pick = g.players - 2;
            if (ui::segmented("#mp-players", {in.x, y, std::min(in.w, px(340)), px(theme::tap(34))}, counts, pick))
            {
                g.players = pick + 2;
                app.setGameKeys({{"net.players", std::to_string(g.players)}});
            }
            y += px(theme::tap(34) + (g.players > sa_net::kUsualPlayers ? 8 : 18));
            if (g.players > sa_net::kUsualPlayers)
                para(in, y, tr("With 5 or more, host on a computer with a fast line: your game sends everything to everybody."), theme::kFaint, 0, 18);

            in = stepHead(r, y, 2, tr("Send your friends the invite"));
            if (g.own.empty())
                para(in, y, tr("No network found. Connect to one and the invite appears here."), theme::kAmber);
            else
            {
                const std::string text = invite(app);
                const float size = px(theme::smallText()), pad = px(12), line = size * 1.5f;
                const Rect box{in.x, y, in.w, ui::paragraphHeight(kFontBody, size, in.w - pad * 2, text, 1.5f) + pad * 2 - (line - size)};
                rectEx(box, theme::kWell, theme::kWellBottom, px(10), theme::ink(0.10f), ui::hairline());
                ui::paragraph(kFontBody, size, {box.x + pad, box.y + pad - (line - size) * 0.5f, box.w - pad * 2, 0}, theme::kText, text, 1.5f);
                y = box.bottom() + px(8);

                // Copy, Share (where the system has a menu for text), New code: a row that wraps
                std::vector<std::string> labels = {tr("Copy invite"), tr("Share...") + "##mp", tr("New code")};
                const char32_t icons[] = {theme::icon::kCopy, theme::icon::kShare, 0};
                const float h = px(theme::tap(36));
                float x = in.x;
                for (size_t i = 0; i < labels.size(); ++i)
                {
                    if (i == 1 && (!launcher::kTextShare || theme::touchFirst)) // (a phone's layout on a Mac: a test)
                        continue;
                    const float w = std::min(in.w, ui::buttonWidth(labels[i], icons[i]));
                    if (x > in.x && x + w > in.right())
                    {
                        x = in.x;
                        y += h + px(6);
                    }
                    const Rect b{x, y, w, h};
                    if (ui::button(labels[i], b, i < 2 ? ButtonStyle::Secondary : ButtonStyle::Ghost, icons[i]))
                    {
                        if (i == 0)
                            mpCopyInvite(text);
                        else if (i == 2)
                            renewCode(app);
                        else
                        {
                            const auto share = [text, b] {
                                if (!launcher::shareText(text, "San Andreas invite.txt", b.x, b.y, b.w, b.h))
                                    toast(tr("Couldn't open the share menu. Copy the invite instead."), theme::kAmber);
                            };
                            if (!offscreen())
                                shell.pending = share; // between frames, like the file dialogs
                            else if (sa_env::isNonEmpty("SA_LAUNCHER_TEST_SHARE"))
                                share();
                        }
                    }
                    if (i == 2)
                        ui::tooltip(ui::id(labels[i]), b, tr("Invites you sent before stop working"));
                    x += w + px(6);
                }
                y += h + px(18);
            }

            in = stepHead(r, y, 3, app.settings.mpOwnSave ? tr("Start, then load your save") : tr("Start"));
            if (mpStartButton(in, y, tr("Start and host"), true))
            {
                np::Start how;
                how.players = g.players;
                how.code = g.code;
                startWith(app, how);
            }
            para(in, y, app.settings.mpOwnSave ? tr("Friends can join as soon as your save is loaded.") : tr("Friends can join a few seconds later."), theme::kFaint);
            hostPermission(app, in, y);
        }

        // Free roam or the own save: each player's choice, the two can be mixed in one game
        void worldChoice(App &app, Rect r, float &y)
        {
            int pick = app.settings.mpOwnSave ? 1 : 0;
            if (ui::segmented("#mp-world", {r.x, y, r.w, px(theme::tap(34))}, {tr("Free roam"), tr("My story save")}, pick))
            {
                app.settings.mpOwnSave = pick == 1;
                app.saveSettings();
            }
            y += px(theme::tap(34) + 8);
            para(r, y, app.settings.mpOwnSave ? tr("You play in your own save. Missions wait until you leave the others.")
                                              : tr("Straight into San Andreas with the whole map open. No save needed, no missions. It has its own saves."),
                 theme::kFaint, 0, 14);
        }

        // one line under the field: what was understood, or what is wrong
        void verdict(const App &app, Rect in, float &y)
        {
            std::string text;
            Color color = theme::kTeal;
            char32_t icon = theme::icon::kCheck;
            if (g.understood)
            {
                std::string at;
                for (const sa_net::Address &a : g.invite.at)
                    at += (at.empty() ? "" : ", ") + np::shortAddress(a);
                const std::string own = mpOwnVersion(app);
                if (!g.invite.version.empty() && g.invite.version != own)
                {
                    text = trf("Your friend has version {0}, you have {1}. You both need the same one.", {g.invite.version, own});
                    color = theme::kAmber;
                    icon = theme::icon::kWarning;
                }
                else if (g.invite.code.empty())
                {
                    text = trf("Address {0}, but no code. That works only if your friend plays without one.", {at});
                    color = theme::kAmber;
                    icon = theme::icon::kInfo;
                }
                else
                    text = tr("Address and code are complete.");
            }
            else if (!g.field.empty() || g.pasted)
            {
                text = g.pasted ? tr("There is no invite in what you copied. Copy your friend's whole message and try again.")
                                : tr("No address yet. It looks like 192.168.1.20, with the code after it.");
                color = theme::kAmber;
                icon = theme::icon::kInfo;
            }
            else
            {
                para(in, y, tr("Or type the address and the code."), theme::kFaint, 0, 12);
                return;
            }
            iconLine(in, y, color, icon, text, 12);
        }

        // asks the game at the invite's addresses whether it can be reached; what came of it stays until the invite changes
        void reachSteps(const App &app, Rect in, float &y)
        {
            const bool asking = mpReach.running();
            const std::string label = asking ? tr("Asking...") : tr("Check connection");
            const float w = std::max(ui::buttonWidth(tr("Asking..."), theme::icon::kLink), ui::buttonWidth(tr("Check connection"), theme::icon::kLink));
            if (ui::button(label + "##mp-check", {in.x, y, std::min(in.w, w), px(theme::tap(36))}, ButtonStyle::Secondary, theme::icon::kLink, !asking && (g.understood || g.picked)))
            {
                mpReach.start(g.invite.at, np::versionNumber(mpOwnVersion(app)), !g.invite.code.empty());
            }
            y += px(theme::tap(36) + 8);
            if (mpReach.running())
                ui::wakeAt(ui::state.wall + 0.1);
            sa_net::ReachResult r = mpReach.result();
            if (const int test = sa_env::intOr("SA_LAUNCHER_TEST_REACH", 0); test && offscreen()) // pictures with made-up addresses
                r = {static_cast<sa_net::Reach>(test), 12, true, false, false};
            if (r.what != sa_net::Reach::Asking)
            {
                iconLine(in, y, r.good() ? theme::kTeal : theme::kAmber, r.good() ? theme::icon::kCheck : theme::icon::kWarning,
                         r.good() ? trf(sa_net::reachLine(r.what), {std::to_string(r.ms)}) : tr(sa_net::reachLine(r.what)), 6);
                for (const char *tip : sa_net::reachTips(r))
                    bulletLine(in, y, tr(tip));
                if (r.what == sa_net::Reach::NoPermission && *sa_net::permissionPage())
                {
                    const std::string open = tr("Open the settings");
                    if (ui::button(open, {in.x, y, ui::buttonWidth(open), px(theme::tap(34))}, ButtonStyle::Secondary) && !offscreen())
                        launcher::openUrl(sa_net::permissionPage());
                    y += px(theme::tap(34) + 8);
                }
            }
            y += px(6);
        }

        void pickedCode(std::string typed)
        {
            g.code2 = std::move(typed);
            g.invite = {{g.game.at}, g.game.code ? sa_net::cleanCode(g.code2) : std::string(), {}};
            g.understood = !g.game.code || g.invite.code.size() >= 4; // as short as a typed invite's may be
        }
        void pickGame(const App &app, const sa_net::FoundGame &game)
        {
            mpReach.stop();
            g.picked = true, g.pasted = false, g.game = game;
            const App::NetChoice saved = app.netChoice(); // the same host as last time: its code is known
            pickedCode(saved.address == sa_net::addressText(game.at) ? saved.joinCode : std::string());
            if (game.code)
                ui::focusField("#mp-code");
            else
                ui::clearFieldFocus();
        }

        // the games in the home network, each a row to choose; true: Enter in the code's field
        bool gamesNearby(App &app, Rect in, float &y)
        {
            np::Search s = g.demo;
            if (!offscreen() || sa_env::isSet("SA_NET_FIND_PORT")) // a picture looks for nothing
            {
                s = np::lookForGames(mpOwnVersion(app));
                ui::wakeAt(ui::state.wall + 0.3);
            }
            ui::label(kFontSemibold, px(theme::smallText()), {in.x, y, in.w, px(18)}, theme::kDim, tr("Games in your network"));
            y += px(24);
            std::vector<sa_net::FoundGame> games = s.games;
            const bool there = std::any_of(games.begin(), games.end(), [](const sa_net::FoundGame &f) { return f.at == g.game.at; });
            if (g.picked && !there) // its answers got lost, or it has ended: what was typed stays
                games.push_back(g.game);
            bool enter = false;
            for (const sa_net::FoundGame &f : games)
            {
                const bool chosen = g.picked && f.at == g.game.at, full = f.players >= f.maxPlayers;
                std::string note = trf("{0} of {1} players", {std::to_string(f.players), std::to_string(f.maxPlayers)});
                if (!f.sameVersion)
                    note = tr("Another version than yours");
                else if (full)
                    note += ", " + tr("full");
                else if (chosen && !there)
                    note = tr("It does not answer any more");
                else if (f.code)
                    note += ", " + tr("with a code");
                const Rect row{in.x, y, in.w, px(theme::tap(48))};
                const std::string name = f.name.empty() ? np::shortAddress(f.at) : f.name;
                rectEx(row, theme::kWell, theme::kWellBottom, px(10), theme::ink(chosen ? 0.22f : 0.08f), ui::hairline());
                if (ui::choiceRow(name + "##game" + sa_net::addressText(f.at), row, name, note, chosen, f.sameVersion && !full) && !chosen)
                    pickGame(app, f);
                y += row.h + px(6);
                if (chosen && f.code)
                {
                    ui::FieldOptions options;
                    options.wholePaste = true;
                    std::string typed = g.code2;
                    y += px(2);
                    const ui::FieldEvent event = ui::textFieldEx("#mp-code", {in.x, y, in.w, px(theme::tap(38))}, typed, tr("Join code"), 600, options);
                    y += px(theme::tap(38) + 8);
                    if (event == ui::FieldEvent::Changed)
                    {
                        sa_net::Invite whole; // the whole invite was pasted here: its code is in it
                        pickedCode(np::understand(typed, whole) && !whole.code.empty() ? whole.code : typed);
                    }
                    enter = event == ui::FieldEvent::Enter && g.understood;
                    para(in, y, g.understood ? tr("Address and code are complete.") : tr("Ask your friend for the join code. It is in the invite too."), theme::kFaint, 0, 8);
                }
            }
            if (games.empty())
            {
                para(in, y, tr("Looking for games in your network..."), theme::kFaint, 0, 4);
                if (s.hint == sa_net::Reach::Silence)
                {
                    bulletLine(in, y, tr("None yet. The host's game has to be running, in the same Wi-Fi. Guest Wi-Fi and firewalls can hide it."));
                    bulletLine(in, y, tr("Windows, Mac and iPhone ask the host once whether to allow the game. It needs a yes."));
                }
                else if (s.hint != sa_net::Reach::Asking)
                {
                    iconLine(in, y, theme::kAmber, theme::icon::kWarning, tr(sa_net::reachLine(s.hint)), 4);
                    for (const char *tip : sa_net::reachTips({s.hint, -1, false, false, false}))
                        bulletLine(in, y, tr(tip));
                }
            }
            y += px(8);
            return enter;
        }

        void joinSteps(App &app, Rect r, float &y)
        {
            Rect in = stepHead(r, y, 1, tr("Choose a game, or paste the invite"));
            const bool enter = gamesNearby(app, in, y);
            para(in, y, tr("With a VPN or from another network: paste your friend's invite."), theme::kFaint, 0, 8);
            const std::string pasteL = tr("Paste invite");
            if (ui::button(pasteL, {in.x, y, std::min(in.w, ui::buttonWidth(pasteL, theme::icon::kCopy)), px(theme::tap(36))}, ButtonStyle::Secondary, theme::icon::kCopy))
            {
                const std::string test = sa_env::strOr("SA_LAUNCHER_TEST_CLIPBOARD");
                const std::string clip = !test.empty() || offscreen() ? test : launcher::pasteText();
                sa_net::Invite probe;
                if (np::understand(clip, probe))
                {
                    g.pasted = false;
                    takeInvite(clip);
                }
                else // (what was typed stays; what was copied may be private, so it is not shown)
                {
                    g.pasted = true;
                    g.understood = g.picked = false;
                    g.field.clear();
                }
            }
            y += px(theme::tap(36) + 8);
            ui::FieldOptions options;
            options.wholePaste = true;
            ui::FieldEvent typed = ui::FieldEvent::None;
            if (!g.picked)
                typed = ui::textFieldEx("#mp-invite", {in.x, y, in.w, px(theme::tap(38))}, g.field, "192.168.1.20 ABCD2345", 600, options);
            y += g.picked ? 0 : px(theme::tap(38) + 8);
            if (typed == ui::FieldEvent::Changed)
            {
                g.pasted = false;
                takeInvite(std::string(g.field));
            }
            if (!g.picked)
                verdict(app, in, y);
            reachSteps(app, in, y);
            y += px(6);

            in = stepHead(r, y, 2, tr("Start"));
            if (mpStartButton(in, y, tr("Start and join"), g.understood) || enter || (typed == ui::FieldEvent::Enter && g.understood))
            {
                np::Start how;
                how.host = false;
                how.at = g.invite.at;
                how.code = g.invite.code;
                app.setGameKeys({{"net.address", sa_net::addressText(how.at[0])}, {"net.joincode", how.code}}); // the game's page shows the same
                startWith(app, how);
            }
            y += px(8);
            if (app.settings.mpOwnSave)
            {
                in = stepHead(r, y, 3, tr("Load your save"));
                y -= px(4);
            }
            para(in, y, tr("You join your friend automatically."), theme::kFaint);
        }

    }

    void multiplayerOpened(App &app)
    {
        const int tab = g.tab;
        g = {};
        g.tab = tab;
        readOwn();
        const App::NetChoice saved = app.netChoice();
        g.players = saved.players;
        g.code = saved.code == "off" ? std::string() : sa_net::cleanCode(saved.code);
        if (g.code.empty() && saved.code != "off")
        {
            if (offscreen() && app.keepSettings)
                g.code = "ABCD2345";
            else
                renewCode(app); // made once and kept, as the game's own page does
        }
        if (!saved.address.empty()) // the friend of last time
            takeInvite(saved.address + (saved.joinCode.empty() ? "" : " " + saved.joinCode));
    }

    void multiplayerDemo(App &app, const std::string &which)
    {
        openSheet(Sheet::Multiplayer);
        if (which.empty())
            return;
        g.tab = 1;
        const sa_net::Invite good{{{0xC0A80114u, sa_net::kDefaultPort}, {0x64656667u, sa_net::kDefaultPort}}, "ABCD2345", mpOwnVersion(app)};
        if (which == "pasted")
            takeInvite(sa_net::inviteText(good));
        else if (which == "version")
            takeInvite(sa_net::inviteText({good.at, good.code, "0.1.1"}));
        else if (which == "typing")
            takeInvite("192.168.1");
        else if (which == "found" || which == "chosen")
        {
            const auto at = [](uint32_t last) { return sa_net::Address{0xC0A80100u | last, sa_net::kDefaultPort}; };
            g.demo.games = {{at(20), "pickle16", 1, 4, true, true}, {at(21), "Sweet", 2, 2, true, true}, {at(22), "Big Smoke", 1, 4, false, true}};
            if (which == "chosen")
                pickGame(app, g.demo.games[0]), pickedCode("ABCD-2345");
        }
        else if (which == "nobody")
            g.demo.hint = sa_net::Reach::Silence;
    }

    float drawMultiplayerBody(App &app, Rect r)
    {
        float y = r.y;
        if (ui::state.wall - g.ownAt > 4) // a VPN switched on while the page is open
            readOwn();
        ui::wakeAt(g.ownAt + 4.1);

        ui::segmented("#mp-tab", {r.x, y, r.w, px(theme::tap(38))}, {tr("Host"), tr("Join")}, g.tab);
        y += px(theme::tap(38) + 14);
        worldChoice(app, r, y);
        if (g.tab == 0)
            hostSteps(app, r, y);
        else
            joinSteps(app, r, y);

        divider(r, y);
        y -= px(8);
        bulletLine(r, y, tr("Everybody needs the same version of the game."));
        bulletLine(r, y, tr("Over the internet: the same VPN for all, such as Tailscale."));
        bulletLine(r, y, tr("Achievements are off until you close the game."));
        y += px(12);
        if (optionRow(r, y, "#mp-without-mods", tr("Start without mods"), app.settings.mpWithoutMods,
                      tr("Mods stay on your computer and are not sent. Looks are fine. For scripts, maps and cars everybody should have the same ones.")))
            app.saveSettings();
        y += px(6);
        const std::string how = tr("How it works");
        if (ui::button(how, {r.x - px(theme::touchFirst ? 0 : 8), y, ui::buttonWidth(how, theme::icon::kHelp), px(theme::tap(34))}, ButtonStyle::Ghost, theme::icon::kHelp))
            openHelp("MULTIPLAYER.md#play");
        return y + px(theme::tap(34));
    }
}

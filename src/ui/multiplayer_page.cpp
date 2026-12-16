// See multiplayer_page.h.
#include "ui/multiplayer_page.h"

#include "game/sa_lua.h"
#include "game/sa_net.h"
#include "net/invite.h"
#include "platform/share.h"
#include "runtime/ps2_control.h"
#include "settings/settings.h"
#include "ui/gametext.h"
#include "ui/row_page.h"
#include "ui/text_form.h"
#include "ui/theme.h"

#include "imgui.h"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace ui::mppage
{
    namespace
    {
        namespace th = ui::theme;
        namespace net = gtasa::net;
        using gametext::tagged;

        rowpage::Page g_page("multiplayer", "mppage", TR_NOOP("MULTIPLAYER"));
        std::mutex g_clipMu;
        std::string g_testClipboard; // g_clipMu; a hidden run never touches the computer's own
        double g_leaveUntil = 0.0;

        // the reasons the session gives (net/session.cpp) and sa_net.cpp's own, looked up where they are shown
        [[maybe_unused]] constexpr const char *kReasons[] = {
            TR_NOOP("It ended."), TR_NOOP("The game is full."), TR_NOOP("The two games are different versions. Both need the same one."),
            TR_NOOP("The host ended the game."), TR_NOOP("No connection to the other game."), TR_NOOP("The join code is wrong."),
            TR_NOOP("That is no address. It looks like 192.168.1.20"), TR_NOOP("Finish or leave your mission first."),
            TR_NOOP("Multiplayer: you are in"), TR_NOOP("Multiplayer ended"), TR_NOOP("Nobody answers there. Is the host's game open?"),
            TR_NOOP("The host did not come back."), TR_NOOP("No multiplayer"),
            TR_NOOP("It keeps trying."), TR_NOOP("What to check: Settings > Multiplayer")};

        int savedPlayers()
        {
            const int n = std::atoi(settings::state("net.players").c_str());
            return n >= 2 && n <= sa_net::kMaxPlayers ? n : sa_net::kUsualPlayers;
        }
        // the code for this player's own games: made once, so friends can keep it; "off" when switched off
        std::string savedCode()
        {
            std::string c = settings::state("net.code");
            if (c.empty())
                settings::setState({{"net.code", c = sa_net::freshCode()}});
            return c == "off" ? std::string() : c;
        }
        void sayBelow(const std::string &why, bool good = false) { g_page.say(why, good); }

        std::string testClipboard(const std::string &put = {})
        {
            std::lock_guard<std::mutex> l(g_clipMu);
            if (!put.empty())
                g_testClipboard = put;
            return g_testClipboard;
        }

        // ---- the invite (net/invite.h); main thread, as SDL asks for the clipboard ----
        void inviteToClipboard()
        {
            const std::string t = net::inviteForFriends();
            if (t.empty())
                return sayBelow(TR_NOOP("No network"));
            if (ps2control::hiddenMode())
                testClipboard(t);
            else
                ImGui::SetClipboardText(t.c_str());
            sayBelow(TR_NOOP("The invite is copied. Paste it into a message to your friends."), true);
        }
        void shareInvite()
        {
            const std::string t = net::inviteForFriends();
            if (t.empty())
                return sayBelow(TR_NOOP("No network"));
            if (!platform::openShareSheet(t, "San Andreas"))
                sayBelow(TR_NOOP("The share menu does not open. Copy the invite instead."));
        }
        void pasteInvite()
        {
            const std::string own = testClipboard();
            const char *clip = ps2control::hiddenMode() ? own.c_str() : ImGui::GetClipboardText();
            sa_net::Invite i;
            if (!sa_net::parseInvite(clip ? clip : "", i))
                return sayBelow(TR_NOOP("You have not copied an invite yet. Copy the host's whole message, then press this again."));
            if (!i.version.empty() && i.version != net::thisVersion())
                return sayBelow(tagged("The host has version {0}, you have {1}. Both need the same one.", {i.version, net::thisVersion()}));
            std::string at;
            for (const sa_net::Address &a : i.at)
                at += (at.empty() ? "" : ", ") + sa_net::addressText(a);
            settings::setState({{"net.address", at}, {"net.joincode", i.code}});
            sayBelow(net::joinGame(at, i.code));
        }

        // ---- "Check connection", and why a guest finds nobody (net/reach.h) ----
        std::string g_checked; // the address the last check asked
        std::string reachText(const sa_net::ReachResult &r)
        {
            return r.good() ? tagged(sa_net::reachLine(r.what), {std::to_string(r.ms)}) : std::string(sa_net::reachLine(r.what));
        }
        void checkNow()
        {
            g_checked = settings::state("net.address");
            sayBelow(net::checkConnection(g_checked, settings::state("net.joincode")));
        }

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
            f.fields = {{TR_NOOP("Address"), address.empty() ? settings::state("net.address") : address, 100},
                        {TR_NOOP("Join code"), settings::state("net.joincode"), 20}};
            f.onSave = [](const std::vector<std::string> &v) {
                settings::setState({{"net.address", v[0]}, {"net.joincode", v[1]}});
                sayBelow(net::joinGame(v[0], v[1]));
            };
            textform::openForm(std::move(f));
        }

        // ---- the rows ----
        using rowpage::Row;
        void permissionRow(std::vector<Row> &r)
        {
            r.push_back({Row::Action, TR_NOOP("Open the settings"), "", TR_NOOP("Switch the game on under Privacy & Security > Local Network."),
                         [] { if (!ps2control::hiddenMode()) platform::openAddress(sa_net::permissionPage()); }, {}});
        }
        // what to look at, one under the other, and the way to the settings when one of them is a switch there
        void tipRows(std::vector<Row> &r, const sa_net::ReachResult &reach)
        {
            for (const char *tip : sa_net::reachTips(reach))
                r.push_back({Row::Info, tip, "", tip, {}, {}});
            if (reach.what == sa_net::Reach::NoPermission)
                permissionRow(r);
        }
        void checkRows(std::vector<Row> &r)
        {
            const std::string at = settings::state("net.address");
            if (at.empty())
                return;
            if (at != g_checked)
                net::forgetCheck(), g_checked = at;
            const sa_net::ReachResult c = net::checkResult();
            const std::string value = net::checkRuns()            ? std::string(TR_NOOP("Asking..."))
                                      : c.what == sa_net::Reach::Asking ? std::string()
                                      : c.answered() && c.ms > 0  ? tagged("Reached, {0} ms", {std::to_string(c.ms)})
                                      : c.answered()              ? std::string(TR_NOOP("Reached"))
                                                                  : std::string(TR_NOOP("Not reached"));
            r.push_back({Row::Action, TR_NOOP("Check connection"), value, TR_NOOP("Asks the game of your last invite or address whether it can be reached. You do not join."), [] { if (!net::checkRuns()) checkNow(); }, {}, c.good()});
            if (c.what != sa_net::Reach::Asking && !c.good())
            {
                const std::string line = reachText(c);
                r.push_back({Row::Info, line, "", line, {}, {}});
                tipRows(r, c);
            }
        }
        // a host: whether friends get through to this device, as far as it can tell
        void reachableRows(std::vector<Row> &r, const net::Status &s, bool friendsIn)
        {
            const char *const label = TR_NOOP("Can friends reach you?");
            const auto windows = [&r] {
                r.push_back({Row::Action, TR_NOOP("Open Windows' firewall page"), "", TR_NOOP("Find this game in the list there and tick it for private and public networks. The game changes nothing itself."),
                             [] { if (!ps2control::hiddenMode()) sa_net::openFirewallPage(); }, {}});
            };
            if (s.notAllowed)
            {
                r.push_back({Row::Info, label, TR_NOOP("No, the game is not allowed"), TR_NOOP("This device does not let the game use the local network, so friends at home get no answer."), {}, {}});
                return permissionRow(r);
            }
            if (friendsIn || s.asked)
                return r.push_back({Row::Info, label, TR_NOOP("Yes"), TR_NOOP("Another device has got through to your game."), {}, {}, true});
            if (s.online == sa_net::Online::No)
                return r.push_back({Row::Info, label, TR_NOOP("No network"), TR_NOOP("Connect to a network first."), {}, {}});
            if (s.online == sa_net::Online::MobileOnly)
                return r.push_back({Row::Info, label, TR_NOOP("Only mobile data"), TR_NOOP("Nobody gets in over mobile data. Join a Wi-Fi, open a hotspot for your friends, or use the same VPN, such as Tailscale."), {}, {}});
            if (s.firewall == sa_net::Firewall::Blocked || s.firewall == sa_net::Firewall::Partly)
            {
                r.push_back({Row::Info, label, s.firewall == sa_net::Firewall::Blocked ? TR_NOOP("No, Windows blocks the game") : TR_NOOP("Windows blocks one network"),
                             TR_NOOP("Windows' firewall keeps friends out. It does so when its question was answered with Cancel."), {}, {}});
                return windows();
            }
            if (s.firewall == sa_net::Firewall::NotAsked)
            {
                r.push_back({Row::Info, label, TR_NOOP("Not allowed yet"), TR_NOOP("Windows asks once whether to allow the game. The question can be behind the game's window. Press Allow."), {}, {}});
                return windows();
            }
            r.push_back({Row::Info, label, TR_NOOP("Nobody has asked yet"),
                         TR_NOOP("It says Yes when a friend's device gets through. If a friend tries and it stays like this: the same Wi-Fi for both, no guest Wi-Fi, or the same VPN."), {}, {}});
        }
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
            r.push_back({Row::Action, TR_NOOP("Paste invite"), "", TR_NOOP("Copy the host's message first. This reads the address and the code out of it and joins."), pasteInvite, {}});
            r.push_back({Row::Action, TR_NOOP("Join by address"), "", TR_NOOP("For a game that is not found by itself: type the address the host sees on this page."), [] { askJoin("", true); }, {}});
            checkRows(r);
            (void)s;
        }
        // what the host chooses for everybody, before and during the game
        void ruleRows(std::vector<Row> &r)
        {
            const bool trainer = net::hostAllowsTrainer(), hurt = net::hostAllowsHurting(), map = net::hostOpensMap();
            const auto flipTrainer = [=](int) { net::chooseRules(!trainer, hurt, map); };
            const auto flipHurt = [=](int) { net::chooseRules(trainer, !hurt, map); };
            const auto flipMap = [=](int) { net::chooseRules(trainer, hurt, !map); };
            r.push_back({Row::Choice, TR_NOOP("Trainer and cheats"), trainer ? TR_NOOP("Allowed") : TR_NOOP("Off for everybody"),
                         TR_NOOP("Off: nobody can use the trainer or the game's cheat codes, you included. Mods keep working."), [=] { flipTrainer(1); }, flipTrainer});
            r.push_back({Row::Choice, TR_NOOP("Players can hurt each other"), hurt ? TR_NOOP("On") : TR_NOOP("Off"),
                         TR_NOOP("On: bullets, fists, explosions and cars hurt the other players. God mode still protects whoever uses it."), [=] { flipHurt(1); }, flipHurt});
            r.push_back({Row::Choice, TR_NOOP("Whole map open"), map ? TR_NOOP("On") : TR_NOOP("Off"),
                         TR_NOOP("On: everybody can go to every city while you play together, without roadblocks and police. Nobody's own game or save changes."), [=] { flipMap(1); }, flipMap});
        }
        void hostRows(std::vector<Row> &r)
        {
            r.push_back({Row::Heading, TR_NOOP("Start a game"), "", "", {}, {}});
            const int n = savedPlayers();
            constexpr int kChoices = sa_net::kMaxPlayers - 1; // 2 and up
            const auto players = [n](int d) { settings::setState({{"net.players", std::to_string(2 + (n - 2 + d + kChoices) % kChoices)}}); };
            r.push_back({Row::Choice, TR_NOOP("Players"), std::to_string(n), TR_NOOP("How many can play, you included. Four is the usual choice. 5 to 8 ask more of the host: a fast line and a strong device."), [players] { players(1); }, players});
            const std::string code = savedCode();
            const auto flip = [code](int) { settings::setState({{"net.code", code.empty() ? sa_net::freshCode() : std::string("off")}}); };
            r.push_back({Row::Choice, TR_NOOP("Join code"), code.empty() ? std::string(TR_NOOP("Off")) : net::shownCode(code),
                         TR_NOOP("Only who has the code can join, and nobody else can read along. Off: everybody in your network can join. Off and on makes a new code."), [flip] { flip(1); }, flip});
            ruleRows(r);
            r.push_back({Row::Action, TR_NOOP("Start the game for others"), "", TR_NOOP("You keep playing as always. Others can join while your game runs."),
                         [n, code] { sayBelow(net::hostGame(n, code)); }, {}});
        }
        void sessionRows(std::vector<Row> &r, const net::Status &s)
        {
            if (s.phase == sa_net::Phase::Joining && s.reach.what != sa_net::Reach::Asking && !sa_net::reachTips(s.reach).empty())
                r.push_back({Row::Heading, TR_NOOP("What to check"), "", "", {}, {}}), tipRows(r, s.reach);
            if (!s.lost) // nobody is there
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
            if (gtasa::lua::racesHere())
                r.push_back({Row::Action, TR_NOOP("Race each other"), "", TR_NOOP("Opens the race menu: ready-made tracks, your map marker, or a track of your own. The others get an invitation."),
                             [] { g_page.leaveToGame(), gtasa::lua::openRaceMenu(); }, {}});
            if (s.phase == sa_net::Phase::Hosting)
            {
                r.push_back({Row::Heading, TR_NOOP("How others join"), "", "", {}, {}});
                reachableRows(r, s, others > 0);
                r.push_back({Row::Action, TR_NOOP("Copy invite"), "", TR_NOOP("Your addresses and the join code in one message. Send it to your friends: they press Paste invite."), inviteToClipboard, {}});
                if (platform::shareIsSheet())
                    r.push_back({Row::Action, TR_NOOP("Share invite"), "", TR_NOOP("Sends the same message with an app of your phone."), shareInvite, {}});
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
                r.push_back({Row::Info, TR_NOOP("Whole map open"), s.rules & sa_net::WholeMap ? TR_NOOP("On") : TR_NOOP("Off"), TR_NOOP("The host chooses this."), {}, {}});
            }
            const bool ask = others > 0 && ImGui::GetTime() > g_leaveUntil;
            r.push_back({Row::Action, s.phase == sa_net::Phase::Hosting ? TR_NOOP("End the game") : TR_NOOP("Leave the game"), ask ? "" : others ? TR_NOOP("Press again") : "",
                         s.phase == sa_net::Phase::Hosting ? TR_NOOP("Ends it for everybody. Each player goes on alone.") : TR_NOOP("You go on alone in your own world."),
                         [ask] {
                             if (ask)
                                 g_leaveUntil = ImGui::GetTime() + 3.0;
                             else
                                 net::leaveGame(), sayBelow("");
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
            col = P.green;
            switch (s.phase)
            {
            case sa_net::Phase::Hosting: return gametext::trf("Your game is open. {0} of {1} players. No missions while you play together.", {std::to_string(n), std::to_string(s.maxPlayers)});
            case sa_net::Phase::Joined: return gametext::trf("You are in. {0} ms. No missions while you play together.", {std::to_string(static_cast<int>(std::max(0.0, s.ping) + 0.5))});
            case sa_net::Phase::Joining:
                if (s.reach.what != sa_net::Reach::Asking)
                    return col = P.text, gametext::trs(reachText(s.reach)) + " " + gametext::trs("It keeps trying.");
                return col = P.text, s.lost ? gametext::trs("Connection lost, looking for the host...") : gametext::trs("Joining...");
            case sa_net::Phase::Ended:
                if (!s.why.empty())
                    return col = P.red, gametext::trs(s.why);
                break;
            default: break;
            }
            if (s.planned)
                return col = P.text, gametext::trs("Multiplayer starts by itself when you are in the game.");
            col = P.dim;
            return gametext::trs("Up to eight people in one San Andreas, each with their own disc. From the moment you host or join, achievements are off until you close the game.");
        }
    }

    bool multiplayerShown() { return g_page.shown(); }
    void showMultiplayer(bool fromSettingsMenu) { g_page.show(fromSettingsMenu); }
    void showMultiplayerFromTab(const std::string &tab) { g_page.showFromTab(tab); }
    void install()
    {
        g_page.install([](const std::string &verb, const std::string &rest, const ps2control::Reply &reply) {
            if (verb != "clip") // the hidden run's own clipboard: set it, or read it
                return false;
            std::string line = testClipboard(rest);
            std::replace(line.begin(), line.end(), '\n', ' ');
            reply(rest.empty() ? "ok " + line : "ok");
            return true;
        });
    }

    void draw()
    {
        g_page.draw([](bool opened) {
            if (opened)
                g_leaveUntil = 0.0;
            const net::Status s = net::status();
            rowpage::Content c;
            c.head = headLine(s, c.headColour);
            c.rows = rowsOf(s);
            c.state = "phase=" + std::to_string(static_cast<int>(s.phase)) + " ";
            return c;
        });
    }
}

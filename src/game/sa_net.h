// [sa] Multiplayer, the game's side (docs/MULTIPLAYER.md): reads what this player does, hands it to the session (src/net/session.h), and
// shows every other player as a person the game walks, drives or seats in a car; their names, their dots on the radar and the map, the
// host's time and weather. The cars and people of the streets are sa_net_crowd.h, the page is game/sa_multiplayer_page.h.
//
// OFF until somebody hosts or joins (the page, or SA_NET_HOST=PORT / SA_NET_JOIN=ADDRESS:PORT[,ADDRESS:PORT...], SA_NET_PLAYERS=2..4,
// SA_NET_CODE=...). SA_NET_WAIT=1 (the launcher): only once the player stands in the world, and the player is told what it waits for.
// SA_NET_FIND_PORT=N: the page looks for games at this port and the next three, not at 7777 (tests beside a real game).
// SA_NET_OPEN=1, hidden test runs only: the trainer is allowed and nobody is asked before somebody joins, unless sa.ini says otherwise.
// Off: one atomic read a frame, no socket, no thread. Control command `net` (hidden test runs; tools/net_live_check.py):
//   net                          the state, this player and the others as they stand in this game's world
//   net host [ADDRESS:]PORT [CODE] | join ADDRESS:PORT [CODE] | leave
//   net ride | out               as a passenger into the nearest player's car / out of it
//   net rules N                  tests: the host's choices, 1 no trainer + 2 players hurt each other + 4 whole map open
//   net codeage SECONDS          tests: the saved join code is so old (one for the internet runs out after an hour)
//   net look CODE | yes          through the meeting point (SA_NET_MEET): whose game is it; join it
//   net who near|code | guard LOCKED ASK | kick N [block] | let WHO 0|1      the host's
//   net link DELAY_MS JITTER_MS LOSS_PERCENT     tests: what this side sends is late and gets lost
#pragma once

#include "net/firewall.h"
#include "net/meet.h"
#include "net/protocol.h"
#include "net/reach.h"
#include "net/session.h"

#include <string>
#include <vector>

class PS2Runtime;

namespace gtasa::net
{
    void install(PS2Runtime &runtime, const std::string &version); // main thread, after the trainer (its frame callback); `version`: both sides need the same
    void keepAlive();                          // main thread, every picture: keeps the connection while the game itself stands (pause menu, loading)
    void beforeSave();                         // game thread, before the game writes a save: nothing of the session is in it (sa_mapsave.cpp)
    bool sessionOn();                          // any thread: a session runs, or waits for the world to be there (connected() is the game thread's)
    void shutdown();                           // main thread, at the end: says goodbye so the others need not wait for the timeout
    void drawNames();                          // main thread, with the other overlays: the names over the others' heads

    // Any thread. `ped` (guest address) stands for another player: how that player really is, as their own game says. The health the copy has
    // in this game's memory is not theirs. false: somebody of this game's own
    bool playerCondition(uint32_t ped, float &health, float &full, float &armour);

    // ---- for the page (main thread) ----
    struct Person
    {
        bool here = false;
        std::string name;
        float away = -1.0f; // metres; -1: not known, or in another interior
        bool riding = false; // in this player's car, or this player in theirs
        enum Line { Unknown, Good, Slow, Silent } line = Unknown; // its connection, as far as this side knows it
        int ping = -1;       // ms, only a guest's way to the host
        uint64_t who = 0;    // for the host: what kick() and the block list know the player by
    };
    struct Status
    {
        sa_net::Phase phase = sa_net::Phase::Off;
        bool lost = false;    // a guest looks for a host that has vanished (phase Joining)
        bool planned = false; // SA_NET_WAIT: it starts by itself when the player is in the world
        int id = -1, maxPlayers = 0;
        double ping = -1;
        std::string why;     // the last reason a session ended or could not start
        std::vector<std::string> addresses; // the host: where the others find it, one for each network, the likeliest first (none: no network)
        std::vector<std::string> vpnAddresses; // the same in a VPN such as Tailscale
        uint8_t rules = 0;   // sa_net::Rules, the host's choice
        std::string code;    // the host's join code; "" when it asks for none
        std::string joinCode;   // [sa fork] the host's: our join code (net/invite.h joinCodeText), "" without a network and while the router is asked
        bool codeForInternet = false; // [sa fork] it holds the address the router opened; else the one in a VPN or in the home network
        std::string routerNote; // [sa fork] the host's: what the router said (game/sa_portmap.h)
        // a guest who finds nobody: why, looked at again every few seconds; Asking: nothing to say (yet)
        sa_net::ReachResult reach;
        // a host: what stands between it and its friends, as far as this device can tell
        sa_net::Online online = sa_net::Online::Yes;
        sa_net::Firewall firewall = sa_net::Firewall::Unknown;
        bool notAllowed = false; // the system lets the game send nothing to the home network
        bool asked = false;      // another device's question has come through
        bool locked = false, keptOut = false; // the host's: nobody new gets in; somebody from the internet was not answered (whoFinds())
        std::vector<sa_net::Session::Visitor> asking; // they wait for the host's yes
        bool waitsForYes = false;  // a guest: the host is being asked
        std::string hostName;      // a guest: whose game it joins, "": not known
        sa_net::Meeting meeting = sa_net::Meeting::Off; // the meeting point, for both
        sa_net::MeetCard card;     // the game a code leads to, from Meeting::Found on
        Person people[sa_net::kMaxPlayers];
        sa_net::Session::Vote vote; // a vote to kick that runs
        int voteLeft = 0;           // its seconds
        std::string voteNote;       // why no vote started, for some seconds
    };
    Status status();
    std::string waitingLine(const std::string &host); // "Waiting for NAME to let you in.", in the player's language
    // "" or why not, in English (the page looks it up)
    std::string hostGame(int players, const std::string &code);
    // the host's choices for everybody, kept for the next game too; they count at once in a running one
    bool hostAllowsTrainer();
    bool hostAllowsHurting();
    bool hostOpensMap();
    void chooseRules(bool trainerAllowed, bool hurting, bool mapOpen);
    std::string joinGame(const std::string &address, const std::string &code); // `address`: one or several, as in an invite
    // "Check connection": asks the game at `address` (as joinGame) for a few seconds and joins nothing. "" or why not.
    std::string checkConnection(const std::string &address, const std::string &code);
    void forgetCheck();
    bool checkRuns();
    sa_net::ReachResult checkResult(); // Asking: none, or not yet
    std::string inviteForFriends(); // the host's, net/invite.h; "" without a network
    const std::string &thisVersion();   // this game's, as an invite says it
    void leaveGame();

    // ---- friends on the internet: the meeting point (net/meet.h). Without an address for one nothing here does anything, and the page shows nothing ----
    bool meetKnown();
    // "Who can find this game?": only the own networks (home, a VPN), or everybody who has the code. With "only" a question from anywhere else is not answered.
    bool friendsOnline();
    void chooseFriendsOnline(bool on); // counts at once in a running game
    bool onlineExplained();            // the player has read once what it means
    void rememberExplained();
    std::string lookUpCode(const std::string &code); // whose game is it? status().meeting and card say; "" or why not
    std::string joinFound();                         // the player's yes to it
    void forgetLookUp();

    // ---- the host's door ----
    bool askFirst(); // "Ask me before somebody joins", kept
    void setAskFirst(bool on);
    void lockGame(bool on); // this game only
    void answerVisitor(uint64_t who, bool yes);
    void goToPlayer(int player, const std::string &name); // [sa fork] puts this player beside that one, or says why not; `name`: as with kickPlayer()
    void startVote(int player, const std::string &name); // a vote to kick; `name`: as with kickPlayer()
    void sayVote(uint32_t vote, bool yes);
    void kickPlayer(int player, uint64_t who, bool block); // `who`: the one the page showed, if another sits there by now nothing happens
    std::string newCode(const std::string &code);           // for the running game
    std::string makeOwnCode(); // for this player's own games: twelve letters for the internet, else eight; kept, with the time
    int ownCodeLeft();         // seconds the kept one is still good, 0: run out, -1: it does not run out (the own network)
    std::vector<sa_net::Session::Visitor> blockedPlayers(); // kept on this device only
    void unblock(uint64_t who);
    struct Found
    {
        std::string address, name;
        int players = 0, maxPlayers = 0;
        bool sameVersion = false, code = false;
    };
    // Games in the home network. Looks while it is called at least once a second, and stops by itself.
    std::vector<Found> foundGames();
    std::string ownName();
    void setOwnName(const std::string &typed);
    std::string shownCode(const std::string &code); // "ABCD-2345"

    // ---- for mods (game thread, sa_lua.cpp) ----
    struct PlayerView
    {
        bool here = false, self = false;
        std::string name;
        sa_net::PlayerState state; // valid when `known`
        bool known = false;
        int ped = 0, vehicle = 0; // script handles in this game's world, 0: not shown here
    };
    const PlayerView &playerView(int player); // as of this frame
    uint32_t playerColour(int player);        // 0xRRGGBB, of the name and the dot
    void setNameColour(int player, int32_t rgb);  // another one on this screen (a team's, from a script); below 0: the player's own again
    bool connected();                         // hosting or joined
    bool withOthers();                        // the same, or looking for a host that has vanished (main thread)
    bool missionsHeld();                      // the game's "on a mission" is set by the session, there is none
    int ownId();                              // -1 while not connected
    bool sendModEvent(const sa_net::ModEvent &e, std::string &why);
    struct News
    {
        enum Kind { Started, Ended, Joined, Left, Event } kind;
        int player;
        sa_net::ModEvent event;
    };
    std::vector<News> takeNews(); // what happened since the last call
}

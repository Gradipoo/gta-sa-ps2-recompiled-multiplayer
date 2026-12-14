// [sa] Multiplayer, the game's side (docs/MULTIPLAYER.md): reads what this player does, hands it to the session (src/net/session.h), and
// shows every other player as a person the game walks, drives or seats in a car; their names, their dots on the radar and the map, the
// host's time and weather. The cars and people of the streets are sa_net_crowd.h, the page is ui/multiplayer_page.h.
//
// OFF until somebody hosts or joins (the page, or SA_NET_HOST=PORT / SA_NET_JOIN=ADDRESS:PORT, SA_NET_PLAYERS=2..4, SA_NET_CODE=...).
// Off: one atomic read a frame, no socket, no thread. Control command `net` (hidden test runs; tools/net_live_check.py):
//   net                          the state, this player and the others as they stand in this game's world
//   net host [ADDRESS:]PORT [CODE] | join ADDRESS:PORT [CODE] | leave
//   net ride | out               as a passenger into the nearest player's car / out of it
//   net rules N                  tests: the host's choices, 1 no trainer + 2 players hurt each other
//   net link DELAY_MS JITTER_MS LOSS_PERCENT     tests: what this side sends is late and gets lost
#pragma once

#include "net/protocol.h"
#include "net/session.h"

#include <string>
#include <vector>

namespace gtasa::net
{
    void install(const std::string &version); // main thread, after the trainer (its frame callback); `version`: both sides need the same
    void keepAlive();                          // main thread, every picture: keeps the connection while the game itself stands (pause menu, loading)
    void beforeSave();                         // game thread, before the game writes a save: nothing of the session is in it (sa_mapsave.cpp)
    void shutdown();                           // main thread, at the end: says goodbye so the others need not wait for the timeout
    void drawNames();                          // main thread, with the other overlays: the names over the others' heads

    // ---- for the page (main thread) ----
    struct Person
    {
        bool here = false;
        std::string name;
        float away = -1.0f; // metres; -1: not known, or in another interior
        bool riding = false; // in this player's car, or this player in theirs
    };
    struct Status
    {
        sa_net::Phase phase = sa_net::Phase::Off;
        int id = -1, maxPlayers = 0;
        double ping = -1;
        std::string why;     // the last reason a session ended or could not start
        std::vector<std::string> addresses; // the host: where the others find it, one for each network, the likeliest first (none: no network)
        std::vector<std::string> vpnAddresses; // the same in a VPN such as Tailscale
        uint8_t rules = 0;   // sa_net::Rules, the host's choice
        std::string code;    // the host's join code; "" when it asks for none
        Person people[sa_net::kMaxPlayers];
    };
    Status status();
    // "" or why not, in English (the page looks it up)
    std::string hostGame(int players, const std::string &code);
    // the host's choices for everybody, kept for the next game too; they count at once in a running one
    bool hostAllowsTrainer();
    bool hostAllowsHurting();
    void chooseRules(bool trainerAllowed, bool hurting);
    std::string joinGame(const std::string &address, const std::string &code);
    void leaveGame();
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
    std::string newCode(); // eight letters and digits that are not mistaken for each other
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
    bool connected();                         // hosting or joined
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

// [sa] Multiplayer: the ghost and the watcher (docs/MULTIPLAYER.md "Who has finished"). A script asks for both (multiplayer.ghost, multiplayer.watch):
//  - a ghost drives on, but nothing between this player and the others touches or hurts;
//  - a watcher sees another player from behind. The world is loaded around this player and the others are shown near them, so their own car (or
//    body) goes along high above the one watched: held, not drawn, touching nothing. The others are told "not there".
// However it ends (the script, the connection, the mod stopped, nobody left to watch), one function puts everything back: putBack().
// Game thread; the pad poll asks holdsPad() and takesGetOut().
#pragma once

#include "net/protocol.h"

#include <cstdint>
#include <string>

namespace gtasa::net::watch
{
    struct Around
    {
        bool connected;                    // and the player is in the world
        bool free;                         // alive, outdoors, on no mission, in no one else's car
        const bool *seen;                  // per player
        const sa_net::PlayerState *others; // per player
        const uint32_t *shown;             // per player: their car or person here, 0: not shown
        uint32_t world;                    // another number: another game was loaded
        double now;
    };
    void frame(const Around &at);               // once a frame, after the others were placed
    void markOwn(sa_net::PlayerState &me);         // what the others are told
    void ghost(const std::string &mod, bool on);
    void look(const std::string &mod, int player); // -1: back to one's own car
    void streets(const std::string &mod, bool empty); // no traffic and no people here (crowd::emptyStreets), while connected
    void letGo(const std::string &mod);       // the script has ended
    bool ghosting();                            // nothing between this player and the others
    int watched();                              // the player watched, -1: on the way back, -2: nobody
    bool wants();                               // to watch, and does not yet
    bool away();                                // something is still to be put back
    bool holdsPad();                            // the buttons are the script's: the game gets an idle pad
    bool takesGetOut();                         // the button that gets in and out of cars is the script's
    void noteGetOut(bool down);                 // the pad poll: the player holds that button, whatever the game is told
    bool getOutDown();
    bool camera(float src[3], float front[3], float up[3]); // false: the game's own
    std::string report();                       // for `net`
}

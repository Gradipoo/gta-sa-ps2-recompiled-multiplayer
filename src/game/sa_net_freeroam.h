// [sa] Free roam (docs/MULTIPLAYER.md "Free roam"): a multiplayer start without a save, a menu or the opening mission.
//
// SA_NET_FREEROAM=1 (the launcher's Multiplayer page sets it) does three things, and nothing at all without it:
//   - saves go to a memory card folder of their own (cardPrefix()), so single player's are never read or written, nor the other way round;
//   - a new game's main script runs as it is on the player's disc, except that the one command that starts the opening mission waits for a
//     frame instead. Everything the script sets up stays (shops, save houses, minigames, side jobs); the story's own scripts are started
//     by the opening mission, so there are no story markers, calls or missions;
//   - the first time in such a world the player gets some money and two guns, all cities are open, and a guest is put next to the host.
// Nothing is shipped and no file is made: four bytes of the script are changed in memory. Control command: `freeroam`.
#pragma once

#include "net/protocol.h"

#include <cstdint>
#include <functional>
#include <string>

class PS2Runtime;

namespace gtasa::net::freeroam
{
    bool freeroamChosen();             // SA_NET_FREEROAM=1
    const char *cardPrefix();  // "mc0", or "mc0_freeroam"
    void install(PS2Runtime &runtime);
    void saveLoaded();         // game thread: a save was read, this is no new world (sa_mapsave.cpp)
    // Game thread: the story has not begun in this world, so side jobs, minigames and save houses may stay open while connected: there is
    // no story mission to hold back (sa_net.cpp, lockMissions). Never true without freeroamChosen().
    bool noStory();
    // [sa fork] puts this player (script handle, on foot and outside) beside `who`, who is outside too, however far away: on the next path, or right
    // there; below somebody in the air, in the water beside somebody at sea. Takes until the ground there is loaded; `done` hears "", or why not
    void placeBeside(int32_t ped, const sa_net::PlayerState &who, std::function<void(const std::string &why)> done);
    void onTheWay(); // every frame, whatever became of the session
}

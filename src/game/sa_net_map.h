// [sa] Multiplayer's "Whole map open" and the Open map mod (sa_openmap.h): while either is on, the police of a closed part of the map stay away and the roadblocks the story has
// not removed yet are gone. Nothing of the player's own progress is written, so there is nothing to put back there: the one game
// function that sends the police is skipped, the roadblocks are taken away with the game's own command, and a save that is written
// meanwhile still says that they stand. Game thread, except install().
#pragma once

#include <cstdint>
#include <string>

class PS2Runtime;

namespace gtasa::net::wholemap
{
    void install(PS2Runtime &runtime);
    // once a game frame; `here`: the player stands in the world, `open`: openmap::mapOpen
    void frame(bool open, bool here, double now);
    // the game writes a save: does the roadblock group with this number stand in the player's own story, though it is gone now?
    bool standsInSave(uint32_t group);
    void otherWorld();    // another save: its own roadblocks
    bool storyKeepsClosed(); // [sa fork] the player's own story has not opened every part yet
    std::string report(); // `net map`, for tests
}

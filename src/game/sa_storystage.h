#pragma once
// [sa fork] Story together: a friend walks through the host's cutscene while watching it. The cutscene plays on the friend's own game, with its camera
// (sa_coopstory.cpp), but this game's CJ stays in the player's hands and in the picture, so everybody sees who jumps about in front of the camera. If the
// scene plays in a room or far away, CJ is put beside its people. Game thread, under sa_coopstory's lock; the skip hook asks an atomic.
#include <cstdint>
#include <string>

class PS2Runtime;

namespace gtasa::coopstory::stage
{
    void install(PS2Runtime &runtime);
    // the host's cutscene is about to be loaded here; `area`: the room it plays in (0: outside)
    void begin(uint8_t area);
    // every game frame from begin() to end(). `plays`: it was started here; `area` as in begin(): the host may name it late; seat: this player
    void frame(bool plays, uint8_t area, int seat);
    // it has been cleared. True: the scene was in another room, this player is on the way back to `at`, in areaBefore
    bool end(uint8_t areaBefore, float at[3]);
    std::string report();
}

// [sa] Multiplayer: everybody in a car hears the driver's station. The station is in the driver's State (PlayerState::radio, the game's own
// numbers); a passenger's game retunes with the game's own command when its own differs, and does not take the radio buttons meanwhile.
// [sa fork] And the same song at the same second: the driver's game tells what its radio plays and where in it (tellSong, a body of the co-op bridge),
// a passenger's starts that. Game thread.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

class PS2Runtime;

namespace gtasa::net::radio
{
    void install(PS2Runtime &runtime);
    // what this player's radio plays or is being tuned to: 1 to 11 a station, 12 off; 0: nothing to share (on foot, a police radio, a bicycle)
    uint8_t station();
    // once a frame: the driver's station while this player rides along, else 0. [sa fork] `player`: who drives; `theirNow`: what the clock of their
    // States says now, below 0: not known
    void hearDriver(uint8_t driver, double now, int player = -1, double theirNow = -1);
    // [sa fork] of who drives: on a change and now and then; empty: nothing to tell. `clock`: as in this game's own States
    std::vector<uint8_t> tellSong(double now, uint32_t clock);
    void songHeard(int from, const std::vector<uint8_t> &body, double now);
    void forget(int player); // -1: everybody
    std::string report();
}

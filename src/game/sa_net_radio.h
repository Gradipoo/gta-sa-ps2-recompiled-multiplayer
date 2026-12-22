// [sa] Multiplayer: everybody in a car hears the driver's station. The station is in the driver's State (PlayerState::radio, the game's own
// numbers); a passenger's game retunes with the game's own command when its own differs, and does not take the radio buttons meanwhile.
// Only the station is the same, not the second of the song. Game thread.
#pragma once

#include <cstdint>

class PS2Runtime;

namespace gtasa::net::radio
{
    void install(PS2Runtime &runtime);
    // what this player's radio plays or is being tuned to: 1 to 11 a station, 12 off; 0: nothing to share (on foot, a police radio, a bicycle)
    uint8_t station();
    // once a frame: the driver's station while this player rides along, else 0
    void hearDriver(uint8_t driver, double now);
}

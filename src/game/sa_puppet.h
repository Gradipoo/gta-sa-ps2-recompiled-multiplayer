// [sa] Online co-op groundwork: "puppet" player peds outside CWorld::Players (spike A of the online co-op plan).
//
// The game has two player slots. A puppet is a CPlayerPed made the way CPlayerPed::SetupPlayerPed (0x1A06E0) makes one
// (operator new 0x7E0 bytes, the constructor with player index 1, CWorld::Add) but never stored in CWorld::Players, so
// the two-player logic, the camera and the HUD do not see it. Each puppet is driven by a pad of its own: while the game
// processes it, its pad stands in for player 2's.
// Control channel: `puppet spawn [x y z]`, `puppet list`, `puppet remove N`, `puppet pad N ...`.
#pragma once

#include <cstdint>

class PS2Runtime;

namespace gtasa::puppet
{
    void install(PS2Runtime &runtime); // main thread, after the trainer: hooks and control commands
}

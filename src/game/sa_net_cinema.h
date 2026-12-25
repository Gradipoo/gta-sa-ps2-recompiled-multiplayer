// [sa fork] Multiplayer: while the driver has the cinematic camera on (the last of the views the camera button goes through), everybody who rides in that
// car sees the driver's picture: the same shot, cut at the same moment. The game picks its shots at random, so switching it on in every
// game would show something else to each. The camera is in the driver's State (net/carview.h). Game thread.
#pragma once

#include "net/protocol.h"

#include <cstdint>
#include <string>

namespace gtasa::net::cinema
{
    // the driver: puts the camera into what the others are told, if it is a cinematic one. `car`: the car driven
    void tell(uint32_t car, sa_net::PlayerState &me);
    // a passenger, once a frame: the driver as shown now, and that car's script handle. Null: not riding, or the game is left
    void follow(const sa_net::PlayerState *driver, int32_t car, double now);
    bool camera(float src[3], float front[3], float up[3], float &fov); // false: the game's own
    std::string report(); // for `net`
}

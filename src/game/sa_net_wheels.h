// [sa fork] Multiplayer: the front wheels, the brake lights and the engine fire of a car that another game drives. This game's own frame of the
// car works the first two out anew from a driver who does nothing here, so they are written behind it. Game thread.
#pragma once

#include <cstdint>

class PS2Runtime;

namespace gtasa::net::wheels
{
    void install(PS2Runtime &runtime);
    // every frame, for a copy (its address): how far the front wheels are turned (radians, left is above 0), whether it brakes
    void show(uint32_t car, float steer, bool brakes);
    void hang(uint32_t car, uint32_t wheel, float out); // after show(), a car: how far that wheel's spring is out (1: all of it, more: hydraulics)
    // the health a copy gets for its owner's: it smokes and burns as over there, and never blows up by itself
    float healthFor(uint32_t car, float owners);
    void forget();
}

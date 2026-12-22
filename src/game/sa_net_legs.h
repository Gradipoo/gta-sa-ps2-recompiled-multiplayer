// [sa] The legs of another player's copy while it holds a gun up (docs/MULTIPLAYER.md). The game's own "aim" and "shoot" tasks for people stand
// still; the copy is moved anyway, so it slid. The player's way of moving with a gun is given to them here. Game thread.
#pragma once

#include <cstdint>
#include <string>

class PS2Runtime;

namespace gtasa::net::legs
{
    // the move command of one copy's gun task, as far as it has come: the game's own takes a moment too
    struct Stride
    {
        uint32_t task = 0;
        float side = 0, back = 0;
        bool held = false; // it may not step back by itself
    };

    void install(PS2Runtime &runtime);
    // every frame a copy on foot aims or fires: how it moves (metres a second), the way its body faces, the point it aims at
    void stepWithGun(int player, uint32_t ped, const float vel[3], float heading, const float point[3], Stride &stride);
    // every other frame of a copy on foot
    void gunDown(uint32_t ped, Stride &stride);
    // tests: the animations that run on a person, "id:weight:speed" with a + between them
    std::string animations(uint32_t ped);
}

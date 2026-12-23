// [sa] An effect's particles, native: moved (0x3CA6C0) and drawn (0x3CA7C0). sa_ee_particles.cpp; hooked in sa_ee_scene.cpp.
#pragma once

#include "ps2_runtime.h"

#include <cstdint>
#include <string>

namespace gtasa::eenative
{
    // false: nothing done, the game's code has to run
    bool particlesUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    bool particlesRender(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    bool particlesToCompare(uint8_t *rdram, R5900Context *ctx); // SA_EE_VERIFY=1: the emitter at a0 has particles
    std::string particlesStatus(); // `natives status`: particles moved and drawn here, and the properties that were left to the game
}

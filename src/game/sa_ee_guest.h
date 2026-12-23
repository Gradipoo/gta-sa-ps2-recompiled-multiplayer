// [sa] Guest memory, registers and calls for the native versions of game functions (sa_ee_scene.cpp, sa_ee_particles.cpp). Game thread.
#pragma once

#include "game/sa_ee_check.h"

#include <bit>
#include <cstdint>

namespace gtasa::eenative
{
    struct Guest
    {
        uint8_t *rdram;
        R5900Context *ctx;
        PS2Runtime *runtime;

        template <typename T>
        T read(uint32_t address) const { return ps2Read<T>(rdram, ctx, runtime, address, ~0u); }
        uint32_t word(uint32_t address) const { return read<uint32_t>(address); }
        float number(uint32_t address) const { return std::bit_cast<float>(word(address)); }
        float ram(uint32_t address) const { return std::bit_cast<float>(Ps2FastRead32(rdram, address)); } // a fixed address
        uint32_t gp(uint32_t offset) const { return GPR_U32(ctx, 28) + offset; }
        template <typename T>
        void write(uint32_t address, T value) const { ps2Write<T>(rdram, ctx, runtime, address, value, ~0u); }
        __m128 quad(uint32_t address) const { return _mm_castsi128_ps(read<__m128i>(address & ~0xFu)); }

        // Returns to the caller. `turns`: loop turns the game's code would have counted as time
        void leave(uint32_t turns = 0u) const
        {
            ctx->pc = GPR_U32(ctx, 31);
            if (turns)
                (void)runtime->eeScheduler().fastClock().tryAdvance(32u * turns);
        }
        // One of the game's functions, to its end (checkpoints are deferred by the caller); $ra is kept
        bool call(uint32_t function) const
        {
            const __m128i ra = ctx->r[31];
            const uint32_t back = GPR_U32(ctx, 31);
            const bool done = core::hook::callGuest(runtime->lookupFunction(function), function, back, rdram, ctx, runtime) ||
                              core::hook::finishGuestCall(back, rdram, ctx, runtime);
            ctx->r[31] = ra;
            return done;
        }
    };
}

// [sa fork] Who stands on another player's vehicle: a truck's bed, a boat, a roof. Every game shows that vehicle a little behind its driver's, each by
// its own line, so a place on the map trails behind it or hangs in the air beside it. The place on the vehicle is told instead (PlayerState::Upon),
// and the copy stands there on this game's picture of the vehicle. Game thread.
#pragma once

#include "game/sa_net_world.h"

namespace gtasa::net::upon
{
    using sa_net::PlayerState;
    using sa_guest::rd32;
    constexpr uint32_t kPedStandsOn = 0x5A8u; // the entity under the feet; seen live on three trucks and cars, 2026-12-23
    constexpr double kJumpMs = 1200.0;        // off its bed with a jump: still told by the vehicle
    constexpr float kStepsFrom = 0.4f;        // m/s on the vehicle: slower is its shaking

    // this player's: `s` has their place and speed on the map; `whose` finds the player whose vehicle an address is, -1: nobody's
    template <class Whose>
    void tell(uint32_t ped, PlayerState &s, double now, Whose whose)
    {
        static uint32_t last = 0;
        static double at = 0;
        const bool ground = !(s.flags & PlayerState::InAir);
        uint32_t car = ground ? rd32(ped + kPedStandsOn) : now - at < kJumpMs && now >= at ? last : 0;
        const int p = car ? whose(car) : -1;
        if (p < 0 || !sa_guest::inRam(rd32(car + world::n::kEntMatrix), 0x40u))
            return void(last = 0);
        if (ground)
            last = car, at = now;
        const uint32_t m = rd32(car + world::n::kEntMatrix);
        float mid[3], v[3], off[3], on[3];
        world::readVec(m + world::n::kMatrixPos, mid), world::readVec(car + world::n::kMoveSpeed, v);
        for (int k = 0; k < 3; ++k)
            off[k] = s.pos[k] - mid[k];
        for (uint32_t k = 0; k < 3; ++k)
        {
            float row[3];
            world::readVec(m + 0x10u * k, row);
            on[k] = off[0] * row[0] + off[1] * row[1] + off[2] * row[2];
        }
        if (!PlayerState::fits(on))
            return;
        s.how |= PlayerState::Upon, s.ride = static_cast<uint8_t>(p);
        std::copy(on, on + 3, s.on);
        for (int k = 0; k < 3; ++k)
            s.vel[k] -= v[k] * world::kSpeedUnit;
        if (std::hypot(s.vel[0], s.vel[1]) < kStepsFrom)
            s.vel[0] = s.vel[1] = s.vel[2] = 0;
    }
    // where that is on this game's picture of the vehicle, and how fast it goes there
    inline void place(uint32_t car, const PlayerState &s, float pos[3], float vel[3])
    {
        const uint32_t m = rd32(car + world::n::kEntMatrix);
        world::readVec(m + world::n::kMatrixPos, pos), world::readVec(car + world::n::kMoveSpeed, vel);
        for (int k = 0; k < 3; ++k)
            vel[k] *= world::kSpeedUnit;
        for (uint32_t k = 0; k < 3; ++k)
        {
            float row[3];
            world::readVec(m + 0x10u * k, row);
            for (int c = 0; c < 3; ++c)
                pos[c] += row[c] * s.on[k];
        }
    }
}

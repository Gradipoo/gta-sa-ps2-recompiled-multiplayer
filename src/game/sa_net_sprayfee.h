// [sa fork] A spray shop takes its $100 from every player in the car, because each one's own game sees the car they sit in get painted. The one
// who drives pays; who rides along in another player's car gets it back at once. Game thread.
#pragma once

#include "game/sa_net_garage.h"
#include "game/sa_net_world.h"

namespace gtasa::net::sprayfee
{
    constexpr int32_t kFee = 100;
    // once a frame; `me`: this player's person, 0: none; `cars`: the copies of the cars the others drive here
    inline void frame(uint32_t me, const int32_t (&cars)[sa_net::kMaxPlayers])
    {
        static int32_t had = 0;
        static bool rode = false;
        const uint32_t car = me ? world::vehicleOf(me) : 0;
        bool rides = false;
        for (const int32_t c : cars)
            rides = rides || (car && world::carOf(c) == car);
        const int32_t has = static_cast<int32_t>(world::rd32(world::a::kPlayerMoney));
        if (rides && rode && had - has == kFee)
        {
            float at[3];
            world::entityPosition(car, at);
            if (garage::sprays(at))
                sa_guest::wr32(world::a::kPlayerMoney, static_cast<uint32_t>(had));
        }
        rode = rides, had = static_cast<int32_t>(world::rd32(world::a::kPlayerMoney));
    }
}

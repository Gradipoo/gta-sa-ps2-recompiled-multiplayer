// [sa] The blips on the radar and the map that a script handle names (CRadar::ms_RadarTrace): find one, hide it, show it again.
// Game thread. Used by the players' dots (sa_net.cpp) and the mods' blips (sa_lua.cpp), neither of which may be in a save.
#pragma once

#include "game/sa_addr.h"
#include "game/sa_guest.h"
#include "game/sa_trainer.h"

namespace gtasa::radar
{
    namespace n = ::gtasa::addr::net;

    // the blip's record in guest RAM, 0 when the handle (slot | counter << 16) is none or an old one
    inline uint32_t traceByHandle(int32_t handle)
    {
        const uint32_t h = static_cast<uint32_t>(handle), slot = h & 0xFFFFu;
        const uint32_t t = ::gtasa::addr::kRadarTrace + slot * n::kTraceSize;
        return handle >= 0 && slot < n::kTraceCount && sa_guest::rd16(t + n::kTraceCounter) == h >> 16 ? t : 0;
    }
    inline void showTrace(uint32_t trace, bool on)
    {
        const uint32_t flags = sa_guest::rd8(trace + n::kTraceFlags);
        sa_guest::writeIn<uint8_t>(trainer::guestRam(), trace + n::kTraceFlags, static_cast<uint8_t>(on ? flags | n::kTraceInUse : flags & ~n::kTraceInUse));
    }
}

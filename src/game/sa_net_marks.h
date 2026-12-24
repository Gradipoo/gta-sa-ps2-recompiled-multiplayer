// [sa fork] The marker a player sets on the map (sa_mapmenu.h): the others see it too, in that player's colour, on the radar and the map.
// A body over sa_coop_bridge, on a change and every few seconds for who comes later. sa_net.cpp has the blips. Game thread.
#pragma once

#include "game/sa_mapmenu.h"
#include "game/sa_trainer.h"
#include "net/protocol.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace gtasa::net::marks
{
    struct Place
    {
        bool on = false;
        float x = 0, y = 0;
    };
    inline Place g_theirs[sa_net::kMaxPlayers];
    inline bool g_news[sa_net::kMaxPlayers] = {}; // a new one, for the notice
    inline Place g_noticed[sa_net::kMaxPlayers]; // the last one there was a notice of: a line that was lost for a moment brings no other
    constexpr double kAgainMs = 5000.0;

    // u8 1, i16 x, i16 y (metres), or u8 0
    inline std::vector<uint8_t> tell(double now)
    {
        static std::vector<uint8_t> last;
        static double at = -1e9;
        std::vector<uint8_t> b{0};
        if (float x = 0, y = 0; mapmenu::waypoint(trainer::guestRam(), x, y))
        {
            const auto cx = static_cast<uint16_t>(static_cast<int16_t>(std::lround(x))), cy = static_cast<uint16_t>(static_cast<int16_t>(std::lround(y)));
            b = {1, static_cast<uint8_t>(cx), static_cast<uint8_t>(cx >> 8), static_cast<uint8_t>(cy), static_cast<uint8_t>(cy >> 8)};
        }
        if (b == last && now - at < kAgainMs && now >= at)
            return {};
        last = b, at = now;
        return b;
    }
    inline void heard(int from, const std::vector<uint8_t> &b)
    {
        Place &p = g_theirs[from];
        if (b.size() == 1 && !b[0])
            p = g_noticed[from] = {};
        if (b.size() != 5 || b[0] != 1)
            return;
        const float x = static_cast<int16_t>(static_cast<uint16_t>(b[1] | b[2] << 8)), y = static_cast<int16_t>(static_cast<uint16_t>(b[3] | b[4] << 8));
        if (std::fabs(x) > 4000.0f || std::fabs(y) > 4000.0f)
            return;
        p = {true, x, y};
        if (Place &n = g_noticed[from]; !n.on || std::hypot(x - n.x, y - n.y) > 5.0f)
            g_news[from] = true, n = p;
    }
    inline void forget(int player) { g_theirs[player] = {}, g_news[player] = false; }
}

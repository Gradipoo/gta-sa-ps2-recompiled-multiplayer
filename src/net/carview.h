// [sa fork] The driver's cinematic camera as it travels inside a State (net/protocol.h), for the friends who ride in that car: where it is from the
// car's middle, which way it looks, how wide. From the car and not in the world: a passenger's game shows the car a moment in the past and
// smooths it, so only this keeps the car where the driver has it in the picture. Header-only standard C++, no game.
#pragma once

#include <cmath>
#include <cstdint>

namespace sa_net
{
    struct CarView
    {
        uint8_t shot = 0;   // another number: the camera has cut to another place, nothing glides from the last one to this
        float off[3] = {};  // camera minus the car's middle, along the world's axes, metres
        float front[3] = {0, 1, 0}, up[3] = {0, 0, 1};
        float fov = 70.0f;  // degrees

        static constexpr float kMostOff = 300.0f, kOffStep = 0.01f, kUnitStep = 1.0f / 32000.0f, kFovStep = 0.01f, kLeastFov = 5.0f, kMostFov = 150.0f;

        bool valid() const
        {
            float ff = 0, uu = 0, fu = 0;
            for (int k = 0; k < 3; ++k)
            {
                if (!(std::fabs(off[k]) <= kMostOff))
                    return false;
                ff += front[k] * front[k], uu += up[k] * up[k], fu += front[k] * up[k];
            }
            return ff > 0.9f && ff < 1.1f && uu > 0.9f && uu < 1.1f && std::fabs(fu) < 0.3f && fov >= kLeastFov && fov <= kMostFov;
        }
        // between two of the same shot, k 0..1
        static CarView mix(const CarView &a, const CarView &b, float k)
        {
            CarView o = b;
            for (int c = 0; c < 3; ++c)
                o.off[c] = a.off[c] + (b.off[c] - a.off[c]) * k, o.front[c] = a.front[c] + (b.front[c] - a.front[c]) * k, o.up[c] = a.up[c] + (b.up[c] - a.up[c]) * k;
            o.fov = a.fov + (b.fov - a.fov) * k;
            return unit(o.front) && unit(o.up) ? o : b;
        }
        static bool unit(float v[3])
        {
            const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (!(l > 0.01f))
                return false;
            v[0] /= l, v[1] /= l, v[2] /= l;
            return true;
        }
    };

    // The driver's side: numbers the shots. A cut is another mode of the game's camera, or a jump that no moving camera makes: against the car as well
    // as in the world (one that stands at the roadside moves against the car, one that hangs on it moves in the world). One cut too many only
    // leaves out one step of smoothing.
    class Shots
    {
    public:
        uint8_t number(int mode, const float world[3], const CarView &v)
        {
            float moved = 0, slid = 0, turn = 0;
            for (int k = 0; k < 3; ++k)
            {
                moved += (world[k] - m_world[k]) * (world[k] - m_world[k]), slid += (v.off[k] - m_last.off[k]) * (v.off[k] - m_last.off[k]);
                turn += v.front[k] * m_last.front[k];
            }
            if (!m_have || mode != m_mode || (moved > kJump * kJump && slid > kJump * kJump) || turn < 0.8f)
                ++m_shot;
            m_have = true, m_mode = mode, m_last = v;
            for (int k = 0; k < 3; ++k)
                m_world[k] = world[k];
            return m_shot;
        }
        void stop() { m_have = false; }

    private:
        static constexpr float kJump = 2.0f;
        bool m_have = false;
        int m_mode = 0;
        uint8_t m_shot = 0;
        float m_world[3] = {};
        CarView m_last;
    };
}

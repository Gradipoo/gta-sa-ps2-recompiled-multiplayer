// [sa] Smooth movement out of the States that arrive (docs/MULTIPLAYER.md): a remote player is shown kDelayMs in the past, between
// the two States around that moment, so a late or lost one does not show. With nothing newer it goes on with the last speed for a
// moment, then stops. Header-only standard C++, no game.
#pragma once

#include "net/protocol.h"

#include <algorithm>
#include <cmath>
#include <deque>

namespace sa_net
{
    class Interpolator
    {
    public:
        static constexpr double kDelayMs = 100.0;       // three States at 30 a second
        static constexpr double kExtrapolateMs = 250.0; // how long a player goes on without news
        static constexpr float kTeleportMetres = 30.0f; // further apart than this: jump, do not glide
        static constexpr size_t kKeep = 32;

        Interpolator() = default;
        explicit Interpolator(double delayMs) : m_delay(delayMs) {}
        void reset() { m_buf.clear(), m_haveOffset = false; }
        bool empty() const { return m_buf.empty(); }

        // a State that arrived at `nowMs` (the receiver's clock); older ones than the newest are dropped
        bool push(const PlayerState &s, double nowMs)
        {
            if (!m_buf.empty())
            {
                const int32_t dSeq = static_cast<int32_t>(s.seq - m_buf.back().seq), dTime = static_cast<int32_t>(s.time - m_buf.back().time);
                if (dSeq <= 0)
                    return false;
                if (dTime <= 0 || dTime > 10000) // the sender's clock was set anew, or a long silence: start over
                    reset();
            }
            // the sender's clock against ours: the smallest delay seen is the truest; it creeps up 1 ms a second, so a clock that
            // runs slower than ours, or a longer way, is followed too
            const double offset = nowMs - static_cast<double>(s.time);
            if (!m_haveOffset || offset < m_offset + (nowMs - m_offsetAt) * 0.001)
                m_offset = offset, m_offsetAt = nowMs, m_haveOffset = true;
            m_buf.push_back(s);
            if (m_buf.size() > kKeep)
                m_buf.pop_front();
            return true;
        }

        // the player at `nowMs`; false when nothing is known yet
        bool sample(double nowMs, PlayerState &out) const
        {
            if (m_buf.empty())
                return false;
            const double t = nowMs - (m_offset + (nowMs - m_offsetAt) * 0.001) - m_delay; // on the sender's clock
            if (t >= m_buf.back().time)
            {
                out = m_buf.back();
                const double ahead = std::min(t - out.time, kExtrapolateMs) / 1000.0;
                for (int i = 0; i < 3; ++i)
                    out.pos[i] += out.vel[i] * static_cast<float>(ahead);
                return true;
            }
            size_t i = m_buf.size() - 1;
            while (i > 0 && m_buf[i - 1].time > t)
                --i;
            if (i == 0)
                return out = m_buf.front(), true;
            const PlayerState &a = m_buf[i - 1], &b = m_buf[i];
            const float k = static_cast<float>((t - a.time) / static_cast<double>(b.time - a.time));
            out = k < 0.5f ? a : b; // what cannot be mixed: flags, weapon, model ...
            if (std::hypot(a.pos[0] - b.pos[0], a.pos[1] - b.pos[1], a.pos[2] - b.pos[2]) > kTeleportMetres)
                return true;
            for (int c = 0; c < 3; ++c)
                out.pos[c] = a.pos[c] + (b.pos[c] - a.pos[c]) * k, out.vel[c] = a.vel[c] + (b.vel[c] - a.vel[c]) * k;
            out.heading = wrapAngle(a.heading + wrapAngle(b.heading - a.heading) * k);
            mixQuat(a.quat, b.quat, k, out.quat);
            return true;
        }

        // an angle brought into -pi..pi (any finite input)
        static float wrapAngle(float a) { return std::remainder(a, 2.0f * kPi); }

    private:
        // the normalised mix of two rotations, the short way round
        static void mixQuat(const float a[4], const float b[4], float k, float out[4])
        {
            float dot = 0, len = 0;
            for (int i = 0; i < 4; ++i)
                dot += a[i] * b[i];
            for (int i = 0; i < 4; ++i)
                out[i] = a[i] * (1 - k) + (dot < 0 ? -b[i] : b[i]) * k, len += out[i] * out[i];
            len = len > 1e-6f ? 1.0f / std::sqrt(len) : 1.0f;
            for (int i = 0; i < 4; ++i)
                out[i] *= len;
        }

        std::deque<PlayerState> m_buf; // by time
        double m_delay = kDelayMs; // how far in the past it is shown
        double m_offset = 0, m_offsetAt = 0;
        bool m_haveOffset = false;
    };
}

// [sa] The VU0 collision programs' native versions (sa_vu0_native.cpp) for our own code that stands in for the guest loop around
// them (sa_ee_native.cpp). Results are those of the microcode bit for bit. Game thread.
#pragma once

#include "runtime/ps2_host_std.h" // fpControl
#include "ps2_runtime.h"

#include <cstdint>

namespace gtasa::vu0native
{
    // VU0 code memory holds the collision overlay and its native versions may run (SA_VU0_NATIVE, PS2X_VU0_NATIVE on, PS2X_VU0_VERIFY off)
    bool collisionOverlayLoaded(PS2Runtime &runtime);
    // VU0 0x3A0 on ctx's VU0 registers: sphere vf12 against the triangle vf14 / vf15 / vf16 with the plane vf17; vi1 = 1 when they touch
    // .. inside a VuRounding that is on
    void sphereVsTriangle(R5900Context *ctx);
    // The VU's rounding (toward zero) for many programs in a row: changing it costs more than a short program. Off while anything else
    // runs (a scheduler stop), and at the end of the scope.
    class VuRounding
    {
    public:
        void on()
        {
            if (m_on)
                return;
            m_before = ps2x::fpControl();
            ps2x::setFpControl(ps2x::towardZero(m_before));
            m_on = true;
        }
        void off()
        {
            if (m_on)
                ps2x::setFpControl(m_before);
            m_on = false;
        }
        VuRounding() = default;
        VuRounding(const VuRounding &) = delete;
        VuRounding &operator=(const VuRounding &) = delete;
        ~VuRounding() { off(); }

    private:
        ps2x::FpControl m_before{};
        bool m_on = false;
    };
    // The same program's first test alone, for many planes (x, y, z in 1/4096, distance in 1/128): reaches[i] = 0 where the sphere is
    // farther from plane i than its radius, which is where the program ends early with vi1 = 0. Inside a VuRounding that is on.
    void sphereReachesPlanes(const float sphere[4], const int16_t (*planes)[4], uint32_t count, uint8_t *reaches);
    // Up to four triangles that pass that test (corners[0 .. 2][i].xyz in 1/128): kind[i] = kTouchMiss where the program ends with vi1 = 0,
    // else the program has to run; kTouchOutsideAll: .. and it may use the vf3 the programs before left. squares[i]: missedVf3() of it is
    // the vf3 this triangle's program leaves when it misses. Only for a sphere that is touchable(), inside a VuRounding that is on.
    enum : uint8_t
    {
        kTouchNone = 0, // too far from the plane
        kTouchRun,
        kTouchOutsideAll,
        kTouchMiss,
    };
    bool touchable(const float sphere[4]);
    void sphereTouches(const float sphere[4], const int16_t (*const corners[3])[4], const int16_t (*planes)[4], uint32_t n, uint8_t *kind, float (*squares)[4]);
    __m128 missedVf3(const float squares[4]);
}

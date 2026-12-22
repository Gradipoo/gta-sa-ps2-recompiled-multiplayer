// [sa] The animation blend chain as C++ with the game's numbers: quaternion to matrix (0x10E8D0), one association's node (0x105BA0, with the
// slerp 0x107650 and the sine 0x53B178 inside it) and the per-node loop (0x103080). Game thread. docs/PERFORMANCE.md "What a native version
// leaves behind", docs/PS2RECOMP_PATCHES.md (SA_QUAT_MATRIX_NATIVE, SA_ANIM_NODE_NATIVE, SA_ANIM_BLEND_NATIVE).
//
// Header only and free of the game's other headers, so that tools/anim_native_check.py can compile it next to the converted originals and
// compare them on millions of made-up cases (tests/anim_native/anim_native_test.cpp).
//
// Exactness. Every number goes through the same helpers as the converted code (ps2_fadd / ps2_fmul / ps2_fsub / ps2_fdiv, the C.xx.S
// compares, ps2_vadd / ps2_vmul): operations in the order of the game's code, no fused multiply-add (nothing here is written as a * b + c in one
// expression), so every input gives the game's result, also zeros, denormals and the exponent-255 numbers; no test for "normal" is needed.
// The game's sine is NOT a polynomial: 0x53B178 reduces the angle and calls three runtime stubs (__ieee754_rem_pio2f 0x537C48, __kernel_sinf
// 0x539AE0, __kernel_cosf 0x539128; third_party/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/LibC.cpp) that use the host's sinf / cosf;
// guestSine() is that function with the same expressions and the same host calls.
//
// What is left to the game's code (the function returns false, nothing written): a pointer outside the fast part of main RAM (the same limits
// as the converted code's own loads and stores), an output in the frame the function would have used, an output that is not 16-byte aligned,
// the keyframe advance 0x105E30 (a node whose time ran out), and a sine of an angle beyond 2^22 radians.
//
// Memory is read and written in the order of the game's code (so that outputs that overlap an input behave as in the game), the three places
// written are saved first and put back when the function gives up half way.
#pragma once

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace gtasa::eenative::anim
{
    // ---- guest memory, as the converted code reads it (ps2Read: below g_ps2FastReadLimit in place) --------------------------------------------
    // Main RAM below the fast limits is read and written in place, as ps2Read / ps2Write do; the scratchpad (0x70000000, 16 KB) in place too, as
    // PS2Runtime::Load32 / Store32 do for an access that is aligned to its size (the game's blend blocks live there: 0x102930 passes
    // 0x70000010 + 24 * n as the blend). What the game would send through its slow path for anything else - the mirrors (0x20000000, 0x80000000,
    // 0xA0000000 forms), an unaligned scratchpad access, an access over the end of the scratchpad, a debug watch being armed - makes `ok` false
    // and the function gives up (before anything stays written: the journal puts it back).
    struct Memory
    {
        uint8_t *rdram;
        uint32_t readLimit = g_ps2FastReadLimit, writeLimit = g_ps2FastWriteLimit;
        bool ok = true; // false: an address the game's code would send through the checked path
        bool spr = true; // the scratchpad may be used (not while a debug watch is armed)

        explicit Memory(uint8_t *ram) : rdram(ram), spr(g_ps2FastReadLimit != 0u && g_ps2FastWriteLimit != 0u && g_ps2ScratchpadHost != nullptr) {}
        uint8_t *place(uint32_t address, uint32_t size, uint32_t limit)
        {
            if (address < limit) [[likely]]
                return rdram + address;
            const uint32_t offset = address - PS2_SCRATCHPAD_BASE;
            if (spr && offset < PS2_SCRATCHPAD_SIZE && (offset & (size - 1u)) == 0u && offset + size <= PS2_SCRATCHPAD_SIZE) [[likely]]
                return g_ps2ScratchpadHost + offset;
            ok = false;
            return nullptr;
        }
        template <typename T>
        T load(uint32_t address)
        {
            T value{};
            if (const uint8_t *at = place(address, sizeof(T), readLimit)) [[likely]]
                std::memcpy(&value, at, sizeof(T));
            return value;
        }
        template <typename T>
        void store(uint32_t address, T value)
        {
            if (uint8_t *at = place(address, sizeof(T), writeLimit)) [[likely]]
                std::memcpy(at, &value, sizeof(T));
        }
        // a 16-byte block (sqc2: the address with its low 4 bits dropped)
        void storeBlock(uint32_t address, __m128 value)
        {
            if (uint8_t *at = place(address & ~0xFu, 16u, writeLimit)) [[likely]]
                _mm_store_ps(reinterpret_cast<float *>(at), value);
        }
        float number(uint32_t address) { return std::bit_cast<float>(load<uint32_t>(address)); }
        void put(uint32_t address, float value) { store<uint32_t>(address, std::bit_cast<uint32_t>(value)); }
    };

    // Why a native gave up: the source line of the `gaveUpAt(__LINE__)` that did it, and how often (EE thread only). `natives status` shows them, so
    // a piece that never runs in the game tells why (docs/PERFORMANCE.md).
    constexpr uint32_t kRefusals = 48;
    inline uint32_t g_refusedAt[kRefusals] = {};
    inline uint64_t g_refusedCount[kRefusals] = {};
    inline bool gaveUpAt(uint32_t line)
    {
        for (uint32_t i = 0; i < kRefusals; ++i)
        {
            if (g_refusedAt[i] == line || g_refusedAt[i] == 0u)
            {
                g_refusedAt[i] = line;
                ++g_refusedCount[i];
                break;
            }
        }
        return false;
    }

    // [address, address + size) meets [base, base + length)
    inline bool rangesOverlap(uint32_t address, uint32_t size, uint32_t base, uint32_t length)
    {
        return static_cast<uint64_t>(address) < static_cast<uint64_t>(base) + length && static_cast<uint64_t>(address) + size > base;
    }

    // ---- 1. 0x10E8D0: a quaternion and a position to an RwMatrix ----------------------------------------------------------------------------
    // (a0 = the matrix: right, up, at, pos with the flags word at +0xC = 3; a1 = x y z w at +0 .. +0xC, the position at +0x10 .. +0x18). A leaf:
    // it touches v1 (= 3), f0 .. f11 and memory. Everything is left as the game leaves it, the temporaries too: no caller needs less, but the
    // few stores cost nothing against the 40 multiplications.
    inline bool quatMatrix(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        const uint32_t a0 = GPR_U32(ctx, 4), a1 = GPR_U32(ctx, 5);
        if (a0 >= g_ps2FastWriteLimit - 0x40u || a1 >= g_ps2FastReadLimit - 0x20u || a0 >= g_ps2FastReadLimit) // lwc1 at a1 + 0x18 comes after the stores
            return false;
        Memory m(rdram);
        float f7 = m.number(a1), f6 = m.number(a1 + 4), f4 = m.number(a1 + 8);
        const float f5 = 2.0f; // 0x40000000
        float f0 = m.number(a1 + 12);
        float f2 = 1.0f; // 0x3F800000
        const float f11 = ps2_fmul(f7, f7);
        float f3 = ps2_fmul(f6, f6);
        float f1 = ps2_fmul(f4, f4);
        const float f10 = ps2_fmul(f6, f4);
        const float f9 = ps2_fmul(f4, f7);
        const float f8 = ps2_fmul(f7, f6);
        f4 = ps2_fmul(f0, f4);
        f7 = ps2_fmul(f0, f7);
        f6 = ps2_fmul(f0, f6);
        f0 = ps2_fadd(f3, f1);
        f0 = ps2_fmul(f5, f0);
        f0 = ps2_fsub(f2, f0);
        m.put(a0, f0);
        f1 = ps2_fadd(f11, f1);
        f0 = ps2_fadd(f11, f3);
        f1 = ps2_fmul(f5, f1);
        f0 = ps2_fmul(f5, f0);
        f3 = ps2_fsub(f2, f1);
        f0 = ps2_fsub(f2, f0);
        f2 = ps2_fadd(f8, f4);
        f2 = ps2_fmul(f5, f2);
        f1 = ps2_fsub(f8, f4);
        m.put(a0 + 4, f2);
        f2 = ps2_fsub(f9, f6);
        f4 = ps2_fmul(f5, f1);
        f2 = ps2_fmul(f5, f2);
        m.put(a0 + 8, f2);
        f1 = ps2_fadd(f9, f6);
        f2 = ps2_fmul(f5, f1);
        m.put(a0 + 0x10, f4);
        m.put(a0 + 0x14, f3);
        f3 = ps2_fadd(f10, f7);
        f1 = ps2_fsub(f10, f7);
        f3 = ps2_fmul(f5, f3);
        m.put(a0 + 0x18, f3);
        f1 = ps2_fmul(f5, f1);
        m.put(a0 + 0x20, f2);
        m.put(a0 + 0x24, f1);
        m.put(a0 + 0x28, f0);
        m.store<uint32_t>(a0 + 0x30, 0u);
        m.store<uint32_t>(a0 + 0x34, 0u);
        m.store<uint32_t>(a0 + 0x38, 0u);
        m.store<uint32_t>(a0 + 0xC, 3u);
        f0 = m.number(a1 + 0x10);
        m.put(a0 + 0x30, f0);
        f0 = m.number(a1 + 0x14);
        m.put(a0 + 0x34, f0);
        f0 = m.number(a1 + 0x18);
        m.put(a0 + 0x38, f0);
        if (!m.ok) // (cannot happen after the tests above)
            return gaveUpAt(__LINE__);
        // f0 .. f11 and v1 as the game leaves them
        ctx->f[0] = f0, ctx->f[1] = f1, ctx->f[2] = f2, ctx->f[3] = f3, ctx->f[4] = f4, ctx->f[5] = f5, ctx->f[6] = f6, ctx->f[7] = f7;
        ctx->f[8] = f8, ctx->f[9] = f9, ctx->f[10] = f10, ctx->f[11] = f11;
        SET_GPR_S32(ctx, 3, 3);
        ctx->pc = GPR_U32(ctx, 31);
        return true;
    }

    // ---- the game's sine (0x53B178) ---------------------------------------------------------------------------------------------------------
    // The range test is the game's code, the rest is what its three stubs do (LibC.cpp __ieee754_rem_pio2f, __kernel_sinf, __kernel_cosf; the
    // expressions are the same, tools/anim_native_check.py looks for them in that file). False: an angle whose reduction is left to the game.
    inline bool guestSine(float x, float &result)
    {
        const uint32_t magnitude = std::bit_cast<uint32_t>(x) & 0x7FFFFFFFu;
        if (magnitude <= 0x3F490FD8u) // 0x53B1A0: slt (0x3F490FD8 < magnitude); the kernel is called with iy = 0: sinf(x + 0)
        {
            result = ::sinf(x + 0.0f);
            return true;
        }
        if (magnitude >= 0x4A800000u) // 2^22 and up (and the exponent-255 numbers): the stub's float -> int conversion is not defined there
            return gaveUpAt(__LINE__);
        constexpr float kPi = 3.14159265358979323846f;
        constexpr float kHalfPi = kPi * 0.5f;
        constexpr float kInvHalfPi = 2.0f / kPi;
        const int32_t n = static_cast<int32_t>(std::nearbyintf(x * kInvHalfPi));
        const float y0 = x - (static_cast<float>(n) * kHalfPi);
        const float y1 = 0.0f;
        switch (static_cast<uint32_t>(n) & 3u)
        {
        case 0u:
            result = ::sinf(y0 + y1); // __kernel_sinf, iy = 1
            break;
        case 1u:
            result = ::cosf(y0 + y1);
            break;
        case 2u:
            result = -::sinf(y0 + y1);
            break;
        default:
            result = -::cosf(y0 + y1);
            break;
        }
        return true;
    }

    // ---- 2. 0x105BA0: one association's node: position and rotation between two keyframes, scaled by the weight --------------------------------
    // (a0 = the association, a1 = position out (3 floats), a2 = rotation out (4 floats), f12 = weight) -> v0 = 0 (the keyframe advance is left
    // to the game). What it leaves behind: $v0 = 0, the callee-saved registers and sp as they were, and in VU0 vf1 .. vf4 and the accumulator
    // as the slerp's vector instructions leave them (the sphere test reads vf3 from an earlier program). Everything else it would have changed is
    // a temporary: $v1, $a0 .. $a3, f0 .. f19, fcr31 (docs/PERFORMANCE.md). The converted functions' frames below sp are not written.
    // The association (read): +0 / +4 slerp angle and sine weight, +8 / +0xA keyframe indexes, +0xC time, +0x10 the hierarchy, +0x14 the node info.
    struct Slerp
    {
        bool slerped = false;
        __m128 first, second, product; // vf1 (the result), vf2 (the second quaternion), the accumulator
        uint32_t weightA, weightB;     // what the converted code puts in vf4.x and vf3.x
    };

    // Words the function wrote, to be put back when it gives up half way (oldest first)
    struct Journal
    {
        static constexpr uint32_t kMax = 96;
        uint32_t address[kMax], old[kMax];
        uint32_t count = 0;
        bool full = false;
        void add(Memory &m, uint32_t at)
        {
            if (count == kMax) [[unlikely]]
            {
                full = true;
                return;
            }
            address[count] = at;
            old[count++] = m.load<uint32_t>(at);
        }
        void undo(Memory &m) // (an address that could not be read was never written)
        {
            while (count != 0u)
            {
                --count;
                if (uint8_t *at = m.place(address[count], 4u, m.writeLimit))
                    std::memcpy(at, &old[count], 4);
            }
        }
    };

    // Where a node's position and rotation go: guest memory (0x105BA0's a1 and a2), written in the game's order ..
    struct MemoryOut
    {
        Memory &m;
        Journal &journal;
        uint32_t position, rotation;
        void begin()
        {
            for (uint32_t i = 0; i < 3; ++i)
            {
                journal.add(m, position + 4u * i);
                m.store<uint32_t>(position + 4u * i, 0u);
            }
            for (uint32_t i = 0; i < 4; ++i)
            {
                journal.add(m, rotation + 4u * i);
                m.store<uint32_t>(rotation + 4u * i, 0u);
            }
        }
        void putPosition(uint32_t i, float v) { m.put(position + 4u * i, v); }
        void putRotation(uint32_t i, uint32_t bits) { m.store<uint32_t>(rotation + 4u * i, bits); }
        uint32_t rotation32(uint32_t i) { return m.load<uint32_t>(rotation + 4u * i); }
        void putRotation(__m128 v) { m.storeBlock(rotation, v); } // sqc2: the 16-byte block
    };
    // .. or the loop's own variables (0x103080 passes it the frame's place, which nothing else reads)
    struct RegisterOut
    {
        float position[3];
        uint32_t rotation[4];
        void begin()
        {
            position[0] = position[1] = position[2] = 0.0f;
            rotation[0] = rotation[1] = rotation[2] = rotation[3] = 0u;
        }
        void putPosition(uint32_t i, float v) { position[i] = v; }
        void putRotation(uint32_t i, uint32_t bits) { rotation[i] = bits; }
        uint32_t rotation32(uint32_t i) const { return rotation[i]; }
        void putRotation(__m128 v) { std::memcpy(rotation, &v, 16); }
    };

    // 0x107650: out = q1 * s0 + q2 * s1 with the weights the sine gives. False: not done (a sine out of range)
    template <class Out>
    inline bool slerp(Out &out, const uint32_t q1[4], const uint32_t q2[4], float angle, float scale, float t, Slerp &left)
    {
        float s0, s1;
        if (ps2_fceq(0.0f, angle)) // 0x107684 c.eq.s: no angle: the second quaternion as it is
        {
            for (uint32_t i = 0; i < 4; ++i)
                out.putRotation(i, q2[i]);
            return true;
        }
        if (ps2_fcle(angle, std::bit_cast<float>(0x3FC90FDBu))) // 0x1076c8 c.le.s: at most a quarter turn
        {
            float f0 = ps2_fsub(1.0f, t);
            if (!guestSine(ps2_fmul(f0, angle), f0))
                return gaveUpAt(__LINE__);
            s0 = ps2_fmul(scale, f0);
            if (!guestSine(ps2_fmul(t, angle), f0))
                return gaveUpAt(__LINE__);
            s1 = ps2_fmul(scale, f0);
        }
        else
        {
            const float rest = ps2_fsub(std::bit_cast<float>(0x40490FDBu), angle);
            float f0 = ps2_fsub(1.0f, t);
            if (!guestSine(ps2_fmul(f0, rest), f0))
                return gaveUpAt(__LINE__);
            s0 = ps2_fmul(scale, f0);
            if (!guestSine(ps2_fmul(t, rest), f0))
                return gaveUpAt(__LINE__);
            s1 = ps2_fmul(scale, -f0); // neg.s then mul.s
        }
        left.weightA = std::bit_cast<uint32_t>(s0); // [sp + 0x58] -> $v1 -> vf4.x
        left.weightB = std::bit_cast<uint32_t>(s1); // [sp + 0x5C] -> $a0 -> vf3.x
        const __m128 a = _mm_castsi128_ps(_mm_set_epi32(static_cast<int>(q1[3]), static_cast<int>(q1[2]), static_cast<int>(q1[1]), static_cast<int>(q1[0])));
        const __m128 b = _mm_castsi128_ps(_mm_set_epi32(static_cast<int>(q2[3]), static_cast<int>(q2[2]), static_cast<int>(q2[1]), static_cast<int>(q2[0])));
        left.product = ps2_vmul(a, _mm_set1_ps(s0));                        // vmulax: ACC = vf1 * vf4.x
        left.first = ps2_vadd(left.product, ps2_vmul(b, _mm_set1_ps(s1))); // vmaddx: vf1 = ACC + vf2 * vf3.x
        left.second = b;
        left.slerped = true;
        out.putRotation(left.first);
        return true;
    }

    // The frames the game's code would have used below sp: 0x80 (0x105BA0), 0x60 (the slerp), 0x30 (the sine). Not written here; a value that
    // is read from there is not something the game's code would have read, and the objects are tested against them.
    constexpr uint32_t kNodeFrames = 0x170u;

    // One node. False: not done; whatever it wrote is in the journal
    template <class Out>
    inline bool nodeCore(Memory &m, Journal &journal, Out &out, uint32_t assoc, float weight, uint32_t frame, Slerp &left, bool &slerped)
    {
        left.slerped = false;
        out.begin(); // 0x105bd4 ..
        uint32_t info = m.load<uint32_t>(assoc + 0x14);
        if (rangesOverlap(info, 0x2Cu, frame, kNodeFrames))
            return gaveUpAt(__LINE__);
        if ((m.load<uint16_t>(info + 0x2A) & 1u) != 0u) // the node runs on a clock: time -= step, and a node whose time is up advances (0x105E30)
        {
            const float time = ps2_fsub(m.number(assoc + 0xC), m.number(info + 0x24));
            if (ps2_fcle(time, 0.0f) || !m.ok)
                return gaveUpAt(__LINE__);
            journal.add(m, assoc + 0xC);
            m.put(assoc + 0xC, time);
        }
        const float scale = weight; // f21
        info = m.load<uint32_t>(assoc + 0x14);
        float f20 = m.number(info + 0x14);
        if ((m.load<uint16_t>(info + 0x2A) & 0x10u) == 0u)
            f20 = ps2_fmul(f20, scale);
        slerped = false;
        if (ps2_fcle(f20, 0.0f)) // nothing to add
            return m.ok || gaveUpAt(__LINE__);
        const uint32_t hierarchy = m.load<uint32_t>(assoc + 0x10);
        const uint32_t kind = m.load<uint16_t>(hierarchy + 4);
        const bool position = (kind & 2u) != 0u; // 32-byte keys with a position, else 20-byte keys
        const uint32_t keys = m.load<uint32_t>(hierarchy + 8);
        const uint32_t stride = position ? 32u : 20u;
        const uint32_t from = keys + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(m.load<uint16_t>(assoc + 0xA)))) * stride;
        const uint32_t to = keys + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(m.load<uint16_t>(assoc + 8)))) * stride;
        if (!m.ok || rangesOverlap(hierarchy, 12u, frame, kNodeFrames) || rangesOverlap(from, 0x20u, frame, kNodeFrames) || rangesOverlap(to, 0x20u, frame, kNodeFrames))
            return gaveUpAt(__LINE__);
        const float span = m.number(to + 0x10);
        float t = 0.0f; // f14
        if (!ps2_fceq(t, span))
        {
            const float remaining = ps2_fsub(span, m.number(assoc + 0xC));
            t = ps2_fdiv(remaining, span);
        }
        if (position)
        {
            const float f3 = m.number(from + 0x14), f0 = m.number(to + 0x14), f4 = m.number(from + 0x18), f1 = m.number(to + 0x18),
                        f5 = m.number(from + 0x1C), f2 = m.number(to + 0x1C);
            const float x = ps2_fadd(f3, ps2_fmul(t, ps2_fsub(f0, f3)));
            const float y = ps2_fadd(f4, ps2_fmul(t, ps2_fsub(f1, f4)));
            const float z = ps2_fadd(f5, ps2_fmul(t, ps2_fsub(f2, f5)));
            out.putPosition(0, ps2_fmul(x, f20)); // stored, read back and multiplied by the weight: the same value
            out.putPosition(1, ps2_fmul(y, f20));
            out.putPosition(2, ps2_fmul(z, f20));
        }
        if ((m.load<uint16_t>(m.load<uint32_t>(assoc + 0x10) + 4) & 1u) != 0u) // has a rotation
        {
            uint32_t q1[4], q2[4]; // the copies on the game's stack
            for (uint32_t i = 0; i < 4; ++i)
            {
                q1[i] = m.load<uint32_t>(from + 4u * i);
                q2[i] = m.load<uint32_t>(to + 4u * i);
            }
            const float angle = m.number(assoc), factor = m.number(assoc + 4);
            if (!m.ok || !slerp(out, q1, q2, angle, factor, t, left))
                return gaveUpAt(__LINE__);
            slerped = left.slerped;
            for (uint32_t i = 0; i < 4; ++i)
                out.putRotation(i, std::bit_cast<uint32_t>(ps2_fmul(std::bit_cast<float>(out.rotation32(i)), f20)));
        }
        return m.ok || gaveUpAt(__LINE__);
    }

    // What 0x105BA0 leaves in the context after a node (see above)
    inline void leaveNode(R5900Context *ctx, const Slerp &left, bool slerped)
    {
        if (slerped)
        {
            // qmtc2.ni moves all 128 bits of the general register: the upper half is what $a0 / $v1 held (the converted code never writes it)
            const uint64_t hiA0 = static_cast<uint64_t>(_mm_extract_epi64(ctx->r[4], 1)), hiV1 = static_cast<uint64_t>(_mm_extract_epi64(ctx->r[3], 1));
            const auto lanes = [](uint32_t bits, uint64_t hi) {
                return _mm_castsi128_ps(_mm_set_epi64x(static_cast<int64_t>(hi), static_cast<int64_t>(static_cast<int32_t>(bits)))); // lw sign-extends
            };
            ctx->vu0_vf[1] = left.first;
            ctx->vu0_vf[2] = left.second;
            ctx->vu0_vf[3] = lanes(left.weightB, hiA0);
            ctx->vu0_vf[4] = lanes(left.weightA, hiV1);
            ctx->vu0_acc = left.product;
        }
    }

    inline bool animNode(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t assoc = GPR_U32(ctx, 4), outPos = GPR_U32(ctx, 5), outRot = GPR_U32(ctx, 6), sp = GPR_U32(ctx, 29);
        const uint32_t frame = sp - kNodeFrames;
        if ((sp & 0xFu) != 0u || (outRot & 0xFu) != 0u || rangesOverlap(outPos, 12u, frame, kNodeFrames) || rangesOverlap(outRot, 16u, frame, kNodeFrames) ||
            rangesOverlap(assoc, 0x18u, frame, kNodeFrames) || runtime->memory().hasCompletedDmacCauses()) // (a 32-bit store to the scratchpad runs the DMAC handlers)
            return gaveUpAt(__LINE__);
        Memory m(rdram);
        Journal journal;
        MemoryOut out{m, journal, outPos, outRot};
        Slerp left;
        bool slerped = false;
        if (!nodeCore(m, journal, out, assoc, ctx->f[12], frame, left, slerped) || journal.full)
        {
            journal.undo(m);
            return gaveUpAt(__LINE__);
        }
        leaveNode(ctx, left, slerped);
        SET_GPR_U64(ctx, 2, 0u); // $v0 = $s0 = 0
        ctx->pc = GPR_U32(ctx, 31);
        return true;
    }

    // ---- 3. 0x103080: the blend: its associations' nodes added up --------------------------------------------------------------------------
    // (a0 = the blend: +0 flags (8: a special kind that the game's code handles, 4: no position, 2: no rotation), +4 .. +0xC
    // the position it starts from, +0x10 the output; a1 = a word and the list of the associations' pointers from +4 to a 0). For each association
    // that has a hierarchy: the node (above) with the weight 1 - (the weights of the associations that carry flag 0x10), its position added, the
    // rotation added or subtracted by the sign of the dot product with the sum so far, the pointer in the list moved on by 0x18 (a write into the
    // list). Then the sum is normalised and written to the output, the position as the weight of the blend. Leaves what 0x105BA0 leaves
    // after its last node, and $v0 = 0 when there was one. Loop turns the game's code counts as time: *turns (32 cycles each).
    // False: not done, nothing written (more than 24 associations, a node that needs the keyframe advance, the special kind of blend).
    inline bool animBlend(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t *turns = nullptr)
    {
        constexpr uint32_t kFrames = 0xA0u + kNodeFrames, kMost = 24u;
        const uint32_t blend = GPR_U32(ctx, 4), list = GPR_U32(ctx, 5), sp = GPR_U32(ctx, 29), gp = GPR_U32(ctx, 28);
        const uint32_t frame = sp - kFrames;
        if ((sp & 0xFu) != 0u || rangesOverlap(blend, 0x14u, frame, kFrames) || rangesOverlap(list, 0x80u, frame, kFrames) ||
            runtime->memory().hasCompletedDmacCauses())
            return gaveUpAt(__LINE__);
        Memory m(rdram);
        const int32_t flags = static_cast<int8_t>(m.load<uint8_t>(blend));
        if ((flags & 8) != 0 && m.load<uint32_t>(m.load<uint32_t>(gp + 0xB0u) + 0xCu) != 0u)
            return gaveUpAt(__LINE__); // the game's code calls 0x1039B0 / 0x103450 for these
        const uint32_t output = m.load<uint32_t>(blend + 0x10);
        if (!m.ok || rangesOverlap(output, 0x1Cu, frame, kFrames))
            return gaveUpAt(__LINE__);
        Journal journal;
        uint32_t loops = 0;
        float f21 = 0.0f, f20 = 0.0f; // the weights of the associations that carry flag 0x10 (f20); all weights of those with a position (f21)
        if (m.load<uint32_t>(list) != 0u)
        {
            uint32_t at = list + 4u, count = 0;
            do
            {
                const uint32_t association = m.load<uint32_t>(at);
                if (m.load<uint32_t>(association + 0x10) != 0u)
                {
                    const uint32_t info = m.load<uint32_t>(association + 0x14);
                    if ((m.load<uint16_t>(info + 0x2A) & 0x10u) != 0u)
                        f20 = ps2_fadd(f20, m.number(info + 0x14));
                }
                at += 4;
                if (++count > kMost || !m.ok)
                    return gaveUpAt(__LINE__);
            } while (m.load<uint32_t>(at) != 0u && (++loops, true));
        }
        float position[3] = {0.0f, 0.0f, 0.0f}, sum[4] = {0.0f, 0.0f, 0.0f, 0.0f}; // [sp + 0x80], [sp + 0x50]
        Slerp left, last;
        bool anyNode = false, lastSlerped = false;
        uint32_t at = list + 4u, count = 0;
        const float rest = ps2_fsub(1.0f, f20);
        do
        {
            if (rangesOverlap(at, 4u, frame, kFrames))
                return journal.undo(m), gaveUpAt(__LINE__);
            const uint32_t association = m.load<uint32_t>(at);
            if (m.load<uint32_t>(association + 0x10) != 0u)
            {
                RegisterOut out;
                bool slerped = false;
                if (!nodeCore(m, journal, out, association, rest, frame, left, slerped) || journal.full)
                    return journal.undo(m), gaveUpAt(__LINE__);
                anyNode = true;
                if (slerped)
                    last = left, lastSlerped = true;
                if ((m.load<uint16_t>(m.load<uint32_t>(m.load<uint32_t>(at) + 0x10) + 4) & 2u) != 0u) // a position
                {
                    for (uint32_t i = 0; i < 3; ++i)
                        position[i] = ps2_fadd(position[i], out.position[i]);
                    f21 = ps2_fadd(f21, m.number(m.load<uint32_t>(m.load<uint32_t>(at) + 0x14) + 0x14));
                }
                float q[4];
                for (uint32_t i = 0; i < 4; ++i)
                    q[i] = std::bit_cast<float>(out.rotation[i]);
                float acc = ps2_fmul(sum[0], q[0]); // mula.s
                const float f2 = ps2_fmul(sum[2], q[2]);
                const float f3 = ps2_fadd(acc, ps2_fmul(sum[1], q[1])); // madd.s
                acc = ps2_fadd(f2, f3);                                  // adda.s
                const float dot = ps2_fadd(acc, ps2_fmul(sum[3], q[3]));
                for (uint32_t i = 0; i < 4; ++i)
                    sum[i] = ps2_fclt(dot, 0.0f) ? ps2_fsub(sum[i], q[i]) : ps2_fadd(sum[i], q[i]);
            }
            const uint32_t pointer = m.load<uint32_t>(at);
            journal.add(m, at);
            m.store<uint32_t>(at, pointer + 0x18u);
            at += 4;
            if (++count > kMost || !m.ok)
                return journal.undo(m), gaveUpAt(__LINE__);
        } while (m.load<uint32_t>(at) != 0u && (++loops, true));
        if ((static_cast<int8_t>(m.load<uint8_t>(blend)) & 2) == 0) // the rotation: normalised and written (flag 2: not at all)
        {
            const float f4 = ps2_fmul(sum[0], sum[0]), f3 = ps2_fmul(sum[1], sum[1]), f2 = ps2_fmul(sum[2], sum[2]);
            const float f3b = ps2_fadd(f4, f3);
            const float f1 = ps2_fadd(ps2_fmul(sum[3], sum[3]), ps2_fadd(f2, f3b));
            if (ps2_fceq(0.0f, f1))
                sum[3] = 1.0f;
            else
            {
                const float scale = ps2_frsqrt(1.0f, f1);
                for (uint32_t i = 0; i < 4; ++i)
                    sum[i] = ps2_fmul(sum[i], scale);
            }
            for (uint32_t i = 0; i < 4; ++i)
            {
                journal.add(m, output + 4u * i);
                m.put(output + 4u * i, sum[i]);
            }
        }
        if ((static_cast<int8_t>(m.load<uint8_t>(blend)) & 4) == 0) // the position
        {
            const float f2 = ps2_fsub(1.0f, f21);
            const float scaled[3] = {ps2_fmul(f21, position[0]), ps2_fmul(f21, position[1]), ps2_fmul(f21, position[2])};
            for (uint32_t i = 0; i < 3; ++i)
            {
                journal.add(m, output + 0x10u + 4u * i);
                m.put(output + 0x10u + 4u * i, scaled[i]);
            }
            for (uint32_t i = 0; i < 3; ++i)
            {
                const float f1 = ps2_fmul(m.number(blend + 4u + 4u * i), f2);
                const float f0 = ps2_fadd(m.number(output + 0x10u + 4u * i), f1);
                m.put(output + 0x10u + 4u * i, f0);
            }
        }
        if (!m.ok || journal.full)
            return journal.undo(m), gaveUpAt(__LINE__);
        leaveNode(ctx, last, lastSlerped);
        if (anyNode)
            SET_GPR_U64(ctx, 2, 0u);
        ctx->pc = GPR_U32(ctx, 31);
        if (turns)
            *turns = loops;
        return true;
    }
}

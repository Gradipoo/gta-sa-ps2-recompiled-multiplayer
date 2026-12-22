// [sa] Game functions that run differently on the host with the same result, for speed (docs/PERFORMANCE.md "Game thread").
//
// 1. Self-calling functions (SA_SELF_CALLS). The recompiler turns a `jal` into the function's own code into a goto, so the inner
//    `jr $ra` leaves the C++ function with the pc inside it. Every caller then returned, one by one, up to the scheduler's loop, which
//    resumed the function and afterwards each of its callers through the function table: RenderWare's frame update (0x3441C0, once per
//    bone) alone did that ~1,400 times a frame. Here the function is resumed where it left until it is back at its caller.
// 2. The matrix product (SA_MTX_NATIVE): the same operations in the same order without the round trip through the context; one test
//    at the end for a result that needs the PS2's own rules, which the game's code then computes.
// 3. A sphere against a list of triangles (SA_COL_NATIVE): most triangles' planes are farther away than the radius. That first test
//    of VU0 program 0x3A0 runs for four triangles at a time and the program itself only for the rest, and for those whose registers
//    can still be seen afterwards. The last triangle and the end are the game's own code. SA_COL_TOUCH: for those within reach the
//    rest of the program too, four at a time; it runs itself only for a triangle that is touched or too close to call.
// 4. The busiest recompiled functions with the guest's registers in host registers (SA_FAST_FUNCS; tools/fast_functions.py writes them,
//    runtime/ps2_fast_functions.h). `fastfuncs on|off` (control channel) changes between them and the first versions while the game
//    runs, to measure both at one spot.
// 5. The frame hierarchy, the visibility tests and the room in a packet (SA_FRAMES_NATIVE, SA_VISIBLE_NATIVE, SA_PACKETS_NATIVE):
//    sa_ee_scene.cpp. An effect's particles (SA_PARTICLES_NATIVE): sa_ee_particles.cpp.
// 6. The animation blend chain (SA_ANIM_NODE_NATIVE, SA_ANIM_BLEND_NATIVE): sa_ee_scene.cpp, sa_ee_anim.h.
// `natives touch|frames|visible|packets|node|blend|all on|off` (control channel) does the same for these.
// SA_EE_VERIFY=1 runs 2, 3 and 5 next to the game's own code and compares the registers a caller can read and the memory, from time to
// time all of it (PS2X_IOP_RPC_ASYNC=0 with it: sa_ee_check.h); 4 too in a build made with SA_FAST_VERIFY_BUILD=1.
#include "game/sa_ee_native.h"

#include "game/sa_addr.h"
#include "game/sa_ee_check.h"
#include "core/guest/hook.h"
#include "game/sa_vu0_native.h"
#include "runtime/ps2_control.h"
#include "util/env.h"

#include "runtime/ps2_fast_functions.h" // the second versions (tools/fast_functions.py)
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace gtasa::eenative
{
    namespace
    {
        namespace ad = gtasa::addr::eenative;
        using Fn = PS2Runtime::RecompiledFunction;

        // ---- 1. self-calling functions ----------------------------------------------------------------------------------
        constexpr size_t kSelfCount = sizeof(ad::kSelfCalling) / sizeof(ad::kSelfCalling[0]);
        Fn g_self[kSelfCount] = {};

        template <size_t I>
        PS2_GUEST_CC void selfCalling(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            constexpr ad::Range f = ad::kSelfCalling[I];
            const uint32_t ra = GPR_U32(ctx, 31), sp = GPR_U32(ctx, 29);
            for (;;)
            {
                g_self[I](rdram, ctx, runtime);
                const uint32_t pc = ctx->pc;
                if (g_checkpointUnwind || pc - f.start >= f.end - f.start || pc == f.start || (pc == ra && GPR_U32(ctx, 29) == sp))
                    return;
                if (runtime->isStopRequested() || runtime->eeCheckpointDue(EeScheduler::kGuestDispatchCycles))
                    return; // the scheduler goes on from the pc
            }
        }

        template <size_t... I>
        constexpr std::array<Fn, sizeof...(I)> selfWrappers(std::index_sequence<I...>)
        {
            return {&selfCalling<I>...};
        }

        bool readable(uint64_t address, uint64_t bytes) { return address + bytes <= g_ps2FastReadLimit; }
        bool writable(uint64_t address, uint64_t bytes) { return address + bytes <= g_ps2FastWriteLimit; }
        // RAM or the scratchpad, where the collision code keeps its stack and its sphere; nullptr: neither
        uint8_t *hostAt(uint8_t *rdram, uint32_t address, uint32_t bytes)
        {
            if (readable(address, bytes) && writable(address, bytes))
                return rdram + address;
            const uint32_t offset = address - PS2_SCRATCHPAD_BASE;
            return offset < PS2_SCRATCHPAD_SIZE && bytes <= PS2_SCRATCHPAD_SIZE - offset ? ps2GetScratchpadHostPtr() + offset : nullptr;
        }

        // ---- 2. the matrix product --------------------------------------------------------------------------------------
        Fn g_matrix = nullptr;
        Check g_matrixCheck{"matrix product"};

        // The largest magnitude of the results and the smallest above zero: outside the normal floats the PS2 has its own rules
        struct NormalTest
        {
            __m128i largest = _mm_setzero_si128(), smallest = _mm_set1_epi32(-1); // smallest: magnitude - 1, so that zero counts as huge
            __m128 operator()(__m128 v)
            {
                const __m128i magnitude = _mm_and_si128(_mm_castps_si128(v), _mm_set1_epi32(0x7FFFFFFF));
                largest = _mm_max_epu32(largest, magnitude);
                smallest = _mm_min_epu32(smallest, _mm_sub_epi32(magnitude, _mm_set1_epi32(1)));
                return v;
            }
            bool passed() const // lanes x, y, z (w is zero throughout)
            {
                const __m128i tooLarge = _mm_cmpgt_epi32(largest, _mm_set1_epi32(0x7F7FFFFF));
                const __m128i tooSmall = _mm_cmpeq_epi32(_mm_min_epu32(smallest, _mm_set1_epi32((1 << 23) - 2)), smallest);
                return _mm_movemask_epi8(_mm_or_si128(tooLarge, tooSmall)) == 0;
            }
        };

        bool multiply(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
        {
            ProductRows rows;
            if (!multiplyRows(rdram, ctx, GPR_U32(ctx, 4), GPR_U32(ctx, 5), GPR_U32(ctx, 6), rows))
                return false;
            leaveProduct(ctx, rows);
            SET_GPR_U64(ctx, 2, GPR_U64(ctx, 4));
            SET_GPR_ZE32(ctx, 4, static_cast<uint32_t>(rows.flagsA));
            SET_GPR_U64(ctx, 3, rows.flags);
            ctx->pc = GPR_U32(ctx, 31);
            return true;
        }

        PS2_GUEST_CC void matrixHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (g_verify)
            {
                const uint32_t out = GPR_U32(ctx, 4);
                if (writable(out, 0x40u))
                    return verify(g_matrixCheck, g_matrix, rdram, ctx, runtime, rdram + out, 0x40u, rdram + out, 0u, &multiply);
            }
            else if (multiply(rdram, ctx, runtime))
                return;
            g_matrix(rdram, ctx, runtime);
        }

        // ---- 3. a sphere against a list of triangles --------------------------------------------------------------------
        Fn g_spheres = nullptr;
        Check g_spheresCheck{"sphere vs triangles", Dead::Vu};
        uint64_t g_triangles = 0, g_programs = 0; // SA_EE_VERIFY=1: triangles seen, VU0 programs run for them

        struct SphereList
        {
            R5900Context *ctx;
            const uint8_t *vertices, *triangles, *planes;
            vu0native::VuRounding rounding{};

            __m128i corner(uint32_t triangle, uint32_t c) const // lh x, y, z and pextlw: the w lane is y's sign
            {
                int16_t v[3];
                cornerAt(triangle, c, v);
                return _mm_setr_epi32(v[0], v[1], v[2], v[1] < 0 ? -1 : 0);
            }
            void cornerAt(uint32_t triangle, uint32_t c, int16_t *v) const
            {
                uint16_t index;
                std::memcpy(&index, triangles + triangle * 8u + c * 2u, 2);
                std::memcpy(v, vertices + index * 6u, 6);
            }
            __m128i plane(uint32_t triangle) const
            {
                int16_t v[4];
                std::memcpy(v, planes + triangle * 8u, 8);
                return _mm_setr_epi32(v[0], v[1], v[2], v[3]);
            }
            void program(uint32_t triangle, const __m128 &sphere)
            {
                ctx->vu0_vf[12] = sphere;
                for (uint32_t c = 0; c < 3u; ++c)
                    ctx->vu0_vf[14 + c] = _mm_castsi128_ps(corner(triangle, c));
                ctx->vu0_vf[17] = _mm_castsi128_ps(plane(triangle));
                rounding.on();
                vu0native::sphereVsTriangle(ctx);
                ++g_programs;
            }
        };

        // False: nothing done, the game's code has to run. True: done, or cut by a checkpoint (the pc is the loop's head).
        bool sphereTriangles(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            constexpr uint32_t kQuads = 0x40u, kMostVertices = 0x10000u * 6u, kMostTriangles = 1024u, kMostHits = 4096u;
            const int64_t first = GPR_S64(ctx, 9), end = GPR_S64(ctx, 10), room = GPR_S64(ctx, 11);
            if (first < 0 || first > 0xFFFF || end > 0xFFFF || end - first < 3 || end - first > kMostTriangles || room <= 0 || room > kMostHits)
                return false;
            const uint32_t start = static_cast<uint32_t>(first), stop = static_cast<uint32_t>(end), sp = GPR_U32(ctx, 29);
            const uint32_t vertices = GPR_U32(ctx, 6), triangles = GPR_U32(ctx, 7);
            uint8_t *const out = hostAt(rdram, GPR_U32(ctx, 4), (static_cast<uint32_t>(room) + 4u) * 4u);
            const uint8_t *const sphereAt = hostAt(rdram, GPR_U32(ctx, 5) & ~0xFu, 16u);
            SphereList list{ctx, rdram + vertices, hostAt(rdram, triangles, stop * 8u), hostAt(rdram, GPR_U32(ctx, 8), stop * 8u)};
            if (!out || !sphereAt || !list.triangles || !list.planes || !readable(vertices, kMostVertices) || !hostAt(rdram, sp - kQuads, kQuads) ||
                !vu0native::collisionOverlayLoaded(*runtime))
                return false;

            float sphere[4];
            std::memcpy(sphere, sphereAt, 16);
            const __m128 sphereQuad = _mm_loadu_ps(sphere);
            uint8_t reaches[kMostTriangles]; // vu0native::kTouch..
            float left[kMostTriangles][4];   // .. of the kTouchMiss: what their programs leave in vf3
            list.rounding.on();
            vu0native::sphereReachesPlanes(sphere, reinterpret_cast<const int16_t(*)[4]>(list.planes + start * 8u), stop - start, reaches);
            g_triangles += stop - start;
            if (g_switches.touch && vu0native::touchable(sphere))
                for (uint32_t at = 0, n = 0, which[4]; at < stop - start; ++at)
                {
                    if (reaches[at])
                        which[n++] = at;
                    if (n < 4u && (at + 1u < stop - start || n == 0u))
                        continue;
                    int16_t corners[3][4][4], planes[4][4];
                    for (uint32_t i = 0; i < n; ++i)
                    {
                        for (uint32_t c = 0; c < 3u; ++c)
                            list.cornerAt(start + which[i], c, corners[c][i]);
                        std::memcpy(planes[i], list.planes + (start + which[i]) * 8u, 8);
                    }
                    uint8_t kind[4];
                    float squares[4][4];
                    const int16_t(*const all[3])[4] = {corners[0], corners[1], corners[2]};
                    vu0native::sphereTouches(sphere, all, planes, n, kind, squares);
                    for (uint32_t i = 0; i < n; ++i)
                    {
                        reaches[which[i]] = kind[i];
                        std::memcpy(left[which[i]], squares[i], 16);
                    }
                    n = 0u;
                }
            // vf3 is the one register a program takes over from the programs before it (outside all three edges: 0428 vf4 = vf3)
            uint32_t settled = start; // vf3 is as the programs of the triangles before this one leave it
            const auto settleVf3 = [&](uint32_t until) {
                uint32_t t = until;
                while (t > settled && reaches[t - 1u - start] == vu0native::kTouchNone)
                    --t;
                if (t > settled) // the last one that got past the plane test: its whole vf3, or it has run
                {
                    if (reaches[t - 1u - start] == vu0native::kTouchMiss)
                        {
                        list.rounding.on();
                        ctx->vu0_vf[3] = vu0native::missedVf3(left[t - 1u - start]);
                    }
                }
                if (until > t) // the others only write w (0428)
                {
                    float w[4];
                    _mm_storeu_ps(w, ctx->vu0_vf[3]);
                    w[3] = 0.1f;
                    ctx->vu0_vf[3] = _mm_loadu_ps(w);
                }
                settled = until;
            };

            // the loop's head, `next` the triangle it loads: the one before has run, its hit is looked at after the load
            uint32_t next = start + 1u, hits = 0u; // hits: words written
            bool cut = false;
            EeFastClock &clock = runtime->eeScheduler().fastClock();
            for (;; ++next)
            {
                if (!clock.tryAdvance(32u)) // = runtime->eeCheckpointDue(), with the rounding changed back only where the scheduler runs
                {
                    list.rounding.off();
                    cut = runtime->eeCheckpointDueSlow(32u);
                }
                if (cut || next + 1u == stop)
                    break;
                const uint32_t last = next - 1u;
                if (reaches[last - start] == vu0native::kTouchNone || reaches[last - start] == vu0native::kTouchMiss)
                    continue;
                if (reaches[last - start] == vu0native::kTouchOutsideAll)
                    settleVf3(last);
                list.program(last, sphereQuad);
                settled = next;
                if (ctx->vi[1] == 0u)
                    continue;
                if (hits + 4u >= static_cast<uint32_t>(room))
                    break; // no room after this one: the game's code writes it and ends
                uint16_t corners[3];
                std::memcpy(corners, list.triangles + last * 8u, 6);
                const uint32_t hit[4] = {corners[0], corners[1], corners[2], last};
                std::memcpy(out + hits * 4u, hit, 16);
                hits += 4u;
            }

            // the registers as the game's code has them at the loop's head, but for those nobody reads again: t0 .. t4 and t9, and VU0's own
            // ones (docs/PERFORMANCE.md "What a native version leaves behind")
            const uint8_t lastKind = reaches[next - 1u - start];
            if (settled != next && (lastKind == vu0native::kTouchNone || lastKind == vu0native::kTouchMiss))
            {
                settleVf3(next);
                ctx->vi[1] = 0u;
            }
            else if (settled != next) // the checkpoint or the list's end came before its program
            {
                settleVf3(next - 1u);
                list.program(next - 1u, sphereQuad);
            }
            list.rounding.off();
            ctx->vu0_tpc = 0x3A0;
            SET_GPR_U64(ctx, 24, GPR_U64(ctx, 8));                        // t8 = the planes
            SET_GPR_U64(ctx, 14, GPR_U64(ctx, 11));                       // t6 = the room
            SET_GPR_U64(ctx, 15, GPR_U64(ctx, 10));                       // t7 = the end
            SET_GPR_S32(ctx, 13, static_cast<int32_t>(triangles + (next - 1u) * 8u)); // t5
            SET_GPR_S32(ctx, 29, static_cast<int32_t>(sp - kQuads));
            SET_GPR_VEC(ctx, 3, list.plane(start));                       // v1: its upper half stays from the first plane
            SET_GPR_S32(ctx, 3, static_cast<int32_t>(sp - kQuads));
            SET_GPR_U64(ctx, 2, static_cast<uint64_t>(hits));
            SET_GPR_S32(ctx, 7, static_cast<int32_t>(next));
            ctx->pc = ad::kSphereTrianglesLoop;
            if (!cut)
                g_spheres(rdram, ctx, runtime);
            return true;
        }

        PS2_GUEST_CC void spheresHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (g_verify)
            {
                const uint32_t room = GPR_U32(ctx, 11), bytes = (room + 4u) * 4u;
                uint8_t *const out = room < 4096u ? hostAt(rdram, GPR_U32(ctx, 4), bytes) : nullptr;
                uint8_t *const stack = hostAt(rdram, GPR_U32(ctx, 29) - 0x40u, 0x40u);
                if (out && stack)
                {
                    static uint64_t calls = 0;
                    if (++calls % 100000u == 0u)
                        std::fprintf(stderr, "[sa-eeverify] sphere vs triangles: %llu calls, %llu short lists left to the game; %llu triangles, %llu programs run for them\n",
                                     static_cast<unsigned long long>(calls), static_cast<unsigned long long>(calls - 1u - g_spheresCheck.runs),
                                     static_cast<unsigned long long>(g_triangles), static_cast<unsigned long long>(g_programs));
                    return verify(g_spheresCheck, g_spheres, rdram, ctx, runtime, out, bytes, stack, 0x40u, &sphereTriangles);
                }
            }
            else if (g_time)
            {
                const Turn turn(g_spheresCheck, runtime);
                g_switches.touch = turn.ours;
                if (!sphereTriangles(rdram, ctx, runtime))
                    g_spheres(rdram, ctx, runtime);
                return;
            }
            else if (sphereTriangles(rdram, ctx, runtime))
                return;
            g_spheres(rdram, ctx, runtime);
        }
    }

    bool g_verify = false;
    Switches g_switches;
    bool g_time = false;
    static std::vector<const Check *> g_checks; // those that ran under SA_EE_VERIFY=1, for `natives check`

    namespace
    {
        std::vector<Check *> g_timed;

        uint32_t dice() // xorshift: calls come in patterns, a fixed turn would always meet the same ones
        {
            static uint32_t state = 0x2545F491u;
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return state >> 8;
        }
        bool coin() { return (dice() & 0x100u) != 0u; }
    }

    Turn::Turn(Check &check, PS2Runtime *runtime) : ours(coin()), m_defer(&runtime->eeScheduler()), m_check(check), m_began(ps2x::hostNow()) {}

    Turn::~Turn()
    {
        const uint64_t ns = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(ps2x::hostNow() - m_began).count());
        if (ns > 2'000'000u)
            return; // another program had the processor
        if (m_check.times[0].calls + m_check.times[1].calls == 0u)
            g_timed.push_back(&m_check);
        ++m_check.times[ours].calls;
        m_check.times[ours].ns += ns;
    }

    void Check::note(R5900Context &ours, const R5900Context &game, bool memoryDiffers, uint32_t address, uint32_t where)
    {
        if (runs++ == 0u)
            g_checks.push_back(this);
        ours.in_delay_slot = game.in_delay_slot; // the recompiled code's own notes
        ours.branch_pc = game.branch_pc;
        if (dead != Dead::Nothing)
        {
            for (int i = 0; i < 32; ++i)
                if (i != 3 && (i < 9 || i > 12 || dead == Dead::Vu)) // the product stores the old w of vf9 .. vf12
                    ours.vu0_vf[i] = game.vu0_vf[i];
            for (int i = 0; i < 16; ++i)
                if (i != 1 || dead != Dead::Vu)
                    ours.vi[i] = game.vi[i];
            ours.vu0_acc = game.vu0_acc;
            ours.vu0_q = game.vu0_q;
            ours.vu0_i = game.vu0_i;
            ours.vu0_clip_flags = game.vu0_clip_flags;
            ours.vu0_clip_flags2 = game.vu0_clip_flags2;
        }
        if (dead == Dead::Call || dead == Dead::CallVoid)
        {
            for (int i : {1, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25})
                ours.r[i] = game.r[i];
            if (dead == Dead::CallVoid || std::memcmp(&ours.r[2], &game.r[2], 8) == 0) // the result has 64 bits
                ours.r[2] = game.r[2];
            for (int i = 0; i < 20; ++i)
                ours.f[i] = game.f[i];
            ours.f_acc = game.f_acc;
            ours.fcr31 = game.fcr31;
            ours.hi = game.hi, ours.lo = game.lo, ours.hi1 = game.hi1, ours.lo1 = game.lo1;
        }
        const bool registers = std::memcmp(&ours, &game, sizeof(ours)) != 0;
        if ((registers || memoryDiffers) && (++differed <= 20u || (where && ++wholeShown <= 5u)))
        {
            size_t at = 0;
            const auto *a = reinterpret_cast<const uint8_t *>(&ours), *b = reinterpret_cast<const uint8_t *>(&game);
            while (at < sizeof(ours) && a[at] == b[at])
                ++at;
            std::fprintf(stderr, "[sa-eeverify] %s run %llu (0x%x) differs: %s, first context byte %zu of %zu, memory 0x%x\n", name,
                         static_cast<unsigned long long>(runs), address, memoryDiffers ? "memory" : "registers", at, sizeof(ours), where);
            if (registers)
            {
                uint32_t x[4], y[4];
                std::memcpy(x, a + (at & ~size_t(15)), 16);
                std::memcpy(y, b + (at & ~size_t(15)), 16);
                std::fprintf(stderr, "[sa-eeverify]   ours %08x %08x %08x %08x, the game's %08x %08x %08x %08x (differs)\n", x[0], x[1], x[2], x[3], y[0], y[1], y[2], y[3]);
            }
        }
        if (runs % 100000u == 0u || (dead == Dead::Call && runs % 200u == 0u && runs == whole)) // the frames: all memory each time
            std::fprintf(stderr, "[sa-eeverify] %s: %llu runs (%llu with all memory), %llu differed\n", name, static_cast<unsigned long long>(runs),
                         static_cast<unsigned long long>(whole), static_cast<unsigned long long>(differed));
    }

    namespace
    {
        bool g_checking = false; // a check is running: what either version calls is the game's own code
        struct Checking
        {
            Checking() { g_checking = true; }
            ~Checking() { g_checking = false; }
            Checking(const Checking &) = delete;
            Checking &operator=(const Checking &) = delete;
        };
    }

    void verify(Check &check, Fn game, uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint8_t *out, uint32_t bytes, uint8_t *out2, uint32_t bytes2, Ours ours)
    {
        if (g_checking)
            return game(rdram, ctx, runtime);
        const Checking checking;
        constexpr uint32_t kMax = 0x40000u; // a packet list between two tags is the longest
        static uint8_t before[2][kMax], mine[2][kMax];
        static R5900Context start, result;
        bytes = bytes < kMax ? bytes : kMax;
        bytes2 = bytes2 < kMax ? bytes2 : kMax;
        const core::hook::CheckpointDefer defer(&runtime->eeScheduler()); // both run to their end
        const uint32_t entry = ctx->pc;
        start = *ctx;
        std::memcpy(before[0], out, bytes);
        std::memcpy(before[1], out2, bytes2);
        if (!ours(rdram, ctx, runtime))
        {
            game(rdram, ctx, runtime);
            return;
        }
        result = *ctx;
        std::memcpy(mine[0], out, bytes);
        std::memcpy(mine[1], out2, bytes2);
        *ctx = start;
        std::memcpy(out, before[0], bytes);
        std::memcpy(out2, before[1], bytes2);
        game(rdram, ctx, runtime);
        check.note(result, *ctx, std::memcmp(mine[0], out, bytes) != 0 || std::memcmp(mine[1], out2, bytes2) != 0, entry);
    }

    bool verifyWhole(Check &check, Fn game, uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, Ours ours)
    {
        const auto now = [] { return std::chrono::duration<double, std::nano>(ps2x::hostNow().time_since_epoch()).count(); };
        const double began = now();
        // not the first call that is due: that one would always have the same place in the pattern of the calls
        if (g_checking || began < check.wholeUntil || (check.pause > 1.0 && (dice() & 63u) != 0u))
            return false;
        const Checking checking;
        // SA_EE_VERIFY_MB=64 with SA_RAM_MB=64: only the part the game's heap is in, four times as many checks in the same time
        static const size_t kBytes = std::min<size_t>(PS2_RAM_SIZE, static_cast<size_t>(std::max(32, sa_env::intOr("SA_EE_VERIFY_MB", 4096))) << 20);
        static std::vector<uint8_t> before(kBytes), mine(kBytes);
        static uint8_t padBefore[PS2_SCRATCHPAD_SIZE], padMine[PS2_SCRATCHPAD_SIZE];
        static R5900Context start, result;
        const core::hook::CheckpointDefer defer(&runtime->eeScheduler());
        start = *ctx;
        std::memcpy(before.data(), rdram, kBytes);
        std::memcpy(padBefore, g_ps2ScratchpadHost, sizeof(padBefore));
        if (!ours(rdram, ctx, runtime))
        {
            game(rdram, ctx, runtime);
            return true;
        }
        result = *ctx;
        std::memcpy(mine.data(), rdram, kBytes);
        std::memcpy(padMine, g_ps2ScratchpadHost, sizeof(padMine));
        *ctx = start;
        std::memcpy(rdram, before.data(), kBytes);
        std::memcpy(g_ps2ScratchpadHost, padBefore, sizeof(padBefore));
        game(rdram, ctx, runtime);
        // the first byte that differs, the stack below $sp aside
        constexpr uint32_t kStack = 0x2000u, kNone = ~0u;
        const R5900Context *const before0 = &start;
        const uint32_t sp = GPR_U32(before0, 29);
        const auto differs = [sp](const uint8_t *a, const uint8_t *b, uint32_t base, uint32_t bytes) {
            for (uint32_t at = 0; at < bytes; at += 4096u)
            {
                const uint32_t n = bytes - at < 4096u ? bytes - at : 4096u;
                if (std::memcmp(a + at, b + at, n) == 0)
                    continue;
                for (uint32_t i = at; i < at + n; ++i)
                    if (a[i] != b[i] && sp - (base + i) - 1u >= kStack)
                        return base + i;
            }
            return kNone;
        };
        uint32_t where = differs(mine.data(), rdram, 0u, static_cast<uint32_t>(kBytes));
        if (where == kNone)
            where = differs(padMine, g_ps2ScratchpadHost, PS2_SCRATCHPAD_BASE, PS2_SCRATCHPAD_SIZE);
        ++check.whole;
        check.note(result, *ctx, where != kNone, start.pc, where == kNone ? 0u : where);
        const double end = now();
        check.wholeUntil = end + check.pause * (end - began);
        return true;
    }

    bool multiplyRows(uint8_t *rdram, const R5900Context *ctx, uint32_t out, uint32_t a, uint32_t b, ProductRows &rows)
    {
        if (((out | a | b) & 0xFu) != 0u || !readable(a, 0x40u) || !readable(b, 0x40u) || !writable(out, 0x40u))
            return false;
        const __m128 xyz = _mm_castsi128_ps(_mm_set_epi32(0, -1, -1, -1));
        __m128 cleanB[4], product[4];
        for (int i = 0; i < 4; ++i)
        {
            rows.a[i] = _mm_loadu_ps(reinterpret_cast<const float *>(rdram + a + 16u * i));
            rows.b[i] = _mm_loadu_ps(reinterpret_cast<const float *>(rdram + b + 16u * i));
            cleanB[i] = _mm_and_ps(rows.b[i], xyz); // the w lanes hold flags, not numbers
        }
        NormalTest test;
        __m128 acc = _mm_setzero_ps();
        for (int i = 0; i < 4; ++i)
        {
            const __m128 row = rows.a[i];
            acc = test(_mm_mul_ps(cleanB[0], _mm_shuffle_ps(row, row, _MM_SHUFFLE(0, 0, 0, 0))));
            acc = test(_mm_add_ps(acc, test(_mm_mul_ps(cleanB[1], _mm_shuffle_ps(row, row, _MM_SHUFFLE(1, 1, 1, 1))))));
            const __m128 z = test(_mm_add_ps(acc, test(_mm_mul_ps(cleanB[2], _mm_shuffle_ps(row, row, _MM_SHUFFLE(2, 2, 2, 2))))));
            product[i] = z;
            if (i == 3)
            {
                acc = z;
                const __m128 vf0 = ctx->vu0_vf[0];
                product[3] = test(_mm_add_ps(acc, test(_mm_mul_ps(cleanB[3], _mm_shuffle_ps(vf0, vf0, _MM_SHUFFLE(3, 3, 3, 3))))));
            }
        }
        if (!test.passed())
            return false;
        uint32_t flagsA, flagsB;
        std::memcpy(&flagsA, rdram + a + 12u, 4);
        std::memcpy(&flagsB, rdram + b + 12u, 4);
        rows.flagsA = flagsA;
        rows.flags = flagsA & flagsB;
        rows.acc = acc;
        for (int i = 0; i < 4; ++i)
        {
            rows.product[i] = _mm_or_ps(_mm_and_ps(xyz, product[i]), _mm_andnot_ps(xyz, ctx->vu0_vf[9 + i])); // .xyz
            _mm_storeu_ps(reinterpret_cast<float *>(rdram + out + 16u * i), rows.product[i]);
        }
        const uint32_t flags = static_cast<uint32_t>(rows.flags);
        std::memcpy(rdram + out + 12u, &flags, 4);
        return true;
    }

    void leaveProduct(R5900Context *ctx, const ProductRows &rows)
    {
        const __m128 xyz = _mm_castsi128_ps(_mm_set_epi32(0, -1, -1, -1));
        for (int i = 0; i < 4; ++i)
        {
            ctx->vu0_vf[1 + i] = rows.a[i];
            ctx->vu0_vf[5 + i] = rows.b[i];
            ctx->vu0_vf[9 + i] = rows.product[i];
        }
        ctx->vu0_acc = _mm_or_ps(_mm_and_ps(xyz, rows.acc), _mm_andnot_ps(xyz, ctx->vu0_acc));
    }

    void install(PS2Runtime &runtime)
    {
        g_verify = sa_env::is1("SA_EE_VERIFY");
        g_switches.touch = sa_env::defaultOn("SA_COL_TOUCH");
        if (sa_env::defaultOn("SA_FAST_FUNCS"))
        {
            const size_t n = ps2InstallFastFunctions(runtime, g_verify, [](uint32_t address) {
                static const std::string left = [] {
                    const char *v = sa_env::nonEmpty("SA_FAST_SKIP");
                    std::string s = v ? v : "";
                    for (char &c : s)
                        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    return "," + s + ",";
                }();
                char name[16];
                std::snprintf(name, sizeof name, ",0x%x,", address);
                return left.find(name) != std::string::npos;
            });
            if (n && !g_verify)
                ps2control::addCommand("fastfuncs", [](const std::string &args, ps2control::Reply reply) {
                    const bool on = args.find("on") != std::string::npos, off = args.find("off") != std::string::npos;
                    if (on == off)
                        return reply("error usage: fastfuncs on|off");
                    reply("ok changed=" + std::to_string(ps2SwitchFastFunctions(on)));
                });
            std::fprintf(stderr, "[sa-fast] %zu functions with their registers in host registers%s (SA_FAST_FUNCS=0: off)\n", n, g_verify ? ", each checked against its first version" : "");
        }
        if (sa_env::defaultOn("SA_SELF_CALLS"))
        {
            constexpr auto wrappers = selfWrappers(std::make_index_sequence<kSelfCount>{});
            for (size_t i = 0; i < kSelfCount; ++i)
                if (runtime.lookupFunction(ad::kSelfCalling[i].start) == ps2OriginalFunction(ad::kSelfCalling[i].start)) // not under another hook
                    core::hook::replace(runtime, ad::kSelfCalling[i].start, wrappers[i], g_self[i], "self-calls");
        }
        if (sa_env::defaultOn("SA_MTX_NATIVE"))
            core::hook::replace(runtime, ad::kFnMatrixMultiply, &matrixHook, g_matrix, "matrix");
        if (sa_env::defaultOn("SA_COL_NATIVE"))
            core::hook::replace(runtime, ad::kFnSphereTriangles, &spheresHook, g_spheres, "collision");
        installScene(runtime);
        ps2control::addCommand("natives", [](const std::string &args, ps2control::Reply reply) { // natives touch|frames|visible|packets|particles|all|time on|off
            const auto has = [&args](const char *word) { return args.find(word) != std::string::npos; };
            const bool on = has(" on"), off = has(" off");
            if (args == "check") // tools/ee_verify_check.py
            {
                std::string text = g_verify ? "ok" : "error SA_EE_VERIFY=1 is not set";
                for (const Check *check : g_checks)
                    text += std::string(" | ") + check->name + ": " + std::to_string(check->runs) + " runs, " + std::to_string(check->whole) + " whole, " + std::to_string(check->differed) + " differed";
                return reply(text + " ||" + sceneStatus());
            }
            if (args == "status") // whether each piece is installed and how often it was called: a piece that never runs says why
                return reply("ok" + sceneStatus());
            if (has("time") && on != off)
            {
                g_time = on;
                if (!on)
                    g_switches.touch = true; // the turns used it
                for (Check *check : g_timed)
                    check->times[0] = check->times[1] = {};
                if (on)
                    g_timed.clear();
                return reply("ok");
            }
            if (on == off)
            {
                std::string text = "ok";
                for (const Check *check : g_timed)
                {
                    char line[160];
                    const auto mean = [check](int i) { return check->times[i].calls ? static_cast<double>(check->times[i].ns) / static_cast<double>(check->times[i].calls) : 0.0; };
                    std::snprintf(line, sizeof(line), " | %s: %llu calls, native %.0f ns, the game's %.0f ns", check->name,
                                  static_cast<unsigned long long>(check->times[0].calls + check->times[1].calls), mean(1), mean(0));
                    text += line;
                }
                return reply(text);
            }
            if (on && (has("node") || has("blend")))
            {
                const std::string missing = sceneNeedsStart(has("node"), has("blend"));
                if (!missing.empty())
                    return reply("error" + missing);
            }
            if (has("touch") || has("all"))
                g_switches.touch = on;
            if (has("frames") || has("all"))
                g_switches.frames = on;
            if (has("visible") || has("all"))
                g_switches.visible = on;
            if (has("packets") || has("all"))
                g_switches.packets = on;
            if (has("particles") || has("all"))
                g_switches.particles = on;
            if (has("node") || has("all"))
                g_switches.node = on && sceneNeedsStart(true, false).empty();
            if (has("blend") || has("all"))
                g_switches.blend = on && sceneNeedsStart(false, true).empty();
            reply(std::string("ok touch=") + (g_switches.touch ? "1" : "0") + " frames=" + (g_switches.frames ? "1" : "0") + " visible=" + (g_switches.visible ? "1" : "0") +
                  " packets=" + (g_switches.packets ? "1" : "0") + " particles=" + (g_switches.particles ? "1" : "0") + " node=" + (g_switches.node ? "1" : "0") +
                  " blend=" + (g_switches.blend ? "1" : "0"));
        });
    }
}

// [sa] What the game works out about the scene every frame before it draws, native (docs/PERFORMANCE.md "Game thread"):
// - SA_FRAMES_NATIVE: RenderWare's frame hierarchy (every bone's and part's matrix from its parent's) in one walk instead of a guest call per
//   bone and per product;
// - SA_VISIBLE_NATIVE: is an entity's sphere in view (0x231500), is it behind an occluder (0x3B4640; one that may be goes to the game's own
//   code, which looks closer), and the two ways a point gets from an entity's space into the world (0x110310, 0x25F980).
// - SA_PACKETS_NATIVE: room for the next packet of the list the game draws with (0x34E878). The half of the scratchpad that is full is
//   copied out here instead of through five registers of the DMA controller.
// - SA_ANIM_NODE_NATIVE=1, SA_ANIM_BLEND_NATIVE=1 (default OFF): one association's node of an animation blend (0x105BA0 with the slerp 0x107650 and the sine
//   0x53B178 in it), and the blend's loop over its nodes (0x103080): sa_ee_anim.h. (The quaternion to matrix 0x10E8D0 is in the header and its test
//   but not hooked: 0.99x of the game's own version, not faster.)
// The numbers are computed with the same operations in the same order by the same helpers as the recompiled code's (ps2_fadd ..), so they
// are the same bit for bit. SA_EE_VERIFY=1 runs both and compares them (sa_ee_check.h), `natives frames|visible|packets on|off` switches.
#include "game/sa_addr.h"
#include "game/sa_ee_anim.h"
#include "game/sa_ee_check.h"
#include "game/sa_wideids.h"
#include "util/env.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace gtasa::eenative
{
    namespace
    {
        namespace ad = gtasa::addr::eenative;
        using namespace gtasa::addr; // kFnFrameSyncDirty, kFrameModelling ..
        using Fn = PS2Runtime::RecompiledFunction;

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
                const bool done = sa_hook::callGuest(runtime->lookupFunction(function), function, back, rdram, ctx, runtime) ||
                                  sa_hook::finishGuestCall(back, rdram, ctx, runtime);
                ctx->r[31] = ra;
                return done;
            }
        };

        struct Point
        {
            float x, y, z;
        };

        // 0x110310's and the view tests' VU0 steps: p.x * row 0 + p.y * row 1 + p.z * row 2 + row 3, x y z
        Point transform(const Guest &g, uint32_t matrix, const Point &p)
        {
            const __m128 xyz = _mm_castsi128_ps(_mm_set_epi32(0, -1, -1, -1));
            const __m128 row1 = g.quad(matrix + 0x10u);
            const auto clean = [xyz](__m128 row) { return _mm_and_ps(row, xyz); }; // w holds flags, and no result of it is used
            __m128 acc = PS2_VMUL(clean(g.quad(matrix)), _mm_set1_ps(p.x));
            acc = PS2_VADD(acc, PS2_VMUL(clean(row1), _mm_set1_ps(p.y)));
            acc = PS2_VADD(acc, PS2_VMUL(clean(g.quad(matrix + 0x20u)), _mm_set1_ps(p.z)));
            const __m128 vf0 = g.ctx->vu0_vf[0];
            acc = PS2_VADD(acc, PS2_VMUL(clean(g.quad(matrix + 0x30u)), _mm_shuffle_ps(vf0, vf0, _MM_SHUFFLE(3, 3, 3, 3))));
            g.ctx->vu0_vf[3] = row1; // the one VU0 register a later program may find (sa_ee_native.cpp, settleVf3)
            alignas(16) float out[4];
            _mm_store_ps(out, acc);
            return {out[0], out[1], out[2]};
        }

        // ---- the sine and cosine of a heading: the game's own functions, asked once per number ----------------------------------------
        struct Heading
        {
            uint32_t bits = 0u;
            bool known = false;
            float sine = 0.0f, cosine = 0.0f;
        };
        Heading g_headings[4096];

        const Heading *sineCosine(const Guest &g, uint32_t bits)
        {
            Heading &h = g_headings[(bits * 0x9E3779B1u) >> 20];
            if (h.known && h.bits == bits)
                return &h;
            const sa_hook::CheckpointDefer defer(&g.runtime->eeScheduler());
            const R5900Context before = *g.ctx;
            g.ctx->f[12] = std::bit_cast<float>(bits);
            bool done = g.call(ad::kFnCos);
            const float cosine = g.ctx->f[0];
            g.ctx->f[12] = std::bit_cast<float>(bits);
            done = done && g.call(ad::kFnSin);
            const float sine = g.ctx->f[0];
            *g.ctx = before;
            if (!done)
                return nullptr;
            h = {bits, true, sine, cosine};
            return &h;
        }

        // 0x25F980: a point of an entity that has only a place and a heading
        Point pointAtPlace(const Guest &g, const Heading &h, uint32_t at, const Point &p)
        {
            const float x = ps2_fadd(g.number(at), ps2_fsub(ps2_fmul(h.cosine, p.x), ps2_fmul(h.sine, p.y)));
            const float y = ps2_fadd(g.number(at + 4u), ps2_fadd(ps2_fmul(h.sine, p.x), ps2_fmul(h.cosine, p.y)));
            return {x, y, ps2_fadd(p.z, g.number(at + 8u))};
        }

        // The middle of an entity's collision sphere in the world, and its radius
        bool sphereOf(const Guest &g, uint32_t entity, Point &centre, float &radius)
        {
            const uint32_t model = static_cast<uint32_t>(static_cast<int32_t>(g.read<int16_t>(entity + kEntModelIndex)));
            const uint32_t col = g.word(g.word(wideids::kModelInfoPtrs + model * 4u) + ad::kModelCol);
            const Point local{g.number(col + ad::kColCentre), g.number(col + ad::kColCentre + 4u), g.number(col + ad::kColCentre + 8u)};
            if (const uint32_t matrix = g.word(entity + ad::kEntMatrix))
                centre = transform(g, matrix, local);
            else
            {
                const Heading *h = sineCosine(g, g.word(entity + ad::kEntPlace + 0xCu));
                if (!h)
                    return false;
                centre = pointAtPlace(g, *h, entity + ad::kEntPlace, local);
            }
            radius = g.number(col + ad::kColRadius);
            return true;
        }

        // ---- 0x110310, 0x25F980 -----------------------------------------------------------------------------------------------------
        bool transformPoint(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const Guest g{rdram, ctx, runtime};
            const uint32_t out = GPR_U32(ctx, 4), from = GPR_U32(ctx, 6);
            const Point p = transform(g, GPR_U32(ctx, 5), {g.number(from), g.number(from + 4u), g.number(from + 8u)});
            g.write(out, std::bit_cast<uint32_t>(p.x));
            g.write(out + 4u, std::bit_cast<uint32_t>(p.y));
            g.write(out + 8u, std::bit_cast<uint32_t>(p.z));
            g.leave();
            return true;
        }

        bool placePoint(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const Guest g{rdram, ctx, runtime};
            const uint32_t out = GPR_U32(ctx, 4), at = GPR_U32(ctx, 5), from = GPR_U32(ctx, 6);
            if (out - at + 0xCu < 0x1Cu || out - from + 0xCu < 0x18u)
                return false; // it reads again after its first store
            const Heading *h = sineCosine(g, g.word(at + 0xCu));
            if (!h)
                return false;
            const Point p = pointAtPlace(g, *h, at, {g.number(from), g.number(from + 4u), g.number(from + 8u)});
            g.write(out, std::bit_cast<uint32_t>(p.x));
            g.write(out + 4u, std::bit_cast<uint32_t>(p.y));
            g.write(out + 8u, std::bit_cast<uint32_t>(p.z));
            g.leave();
            return true;
        }

        // ---- 0x231500: in view? -------------------------------------------------------------------------------------------------------
        bool sphereInView(const Guest &g, uint32_t matrix, const Point &centre, float radius)
        {
            const Point p = transform(g, matrix, centre);
            if (ps2_fclt(ps2_fadd(p.y, radius), g.number(g.gp(ad::kViewNear))) || !ps2_fcle(ps2_fsub(p.y, radius), g.number(g.gp(ad::kViewFar))))
                return false;
            const auto inside = [&](int edge, float a, float b) {
                return ps2_fcle(ps2_fadd(ps2_fmul(a, g.ram(ad::kViewEdges[edge][0])), ps2_fmul(b, g.ram(ad::kViewEdges[edge][1]))), radius);
            };
            return inside(0, p.x, p.y) && inside(1, p.x, p.y) && inside(2, p.y, p.z) && inside(3, p.y, p.z);
        }

        bool entityInView(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const Guest g{rdram, ctx, runtime};
            Point centre;
            float radius;
            if (!sphereOf(g, GPR_U32(ctx, 4), centre, radius))
                return false;
            const bool in = sphereInView(g, ad::kViewMatrix, centre, radius) ||
                            (Ps2FastRead8(rdram, ad::kMirrorOn) != 0u && sphereInView(g, ad::kMirrorMatrix, centre, radius));
            SET_GPR_U64(ctx, 2, in ? 1u : 0u);
            g.leave();
            return true;
        }

        // ---- 0x3B4640: behind an occluder? --------------------------------------------------------------------------------------------
        bool entityHidden(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const Guest g{rdram, ctx, runtime};
            const auto answer = [&](uint32_t result, uint32_t turns) {
                SET_GPR_U64(ctx, 2, result);
                g.leave(turns);
                return true;
            };
            const uint32_t entity = GPR_U32(ctx, 4);
            const uint32_t count = g.gp(ad::kOccluderCount);
            Point centre;
            float radius;
            if (!sphereOf(g, entity, centre, radius))
                return false;
            const int32_t occluders = static_cast<int32_t>(g.word(count));
            if (occluders == 0)
                return answer(0u, 0u);
            const Point seen = transform(g, ad::kOccMatrix, centre);
            if (ps2_fcle(seen.z, 1.0f))
                return answer(0u, 0u);
            const float inverse = ps2_fdiv(1.0f, seen.z);
            const float down = ps2_fmul(448.0f, inverse), across = ps2_fmul(640.0f, inverse);
            const float y = ps2_fmul(seen.y, down), x = ps2_fmul(seen.x, across);
            const float scale = ps2_fdiv(70.0f, g.number(g.gp(0u - ad::kOccScale)));
            const float reach = ps2_fmul(0.9f, ps2_fmul(std::max(ps2_fmul(across, scale), ps2_fmul(down, scale)), radius));
            if (!(reach >= 0.0f))
                return false;
            const float front = ps2_fsub(seen.z, radius);
            uint32_t turns = 0u;
            for (int32_t i = 0; i < occluders; ++i, ++turns)
            {
                const uint32_t o = ad::kOccluders + static_cast<uint32_t>(i) * ad::kOccluderSize;
                if (ps2_fcle(front, static_cast<float>(g.read<int16_t>(o + ad::kOccDepth))))
                    continue;
                const int32_t edges = g.read<int8_t>(o + ad::kOccEdges);
                // how far the sphere's middle is inside each edge of the outline: by its size, or at all
                bool whole = true, middle = true;
                for (int32_t k = 0; k < edges && middle; ++k, ++turns)
                {
                    const uint32_t e = o + static_cast<uint32_t>(k) * ad::kOccEdgeSize;
                    const float inside = ps2_fsub(ps2_fmul(g.number(e + 0xCu), ps2_fsub(x, g.number(e))), ps2_fmul(g.number(e + 8u), ps2_fsub(y, g.number(e + 4u))));
                    whole = whole && !ps2_fclt(inside, reach);
                    middle = !ps2_fclt(inside, 0.0f);
                }
                if (whole && middle)
                {
                    const int32_t planes = g.read<int8_t>(o + ad::kOccPlanes);
                    const uint32_t cameraMatrix = Ps2FastRead32(rdram, ad::kCameraMatrixPtr);
                    const uint32_t camera = cameraMatrix ? cameraMatrix + 0x30u : ad::kCameraPlace;
                    for (int32_t k = 0; k < planes && whole; ++k, ++turns)
                    {
                        const uint32_t n = o + ad::kOccNormals + static_cast<uint32_t>(k) * 12u;
                        const float nx = g.number(n), ny = g.number(n + 4u), nz = g.number(n + 8u), d = g.number(o + ad::kOccDistances + static_cast<uint32_t>(k) * 4u);
                        const auto side = [&](float px, float py, float pz) {
                            return ps2_fsub(ps2_fadd(ps2_fadd(ps2_fmul(nx, px), ps2_fmul(ny, py)), ps2_fmul(nz, pz)), d);
                        };
                        const float ours = side(centre.x, centre.y, centre.z);
                        const float theirs = side(g.number(camera), g.number(camera + 4u), g.number(camera + 8u));
                        whole = ps2_fclt(ps2_fmul(ours, theirs), 0.0f) && !ps2_fclt(std::fabs(ours), radius); // on the other side, and all of it
                    }
                    if (whole)
                        return answer(1u, turns);
                }
                if (middle)
                    return false; // its middle is hidden: the game looks at the model's corners
            }
            return answer(0u, turns);
        }

        // ---- 0x344090: the frame hierarchy --------------------------------------------------------------------------------------------
        // The walk of 0x343EB0, 0x3441C0 (below a frame whose matrix changed) and 0x344288 (below one whose objects only need telling)
        struct FrameSync
        {
            Guest g;
            ProductRows rows{};
            bool rowsLeft = false, stopped = false;
            uint32_t turns = 0u;

            void leaveRows()
            {
                if (rowsLeft)
                    leaveProduct(g.ctx, rows);
                rowsLeft = false;
            }
            void call(uint32_t function)
            {
                leaveRows();
                stopped = !g.call(function) || stopped;
            }
            void objects(uint32_t frame)
            {
                const uint32_t head = frame + ad::kFrameObjects;
                for (uint32_t link = g.word(head); link != head && !stopped; link = g.word(link), ++turns)
                {
                    const uint32_t object = link - 8u;
                    SET_GPR_S32(g.ctx, 4, static_cast<int32_t>(object));
                    call(g.word(object + ad::kObjectSync));
                }
            }
            void product(uint32_t frame)
            {
                const uint32_t out = frame + kFrameLtm, own = frame + kFrameModelling, parent = g.word(frame + ad::kFrameParent) + kFrameLtm;
                if (multiplyRows(g.rdram, g.ctx, out, own, parent, rows))
                {
                    rowsLeft = true;
                    return;
                }
                SET_GPR_S32(g.ctx, 4, static_cast<int32_t>(out));
                SET_GPR_S32(g.ctx, 5, static_cast<int32_t>(own));
                SET_GPR_S32(g.ctx, 6, static_cast<int32_t>(parent));
                call(ad::kFnMatrixMultiply);
            }
            void moved(uint32_t frame, uint32_t above)
            {
                for (; frame && !stopped; frame = g.word(frame + kFrameNext), ++turns)
                {
                    const uint32_t flags = above | g.read<uint8_t>(frame + ad::kFrameFlags);
                    if (flags & 4u)
                        product(frame);
                    objects(frame);
                    const uint8_t now = g.read<uint8_t>(frame + ad::kFrameFlags);
                    const uint32_t child = g.word(frame + kFrameChild);
                    g.write<uint8_t>(frame + ad::kFrameFlags, now & 0xF3u);
                    moved(child, flags);
                }
            }
            void told(uint32_t frame)
            {
                for (; frame && !stopped; frame = g.word(frame + kFrameNext), ++turns)
                {
                    objects(frame);
                    const uint8_t now = g.read<uint8_t>(frame + ad::kFrameFlags);
                    const uint32_t child = g.word(frame + kFrameChild);
                    g.write<uint8_t>(frame + ad::kFrameFlags, now & 0xF7u);
                    told(child);
                }
            }
            void root(uint32_t frame)
            {
                const uint32_t flags = g.read<uint8_t>(frame + ad::kFrameFlags);
                if (flags & 1u)
                {
                    if (flags & 4u)
                    {
                        __m128i own[4];
                        for (uint32_t i = 0; i < 4u; ++i)
                            own[i] = g.read<__m128i>((frame + kFrameModelling + 16u * i) & ~0xFu);
                        for (uint32_t i = 0; i < 4u; ++i)
                            g.write<__m128i>((frame + kFrameLtm + 16u * i) & ~0xFu, own[i]);
                    }
                    objects(frame);
                    moved(g.word(frame + kFrameChild), flags & 4u);
                }
                else
                {
                    objects(frame);
                    told(g.word(frame + kFrameChild));
                }
                g.write<uint8_t>(frame + ad::kFrameFlags, static_cast<uint8_t>(flags & 0xF0u));
            }
        };

        bool syncFrames(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const sa_hook::CheckpointDefer defer(&runtime->eeScheduler()); // the walk's place is on our own stack
            FrameSync sync{{rdram, ctx, runtime}};
            const Guest &g = sync.g;
            for (uint32_t link = g.word(gtasa::addr::byfile::rwcheck::kDirtyFrames); link != gtasa::addr::byfile::rwcheck::kDirtyFrames && !sync.stopped; link = g.word(link), ++sync.turns)
                sync.root(link - 8u);
            sync.leaveRows();
            if (sync.stopped)
                return true; // the game is being closed: the pc is where it stopped
            g.write(gtasa::addr::byfile::rwcheck::kDirtyFrames, gtasa::addr::byfile::rwcheck::kDirtyFrames);
            g.write(gtasa::addr::byfile::rwcheck::kDirtyFrames + 4u, gtasa::addr::byfile::rwcheck::kDirtyFrames);
            SET_GPR_U64(ctx, 2, 1u);
            g.leave(sync.turns);
            return true;
        }

        // ---- 0x34E878: room for a packet ----------------------------------------------------------------------------------------------
        // Channel 8's registers keep what its last real transfer left: the game writes all of them before it starts one and only ever
        // reads whether one is running, which never is (a transfer ends inside the store that starts it). No handler is set for it.
        void copyHalfOut(const Guest &g, uint32_t bytes)
        {
            const uint32_t half = g.word(g.gp(ad::kPktHalf)), out = g.word(g.gp(ad::kPktOut));
            std::memcpy(g.rdram + out, g_ps2ScratchpadHost + (half - PS2_SCRATCHPAD_BASE), bytes);
            if (const uint32_t patch = g.word(g.gp(ad::kPktPatch)); patch - PS2_SCRATCHPAD_BASE < PS2_SCRATCHPAD_SIZE)
                g.write(g.gp(ad::kPktPatch), (out + (patch - half)) | 0x20000000u); // it is in main memory now
            g.write(g.gp(ad::kPktOut), out + bytes);
            g.write(g.gp(ad::kPktNext), half ^ ad::kPktHalfSize);
            g.write(g.gp(ad::kPktHalf), half ^ ad::kPktHalfSize);
        }

        bool packetRoom(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            constexpr uint32_t kDirect = 0x80000000u;
            const Guest g{rdram, ctx, runtime};
            const uint32_t mode = GPR_U32(ctx, 4);
            const uint32_t open = g.word(g.gp(ad::kPktOpen));
            if ((mode & ~kDirect) != 0u || GPR_U64(ctx, 4) != static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(mode))) || (open & ~kDirect) != ad::kPktOpenList)
                return false;
            const uint32_t room = (GPR_U32(ctx, 5) + 4u + ((mode & ~open) ? 1u : 0u)) << 4;
            const uint32_t next = g.word(g.gp(ad::kPktNext)), half = g.word(g.gp(ad::kPktHalf)), out = g.word(g.gp(ad::kPktOut));
            const uint32_t used = next - half;
            // anything unusual, and a buffer that is full, is the game's: nothing has been written yet
            if ((half != PS2_SCRATCHPAD_BASE && half != PS2_SCRATCHPAD_BASE + ad::kPktHalfSize) || used > ad::kPktHalfSize || (used & 0xFu) != 0u ||
                (out & 0xFu) != 0u || out >= g_ps2FastWriteLimit - 2u * ad::kPktHalfSize || !(out + used + room < g.word(g.gp(ad::kPktEnd))))
                return false;
            uint32_t left = used; // bytes in the half
            if (used + room > ad::kPktHalfSize && used != 0u)
            {
                copyHalfOut(g, used);
                left = 0u;
            }
            uint32_t at = out + (used - left);
            g.write(g.gp(ad::kPktPromised), at + room + left);
            if ((open & kDirect) != mode)
            {
                if (!mode) // the open DIRECT ends here: its length goes into its tag
                {
                    const uint32_t tag = g.word(g.gp(ad::kPktTag));
                    if (const uint32_t quads = ((at - tag + left) >> 4) - 1u)
                        g.write<__m128i>(tag | 0x20000000u, _mm_set_epi32(static_cast<int>(quads | 0x50000000u), 0, 0, static_cast<int>(quads | 0x10000000u)));
                    else
                        g.write(g.gp(ad::kPktOut), at - 0x10u); // nothing in it: its tag's place is free again
                    g.write(g.gp(ad::kPktTag), 0u);
                    g.write(g.gp(ad::kPktOpen), open & ~kDirect);
                }
                else // one begins: its tag's place is kept in main memory, what follows starts in an empty half
                {
                    if (left)
                        copyHalfOut(g, left);
                    at += left;
                    g.write(g.gp(ad::kPktTag), at);
                    g.write(g.gp(ad::kPktOpen), open | kDirect);
                    g.write(g.gp(ad::kPktOut), at + 0x10u);
                }
            }
            SET_GPR_U64(ctx, 2, 1u);
            g.leave();
            return true;
        }

        // ---- 0x103080: the animation blend's loop over its nodes (sa_ee_anim.h) -----------------------------------------------------------
        bool blendHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            uint32_t turns = 0u;
            if (!anim::animBlend(rdram, ctx, runtime, &turns))
                return false;
            const Guest g{rdram, ctx, runtime};
            g.leave(turns);
            return true;
        }

        // The host bytes of a range of guest memory that lies in main RAM or in the scratchpad, else nullptr
        uint8_t *hostBytes(uint8_t *rdram, uint32_t address, uint32_t bytes)
        {
            if (address < g_ps2FastWriteLimit && bytes <= g_ps2FastWriteLimit - address)
                return rdram + address;
            if (address - PS2_SCRATCHPAD_BASE < PS2_SCRATCHPAD_SIZE && bytes <= PS2_SCRATCHPAD_SIZE - (address - PS2_SCRATCHPAD_BASE))
                return g_ps2ScratchpadHost + (address - PS2_SCRATCHPAD_BASE);
            return nullptr;
        }

        // ---- the hooks ------------------------------------------------------------------------------------------------------------------
        enum Piece
        {
            kTransformPoint,
            kPlacePoint,
            kOnScreen,
            kOccluded,
            kSyncFrames,
            kPacketRoom,
            kAnimNode,
            kAnimBlend,
            kPieces,
        };
        struct PieceInfo
        {
            uint32_t address;
            Ours ours;
            bool Switches::*on;
            uint32_t outBytes; // written at a0
        };
        constexpr PieceInfo kInfo[kPieces] = {
            {ad::kFnTransformPoint, &transformPoint, &Switches::visible, 12u}, {ad::kFnPlacePoint, &placePoint, &Switches::visible, 12u},
            {gtasa::addr::worldrender::population::kFnIsOnScreen, &entityInView, &Switches::visible, 0u},
            {ad::kFnIsOccluded, &entityHidden, &Switches::visible, 0u},
            {gtasa::addr::byfile::rwcheck::kFnFrameSyncDirty, &syncFrames, &Switches::frames, 0u},
            {ad::kFnPacketRoom, &packetRoom, &Switches::packets, 0u},
            {ad::kFnAnimNode, &anim::animNode, &Switches::node, 0u},        // out: the position, the rotation, the association's time (below)
            {ad::kFnAnimBlend, &blendHook, &Switches::blend, 0u},           // out: all of memory (the nodes' times, the list, the output)
        };
        Fn g_game[kPieces] = {};
        Check g_check[kPieces] = {{"point by matrix", Dead::CallVoid}, {"point by place", Dead::CallVoid}, {"on screen", Dead::Call}, {"occluded", Dead::Call}, {"frames", Dead::Call}, {"packet room", Dead::Call},
                               {"anim node", Dead::Call}, {"anim blend", Dead::Call}};

        template <int P>
        PS2_GUEST_CC void pieceHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            constexpr PieceInfo piece = kInfo[P];
            ++g_check[P].entered;
            if (g_verify)
            {
                if (verifyWhole(g_check[P], g_game[P], rdram, ctx, runtime, piece.ours))
                    return;
                if (P == kPacketRoom) // its variables, and the main memory from the open DIRECT's tag (written when it ends) to where a half goes
                {
                    const Guest g{rdram, ctx, runtime};
                    const uint32_t to = std::min(g.word(g.gp(ad::kPktOut)), g_ps2FastWriteLimit - 0x4000u);
                    const uint32_t tag = g.word(g.gp(ad::kPktTag)), from = tag ? std::min(tag, to) : to;
                    return verify(g_check[P], g_game[P], rdram, ctx, runtime, rdram + g.gp(ad::kPacketVars), ad::kPacketVarsSize, rdram + from,
                                  to - from + ad::kPktHalfSize + 0x20u, piece.ours);
                }
                if (P == kAnimNode) // what it writes: the position (12 bytes at a1), the rotation (16 at a2) and the association's time (4 at a0 + 0xC)
                {
                    // the position and the rotation are in one memory (main RAM or the scratchpad) close together, the time in either
                    const uint32_t a0 = GPR_U32(ctx, 4), pos = GPR_U32(ctx, 5), rot = GPR_U32(ctx, 6);
                    const uint32_t lo = std::min(pos, rot), hi = std::max(pos + 12u, rot + 16u);
                    uint8_t *const outs = hi - lo <= 0x400u ? hostBytes(rdram, lo, hi - lo) : nullptr;
                    uint8_t *const time = hostBytes(rdram, a0 + 0xCu, 4u);
                    if (!outs || !time)
                        return g_game[P](rdram, ctx, runtime);
                    return verify(g_check[P], g_game[P], rdram, ctx, runtime, outs, hi - lo, time, 4u, piece.ours);
                }
                uint8_t *out = rdram;
                if (const uint32_t a0 = GPR_U32(ctx, 4); piece.outBytes && a0 < g_ps2FastWriteLimit)
                    out = rdram + a0;
                else if (piece.outBytes && a0 - PS2_SCRATCHPAD_BASE < PS2_SCRATCHPAD_SIZE - piece.outBytes)
                    out = g_ps2ScratchpadHost + (a0 - PS2_SCRATCHPAD_BASE);
                else if (piece.outBytes || P == kSyncFrames || P == kAnimBlend) // the frames, the blend: only with all of memory
                    return g_game[P](rdram, ctx, runtime);
                return verify(g_check[P], g_game[P], rdram, ctx, runtime, out, piece.outBytes, out, 0u, piece.ours);
            }
            if (g_time)
            {
                const Turn turn(g_check[P], runtime);
                if (!turn.ours || !piece.ours(rdram, ctx, runtime))
                    g_game[P](rdram, ctx, runtime);
                else
                    ++g_check[P].native;
                return;
            }
            if (g_switches.*(piece.on) && piece.ours(rdram, ctx, runtime))
            {
                ++g_check[P].native;
                return;
            }
            g_game[P](rdram, ctx, runtime);
        }

        template <int P>
        void replacePiece(PS2Runtime &runtime)
        {
            g_check[P].installed = sa_hook::replace(runtime, kInfo[P].address, &pieceHook<P>, g_game[P], "scene");
        }
    }

    void installScene(PS2Runtime &runtime)
    {
        g_check[kSyncFrames].pause = 1.0; // its only check
        g_check[kAnimBlend].pause = 2.0;  // the same: the nodes' times, the list and the output are all over memory
        if (sa_env::defaultOn("SA_VISIBLE_NATIVE"))
        {
            replacePiece<kTransformPoint>(runtime);
            replacePiece<kPlacePoint>(runtime);
            replacePiece<kOnScreen>(runtime);
            replacePiece<kOccluded>(runtime);
        }
        if (sa_env::defaultOn("SA_PACKETS_NATIVE"))
            replacePiece<kPacketRoom>(runtime);
        if (sa_env::defaultOn("SA_FRAMES_NATIVE"))
            replacePiece<kSyncFrames>(runtime);
        if (sa_env::is1("SA_ANIM_NODE_NATIVE")) // default OFF: no measurable gain (docs/PERFORMANCE.md)
            replacePiece<kAnimNode>(runtime);
        if (sa_env::is1("SA_ANIM_BLEND_NATIVE")) // default OFF, as above
            replacePiece<kAnimBlend>(runtime);
    }

    // `natives status`: every piece of this file, whether its hook is in the table, how often the game came in, how often it ran in C++ (or, under
    // SA_EE_VERIFY=1, was compared), and for the animation pieces the lines of sa_ee_anim.h where the C++ version gave up
    // the animation pieces are installed only with SA_ANIM_NODE_NATIVE=1 / SA_ANIM_BLEND_NATIVE=1 at start: "" when the pieces asked for are in, else what is missing
    std::string sceneNeedsStart(bool node, bool blend)
    {
        std::string text;
        if (node && !g_check[kAnimNode].installed)
            text += " node needs SA_ANIM_NODE_NATIVE=1 at start;";
        if (blend && !g_check[kAnimBlend].installed)
            text += " blend needs SA_ANIM_BLEND_NATIVE=1 at start;";
        return text;
    }

    std::string sceneStatus()
    {
        std::string text;
        for (const Check &check : g_check)
        {
            char line[200];
            std::snprintf(line, sizeof(line), " [%s: installed %d, entered %llu, in C++ %llu, compared %llu]", check.name, check.installed ? 1 : 0,
                          static_cast<unsigned long long>(check.entered), static_cast<unsigned long long>(check.native), static_cast<unsigned long long>(check.runs));
            text += line;
        }
        text += " [animation pieces gave up at sa_ee_anim.h line:";
        for (uint32_t i = 0; i < anim::kRefusals && anim::g_refusedAt[i]; ++i)
            text += " " + std::to_string(anim::g_refusedAt[i]) + "=" + std::to_string(anim::g_refusedCount[i]);
        return text + "]";
    }
}

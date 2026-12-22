// [sa] An effect's particles (smoke, fire, sparks, dust, spray), native (SA_PARTICLES_NATIVE; docs/PERFORMANCE.md "Game thread").
// One emitter's particles are moved by 0x3CA6C0 (each by 0x3CCCA0) and drawn by 0x3CA7C0. Every property of an emitter (size, colour, wind,
// friction ..) is a curve over time that the game reads through one virtual call per property and particle, three calls deep with their
// registers saved in guest memory. Here it is one loop. What is rare stays the game's: emitters with heat
// haze, a range of colours or smoke of their own, and properties not listed in moveBy() and lookBy(), which are called as the game does.
// The numbers go through the same helpers in the same order as the recompiled code's (ps2_fadd ..), random numbers are drawn at the same
// places, so the result is the same bit for bit. SA_EE_VERIFY=1 compares (sa_ee_check.h), `natives particles on|off` switches.
#include "game/sa_ee_particles.h"

#include "game/sa_addr.h"
#include "game/sa_ee_check.h"
#include "game/sa_ee_guest.h"
#include "runtime/ps2_side_executor.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace gtasa::eenative
{
    namespace
    {
        namespace ad = gtasa::addr::eenative;

        // The particle: the next one, its whole life and its age, place, speed, system, colour factors, size factor, random bytes, rotation
        constexpr uint32_t kNext = 0x4u, kLife = 0x8u, kAge = 0xCu, kPlace = 0x10u, kSpeed = 0x1Cu, kSystem = 0x28u, kFactors = 0x2Cu, kSizeFactor = 0x30u,
                           kSpin = 0x31u, kRandom = 0x32u, kBright = 0x35u, kStartTurn = 0x36u, kLocal = 0x37u, kTurn = 0x38u;
        // The emitter: blend modes, "see-through", textures (pointers to them), its list of particles, its properties
        constexpr uint32_t kBlendFrom = 0x5u, kBlendTo = 0x6u, kBlendOn = 0x7u, kTextures = 0xCu, kParticles = 0x20u, kCount = 0x8u, kInfos = 0x2Cu;
        // The system: its blueprint (length at +0xC), state, the time it runs, its speed in thousandths
        constexpr uint32_t kBlueprint = 0x8u, kLength = 0xCu, kPlaying = 0x50u, kNextState = 0x51u, kTime = 0x54u, kRate = 0x60u;
        // The list of properties: how many, the pointers, the first that moves and the first that draws
        constexpr uint32_t kInfoList = 0x4u, kFirstMove = 0x8u, kFirstLook = 0x9u, kInfoType = 0x4u, kInfoByAge = 0x6u, kInfoCurve = 0x8u;
        constexpr uint32_t kMoves = 0x2000u, kLooks = 0xC000u, kHeatHaze = 0x4008u, kHasHaze = 0x3Du; // the last one in the emitter
        constexpr uint32_t kFrame = 0x200u, kTemp = 0x100u; // our guest stack: below kTemp the called functions' arguments that live in memory

        struct Vec
        {
            float x, y, z;
        };
        Vec vecAt(const Guest &g, uint32_t at) { return {g.number(at), g.number(at + 4u), g.number(at + 8u)}; }
        void putNumber(const Guest &g, uint32_t at, float v) { g.write(at, std::bit_cast<uint32_t>(v)); }
        void putNumber(const Guest &g, uint32_t at, const Vec &v) { putNumber(g, at, v.x), putNumber(g, at + 4u, v.y), putNumber(g, at + 8u, v.z); }
        Vec scaled(const Vec &v, float by) { return {ps2_fmul(v.x, by), ps2_fmul(v.y, by), ps2_fmul(v.z, by)}; }
        template <class Op>
        Vec perAxis(const Vec &a, const Vec &b, Op op)
        {
            return {op(a.x, b.x), op(a.y, b.y), op(a.z, b.z)};
        }
        Vec plus(const Vec &a, const Vec &b) { return perAxis(a, b, [](float p, float q) { return ps2_fadd(p, q); }); }
        Vec minus(const Vec &a, const Vec &b) { return perAxis(a, b, [](float p, float q) { return ps2_fsub(p, q); }); }
        Vec cross(const Vec &a, const Vec &b)
        {
            return {ps2_fsub(ps2_fmul(a.y, b.z), ps2_fmul(a.z, b.y)), ps2_fsub(ps2_fmul(a.z, b.x), ps2_fmul(a.x, b.z)),
                    ps2_fsub(ps2_fmul(a.x, b.y), ps2_fmul(a.y, b.x))};
        }
        float vecLength(const Vec &v) { return ps2_fsqrt(ps2_fadd(ps2_fadd(ps2_fmul(v.x, v.x), ps2_fmul(v.y, v.y)), ps2_fmul(v.z, v.z))); }
        bool isZero(const Vec &v) { return ps2_fceq(0.0f, v.x) && ps2_fceq(0.0f, v.y) && ps2_fceq(0.0f, v.z); }
        // a number to a byte as the game's compiler does it for an unsigned one; a plain byte is the same without the first case
        uint8_t fpuByte(float v)
        {
            constexpr float kTop = 2147483648.0f;
            return static_cast<uint8_t>(ps2_fcle(kTop, v) ? ps2FpuCvtWS(ps2_fsub(v, kTop)) : ps2FpuCvtWS(v));
        }

        // The guest's stack below our caller's, for what the game's functions read from memory
        struct Frame
        {
            const Guest &g;
            const __m128i sp;
            uint32_t at;
            explicit Frame(const Guest &guest) : g(guest), sp(guest.ctx->r[29]), at(GPR_U32(guest.ctx, 29) - kFrame) { SET_GPR_S32(g.ctx, 29, static_cast<int32_t>(at)); }
            ~Frame() { g.ctx->r[29] = sp; }
            Frame(const Frame &) = delete;
            Frame &operator=(const Frame &) = delete;
        };

        void argument(const Guest &g, int i, uint32_t v) { SET_GPR_S32(g.ctx, 4 + i, static_cast<int32_t>(v)); }

        // ---- curves ---------------------------------------------------------------------------------------------------------------------
        enum class Values
        {
            Number, // floats
            U256,   // 1/256, unsigned
            S1000,  // 1/1000
            S128,   // 1/128
        };
        constexpr uint32_t kMostValues = 16u;

        template <Values V>
        float valueAt(const Guest &g, uint32_t list, uint32_t i)
        {
            if constexpr (V == Values::Number)
                return g.number(list + i * 4u);
            else if constexpr (V == Values::U256)
                return ps2_fdiv(static_cast<float>(g.read<uint16_t>(list + i * 2u)), 256.0f);
            else
                return ps2_fdiv(static_cast<float>(g.read<int16_t>(list + i * 2u)), V == Values::S1000 ? 1000.0f : 128.0f);
        }

        // 0x3D2FB0, 0x3D3570, 0x3D3860, 0x3D3B50. False: fewer values than the property reads (the game would read its old stack)
        template <Values V>
        bool curve(const Guest &g, uint32_t info, float time, uint32_t needed, float *out)
        {
            const uint32_t c = info + kInfoCurve;
            const int32_t keys = g.read<int8_t>(c + 5u), values = g.read<int8_t>(c + 6u);
            if (keys < 1 || values < static_cast<int32_t>(needed) || values > static_cast<int32_t>(kMostValues))
                return false;
            const uint32_t lists = g.word(c + 0xCu);
            if (keys > 1)
            {
                const uint32_t times = g.word(c + 8u);
                const auto key = [&](int32_t i) { return ps2_fdiv(static_cast<float>(g.read<uint16_t>(times + static_cast<uint32_t>(i) * 2u)), 256.0f); };
                if (g.read<uint8_t>(c + 4u)) // it starts again at its end
                {
                    const float end = key(keys - 1);
                    time = ps2_fsub(time, ps2_fmul(static_cast<float>(ps2FpuCvtWS(ps2_fdiv(time, end))), end));
                }
                for (int32_t i = 1; i < keys; ++i)
                {
                    const float to = key(i);
                    if (!ps2_fclt(time, to))
                        continue;
                    const float from = key(i - 1);
                    const float part = ps2_fdiv(ps2_fsub(time, from), ps2_fsub(to, from));
                    for (uint32_t v = 0; v < needed; ++v)
                    {
                        const uint32_t list = g.word(lists + v * 4u);
                        const float a = valueAt<V>(g, list, static_cast<uint32_t>(i - 1)), b = valueAt<V>(g, list, static_cast<uint32_t>(i));
                        out[v] = ps2_fadd(a, ps2_fmul(part, ps2_fsub(b, a)));
                    }
                    return true;
                }
            }
            for (uint32_t v = 0; v < needed; ++v)
                out[v] = valueAt<V>(g, g.word(lists + v * 4u), static_cast<uint32_t>(keys - 1));
            return true;
        }

        struct When // what every property is asked with
        {
            float time, age, step, length;
        };
        float curveTime(const Guest &g, uint32_t info, const When &w) { return g.read<uint8_t>(info + kInfoByAge) ? w.age : ps2_fdiv(w.time, w.length); }

        struct Counts // for `natives status`
        {
            uint64_t moved = 0u, drawn = 0u, waiting = 0u;
            uint32_t asked[32] = {}; // properties left to the game: their functions, and how often
            uint64_t times[32] = {};
            uint32_t ran[32] = {}; // SA_EE_VERIFY=1: the properties worked out here, the same way
            uint64_t runs[32] = {};
            uint64_t ways[8] = {}; // and the ways a particle was drawn (kWays)
        } g_counts;
        constexpr const char *kWays[8] = {"plain", "trail", "trail, camera", "direction", "along speed", "flat", "turned", "own space"};
        void tallyFunction(uint32_t (&functions)[32], uint64_t (&times)[32], uint32_t function)
        {
            for (int i = 0; i < 32; ++i)
                if (functions[i] == function || !functions[i])
                {
                    functions[i] = function;
                    ++times[i];
                    return;
                }
        }

        // a property the way the game does it: `state`, its `bytes` in a copy on the guest's stack
        template <typename T>
        bool askGame(const Guest &g, uint32_t at, uint32_t info, uint32_t function, const When &w, T &state)
        {
            tallyFunction(g_counts.asked, g_counts.times, function);
            uint32_t words[sizeof(T) / 4u];
            static_assert(sizeof(T) % 4u == 0u && sizeof(T) <= kFrame - kTemp);
            std::memcpy(words, &state, sizeof(T));
            for (uint32_t i = 0; i < sizeof(T) / 4u; ++i)
                g.write(at + i * 4u, words[i]);
            argument(g, 0, info), argument(g, 1, 0u), argument(g, 2, at);
            g.ctx->f[12] = w.time, g.ctx->f[13] = w.age, g.ctx->f[14] = w.step, g.ctx->f[15] = w.length;
            if (!g.call(function))
                return false;
            for (uint32_t i = 0; i < sizeof(T) / 4u; ++i)
                words[i] = g.word(at + i * 4u);
            std::memcpy(&state, words, sizeof(T));
            return true;
        }

        // 0x338E18: to length 1; a vector without one is the game's (it writes an error down)
        bool vecNormalize(const Guest &g, uint32_t temp, Vec &v, float *was = nullptr)
        {
            const float n = vecLength(v);
            if (was)
                *was = n;
            if (ps2_fclt(0.0f, n)) [[likely]]
            {
                v = scaled(v, ps2_fdiv(1.0f, n));
                return true;
            }
            putNumber(g, temp, v);
            argument(g, 0, temp), argument(g, 1, temp);
            if (!g.call(ad::kFnVecNormalize))
                return false;
            v = vecAt(g, temp);
            return true;
        }

        // ---- moving: 0x3CCCA0 -----------------------------------------------------------------------------------------------------------
        struct Movement
        {
            Vec place, speed;
            float spin[4]; // turns per second, least and most, one way and the other
            uint8_t floats, sinks, pad[2];
        };

        struct Powers // the friction of an emitter's particles is nearly always the same number: the game's powf is asked once
        {
            uint32_t base = 0u, exponent = 0u;
            float result = 0.0f;
            bool known = false;
        };
        bool frictionPower(const Guest &g, float base, float exponent, float &result)
        {
            static Powers memory[64];
            const uint32_t b = std::bit_cast<uint32_t>(base), e = std::bit_cast<uint32_t>(exponent);
            Powers &p = memory[((b * 31u + e) * 0x9E3779B1u) >> 26];
            if (!(p.known && p.base == b && p.exponent == e))
            {
                g.ctx->f[12] = base, g.ctx->f[13] = exponent;
                if (!g.call(gtasa::addr::kFnPowf))
                    return false;
                p = {b, e, g.ctx->f[0], base > 0.0f}; // the others may write an error down
            }
            result = p.result;
            return true;
        }

        bool randomVector(const Guest &g, uint32_t temp, Vec &v) // each number -1 .. 1, then length 1
        {
            float n[3];
            for (float &x : n)
            {
                if (!g.call(gtasa::addr::kFnRand))
                    return false;
                x = ps2_fsub(ps2_fmul(std::bit_cast<float>(0x3951B717u), static_cast<float>(static_cast<int32_t>(GPR_U32(g.ctx, 2)) % 10000)), 1.0f);
            }
            v = {n[0], n[1], n[2]};
            return vecNormalize(g, temp, v);
        }

        bool moveBy(const Guest &g, uint32_t temp, uint32_t info, const When &w, Movement &m)
        {
            const uint32_t function = g.word(g.word(info) + 0x10u);
            if (g_verify) [[unlikely]]
                tallyFunction(g_counts.ran, g_counts.runs, function);
            float v[kMostValues];
            switch (function)
            {
            case ad::kFnFxForce:
                if (!curve<Values::S1000>(g, info, curveTime(g, info, w), 3u, v))
                    break;
                m.speed = plus(m.speed, scaled({v[0], v[1], v[2]}, w.step));
                return true;
            case ad::kFnFxFriction:
            {
                float keep;
                if (!curve<Values::S1000>(g, info, curveTime(g, info, w), 1u, v))
                    break;
                if (!frictionPower(g, v[0], ps2_fmul(50.0f, w.step), keep))
                    return false;
                m.speed = scaled(m.speed, keep);
                return true;
            }
            case ad::kFnFxWind:
            {
                if (!curve<Values::S1000>(g, info, curveTime(g, info, w), 1u, v))
                    break;
                const float force = ps2_fmul(w.step, ps2_fmul(g.number(g.word(ad::kFxWindForce)), v[0]));
                m.speed = plus(m.speed, scaled(vecAt(g, g.word(ad::kFxWindDir)), force));
                return true;
            }
            case ad::kFnFxRotSpeed:
                if (!curve<Values::Number>(g, info, curveTime(g, info, w), 4u, v))
                    break;
                std::memcpy(m.spin, v, sizeof m.spin);
                return true;
            case ad::kFnFxJitter:
            {
                Vec by;
                if (!curve<Values::S1000>(g, info, curveTime(g, info, w), 1u, v))
                    break;
                if (!randomVector(g, temp, by))
                    return false;
                m.place = plus(m.place, scaled(by, ps2_fmul(v[0], w.step)));
                return true;
            }
            case ad::kFnFxNoise: // another direction, the same speed
            {
                Vec by;
                if (!curve<Values::S1000>(g, info, curveTime(g, info, w), 1u, v))
                    break;
                if (!randomVector(g, temp, by))
                    return false;
                const float speed = vecLength(m.speed);
                m.speed = plus(m.speed, scaled(by, ps2_fmul(v[0], w.step)));
                if (!ps2_fcle(vecLength(m.speed), 0.0f) && !vecNormalize(g, temp, m.speed))
                    return false;
                m.speed = scaled(m.speed, speed);
                return true;
            }
            default:
                break;
            }
            return askGame(g, temp, info, function, w, m);
        }

        enum class Fate
        {
            Lives,
            Dies,
            Stopped, // the game is being closed
        };

        Fate moveParticle(const Guest &g, uint32_t temp, uint32_t infos, uint32_t p, float step)
        {
            const uint32_t system = g.word(p + kSystem);
            step = ps2_fmul(step, ps2_fdiv(static_cast<float>(g.read<uint16_t>(system + kRate)), 1000.0f));
            const float age = ps2_fadd(g.number(p + kAge), step), life = g.number(p + kLife);
            putNumber(g, p + kAge, age);
            if (!ps2_fclt(age, life))
                return Fate::Dies;
            Movement m{};
            m.speed = vecAt(g, p + kSpeed);
            m.place = plus(vecAt(g, p + kPlace), scaled(m.speed, step));
            putNumber(g, p + kPlace, m.place); // a property may ask for it
            const When w{g.number(system + kTime), ps2_fdiv(age, life), step, g.number(g.word(system + kBlueprint) + kLength)};
            const uint32_t list = g.word(infos + kInfoList);
            for (int32_t i = g.read<int8_t>(infos + kFirstMove), end = g.read<int8_t>(infos + kFirstLook); i < end; ++i)
            {
                const uint32_t info = g.word(list + static_cast<uint32_t>(i) * 4u);
                if ((g.read<uint16_t>(info + kInfoType) & kMoves) && !moveBy(g, temp, info, w, m))
                    return Fate::Stopped;
            }
            putNumber(g, p + kPlace, m.place);
            putNumber(g, p + kSpeed, m.speed);
            if (m.floats || m.sinks)
            {
                argument(g, 0, temp), argument(g, 1, 1u), argument(g, 2, 0u);
                g.ctx->f[12] = m.place.x, g.ctx->f[13] = m.place.y, g.ctx->f[14] = m.place.z;
                if (!g.call(ad::kFnWaterLevel))
                    return Fate::Stopped;
                const bool water = (GPR_U32(g.ctx, 2) & 0xFFu) != 0u;
                const float surface = water ? g.number(temp) : 0.0f;
                if (m.floats && water && ps2_fclt(m.place.z, surface))
                    putNumber(g, p + kPlace + 8u, m.place.z = surface);
                if (m.sinks && !(water && ps2_fcle(m.place.z, surface)))
                    return Fate::Dies;
            }
            const bool one = !ps2_fcle(m.spin[0], 0.0f) || !ps2_fcle(m.spin[1], 0.0f), other = !ps2_fcle(m.spin[2], 0.0f) || !ps2_fcle(m.spin[3], 0.0f);
            if (one || other)
            {
                const uint8_t random = g.read<uint8_t>(p + kRandom);
                const float by = static_cast<float>(random);
                const bool first = one && !(other && random >= 0x80u);
                const float part = !(one && other) ? ps2_fdiv(by, 255.0f) : first ? ps2_fdiv(by, 128.0f) : ps2_fdiv(ps2_fsub(by, 128.0f), 128.0f);
                const float least = m.spin[first ? 0 : 2], most = m.spin[first ? 1 : 3];
                const float turn = ps2_fmul(ps2_fadd(least, ps2_fmul(part, ps2_fsub(most, least))), step);
                const float change = ps2_fdiv(ps2_fmul(static_cast<float>(g.read<uint8_t>(p + kSpin)), turn), 255.0f);
                const float now = g.number(p + kTurn);
                putNumber(g, p + kTurn, first ? ps2_fadd(now, change) : ps2_fsub(now, change));
            }
            return Fate::Lives;
        }

        // ---- drawing --------------------------------------------------------------------------------------------------------------------
        struct Look // filled by the properties that draw (0x3CF2A0 sets the same first values)
        {
            uint8_t colour[8] = {0xFFu, 0xFFu, 0xFFu, 0xFFu}; // [4 .. 6]: not used here, [7]: the range of a brightness
            uint32_t colourKind = 0u;
            float size[4] = {0.1f, 0.1f, 0.0f, 0.0f}; // and how much of it is random
            uint32_t unused = 0u;
            float rect[4] = {0.5f, -0.5f, 0.5f, -0.5f};
            uint32_t trail = 0u;
            float trailLength = 0.0f;
            uint8_t animated = 0u, texture = 0u, unlitPad = 0u, selfLit = 0u;
            uint32_t pad = 0u;
            float flat[16] = {};
            uint8_t isFlat = 0u, hasDir = 0u, dirIsSpeed = 0u;
            int8_t smoke = -1;
            Vec dir{};
            float smokeColour[4] = {}, smokeRandom = 0.0f, smokeSize = 0.0f, smokeLife = 0.0f;
        };
        static_assert(offsetof(Look, rect) == 0x20u && offsetof(Look, animated) == 0x38u && offsetof(Look, flat) == 0x40u && offsetof(Look, isFlat) == 0x80u &&
                      offsetof(Look, dir) == 0x84u && offsetof(Look, smokeColour) == 0x90u && offsetof(Look, smokeLife) == 0xA8u);

        bool lookBy(const Guest &g, uint32_t temp, uint32_t info, const When &w, Look &l)
        {
            const uint32_t function = g.word(g.word(info) + 0x10u);
            if (g_verify) [[unlikely]]
                tallyFunction(g_counts.ran, g_counts.runs, function);
            float v[kMostValues];
            switch (function)
            {
            case ad::kFnFxColour:
                if (!curve<Values::U256>(g, info, curveTime(g, info, w), 4u, v))
                    break;
                for (int i = 0; i < 4; ++i)
                    l.colour[i] = static_cast<uint8_t>(ps2FpuCvtWS(v[i]));
                return true;
            case ad::kFnFxSize:
            {
                const bool random = g.read<int8_t>(info + kInfoCurve + 6u) == 4;
                if (!curve<Values::S1000>(g, info, curveTime(g, info, w), random ? 4u : 2u, v))
                    break;
                l.size[0] = v[0], l.size[1] = v[1];
                l.size[2] = random ? v[2] : 0.0f, l.size[3] = random ? v[3] : 0.0f;
                return true;
            }
            case ad::kFnFxSpriteRect:
                if (!curve<Values::S128>(g, info, curveTime(g, info, w), 4u, v))
                    break;
                std::memcpy(l.rect, v, sizeof l.rect);
                return true;
            case ad::kFnFxTrail:
                if (!curve<Values::U256>(g, info, curveTime(g, info, w), 2u, v))
                    break;
                l.trailLength = v[0];
                l.trail = ps2_fcle(v[1], 0.1f) ? 1u : 2u;
                return true;
            case ad::kFnFxFlat:
                if (!curve<Values::Number>(g, info, curveTime(g, info, w), 9u, v))
                    break;
                l.isFlat = 1u;
                for (int i = 0; i < 9; ++i)
                    l.flat[i / 3 * 4 + i % 3] = v[i];
                return true;
            case ad::kFnFxDir:
                if (!curve<Values::Number>(g, info, curveTime(g, info, w), 3u, v))
                    break;
                l.hasDir = 1u;
                l.dir = {v[0], v[1], v[2]};
                if (ps2_fclt(vecLength(l.dir), std::bit_cast<float>(0x3A83126Fu)))
                    l.dirIsSpeed = 1u;
                return true;
            case ad::kFnFxAnimTexture:
                if (!curve<Values::S1000>(g, info, curveTime(g, info, w), 1u, v))
                    break;
                l.animated = 1u;
                l.texture = static_cast<uint8_t>(ps2FpuCvtWS(v[0]));
                return true;
            case ad::kFnFxSelfLit:
                l.selfLit = 1u;
                return true;
            case ad::kFnFxColourBright:
                if (!curve<Values::U256>(g, info, curveTime(g, info, w), 5u, v))
                    break;
                for (int i = 0; i < 4; ++i)
                    l.colour[i] = fpuByte(v[i]);
                l.colour[7] = fpuByte(v[4]);
                l.colourKind = 2u;
                return true;
            default:
                break;
            }
            return askGame(g, temp, info, function, w, l);
        }

        float ofByte(uint8_t v) { return ps2_fdiv(static_cast<float>(v), 255.0f); }

        struct Drawing
        {
            const Guest &g;
            uint32_t temp, emitter, camera; // camera: its matrix
            float brightness;
            uint32_t texture, wanted; // set, and the one of the particle before
            bool fogged;

            bool state(uint32_t which, uint32_t value) const
            {
                argument(g, 0, which), argument(g, 1, value);
                return g.call(g.word(ad::kRwSetState));
            }
            bool flush() const
            {
                argument(g, 0, ad::kSprites);
                return g.call(ad::kFnSpritesFlush);
            }
            uint32_t blend(uint32_t field) const { return g.word(ad::kFxBlendModes + static_cast<uint32_t>(static_cast<int32_t>(g.read<int8_t>(emitter + field)) * 4)); }
            uint32_t textureOf(uint32_t i) const // the emitter's i-th, or its first when it has no such
            {
                const uint32_t t = i ? g.word(emitter + kTextures + i * 4u) : 0u;
                return g.word(t ? t : g.word(emitter + kTextures));
            }

            // 0x3CA3E0: v turned about an axis
            Vec turned(const Vec &v, const Vec &a, float angle) const
            {
                const float at = ps2_fdiv(ps2_fmul(256.0f, angle), std::bit_cast<float>(0x40C90FDBu));
                const float c = g.number(ad::kFxSines + fpuByte(ps2_fadd(64.0f, at)) * 4u), s = g.number(ad::kFxSines + fpuByte(at) * 4u);
                const float rest = ps2_fsub(1.0f, c);
                const float tx = ps2_fmul(rest, a.x), ty = ps2_fmul(rest, a.y), tz = ps2_fmul(rest, a.z);
                const float xy = ps2_fmul(a.y, tx), xz = ps2_fmul(a.z, tx), yz = ps2_fmul(a.z, ty);
                const float sx = ps2_fmul(s, a.x), sy = ps2_fmul(s, a.y), sz = ps2_fmul(s, a.z);
                const float xx = ps2_fadd(ps2_fmul(a.x, tx), c), yy = ps2_fadd(ps2_fmul(a.y, ty), c), zz = ps2_fadd(ps2_fmul(a.z, tz), c);
                const auto sum = [](float p, float q, float r) { return ps2_fadd(ps2_fadd(p, q), r); };
                return {sum(ps2_fmul(v.x, xx), ps2_fmul(v.y, ps2_fsub(xy, sz)), ps2_fmul(v.z, ps2_fadd(xz, sy))),
                        sum(ps2_fmul(v.x, ps2_fadd(xy, sz)), ps2_fmul(v.y, yy), ps2_fmul(v.z, ps2_fsub(yz, sx))),
                        sum(ps2_fmul(v.x, ps2_fsub(xz, sy)), ps2_fmul(v.y, ps2_fadd(yz, sx)), ps2_fmul(v.z, zz))};
            }

            void colours(Look &l, uint32_t p)
            {
                float c[4];
                for (int i = 0; i < 4; ++i)
                    c[i] = static_cast<float>(l.colour[i]);
                if (l.colourKind == 2u)
                {
                    const float more = ps2_fmul(ps2_fsub(ps2_fdiv(static_cast<float>(g.read<uint8_t>(p + kRandom)), 128.0f), 1.0f), static_cast<float>(l.colour[7]));
                    for (uint32_t i = 0; i < 3u; ++i)
                    {
                        c[i] = ps2_fadd(c[i], more);
                        if (!ps2_fcle(0.0f, c[i]))
                            c[i] = 0.0f;
                        if (ps2_fclt(255.0f, c[i]))
                            c[i] = 255.0f;
                    }
                }
                for (uint32_t i = 0; i < 4u; ++i)
                    if (const uint8_t by = g.read<uint8_t>(p + kFactors + i); by < 0xFFu)
                        c[i] = ps2_fmul(c[i], ofByte(by));
                if (!l.selfLit)
                {
                    if (const uint8_t own = g.read<uint8_t>(p + kBright); own < 0x65u)
                        brightness = ps2_fmul(std::bit_cast<float>(0x3C23D70Au), static_cast<float>(own)); // the next ones keep it, as in the game
                    for (int i = 0; i < 3; ++i)
                        c[i] = ps2_fmul(c[i], brightness);
                }
                for (int i = 0; i < 4; ++i)
                    l.colour[i] = fpuByte(c[i]);
            }

            // 0x3C4790: one more sprite in the buffer
            bool sprite(const Vec &place, const Vec &up, const Vec &right, const Look &l, bool fog) const
            {
                const bool flat = l.isFlat != 0u;
                const uint8_t kind = flat ? 5u : fog && ps2_fclt(g.number(ad::kSpriteFog), 0.0f) ? 4u : 3u;
                if (g.read<uint8_t>(ad::kSprites + ad::kSpriteKind) != kind)
                {
                    if (!flush())
                        return false;
                    g.write<uint8_t>(ad::kSprites + ad::kSpriteKind, kind);
                }
                constexpr int32_t kRoom = 0x100;
                if (static_cast<int32_t>(g.word(ad::kSprites) + 1u) >= kRoom && !flush())
                    return false;
                const uint32_t at = ad::kSprites + 0x10u + g.word(ad::kSprites) * (flat ? 0x60u : 0x50u);
                putNumber(g, at, place);
                putNumber(g, at + 0xCu, up);
                putNumber(g, at + 0x18u, right);
                putNumber(g, at + 0x30u, ps2_fmul(l.size[1], l.rect[0]));
                putNumber(g, at + 0x34u, ps2_fmul(l.size[1], l.rect[1]));
                putNumber(g, at + 0x38u, ps2_fmul(l.size[0], l.rect[2]));
                putNumber(g, at + 0x3Cu, ps2_fmul(l.size[0], l.rect[3]));
                uint32_t colour;
                std::memcpy(&colour, l.colour, 4);
                g.write(at + (flat ? 0x50u : 0x40u), colour);
                const uint32_t count = g.word(ad::kSprites) + 1u;
                g.write(ad::kSprites, count);
                return static_cast<int32_t>(count) < kRoom || flush();
            }

            bool particle(uint32_t p)
            {
                const uint32_t system = g.word(p + kSystem);
                Vec place;
                if (g.read<uint8_t>(p + kLocal)) // it lives in its system's space
                {
                    const uint32_t matrix = temp + 0x40u;
                    argument(g, 0, system), argument(g, 1, matrix);
                    if (!g.call(ad::kFnFxMatrix))
                        return false;
                    argument(g, 0, temp), argument(g, 1, p + kPlace), argument(g, 2, 1u), argument(g, 3, matrix);
                    if (!g.call(ad::kFnVecTransform))
                        return false;
                    place = vecAt(g, temp);
                }
                else
                    place = vecAt(g, p + kPlace);

                Look l;
                const When w{g.number(system + kTime), ps2_fdiv(g.number(p + kAge), g.number(p + kLife)), 0.0f, g.number(g.word(system + kBlueprint) + kLength)};
                const uint32_t infos = emitter + kInfos, list = g.word(infos + kInfoList);
                for (int32_t i = g.read<int8_t>(infos + kFirstLook), end = static_cast<int32_t>(g.word(infos)); i < end; ++i)
                {
                    const uint32_t info = g.word(list + static_cast<uint32_t>(i) * 4u);
                    if ((g.read<uint16_t>(info + kInfoType) & kLooks) && !lookBy(g, temp, info, w, l))
                        return false;
                }
                const bool trail = static_cast<int32_t>(l.trail) > 0;
                if (g_verify) [[unlikely]]
                {
                    ++g_counts.ways[trail ? l.trail : l.hasDir ? (l.dirIsSpeed ? 4 : 3) : l.isFlat ? 5 : 0];
                    g_counts.ways[6] += !ps2_fcle(g.number(p + kTurn), 0.0f);
                    g_counts.ways[7] += g.read<uint8_t>(p + kLocal) != 0u;
                }
                Vec right, up, normal, tail{};
                if (trail || l.hasDir)
                {
                    Vec from;
                    if (trail)
                    {
                        const Vec at = vecAt(g, p + kPlace), speed = vecAt(g, p + kSpeed);
                        if (l.trail == 2u) // seen from the moving camera
                        {
                            const float step = ps2_fdiv(g.number(g.gp(ad::kFxStepGp)), 50.0f);
                            const Vec before = minus(minus(at, {ps2_fmul(step, speed.x), ps2_fmul(step, speed.y), ps2_fmul(step, speed.z)}), vecAt(g, ad::kFxLastCamera));
                            const Vec by = minus(minus(at, vecAt(g, camera + 0x30u)), before);
                            tail = {ps2_fmul(l.trailLength, by.x), ps2_fmul(l.trailLength, by.y), ps2_fmul(l.trailLength, by.z)};
                        }
                        else
                            tail = minus(at, minus(at, scaled(speed, l.trailLength)));
                        up = tail;
                        from = at;
                    }
                    else
                    {
                        up = l.dirIsSpeed ? vecAt(g, p + kSpeed) : l.dir;
                        from = place;
                    }
                    if ((trail || l.dirIsSpeed) && isZero(up))
                        up.z = 1.0f;
                    else if (trail && !vecNormalize(g, temp, up))
                        return false;
                    if (!trail && !vecNormalize(g, temp, up)) // the game does this one also after 0 0 1
                        return false;
                    Vec view = minus(from, vecAt(g, camera + 0x30u));
                    if (!vecNormalize(g, temp, view))
                        return false;
                    right = cross(up, view);
                    normal = cross(up, right);
                }
                else if (l.isFlat)
                    right = {l.flat[0], l.flat[1], l.flat[2]}, up = {l.flat[4], l.flat[5], l.flat[6]}, normal = {l.flat[8], l.flat[9], l.flat[10]};
                else
                    right = vecAt(g, camera), up = vecAt(g, camera + 0x10u), normal = vecAt(g, camera + 0x20u);

                float turn = g.number(p + kTurn);
                if (const uint8_t start = g.read<uint8_t>(p + kStartTurn); start != 0xFFu)
                    putNumber(g, p + kTurn, turn = ps2_fmul(2.0f, static_cast<float>(start)));
                while (ps2_fclt(turn, 0.0f))
                    putNumber(g, p + kTurn, turn = ps2_fadd(turn, 360.0f));
                while (!ps2_fclt(turn, 360.0f))
                    putNumber(g, p + kTurn, turn = ps2_fsub(turn, 360.0f));
                if (!ps2_fcle(turn, 0.0f))
                {
                    right = turned(right, normal, ps2_fmul(std::bit_cast<float>(0x3C8EFA2Eu), turn));
                    up = cross(normal, right);
                }

                for (uint32_t i = 0; i < 2u; ++i)
                    l.size[i] = ps2_fadd(l.size[i], ps2_fmul(ps2_fsub(ofByte(g.read<uint8_t>(p + kRandom + i)), 0.5f), l.size[2u + i]));
                if (const uint8_t by = g.read<uint8_t>(p + kSizeFactor); by < 0xFFu)
                    for (uint32_t i = 0; i < 2u; ++i)
                        l.size[i] = ps2_fmul(l.size[i], ofByte(by));
                colours(l, p);

                if (!l.animated)
                    wanted = textureOf(0u);
                else if (l.texture >= 1u && l.texture <= 4u)
                    wanted = textureOf(l.texture - 1u);
                if (wanted != texture)
                {
                    if (!flush())
                        return false;
                    texture = wanted;
                    if (!state(1u, wanted))
                        return false;
                }
                if (trail)
                    l.rect[0] = vecLength(tail), l.rect[1] = 0.0f;
                return sprite(place, up, right, l, fogged);
            }
        };
    }

    // 0x3CA6C0 (emitter, f12 = step) -> how many particles it had
    bool particlesUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const Guest g{rdram, ctx, runtime};
        const uint32_t emitter = GPR_U32(ctx, 4), particles = emitter + kParticles, count = g.word(particles + kCount);
        uint32_t turns = 0u;
        if (count)
        {
            const float step = ctx->f[12];
            const core::hook::CheckpointDefer defer(&runtime->eeScheduler()); // our place in the list is on our own stack
            const Frame frame(g);
            for (uint32_t p = g.word(particles); p; ++turns)
            {
                const uint32_t system = g.word(p + kSystem);
                if (g.read<int8_t>(system + kNextState) == 3)
                    g.write<uint8_t>(system + kNextState, 2u);
                const Fate fate = g.read<int8_t>(system + kPlaying) == 2 ? Fate::Lives : moveParticle(g, frame.at + kTemp, emitter + kInfos, p, step);
                const uint32_t next = g.word(p + kNext);
                if (fate == Fate::Stopped)
                    return true; // the pc is where it stopped
                if (fate == Fate::Dies)
                {
                    argument(g, 0, particles), argument(g, 1, p);
                    if (!g.call(ad::kFnPrtUnlink))
                        return true;
                    argument(g, 0, ad::kPrtManager), argument(g, 1, p);
                    if (!g.call(ad::kFnPrtReturn))
                        return true;
                }
                p = next;
            }
        }
        g_counts.moved += turns;
        SET_GPR_S32(ctx, 2, static_cast<int32_t>(count));
        g.leave(turns);
        return true;
    }

    // 0x3CA7C0 (emitter, camera, a2, a3 = draw the heat haze only, f12 = brightness)
    bool particlesRender(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const Guest g{rdram, ctx, runtime};
        const uint32_t emitter = GPR_U32(ctx, 4), infos = emitter + kInfos;
        if (GPR_U64(ctx, 7) != 0u)
        {
            if (g.read<uint8_t>(emitter + kHasHaze))
                return false;
            g.leave();
            return true;
        }
        for (int32_t i = 0, end = static_cast<int32_t>(g.word(infos)); i < end; ++i)
        {
            const uint32_t info = g.word(g.word(infos + kInfoList) + static_cast<uint32_t>(i) * 4u), function = g.word(g.word(info) + 0x10u);
            // the last two are in none of the disc's effects, so nothing could be compared
            if (g.read<uint16_t>(info + kInfoType) == kHeatHaze || function == ad::kFnFxColourRange || function == ad::kFnFxSmoke)
                return false;
        }
        uint32_t turns = 0u;
        if (g.word(emitter + kParticles + kCount))
        {
            // Drawing may fill the packet: the flush then waits for the DMA of the other half, and behind the deferred checkpoints below its
            // interrupt never came (the game stood still). With nothing on its way one flush has nothing to wait for, and no emitter fills two
            // halves. (The drawing thread of sa_pardraw.cpp takes its interrupts nested.)
            if (!ps2IsSide(runtime) && (g.word(gtasa::addr::kPacketQueueNext) != g.word(gtasa::addr::kPacketQueueEnd) || g.read<uint8_t>(gtasa::addr::kPacketQueueWaits) || g.read<uint8_t>(gtasa::addr::kFlipPending)))
            {
                ++g_counts.waiting;
                return false;
            }
            const uint32_t camera = GPR_U32(ctx, 5);
            const float brightness = ctx->f[12];
            const core::hook::CheckpointDefer defer(&runtime->eeScheduler());
            const Frame frame(g);
            const uint32_t texture = g.word(g.word(emitter + kTextures));
            Drawing d{g, frame.at + kTemp, emitter, 0u, brightness, texture, GPR_U32(ctx, 21), true};
            const uint32_t seeThrough = g.read<uint8_t>(emitter + kBlendOn);
            if (!d.state(12u, seeThrough) || !d.state(10u, seeThrough ? d.blend(kBlendFrom) : g.word(ad::kFxBlendModes + 4u)) ||
                !d.state(11u, seeThrough ? d.blend(kBlendTo) : g.word(ad::kFxBlendModes)) || !g.call(ad::kFnSpritesBegin) || !d.state(1u, texture))
                return true; // the game is being closed
            d.camera = g.word(camera + 4u) + 0x10u;
            d.fogged = !(d.blend(kBlendFrom) == 5u && d.blend(kBlendTo) == 2u);
            for (uint32_t p = g.word(emitter + kParticles); p; p = g.word(p + kNext), ++turns)
                if (!d.particle(p))
                    return true;
            g_counts.drawn += turns;
            if (!d.flush())
                return true;
        }
        g.leave(turns);
        return true;
    }

    bool particlesToCompare(uint8_t *rdram, R5900Context *ctx) { return Ps2FastRead32(rdram, GPR_U32(ctx, 4) + kParticles + kCount) != 0u; }

    std::string particlesStatus()
    {
        std::string text = " [particles: moved " + std::to_string(g_counts.moved) + ", drawn " + std::to_string(g_counts.drawn) + ", emitters left to the game while packets were on their way " + std::to_string(g_counts.waiting);
        const auto list = [&text](const char *title, const uint32_t(&functions)[32], const uint64_t(&times)[32]) {
            text += title;
            for (int i = 0; i < 32 && functions[i]; ++i)
            {
                char line[48];
                std::snprintf(line, sizeof line, " 0x%x=%llu", functions[i], static_cast<unsigned long long>(times[i]));
                text += line;
            }
        };
        list(", properties left to the game:", g_counts.asked, g_counts.times);
        if (g_verify)
        {
            list("; compared, all properties:", g_counts.ran, g_counts.runs);
            text += "; drawn:";
            for (int i = 0; i < 8; ++i)
                text += std::string(i ? ", " : " ") + kWays[i] + "=" + std::to_string(g_counts.ways[i]);
        }
        return text + "]";
    }
}

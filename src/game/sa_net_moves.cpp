// [sa fork] See sa_net_moves.h.
#include "game/sa_net_moves.h"

#include "core/guest/hook.h"
#include "game/sa_net_carlook.h"
#include "game/sa_net_shots.h"
#include "game/sa_net_wheels.h"
#include "game/sa_net_world.h"
#include "game/sa_trainer.h"
#include "util/clock.h"
#include "util/strfmt.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace gtasa::net::moves
{
    namespace
    {
        using namespace world;
        // CAutomobile: the game's own routines name them (nitro 0x14C060, moving parts 0x143870, turrets 0x158A10, landing gear 0x31DA00)
        constexpr uint32_t kFlags = 0x394u, kHasNitro = 0x80000u, kNitro = 0x900u, kPart = 0x8C8u, kTurret = 0x9A8u, kGear = 0xA34u, kVehType = 0x5D0u, kWheels = 0x5E5u;
        // hydraulics: how far each spring is out (1: the wheel touches nothing), how high each wheel hangs, how long the springs are. The game's PreRender hangs a
        // wheel at (a height of the model's) - out * (the plain length). Watched in a lowrider and its copy, 2026-12-24
        constexpr uint32_t kHasHydraulics = 0x20000u, kSpringOut = 0x830u, kWheelZ = 0x894u, kSpringLong = 0x8E4u;
        constexpr uint32_t kPlane = 4u;
        constexpr double kEveryMs = 100.0, kAgainMs = 1500.0, kForgetMs = 4000.0;
        enum : uint8_t { Nitro = 1, Guns = 2, Water = 4 };
        constexpr size_t kPlainBody = 15, kWaterBody = kPlainBody + 12;
        constexpr int kWaterFar = 2000; // cm: no nozzle is farther from the middle of its vehicle

        struct State
        {
            uint16_t model = 0, part = 0;
            uint8_t flags = 0, gear = 0; // gear: 0 out, 100 folded away
            int16_t turret[2] = {};      // 1/10000 rad
            int8_t wheel[4] = {};        // how high each hangs, in 2 cm; 0: no hydraulics
            int16_t nozzle[3] = {}, jet[3] = {}; // only with Water, along the vehicle's own axes: where it starts (cm), which way and how fast (1/10000 of the game's)
            bool operator==(const State &) const = default;
            bool still() const { return !part && !flags && !gear && !turret[0] && !turret[1] && !wheel[0]; }
        };
        struct Theirs
        {
            State is;
            double heard = 0, nextFlash = 0;
            int32_t car = 0;
            float part = 0, turret[2] = {}, gear = 0;
            bool lit = false, had = false; // this copy's nitro; it had some of its own
            float top[4] = {}, was[4] = {}, wheelZ[4] = {}, length[4] = {}; // hydraulics: the height a spring hangs from, the wheel a frame ago, now, the game's own length
            bool lifted[4] = {};
            float nozzle[3] = {}, jet[3] = {}; // the water here, as `is` has it but without its steps
            bool pours = false;
            double pourAt = -1e9; // the job that makes it was given then; long ago: it is done
        };
        Theirs g_theirs[sa_net::kMaxPlayers];
        State g_told;
        double g_toldAt = -1e9, g_nextTell = 0;
        struct Pour // the water of the vehicle this player drives, as the game last asked for it
        {
            uint32_t veh = 0;
            double at = -1e9;
            float from[3] = {}, jet[3] = {}; // along the vehicle's axes
        };
        Pour g_pour;
        PS2Runtime::RecompiledFunction g_water = nullptr;

        bool hasPart(int model)
        {
            for (const int m : {406, 443, 486, 524, 525, 530, 531, 544, 592})
                if (m == model)
                    return true;
            return false;
        }
        bool hasTurret(int model) { return model == 432 || model == 407 || model == 601; }
        bool hasWater(int model) { return model == 407 || model == 601; }
        bool isPlane(uint32_t veh) { return rd32(veh + kVehType) == kPlane; }
        bool isCar(uint32_t veh) { return carlook::hasDamage(veh); }
        // where the flash is; false: it has no guns
        bool gunsOf(int model, float at[3], bool &two)
        {
            struct Gun { int model; float at[3]; bool two; };
            static const Gun kGuns[] = {{425, {0.0f, 4.9f, -1.3f}, false}, {447, {0.2f, 2.4f, -0.8f}, false}, {476, {2.2f, 1.9f, 0.1f}, true}, {464, {0.2f, 0.4f, 0.0f}, true}, {430, {0.0f, 5.4f, 1.2f}, false}};
            for (const Gun &g : kGuns)
                if (g.model == model)
                    return std::copy(g.at, g.at + 3, at), two = g.two, true;
            return false;
        }
        PS2_GUEST_CC void waterHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (const uint32_t veh = ctx->pc == n::kFnWaterCannon ? getRegU32(ctx, 4) : 0; veh && veh == carlook::ownRide())
            {
                float from[3], jet[3], row[3], pos[3];
                readVec(getRegU32(ctx, 5), from), readVec(getRegU32(ctx, 6), jet), entityPosition(veh, pos);
                g_pour.veh = veh, g_pour.at = sa_clock::nowMsF();
                for (uint32_t k = 0; k < 3; ++k)
                {
                    readVec(rd32(veh + n::kEntMatrix) + 0x10u * k, row);
                    g_pour.from[k] = (from[0] - pos[0]) * row[0] + (from[1] - pos[1]) * row[1] + (from[2] - pos[2]) * row[2];
                    g_pour.jet[k] = jet[0] * row[0] + jet[1] * row[1] + jet[2] * row[2];
                }
            }
            g_water(rdram, ctx, runtime);
        }
        // the same call for a copy, once a frame as the game does it
        void pour(int p, double now)
        {
            Theirs &t = g_theirs[p];
            if (now >= t.pourAt && now - t.pourAt < 500.0) // the last one still waits
                return;
            std::array<float, 6> way;
            std::copy(t.nozzle, t.nozzle + 3, way.begin()), std::copy(t.jet, t.jet + 3, way.begin() + 3);
            t.pourAt = now;
            const bool taken = trainer::postGuest([p, car = t.car, way](uint32_t scratch, uint32_t, int stage) {
                trainer::GuestStep s;
                const uint32_t veh = stage ? 0 : carOf(car);
                if (!veh)
                    return g_theirs[p].pourAt = -1e9, s;
                float from[3], jet[3] = {}, row[3];
                entityPosition(veh, from);
                for (uint32_t k = 0; k < 3; ++k)
                {
                    readVec(rd32(veh + n::kEntMatrix) + 0x10u * k, row);
                    for (uint32_t c = 0; c < 3; ++c)
                        from[c] += row[c] * way[k], jet[c] += row[c] * way[3 + k];
                }
                writeVec(scratch, from), writeVec(scratch + 0x10u, jet);
                wrf(scratch + 0xCu, 0.0f), wrf(scratch + 0x1Cu, 0.0f);
                s.done = false, s.addr = n::kFnWaterCannon, s.a[0] = veh, s.a[1] = scratch, s.a[2] = scratch + 0x10u;
                return s;
            });
            if (!taken)
                t.pourAt = -1e9;
        }
        int16_t angle(float v) { return static_cast<int16_t>(std::isfinite(v) ? std::lround(std::clamp(v, -3.2f, 3.2f) * 10000.0f) : 0); }
        State stateOf(uint32_t veh, double now)
        {
            State s;
            s.model = static_cast<uint16_t>(sa_guest::rd16(veh + a::kEntModelIndex));
            if (now - shots::mountedAt() < 180.0)
                s.flags |= Guns;
            if (g_pour.veh == veh && now - g_pour.at < 200.0)
            {
                s.flags |= Water;
                for (int k = 0; k < 3; ++k)
                    s.nozzle[k] = static_cast<int16_t>(std::isfinite(g_pour.from[k]) ? std::lround(std::clamp(g_pour.from[k] * 100.0f, -1.0f * kWaterFar, 1.0f * kWaterFar)) : 0), s.jet[k] = angle(g_pour.jet[k]);
            }
            if (!isCar(veh))
                return s;
            if (rd32(veh + kFlags) & kHasNitro && rdf(veh + kNitro) < 0.0f)
                s.flags |= Nitro;
            if (hasPart(s.model))
                s.part = static_cast<uint16_t>(sa_guest::rd16(veh + kPart));
            if (hasTurret(s.model))
                s.turret[0] = angle(rdf(veh + kTurret)), s.turret[1] = angle(rdf(veh + kTurret + 4));
            if (rd32(veh + kFlags) & kHasHydraulics)
                for (uint32_t k = 0; k < 4; ++k)
                    s.wheel[k] = static_cast<int8_t>(std::clamp<long>(std::lround(rdf(veh + kWheelZ + 4 * k) * 50.0f), -127, -1));
            if (isPlane(veh))
                s.gear = static_cast<uint8_t>(std::lround(std::clamp(rdf(veh + kGear), 0.0f, 1.0f) * 100.0f));
            return s;
        }
        void towards(float &is, float want, float most)
        {
            is = std::fabs(want - is) < most ? want : is + (want > is ? most : -most);
        }
    }

    // the driver has left it, or its player is gone: the flames do not stay on
    static void putOut(Theirs &t)
    {
        if (const uint32_t veh = t.lit ? carOf(t.car) : 0)
        {
            const uint32_t flags = rd32(veh + kFlags);
            sa_guest::wr32(veh + kFlags, t.had ? flags | kHasNitro : flags & ~kHasNitro);
            wrf(veh + kNitro, 1.0f);
        }
        t.lit = false;
    }
    void install(PS2Runtime &runtime) { core::hook::replace(runtime, n::kFnWaterCannon, &waterHook, g_water, "net"); }
    bool gearUp(uint32_t veh) { return isPlane(veh) && rdf(veh + kGear) > 0.0f; }

    // u8 4, u16 model, u8 flags, u16 part, u8 gear, i16 turret[2], i8 wheel[4]; with Water also i16 nozzle[3], i16 jet[3]
    void tell(double now, std::vector<Body> &out)
    {
        if (now < g_nextTell && g_nextTell - now < 1000.0)
            return;
        const uint32_t mine = carlook::ownRide();
        const State s = mine ? stateOf(mine, now) : State{};
        if (s.still() && g_told.still() && (s.model == g_told.model || !g_told.model || !mine))
            return void(g_told = s);
        if (s == g_told && now - g_toldAt < kAgainMs)
            return;
        g_nextTell = now + kEveryMs, g_toldAt = now, g_told = s;
        Body b{kMoves};
        const auto put = [&b](uint32_t v) { b.push_back(static_cast<uint8_t>(v)), b.push_back(static_cast<uint8_t>(v >> 8)); };
        put(s.model), b.push_back(s.flags), put(s.part), b.push_back(s.gear), put(static_cast<uint16_t>(s.turret[0])), put(static_cast<uint16_t>(s.turret[1]));
        for (const int8_t w : s.wheel)
            b.push_back(static_cast<uint8_t>(w));
        for (int k = 0; s.flags & Water && k < 6; ++k)
            put(static_cast<uint16_t>(k < 3 ? s.nozzle[k] : s.jet[k - 3]));
        out.push_back(std::move(b));
    }
    void heard(int from, const Body &b, double now)
    {
        if (from < 0 || from >= sa_net::kMaxPlayers || b.size() < kPlainBody || b[0] != kMoves || b.size() != (b[3] & Water ? kWaterBody : kPlainBody))
            return;
        const auto get = [&b](size_t k) { return static_cast<uint16_t>(b[k] | b[k + 1] << 8); };
        int16_t water[6] = {};
        for (size_t k = 0; b.size() == kWaterBody && k < 6; ++k)
            if (water[k] = static_cast<int16_t>(get(kPlainBody + 2 * k)); k < 3 && std::abs(water[k]) > kWaterFar)
                return;
        Theirs &t = g_theirs[from];
        std::copy(water, water + 3, t.is.nozzle), std::copy(water + 3, water + 6, t.is.jet);
        t.is.model = get(1), t.is.flags = b[3], t.is.part = get(4), t.is.gear = std::min<uint8_t>(b[6], 100), t.is.turret[0] = static_cast<int16_t>(get(7)), t.is.turret[1] = static_cast<int16_t>(get(9));
        for (size_t k = 0; k < 4; ++k)
            t.is.wheel[k] = static_cast<int8_t>(b[11 + k]);
        t.heard = now;
    }
    void show(const int32_t (&cars)[sa_net::kMaxPlayers], double now)
    {
        static double last = 0;
        const float dt = static_cast<float>(std::clamp((now - last) / 1000.0, 0.0, 0.1));
        last = now;
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
        {
            Theirs &t = g_theirs[p];
            const uint32_t veh = carOf(cars[p]);
            if (t.car && t.car != cars[p])
                putOut(t);
            if (!veh)
            {
                t.car = 0;
                continue;
            }
            const int model = static_cast<int>(sa_guest::rd16(veh + a::kEntModelIndex));
            if (t.car != cars[p])
            {
                t.car = cars[p], t.part = t.turret[0] = t.turret[1] = t.gear = 0, t.lit = t.pours = false, t.nextFlash = 0;
                for (int k = 0; k < 4; ++k)
                    t.top[k] = t.was[k] = t.wheelZ[k] = 0, t.lifted[k] = false;
                if (isPlane(veh))
                    t.gear = rdf(veh + kGear);
            }
            State want = now - t.heard < kForgetMs && now >= t.heard - 1000.0 ? t.is : State{};
            if (want.flags & Guns && now >= t.nextFlash)
            {
                t.nextFlash = now + 110.0;
                float at[3];
                bool two = false;
                if (gunsOf(model, at, two))
                    for (const float side : {1.0f, -1.0f})
                        if (side > 0 || two)
                            script::call(0x066B, {Arg::text("gunflash"), i(t.car), f(at[0] * side), f(at[1]), f(at[2]), i(1), Arg::out()}, [](const script::Result &r) { // CREATE_FX_SYSTEM_ON_CAR
                                if (r.ok && !r.out.empty())
                                    run(0x064F, {i(r.out[0].asInt())}); // PLAY_AND_KILL_FX_SYSTEM
                            });
            }
            if (const bool water = want.flags & Water && hasWater(model); water || t.pours)
            {
                for (int k = 0; water && k < 3; ++k) // told ten times a second, made every frame
                {
                    const float part = t.pours ? std::fmin(1.0f, 10.0f * dt) : 1.0f;
                    t.nozzle[k] += (static_cast<float>(want.nozzle[k]) / 100.0f - t.nozzle[k]) * part, t.jet[k] += (static_cast<float>(want.jet[k]) / 10000.0f - t.jet[k]) * part;
                }
                if ((t.pours = water))
                    pour(p, now);
            }
            if (!isCar(veh))
                continue;
            if (const bool nitro = want.flags & Nitro; nitro || t.lit)
            {
                const uint32_t flags = rd32(veh + kFlags);
                if (nitro && !t.lit)
                    t.had = flags & kHasNitro;
                sa_guest::wr32(veh + kFlags, nitro || t.had ? flags | kHasNitro : flags & ~kHasNitro);
                wrf(veh + kNitro, nitro ? -0.5f : 1.0f);
                t.lit = nitro;
            }
            if (hasPart(model))
            {
                towards(t.part, want.part, std::fmax(300.0f, std::fabs(static_cast<float>(want.part) - t.part) * 6.0f) * dt);
                sa_guest::wr16(veh + kPart, static_cast<uint16_t>(std::lround(t.part)));
                sa_guest::wr16(veh + kPart + 2, static_cast<uint16_t>(std::lround(t.part)));
            }
            if (hasTurret(model))
                for (uint32_t k = 0; k < 2; ++k)
                {
                    const float turn = sa_net::Interpolator::wrapAngle(static_cast<float>(want.turret[k]) / 10000.0f - t.turret[k]);
                    t.turret[k] = sa_net::Interpolator::wrapAngle(t.turret[k] + turn * std::fmin(1.0f, 10.0f * dt));
                    wrf(veh + kTurret + 4 * k, t.turret[k]);
                }
            // the copy's body stands as high as the real one, but its springs are the plain ones: the wheels went up with it
            for (uint32_t k = 0; k < 4; ++k)
            {
                const float out = rdf(veh + kSpringOut + 4 * k), z = rdf(veh + kWheelZ + 4 * k), length = rdf(veh + kSpringLong + 4 * k);
                if (!t.lifted[k] && out < 1.0f && std::fabs(z - t.was[k]) < 0.002f)
                    t.top[k] = z + out * length, t.length[k] = length;
                t.was[k] = z;
                const float down = static_cast<float>(want.wheel[k]) / 50.0f;
                const bool lift = down < 0 && t.length[k] > 0.01f && t.top[k] > z && out >= 1.0f && t.top[k] - down > t.length[k] + 0.02f && t.top[k] - down < t.length[k] + 1.0f;
                if (lift)
                {
                    if (!t.lifted[k])
                        t.wheelZ[k] = z;
                    t.wheelZ[k] += (down - t.wheelZ[k]) * std::fmin(1.0f, 15.0f * dt);
                    wheels::hang(veh, k, (t.top[k] - t.wheelZ[k]) / t.length[k]);
                }
                t.lifted[k] = lift;
            }
            if (isPlane(veh))
            {
                if (t.is.model)
                    towards(t.gear, static_cast<float>(t.is.gear) / 100.0f, 0.8f * dt);
                wrf(veh + kGear, t.gear);
                for (uint32_t w = 0; w < 4; ++w)
                    if (const uint32_t is = sa_guest::rd8(veh + kWheels + w); t.gear >= 1.0f && is != 2)
                        sa_guest::wr8(veh + kWheels + w, 2);
                    else if (t.gear < 1.0f && is == 2)
                        sa_guest::wr8(veh + kWheels + w, 0);
            }
        }
    }
    void forget(int player)
    {
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            if (player < 0 || p == player)
                putOut(g_theirs[p]), g_theirs[p] = {};
        if (player < 0)
            g_told = {}, g_toldAt = -1e9, g_pour = {};
    }
    std::string report(const int32_t (&cars)[sa_net::kMaxPlayers])
    {
        std::string s = sa_str::fmt<96>(" moves=%u,%u,%u,%d,%d", g_told.flags, g_told.part, g_told.gear, g_told.turret[0], g_told.turret[1]);
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            if (carOf(cars[p]))
                s += sa_str::fmt<96>(" mv%d=%u,%.0f,%.2f,%.3f,%.3f", p, g_theirs[p].is.flags, g_theirs[p].part, g_theirs[p].gear, g_theirs[p].turret[0], g_theirs[p].turret[1]);
        return s;
    }
}

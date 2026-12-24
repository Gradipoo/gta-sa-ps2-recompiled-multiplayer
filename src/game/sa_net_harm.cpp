// [sa fork] See sa_net_harm.h.
#include "game/sa_net_harm.h"

#include "core/guest/hook.h"
#include "game/sa_net_crowd.h"
#include "game/sa_net_fight.h"
#include "game/sa_net_world.h"
#include "game/sa_trainer.h"

#include <algorithm>
#include <cmath>

namespace gtasa::net::harm
{
    namespace
    {
        using namespace world;

        uint32_t g_peds[sa_net::kMaxPlayers] = {}, g_cars[sa_net::kMaxPlayers] = {};
        int g_own = -1;
        bool g_fair[sa_net::kMaxPlayers] = {}, g_all = false;
        float g_lost[sa_net::kMaxPlayers] = {}, g_lostCar[sa_net::kMaxPlayers] = {};
        double g_next[sa_net::kMaxPlayers] = {};
        uint32_t g_feels = 0; // who is to feel a hit in the call that comes (feel)
        PS2Runtime::RecompiledFunction g_damage = nullptr;

        // a hit by hand or by a gun: not what is thrown, burns or explodes, nor a car
        bool byHand(uint32_t weapon) { return weapon <= 15 || (weapon >= 22 && weapon <= 34) || weapon == 38; }
        // one of this game's own people: not this player, not another player's copy, not a copy of another game's
        bool ownPerson(uint32_t ped)
        {
            return ped && std::find(std::begin(g_peds), std::end(g_peds), ped) == std::end(g_peds) && scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped) && !crowd::isCopy(ped);
        }

        // the person or the car of a player; -1: neither
        int playerBehind(uint32_t entity)
        {
            for (int p = 0; entity && g_own >= 0 && p < sa_net::kMaxPlayers; ++p)
                if (g_peds[p] == entity || (p == g_own ? g_peds[p] && vehicleOf(g_peds[p]) == entity : g_cars[p] == entity))
                    return p;
            return -1;
        }
        // open to everything and with more health than anything takes while `run` runs, then as it was. What it lost meanwhile
        float measure(uint32_t entity, uint32_t healthAt, float whole, const std::function<void()> &run)
        {
            const uint8_t proofs = static_cast<uint8_t>(sa_guest::rd8(entity + a::kPhysProofs));
            const float health = rdf(entity + healthAt);
            sa_guest::wr8(entity + a::kPhysProofs, static_cast<uint8_t>(proofs & ~a::kPhysProofsAll));
            wrf(entity + healthAt, whole);
            run();
            const float lost = std::fmax(0.0f, whole - std::fmax(0.0f, rdf(entity + healthAt)));
            sa_guest::wr8(entity + a::kPhysProofs, static_cast<uint8_t>((sa_guest::rd8(entity + a::kPhysProofs) & ~a::kPhysProofsAll) | (proofs & a::kPhysProofsAll)));
            wrf(entity + healthAt, health);
            return lost;
        }
        constexpr float kWholePed = 1000.0f, kWholeCar = 5000.0f; // of a car: far above what sets it on fire

        PS2_GUEST_CC void damageHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            constexpr float kWhole = 1000.0f; // more than any hit takes: the copy never dies of it
            const uint32_t victim = getRegU32(ctx, 4), by = getRegU32(ctx, 5), damage = getRegU32(ctx, 7);
            if (ctx->pc == n::kFnDamagePed && g_feels && victim == g_feels)
            {
                g_feels = 0; // a job of the trainer's queue can only give four arguments
                SET_GPR_U32(ctx, 8, 3); // the body
                SET_GPR_U32(ctx, 9, 0);
                const float health = rdf(victim + n::kPedHealth), armour = rdf(victim + n::kPedArmour);
                wrf(victim + n::kPedHealth, kWhole);
                g_damage(rdram, ctx, runtime);
                wrf(victim + n::kPedHealth, health), wrf(victim + n::kPedArmour, armour);
                return;
            }
            int p = -1;
            if (ctx->pc == n::kFnDamagePed && g_own >= 0 && victim && byHand(getRegU32(ctx, 6))) // another pc: it goes on after a pause
                for (int k = 0; k < sa_net::kMaxPlayers; ++k)
                    if (k != g_own && g_peds[k] == victim)
                        p = k;
            const bool police = p >= 0 && by && sa_guest::rd8(by + a::kPedMadeBy) == 1 && rd32(by + n::kPedType) == 6;
            if (p < 0 || (police && !g_fair[p]) || !ownPerson(by) || !(rdf(victim + n::kPedHealth) > 0.0f))
                return g_damage(rdram, ctx, runtime);
            const uint8_t proofs = static_cast<uint8_t>(sa_guest::rd8(victim + a::kPhysProofs));
            const float health = rdf(victim + n::kPedHealth), armour = rdf(victim + n::kPedArmour);
            sa_guest::wr8(victim + a::kPhysProofs, static_cast<uint8_t>(proofs & ~a::kPhysProofsAll));
            wrf(victim + n::kPedHealth, kWhole), wrf(victim + n::kPedArmour, 0.0f);
            g_damage(rdram, ctx, runtime);
            // a hit in the head takes everything from a person of the streets, but not from a player
            const float lost = std::fmin(kWhole - std::fmax(0.0f, rdf(victim + n::kPedHealth)), 3.0f * static_cast<float>(std::min(damage, 1000u)));
            sa_guest::wr8(victim + a::kPhysProofs, static_cast<uint8_t>((sa_guest::rd8(victim + a::kPhysProofs) & ~a::kPhysProofsAll) | (proofs & a::kPhysProofsAll)));
            wrf(victim + n::kPedHealth, health), wrf(victim + n::kPedArmour, armour);
            if (lost > 0.0f)
                g_lost[p] += lost;
        }
    }

    void install(PS2Runtime &runtime) { core::hook::replace(runtime, n::kFnDamagePed, &damageHook, g_damage, "net"); }
    void watch(const uint32_t peds[sa_net::kMaxPlayers], const uint32_t cars[sa_net::kMaxPlayers], int own, const bool fair[sa_net::kMaxPlayers], bool all)
    {
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            if (own < 0 || !peds[p])
                g_lost[p] = g_lostCar[p] = 0;
        std::copy(peds, peds + sa_net::kMaxPlayers, g_peds), std::copy(cars, cars + sa_net::kMaxPlayers, g_cars), std::copy(fair, fair + sa_net::kMaxPlayers, g_fair), g_own = own, g_all = all;
    }
    bool take(int p, double now, uint32_t &body, uint32_t &car)
    {
        if ((g_lost[p] < 1.0f && g_lostCar[p] < 1.0f) || (now < g_next[p] && g_next[p] - now < 1000.0))
            return false;
        body = std::min(static_cast<uint32_t>(std::lround(g_lost[p])), kMostAtOnce), car = std::min(static_cast<uint32_t>(std::lround(g_lostCar[p])), kMostOfCar);
        g_lost[p] = g_lostCar[p] = 0, g_next[p] = now + 100.0;
        return true;
    }
    bool carHit(uint32_t by, uint32_t victim, const std::function<void()> &hit)
    {
        int p = sa_net::kMaxPlayers - 1;
        while (p >= 0 && (p == g_own || !victim || g_cars[p] != victim))
            --p;
        if (g_own < 0 || p < 0 || !ownPerson(by) || !(rdf(victim + n::kVehHealth) > 0.0f))
            return false;
        if (sa_guest::rd8(by + a::kPedMadeBy) == 1 && rd32(by + n::kPedType) == 6 && !g_fair[p])
            return false;
        g_lostCar[p] += measure(victim, n::kVehHealth, kWholeCar, hit);
        return true;
    }
    void feel(int32_t ped, int32_t by, uint32_t weapon)
    {
        trainer::postGuest([ped, by, weapon](uint32_t, uint32_t, int stage) {
            trainer::GuestStep s;
            const uint32_t who = stage ? 0 : pedOf(ped), from = who ? pedOf(by) : 0;
            g_feels = 0;
            if (!from || !(rdf(who + n::kPedHealth) > 0.0f))
                return s;
            g_feels = who;
            s.done = false, s.addr = n::kFnDamagePed, s.a[0] = who, s.a[1] = from, s.a[2] = byHand(weapon) ? weapon : 22u, s.a[3] = 5; // 22: a pistol, for what is thrown or burns
            return s;
        });
    }
    Blast blastFor(uint32_t car, uint32_t who, const float at[3])
    {
        const int by = playerBehind(who), did = by >= 0 ? by : crowd::whoHurt(car, g_own);
        if (g_own < 0 || did == crowd::kNotOurs)
            return {};
        if (did == crowd::kTold)
            return {0, true};
        if (did >= 0)
            crowd::hurtNear(at, did); // one car sets off the next
        const bool spare = did >= 0 && did != g_own && !(fight::fighting() ? fight::against(did) : g_all);
        if (by == g_own || !crowd::isStreetCar(car))
            return {0, spare};
        return {g_all || did < 0 ? uint8_t{0xFF} : did == g_own ? uint8_t{0} : static_cast<uint8_t>(1u << did), spare};
    }
    void blast(const Blast &b, const float at[3], const std::function<void()> &run)
    {
        constexpr float kReach = 30.0f; // farther than any blast
        std::function<void()> all = run;
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
        {
            const uint32_t ped = p != g_own && b.whom >> p & 1 ? g_peds[p] : 0, car = ped ? g_cars[p] : 0;
            float pos[3];
            if (!ped || (vehicleOf(ped) && !car) || !(rdf(ped + n::kPedHealth) > 0.0f) || (car && !(rdf(car + n::kVehHealth) > 0.0f))) // who rides along: the car is its driver's
                continue;
            if (entityPosition(car ? car : ped, pos); metresApart(pos, at) > kReach)
                continue;
            all = [p, ped, car, all] {
                const float armour = rdf(ped + n::kPedArmour);
                wrf(ped + n::kPedArmour, 0.0f);
                (car ? g_lostCar : g_lost)[p] += car ? measure(car, n::kVehHealth, kWholeCar, all) : measure(ped, n::kPedHealth, kWholePed, all);
                wrf(ped + n::kPedArmour, armour);
            };
        }
        const uint32_t me = b.spare ? g_peds[g_own] : 0, mine = me ? vehicleOf(me) : 0;
        uint8_t had[2] = {};
        for (const int k : {0, 1})
            if (const uint32_t entity = k ? mine : me)
                had[k] = static_cast<uint8_t>(sa_guest::rd8(entity + a::kPhysProofs)), sa_guest::wr8(entity + a::kPhysProofs, had[k] | a::kPhysProofsAll);
        all();
        for (const int k : {0, 1})
            if (const uint32_t entity = k ? mine : me)
                sa_guest::wr8(entity + a::kPhysProofs, static_cast<uint8_t>((sa_guest::rd8(entity + a::kPhysProofs) & ~a::kPhysProofsAll) | (had[k] & a::kPhysProofsAll)));
    }
}

// [sa fork] See sa_net_harm.h.
#include "game/sa_net_harm.h"

#include "core/guest/hook.h"
#include "game/sa_net_crowd.h"
#include "game/sa_net_world.h"

#include <algorithm>
#include <cmath>

namespace gtasa::net::harm
{
    namespace
    {
        using namespace world;

        uint32_t g_peds[sa_net::kMaxPlayers] = {}, g_cars[sa_net::kMaxPlayers] = {};
        int g_own = -1;
        bool g_fair[sa_net::kMaxPlayers] = {};
        float g_lost[sa_net::kMaxPlayers] = {}, g_lostCar[sa_net::kMaxPlayers] = {};
        double g_next[sa_net::kMaxPlayers] = {};
        PS2Runtime::RecompiledFunction g_damage = nullptr;

        // a hit by hand or by a gun: not what is thrown, burns or explodes, nor a car
        bool byHand(uint32_t weapon) { return weapon <= 15 || (weapon >= 22 && weapon <= 34) || weapon == 38; }
        // one of this game's own people: not this player, not another player's copy, not a copy of another game's
        bool ownPerson(uint32_t ped)
        {
            return ped && std::find(std::begin(g_peds), std::end(g_peds), ped) == std::end(g_peds) && scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped) && !crowd::isCopy(ped);
        }

        PS2_GUEST_CC void damageHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            constexpr float kWhole = 1000.0f; // more than any hit takes: the copy never dies of it
            const uint32_t victim = getRegU32(ctx, 4), by = getRegU32(ctx, 5), damage = getRegU32(ctx, 7);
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
    void watch(const uint32_t peds[sa_net::kMaxPlayers], const uint32_t cars[sa_net::kMaxPlayers], int own, const bool fair[sa_net::kMaxPlayers])
    {
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            if (own < 0 || !peds[p])
                g_lost[p] = g_lostCar[p] = 0;
        std::copy(peds, peds + sa_net::kMaxPlayers, g_peds), std::copy(cars, cars + sa_net::kMaxPlayers, g_cars), std::copy(fair, fair + sa_net::kMaxPlayers, g_fair), g_own = own;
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
        constexpr float kWholeCar = 5000.0f; // far above what sets it on fire
        int p = sa_net::kMaxPlayers - 1;
        while (p >= 0 && (p == g_own || !victim || g_cars[p] != victim))
            --p;
        if (g_own < 0 || p < 0 || !ownPerson(by) || !(rdf(victim + n::kVehHealth) > 0.0f))
            return false;
        if (sa_guest::rd8(by + a::kPedMadeBy) == 1 && rd32(by + n::kPedType) == 6 && !g_fair[p])
            return false;
        const uint8_t proofs = static_cast<uint8_t>(sa_guest::rd8(victim + a::kPhysProofs));
        const float health = rdf(victim + n::kVehHealth);
        sa_guest::wr8(victim + a::kPhysProofs, static_cast<uint8_t>(proofs & ~a::kPhysProofsAll));
        wrf(victim + n::kVehHealth, kWholeCar);
        hit();
        g_lostCar[p] += std::fmax(0.0f, kWholeCar - std::fmax(0.0f, rdf(victim + n::kVehHealth)));
        sa_guest::wr8(victim + a::kPhysProofs, static_cast<uint8_t>((sa_guest::rd8(victim + a::kPhysProofs) & ~a::kPhysProofsAll) | (proofs & a::kPhysProofsAll)));
        wrf(victim + n::kVehHealth, health);
        return true;
    }
}

// [sa] See sa_net_shots.h.
#include "game/sa_net_shots.h"

#include "game/sa_addr.h"
#include "core/guest/hook.h"
#include "game/sa_net_crowd.h"
#include "game/sa_net_harm.h"
#include "game/sa_net_world.h"
#include "game/sa_storyprops.h"
#include "game/sa_trainer.h"
#include "util/clock.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <unordered_map>

namespace gtasa::net::shots
{
    namespace
    {
        using namespace world;

        uint32_t g_peds[sa_net::kMaxPlayers] = {};
        int g_own = -1;
        Shot g_last[sa_net::kMaxPlayers];
        PS2Runtime::RecompiledFunction g_impact = nullptr, g_fire = nullptr;
        std::deque<Fired> g_mine;
        uint32_t g_shown = 0; // the muzzle's address while fireCopy() lets a copy shoot

        uint32_t g_showing = 0; // [sa fork] the copy that shoots for the looks now: its bullet hits no person and no car
        uint32_t g_hitting = 0; // [sa fork] hitObject: where its numbers for the call that comes are
        double g_mountedAt = -1e9;
        std::unordered_map<uint32_t, Shot> g_people; // [sa fork] who of the streets has shot

        constexpr uint32_t kEntObject = 4u; // [sa fork] CEntity's type, next to n::kEntPed

        int playerOf(uint32_t ped)
        {
            for (int p = 0; ped && p < sa_net::kMaxPlayers; ++p)
                if (g_peds[p] == ped)
                    return p;
            return -1;
        }
        // CWeapon::DoBulletImpact(weapon, shooter, victim or 0, start, end, point of the hit, ...)
        PS2_GUEST_CC void impactHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == n::kFnBulletImpact && g_hitting && getRegU32(ctx, 7) == g_hitting) // [sa fork] nobody is told of it, and it counts as no shot of this player
            {
                SET_GPR_U32(ctx, 8, g_hitting + 0x10u); // a job of the trainer's queue can only give four arguments
                SET_GPR_U32(ctx, 9, g_hitting + 0x20u);
                SET_GPR_U32(ctx, 10, 0);
                g_hitting = 0;
                return g_impact(rdram, ctx, runtime);
            }
            const int p = ctx->pc == n::kFnBulletImpact ? playerOf(getRegU32(ctx, 5)) : -1; // another pc: it goes on after a pause
            const uint32_t victim = getRegU32(ctx, 6);
            if (p < 0)
            {
                const uint32_t by = ctx->pc == n::kFnBulletImpact && g_own >= 0 ? getRegU32(ctx, 5) : 0;
                if (by && by == g_showing && victim && (static_cast<uint32_t>(sa_guest::rd8(victim + n::kEntType)) & n::kEntTypeMask) != 1u) // 1: a building
                {
                    ctx->pc = getRegU32(ctx, 31);
                    return;
                }
                if (by && g_own < sa_net::kMaxPlayers && g_peds[g_own] && by == vehicleOf(g_peds[g_own]))
                    g_mountedAt = sa_clock::nowMsF();
                else if (by && by != g_showing && isGun(rd32(getRegU32(ctx, 4))))
                {
                    if (g_people.size() > 200)
                        g_people.clear();
                    if (Shot &c = g_people[by]; sa_clock::nowMsF() - c.at > 5.0) // a shotgun's pellets are one
                    {
                        ++c.count, c.at = sa_clock::nowMsF(), c.victim = victim;
                        readVec(getRegU32(ctx, 7), c.from), readVec(getRegU32(ctx, victim ? 9 : 8), c.to);
                    }
                    if (harm::carHit(by, victim, [&] { g_impact(rdram, ctx, runtime); })) // [sa fork] at the car a player drives
                        return;
                }
                return g_impact(rdram, ctx, runtime);
            }
            Shot &s = g_last[p];
            const double now = sa_clock::nowMsF();
            const bool pellet = now - s.at < 5.0;
            ++s.count, s.at = now, s.victim = victim;
            readVec(getRegU32(ctx, 7), s.from);
            readVec(getRegU32(ctx, victim ? 9 : 8), s.to);
            if (const uint32_t weapon = rd32(getRegU32(ctx, 4)); p == g_own && !pellet && isGun(weapon) && g_mine.size() < 32)
                g_mine.push_back({static_cast<uint8_t>(weapon), {s.to[0], s.to[1], s.to[2]}});
            const uint32_t kind = victim ? static_cast<uint32_t>(sa_guest::rd8(victim + n::kEntType)) & n::kEntTypeMask : 0;
            if (p == g_own && kind == n::kEntVehicle) // [sa fork]
                crowd::hurtBy(victim, p);
            if (p == g_own && kind == kEntObject) // [sa fork]
                coopstory::props::shot(victim, rd32(getRegU32(ctx, 4)), s.from, s.to);
            if (p != g_own && (kind == n::kEntVehicle || kind == n::kEntPed || (kind == kEntObject && coopstory::props::isMine(victim)))) // [sa fork] its thing of the mission: props::hitHeard
            {
                ctx->pc = getRegU32(ctx, 31);
                return;
            }
            g_impact(rdram, ctx, runtime);
        }
        // CWeapon::Fire(weapon, shooter, muzzle, muzzle, whom, the point it goes to, where it starts)
        PS2_GUEST_CC void fireHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const int p = ctx->pc == n::kFnWeaponFire ? playerOf(getRegU32(ctx, 5)) : -1;
            const uint32_t weapon = ctx->pc == n::kFnWeaponFire && g_own >= 0 && p != g_own ? rd32(getRegU32(ctx, 4)) : 0;
            if (p != g_own && isGun(weapon) && (p >= 0 || crowd::isPicture(getRegU32(ctx, 5))))
            {
                if (!g_shown || getRegU32(ctx, 6) != g_shown) // the copy's own idea: it looks as if, and nothing leaves the gun
                {
                    SET_GPR_U32(ctx, 2, 1);
                    ctx->pc = getRegU32(ctx, 31);
                    return;
                }
                // a job of the trainer's queue can only give four arguments
                SET_GPR_U32(ctx, 8, 0);
                SET_GPR_U32(ctx, 9, g_shown + 0x10u);
                SET_GPR_U32(ctx, 10, g_shown + 0x20u);
                g_shown = 0;
            }
            if (ctx->pc == n::kFnWeaponFire && p >= 0 && p == g_own && rd32(getRegU32(ctx, 4)) == 37u) // [sa fork] the flamethrower: the cars it may set alight
            {
                float at[3];
                entityPosition(g_peds[p], at);
                crowd::hurtNear(at, p);
            }
            g_fire(rdram, ctx, runtime);
        }
    }

    void install(PS2Runtime &runtime)
    {
        core::hook::replace(runtime, n::kFnBulletImpact, &impactHook, g_impact, "net");
        core::hook::replace(runtime, n::kFnWeaponFire, &fireHook, g_fire, "net");
    }
    void watch(const uint32_t peds[sa_net::kMaxPlayers], int own)
    {
        std::copy(peds, peds + sa_net::kMaxPlayers, g_peds), g_own = own;
        if (own < 0)
            g_mine.clear();
    }
    uint8_t shotsOf(uint32_t ped)
    {
        const auto it = g_people.find(ped);
        return it == g_people.end() ? 0 : it->second.count & 15;
    }
    const Shot *lastOf(uint32_t ped)
    {
        const auto it = g_people.find(ped);
        return it == g_people.end() ? nullptr : &it->second;
    }
    const Shot &last(int player) { return g_last[player]; }
    double mountedAt() { return g_mountedAt; }
    bool takeOwn(Fired &out)
    {
        if (g_mine.empty())
            return false;
        out = g_mine.front();
        g_mine.pop_front();
        return true;
    }
    void hitObject(int32_t object, uint32_t weapon, int times, const float from[3], const float at[3])
    {
        const std::array<float, 3> start{from[0], from[1], from[2]}, point{at[0], at[1], at[2]};
        trainer::postGuest([=](uint32_t scratch, uint32_t, int stage) {
            trainer::GuestStep s;
            const uint32_t me = rd32(a::kPlayersPed), thing = stage < times ? entityOf(a::kObjPoolPtr, a::kObjectElementSize, object) : 0;
            // the start, the end, the point of the hit (CColPoint: the place, what it stands on at +0x10), the gun
            const uint32_t numbers = (scratch + 0x1Fu) & ~0xFu, gun = numbers + 0x60u;
            g_hitting = 0;
            if (!me || !thing || !(static_cast<uint32_t>(sa_guest::rd8(thing + n::kEntFlags)) & n::kEntCollides)) // broken by the one before
                return s;
            float way[3], back[3], length = 0;
            for (int k = 0; k < 3; ++k)
                way[k] = point[k] - start[k], length += way[k] * way[k];
            length = std::fmax(0.1f, std::sqrt(length));
            float end[3];
            for (int k = 0; k < 3; ++k)
                back[k] = -way[k] / length, end[k] = point[k] - back[k];
            for (uint32_t k = 0; k < 0x60u + n::kWeaponStride; k += 4)
                sa_guest::wr32(numbers + k, 0);
            writeVec(numbers, start.data()), writeVec(numbers + 0x10u, end), writeVec(numbers + 0x20u, point.data()), writeVec(numbers + 0x30u, back);
            sa_guest::wr32(gun, weapon), sa_guest::wr32(gun + n::kWeaponClip, 1), sa_guest::wr32(gun + n::kWeaponAmmo, 1);
            g_hitting = numbers;
            s.done = false, s.addr = n::kFnBulletImpact, s.a[0] = gun, s.a[1] = me, s.a[2] = thing, s.a[3] = numbers;
            return s;
        });
    }
    void fireCopy(int32_t handle, const Fired &shot, bool car)
    {
        trainer::postGuest([handle, shot, car](uint32_t scratch, uint32_t, int stage) {
            trainer::GuestStep s;
            const uint32_t ped = pedOf(handle), slot = ped ? static_cast<uint32_t>(sa_guest::rd8(ped + n::kPedWeaponSlot)) : n::kWeaponSlots;
            const uint32_t held = ped + n::kPedWeapons + slot * n::kWeaponStride, muzzle = (scratch + 0x1Fu) & ~0xFu;
            if (slot >= n::kWeaponSlots || rd32(held) != shot.weapon || rd32(ped + a::kEntRwObject) == 0)
                return s; // gone, or it does not hold that gun yet
            s.done = false;
            if (stage == 0)
            {
                s.addr = n::kFnBonePosition, s.a[0] = ped, s.a[1] = muzzle, s.a[2] = n::kBoneRightHand, s.a[3] = 0;
            }
            else if (stage == 1)
            {
                float from[3], way[3], start[3], length = 0;
                readVec(muzzle, from);
                for (int k = 0; k < 3; ++k)
                    way[k] = shot.to[k] - from[k], length += way[k] * way[k];
                length = std::fmax(0.1f, std::sqrt(length));
                for (int k = 0; k < 3; ++k) // the gun in the hand is a little longer than the hand; out of a car: past its door
                    from[k] += way[k] / length * 0.3f, start[k] = from[k] + way[k] / length * std::fmin(car ? 1.2f : 0.0f, 0.5f * length);
                writeVec(muzzle, from), writeVec(muzzle + 0x10u, shot.to), writeVec(muzzle + 0x20u, start);
                sa_guest::wr32(held + n::kWeaponState, 0), sa_guest::wr32(held + n::kWeaponClip, 10), sa_guest::wr32(held + n::kWeaponAmmo, 30000);
                sa_guest::wr32(ped + n::kPedArms, rd32(ped + n::kPedArms) | n::kArmOnTarget);
                g_shown = muzzle, g_showing = ped;
                s.addr = n::kFnWeaponFire, s.a[0] = held, s.a[1] = ped, s.a[2] = s.a[3] = muzzle;
            }
            else if (stage == 2)
                g_shown = g_showing = 0, s.addr = n::kFnMuzzleFlash, s.a[0] = ped, s.a[1] = 100, s.a[2] = 0;
            else
                s.done = true;
            return s;
        });
    }
}

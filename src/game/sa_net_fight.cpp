// [sa] Multiplayer: the fight of a script (sa_net_fight.h).
#include "game/sa_net_fight.h"

#include "game/sa_net.h"
#include "game/sa_net_world.h"
#include "game/sa_trainer.h"
#include "util/clock.h"

#include <atomic>
#include <cmath>

namespace gtasa::net::fight
{
    using namespace world;
    namespace
    {
        struct Fight
        {
            std::string mod;
            uint8_t with = 0;
            uint32_t ped = 0, world = 0;
            float health = kFullHealth, hadHealth = 0, hadArmour = 0;
            bool down = false;
            int by = -1;
            double safeUntil = 0;
        };
        Fight g_fight;
        std::atomic<bool> g_fighting{false};
        std::atomic<uint8_t> g_guarded{0};
        uint32_t g_ownPed = 0, g_ownWorld = 0; // as of this frame
    }

    bool fighting() { return g_fighting.load(std::memory_order_relaxed); }
    bool against(int p) { return fighting() && p >= 0 && p < sa_net::kMaxPlayers && g_fight.with >> p & 1; }

    bool fightWith(const std::string &mod, uint8_t with, uint8_t guarded)
    {
        if (!fighting())
        {
            if (!g_ownPed)
                return false;
            g_fight = {};
            g_fight.mod = mod, g_fight.ped = g_ownPed, g_fight.world = g_ownWorld;
            g_fight.hadHealth = rdf(g_ownPed + n::kPedHealth), g_fight.hadArmour = rdf(g_ownPed + n::kPedArmour);
            g_fighting = true;
            trainer::setForbidden(true); // first: a god mode takes its own proofs back
            trainer::setShield(true);
        }
        g_fight.with = with, g_guarded = guarded;
        return true;
    }
    void end()
    {
        if (!g_fighting.exchange(false))
            return;
        g_guarded = 0;
        trainer::setShield(false);
        if (!connected())
            trainer::setForbidden(false); // else the host's rule counts again with the next frame
        if (g_fight.ped != g_ownPed || g_fight.world != g_ownWorld)
            return;
        sa_guest::wr8(g_ownPed + a::kPhysProofs, static_cast<uint8_t>(sa_guest::rd8(g_ownPed + a::kPhysProofs) & ~a::kPhysProofsAll));
        wrf(g_ownPed + n::kPedHealth, std::fmax(1.0f, g_fight.hadHealth));
        wrf(g_ownPed + n::kPedArmour, g_fight.hadArmour);
    }
    void endOf(const std::string &mod)
    {
        if (fighting() && g_fight.mod == mod)
            end();
    }

    bool shielded(int p) { return fighting() && p >= 0 && p < sa_net::kMaxPlayers && g_guarded.load(std::memory_order_relaxed) >> p & 1; }
    void attacked() { g_fight.safeUntil = 0; }
    double guardLeft() { return fighting() && !g_fight.down ? std::fmax(0.0, g_fight.safeUntil - sa_clock::nowMsF()) : 0.0; }

    bool countHit(int by, uint32_t amount, double now)
    {
        if (!against(by) || g_fight.down || now < g_fight.safeUntil || !amount)
            return false;
        g_fight.health -= static_cast<float>(amount);
        if (g_fight.health < 1.0f)
            g_fight.down = true, g_fight.by = by;
        return true;
    }
    int fallen() { return !fighting() || !g_fight.down ? -2 : g_fight.by; }
    void revive(double safeMs)
    {
        g_fight.down = false, g_fight.by = -1, g_fight.health = kFullHealth;
        g_fight.safeUntil = sa_clock::nowMsF() + safeMs;
    }

    void frame(uint32_t ped, uint32_t world)
    {
        g_ownPed = ped, g_ownWorld = world;
        if (!fighting() || !ped)
            return;
        if (g_fight.ped != ped || g_fight.world != world)
            return end();
        sa_guest::wr8(ped + a::kPhysProofs, static_cast<uint8_t>(sa_guest::rd8(ped + a::kPhysProofs) | a::kPhysProofsAll));
        wrf(ped + n::kPedHealth, std::fmax(1.0f, g_fight.health)); // what is left here of something else does not count
        wrf(ped + n::kPedArmour, 0.0f);
    }
    void markFallen(sa_net::PlayerState &me)
    {
        if (!fighting())
            return;
        me.fullHealth = static_cast<uint8_t>(kFullHealth); // the fight's, not this player's own
        if (g_fight.down)
            me.flags |= sa_net::PlayerState::Dead, me.health = 0;
    }
}

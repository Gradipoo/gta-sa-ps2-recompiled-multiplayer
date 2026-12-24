// [sa fork] What comes out of a flamethrower, a fire extinguisher and a spray can that another player uses: the game's own effect, on their copy.
// Only the picture: it lights nothing, puts nothing out and hurts nobody, that is their own game's business. Also: who carries two guns. Game thread.
#pragma once

#include "game/sa_net_world.h"

#include <cmath>

namespace gtasa::net::spray
{
    enum : uint16_t { kFxWithDirection = 0x066A, kWeaponSkill = 0x081A };
    constexpr double kGapMs = 350.0;   // the ammunition falls in steps: so long without one is still the same stream
    constexpr float kTurnFrom = 0.25f; // radians, up or down: a new effect
    inline const char *effectOf(uint32_t weapon) { return weapon == 37 ? "flamethrower" : weapon == 41 ? "spraycan" : weapon == 42 ? "extinguisher" : nullptr; }

    // the guns that come in pairs, and the skill (CStats) that brings the second one
    constexpr uint32_t kFloatStats = 0x00802160u;
    constexpr float kTwoFrom = 999.0f;
    inline bool ownTwo(uint32_t weapon)
    {
        const uint32_t stat = weapon == 22 ? 69u : weapon == 26 ? 73u : weapon == 28 || weapon == 32 ? 75u : 0u;
        return stat && world::rdf(kFloatStats + 4 * stat) >= kTwoFrom;
    }

    struct Stream // of a copy
    {
        int32_t fx = 0;
        uint32_t turn = 0;
        uint8_t weapon = 0;
        bool asking = false;
        float up = 0;
        double last = 0;
    };
    inline void stop(Stream &w)
    {
        if (w.fx)
            world::run(world::kKillFx, {world::Arg::integer(w.fx)});
        w.fx = 0, w.weapon = 0, w.asking = false, ++w.turn;
    }
    template <class Find> // Find: the Stream again when the game has answered, nullptr: gone
    void show(Stream &w, int32_t ped, uint8_t weapon, bool runs, float up, double now, Find find)
    {
        using world::Arg;
        const char *name = effectOf(weapon);
        if (name && runs)
            w.last = now;
        if (!name || now - w.last > kGapMs || (w.weapon && w.weapon != weapon) || (w.fx && std::fabs(up - w.up) > kTurnFrom))
            stop(w);
        if (!name || now - w.last > kGapMs || w.fx || w.asking)
            return;
        w.weapon = weapon, w.asking = true, w.up = up;
        const uint32_t turn = w.turn;
        if (!script::call(kFxWithDirection, {Arg::text(name), Arg::integer(ped), Arg::real(0.2f), Arg::real(0.8f), Arg::real(0.45f), Arg::real(0), Arg::real(std::cos(up)), Arg::real(std::sin(up)), Arg::integer(1), Arg::out()}, [find, turn](const script::Result &r) {
                Stream *s = find();
                if (s && s->turn == turn)
                    s->asking = false;
                if (!r.ok || !r.out[0].asInt())
                    return;
                const int32_t made = r.out[0].asInt();
                if (!s || s->turn != turn) // no longer wanted
                    return world::run(world::kKillFx, {Arg::integer(made)});
                s->fx = made;
                world::run(world::kPlayFx, {Arg::integer(made)});
            }))
            w.asking = false;
    }
}

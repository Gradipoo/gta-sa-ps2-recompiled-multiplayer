// [sa fork] How a player walks and stands: the game changes it with what is held (rocket launcher, rifle, bat, chainsaw), and for somebody fat or
// muscular. Told as a body of one byte beside the swings (sa_net_swing.h), and given to the copies with the game's own command. Game thread.
#pragma once

#include "game/sa_net_world.h"

#include <cstdint>
#include <vector>

namespace gtasa::net::walk
{
    constexpr uint32_t kPedGroup = 0x50Cu; // the animation group of a person's steps
    constexpr uint16_t kSetGroup = 0x0245, kAskAnims = 0x04ED, kHasAnims = 0x04EE;
    constexpr uint8_t kFirst = 54;
    constexpr const char *kNames[] = {"player", "fat", "muscular", "playerrocket", "playerrocketf", "playerrocketm", "player2armed", "player2armedf", "player2armedm",
                                      "playerBBBat", "playerBBBatf", "playerBBBatm", "playercsaw", "playercsawf", "playercsawm", "playersneak"};
    constexpr uint8_t kCount = sizeof kNames / sizeof *kNames;
    // whose animations have to be loaded before a copy may use them; nullptr: they always are
    constexpr const char *blockOf(uint8_t which) { return which == kCount - 1 || which % 3 == 0 ? nullptr : which % 3 == 1 ? "fat" : "muscular"; }

    inline uint8_t g_theirs[sa_net::kMaxPlayers] = {}; // which + 1; 0: not known
    struct Shown
    {
        uint8_t ready = 0; // whose animations are loaded: which + 1
        double again = 0;
    };

    inline std::vector<uint8_t> tell(double now) // on a change, and now and then for who comes later
    {
        static uint8_t was = 0xFF;
        static double next = 0;
        const uint32_t ped = sa_guest::rd32(world::a::kPlayersPed), group = ped ? sa_guest::rd32(ped + kPedGroup) : 0;
        if (group < kFirst || group >= kFirst + kCount)
            return {};
        const uint8_t which = static_cast<uint8_t>(group - kFirst);
        if (which == was && now < next && next - now < 10000.0)
            return {};
        was = which, next = now + 4000.0;
        return {which};
    }
    inline void heard(int from, const std::vector<uint8_t> &b)
    {
        if (b.size() == 1 && b[0] < kCount)
            g_theirs[from] = static_cast<uint8_t>(b[0] + 1);
    }
    template <class Find> // Find: the Shown again when the game has answered, nullptr: gone
    void show(Shown &w, int p, int32_t handle, double now, Find find)
    {
        const uint32_t ped = world::pedOf(handle);
        const uint8_t want = g_theirs[p];
        if (!want || !ped || now < w.again || sa_guest::rd32(ped + kPedGroup) == kFirst + want - 1u)
            return;
        w.again = now + 200.0;
        const char *block = blockOf(static_cast<uint8_t>(want - 1));
        if (!block || w.ready == want)
            return world::run(kSetGroup, {world::Arg::integer(handle), world::Arg::text(kNames[want - 1])});
        world::run(kAskAnims, {world::Arg::text(block)}); // never given back: a copy that walks with them must not lose them
        script::call(kHasAnims, {world::Arg::text(block)}, [find, want](const script::Result &r) {
            if (Shown *s = find(); s && r.ok && r.cond == 1)
                s->ready = want, s->again = 0;
        });
    }
}
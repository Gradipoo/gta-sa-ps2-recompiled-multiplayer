// [sa fork] See sa_net_wheels.h.
#include "game/sa_net_wheels.h"

#include "core/guest/hook.h"
#include "game/sa_net_world.h"
#include "util/clock.h"

#include <cmath>
#include <unordered_map>

namespace gtasa::net::wheels
{
    namespace
    {
        using namespace world;
        constexpr uint32_t kSpringOut = 0x830u; // CAutomobile
        constexpr double kShowMs = 250.0; // without a word for so long it is nobody's copy any more
        struct Shown
        {
            float steer = 0;
            bool brakes = false;
            float out[4] = {}; // how far each spring is out, above 1: further than it goes (hydraulics); 0: as the game has it
            double until = 0;
        };
        std::unordered_map<uint32_t, Shown> g_shown;
        PS2Runtime::RecompiledFunction g_car = nullptr, g_bike = nullptr;

        template <PS2Runtime::RecompiledFunction *Original>
        PS2_GUEST_CC void controlHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t car = getRegU32(ctx, 4);
            (*Original)(rdram, ctx, runtime);
            if (g_shown.empty())
                return;
            const auto it = g_shown.find(car);
            if (it == g_shown.end())
                return;
            if (sa_clock::nowMsF() > it->second.until)
                return void(g_shown.erase(it));
            wrf(car + n::kVehSteer, it->second.steer), wrf(car + n::kVehBrake, it->second.brakes ? 1.0f : 0.0f);
            for (uint32_t k = 0; k < 4; ++k)
                if (it->second.out[k] > 1.0f && rdf(car + kSpringOut + 4 * k) >= 1.0f) // the wheel touches nothing
                    wrf(car + kSpringOut + 4 * k, it->second.out[k]);
        }
    }

    void install(PS2Runtime &runtime)
    {
        core::hook::replace(runtime, a::kFnCarControl, &controlHook<&g_car>, g_car, "net");
        core::hook::replace(runtime, a::kFnBikeControl, &controlHook<&g_bike>, g_bike, "net");
    }
    void show(uint32_t car, float steer, bool brakes) { g_shown[car] = {steer, brakes, {}, sa_clock::nowMsF() + kShowMs}; }
    void hang(uint32_t car, uint32_t wheel, float out)
    {
        if (const auto it = g_shown.find(car); it != g_shown.end() && wheel < 4)
            it->second.out[wheel] = out;
    }
    float healthFor(uint32_t car, float owners)
    {
        constexpr float kBurns = 249.0f;     // the game sets a car on fire below 250, and blows it up after five seconds of that
        constexpr uint32_t kBurnTimer = 0x940u; // CAutomobile: the milliseconds of it. Source: watched in a burning car, 2026-12-22
        const uint32_t kind = sa_guest::rd8(car + 0x5D0u); // cars only: a bike or a boat keeps that number somewhere else
        if (!(owners > 0.0f && owners < 250.0f) || kind > 4u)
            return std::fmax(kCarHealthFloor, owners);
        wrf(car + kBurnTimer, 0.0f);
        return kBurns;
    }
    void forget() { g_shown.clear(); }
}

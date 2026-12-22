// [sa] See sa_net_radio.h.
#include "game/sa_net_radio.h"

#include "core/guest/hook.h"
#include "game/sa_net_world.h"

namespace gtasa::net::radio
{
    namespace
    {
        using namespace world;

        bool g_rides = false;
        PS2Runtime::RecompiledFunction g_next = nullptr, g_previous = nullptr;

        // "was the button for the next / previous station pressed?" Only the radio asks. Not while the driver chooses.
        template <PS2Runtime::RecompiledFunction &Orig>
        PS2_GUEST_CC void buttonHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (!g_rides)
                return Orig(rdram, ctx, runtime);
            SET_GPR_U32(ctx, 2, 0);
            ctx->pc = getRegU32(ctx, 31);
        }
    }

    void install(PS2Runtime &runtime)
    {
        core::hook::replace(runtime, n::kFnRadioNext, &buttonHook<g_next>, g_next, "net");
        core::hook::replace(runtime, n::kFnRadioPrevious, &buttonHook<g_previous>, g_previous, "net");
    }

    uint8_t station()
    {
        const uint32_t car = rd32(a::kGp + n::kRadioCarOfs);
        if (!sa_guest::inRam(car, 0x18u) || sa_guest::rd8(car + n::kRadioKind) != 0)
            return 0;
        int s = sa_guest::rd8(n::kRadio + n::kRadioWanted);
        if (s < 1 || s > sa_net::kRadioOff)
            return 0;
        s += static_cast<int32_t>(rd32(n::kRadio + n::kRadioSteps)) % sa_net::kRadioOff; // the buttons were pressed, it is still being tuned
        return static_cast<uint8_t>(s < 1 ? s + sa_net::kRadioOff : s > sa_net::kRadioOff ? s - sa_net::kRadioOff : s);
    }

    void hearDriver(uint8_t driver, double now)
    {
        static double next = 0, forgetUntil = 0;
        g_rides = driver != 0;
        if (g_rides)
            forgetUntil = now + 2000.0;
        // The game goes on with the last station when the player changes cars within a minute. A friend's is not this player's own.
        if (now < forgetUntil)
            sa_guest::wr32(n::kRadio + n::kRadioLast, 0xFFFFFFFFu);
        const uint8_t here = g_rides ? station() : uint8_t{0};
        if (!here || here == driver || now < next || static_cast<int32_t>(rd32(n::kRadio + n::kRadioAsked)) >= 0)
            return;
        next = now + 500.0;
        run(kSetRadio, {i(driver - 1)}); // the command counts from 0
    }
}

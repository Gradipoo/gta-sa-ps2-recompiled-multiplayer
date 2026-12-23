// [sa] See sa_net_legs.h.
#include "game/sa_net_legs.h"

#include "core/guest/hook.h"
#include "game/sa_net_world.h"
#include "util/env.h"
#include "util/strfmt.h"

#include <algorithm>

namespace gtasa::net::legs
{
    namespace
    {
        using namespace world;
        using sa_str::fmt;

        // Full steps (a command of length 1) go this fast, times the weapon's own factor: M4 2.06 m/s at 1.1, MP5 2.81 at 1.5 (measured on the player)
        constexpr float kStepSpeed = 1.873f;
        constexpr float kMostSteps = 1.6f;  // the legs of somebody faster than that stay readable
        constexpr float kRampPerStep = 0.07f; // what the game's own command may change in 1/50 s (0x405910)

        struct Wish // the gait a copy has in this frame, whatever its task says
        {
            uint32_t ped = 0, state = 0, frame = 0;
        };
        Wish g_wishes[sa_net::kMaxPlayers];
        PS2Runtime::RecompiledFunction g_moveAnim = nullptr;

        // CPed::SetMoveAnim(ped): after the tasks, the last word on walk, run or stand
        PS2_GUEST_CC void moveAnimHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == n::kFnSetMoveAnim)
                for (const Wish &w : g_wishes)
                    if (w.ped && w.ped == getRegU32(ctx, 4) && rd32(a::kFrameCounter) - w.frame <= 1u)
                        sa_guest::wr32(w.ped + n::kPedMoveState, w.state);
            g_moveAnim(rdram, ctx, runtime);
        }
        float towards(float from, float to, float most) { return from + std::fmax(-most, std::fmin(most, to - from)); }
    }

    void install(PS2Runtime &runtime) { core::hook::replace(runtime, n::kFnSetMoveAnim, &moveAnimHook, g_moveAnim, "net"); }

    void stepWithGun(int player, uint32_t ped, const float vel[3], float heading, const float point[3], Stride &stride)
    {
        Wish &wish = g_wishes[player];
        wish = {};
        static const bool on = sa_env::defaultOn("SA_NET_LEGS"); // 0: they stand and slide, as before
        if (!on)
            return;
        stride.held = true;
        sa_guest::wr32(ped + n::kPedFlags, rd32(ped + n::kPedFlags) | n::kPedStays);
        const uint32_t task = taskOf(ped, a::kUseGunVtbl), info = task ? rd32(task + n::kGunInfo) : 0;
        if (task)
            writeVec(task + n::kGunPoint, point); // between two orders to shoot the arm follows too
        if (task != stride.task || !sa_guest::inRam(info, 0x70u))
            stride.task = task, stride.side = stride.back = 0; // a new one begins standing, so that the stand is blended in and the walk before it out
        const float speed = std::hypot(vel[0], vel[1]), c = std::cos(heading), s = std::sin(heading);
        const float right = vel[0] * c + vel[1] * s, ahead = vel[1] * c - vel[0] * s;
        const bool known = sa_guest::inRam(info, 0x70u), oneHand = known && rd32(info + n::kGunInfoFlags) & n::kGunOneHand;
        if (speed >= kWalksFrom && (!known || (oneHand && ahead > 0.5f * speed)))
        {
            // a pistol or a small SMG leaves the legs alone: the player walks and runs with it as without
            wish = {ped, static_cast<uint32_t>(gaitFor(speed)), rd32(a::kFrameCounter)};
            stride.side = stride.back = 0;
            return;
        }
        if (!known)
            return;
        float side = 0, back = 0;
        if (speed >= kWalksFrom)
        {
            // Sideways and forward steps share the weight, so a diagonal of length 1 is slower than either
            const float full = kStepSpeed * std::fmax(0.5f, rdf(info + n::kGunInfoSpeed)), both = (std::fabs(right) + std::fabs(ahead)) / speed;
            const float length = std::fmin(kMostSteps, speed * both / full) / speed;
            side = right * length, back = -ahead * length;
        }
        const float most = kRampPerStep * std::fmax(0.1f, std::fmin(5.0f, rdf(a::kTimerTimeStep)));
        stride.side = towards(stride.side, side, most), stride.back = towards(stride.back, back, most);
        const bool steps = std::fabs(stride.side) + std::fabs(stride.back) >= rdf(a::kGunMoveThreshold);
        if (oneHand && !steps)
            return; // told to stand here it would lower the gun
        wrf(task + n::kGunMove, stride.side), wrf(task + n::kGunMove + 4u, stride.back);
        sa_guest::wr8(task + n::kGunMoves, 1);
    }

    void gunDown(uint32_t ped, Stride &stride)
    {
        if (stride.held)
            sa_guest::wr32(ped + n::kPedFlags, rd32(ped + n::kPedFlags) & ~n::kPedStays);
        stride = {};
    }

    std::string animations(uint32_t ped)
    {
        const uint32_t clump = ped ? rd32(ped + a::kEntRwObject) : 0;
        const uint32_t data = clump ? rd32(clump + rd32(a::kGp + n::kClumpAnimsOfs)) : 0;
        std::string t;
        uint32_t at = sa_guest::inRam(data, 4) ? rd32(data) : 0;
        for (int k = 0; k < 12 && sa_guest::inRam(at, 0x30u); ++k, at = rd32(at))
            t += fmt<64>("%s%d:%.2f:%.2f", t.empty() ? "" : "+", sa_guest::rd16(at + 0x28u), rdf(at + 0x14u), rdf(at + 0x20u));
        return t;
    }
}

// [sa] Start press guard: see sa_startpress.h.
//
// The pool table (SCRIPT.IMG pool_script.scm) starts its match with Triangle, and the match (main.scm mission POOL2) leaves on
// Triangle in its bet screen. On the PS2 the match first streamed its models, animations and sounds from the DVD, about a second,
// so the button was up again when the bet screen looked at it. Here they are loaded within a frame or two (and the mission's
// 1000 ms fade in ends at once, the picture is not black): the same press started the match and ended it, seen as "pool does
// nothing". The other minigames the main loop starts the same way ($2832: arcade machines, basketball ...) have the same shape.
//
// So: when the ONMISSION variable goes from 0 to not 0 while Triangle is held, mission scripts read Triangle as not pressed until
// it was up once. Scripts that are no mission, other buttons and the second controller are never touched.
#include "game/sa_startpress.h"
#include "game/sa_addr.h" // game addresses (SLUS_209.46)
#include "game/sa_guest.h" // guest RAM view (rd32 / rd16 / rd8 / inRam)
#include "core/guest/hook.h" // core::hook::replace
#include "game/sa_trainer.h" // addFrameCallback
#include "util/env.h" // environment switches

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ps2_control.h"

#include <atomic>
#include <cstdio>
#include <string>

namespace gtasa::startpress
{
    namespace
    {
        using sa_guest::rd32, sa_guest::rd8, sa_guest::inRam, sa_guest::onMission;
        constexpr uint32_t kTriangle = 15u;                         // IS_BUTTON_PRESSED's number (0x30A910: CPad +0x1E)
        constexpr uint32_t kPadWord = ::gtasa::addr::kPad0 + 0x1Cu; // NewState Square (low half) and Triangle (high half)
        constexpr uint32_t kScriptIsMission = 0xDCu;                // CRunningScript: its locals are the mission's

        PS2Runtime::RecompiledFunction g_origPadState = nullptr;
        bool g_onMission = true; // game thread; starts true: a game loaded inside a mission is no start
        std::atomic<bool> g_held{false};
        std::atomic<uint32_t> g_starts{0}, g_ignored{0};

        // game thread: every frame, and before a mission script's look at Triangle (a mission can start and look in one frame)
        void update()
        {
            const bool down = (rd32(kPadWord) >> 16) != 0, on = onMission();
            if (!down)
                g_held = false;
            else if (on && !g_onMission)
            {
                g_held = true;
                g_starts.fetch_add(1);
            }
            g_onMission = on;
        }

        // CRunningScript::GetPadState(script, pad, button) -> the button's value
        PS2_GUEST_CC void padStateHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t script = GPR_U32(ctx, 4);
            if ((GPR_U32(ctx, 5) & 0xFFFFu) == 0 && (GPR_U32(ctx, 6) & 0xFFFFu) == kTriangle && inRam(script, 0xE0u) &&
                rd8(script + kScriptIsMission) != 0)
            {
                update();
                if (g_held.load(std::memory_order_relaxed))
                {
                    g_ignored.fetch_add(1);
                    SET_GPR_U32(ctx, 2, 0u);
                    ctx->pc = GPR_U32(ctx, 31);
                    return;
                }
            }
            g_origPadState(rdram, ctx, runtime);
        }
    }

    void install(PS2Runtime &runtime)
    {
        const bool on = sa_env::defaultOn("SA_START_PRESS") &&
                        core::hook::replace(runtime, ::gtasa::addr::kFnScriptPadState, &padStateHook, g_origPadState, "startpress");
        if (on)
            trainer::addFrameCallback(update);
        ps2control::addCommand("startpress", [on](const std::string &, ps2control::Reply reply) {
            char buf[96];
            std::snprintf(buf, sizeof buf, "ok on=%d held=%d starts=%u ignored=%u", on ? 1 : 0, g_held.load() ? 1 : 0, g_starts.load(), g_ignored.load());
            reply(buf);
        });
    }
}

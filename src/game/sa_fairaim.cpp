// [sa] See sa_fairaim.h. The wrap hides the target player's vehicle pointer (ped +0x5CC) from CWeapon::TargetWeaponRangeMultiplier while
// the in-vehicle flag (ped +0x4A4 bit 8) is clear, and puts the pointer back on every way out of the call (also a checkpoint unwind).
#include "game/sa_fairaim.h"

#include "game/sa_addr.h"
#include "game/sa_guest.h"
#include "core/guest/hook.h"
#include "settings/settings.h"
#include "util/settings_rows.h"

#include <atomic>

namespace gtasa::fairaim
{
    namespace
    {
        namespace n = gtasa::addr::net;
        std::atomic<bool> g_on{false};
        PS2Runtime::RecompiledFunction g_orig = nullptr;

        // a ped of type 0 or 1 (CPed::IsPlayer, 0x19CC40: the player, player 2 in co-op, a remote player's ped in multiplayer)
        bool isPlayerPed(uint32_t ped)
        {
            if ((static_cast<uint32_t>(sa_guest::rd8(ped + n::kEntType)) & n::kEntTypeMask) != n::kEntPed)
                return false;
            return sa_guest::rd32(ped + n::kPedType) <= 1u;
        }

        // Puts a value into a guest word for its lifetime and the old one back after.
        struct Hidden
        {
            uint32_t addr = 0, old = 0;
            void hide(uint32_t a)
            {
                addr = a, old = sa_guest::rd32(a);
                sa_guest::wr32(a, 0);
            }
            ~Hidden()
            {
                if (addr)
                    sa_guest::wr32(addr, old);
            }
        };

        // CWeapon::TargetWeaponRangeMultiplier(a0 target, a1 shooter)
        PS2_GUEST_CC void targetRangeHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            Hidden h;
            const uint32_t target = getRegU32(ctx, 4);
            // ctx->pc != the entry: the call goes on after a pause (an unwind); the pointer was restored then and the part left runs
            // after the read of it
            if (g_on.load(std::memory_order_relaxed) && ctx->pc == addr::net::kFnTargetRangeMult && target && sa_guest::inRam(target, 0x600) &&
                isPlayerPed(target) && !(sa_guest::rd32(target + n::kPedFlags) & n::kPedInVehicle) && sa_guest::rd32(target + n::kPedVehicle))
                h.hide(target + n::kPedVehicle);
            g_orig(rdram, ctx, runtime);
        }
    }

    void registerSettings()
    {
        const settings::Rows rows{"Game", "Aiming"};
        rows.toggle("game.fair_aim", "Fair enemy aim on foot",
                    "After you get out of a car, enemies aim like they do when you never drove. Off is the PS2.",
                    0, "SA_FAIR_AIM", [](int v) { g_on.store(v != 0); });
    }

    void install(PS2Runtime &runtime)
    {
        g_on.store(settings::value("game.fair_aim") != 0);
        core::hook::replace(runtime, n::kFnTargetRangeMult, &targetRangeHook, g_orig, "fairaim");
    }
}

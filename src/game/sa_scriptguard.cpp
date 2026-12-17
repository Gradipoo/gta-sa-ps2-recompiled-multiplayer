// [sa] Script guard: see sa_scriptguard.h.
//
// How such an object comes about: 00D9 / 03C0 (the car a person is in) make a handle of "no vehicle", a number far outside the
// pool (0xFFEA1100 here), and the pools' GetAt does not look at the pool's size: it gives back a pointer to the first pages of
// memory, which is not null. Three steps:
// 1. GetAt of the ped, vehicle and object pools answers "nothing there" (null) for a slot the pool does not have. Every command
//    (and every other caller) that copes with an object that is gone copes with this too: IS_CAR_DEAD says yes, and so on.
// 2. A command that takes such a handle, does not look (CommandInfo::nullSafe, read from the game's own code) and is no question is
//    skipped before it runs: half done it would leave the missing object in the person's task or the audio engine.
// 3. What still calls through a missing object: ProcessOneCommand(script) 0x1FA870 reads a command's id and calls the handler of
//    its group; 0 = go on with the next command. The hook notes the registers at its start. When the runtime is about to jump to
//    an address without a function while that command is still running (same stack, the frame with its return address is there),
//    the registers go back to what they were, the script goes on behind the command. Nothing else is caught: a missing target
//    outside a script command ends the thread and is reported as before.
#include "game/sa_scriptguard.h"
#include "game/sa_addr.h" // game addresses (SLUS_209.46)
#include "game/sa_cleo.h" // commandBytes
#include "game/sa_diag.h" // plugin health (docs/REPORTING.md)
#include "game/sa_guest.h" // guest RAM view (rd32 / inRam)
#include "game/sa_hook.h" // sa_hook::replace
#include "game/sa_trainer.h" // heldOnMission
#include "util/env.h" // environment switches: the one parser (docs/HELPERS.md)
#include "util/strfmt.h" // sa_str::fmt

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ps2_control.h"
#include "runtime/ps2_missing_target.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

namespace gtasa::scriptguard
{
    namespace
    {
        using ::gtasa::addr::kFnProcessOneCommand, ::gtasa::addr::kScriptSpace;
        using sa_guest::rd32, sa_guest::rd8, sa_guest::inRam;
        constexpr uint32_t kFrame = 0x220u, kFrameRa = 0x90u; // ProcessOneCommand's stack frame and where its return address is
        constexpr uint32_t kMostStack = 0x8000u;              // a command's own calls stay well within this
        constexpr uint32_t kName = 0x08u, kIp = 0x14u, kLocals = 0x3Cu, kIsMission = 0xDCu; // CRunningScript (sa_cleo.cpp)
        constexpr int kKeptGpr[] = {16, 17, 18, 19, 20, 21, 22, 23, 28, 29, 30, 31}; // $s0-$s7, $gp, $sp, $fp, $ra
        constexpr int kFirstKeptFpr = 20;                                            // $f20-$f31

        PS2Runtime::RecompiledFunction g_orig = nullptr;
        std::atomic<uint32_t> g_skipped{0}, g_lastId{0}, g_lastSource{0}, g_noSlot{0};

        // ---- 1. the pools' GetAt (0x1FFBB0 ped, 0x1FFB70 vehicle, 0x1FFB30 object), with the size looked at ----
        template <uint32_t Size>
        PS2_GUEST_CC void getAtHook(uint8_t *, R5900Context *ctx, PS2Runtime *)
        {
            const uint32_t pool = GPR_U32(ctx, 4), handle = GPR_U32(ctx, 5), slot = handle >> 8;
            uint32_t found = 0;
            if (slot < rd32(pool + 8))
                found = rd8(rd32(pool + 4) + slot) == (handle & 0xFFu) ? rd32(pool) + slot * Size : 0u;
            else if (handle != 0xFFFFFFFFu)
                g_noSlot.fetch_add(1, std::memory_order_relaxed);
            SET_GPR_U32(ctx, 2, found);
            ctx->pc = GPR_U32(ctx, 31);
        }

        // ---- 2. a handle no pool can have, in a command that would not look ----
        std::array<const char *, 0x0A4Au> g_blind{};
        bool g_blindReady = false;
        // the command at `ip` has one; only plain operands are read (numbers and variables, no array elements)
        bool deadHandle(const uint8_t *rdram, uint32_t script, uint32_t ip, const char *kinds)
        {
            uint32_t p = ip + 2;
            auto raw = [&](uint32_t n) {
                uint32_t v = 0; // an array's or a text's 6 or 8 bytes are only passed over
                if (n <= sizeof v && inRam(p, 4u))
                    std::memcpy(&v, rdram + p, n);
                p += n;
                return v;
            };
            for (; *kinds; ++kinds)
            {
                const uint32_t type = raw(1);
                uint32_t v = 0xFFFFFFFFu;
                switch (type)
                {
                case 1: v = raw(4); break;
                case 2: v = rd32(kScriptSpace + raw(2)); break;
                case 3: v = raw(2); v = rd32((rd8(script + kIsMission) ? addr::kMissionLocals : script + kLocals) + 4u * v); break;
                case 4: raw(1); break; // too small for a handle
                case 5: raw(2); break;
                case 6: raw(4); break;
                case 7: case 8: raw(6); break;
                case 9: raw(8); break;
                default: return false;
                }
                const uint32_t pool = *kinds == 'c' ? addr::kPedPoolPtr : *kinds == 'v' ? addr::kVehPoolPtr : *kinds == 'j' ? addr::kObjPoolPtr : 0u;
                if (pool && v != 0xFFFFFFFFu && (v >> 8) >= rd32(rd32(pool) + 8))
                    return true;
            }
            return false;
        }

        struct Command // the one running now (game thread)
        {
            bool running = false;
            uint32_t script = 0, ip = 0, sp = 0, ra = 0;
            __m128i gpr[std::size(kKeptGpr)]{};
            float fpr[32 - kFirstKeptFpr] = {};
        } g_now;

        // the script goes on behind the command (also when its handler had not read all operands yet); one line in the log.
        // false: there is no known command at `ip` (a script that runs through garbage is not helped by going on)
        bool skipped(const uint8_t *rdram, uint32_t script, uint32_t ip, uint32_t target, uint32_t source, const std::string &callers)
        {
            uint16_t id = 0;
            uint32_t len = 0;
            if (inRam(ip, 0x100u))
            {
                const std::vector<uint8_t> code(rdram + ip, rdram + ip + 0x100u);
                std::memcpy(&id, code.data(), 2);
                id &= 0x7FFFu;
                len = cleo::commandBytes(code);
            }
            if (!len)
                return false;
            sa_guest::wr32(script + kIp, ip + len);
            g_lastId = id;
            g_lastSource = source;
            if (g_skipped.fetch_add(1) >= 16)
                return true;
            char name[9] = {};
            std::memcpy(name, rdram + script + kName, 8);
            std::fprintf(stderr, "[sa-scriptguard] script \"%s\" at %u: command %04X uses an object that does not exist%s: skipped\n", name, ip - kScriptSpace, id,
                         source ? sa_str::fmt<256>(" (call to 0x%x at 0x%x, callers%s)", target, source, callers.c_str()).c_str() : "");
            gtasa::diag::health::note("scriptguard", sa_str::fmt<128>("command %04X on an object that does not exist, skipped", id));
            return true;
        }

        PS2_GUEST_CC void commandHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc != kFnProcessOneCommand) // the scheduler comes back to the middle of it after a checkpoint
                return g_orig(rdram, ctx, runtime);
            if (const uint32_t onMission = gtasa::trainer::heldOnMission())
                sa_guest::wr32(onMission, 1u); // a trainer mission is being taken back: no other one starts
            Command &c = g_now;
            c.script = GPR_U32(ctx, 4);
            c.ip = rd32(c.script + kIp);
            c.sp = GPR_U32(ctx, 29);
            c.ra = GPR_U32(ctx, 31);
            if (!g_blindReady && cleo::commandsKnown())
            {
                g_blindReady = true;
                for (size_t id = 0; id < g_blind.size(); ++id)
                    g_blind[id] = cleo::blindObjectKinds(static_cast<uint16_t>(id));
            }
            if (inRam(c.ip, 0x100u))
            {
                const uint32_t id = (rdram[c.ip] | rdram[c.ip + 1] << 8) & 0x7FFFu;
                if (id < g_blind.size() && g_blind[id] && deadHandle(rdram, c.script, c.ip, g_blind[id]) &&
                    skipped(rdram, c.script, c.ip, 0u, 0u, ""))
                {
                    c.running = false;
                    SET_GPR_U32(ctx, 2, 0u); // the next command
                    ctx->pc = c.ra;
                    return;
                }
            }
            for (size_t i = 0; i < std::size(kKeptGpr); ++i)
                c.gpr[i] = ctx->r[kKeptGpr[i]];
            std::copy(ctx->f + kFirstKeptFpr, ctx->f + 32, c.fpr);
            c.running = true;
            const uint32_t ra = c.ra;
            g_orig(rdram, ctx, runtime);
            if (ctx->pc == ra)
                c.running = false;
        }

        bool missingTarget(uint8_t *rdram, R5900Context *ctx, uint32_t target, uint32_t source)
        {
            Command &c = g_now;
            const uint32_t sp = GPR_U32(ctx, 29);
            if (!c.running || sp > c.sp - kFrame || c.sp - sp > kMostStack || rd32(c.sp - kFrame + kFrameRa) != c.ra || !inRam(c.script, 0xE0u))
                return false;
            c.running = false;
            std::string callers; // the first words on the stack that point into code
            for (uint32_t a = sp, n = 0; a < c.sp - kFrame && n < 6; a += 8u)
                if (const uint32_t w = rd32(a); w > g_ps2RecompiledFunctionTableBase && w < g_ps2RecompiledFunctionTableEnd && !(w & 3u))
                    callers += sa_str::fmt<16>(" %x", w), ++n;
            if (!skipped(rdram, c.script, c.ip, target, source, callers))
                return false;
            for (size_t i = 0; i < std::size(kKeptGpr); ++i)
                ctx->r[kKeptGpr[i]] = c.gpr[i];
            std::copy(std::begin(c.fpr), std::end(c.fpr), ctx->f + kFirstKeptFpr);
            SET_GPR_U32(ctx, 2, 0u); // the next command
            ctx->pc = c.ra;
            return true;
        }
    }

    void install(PS2Runtime &runtime)
    {
        const bool on = sa_env::defaultOn("SA_SCRIPT_GUARD");
        gtasa::diag::health::add("scriptguard", "script commands on an object that does not exist are skipped (SA_SCRIPT_GUARD=0: off)", on);
        const bool hooked = on && sa_hook::replace(runtime, kFnProcessOneCommand, &commandHook, g_orig, "scriptguard", "scriptguard");
        if (hooked)
        {
            namespace at = gtasa::addr::byfile::cleo_arity;
            ps2x::setMissingTargetHook(&missingTarget);
            static PS2Runtime::RecompiledFunction own[3]; // never called: the hooks are the whole function
            sa_hook::replace(runtime, at::kPed, &getAtHook<0x810u>, own[0], "scriptguard", "scriptguard");
            sa_hook::replace(runtime, at::kVeh, &getAtHook<0xA80u>, own[1], "scriptguard", "scriptguard");
            sa_hook::replace(runtime, at::kObj, &getAtHook<0x19Cu>, own[2], "scriptguard", "scriptguard");
        }
        // scriptguard -> counters
        ps2control::addCommand("scriptguard", [hooked](const std::string &, ps2control::Reply reply) {
            reply(sa_str::fmt<128>("ok on=%d skipped=%u last_command=%04X last_source=0x%x no_slot=%u", hooked ? 1 : 0, g_skipped.load(), g_lastId.load(), g_lastSource.load(), g_noSlot.load()));
        });
    }
}

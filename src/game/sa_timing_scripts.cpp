// [sa] What the mission scripts count per FRAME, at frame rates above 30 fps (SLUS_209.46 v1.03).
//
// A script loop is "WAIT 0, do something": one pass per game frame. Most scripts multiply by the frame's time or use the
// game clock, but some just add a constant per pass, made for the PS2's 30 fps. Found by walking the loops of all 151
// missions and all streamed scripts (docs/PS2RECOMP_PATCHES.md has the list). The one players met first: Supply Lines (ZERO2)
// takes 45 of 360000 units of fuel per pass while the plane moves, so a full tank is 267 s at 30 fps, but 133 s at 60
// and 67 s at 120: the mission cannot be finished.
//
// Below the 30 fps step (50/30):
// - the listed instructions (sa_timing_scripts_core.h: kFixes) count for the frame's part of a 30 fps frame; whole-number
//   ones run in every 30 fps frame only. 0x1FAF00 handles these opcodes; the instruction is done here instead.
// - the arcade games and the gym machines (kPrograms), which move everything by constants, run 30 times a game second
//   (0x1FA720 = CRunningScript::Process). The arcade games draw with script sprites, which CTheScripts::Process (0x1F9DD0)
//   clears in every frame: in the frames between, the clearing is left out, so the last picture stays.
// - SLIDE_OBJECT (034E) and ROTATE_OBJECT (034D: doors, gates, lifts) move by their speed per call: the speed is scaled.
//   A turn of 90 degrees or more per call sets the object at once and stays as it is.
// Running all scripts 30 times a second instead was rejected: markers, coronas and texts are drawn per pass (they would
// flicker), and cameras and objects that scripts move with the frame's time would judder.
// Nothing changes at a step of 50/30 or more. SA_TIMING_SCRIPTS=0: as is. `timing scripts [0|1|reset]`: switch live / the numbers.
#include "game/sa_timing.h"
#include "game/sa_addr.h" // game addresses (SLUS_209.46)
#include "game/sa_guest.h"
#include "game/sa_timing_engine_core.h"
#include "game/sa_timing_scripts_core.h"
#include "util/env.h" // environment switches: the one parser (docs/HELPERS.md)
#include "util/strfmt.h" // sa_str::fmt

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"

#include <cstdio>
#include <string>
#include <unordered_map>

namespace gtasa::timing
{
    namespace
    {
        using sa_guest::rd32, sa_guest::rd8, sa_guest::rdf, sa_guest::wr8, sa_guest::wrf;
        using addr::worldrender::quicksave::kScriptExternal, addr::worldrender::quicksave::kScriptMission;
        constexpr float kRefStep = 50.0f / 30.0f; // the PS2's 30 fps frame (ms_fTimeStep of 1 = 20 ms)
        constexpr float kSnapDegrees = 90.0f;     // 034D with this much per call sets the angle at once
        // CRunningScript
        constexpr uint32_t kBase = 0x10u, kIp = 0x14u, kLocals = 0x3Cu;
        // the opcodes of kFixes that subtract / multiply; the others add
        constexpr bool subtracts(uint32_t op) { return op == 0x0Du || op == 0x0Fu || op == 0x63u || op == 0x65u; }
        constexpr bool multiplies(uint32_t op) { return op == 0x11u || op == 0x13u; }

        PS2Runtime::RecompiledFunction g_origCommand = nullptr, g_origScript = nullptr, g_origAll = nullptr, g_origObject = nullptr;
        bool g_on = true;
        bool g_drawn = false; // a program that draws its own picture ran in the last pass over the scripts
        Ps2FrameTick g_tick;
        std::unordered_multimap<uint32_t, const scripts::Fix *> g_fixes; // by place and opcode
        uint32_t g_scaled = 0, g_ticks = 0, g_kept = 0, g_runs = 0, g_rests = 0, g_moves = 0;

        uint32_t fixKey(uint32_t at, uint32_t op) { return at << 16 | op; }

        // how much of a 30 fps frame this frame is (1: nothing to correct)
        float fraction()
        {
            const float s = rdf(addr::kTimerTimeStep);
            return !g_on || !(s > 0.0f) || s >= kRefStep * 0.999f ? 1.0f : s / kRefStep;
        }

        bool ps2FrameDue() { return g_tick.due(rd32(addr::kFrameCounter), fraction()); }

        // which program a script is
        uint32_t programOf(uint32_t script)
        {
            const uint32_t base = rd32(script + kBase);
            uint32_t h = 2166136261u;
            for (uint32_t i = 0; i < 64u; ++i)
                h = (h ^ static_cast<uint8_t>(rd8(base + i))) * 16777619u;
            return h;
        }

        // a 16 / 32-bit value of the script's bytes (any alignment)
        uint32_t code16(uint32_t a) { return static_cast<uint32_t>(rd8(a)) | static_cast<uint32_t>(rd8(a + 1u)) << 8; }
        uint32_t code32(uint32_t a) { return code16(a) | code16(a + 2u) << 16; }

        uint32_t localVar(uint32_t script, uint32_t index)
        {
            return (rd8(script + kScriptMission) ? addr::kMissionLocals : script + kLocals) + index * 4u;
        }

        // The operand at `ip` (moved past it): the address of a variable, or 0 and the value of a constant. False: a kind
        // that none of the listed instructions has.
        bool operand(uint32_t script, uint32_t &ip, uint32_t &var, float &value)
        {
            const int type = rd8(ip++);
            var = 0;
            switch (type)
            {
            case 2: // global variable
            case 3: // local variable
                var = type == 2 ? addr::kScriptSpace + code16(ip) : localVar(script, code16(ip));
                ip += 2u;
                return true;
            case 8: // local array: first element, index variable, element count and kind (bit 15: the index is a global)
            {
                const uint32_t index = code16(ip + 2u);
                const uint32_t i = rd32(code16(ip + 4u) & 0x8000u ? addr::kScriptSpace + index : localVar(script, index));
                var = localVar(script, code16(ip) + i);
                ip += 6u;
                return true;
            }
            case 4: // whole numbers: 1 / 2 bytes (only counted, kTick)
                ip += 1u;
                return true;
            case 5:
                ip += 2u;
                return true;
            case 6: // float
                value = sa_guest::asFloat(code32(ip));
                ip += 4u;
                return true;
            default:
                return false;
            }
        }

        // one listed instruction for `r` of a 30 fps frame; false: not possible, the game does it
        bool runFix(uint32_t script, const scripts::Fix &fix, float r)
        {
            uint32_t ip = rd32(script + kIp), dst = 0, src = 0;
            float unused = 0.0f, c = 0.0f;
            if (!operand(script, ip, dst, unused) || !dst || !operand(script, ip, src, c))
                return false;
            if (fix.kind == scripts::kTick)
            {
                if (ps2FrameDue())
                {
                    ++g_ticks;
                    return false;
                }
                ++g_kept;
            }
            else
            {
                const float by = scripts::perFrame(fix.kind, src ? rdf(src) : c, r), x = rdf(dst);
                wrf(dst, multiplies(fix.op) ? x * by : subtracts(fix.op) ? x - by : x + by);
                ++g_scaled;
            }
            sa_guest::wr32(script + kIp, ip);
            return true;
        }

        void leave(R5900Context *ctx) // return 0 (go on with the next instruction / script) without running the game's function
        {
            setReturnU32(ctx, 0u);
            ctx->pc = GPR_U32(ctx, 31);
        }

        // 0x1FAF00 (script, id): the commands 0 - 99; the script's ip is past the opcode
        PS2_GUEST_CC void command(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t op = GPR_U32(ctx, 5);
            if (op >= 0x08u && op <= 0x65u && (op <= 0x13u || op >= 0x59u))
            {
                const float r = fraction();
                const uint32_t script = GPR_U32(ctx, 4) & PS2_RAM_MASK;
                if (r < 1.0f && (rd8(script + kScriptMission) || rd8(script + kScriptExternal)))
                {
                    const uint32_t at = rd32(script + kIp) - 2u - rd32(script + kBase);
                    if (at < 0x10000u)
                        for (auto [it, end] = g_fixes.equal_range(fixKey(at, op)); it != end; ++it)
                            if (it->second->program == programOf(script) && runFix(script, *it->second, r))
                                return leave(ctx);
                }
            }
            g_origCommand(rdram, ctx, runtime);
        }

        // 0x1FA720 CRunningScript::Process(script)
        PS2_GUEST_CC void oneScript(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t script = GPR_U32(ctx, 4) & PS2_RAM_MASK;
            if (g_on && (rd8(script + kScriptMission) || rd8(script + kScriptExternal)))
            {
                const uint32_t program = programOf(script);
                for (const scripts::Program &p : scripts::kPrograms)
                    if (p.program == program)
                    {
                        g_drawn |= p.draws;
                        // a mission that is being ended (the player died, the trainer's "fail") is dealt with in this very frame
                        if (!ps2FrameDue() && !rd8(addr::kFailMission))
                        {
                            ++g_rests;
                            return leave(ctx);
                        }
                        ++g_runs;
                        break;
                    }
            }
            g_origScript(rdram, ctx, runtime);
        }

        // 0x1F9DD0 CTheScripts::Process()
        PS2_GUEST_CC void allScripts(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const int texts = rd8(addr::kScriptTexts);
            const bool keep = g_drawn && texts && !ps2FrameDue() && !rd8(addr::kFailMission);
            g_drawn = false;
            if (!keep)
                return g_origAll(rdram, ctx, runtime);
            // 0 = no script draws: the sprites and texts of the last pass are not cleared. Put back on every way out (a
            // dispatcher transfer is an exception), unless a script has set it meanwhile
            struct Restore
            {
                int texts;
                ~Restore()
                {
                    if (!rd8(addr::kScriptTexts))
                        wr8(addr::kScriptTexts, static_cast<uint8_t>(texts));
                }
            } restore{texts};
            wr8(addr::kScriptTexts, 0u);
            g_origAll(rdram, ctx, runtime);
        }

        // 0x1FFB30 the object of a handle; 034E and 034D ask for theirs before they read their speeds
        PS2_GUEST_CC void objectOf(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t ra = GPR_U32(ctx, 31);
            if (ra == addr::kSlideObjectRa || ra == addr::kRotateObjectRa)
                if (const float r = fraction(); r < 1.0f)
                {
                    const bool slide = ra == addr::kSlideObjectRa;
                    for (uint32_t p = slide ? 4u : 2u; p <= (slide ? 6u : 2u); ++p)
                    {
                        const uint32_t at = addr::byfile::cleo_arity::kParams + p * 4u;
                        if (const float v = rdf(at); slide || std::fabs(v) < kSnapDegrees)
                            wrf(at, v * r);
                    }
                    ++g_moves;
                }
            g_origObject(rdram, ctx, runtime);
        }
    }

    std::string scriptsCommand(const std::string &args)
    {
        if (args == "0" || args == "1")
            g_on = args == "1";
        const std::string r = sa_str::fmt("ok scripts=%d hooked=%d%d%d%d scaled=%u ticks=%u kept=%u runs=%u rests=%u moves=%u", g_on ? 1 : 0,
                                          g_origCommand ? 1 : 0, g_origScript ? 1 : 0, g_origAll ? 1 : 0, g_origObject ? 1 : 0, g_scaled,
                                          g_ticks, g_kept, g_runs, g_rests, g_moves);
        if (args == "reset")
            g_scaled = g_ticks = g_kept = g_runs = g_rests = g_moves = 0;
        return r;
    }

    void installScriptsFix(PS2Runtime &runtime)
    {
        g_on = sa_env::defaultOn("SA_TIMING_SCRIPTS");
        for (const scripts::Fix &f : scripts::kFixes)
            g_fixes.emplace(fixKey(f.at, f.op), &f);
        const bool ok = hookIfFound(runtime, addr::kFnScriptCmdGroup0, g_origCommand, &command) &
                        hookIfFound(runtime, addr::kFnScriptProcess, g_origScript, &oneScript) &
                        hookIfFound(runtime, addr::kFnScriptsProcess, g_origAll, &allScripts) &
                        hookIfFound(runtime, addr::byfile::cleo_arity::kObj, g_origObject, &objectOf);
        std::fprintf(stderr, "[timing] script counters below the 30 fps step: %s\n", g_on && ok ? "on" : "off (SA_TIMING_SCRIPTS=0 or not found)");
    }
}

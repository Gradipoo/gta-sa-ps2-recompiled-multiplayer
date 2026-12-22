// [sa] What the native versions of game functions share (sa_ee_native.cpp, sa_ee_scene.cpp): running them next to the game's own code and
// comparing (SA_EE_VERIFY=1), and the rows of a RenderWare matrix product. Game thread.
#pragma once

#include <string>

#include "core/guest/hook.h"
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"

#include <chrono>
#include <cstdint>

namespace gtasa::eenative
{
    extern bool g_verify; // SA_EE_VERIFY=1
    // Each native version may be switched while the game runs (`natives <name> on|off`, control channel), to measure both at one spot
    struct Switches
    {
        bool touch = true;   // triangles a sphere cannot touch, four at a time (SA_COL_TOUCH)
        bool frames = true;  // RenderWare's frame hierarchy update (SA_FRAMES_NATIVE)
        bool visible = true; // on screen / behind an occluder (SA_VISIBLE_NATIVE)
        bool packets = true; // room in the packet under construction (SA_PACKETS_NATIVE)
        bool particles = true; // an effect's particles, moved and drawn (SA_PARTICLES_NATIVE)
        bool node = true;    // one association's node of the animation blend, 0x105BA0 with the slerp and the sine (SA_ANIM_NODE_NATIVE)
        bool blend = true;   // the blend's loop over its nodes, 0x103080 (SA_ANIM_BLEND_NATIVE)
    };
    extern Switches g_switches;
    extern bool g_time; // `natives time on|off`: each call takes one of the two versions at random and is timed, `natives` prints the averages

    // Registers the two versions may leave different, because no caller reads them before writing them (docs/PERFORMANCE.md "What a native
    // version leaves behind")
    enum class Dead
    {
        Nothing,
        Vu,       // VU0's own, but for vf3 (the sphere program takes it over) and vi1
        Call,     // .. and the registers a call may change; v0 is the result
        CallVoid, // .. v0 too
    };

    struct Check
    {
        const char *name;
        Dead dead = Dead::Nothing;
        uint64_t runs = 0, differed = 0, whole = 0; // whole: of them with all memory compared
        uint32_t wholeShown = 0;                    // lines written for a difference that all of memory showed
        double wholeUntil = 0.0;
        // `natives status`: is the hook in the function table (the result of core::hook::replace), how often the game called it, how often the
        // C++ version did the call (outside SA_EE_VERIFY=1; there `runs` are the calls it did)
        bool installed = false;
        uint64_t entered = 0, native = 0;
        double pause = 10.0; // between two of those, in lengths of the last one

        struct Time
        {
            uint64_t calls = 0, ns = 0;
        } times[2]; // [1]: ours

        void note(R5900Context &ours, const R5900Context &game, bool memoryDiffers, uint32_t address, uint32_t where = 0u);
    };

    // One call under g_time: which version it takes, and its time
    class Turn
    {
    public:
        Turn(Check &check, PS2Runtime *runtime);
        ~Turn();
        Turn(const Turn &) = delete;
        Turn &operator=(const Turn &) = delete;
        const bool ours;

    private:
        core::hook::CheckpointDefer m_defer; // else the game's version stops for the scheduler half way and ends outside the measurement
        Check &m_check;
        std::chrono::steady_clock::time_point m_began;
    };

    using Ours = bool (*)(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime); // false: nothing done, the game's code has to run

    // Runs `ours`, keeps its result, puts everything back, runs the game's function and compares. The game's result stays.
    // `out` .. + `bytes` and `out2` .. + `bytes2`: the memory the function may write
    void verify(Check &check, PS2Runtime::RecompiledFunction game, uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint8_t *out, uint32_t bytes,
                uint8_t *out2, uint32_t bytes2, Ours ours);
    // The same with all of memory and the scratchpad compared, except the stack below $sp. Slow: it runs only when check.pause times as
    // long as the last one took has passed. Run with PS2X_IOP_RPC_ASYNC=0: the sound driver's replies else come from another thread meanwhile.
    // False: not this time (nothing has run).
    bool verifyWhole(Check &check, PS2Runtime::RecompiledFunction game, uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, Ours ours);

    // The RenderWare matrix product (0x335168), without the registers: those are in `rows` for leave()
    struct ProductRows
    {
        __m128 a[4], b[4], product[4], acc;
        uint64_t flags, flagsA;
    };
    // out = a x b (guest addresses); false: a number that needs the PS2's own rules, nothing done
    bool multiplyRows(uint8_t *rdram, const R5900Context *ctx, uint32_t out, uint32_t a, uint32_t b, ProductRows &rows);
    void leaveProduct(R5900Context *ctx, const ProductRows &rows); // VU0's registers as the function leaves them

    void installScene(PS2Runtime &runtime); // sa_ee_scene.cpp
    std::string sceneNeedsStart(bool node, bool blend); // sa_ee_scene.cpp: "" or which animation piece needs its start switch
    std::string sceneStatus();              // sa_ee_scene.cpp: for each piece of this file whether it is installed, its calls, and why the animation pieces gave up
}

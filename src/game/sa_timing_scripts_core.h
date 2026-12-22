// [sa] What the mission scripts count per frame (sa_timing_scripts.cpp), free of the runtime: tests/engine_tick
#pragma once
#include <cmath>
#include <cstdint>

namespace gtasa::timing::scripts
{
    enum Kind : uint8_t
    {
        kRate, // x += c: so much per 30 fps frame
        kKeep, // x *= c: keeps that part of itself per 30 fps frame
        kEase, // x *= c, x being the way still to go: goes that part of it per 30 fps frame
        kTick, // whole steps (int counters, floats compared with ==): only in every 30 fps frame
    };

    // The constant `c` of an instruction made for 30 runs a second, for a frame of `r` such frames (r = 1: c itself)
    inline float perFrame(Kind kind, float c, float r)
    {
        switch (kind)
        {
        case kRate: return c * r;
        case kKeep: return c > 0.0f ? std::pow(c, r) : c;
        case kEase: return c > 0.0f && c < 1.0f ? 1.0f - std::pow(1.0f - c, r) : c;
        default: return c;
        }
    }

    // The instructions: the program (FNV-1a of its first 64 bytes: a changed or other script never matches), the place in
    // it, the opcode there. Sorted by nothing: sa_timing_scripts.cpp builds its own index.
    struct Fix
    {
        uint32_t program;
        uint16_t at, op;
        Kind kind;
    };
    constexpr Fix kFixes[] = {
        // ZERO2: Supply Lines: fuel
        {0xFE404BADu, 2942, 0x0F, kRate}, {0xFE404BADu, 7182, 0x0F, kRate},
        // PLCHUTE: steering in free fall and at the parachute
        {0xC3E55E5Cu, 996, 0x5B, kRate}, {0xC3E55E5Cu, 1022, 0x63, kRate}, {0xC3E55E5Cu, 1128, 0x5B, kRate},
        {0xC3E55E5Cu, 3238, 0x5B, kRate}, {0xC3E55E5Cu, 3264, 0x63, kRate}, {0xC3E55E5Cu, 3472, 0x5F, kRate},
        {0xC3E55E5Cu, 3785, 0x5F, kRate}, {0xC3E55E5Cu, 3944, 0x5F, kRate}, {0xC3E55E5Cu, 4092, 0x5F, kRate},
        // PARACH: the other people's parachute
        {0x10116D90u, 1564, 0x5D, kRate}, {0x10116D90u, 1652, 0x65, kRate}, {0x10116D90u, 1756, 0x5D, kRate},
        {0x10116D90u, 3900, 0x5D, kRate}, {0x10116D90u, 3988, 0x65, kRate},
        {0x10116D90u, 1702, 0x13, kKeep}, {0x10116D90u, 1868, 0x13, kKeep}, {0x10116D90u, 4038, 0x13, kKeep},
        {0x10116D90u, 1986, 0x11, kEase}, {0x10116D90u, 2022, 0x11, kEase}, {0x10116D90u, 4606, 0x11, kEase},
        {0x10116D90u, 4642, 0x11, kEase},
        // CRANE2: camera of the crane
        {0x146618CDu, 5415, 0x59, kRate}, {0x146618CDu, 5423, 0x59, kRate}, {0x146618CDu, 5431, 0x59, kRate},
        {0x146618CDu, 5516, 0x13, kEase}, {0x146618CDu, 5526, 0x13, kEase}, {0x146618CDu, 5536, 0x13, kEase},
        // POOL2: pool: shot, ball damping, spin
        {0x780A7628u, 17837, 0x5B, kRate}, {0x780A7628u, 17866, 0x0B, kRate},
        {0x780A7628u, 26267, 0x11, kKeep}, {0x780A7628u, 26277, 0x11, kKeep}, {0x780A7628u, 26287, 0x11, kKeep},
        {0x780A7628u, 26440, 0x13, kKeep}, {0x780A7628u, 26450, 0x13, kKeep},
        // GUNS1: noise meter
        {0xF3698686u, 17158, 0x5B, kRate},
        {0xF3698686u, 17166, 0x13, kKeep},
        // BURGJB: burglary: noise meter
        {0xE4129294u, 6713, 0x5D, kRate},
        {0xE4129294u, 6721, 0x13, kKeep},
        // CAT2
        {0x9698DBD7u, 6633, 0x0B, kRate},
        // CAT3
        {0x86F8A6B2u, 10475, 0x0B, kRate}, {0x86F8A6B2u, 10513, 0x0F, kRate},
        // WUZI2
        {0x22FCBF7Bu, 3326, 0x0D, kRate}, {0x22FCBF7Bu, 3605, 0x09, kRate},
        // STEAL1
        {0xA12BD613u, 4252, 0x09, kRate}, {0xA12BD613u, 4290, 0x0D, kRate},
        // TORENO2
        {0x6E52CBEDu, 8073, 0x0B, kRate},
        // BCESAR2
        {0xC80D0FB2u, 4252, 0x0F, kRate}, {0xC80D0FB2u, 4290, 0x0B, kRate},
        // CASINO3
        {0x74DD3B0Au, 3396, 0x0B, kRate}, {0x74DD3B0Au, 3424, 0x0B, kRate}, {0x74DD3B0Au, 3483, 0x0B, kRate},
        // CASINO6
        {0x6C093835u, 8040, 0x5B, kRate}, {0x6C093835u, 8048, 0x5B, kRate}, {0x6C093835u, 8088, 0x5B, kRate},
        {0x6C093835u, 8096, 0x5B, kRate}, {0x6C093835u, 8166, 0x0B, kRate}, {0x6C093835u, 8176, 0x0B, kRate},
        {0x6C093835u, 8186, 0x0B, kRate}, {0x6C093835u, 8732, 0x5B, kRate}, {0x6C093835u, 9131, 0x0F, kRate},
        // CASINO9
        {0x5731C3ACu, 1393, 0x0F, kRate}, {0x5731C3ACu, 2188, 0x0B, kRate}, {0x5731C3ACu, 2212, 0x0B, kRate},
        {0x5731C3ACu, 2799, 0x0B, kRate}, {0x5731C3ACu, 2881, 0x0F, kRate}, {0x5731C3ACu, 2891, 0x0F, kRate},
        {0x5731C3ACu, 3572, 0x0F, kRate}, {0x5731C3ACu, 3582, 0x0F, kRate}, {0x5731C3ACu, 3592, 0x0B, kRate},
        {0x5731C3ACu, 3602, 0x0F, kRate}, {0x5731C3ACu, 3891, 0x5B, kRate}, {0x5731C3ACu, 4226, 0x0B, kRate},
        {0x5731C3ACu, 4236, 0x0B, kRate}, {0x5731C3ACu, 4246, 0x0B, kRate}, {0x5731C3ACu, 4256, 0x0B, kRate},
        {0x5731C3ACu, 4266, 0x0B, kRate},
        // HEIST4
        {0x0FF25BB2u, 6442, 0x0F, kRate}, {0x0FF25BB2u, 6452, 0x0F, kRate},
        // MANSIO1
        {0x98EE60AFu, 576, 0x0F, kRate}, {0x98EE60AFu, 657, 0x0F, kRate}, {0x98EE60AFu, 741, 0x0F, kRate},
        {0x98EE60AFu, 18707, 0x0B, kRate}, {0x98EE60AFu, 18717, 0x0F, kRate}, {0x98EE60AFu, 18727, 0x0B, kRate},
        {0x98EE60AFu, 18737, 0x0B, kRate}, {0x98EE60AFu, 18974, 0x0B, kRate},
        // MANSON5
        {0x5C218768u, 4410, 0x0B, kRate}, {0x5C218768u, 4420, 0x0F, kRate}, {0x5C218768u, 4430, 0x0B, kRate},
        {0x5C218768u, 4440, 0x0F, kRate}, {0x5C218768u, 9079, 0x0F, kRate}, {0x5C218768u, 9288, 0x5B, kRate},
        {0x5C218768u, 9631, 0x5B, kRate}, {0x5C218768u, 9828, 0x0F, kRate}, {0x5C218768u, 10037, 0x5B, kRate},
        {0x5C218768u, 10380, 0x5B, kRate}, {0x5C218768u, 10575, 0x0B, kRate},
        // FINALEA
        {0x56FAA499u, 4949, 0x5B, kRate}, {0x56FAA499u, 4957, 0x5B, kRate}, {0x56FAA499u, 4965, 0x5B, kRate},
        {0x56FAA499u, 4999, 0x5B, kRate}, {0x56FAA499u, 5007, 0x5B, kRate}, {0x56FAA499u, 5015, 0x5B, kRate},
        // FINALEC
        {0xB153099Du, 13431, 0x0F, kTick}, {0xB153099Du, 13441, 0x63, kTick}, {0xB153099Du, 13449, 0x63, kTick},
        {0xB153099Du, 13457, 0x63, kTick},
        // BLOOD
        {0x2FE6079Du, 2946, 0x0B, kRate}, {0x2FE6079Du, 3051, 0x0B, kRate}, {0x2FE6079Du, 11885, 0x0B, kRate},
        // STUNT
        {0x1D645EA9u, 964, 0x0B, kRate},
        // DSKOOL: fade
        {0x489C0740u, 25728, 0x0A, kTick}, {0x489C0740u, 25812, 0x0E, kTick},
        // DESERT5: fade
        {0xAC1385A7u, 20550, 0x0A, kTick}, {0xAC1385A7u, 20634, 0x0E, kTick},
        // BOAT: fade
        {0x7696E684u, 25170, 0x08, kTick}, {0x7696E684u, 25254, 0x0C, kTick},
        // BSKOOL: fade
        {0x16107E54u, 12731, 0x0A, kTick}, {0x16107E54u, 12815, 0x0E, kTick},
        // ZERO1: fades
        {0x2DEFE927u, 7566, 0x0E, kTick}, {0x2DEFE927u, 7918, 0x0E, kTick}, {0x2DEFE927u, 8332, 0x0E, kTick},
        {0x2DEFE927u, 8550, 0x0E, kTick}, {0x2DEFE927u, 12379, 0x0E, kTick}, {0x2DEFE927u, 12674, 0x0E, kTick},
        {0x2DEFE927u, 12969, 0x0E, kTick}, {0x2DEFE927u, 13264, 0x0E, kTick},
        // CASINO1: steering frames
        {0x88984642u, 7704, 0x0A, kTick}, {0x88984642u, 7790, 0x08, kTick}, {0x88984642u, 7797, 0x0A, kTick},
    };

    // Programs that move everything they have by constants, once per pass: they run 30 times a game second as a whole.
    struct Program
    {
        uint32_t program;
        bool draws; // it draws its picture with script sprites in every pass: the last picture stays in between
    };
    constexpr Program kPrograms[] = {
        {0x986A4404u, true}, {0x2B8AC856u, true}, {0xA0A4CB94u, true}, {0x99F311B1u, true},     // the four arcade games
        {0xE54020F9u, false}, {0x73C1C647u, false}, {0xF1109679u, false}, {0x9C3E216Au, false}, // gym: bench, bike, dumbbells, treadmill
    };
}

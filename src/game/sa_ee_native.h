// [sa] Game functions that run differently on the host with the same result, for speed (sa_ee_native.cpp; docs/PERFORMANCE.md
// "Game thread").
#pragma once

class PS2Runtime;

namespace gtasa::eenative
{
    // Main thread, after the ELF is loaded and BEFORE every other hook (a hook on the same function then wraps ours).
    // SA_SELF_CALLS=0, SA_MTX_NATIVE=0, SA_COL_NATIVE=0, SA_COL_TOUCH=0, SA_FRAMES_NATIVE=0, SA_VISIBLE_NATIVE=0,
    // SA_PACKETS_NATIVE=0, SA_FAST_FUNCS=0 (SA_PARTICLES_NATIVE=1, SA_ANIM_NODE_NATIVE=1 and SA_ANIM_BLEND_NATIVE=1 turn the animation pieces ON; default off):
    // the game's own code; SA_EE_VERIFY=1: both run, differences are printed.
    void install(PS2Runtime &runtime);
}

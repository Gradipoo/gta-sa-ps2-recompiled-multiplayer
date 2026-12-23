// [sa fork] Switches for this fork's own work on top of upstream (Gradipoo/gta-sa-ps2-recompiled-multiplayer).
//
// SA_FORK_COOP: our online co-op modules (puppets, the shared world, Trash Talk, Emotes, Wingman, the co-op profile, story co-op,
// the Play online page) as they were on our own network (v7). Upstream's multiplayer is the network now; while each module moves
// onto it (plan steps 3 to 5), the old code stays in the tree, out of the build: 0. CMakeLists.txt keeps the same list of files out.
#pragma once

#ifndef SA_FORK_COOP
#define SA_FORK_COOP 0
#endif

#include "util/env.h"

namespace gtasa::fork
{
    // Upstream's multiplayer races and modes (capture the flag, the fights scripts run) are hidden at first, by the person's choice
    // (upstream merge, Dec 2026). SA_FORK_EXTRAS=1 brings them back, for trying them out.
    inline bool upstreamExtras()
    {
        static const bool on = sa_env::nonZero("SA_FORK_EXTRAS");
        return on;
    }
}

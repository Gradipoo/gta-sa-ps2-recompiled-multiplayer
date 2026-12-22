// [sa] What each mod really did in this run, judged with everything the running game knows (sa_modmgr_verdict.h + the script layers + the
// texture mods), and the file that keeps it for the launcher and the next start: <mods folder>/modresults.ini (format and reading rule:
// core/mods/mod_status.h). Written by a helper thread when an answer changed, never while nothing does; never a file inside a mod's folder.
// SA_MODS_RESULTS=0: not written and not read.
#pragma once

#include "game/sa_modmgr_verdict.h"

#include <cstdint>

namespace gtasa::modmgr::results
{
    // The mod's verdict now. Nothing known in this run yet (its scripts have not started): the last start's answer while it still holds.
    Verdict judge(const mods::ModDisc::ModReport &mod);
    // Changes when an answer may have changed without a new scan (a script stopped, the texture table is ready). Any thread.
    uint64_t revision();
    // Once per host frame (sa_modmgr_ui.cpp draw): looks at most once a second whether something changed, then hands over to the helper thread.
    void tick();
}

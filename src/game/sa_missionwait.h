// [sa] Mission scenes that wait for a spoken line (sa_missionwait.cpp): a line that never loads or never ends no longer holds the
// scene for ever, and a scene that stands still says in the log what it waits for.
#pragma once

#include <cstdint>

class PS2Runtime;

namespace gtasa::missionwait
{
    // Main thread, after the ELF is loaded. SA_MISSION_WAIT=0: off (the script waits for ever, as on the PS2). `missionwait` command.
    void install(PS2Runtime &runtime);
    // Game thread (sa_scriptguard.cpp): `script` is about to run the WAIT at `ip`.
    void atWait(uint32_t script, uint32_t ip);
}

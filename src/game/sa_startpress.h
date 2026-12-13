// [sa] The button press that starts a mission does not count inside it until it was released once (sa_startpress.cpp).
#pragma once

class PS2Runtime;

namespace gtasa::startpress
{
    // Main thread, after the trainer (it uses its game-thread frame callback). SA_START_PRESS=0: off. `startpress` command.
    void install(PS2Runtime &runtime);
}

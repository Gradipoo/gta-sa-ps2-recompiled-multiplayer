// [sa] Script guard (sa_scriptguard.cpp): a script command that calls a method of an object that does not exist is skipped. The
// game does not look in many commands (00AB SET_CAR_COORDINATES with the car of a player who is in none), and the call through
// the empty method table ended its main thread: a frozen picture ("[guest-branch:missing-target] ... source=0x1c5134").
#pragma once

class PS2Runtime;

namespace gtasa::scriptguard
{
    // Main thread, after the ELF is loaded. SA_SCRIPT_GUARD=0: off (the game stops there, as before). `scriptguard` command.
    void install(PS2Runtime &runtime);
}

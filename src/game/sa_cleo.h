// [sa] CLEO scripts (docs/CLEO.md): compiled `.cs` files in enabled mods run as extra script threads, once per game frame,
// on the game thread (the trainer's frame hook and guest job queue).
//
// The bytecode is the game's own SCM encoding. Each thread is kept on the host (instruction offset, local variables, timers,
// GOSUB stack, condition state); a command of the game is run by the game's own CRunningScript::ProcessOneCommand on a
// scratch copy of the thread with the instruction copied next to it (as `native` does, sa_script.h), then the copy is read
// back. CLEO's own commands (0A8E+) and the thread control CLEO adds (end of thread, CLEO calls, shared variables, text,
// keys, files in the mod folder) run on the host. Only commands in the table (sa_cleo_opcodes.inc) run: anything else stops
// that thread with a log line naming the mod, file and opcode. Handles, model ids, local-variable indices, jump targets
// and the operand length the game read are checked; writes to the game's global variables are refused unless the mod
// allows them; each thread has an instruction budget per frame.
// Control command: `cleo list | reload [MOD] | stop MOD[/FILE] | log [N] | shared`. SA_CLEO=0 = not installed (the scanner
// then reports .cs files as before: not loaded).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

class PS2Runtime;

namespace gtasa::cleo
{
    bool enabled();  // SA_CLEO is not "0"
    void install();  // after the trainer's hook is installed (frame callback, guest job queue) and mods::install
    // CLEO commands in a mod's main.scm (sa_cleo_scm.inc): the hook on ProcessOneCommand. After scriptguard::install.
    void installScm(PS2Runtime &runtime);

    // Scripts started on request (.csi) for the CLEO tab. Any thread.
    struct MenuItem
    {
        std::string mod, rel, title; // title: the file name without extension, '_' and '.' as spaces
        bool running = false;
    };
    std::vector<MenuItem> menuItems();
    void requestStart(const std::string &mod, const std::string &rel); // runs on the game thread at its next frame
    void requestStop(const std::string &mod, const std::string &rel);

    // [sa] for the unified menu's CLEO tab: reload all scripts, stop all running ones, "mod/file" (lower case) of every running thread
    void requestReload();
    void requestStopAll();
    std::vector<std::string> runningScripts();
    // [sa] "mod/file: reason" (mod / file lower case) of every script stopped by an error, for the Mods tab. Any thread.
    std::vector<std::string> stoppedScripts();
    // [sa] every started script of the enabled mods and what became of it ("Does this mod work?", sa_mod_results.h). Any thread;
    // scriptStatesRevision() changes with the list.
    struct ScriptState
    {
        enum State
        {
            Runs,        // running, or it ended by itself / was ended by the player
            NeedsAccess, // it writes the game's script variables and the mod may not
            Cannot,      // soon after its start it reached something only the PC game has
            Stopped      // a fault, or such a command after it had run for a while
        };
        std::string mod, rel;
        State state = Runs;
        std::string why;
        bool operator==(const ScriptState &o) const { return mod == o.mod && rel == o.rel && state == o.state && why == o.why; }
    };
    std::vector<ScriptState> scriptStates();
    uint64_t scriptStatesRevision();
    bool menuEnabled(); // the trainer menu's CLEO tab is on (SA_CLEO_MENU is not 0)

    // [sa] names (or ids) of the commands a script file needs that this version does not run, in file order, each once. Any thread.
    std::vector<std::string> missingCommands(const std::vector<uint8_t> &image);

    // [sa] bytes of the game command at the start of `code` (id and operands), 0 when not known (CLEO off, a command that reads its
    // operands itself). Game thread (sa_scriptguard.cpp).
    uint32_t commandBytes(const std::vector<uint8_t> &code);
    // [sa] the operand kinds (CommandInfo::kinds) of a command that takes a ped / vehicle / object, does not look whether it is there and
    // is no question; nullptr for every other command. Valid for good once commandsKnown(). Game thread.
    const char *blindObjectKinds(uint16_t id);
    bool commandsKnown();

}

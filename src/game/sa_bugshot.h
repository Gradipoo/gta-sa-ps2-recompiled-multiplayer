// [sa] San Andreas' half of the problem capture (F9, docs/CONTROLS.md "Bug capture"). The frame ring, the folder and the writer
// are shared with Bully (src/core/capture/problem_capture.h); what this file holds is what only San Andreas can say for
// state.txt: position, area, clock, weather, player ped / vehicle, pools and heap (`limits`), timing and perf, CLEO / Lua /
// mods, plugin health, the run log, the jitter ring (jitter_history.csv). core::host::problem* (sa_core_host.cpp) forward here.
#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace gtasa::bugshot
{
    // Any thread: state.txt's text without the control-command answers (they need the main / game thread): the crash / freeze
    // bundles' fallback (sa_diag.h).
    std::string stateText(const std::string &reason);

    // Main thread, early in main(): the stderr line ring for the log tail (SA_BUGSHOT_LOG=0: none).
    void installLog();
    // Main thread, before the control channel starts: the game-frame counter, then the shared capture's frame hook and command.
    void install();
    // F2: Keyboard & mouse > Menus > Bug capture (controls.bugshot_key); Expert > Bug capture (bugshot.*, shared).
    void registerSettings();

    // core::host::problem* (sa_core_host.cpp)
    std::string captureRootFolder();
    std::string stateHead(const std::string &reason);
    std::vector<std::string> stateCommands();
    std::string answersText(const std::vector<std::pair<std::string, std::string>> &answers);
    std::string stderrLogBlock();
    std::shared_ptr<const void> jitterSnapshot();
    std::string writeJitter(const std::shared_ptr<const void> &snapshot, const std::string &dir, long long pressNs);
    void toastSaved(const std::string &dir);
    unsigned long long countGameFrames();
}

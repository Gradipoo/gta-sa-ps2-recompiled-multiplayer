// [sa] Crash prompt (docs/PRIVACY.md, docs/REPORTING.md): nothing about a crash is sent anywhere. A crash writes its
// bundle (crashes/crash-<time>_signal/, sa_diag) as before, and the player is asked: "The game crashed. A crash log was
// saved. Open its folder?" Yes opens the folder in Finder / File Explorer / the desktop's file browser, with the log
// selected where the system can. No (or closing it) does nothing.
//
// How, right after the crash: at start the game starts a small helper, a copy of itself ("--crash-prompt-helper"), that
// waits on a pipe. The crash handler only writes "go" and the folder's path into the pipe (async-signal-safe); when the
// game dies the helper sees the end of the pipe, writes the scrubbed crash-log.txt into the folder (user name, home
// folder, disc path, IP addresses and join codes replaced, so it can be pasted on) and shows the prompt. If the helper
// could not be started, the next launch shows the prompt once for each crash not asked about yet.
//
// Off: Expert > Reports > Ask to open the crash log after a crash (diag.crash_prompt=0 in sa.ini) or SA_CRASH_PROMPT=0.
// Never in hidden test runs (PS2X_HIDDEN): the helper still writes crash-log.txt and a marker line
// "prompt skipped (hidden test run)" in the folder's .crash-prompt file, and shows nothing.
// macOS, desktop Linux and Windows. Android and iOS: nothing.
#pragma once

#include <string>

namespace gtasa::crashprompt
{
    // main(), first: when this process is the helper ("--crash-prompt-helper"), does the helper's job and returns its
    // exit code; otherwise -1 and the game starts as usual.
    int runHelperIfAsked(int argc, char **argv);
    void registerSettings(); // Expert > Reports
    // diag::startRunLog's end: starts the helper; if it cannot, notes the crash folders already there and, in the
    // fallback, asks about a crash of the last run. Returns at once.
    void start();
    // src/debug/crash.cpp, after the crash bundle: async-signal-safe. Windows: writes the log and starts the helper,
    // which shows the prompt (called from the unhandled-exception filter, not a POSIX signal).
    void onCrash();
    // the extra scrubbing on top of sa_debug::scrub: IPv4 / IPv6 addresses -> <ip>, join codes -> <code>
    std::string scrubNet(const std::string &text);
}

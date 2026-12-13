// Runs one program with text on its standard input and reads its standard output (header + spawn.cpp, standard C++ and the
// platform's process calls). For a secret that must reach a program without touching a command line, an environment variable
// or a file: curl's configuration (util/https.cpp) and `secret-tool store` (the token store). BLOCKING: a worker thread only.
// The program: an absolute path is used as it is (nothing else is tried), a plain name is searched on PATH (on Windows: the
// system's search order, which starts with the program's own folder, so give a full path for anything that matters); its standard error is discarded. No shell is involved. On Windows the arguments are quoted
// into one command line, so they must be fixed words (never user text).
#pragma once

#include <atomic>
#include <cstddef>
#include <string>
#include <vector>

namespace sa_spawn
{
    struct Output
    {
        std::string bytes;
        bool spawned = false;   // the program started
        bool tooLarge = false;  // more than maxOut bytes came: the program was killed
        bool cancelled = false; // `cancel` turned true: killed
        bool timedOut = false;  // still running after timeoutSeconds + 3: killed
        int exitCode = -1;
    };
    // `stdinText` goes in whole, then the input is closed. The caller wipes it afterwards (https.h wipe).
    Output run(const std::vector<std::string> &args, const std::string &stdinText, size_t maxOut, int timeoutSeconds, const std::atomic<bool> *cancel = nullptr);
}

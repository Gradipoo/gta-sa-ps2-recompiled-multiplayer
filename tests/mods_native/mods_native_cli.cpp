// The launcher's native mods operations (launcher/model/mods_native.h) as a command line, for tools/mods_parity_check.py:
//   mods_native_cli MODS_DIR COMMAND [ARGS...]     prints the answer's JSON on one line; a failure prints {"error": ..., "message": ...}
#include "model/mods_native.h"
#include "core/mods/mod_install.h"
#include "util/env.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

int main(int argc, char **argv)
{
    if (argc < 3)
    {
        std::fprintf(stderr, "usage: mods_native_cli MODS_DIR COMMAND [ARGS...]\n");
        return 2;
    }
    std::vector<std::string> args(argv + 2, argv + argc);
    if (args.size() == 3 && args[0] == "mark-failed") // what a phone's game writes when it cannot install _install/NAME
    {
        core::modinstall::inboxMarkFailed(argv[1], std::filesystem::path(argv[1]) / "_install" / args[1], args[2]);
        std::printf("{\"result\": \"ok\"}\n");
        return 0;
    }
    // SA_MODS_CLI_CANCEL_MB=N: Cancel is pressed once N MB were unpacked (tools/mods_bigzip_check.py)
    std::atomic<bool> cancelled{false};
    launcher::modsnative::Sink sink;
    sink.cancelled = &cancelled;
    const double cancelAt = sa_env::doubleOr("SA_MODS_CLI_CANCEL_MB", -1);
    sink.event = [&](const std::string &json) {
        const size_t at = json.find("\"bytes_done\": ");
        if (cancelAt >= 0 && at != std::string::npos && std::atof(json.c_str() + at + 14) >= cancelAt * 1048576.0)
            cancelled = true;
    };
    const auto out = launcher::modsnative::run(std::filesystem::path(argv[1]), args, cancelAt >= 0 ? &sink : nullptr);
    if (!out.ok)
    {
        std::string message; // a Windows path has backslashes: JSON needs them escaped
        for (const char c : out.errorMessage)
            message += (c == '\\' || c == '"') ? std::string("\\") + c : std::string(1, c);
        std::printf("{\"error\": \"%s\", \"message\": \"%s\"}\n", out.errorCode.c_str(), message.c_str());
        return 1;
    }
    std::printf("%s\n", out.json.c_str());
    return 0;
}

// [sa] Crash prompt: see sa_crashup.h.
#include "game/sa_crashup.h"
#include "game/sa_diag.h"
#include "debug/scrub.h"
#include "runtime/ps2_control.h"
#include "settings/settings.h"
#include "util/env.h"
#include "util/settings_rows.h"
#include "util/u8path.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <regex>
#include <string>
#include <vector>

#if defined(_WIN32)
#define SA_CP_WIN 1
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>
#elif (defined(__APPLE__) || defined(__linux__)) && !defined(__ANDROID__) && !defined(SA_IOS)
#define SA_CP_POSIX 1
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
extern char **environ;
#endif

#ifndef SA_BUILD_VERSION
#define SA_BUILD_VERSION ""
#endif
#ifndef SA_BUILD_COMMIT
#define SA_BUILD_COMMIT ""
#endif

namespace fs = std::filesystem;

namespace gtasa::crashprompt
{
    namespace
    {
        std::atomic<bool> g_on{true};
        constexpr const char *kHelperArg = "--crash-prompt-helper";
        constexpr const char *kMarker = ".crash-prompt";

        std::string readFile(const fs::path &p, size_t cap = 4u << 20)
        {
            std::ifstream in(p, std::ios::binary);
            std::string s;
            if (!in)
                return s;
            s.resize(cap);
            in.read(s.data(), static_cast<std::streamsize>(cap));
            s.resize(static_cast<size_t>(in.gcount()));
            return s;
        }

        // crash-log.txt: crash.txt, then the last 200 lines of log.txt, scrubbed
        bool writeScrubbedLog(const fs::path &dir)
        {
            const std::string crash = readFile(dir / "crash.txt");
            if (crash.empty())
                return false;
            std::string log = readFile(dir / "log.txt");
            size_t lines = 0, from = log.size();
            while (from > 0 && lines <= 200)
            {
                --from;
                if (log[from] == '\n' && from + 1 != log.size())
                    ++lines;
            }
            if (from > 0)
                ++from;
            sa_debug::ScrubRules rules = sa_debug::rulesFromEnvironment();
            std::string iso;
            {
                const fs::path ini = dir.parent_path().parent_path() / "sa.ini";
                rules.isoPaths = sa_debug::isoPathsFromIni(readFile(ini, 1u << 20));
            }
            std::string t = scrubNet(sa_debug::scrub(crash, rules));
            t += "\n---- the run log's last 200 lines ----\n";
            t += scrubNet(sa_debug::scrub(log.substr(from), rules));
            std::ofstream out(dir / "crash-log.txt", std::ios::binary);
            out << t;
            return out.good();
        }

        void marker(const fs::path &dir, const char *what)
        {
            std::ofstream(dir / kMarker, std::ios::app) << what << "\n";
        }
    }

    std::string scrubNet(const std::string &text)
    {
        static const std::regex ipv4(R"((^|[^0-9.])((25[0-5]|2[0-4]\d|1?\d?\d)(\.(25[0-5]|2[0-4]\d|1?\d?\d)){3})(?![0-9]))");
        // 3+ colons (so 12:34:56 stays), or a leading "::"
        static const std::regex ipv6(R"((^|[^0-9A-Za-z_:])([0-9A-Fa-f]{0,4}(:[0-9A-Fa-f]{0,4}){3,7}|::[0-9A-Fa-f]{1,4}(:[0-9A-Fa-f]{1,4})*)(?![0-9A-Za-z_:]))");
        static const std::regex code(R"(\b[A-HJ-NP-Z2-9]{5}-[A-HJ-NP-Z2-9]{5}\b)");
        std::string s = std::regex_replace(text, ipv4, "$1<ip>");
        s = std::regex_replace(s, ipv6, "$1<ip>");
        return std::regex_replace(s, code, "<code>");
    }

    void registerSettings()
    {
        const settings::Rows rows{"Expert", "Reports"};
        rows.toggle("diag.crash_prompt", "Ask to open the crash log after a crash",
                    "After a crash, ask whether to open the folder with the crash log. Nothing is sent anywhere (docs/PRIVACY.md).",
                    1, "SA_CRASH_PROMPT", [](int v) { g_on.store(v != 0); });
    }

#if SA_CP_POSIX || SA_CP_WIN
    namespace
    {
        const char kText[] = "The game crashed. A crash log was saved.\n\nOpen its folder?";
        const char kTitle[] = "GTA San Andreas";

        // shows the prompt; true: open the folder
        bool askOpen(const fs::path &dir);
        void openFolder(const fs::path &dir, const fs::path &file);

        // one crash folder: scrubbed log, then the prompt (or the marker in a hidden run)
        void handleCrash(const fs::path &dir, bool hidden, bool dry)
        {
            if (!fs::exists(dir / "crash.txt"))
                return;
            const bool wrote = writeScrubbedLog(dir);
            if (hidden)
            {
                marker(dir, wrote ? "prompt skipped (hidden test run); crash-log.txt written"
                                  : "prompt skipped (hidden test run); no crash.txt");
                return;
            }
            if (dry)
            {
                marker(dir, "prompt skipped (SA_CRASH_PROMPT_DRY=1)");
                return;
            }
            marker(dir, "prompt shown");
            if (askOpen(dir))
            {
                marker(dir, "open folder chosen");
                openFolder(dir, dir / (wrote ? "crash-log.txt" : "crash.txt"));
            }
            else
                marker(dir, "closed");
        }
    }
#endif

#if SA_CP_POSIX
    namespace
    {
        int g_pipe = -1;          // the game's end: the crash handler writes the folder here
        char g_self[4096];

        std::string selfPath()
        {
#if defined(__APPLE__)
            uint32_t n = sizeof g_self;
            if (_NSGetExecutablePath(g_self, &n) == 0)
                return g_self;
            return {};
#else
            const ssize_t n = ::readlink("/proc/self/exe", g_self, sizeof g_self - 1);
            if (n <= 0)
                return {};
            g_self[n] = 0;
            return g_self;
#endif
        }

        bool askOpen(const fs::path &)
        {
#if defined(__APPLE__)
            const char *script = "button returned of (display dialog \"The game crashed. A crash log was saved.\" & return & return & "
                                 "\"Open its folder?\" buttons {\"No\", \"Yes\"} default button \"Yes\" with title \"GTA San Andreas\" "
                                 "with icon caution giving up after 600)";
            FILE *p = ::popen((std::string("/usr/bin/osascript -e '") + script + "' 2>/dev/null").c_str(), "r");
            if (!p)
                return false;
            char buf[64] = {};
            const char *got = std::fgets(buf, sizeof buf, p);
            ::pclose(p);
            return got && std::strncmp(buf, "Yes", 3) == 0;
#else
            for (const char *tool : {"zenity", "kdialog"})
            {
                std::string cmd = tool;
                if (cmd == "zenity")
                    cmd = "zenity --question --title 'GTA San Andreas' --text 'The game crashed. A crash log was saved.\n\nOpen its folder?'"
                          " --ok-label 'Yes' --cancel-label 'No' >/dev/null 2>&1";
                else
                    cmd = "kdialog --title 'GTA San Andreas' --yesno 'The game crashed. A crash log was saved.\n\nOpen its folder?' >/dev/null 2>&1";
                const int rc = std::system(("command -v " + std::string(tool) + " >/dev/null 2>&1 && " + cmd).c_str());
                if (rc == 0)
                    return true;
                if (rc != -1 && WIFEXITED(rc) && WEXITSTATUS(rc) == 1)
                    return false; // answered No
            }
            return false;
#endif
        }

        void openFolder(const fs::path &dir, const fs::path &file)
        {
            pid_t pid = 0;
#if defined(__APPLE__)
            std::string f = sa_util::u8(file), d = sa_util::u8(dir);
            char *argv[] = {const_cast<char *>("open"), const_cast<char *>("-R"), f.data(), nullptr};
            char *argv2[] = {const_cast<char *>("open"), d.data(), nullptr};
            if (posix_spawnp(&pid, "open", nullptr, nullptr, fs::exists(file) ? argv : argv2, environ) == 0)
                ::waitpid(pid, nullptr, 0);
#else
            std::string d = sa_util::u8(dir);
            char *argv[] = {const_cast<char *>("xdg-open"), d.data(), nullptr};
            if (posix_spawnp(&pid, "xdg-open", nullptr, nullptr, argv, environ) == 0)
                ::waitpid(pid, nullptr, 0);
#endif
        }

        // crash folders from crashes (only the signal handler's, *_signal) not asked about yet
        std::vector<fs::path> unasked(const fs::path &crashes, bool markOnly)
        {
            std::vector<fs::path> out;
            std::error_code ec;
            for (const auto &e : fs::directory_iterator(crashes, ec))
            {
                const std::string name = e.path().filename().string();
                if (!e.is_directory() || name.rfind("crash-", 0) != 0 || name.size() < 7 || name.compare(name.size() - 7, 7, "_signal") != 0 ||
                    !fs::exists(e.path() / "crash.txt", ec))
                    continue;
                if (fs::exists(e.path() / kMarker, ec))
                    continue;
                if (markOnly)
                    marker(e.path(), "seen");
                else
                    out.push_back(e.path());
            }
            std::sort(out.begin(), out.end());
            return out;
        }
    }

    // the helper of the crashed run asks; if it could not run, this launch asks once per crash
        void fallback(const fs::path &crashes, bool hidden)
        {
            for (const fs::path &d : unasked(crashes, false))
                handleCrash(d, hidden, sa_env::is1("SA_CRASH_PROMPT_DRY"));
        }

    int runHelperIfAsked(int argc, char **argv)
    {
        if (argc < 4 || std::strcmp(argv[1], kHelperArg) != 0)
            return -1;
        const int fd = std::atoi(argv[2]);
        const bool hidden = std::strcmp(argv[3], "hidden") == 0;
        const bool dry = std::strcmp(argv[3], "dry") == 0;
        ::signal(SIGPIPE, SIG_IGN);
        std::string msg;
        char buf[1024];
        for (ssize_t n; (n = ::read(fd, buf, sizeof buf)) > 0;)
            msg.append(buf, static_cast<size_t>(n));
        // "go\n<folder>\n": nothing when the game ended normally (it closed the pipe without writing)
        if (msg.rfind("go\n", 0) != 0)
            return 0;
        std::string dir = msg.substr(3);
        while (!dir.empty() && (dir.back() == '\n' || dir.back() == '\r'))
            dir.pop_back();
        if (dir.empty())
            return 0;
        handleCrash(sa_util::pathOf(dir), hidden, dry);
        return 0;
    }

    void start()
    {
        if (!g_on.load() || sa_env::off("SA_CRASH_PROMPT"))
            return;
        const bool hidden = ps2control::hiddenMode();
        const fs::path root = sa_util::pathOf(diag::reportsRoot());
        const fs::path crashes = root / "crashes";
        std::error_code ec;
        fs::create_directories(crashes, ec);
        const std::string self = selfPath();
        int p[2];
        if (!self.empty() && ::pipe(p) == 0)
        {
            posix_spawn_file_actions_t fa;
            posix_spawn_file_actions_init(&fa);
            posix_spawn_file_actions_adddup2(&fa, p[0], 3);
            posix_spawn_file_actions_addclose(&fa, p[1]); // else the helper keeps the write end and never sees the end of the pipe
            posix_spawnattr_t at;
            posix_spawnattr_init(&at);
            posix_spawnattr_setflags(&at, POSIX_SPAWN_SETPGROUP); // its own group: not hit by a Ctrl+C to the game
            posix_spawnattr_setpgroup(&at, 0);
            const std::string fdText = "3";
            const std::string mode = hidden ? "hidden" : sa_env::is1("SA_CRASH_PROMPT_DRY") ? "dry" : "show";
            char *args[] = {const_cast<char *>(self.c_str()), const_cast<char *>(kHelperArg), const_cast<char *>(fdText.c_str()),
                            const_cast<char *>(mode.c_str()), nullptr};
            // the helper is not a game: hidden runs' game slots (sa_testslot) are not for it, or 3 clients + helpers
            // fill every slot and the next client waits forever
            std::vector<std::string> envStore;
            for (char **e = environ; e && *e; ++e)
                if (std::strncmp(*e, "PS2X_NO_SLOT=", 13) != 0)
                    envStore.push_back(*e);
            envStore.push_back("PS2X_NO_SLOT=1");
            std::vector<char *> henv;
            for (std::string &e : envStore)
                henv.push_back(e.data());
            henv.push_back(nullptr);
            pid_t pid = 0;
            const int rc = posix_spawn(&pid, self.c_str(), &fa, &at, args, henv.data());
            posix_spawn_file_actions_destroy(&fa);
            posix_spawnattr_destroy(&at);
            ::close(p[0]);
            if (rc == 0)
            {
                ::fcntl(p[1], F_SETFD, FD_CLOEXEC);
                g_pipe = p[1];
                fallback(crashes, hidden);
                return;
            }
            ::close(p[1]);
        }
        // no helper: ask now, at this launch, once per crash of an earlier run
        fallback(crashes, hidden);
    }

    void onCrash()
    {
        if (g_pipe < 0)
            return;
        char msg[1200];
        size_t n = 0;
        std::memcpy(msg, "go\n", 3);
        n = 3;
        for (const char *q = gtasa::diag::lastCrashDir(); *q && n < sizeof msg - 1; ++q)
            msg[n++] = *q;
        msg[n++] = '\n';
        const ssize_t w = ::write(g_pipe, msg, n);
        (void)w;
        ::close(g_pipe);
        g_pipe = -1;
    }
#elif SA_CP_WIN
    namespace
    {
        HANDLE g_pipe = nullptr; // the helper's stdin; the crash filter writes the folder here
        std::wstring g_helperDir;

        bool askOpen(const fs::path &)
        {
            return MessageBoxA(nullptr, kText, kTitle, MB_YESNO | MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND) == IDYES;
        }

        void openFolder(const fs::path &, const fs::path &file)
        {
            const std::wstring args = L"/select,\"" + file.wstring() + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
        }

        std::wstring wide(const std::string &s)
        {
            const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
            std::wstring w(n > 0 ? n - 1 : 0, L'\0');
            if (n > 0)
                MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
            return w;
        }

        void putFile(const fs::path &p, const std::string &text)
        {
            HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE)
                return;
            DWORD w = 0;
            WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &w, nullptr);
            CloseHandle(h);
        }
    }

    int runHelperIfAsked(int argc, char **argv)
    {
        if (argc < 4 || std::strcmp(argv[1], kHelperArg) != 0)
            return -1;
        const bool hidden = std::strcmp(argv[3], "hidden") == 0;
        const bool dry = std::strcmp(argv[3], "dry") == 0;
        const HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
        std::string msg;
        char buf[1024];
        DWORD n = 0;
        while (in && ReadFile(in, buf, sizeof buf, &n, nullptr) && n > 0)
            msg.append(buf, n);
        if (msg.rfind("go\n", 0) != 0)
            return 0;
        std::string dir = msg.substr(3);
        while (!dir.empty() && (dir.back() == '\n' || dir.back() == '\r'))
            dir.pop_back();
        if (dir.empty())
            return 0;
        handleCrash(sa_util::pathOf(dir), hidden, dry);
        return 0;
    }

    // Windows wrote no crash folder before (its crash handler only printed the stack). The unhandled-exception filter
    // calls this: crashes/crash-<time>_signal/ with crash.txt (exception, address, stack) and log.txt (the run log's end,
    // when there is one), then the helper is told, as on macOS.
    void onCrash()
    {
        static volatile LONG entered = 0;
        if (InterlockedIncrement(&entered) > 1)
            return;
        const fs::path root = sa_util::pathOf(diag::reportsRoot());
        if (root.empty())
            return;
        SYSTEMTIME st;
        GetLocalTime(&st);
        wchar_t name[64];
        swprintf(name, 64, L"crash-%04u%02u%02u-%02u%02u%02u_signal", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        const fs::path crashes = root / "crashes";
        CreateDirectoryW(crashes.c_str(), nullptr);
        const fs::path dir = crashes / name;
        CreateDirectoryW(dir.c_str(), nullptr);
        std::string t = "GTA SA PS2 recompilation - crash\nsignal: unhandled exception\n";
        t += "build: version " SA_BUILD_VERSION ", commit " SA_BUILD_COMMIT "\nplatform: Windows\n\nhost stack: see the [crash] lines of the log\n";
        putFile(dir / "crash.txt", t);
        // the run log's end, if the run log exists (Windows has none yet: log.txt stays empty)
        std::error_code ec;
        fs::path newest;
        fs::file_time_type best{};
        for (const auto &e : fs::directory_iterator(root / "logs", ec))
            if (e.path().extension() == ".log" && (newest.empty() || e.last_write_time(ec) > best))
                newest = e.path(), best = e.last_write_time(ec);
        std::string log = newest.empty() ? std::string() : readFile(newest);
        if (log.size() > 64 * 1024)
            log = log.substr(log.size() - 64 * 1024);
        putFile(dir / "log.txt", log);

        wchar_t self[MAX_PATH];
        if (!GetModuleFileNameW(nullptr, self, MAX_PATH))
            return;
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE rd = nullptr, wr = nullptr;
        if (!CreatePipe(&rd, &wr, &sa, 0))
            return;
        SetHandleInformation(wr, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW si{};
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = rd;
        si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
        si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        const bool hidden = ps2control::hiddenMode();
        std::wstring cmd = L"\"" + std::wstring(self) + L"\" --crash-prompt-helper 0 " + (hidden ? L"hidden" : L"show");
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(self, cmd.data(), nullptr, nullptr, TRUE, DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &si, &pi))
        {
            std::string msg = "go\n" + sa_util::u8(dir) + "\n";
            DWORD w = 0;
            WriteFile(wr, msg.data(), static_cast<DWORD>(msg.size()), &w, nullptr);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        }
        CloseHandle(wr);
        CloseHandle(rd);
    }

    void start() {}
#else
    int runHelperIfAsked(int, char **) { return -1; }
    void start() {}
    void onCrash() {}
#endif
}

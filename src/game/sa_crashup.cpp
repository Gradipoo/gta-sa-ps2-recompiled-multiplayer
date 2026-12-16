// [sa] Crash upload: see sa_crashup.h.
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
#include <chrono>
#include <cstring>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <random>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(SA_IOS)
#define SA_CRASHUP_POSIX 1
#include <fcntl.h>
#include <spawn.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

#ifndef SA_BUILD_VERSION
#define SA_BUILD_VERSION ""
#endif
#ifndef SA_BUILD_COMMIT
#define SA_BUILD_COMMIT ""
#endif
#ifndef SA_CRASH_UPLOAD_DEFAULT_URL
#define SA_CRASH_UPLOAD_DEFAULT_URL ""
#endif

namespace fs = std::filesystem;

namespace gtasa::crashup
{
    namespace
    {
        std::atomic<bool> g_on{true};
        constexpr size_t kLogLines = 200, kKeepPending = 3;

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

        std::string esc(const std::string &s)
        {
            std::string o;
            o.reserve(s.size() + 16);
            for (unsigned char c : s)
            {
                switch (c)
                {
                case '"': o += "\\\""; break;
                case '\\': o += "\\\\"; break;
                case '\n': o += "\\n"; break;
                case '\r': break;
                case '\t': o += "\\t"; break;
                default:
                    if (c < 0x20)
                    {
                        char b[8];
                        std::snprintf(b, sizeof b, "\\u%04x", c);
                        o += b;
                    }
                    else
                        o += static_cast<char>(c);
                }
            }
            return o;
        }

        std::vector<std::string> lines(const std::string &t)
        {
            std::vector<std::string> v;
            std::string l;
            std::istringstream in(t);
            while (std::getline(in, l))
                v.push_back(l);
            return v;
        }

        std::string after(const std::string &l, const char *prefix)
        {
            const size_t n = std::strlen(prefix);
            return l.compare(0, n, prefix) == 0 ? l.substr(n) : std::string();
        }

        std::string randomId()
        {
            std::random_device rd;
            char b[17];
            std::snprintf(b, sizeof b, "%08x%08x", rd(), rd());
            return b;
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

    std::string reportJson(const std::string &bundle, const std::string &timeUtc, const std::string &crashTxt,
                           const std::string &logTxt, size_t logLines)
    {
        std::string kind, what, build, platform, net, guest, stack;
        bool inStack = false, inWhat = false;
        for (const std::string &l : lines(crashTxt))
        {
            if (kind.empty() && l.rfind("GTA SA PS2 recompilation - ", 0) == 0)
                kind = l.substr(27);
            else if (l.rfind("signal: ", 0) == 0)
                what = l.substr(8);
            else if (l.rfind("build: ", 0) == 0 && build.empty())
                build = l.substr(7);
            else if (l.rfind("platform: ", 0) == 0)
                platform = l.substr(10);
            else if (l.rfind("netcode: ", 0) == 0)
                net = l.substr(9);
            else if (l.rfind("guest", 0) == 0 && guest.empty())
                guest = l;
            if (inWhat)
            {
                if (!l.empty())
                    what += (what.empty() ? "" : " ") + l.substr(l.find_first_not_of(' ') == std::string::npos ? 0 : l.find_first_not_of(' '));
                inWhat = false;
            }
            if (l == "what happened:")
                inWhat = true;
            if (l.rfind("host stack", 0) == 0)
                inStack = true;
            else if (inStack)
            {
                if (l.empty())
                    inStack = false;
                else
                    stack += l + "\n";
            }
        }
        std::vector<std::string> log = lines(logTxt);
        const size_t from = log.size() > logLines ? log.size() - logLines : 0;
        std::string tail;
        for (size_t i = from; i < log.size(); ++i)
            tail += log[i] + "\n";
        std::string j = "{";
        j += "\"type\":\"gta_sa_crash\",\"schema\":1";
        j += ",\"id\":\"" + esc(randomId()) + "\"";
        j += ",\"bundle\":\"" + esc(bundle) + "\"";
        j += ",\"kind\":\"" + esc(kind) + "\"";
        j += ",\"time_utc\":\"" + esc(timeUtc) + "\"";
        j += ",\"build\":{\"version\":\"" + esc(SA_BUILD_VERSION) + "\",\"commit\":\"" + esc(SA_BUILD_COMMIT) +
             "\",\"crashed_build\":\"" + esc(build) + "\"}";
        j += ",\"os\":\"" + esc(platform) + "\"";
        j += ",\"what\":\"" + esc(what) + "\"";
        j += ",\"netcode\":\"" + esc(net.empty() ? "unknown" : net) + "\"";
        j += ",\"guest\":\"" + esc(guest) + "\"";
        j += ",\"stack\":\"" + esc(stack) + "\"";
        j += ",\"log_tail\":\"" + esc(tail) + "\"";
        j += "}";
        return j;
    }

    void registerSettings()
    {
        const settings::Rows rows{"Expert", "Reports"};
        rows.toggle("diag.crash_upload", "Send crash reports",
                    "After a crash, send a short report at the next start (no names, folders or addresses; docs/PRIVACY.md).", 1,
                    "SA_CRASH_UPLOAD", [](int v) { g_on.store(v != 0); });
    }

#if SA_CRASHUP_POSIX
    namespace
    {
        // one POST through curl: the URL and the key go in on stdin (-K -), never on the command line. -> HTTP status, 0: none
        int post(const std::string &url, const std::string &key, const fs::path &body)
        {
            int in[2], out[2];
            if (::pipe(in) != 0)
                return 0;
            if (::pipe(out) != 0)
            {
                ::close(in[0]), ::close(in[1]);
                return 0;
            }
            posix_spawn_file_actions_t fa;
            posix_spawn_file_actions_init(&fa);
            posix_spawn_file_actions_adddup2(&fa, in[0], 0);
            posix_spawn_file_actions_adddup2(&fa, out[1], 1);
            posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
            posix_spawn_file_actions_addclose(&fa, in[1]);
            posix_spawn_file_actions_addclose(&fa, out[0]);
            const std::string data = "@" + sa_util::u8(body);
            std::vector<std::string> args = {"curl", "-sS", "--max-time", "8", "--connect-timeout", "4", "-o", "/dev/null",
                                             "-w", "%{http_code}", "-X", "POST", "-H", "Content-Type: application/json",
                                             "-A", "GTASARecompiled-crash-report", "--data-binary", data, "-K", "-"};
            std::vector<char *> argv;
            for (std::string &a : args)
                argv.push_back(a.data());
            argv.push_back(nullptr);
            pid_t pid = 0;
            const int rc = posix_spawnp(&pid, "curl", &fa, nullptr, argv.data(), environ);
            posix_spawn_file_actions_destroy(&fa);
            ::close(in[0]);
            ::close(out[1]);
            if (rc != 0)
            {
                ::close(in[1]);
                ::close(out[0]);
                return 0;
            }
            auto q = [](const std::string &v) {
                std::string o = "\"";
                for (char c : v)
                    if (c == '"' || c == '\\')
                        o += '\\', o += c;
                    else if (c != '\n' && c != '\r')
                        o += c;
                return o + "\"";
            };
            std::string cfg = "url = " + q(url) + "\n";
            if (!key.empty())
                cfg += "header = " + q("Authorization: Bearer " + key) + "\nheader = " + q("X-Automation-Key: " + key) + "\n";
            const char *p = cfg.data();
            size_t left = cfg.size();
            while (left > 0)
            {
                const ssize_t w = ::write(in[1], p, left);
                if (w <= 0)
                    break;
                p += w, left -= static_cast<size_t>(w);
            }
            ::close(in[1]);
            std::string status;
            char buf[64];
            for (ssize_t n; (n = ::read(out[0], buf, sizeof buf)) > 0;)
                status.append(buf, static_cast<size_t>(n));
            ::close(out[0]);
            int st = 0;
            ::waitpid(pid, &st, 0);
            return std::atoi(status.c_str());
        }

        std::string utcOf(const fs::path &p)
        {
            std::error_code ec;
            const auto ft = fs::last_write_time(p, ec);
            std::time_t t = std::time(nullptr);
            if (!ec)
                t = std::chrono::system_clock::to_time_t(std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                    ft - fs::file_time_type::clock::now() + std::chrono::system_clock::now()));
            std::tm u{};
            gmtime_r(&t, &u);
            char b[32];
            std::strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%SZ", &u);
            return b;
        }

        void run(fs::path root, std::string url, std::string key)
        {
            ::setpriority(PRIO_PROCESS, 0, 10); // best effort; this thread only on Linux
            std::this_thread::sleep_for(std::chrono::seconds(5));
            const fs::path crashes = root / "crashes", queue = crashes / "upload";
            std::error_code ec;
            fs::create_directories(queue, ec);
            sa_debug::ScrubRules rules = sa_debug::rulesFromEnvironment();
            rules.isoPaths = sa_debug::isoPathsFromIni(readFile(settings::iniPath(), 1u << 20));
            int queued = 0;
            for (const auto &e : fs::directory_iterator(crashes, ec))
            {
                const std::string name = e.path().filename().string();
                if (!e.is_directory() || name.rfind("crash-", 0) != 0 || fs::exists(e.path() / ".upload-queued", ec))
                    continue;
                const std::string crashTxt = scrubNet(sa_debug::scrub(readFile(e.path() / "crash.txt"), rules));
                const std::string logTxt = scrubNet(sa_debug::scrub(readFile(e.path() / "log.txt"), rules));
                const fs::path tmp = queue / (name + ".json.tmp");
                std::ofstream(tmp, std::ios::binary) << reportJson(name, utcOf(e.path() / "crash.txt"), crashTxt, logTxt, kLogLines);
                fs::rename(tmp, queue / (name + ".json"), ec);
                std::ofstream(e.path() / ".upload-queued") << "1\n";
                ++queued;
            }
            std::vector<fs::path> pending;
            for (const auto &e : fs::directory_iterator(queue, ec))
                if (e.path().extension() == ".json")
                    pending.push_back(e.path());
            std::sort(pending.begin(), pending.end(), [](const fs::path &a, const fs::path &b) { return a.filename() > b.filename(); });
            while (pending.size() > kKeepPending)
            {
                fs::remove(pending.back(), ec);
                pending.pop_back();
            }
            if (pending.empty())
                return;
            if (url.empty())
            {
                std::fprintf(stderr, "[crashup] %zu crash report(s) waiting; no endpoint set (SA_CRASH_UPLOAD_URL)\n", pending.size());
                return;
            }
            int sent = 0;
            for (const fs::path &p : pending)
            {
                const int status = post(url, key, p);
                if (status >= 200 && status < 300)
                {
                    fs::remove(p, ec);
                    ++sent;
                    continue;
                }
                std::fprintf(stderr, "[crashup] upload of %s: %s; kept for the next start\n", p.filename().string().c_str(),
                             status == 0 ? "no answer" : (status == 401 || status == 403) ? "refused (the endpoint wants a key)"
                                                                                          : ("HTTP " + std::to_string(status)).c_str());
                break;
            }
            std::fprintf(stderr, "[crashup] %d new crash report(s) queued, %d sent, %zu waiting\n", queued, sent,
                         pending.size() - static_cast<size_t>(sent));
        }
    }

    void start()
    {
        if (!g_on.load() || sa_env::off("SA_CRASH_UPLOAD"))
            return;
        if (ps2control::hiddenMode() && !sa_env::is1("SA_CRASH_UPLOAD_HIDDEN"))
            return;
        const fs::path root = sa_util::pathOf(diag::reportsRoot());
        std::string url = SA_CRASH_UPLOAD_DEFAULT_URL;
        if (const char *u = sa_env::nonEmpty("SA_CRASH_UPLOAD_URL"))
            url = u;
        std::string key;
        if (const char *k = sa_env::nonEmpty("SA_CRASH_UPLOAD_KEY"))
            key = k;
        else
        {
            std::ifstream in(root / "crash_upload.key");
            std::getline(in, key);
            while (!key.empty() && (key.back() == '\r' || key.back() == ' '))
                key.pop_back();
        }
        std::thread(run, root, url, key).detach();
    }
#else
    void start() {}
#endif
}

// [sa] See sa_achievements.h and docs/ACHIEVEMENTS.md.
#include "game/sa_achievements.h"

#include "game/sa_achievements_core.h"
#include "game/sa_achievements_rules.h"
#include "game/sa_achievements_tables.h"
#include "game/sa_addr.h"
#include "game/sa_guest.h"
#include "game/sa_hook.h"
#include "game/sa_mods.h"
#include "game/sa_trainer.h"

#include "debug/device_info.h"
#include "ui/achievement_card.h" // [sa] the pop-ups: push() takes a card from any thread
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ps2_control.h"
#include "runtime/ee_vblank_hook.h" // [gta-recomp] ps2x::setVBlankHook
#include "runtime/ps2_memory.h"
#include "util/env.h"
#include "util/file_io.h"
#include "util/https.h"
#include "util/strfmt.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#ifndef SA_BUILD_VERSION
#define SA_BUILD_VERSION ""
#endif

namespace gtasa::achievements
{
    namespace
    {
        namespace addr = ::gtasa::addr;
        using sa_str::fmt;

        std::atomic<uint32_t> g_buttonCheats{0}, g_hooked{0};
        std::atomic<uint64_t> g_frameNs{0}, g_frames{0}, g_lastTick{0}; // g_frames: VBlank calls with the core on
        std::vector<uint32_t> g_unlocked; // ids, game thread
        std::mutex g_unlockedMutex;
        bool g_debugSession = false;
        std::atomic<bool> g_setLoaded{false};      // a set is loaded (the Locked card is only shown then)
        std::atomic<bool> g_lockedCardDue{false};  // the session locked before a set was loaded: the card comes with the set
        std::atomic<bool> g_lockedCardShown{false};
        PS2Runtime *g_runtime = nullptr;
        std::filesystem::path g_dir;                 // the achievements folder (shared with the launcher)
        std::string g_gameHash;                      // md5 of the boot name + the executable, "" = unreadable
        std::unique_ptr<ach::Session> g_session;     // null while the setting has never been on in this run
        std::mutex g_sessionMutex;                   // creation only: the game thread reads g_sessionPtr
        std::atomic<ach::Session *> g_sessionPtr{nullptr};

        // ---- the debug server: canned local answers for tests (SA_ACHIEVEMENTS_DEBUG_SET); never the network ----------------
        // login / game id / session / ping succeed with made-up values, the set comes from the file named by the switch (the JSON an
        // achievementsets request would answer), awards are logged and acknowledged.
        class DebugServer : public ach::Server
        {
        public:
            explicit DebugServer(std::string setJson) : set_(std::move(setJson)) {}
            void call(const ach::Request &q, std::function<void(const ach::Response &)> done) override
            {
                ach::Response r;
                r.httpStatus = 200;
                const std::string &p = q.postData;
                auto is = [&](const char *api) { return p.find(std::string("r=") + api) != std::string::npos; };
                if (is("login2"))
                    r.body = "{\"Success\":true,\"User\":\"debug-local\",\"Token\":\"debug-local\",\"Score\":0,\"SoftcoreScore\":0,\"Messages\":0}";
                else if (is("gameid"))
                    r.body = "{\"Success\":true,\"GameID\":9999999}";
                else if (is("achievementsets"))
                    r.body = set_;
                else if (is("startsession"))
                    r.body = "{\"Success\":true,\"Unlocks\":[],\"HardcoreUnlocks\":[],\"ServerNow\":1700000000}";
                else if (is("awardachievement"))
                {
                    std::fprintf(stderr, "[sa-ach] (debug set) award request: %s\n", awardSummary(p).c_str());
                    r.body = "{\"Success\":true,\"Score\":0,\"SoftcoreScore\":0,\"AchievementID\":0,\"AchievementsRemaining\":0}";
                }
                else
                    r.body = "{\"Success\":true}";
                done(r);
            }

        private:
            static std::string awardSummary(const std::string &p) // the achievement id and the hardcore flag only (no user name, no token)
            {
                auto get = [&](const char *k) {
                    const std::string key = std::string("&") + k + "=";
                    const size_t b = p.find(key);
                    if (b == std::string::npos)
                        return std::string("?");
                    const size_t s = b + key.size(), e = p.find('&', s);
                    return p.substr(s, e == std::string::npos ? std::string::npos : e - s);
                };
                return "a=" + get("a") + " h=" + get("h");
            }
            std::string set_;
        };

        // ---- events: a log line each, and a pop-up card (ui/achievement_card.h: push() is safe from any thread; the core delivers the
        // events on the game thread, or on the host's main thread while the game is halted) ---------------------------------------
        void showLockedCardOnce()
        {
            if (!g_lockedCardShown.exchange(true))
                ui::achcard::push(ui::achcard::lockedCard());
        }
        class LogListener : public ach::Listener
        {
        public:
            void onUnlock(const ach::UnlockEvent &e) override
            {
                std::fprintf(stderr, "[sa-ach] unlocked %u \"%s\" (%u points)\n", e.id, e.title.c_str(), e.points);
                {
                    std::lock_guard<std::mutex> lk(g_unlockedMutex);
                    g_unlocked.push_back(e.id);
                }
                ui::achcard::Card c;
                c.kind = ui::achcard::Kind::Unlocked;
                c.title = e.title;
                c.description = e.description;
                c.points = static_cast<int>(std::min<uint32_t>(e.points, 1000000u));
                ui::achcard::push(std::move(c)); // the badge picture is a later stage (needs the network): the drawn one
            }
            void onProgress(const ach::ProgressEvent &e) override
            {
                if (e.kind == ach::ProgressEvent::Hide)
                    return;
                ui::achcard::Card c;
                c.kind = ui::achcard::Kind::Progress;
                c.title = e.title;
                c.progress = e.measured;
                c.fraction = e.percent / 100.0f;
                ui::achcard::push(std::move(c));
            }
            void onSetLoaded(const ach::SetLoadedEvent &e) override
            {
                std::fprintf(stderr, "[sa-ach] set loaded: \"%s\", %u achievements, %u unlocked\n", e.title.c_str(), e.achievements, e.unlocked);
                g_setLoaded.store(true);
                ui::achcard::push(ui::achcard::signedInCard(e.user.empty() ? e.title : e.user, static_cast<int>(e.unlocked), static_cast<int>(e.achievements)));
                if (g_lockedCardDue.exchange(false)) // cheats were used before the set came: say so now
                    showLockedCardOnce();
            }
            void onServerError(const ach::ServerErrorEvent &e) override
            {
                std::fprintf(stderr, "[sa-ach] server error (%s): %s\n", e.api.c_str(), e.message.c_str());
            }
            void onDisconnected() override
            {
                std::fprintf(stderr, "[sa-ach] connection lost: unlocks are kept and sent later\n");
                ui::achcard::push(ui::achcard::connectionCard(false));
            }
            void onReconnected() override
            {
                std::fprintf(stderr, "[sa-ach] connection back\n");
                ui::achcard::push(ui::achcard::connectionCard(true));
            }
        };

        LogListener g_listener;
        std::unique_ptr<DebugServer> g_debugServer;
        ach::OfflineServer g_offline;

        ach::GuestMemory guestMemory()
        {
            ach::GuestMemory m;
            m.ram = g_runtime ? g_runtime->memory().getRDRAM() : nullptr; // the runtime's RAM: needs no trainer hook
            m.ramBytes = m.ram ? PS2_RAM_SIZE : 0;
            m.scratch = ps2GetScratchpadHostPtr();
            m.scratchBytes = PS2_SCRATCHPAD_SIZE;
            return m;
        }

        // ---- the game's own button cheats ---------------------------------------------------------------------------------
        // CCheat's table (kCheatTable: 92 void () functions the typed cheat codes call). Each is wrapped once, at the first game frame
        // (the table is data of the ELF): the wrapper locks the session, then runs the game's cheat. Not per frame: only when one fires.
        constexpr size_t kCheats = 92;
        std::array<PS2Runtime::RecompiledFunction, kCheats> g_origCheat{};

        template <size_t I>
        PS2_GUEST_CC void cheatHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (trainer::forbidden()) // multiplayer: the host wants no cheats
            {
                ctx->pc = getRegU32(ctx, 31);
                return;
            }
            g_buttonCheats.fetch_add(1, std::memory_order_relaxed);
            ruleHit("button-cheat");
            g_origCheat[I](rdram, ctx, runtime);
        }
        template <size_t... I>
        std::array<PS2Runtime::RecompiledFunction, kCheats> makeHooks(std::index_sequence<I...>)
        {
            return {&cheatHook<I>...};
        }

        bool g_cheatsHooked = false;
        void hookButtonCheats()
        {
            g_cheatsHooked = true;
            static const auto hooks = makeHooks(std::make_index_sequence<kCheats>());
            const uint8_t *ram = g_runtime ? g_runtime->memory().getRDRAM() : nullptr;
            if (!g_runtime || !ram)
                return;
            std::vector<uint32_t> seen;
            for (size_t i = 0; i < kCheats; ++i)
            {
                uint32_t fn = 0;
                if (!sa_guest::readIn<uint32_t>(ram, addr::kCheatTable + 4u * static_cast<uint32_t>(i), fn) || fn < addr::kGuestRamLow || fn >= addr::kCheatFnLimit)
                    continue;
                if (std::find(seen.begin(), seen.end(), fn) != seen.end())
                    continue; // the same function twice in the table: wrapped once
                seen.push_back(fn);
                if (sa_hook::tryReplace(*g_runtime, fn, hooks[i], g_origCheat[i]))
                    g_hooked.fetch_add(1);
            }
            std::fprintf(stderr, "[sa-ach] %u game cheat function(s) wrapped for the session lock\n", g_hooked.load());
        }

        // The game's memory is set up once its main loop has started: CTimer's millisecond clock or frame counter moved off zero (the
        // C runtime has cleared and filled the globals long before; the engine, the title and the loading screens run inside that
        // loop). Until then the first VBlanks see the loader's zeroed memory, and nothing is evaluated. EE thread only.
        bool g_memoryReady = false;
        bool memoryReady()
        {
            const uint8_t *ram = g_runtime ? g_runtime->memory().getRDRAM() : nullptr;
            uint32_t ms = 0, frames = 0;
            if (!ram || !sa_guest::readIn<uint32_t>(ram, addr::kTimerMs, ms) || !sa_guest::readIn<uint32_t>(ram, addr::kFrameCounter, frames))
                return false;
            g_memoryReady = ms != 0 || frames != 0;
            return g_memoryReady;
        }

        // ---- the per VBlank call ----------------------------------------------------------------------------------------------
        // ps2x::setVBlankHook: the EE thread (the game thread), at the start of every emulated PS2 VBlank (59.94 per second of game
        // time, whatever the display rate and the game's frame cap are; the pause menu, loading screens, the title and cutscenes
        // included: the scheduler does not care what the game does). One evaluation per VBlank, as a console emulator does it. Off:
        // this one load and one branch. docs/ACHIEVEMENTS.md "Frames".
        void vblankHook(uint64_t tick)
        {
            ach::Core *core = ach::running();
            if (!core)
                return; // OFF: this is all there is
            if (!g_memoryReady && !memoryReady())
                return; // the game has not set its memory up yet (see memoryReady)
            if (ach::Session *sess = g_sessionPtr.load(std::memory_order_acquire))
                sess->step(); // sign-in / set loading / retries / the list snapshot: the game thread, once per emulated frame
            const auto t0 = std::chrono::steady_clock::now();
            core->vblank(tick);
            g_frameNs.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count()),
                                std::memory_order_relaxed);
            g_frames.fetch_add(1, std::memory_order_relaxed);
            g_lastTick.store(tick, std::memory_order_relaxed);
        }

        std::string status()
        {
            ach::Core *c = ach::running();
            std::string ids;
            {
                std::lock_guard<std::mutex> lk(g_unlockedMutex);
                for (uint32_t id : g_unlocked)
                    ids += (ids.empty() ? "" : ",") + std::to_string(id);
            }
            const uint64_t frames = g_frames.load();
            std::string s = fmt<512>("ok enabled=%d locked=%d reason=\"%s\" buttoncheats=%u hooked=%u", c ? 1 : 0, sessionLocked() ? 1 : 0,
                                     lockReason().c_str(), g_buttonCheats.load(), g_hooked.load());
            if (c)
            {
                const ach::Stats &st = c->stats();
                s += fmt<512>(" hardcore=%d loggedin=%d loaded=%d doframes=%llu idles=%llu lockedframes=%llu reads=%llu failedreads=%llu requests=%llu dropped=%llu "
                              "unlocked=[%s] ranges=%u avg_us_per_vblank=%.2f vblank_calls=%llu vblank_tick=%llu catchupcut=%llu",
                              c->hardcoreEnabled() ? 1 : 0, c->userLoggedIn() ? 1 : 0, c->gameLoaded() ? 1 : 0,
                              static_cast<unsigned long long>(st.doFrames), static_cast<unsigned long long>(st.idles),
                              static_cast<unsigned long long>(st.lockedFrames), static_cast<unsigned long long>(st.reads),
                              static_cast<unsigned long long>(st.readsFailed), static_cast<unsigned long long>(st.requests),
                              static_cast<unsigned long long>(st.droppedUnlocks), ids.c_str(), static_cast<unsigned>(c->memory().ranges().size()),
                              frames ? static_cast<double>(g_frameNs.load()) / 1000.0 / static_cast<double>(frames) : 0.0,
                              static_cast<unsigned long long>(st.vblankCalls), static_cast<unsigned long long>(g_lastTick.load()),
                              static_cast<unsigned long long>(st.catchUpCut));
            }
            return s;
        }

        // The stage-1 test path: canned local answers from a file (SA_ACHIEVEMENTS=1 + SA_ACHIEVEMENTS_DEBUG_SET=<file>); no account, no network.
        void installDebugSet(const std::string &debugSet)
        {
            ach::Config c;
            c.memory = ach::MemoryMap(&guestMemory, ach::movedRanges(ach::TableConfig::fromBuild()));
            c.listener = &g_listener;
            c.userAgent = ach::buildUserAgent(SA_BUILD_VERSION, sa_debug::device::osNameVersion());
            c.log = [](const std::string &m) { std::fprintf(stderr, "[sa-ach] rcheevos: %s\n", m.c_str()); };
            std::string json;
            if (sa_util::readFile(debugSet, json))
            {
                g_debugServer.reset(new DebugServer(std::move(json)));
                c.server = g_debugServer.get();
                g_debugSession = true;
            }
            else
                std::fprintf(stderr, "[sa-ach] SA_ACHIEVEMENTS_DEBUG_SET: cannot read the file; offline\n");
            if (!c.server)
                c.server = &g_offline;
            ach::enable(std::move(c));
            if (g_debugSession) // the debug server answers at once, on this thread; the set is activated by the first evaluation
            {
                ach::Core *core = ach::running();
                core->loginWithToken("debug-local", "debug-local", [](int r, const std::string &m) {
                    if (r != 0)
                        std::fprintf(stderr, "[sa-ach] (debug set) sign-in failed: %s\n", m.c_str());
                });
                core->loadGame("debug-local-set", [](int r, const std::string &m) {
                    if (r != 0)
                        std::fprintf(stderr, "[sa-ach] (debug set) loading the set failed: %s\n", m.c_str());
                });
            }
            ps2x::setVBlankHook(&vblankHook);
            std::fprintf(stderr, "[sa-ach] on (casual only)%s; %u moved table range(s)\n", g_debugSession ? ", debug set, no network" : ", offline",
                         static_cast<unsigned>(ach::running()->memory().ranges().size()));
        }

        // The real path: the shared setting is on (or SA_ACHIEVEMENTS=1): the account, the network and the core. Called once; never when off.
        void createSession(bool forced)
        {
            std::lock_guard<std::mutex> lk(g_sessionMutex);
            if (g_session)
                return;
            ach::Session::Options o;
            o.dir = g_dir;
            o.version = SA_BUILD_VERSION;
            o.system = sa_debug::device::osNameVersion();
            o.testOrigin = ach::testOriginFrom(sa_env::strOr("SA_ACHIEVEMENTS_SERVER"));
            o.gameHash = g_gameHash;
            o.forceEnabled = forced;
            o.memory = ach::MemoryMap(&guestMemory, ach::movedRanges(ach::TableConfig::fromBuild()));
            o.listener = &g_listener;
            o.log = [](const std::string &m) { std::fprintf(stderr, "[sa-ach] %s\n", m.c_str()); };
            g_session = std::make_unique<ach::Session>(std::move(o));
            g_sessionPtr.store(g_session.get(), std::memory_order_release);
            ps2x::setVBlankHook(&vblankHook);
            std::fprintf(stderr, "[sa-ach] on (casual only), executable hash %s (%s), token kept in: %s\n", g_gameHash.empty() ? "unreadable" : g_gameHash.c_str(),
                         g_gameHash == ach::kSupportedHash ? "supported" : "NOT supported: nothing will be sent", g_session->info().storeKind.c_str());
        }
    } // namespace

    void cheatUsed(const char *reason) { ach::lockSession(reason); }
    void ruleHit(const char *ruleId)
    {
        if (const char *reason = ach::rules::lockReasonFor(ruleId))
            ach::lockSession(reason);
    }
    void modsChanged()
    {
        mods::ModDisc *m = mods::current();
        if (!m || !ach::rules::ruleById("mod-gameplay-data") || !ach::rules::ruleById("mod-gameplay-data")->counts)
            return;
        for (const char *file : ach::rules::kDataFiles)
            if (!m->looseFingerprint(file).empty())
            {
                ruleHit("mod-gameplay-data");
                return;
            }
    }
    bool sessionLocked() { return ach::sessionLock().locked(); }
    std::string lockReason() { return ach::sessionLock().reason(); }

    // The launcher signed in or out, or turned the switch, while the game runs: its settings.ini is written anew each time. One look
    // at the file's time every two seconds; nothing is sent by this.
    static void followLauncher()
    {
        static std::chrono::steady_clock::time_point next{};
        static std::filesystem::file_time_type seen{};
        static bool first = true;
        const auto now = std::chrono::steady_clock::now();
        if (g_dir.empty() || now < next || g_debugSession)
            return;
        next = now + std::chrono::seconds(2);
        std::error_code ec;
        const auto written = std::filesystem::last_write_time(g_dir / "settings.ini", ec);
        const auto at = ec ? std::filesystem::file_time_type{} : written;
        if (!first && at != seen)
            refreshShared();
        first = false;
        seen = at;
    }

    void hostFrame()
    {
        followLauncher();
        if (ach::Core *c = ach::running())
            c->hostIdle();
    }


    // ---- the interface of the screens ------------------------------------------------------------------------------------------------
    ach::Info currentInfo()
    {
        if (ach::Session *s = g_sessionPtr.load(std::memory_order_acquire))
            return s->info();
        return ach::Info(); // state Off
    }
    std::vector<ach::AchievementInfo> achievementList()
    {
        ach::Session *s = g_sessionPtr.load(std::memory_order_acquire);
        return s ? s->list() : std::vector<ach::AchievementInfo>();
    }
    std::string badge(const std::string &url)
    {
        ach::Session *s = g_sessionPtr.load(std::memory_order_acquire);
        return s ? s->badge(url) : std::string();
    }
    bool isOn() { return currentInfo().enabled; }
    void setOn(bool on)
    {
        ach::Session *s = g_sessionPtr.load(std::memory_order_acquire);
        if (!s && on && !g_dir.empty())
        {
            createSession(false); // nothing existed, nothing was sent before this
            s = g_sessionPtr.load(std::memory_order_acquire);
        }
        if (s)
            s->setEnabled(on);
    }
    bool signIn(const std::string &user, std::string &password)
    {
        ach::Session *s = g_sessionPtr.load(std::memory_order_acquire);
        if (!s)
        {
            sa_https::wipe(password);
            return false; // off: nothing is sent
        }
        return s->signIn(user, password);
    }
    void signOut()
    {
        if (ach::Session *s = g_sessionPtr.load(std::memory_order_acquire))
            s->signOut();
        else if (!g_dir.empty())
        {
            ach::Account a(ach::Account::Options{g_dir, "", "", ach::StoreKind::Auto, nullptr});
            a.signOut(); // no session: the token is still deleted (no network)
        }
    }
    void refreshShared()
    {
        if (ach::Session *s = g_sessionPtr.load(std::memory_order_acquire))
            s->refresh();
        else if (!g_dir.empty() && ach::Account::readEnabled(g_dir))
            createSession(false);
    }

    void install(PS2Runtime &runtime, const std::filesystem::path &dir, const std::filesystem::path &executable)
    {
        g_runtime = &runtime;
        g_dir = dir;
        // Every cheat source records itself from here on, achievements on or not (a cheat typed before they are switched on, or
        // before a set is loaded, still locks the session): the game's button cheats are wrapped now (a wrapper costs nothing until a
        // cheat code fires); the trainer, Lua, CLEO and the other sources call cheatUsed() where they change the game.
        hookButtonCheats();
        modsChanged(); // the mods installed at start (an enabled handling / weapon / ped data mod counts from the first frame)
        ach::sessionLock().setObserver([](const std::string &reason) {
            std::fprintf(stderr, "[sa-ach] session locked (%s): no more achievements until the game is restarted\n", reason.c_str());
            // the Locked card: once, only with achievements on and a set loaded; else it waits for the set (onSetLoaded)
            if (!ach::running())
                return;
            if (g_setLoaded.load())
                showLockedCardOnce();
            else
            {
                g_lockedCardDue.store(true);
                if (g_setLoaded.load() && g_lockedCardDue.exchange(false))
                    showLockedCardOnce();
            }
        });
        // ach status -> the state (the debug set's unlocks, the lock, counters, the average cost of a frame); ach table -> the moved ranges
        // (`ach cheat REASON` is not offered: only the real sources lock the session)
        ps2control::addCommand("ach", [](const std::string &args, ps2control::Reply reply) {
            if (args.rfind("table", 0) == 0)
            {
                std::string out = "ok";
                for (const ach::MovedRange &r : ach::movedRanges(ach::TableConfig::fromBuild()))
                    out += fmt<256>(" %s:%08x+%x->%08x", r.name, r.from, r.length, r.to);
                return reply(out);
            }
            if (args.rfind("rules", 0) == 0) // the rules table: what counts as a cheat
            {
                std::string out = "ok";
                for (const ach::rules::Rule &r : ach::rules::kRules)
                    out += fmt<256>(" %s=%s", r.id, r.counts ? "counts" : "no");
                return reply(out);
            }
            if (args.rfind("list", 0) == 0) // id:unlocked:title for each achievement of the snapshot (no token, no user name)
            {
                std::string out = "ok";
                for (const ach::AchievementInfo &a : achievementList())
                    out += fmt<512>(" %u:%d:%s", a.id, a.unlocked ? 1 : 0, a.title.c_str());
                return reply(out);
            }
            if (args.rfind("enable", 0) == 0) // ach enable 1|0 : the shared setting (no sign-in here: a password never goes over this channel)
            {
                setOn(args.find('1') != std::string::npos);
                return reply("ok " + (g_sessionPtr.load() ? g_sessionPtr.load()->describe() : std::string("state=off")));
            }
            if (args.rfind("signout", 0) == 0)
            {
                signOut();
                return reply("ok signed out");
            }
            if (args.rfind("refresh", 0) == 0)
            {
                refreshShared();
                return reply("ok");
            }
            std::string s = status();
            if (ach::Session *sess = g_sessionPtr.load())
                s += " session{" + sess->describe() + "}";
            if (args.rfind("report", 0) == 0) // for a bug capture: never whose account it is
                if (const size_t u = s.find(" user=\""); u != std::string::npos)
                    if (const size_t e = s.find("\" failure=", u); e != std::string::npos)
                        s.replace(u, e + 1 - u, std::string(" user=") + (e > u + 7 ? "set" : "none"));
            reply(s);
        });
        g_gameHash = ach::ps2GameHashOfFile(ach::kBootName, executable);
        const bool forced = sa_env::is1("SA_ACHIEVEMENTS");
        const std::string debugSet = sa_env::strOr("SA_ACHIEVEMENTS_DEBUG_SET");
        if (forced && !debugSet.empty())
        {
            installDebugSet(debugSet); // stage 1's canned local set: no account, no network
            return;
        }
        if (forced || ach::Account::readEnabled(g_dir))
            createSession(forced); // ON: the shared setting (or the test switch); OFF (the default): nothing is created, nothing is sent
    }
}

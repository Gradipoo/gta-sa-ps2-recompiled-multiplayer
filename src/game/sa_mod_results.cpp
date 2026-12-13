// [sa] The running game's answer per mod and the file that keeps it (sa_mod_results.h).
#include "game/sa_mod_results.h"
#include "game/sa_cleo.h"
#include "game/sa_lua.h"
#include "game/sa_modsettings_host.h"
#include "game/sa_texmod.h"
#include "util/env.h"
#include "util/str.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <thread>

namespace gtasa::modmgr::results
{
    namespace
    {
        namespace ms = modstatus;
        using sa_util::lowerAscii;

        bool resultsOn()
        {
            static const bool v = sa_env::defaultOn("SA_MODS_RESULTS");
            return v;
        }

        std::mutex g_mutex;
        ms::Records g_records;                     // the file, as read once and written since
        bool g_read = false;
        std::map<std::string, std::string> g_print; // mod folder (lower case) -> its files at the scan `g_printGen`
        uint64_t g_printGen = 0;
        std::atomic<bool> g_busy{false};
        std::atomic<uint64_t> g_rev{1};

        Extras facts(const mods::ModDisc::ModReport &m)
        {
            Extras ex;
            if (!m.dir.empty())
                ex.settings = static_cast<int>(modsettings::host::of(m.name, m.dir).items.size());
            for (const cleo::ScriptState &s : cleo::scriptStates())
                if (s.mod == m.name)
                {
                    using St = cleo::ScriptState;
                    const ScriptFact::State state = s.state == St::NeedsAccess ? ScriptFact::NeedsAccess : s.state == St::Cannot ? ScriptFact::Cannot : s.state == St::Stopped ? ScriptFact::Stopped : ScriptFact::Runs;
                    ex.scripts.push_back({sa_util::leafName(s.rel), state, s.why});
                }
            for (const lua::ModState &s : lua::modStates())
                if (s.mod == m.name)
                    ex.lua = s.stopped ? Extras::LuaStopped : Extras::LuaRuns, ex.luaWhy = s.why;
            ex.spareImages = sa::texmod::spareImages(m.name);
            return ex;
        }
        bool hasCleo(const mods::ModDisc::ModReport &m)
        {
            return std::any_of(m.entries.begin(), m.entries.end(), [](const auto &f) { return f.status == mods::ModDisc::FileStatus::Script && sa_util::startsWith(f.detail, "CLEO script"); });
        }
        ms::Now nowOf(const mods::ModDisc::ModReport &m, const std::string &print) { return {m.enabled, !m.allowed.empty(), print}; }

        // judges every mod and writes the file when a lasting answer changed (helper thread)
        void work(uint64_t gen)
        {
            mods::ModDisc *disc = mods::current();
            const std::vector<mods::ModDisc::ModReport> reports = disc->reports();
            std::map<std::string, std::string> print;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                if (!g_read)
                    g_records = ms::readRecords(disc->root()), g_read = true;
                if (g_printGen == gen)
                    print = g_print;
            }
            if (print.empty())
                for (const auto &m : reports)
                    print[lowerAscii(m.name)] = m.dir.empty() ? std::string() : ms::printOf(m.dir);
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                g_print = print;
                g_printGen = gen;
            }
            ms::Records next;
            std::string text = "; written by the game: what each mod did at its last start (the launcher shows it). Deleting this file is safe.\n";
            for (const auto &m : reports)
            {
                const std::string key = lowerAscii(m.name);
                ms::Record r;
                r.print = print[key];
                r.status = judgeMod(m, facts(m)).status;
                r.scripts = hasCleo(m);
                r.access = !m.allowed.empty();
                if (r.status.chip == ms::Chip::NotTried || r.status.chip == ms::Chip::Off) // nothing learned: what an earlier start found stays
                {
                    std::lock_guard<std::mutex> lock(g_mutex);
                    const auto old = g_records.find(key);
                    if (old != g_records.end() && (r.status.chip == ms::Chip::Off || old->second.print == r.print))
                        r = old->second;
                    else if (r.status.chip == ms::Chip::Off)
                        continue;
                }
                text += "\n" + ms::recordText(m.name, r);
                next[key] = std::move(r);
            }
            bool changed;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                changed = next.size() != g_records.size() || std::any_of(next.begin(), next.end(), [](const auto &kv) {
                              const auto old = g_records.find(kv.first);
                              return old == g_records.end() || !(old->second.status == kv.second.status) || old->second.print != kv.second.print ||
                                     old->second.scripts != kv.second.scripts || old->second.access != kv.second.access;
                          });
                g_records = std::move(next);
            }
            if (changed)
                sa_util::writeFileAtomic(disc->root() / ms::kResultsFile, text);
            ++g_rev;
            g_busy = false;
        }
    }

    Verdict judge(const mods::ModDisc::ModReport &m)
    {
        Verdict v = judgeMod(m, facts(m));
        if (v.kind != VerdictKind::NotTried || !resultsOn())
            return v;
        std::lock_guard<std::mutex> lock(g_mutex);
        const auto r = g_records.find(lowerAscii(m.name));
        const auto p = g_print.find(lowerAscii(m.name));
        ms::Status s;
        const auto modOn = [](const std::string &name) {
            for (const auto &e : mods::current()->enabledMods())
                if (lowerAscii(e.name) == lowerAscii(name))
                    return true;
            return false;
        };
        if (r != g_records.end() && p != g_print.end() && ms::fromRecord(&r->second, nowOf(m, p->second), modOn, s))
            setStatus(v, s);
        return v;
    }

    uint64_t revision() { return g_rev.load(); }

    void tick()
    {
        using Clock = std::chrono::steady_clock;
        static Clock::time_point next;
        static uint64_t seenGen = 0, seenCleo = 0, seenLua = 0, seenTex = 0;
        const auto now = Clock::now();
        mods::ModDisc *disc = mods::current();
        if (!resultsOn() || !disc || now < next || g_busy)
            return;
        next = now + std::chrono::seconds(1);
        const uint64_t gen = disc->generation(), c = cleo::scriptStatesRevision(), l = lua::luaStatesRevision(), t = sa::texmod::tableGeneration();
        if (gen == seenGen && c == seenCleo && l == seenLua && t == seenTex)
            return;
        seenGen = gen, seenCleo = c, seenLua = l, seenTex = t;
        g_busy = true;
        std::thread(work, gen).detach();
    }
}

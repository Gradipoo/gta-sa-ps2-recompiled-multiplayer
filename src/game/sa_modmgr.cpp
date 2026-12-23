// [sa] See sa_modmgr.h and docs/MODS.md.
#include "game/sa_modmgr.h"
#include "util/env.h" // environment switches: the one parser (docs/HELPERS.md)
#include "game/sa_cleo.h"

#include "game/sa_mod_formats.h"
#include "core/mods/mod_install.h"
#include "core/mods/mod_install_zlib.h" // the zip inflater
#include "core/mods/mod_pack.h" // which parts of a pack stay off
#include "game/sa_mod_results.h"
#include "game/sa_mods.h"
#include "game/sa_newids.h"
#include "game/sa_modmgr_archive.h"
#include "core/mods/mod_meta.h"
#include "game/sa_modmgr_view.h" // noteRestart
#include "util/u8path.h" // u8 / pathOf
#include "util/str.h"   // lower / trim: the shared string helpers
#include "util/file_io.h" // uniqueDir
#include "game/sa_trainer.h"
#include "ui/prompts.h"
#include "ui/prompts_menus.h"
#include "ui/text_form.h"
#include "platform/platform.h"
#include "runtime/ps2_control.h"

#include <algorithm>
#include <chrono>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <fstream>
#include <future>
#include <map>
#include <mutex>
#include <set>
#include <thread>

namespace fs = std::filesystem;
namespace formats = gtasa::mods::formats;

namespace gtasa::modmgr
{
    namespace
    {
        using sa_util::lower;
        using sa_util::trim;
        void say(const std::string &s) { std::fprintf(stderr, "[sa-modmgr] %s\n", s.c_str()); }
    }
    Progress &progress()
    {
        static Progress p;
        return p;
    }

    // The launcher's installer (core/mods/mod_install.h) with the game's progress line and its zlib
    InstallResult install(const fs::path &source, const fs::path &modsRoot, bool onePack, const std::string &packName)
    {
        namespace mi = core::modinstall;
        std::error_code ec;
        const fs::path root = fs::weakly_canonical(modsRoot, ec), from = fs::weakly_canonical(source, ec).parent_path();
        if (!ec && from == root && fs::is_directory(source, ec))
            return {true, sa_util::u8(source.filename()) + " is already in the mods folder", {}, {}};
        Progress &pg = progress();
        mi::Options o;
        o.onePack = onePack;
        o.fromInbox = from == fs::weakly_canonical(mi::inboxFolder(modsRoot), ec);
        o.pack.name = packName;
        o.inflate = mi::inflateZipEntry;
        o.inflateStream = mi::inflateZlibStream;
        o.progress = [&pg](const mi::Progress &p) {
            pg.set(p.stage == "unpack" ? "Unpacking" : p.stage == "sort" || p.stage == "finish" ? "Placing" : "Checking", p.mod);
            pg.done = p.bytesTotal ? p.bytesDone : static_cast<uint64_t>(p.modsDone);
            pg.total = p.bytesTotal ? p.bytesTotal : static_cast<uint64_t>(p.modsTotal);
            pg.files = p.modsDone;
            return !pg.cancel.load();
        };
        mi::Result r = mi::install(source, modsRoot, o);
        return {r.ok, std::move(r.message), std::move(r.mods), std::move(r.notes)};
    }

    // ---------------------------------------------------------------------------------------------------------------------------
    // the main-thread side: drops, background installs, results
    namespace
    {
        struct Job
        {
            std::string path;
            std::future<InstallResult> result;
        };
        std::vector<Job> g_jobs;
        std::mutex g_msgMutex;
        std::vector<std::string> g_messages; // newest last, shown in the manager page
    }
    void pushMessage(const std::string &m)
    {
        std::lock_guard<std::mutex> lock(g_msgMutex);
        g_messages.push_back(m);
        if (g_messages.size() > 40)
            g_messages.erase(g_messages.begin());
        say(m);
    }
    std::vector<std::string> recentMessages()
    {
        std::lock_guard<std::mutex> lock(g_msgMutex);
        return g_messages;
    }

    // the result of an install: rescan, describe what the loader did with it
    std::string finishInstall(const InstallResult &r)
    {
        if (!r.ok)
            return "Not installed: " + r.message;
        std::string text = r.message;
        std::string skipNote;
        for (const std::string &n : r.notes)
            skipNote += (skipNote.empty() ? "" : "; ") + n;
        if (mods::ModDisc *m = mods::current())
        {
            m->reload();
            for (const std::string &name : r.mods)
                for (const mods::ModDisc::ModReport &mr : m->reports())
                    if (mr.name == name)
                    {
                        int unsupported = 0, pc = 0, unmatched = 0, over = 0;
                        for (const mods::ModDisc::FileReport &f : mr.entries)
                        {
                            using FS = mods::ModDisc::FileStatus;
                            unsupported += f.status == FS::Unsupported;
                            pc += f.status == FS::PcFormat && f.detail.find("loaded by") == std::string::npos;
                            unmatched += f.status == FS::Unmatched;
                            over += f.status == FS::Overridden;
                        }
                        text += (r.mods.size() > 1 ? "; " + name : std::string()) + ": " + std::to_string(mr.files) + " files active";
                        if (pc)
                            text += ", " + std::to_string(pc) + " PC-format (needs the host drawer)";
                        if (unsupported)
                            text += ", " + std::to_string(unsupported) + " unsupported";
                        if (unmatched)
                            text += ", " + std::to_string(unmatched) + " unmatched";
                        if (over)
                            text += ", " + std::to_string(over) + " overridden";
                        // [sa] the result card's other lines: what it needs and who it fights with (SA_MODS_CARD=0: as before)
                        static const bool card = sa_env::defaultOn("SA_MODS_CARD");
                        if (card)
                        {
                            if (!mr.missing.empty())
                            {
                                text += ". NEEDS";
                                for (const std::string &need : mr.missing)
                                    text += " \"" + need + "\"";
                                text += " (not installed or off)";
                            }
                            int wins = 0, loses = 0;
                            for (const mods::ModDisc::Conflict &cf : m->conflicts())
                            {
                                const bool lose = std::find(cf.losers.begin(), cf.losers.end(), name) != cf.losers.end();
                                loses += lose;
                                wins += cf.winner == name && !cf.merged;
                            }
                            if (wins || loses)
                                text += ". Conflicts: wins " + std::to_string(wins) + ", loses " + std::to_string(loses) + (!ui::prompts::trainerMenuOn() ? std::string(" (details: the launcher)") : ui::prompts::keyOrWord(ui::prompts::device(), " (" + ui::prompts::modsKeyName() + ": details)", "", " (details: the Conflicts tab of the Mod Bay)"));
                            if (!mr.enabled)
                                text += ". It is OFF" + (mr.reason.empty() ? std::string() : " (" + mr.reason + ")");
                        }
                    }
            bool restart = false; // [sa] only when one of the installed mods ships a file read once at start
            for (const std::string &name : r.mods)
                restart = restart || m->modNeedsRestart(name);
            if (restart)
                text += ". Restart the game to apply its data files";
            else if (!r.mods.empty())
                text += ". Applied now";
        }
        if (!skipNote.empty())
            text += ". (" + skipNote + ")";
        return text;
    }

    namespace
    {
        struct Pending
        {
            std::string path;
            bool onePack;
            std::string packName; // "": none
        };
        std::vector<Pending> g_pending;
    }
    void queueDrop(const std::string &path, bool onePack, const std::string &packName)
    {
        mods::ModDisc *m = mods::current();
        if (!m)
        {
            pushMessage("Mods are off: drop ignored");
            return;
        }
        pushMessage("Queued " + sa_util::u8(sa_util::pathOf(path).filename()));
        g_pending.push_back({path, onePack, packName});
    }

    // ---- boot-time install and the restart counter ----
    namespace
    {
        std::vector<std::string> g_bootReport; // one result card per installed item, shown once the game is up
        std::vector<std::string> g_bootFailed; // [sa] phones: one short line per item that could not be installed
        bool g_bootReportShown = false;
        // [sa] phones and tablets run no external unpacker, so a failed item stays failed: remember it (core/mods/mod_install.h)
        constexpr bool kRememberFailures = SA_MODEXT_RUNS == 0;
        std::atomic<int> g_restartChanges{0};
    }
    int restartChanges() { return g_restartChanges.load(); }
    namespace
    {
        // the mods of `folders` whose data files need a restart (asked BEFORE the switch: a data mod switched off needs it too)
        std::vector<std::string> dataMods(mods::ModDisc &m, const std::vector<std::string> &folders)
        {
            std::vector<std::string> out;
            for (const std::string &f : folders)
                if (m.modNeedsRestart(f))
                    out.push_back(f);
            return out;
        }
        // after the rescan: notes the restart for each of them (and for a mod whose data files are there now); how many
        int noteRestarts(mods::ModDisc &m, const std::vector<std::string> &folders, const std::vector<std::string> &hadData)
        {
            int n = 0;
            for (const std::string &f : folders)
                if (m.restartNeeded() && (std::find(hadData.begin(), hadData.end(), f) != hadData.end() || m.modNeedsRestart(f)))
                {
                    noteRestartChange();
                    view::noteRestart(f);
                    ++n;
                }
            return n;
        }
    }
    namespace
    {
        // before `folders` are switched off: a pack that is off as a whole then keeps which parts were off already
        void rememberOffParts(const mods::ModDisc &m, const std::vector<std::string> &folders)
        {
            std::vector<core::modpack::PartState> all;
            for (const mods::ModDisc::ModReport &r : m.reports())
                all.push_back({r.name, meta::packKey(r.pack), r.enabled});
            core::modpack::LeftOff l = core::modpack::readLeftOff(m.root());
            if (core::modpack::rememberLeftOff(l, all, folders))
                core::modpack::writeLeftOff(m.root(), l);
        }
    }
    std::string switchWholePack(const std::string &key, bool on)
    {
        mods::ModDisc *m = mods::current();
        if (!m)
            return "Mods are off";
        const core::modpack::LeftOff l = core::modpack::readLeftOff(m->root());
        std::vector<std::string> parts, todo, kept;
        for (const mods::ModDisc::ModReport &r : m->reports())
            if (meta::packKey(r.pack) == key)
            {
                parts.push_back(r.name);
                if (r.enabled != on)
                    (on && core::modpack::staysOff(l, key, r.name) ? kept : todo).push_back(r.name);
            }
        if (todo.empty())
            todo = kept; // only parts that were left off are here: the switch still does something
        if (!on)
            rememberOffParts(*m, parts);
        return setManyEnabled(todo, on);
    }
    std::string setManyEnabled(const std::vector<std::string> &folders, bool on)
    {
        mods::ModDisc *m = mods::current();
        if (!m)
            return "Mods are off";
        const std::vector<std::string> hadData = dataMods(*m, folders);
        if (!on)
            rememberOffParts(*m, folders);
        std::vector<std::string> changed;
        for (const std::string &f : folders)
            if (m->setEnabled(f, on))
                changed.push_back(f);
        if (changed.empty())
            return "Nothing to switch";
        m->reload();
        const int restarts = noteRestarts(*m, changed, hadData);
        return std::to_string(changed.size()) + (changed.size() == 1 ? " mod switched " : " mods switched ") + (on ? "on" : "off") +
               (restarts ? ": data files apply at the next start" : "");
    }
    int rescanAfterWrite(const std::vector<std::string> &folders, const std::function<void()> &write)
    {
        mods::ModDisc *m = mods::current();
        if (!m)
            return 0;
        const std::vector<std::string> hadData = dataMods(*m, folders);
        write();
        m->reload();
        return noteRestarts(*m, folders, hadData);
    }
    void noteRestartChange() { ++g_restartChanges; }
    void bootInstall(const fs::path &root)
    {
        if (sa_env::off("SA_MODS_BOOTINSTALL") || root.empty())
            return;
        std::error_code ec;
        fs::create_directories(root, ec);
        core::modinstall::inboxFolder(root);
        // [sa] files copied just before the start are still "being copied" (unchanged for under 2 s): wait for them, up to ~12 s,
        // instead of leaving them for the in-game inbox
        std::set<std::string> failedHere; // a refused archive is not tried again in this start
        for (int round = 0; round < 7; ++round)
        {
        std::vector<core::modinstall::InboxItem> items = core::modinstall::inboxScan(root, 2);
        items.erase(std::remove_if(items.begin(), items.end(), [&](const core::modinstall::InboxItem &i) {
            return failedHere.count(sa_util::u8(i.path)) != 0 || (kRememberFailures && !core::modinstall::inboxFailure(root, i.path).empty());
        }), items.end());
        const size_t young = core::modinstall::inboxScan(root, 0).size() - core::modinstall::inboxScan(root, 2).size();
        if (items.empty() && young && round < 6)
        {
            std::this_thread::sleep_for(std::chrono::seconds(2));
            continue;
        }
        for (const core::modinstall::InboxItem &it : items)
        {
            std::string err;
            if (it.duplicate)
            {
                core::modinstall::inboxFinish(root, it, false, err);
                std::fprintf(stderr, "[sa-modmgr] inbox: %s was installed before, moved to .installed\n", it.name.c_str());
                continue;
            }
            const auto t0 = std::chrono::steady_clock::now();
            const InstallResult r = install(it.path, root, false);
            const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            std::fprintf(stderr, "[sa-modmgr] inbox: %s %s (%.1f s): %s\n", it.name.c_str(), r.ok ? "installed" : "NOT installed", secs, r.message.c_str());
            if (r.ok)
            {
                if (!core::modinstall::inboxFinish(root, it, true, err))
                    std::fprintf(stderr, "[sa-modmgr] inbox: %s\n", err.c_str());
                g_bootReport.push_back(r.message.empty() ? it.name + " installed" : r.message);
            }
            else
            {
                if (kRememberFailures)
                {
                    core::modinstall::inboxMarkFailed(root, it.path, r.message);
                    g_bootFailed.push_back(core::modinstall::failureToast(it.name, r.message));
                }
                else
                    g_bootReport.push_back(it.name + " was not installed: " + r.message);
                failedHere.insert(sa_util::u8(it.path));
            }
        }
        if (!young)
            break;
        std::this_thread::sleep_for(std::chrono::seconds(2));
        }
    }

    // ---- the inbox (main thread) ----
    namespace
    {
        std::vector<core::modinstall::InboxItem> g_inbox;
        std::map<std::string, core::modinstall::InboxItem> g_inboxQueued; // path -> item, installs in flight
        std::set<std::string> g_inboxAnnounced;
        std::map<std::string, std::string> g_inboxFailed; // path -> why, one line (phones)
        std::chrono::steady_clock::time_point g_inboxNext{};
        bool inboxOn()
        {
            static const bool on = sa_env::defaultOn("SA_MODS_INBOX");
            return on;
        }
        void pollInbox()
        {
            if (!inboxOn())
                return;
            const auto now = std::chrono::steady_clock::now();
            if (now < g_inboxNext)
                return;
            g_inboxNext = now + std::chrono::seconds(2);
            mods::ModDisc *m = mods::current();
            if (!m)
                return;
            std::vector<core::modinstall::InboxItem> all = core::modinstall::inboxScan(m->root());
            std::vector<core::modinstall::InboxItem> next;
            std::string names;
            int fresh = 0;
            for (core::modinstall::InboxItem &it : all)
            {
                const std::string key = sa_util::u8(it.path);
                if (g_inboxQueued.count(key))
                    continue; // being installed
                if (it.duplicate)
                {
                    std::string err;
                    core::modinstall::inboxFinish(m->root(), it, false, err); // installed before: only moved away
                    pushMessage(it.name + " was installed before: moved to .installed");
                    continue;
                }
                if (const std::string why = kRememberFailures ? core::modinstall::inboxFailure(m->root(), it.path) : std::string(); !why.empty())
                    g_inboxFailed[key] = core::modinstall::failureToast(it.name, why); // it failed before: listed, never announced as new
                else if (kRememberFailures)
                    g_inboxFailed.erase(key); // no record: the file was replaced
                if (!g_inboxAnnounced.count(key) && !g_inboxFailed.count(key))
                {
                    g_inboxAnnounced.insert(key);
                    names += (fresh ? ", " : "") + it.name;
                    ++fresh;
                }
                next.push_back(std::move(it));
            }
            g_inbox = std::move(next);
            if (fresh)
            {
                const std::string t = "Found " + std::to_string(fresh) + " new mod" + (fresh > 1 ? "s" : "") + " in the mods folder: " + names + ". " + (!ui::prompts::trainerMenuOn() ? std::string("Install them from the launcher.") : ui::prompts::keyOrWord(ui::prompts::device(), "Open " + ui::prompts::modsKeyName() + " (Mod Bay) and press I to install.", "Open the Mod Bay and tap Install.", "Open the Mod Bay, press R3 and choose Install all."));
                pushMessage(t);
                gtasa::trainer::showToast(t.size() > 120 ? t.substr(0, 117) + "..." : t);
            }
        }
    }
    std::vector<InboxEntry> inboxItems()
    {
        std::vector<InboxEntry> out;
        for (const core::modinstall::InboxItem &it : g_inbox)
        {
            const auto f = g_inboxFailed.find(sa_util::u8(it.path));
            const bool failed = f != g_inboxFailed.end();
            out.push_back({it.name, it.bytes, it.folder, failed, failed && kRememberFailures, failed ? f->second : std::string()});
        }
        return out;
    }
    std::string inboxPath()
    {
        mods::ModDisc *m = mods::current();
        return m ? sa_util::u8(core::modinstall::inboxFolder(m->root())) : std::string();
    }
    void installInbox(bool askPack)
    {
        std::vector<std::string> keys;
        for (const core::modinstall::InboxItem &it : g_inbox)
        {
            const std::string key = sa_util::u8(it.path);
            if (g_inboxQueued.count(key) || g_inboxFailed.count(key))
                continue;
            g_inboxQueued[key] = it;
            keys.push_back(key);
        }
        if (kRememberFailures && keys.empty() && !g_inbox.empty())
        {
            const std::string t = "Nothing new to install.";
            pushMessage(t);
            gtasa::trainer::showToast(t);
        }
        offerPack(keys, std::string(), askPack);
        g_inbox.erase(std::remove_if(g_inbox.begin(), g_inbox.end(), [](const core::modinstall::InboxItem &i) { return g_inboxQueued.count(sa_util::u8(i.path)) != 0; }), g_inbox.end());
    }

    namespace
    {
        struct PackAsk
        {
            std::vector<std::string> paths;
            std::string name;
        };
        std::deque<PackAsk> g_packAsks;
        bool g_packAskShown = false;
    }
    void offerPack(const std::vector<std::string> &paths, const std::string &hint, bool ask)
    {
        if (paths.empty())
            return;
        if (!ask || paths.size() < 2)
        {
            for (const std::string &p : paths)
                queueDrop(p, false, std::string());
            return;
        }
        std::vector<fs::path> items;
        for (const std::string &p : paths)
            items.push_back(fs::u8path(p));
        g_packAsks.push_back({paths, core::modinstall::suggestPackName(items, hint)});
    }
    // main thread: the next waiting question, once no other text form is up
    void showPackAsk()
    {
        if (g_packAskShown || g_packAsks.empty() || ui::textform::formOpen())
            return;
        const PackAsk ask = g_packAsks.front();
        g_packAsks.pop_front();
        g_packAskShown = true;
        ui::textform::Form f;
        f.title = "KEEP THESE " + std::to_string(ask.paths.size()) + " MODS TOGETHER?";
        f.note = "They install as separate mods, but show as ONE pack in F5 > Mods: one row, one switch for all of them, and each part keeps its own switch. Name the pack. Cancel installs them without a pack.";
        f.fields.push_back({"Pack name", ask.name, 60, false});
        f.saveLabel = "Keep together";
        auto saved = std::make_shared<bool>(false);
        f.onSave = [ask, saved](const std::vector<std::string> &v) {
            *saved = true;
            const std::string name = trim(v.empty() ? std::string() : v[0]);
            for (const std::string &p : ask.paths)
                queueDrop(p, false, name);
        };
        f.onClose = [ask, saved] {
            g_packAskShown = false;
            if (!*saved)
                for (const std::string &p : ask.paths)
                    queueDrop(p, false, std::string());
        };
        ui::textform::openForm(std::move(f));
    }

    void pumpDrops()
    {
        if (!g_bootReportShown && (!g_bootReport.empty() || !g_bootFailed.empty()))
        {
            g_bootReportShown = true;
            for (const std::string &t : g_bootReport)
                pushMessage(t);
            const std::string head = g_bootReport.empty() ? std::string() : g_bootReport.size() == 1 ? g_bootReport[0] : "Installed " + std::to_string(g_bootReport.size()) + " mods from the inbox at start (details in the Mod Bay" + ui::prompts::keyOrWord(ui::prompts::device(), ", " + ui::prompts::modsKeyName(), "", "") + ").";
            for (const std::string &t : g_bootFailed)
                pushMessage(t);
            if (g_bootFailed.empty())
                gtasa::trainer::showToast(head.size() > 120 ? head.substr(0, 117) + "..." : head);
            else // a failure is what the player has to act on
                gtasa::trainer::showToast(g_bootFailed.size() == 1 ? g_bootFailed[0]
                                                                   : std::to_string(g_bootFailed.size()) + " mods could not be installed. See the launcher's Mods page.");
        }
        if (const std::vector<std::string> dropped = platform::takeDroppedPaths(); !dropped.empty())
        {
            const core::modinstall::DropPlan plan = core::modinstall::planDrops(dropped); // a folder of archives is its archives
            std::vector<std::string> items;
            for (const fs::path &p : plan.items)
                items.push_back(sa_util::u8(p));
            offerPack(items, plan.hint, true);
        }
        showPackAsk();
        pollInbox();
        Progress &pg = progress();
        if (!g_jobs.empty() && g_jobs[0].result.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        {
            const InstallResult r = g_jobs[0].result.get();
            std::string shortFailure; // [sa] phones: the toast's line for an inbox item that failed
            if (auto q = g_inboxQueued.find(g_jobs[0].path); q != g_inboxQueued.end())
            {
                std::string err;
                mods::ModDisc *mm = mods::current();
                if (r.ok && mm)
                {
                    if (!core::modinstall::inboxFinish(mm->root(), q->second, true, err))
                        pushMessage(err);
                }
                else
                {
                    if (kRememberFailures && mm)
                    {
                        core::modinstall::inboxMarkFailed(mm->root(), q->second.path, r.message);
                        shortFailure = core::modinstall::failureToast(q->second.name, r.message);
                    }
                    g_inboxFailed[q->first] = shortFailure; // stays in the folder; not tried again until the game restarts
                }
                g_inboxQueued.erase(q);
            }
            g_jobs.clear();
            pg.running = false;
            const std::string text = finishInstall(r);
            if (mods::ModDisc *mm = mods::current(); mm && mm->restartNeeded())
                noteRestartChange();
            pushMessage(text);
            gtasa::trainer::showToast(!shortFailure.empty() ? shortFailure : text.size() > 110 ? text.substr(0, 107) + "..." : text);
        }
        if (g_jobs.empty() && !g_pending.empty())
        {
            const Pending p = g_pending.front();
            g_pending.erase(g_pending.begin());
            mods::ModDisc *m = mods::current();
            if (!m)
                return;
            const fs::path root = m->root();
            pg.running = true;
            pg.cancel = false;
            pg.done = pg.total = 0;
            pg.files = pg.skipped = 0;
            {
                std::lock_guard<std::mutex> lock(pg.mutex);
                pg.source = sa_util::u8(sa_util::pathOf(p.path).filename());
            }
            pushMessage("Installing " + pg.source + " ...");
            Job j;
            j.path = p.path;
            const bool one = p.onePack;
            j.result = std::async(std::launch::async, [path = p.path, root, one, pack = p.packName] { return install(fs::u8path(path), root, one, pack); });
            g_jobs.push_back(std::move(j));
        }
    }
    bool installsRunning() { return !g_jobs.empty() || !g_pending.empty(); }

    // ---------------------------------------------------------------------------------------------------------------------------
    // control commands: mods report|conflicts|enable|disable|up|down|install|drop|formats|ui
    namespace
    {
        const char *statusName(mods::ModDisc::FileStatus s)
        {
            switch (s)
            {
            case mods::ModDisc::FileStatus::Loaded: return "loaded";
            case mods::ModDisc::FileStatus::Merged: return "merged";
            case mods::ModDisc::FileStatus::Overridden: return "overridden";
            case mods::ModDisc::FileStatus::Duplicate: return "duplicate";
            case mods::ModDisc::FileStatus::Script: return "script";
            case mods::ModDisc::FileStatus::PcFormat: return "pc-format";
            case mods::ModDisc::FileStatus::Unsupported: return "unsupported";
            case mods::ModDisc::FileStatus::Unmatched: return "unmatched";
            case mods::ModDisc::FileStatus::Skipped: return "skipped";
            case mods::ModDisc::FileStatus::Disabled: return "disabled";
            case mods::ModDisc::FileStatus::Planned: return "planned";
            }
            return "?";
        }
    }

    bool command(const std::string &verb, const std::string &rest, std::string &reply)
    {
        mods::ModDisc *m = mods::current();
        if (!m)
            return false;
        const std::string arg = trim(rest);
        if (verb == "report")
        {
            std::string out = "ok";
            for (const mods::ModDisc::ModReport &mr : m->reports())
            {
                if (!arg.empty() && lower(mr.name) != lower(arg))
                    continue;
                out += " ;; mod " + mr.name + " " + (mr.enabled ? "on" : "off") + " priority=" + std::to_string(mr.priority) + " active=" +
                       std::to_string(mr.files) + (mr.reason.empty() ? "" : " reason=\"" + mr.reason + "\"") +
                       (mr.layout.empty() ? "" : " layout=\"" + mr.layout + "\"") + (mr.id.empty() ? "" : " id=" + mr.id) +
                       (mr.updateUrl.empty() ? "" : " update_url=" + mr.updateUrl);
                for (const std::string &need : mr.missing)
                    out += " ;;   NEEDS mod \"" + need + "\" (not installed or off)";
                if (mr.hasScripts && !mr.scriptAccess)
                    out += " ;;   SCRIPT ACCESS OFF (revoked; mods allow NAME gives it back)";
                for (const mods::ModDisc::FileReport &f : mr.entries)
                    out += " ;;   " + std::string(statusName(f.status)) + " " + f.rel + (f.target.empty() ? "" : " -> " + f.target) + " | " + f.detail;
            }
            if (arg.empty())
                for (const std::string &n : newids::storeLimitNotes()) // [sa] models the game's stores had no room for
                    out += " ;; " + n;
            reply = out + (m->restartNeeded() ? " ;; restart needed" : "");
            return true;
        }
        if (verb == "chips") // each mod's chip and its one-line reason, as the menus and modresults.ini have them
        {
            std::string out = "ok";
            for (const mods::ModDisc::ModReport &mr : m->reports())
            {
                const core::modstatus::Status s = results::judge(mr).status;
                out += " ;; " + mr.name + " | " + core::modstatus::chipKey(s.chip) + " | " + s.why + " | " + std::to_string(s.n) + " | " + s.name;
            }
            reply = out;
            return true;
        }
        if (verb == "conflicts")
        {
            std::string out = "ok";
            for (const mods::ModDisc::Conflict &c : m->conflicts())
            {
                out += " ;; " + c.target + ": " + c.winner + " wins over";
                for (const std::string &l : c.losers)
                    out += " " + l;
                if (!c.note.empty())
                    out += " (" + c.note + ")";
            }
            reply = out;
            return true;
        }
        if (verb == "enable" || verb == "disable")
        {
            if (!m->setEnabled(arg, verb == "enable"))
                reply = "error no such mod: " + arg;
            else
                reply = m->reload();
            return true;
        }
        if (verb == "allow" || verb == "deny") // [sa] mods allow NAME: script access back / revoked
        {
            if (!m->setScriptAccess(arg, verb == "allow"))
                reply = "error no such mod: " + arg;
            else
            {
                reply = m->reload();
                cleo::requestReload();
            }
            return true;
        }
        if (verb == "up" || verb == "down")
        {
            if (!m->movePriority(arg, verb == "up" ? 1 : -1))
                reply = "error cannot move " + arg + " (unknown, already at the end, or priority 0)";
            else
                reply = m->reload();
            return true;
        }
        if (verb == "install")
        {
            bool one = false;
            std::string path = arg;
            if (path.size() > 4 && path.compare(path.size() - 4, 4, " one") == 0)
                one = true, path = trim(path.substr(0, path.size() - 4));
            const auto t0 = std::chrono::steady_clock::now();
            progress().running = true;
            const InstallResult r = install(fs::u8path(path), m->root(), one);
            progress().running = false;
            const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            const std::string text = finishInstall(r);
            reply = (r.ok ? "ok " : "error ") + text + " [" + std::to_string(static_cast<int>(secs * 10) / 10.0).substr(0, 5) + " s]";
            pushMessage(text);
            return true;
        }
        if (verb == "restart") // [sa] "Restart now" from the control channel (tests): starts the game again, quits this one
        {
            reply = platform::relaunchSelf() ? "ok restarting: a new process starts when this one has exited" : "error cannot restart here (phone, Windows or SA_RELAUNCH=0)";
            return true;
        }
        if (verb == "inbox") // [sa] mods inbox [install]: what waits in the mods folder / _install; install = "Install all"
        {
            g_inboxNext = {};
            pollInbox();
            if (arg == "install")
            {
                const size_t n = g_inbox.size();
                installInbox(false); // the control channel has nobody to ask
                reply = "ok queued " + std::to_string(n) + " inbox item(s); installed in the background (mods status)";
                return true;
            }
            std::string out = "ok folder=" + inboxPath() + " waiting=" + std::to_string(g_inbox.size());
            for (const core::modinstall::InboxItem &it : g_inbox)
                out += " ;; " + it.name + " " + std::to_string(it.bytes >> 10) + " KB" + (it.folder ? " folder" : "");
            reply = out;
            return true;
        }
        if (verb == "drop") // the path goes through the same queue as a drop on the window; `A|B` is several files dropped at once
        {
            size_t at = 0;
            while (at <= arg.size())
            {
                const size_t bar = arg.find('|', at);
                const std::string one = trim(arg.substr(at, bar == std::string::npos ? std::string::npos : bar - at));
                if (!one.empty())
                    platform::injectDroppedPath(one);
                if (bar == std::string::npos)
                    break;
                at = bar + 1;
            }
            reply = "ok queued; installed in the background (mods status)";
            return true;
        }
        if (verb == "status")
        {
            Progress &pg = progress();
            std::string phase, cur, src;
            pg.get(phase, cur, src);
            const auto msgs = recentMessages();
            reply = std::string("ok ") + (installsRunning() ? "running" : "idle") + " source=\"" + src + "\" phase=\"" + phase + "\" current=\"" + cur +
                    "\" files=" + std::to_string(pg.files.load()) + " skipped=" + std::to_string(pg.skipped.load()) + " read=" + std::to_string(pg.done.load()) +
                    "/" + std::to_string(pg.total.load()) + (msgs.empty() ? "" : " last=\"" + msgs.back() + "\"");
            return true;
        }
        if (verb == "meta") // [sa] mods meta NAME|FIELD|TEXT: FIELD = name author version description; the same save as the Mod Bay's Edit info form
        {
            const size_t a = arg.find('|'), b = a == std::string::npos ? a : arg.find('|', a + 1);
            const std::string mod = a == std::string::npos ? "" : arg.substr(0, a), field = b == std::string::npos ? "" : arg.substr(a + 1, b - a - 1);
            const std::string text = b == std::string::npos ? "" : arg.substr(b + 1);
            std::string why;
            const auto reps = m->reports();
            const auto it = std::find_if(reps.begin(), reps.end(), [&](const mods::ModDisc::ModReport &r) { return r.name == mod; });
            if (it == reps.end() || (field != "name" && field != "author" && field != "version" && field != "description"))
                reply = "error usage: mods meta NAME|name|author|version|description|TEXT (an installed mod's folder name)";
            else if (!meta::saveMeta(it->dir, {{field, text}}, why))
                reply = "error " + why;
            else
            {
                m->reload();
                reply = "ok saved " + field + " of " + mod + " to its mod.ini";
            }
            return true;
        }
        if (verb == "describe") // [sa] mods describe [NAME|all] [force]: readme_modbay.txt + description for mods installed before (idempotent)
        {
            std::string name = arg;
            bool force = false;
            if (name.size() >= 6 && name.compare(name.size() - 6, 6, " force") == 0)
                force = true, name = trim(name.substr(0, name.size() - 6));
            int n = 0;
            for (const mods::ModDisc::ModReport &r : m->reports())
                if ((name.empty() || name == "all" || r.name == name) && meta::describeFolder(r.dir, force))
                    ++n;
            reply = "ok described " + std::to_string(n) + " mod(s)";
            if (n)
                m->reload();
            return true;
        }
        if (verb == "formats")
        {
            std::string out = "ok";
            for (const formats::Handler &h : formats::all())
                out += " ;; " + h.ext + " " + h.what + " kind=" + std::to_string(static_cast<int>(h.kind)) + (h.hostDrawable ? " host-drawable" : "") +
                       (h.probe ? " probed" : "") + (h.unsupported.empty() ? "" : " | " + h.unsupported) +
                       (h.converts.empty() ? "" : " | " + h.converts) + (h.planned.empty() ? "" : " | " + h.planned); // [sa]
            reply = out;
            return true;
        }
        if (verb == "ui")
        {
            if (arg == "open")
                setOpen(true);
            else if (arg == "close")
                setOpen(false);
            reply = std::string("ok ") + (isOpen() ? "open" : "closed") + " installing=" + std::to_string(g_jobs.size());
            return true;
        }
        return false;
    }
}

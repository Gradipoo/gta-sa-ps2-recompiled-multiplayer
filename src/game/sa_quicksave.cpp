// [sa] See sa_quicksave.h. Everything runs on the game thread but the public functions marked otherwise and the file writing.
#include "game/sa_quicksave.h"

#include "game/sa_addr.h"
#include "game/sa_guest.h"
#include "game/sa_hook.h"
#include "game/sa_cleo_memshim.h"
#include "game/sa_mapsave.h"
#include "game/sa_net.h"
#include "game/sa_net_fight.h"
#include "game/sa_overlay_swap.h"
#include "game/sa_overlays.h"
#include "game/sa_script.h"
#include "game/sa_textmod.h"
#include "game/sa_trainer.h"
#include "game/sa_toolkeys.h"
#include "platform/platform.h"
#include "ps2_runtime.h"
#include "runtime/ps2_control.h"
#include "runtime/ps2_overlay_table.h"
#include "settings/settings.h"
#include "ui/ask_card.h"
#include "ui/gametext.h"
#include "ui/settings_menu.h"
#include "util/clock.h"
#include "util/env.h"
#include "util/playtime.h"
#include "util/settings_rows.h"
#include "util/strfmt.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace gtasa::quicksave
{
    namespace
    {
        using namespace ::gtasa::addr::worldrender::quicksave;
        namespace a = ::gtasa::addr;
        namespace files = sa_util::quicksave;
        using sa_guest::rd32, sa_guest::rd8;
        using sa_str::fmt;
        using Fn = PS2Runtime::RecompiledFunction;

        constexpr const char *kSaveKey = "controls.quicksave_key", *kLoadKey = "controls.quickload_key";
        constexpr double kAskSeconds = 4.0;

        bool g_on = false;
        PS2Runtime *g_runtime = nullptr;

        void logSave(const std::string &text) { std::fprintf(stderr, "[quicksave] %s\n", text.c_str()); }

        // ---- the card: while one of these is set, the game's card functions work on it and never touch the memory card ----
        std::optional<std::string> g_writing; // a save: what the game has written so far
        struct Reading
        {
            std::string bytes;
            size_t at = 0;
            int closed = 0; // the load opens the file twice: for the header, then for all of it
        };
        std::optional<Reading> g_reading;
        bool diverted() { return g_writing || g_reading; }

        double g_played = 0.0; // seconds of play since the last save of any kind

        Fn g_folder = nullptr, g_open = nullptr, g_size = nullptr, g_read = nullptr, g_write = nullptr, g_close = nullptr;
        constexpr uint32_t kOpenToWrite = 0x203u;

        void answer(uint8_t *rdram, R5900Context *ctx, uint32_t v0)
        {
            sa_guest::writeIn(rdram, kCardAnswer, static_cast<uint8_t>(kCardOk));
            SET_GPR_U32(ctx, 2, v0);
            ctx->pc = GPR_U32(ctx, 31);
        }
        PS2_GUEST_CC void folderHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (!diverted() || ctx->pc != kFnCardFolder)
                return g_folder(rdram, ctx, runtime);
            answer(rdram, ctx, 1u);
        }
        PS2_GUEST_CC void cardOpenHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (!diverted() || ctx->pc != kFnCardOpen)
            {
                if (ctx->pc == kFnCardOpen && GPR_U32(ctx, 7) == kOpenToWrite)
                    g_played = 0.0; // a save of the player's own: the autosave starts counting again
                return g_open(rdram, ctx, runtime);
            }
            if (g_reading)
                g_reading->at = 0;
            answer(rdram, ctx, 1u);
        }
        PS2_GUEST_CC void sizeHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (!diverted() || ctx->pc != kFnCardSize)
                return g_size(rdram, ctx, runtime);
            answer(rdram, ctx, files::kSaveSize);
        }
        // (card, handle, data, size) -> size
        PS2_GUEST_CC void readHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (!g_reading || ctx->pc != kFnCardRead)
                return g_read(rdram, ctx, runtime);
            const uint32_t data = GPR_U32(ctx, 6) & sa_guest::kKsegMask, size = GPR_U32(ctx, 7);
            if (sa_guest::inRam(data, size) && g_reading->at + size <= files::kSaveSize)
                std::memcpy(rdram + data, g_reading->bytes.data() + g_reading->at, size), g_reading->at += size;
            answer(rdram, ctx, size);
        }
        PS2_GUEST_CC void writeHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (!g_writing || ctx->pc != kFnCardWrite)
                return g_write(rdram, ctx, runtime);
            const uint32_t data = GPR_U32(ctx, 6) & sa_guest::kKsegMask, size = GPR_U32(ctx, 7);
            if (sa_guest::inRam(data, size) && g_writing->size() + size <= files::kSaveSize)
                g_writing->append(reinterpret_cast<const char *>(rdram + data), size);
            answer(rdram, ctx, size);
        }
        PS2_GUEST_CC void closeHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (!diverted() || ctx->pc != kFnCardClose)
                return g_close(rdram, ctx, runtime);
            if (g_reading)
                ++g_reading->closed;
            answer(rdram, ctx, 1u);
        }

        // ---- when ----
        uint32_t pedNow() { return rd32(a::kPlayersPed); }
        bool missionRuns(std::string *names = nullptr) // and, for the checks, the names of all scripts
        {
            uint32_t s = rd32(a::kActiveScripts);
            bool mission = false;
            for (int i = 0; i < 200 && sa_guest::inRam(s, 0xE0); ++i, s = rd32(s))
            {
                mission |= rd8(s + kScriptMission) != 0;
                if (names)
                    *names += " " + sa_guest::readCString(trainer::guestRam(), s + kScriptName, 8) + (rd8(s + kScriptExternal) ? "*" : "") + (rd8(s + kScriptMission) ? "!" : "");
            }
            return mission;
        }

        // in a car or on a bike that drives: CJ can stand where it is. Not a plane, boat or train, not in the middle of a jump
        bool onWheels(uint32_t vehicle)
        {
            const uint32_t type = rd8(vehicle + kVehType);
            return (type <= 2 || type == 9 || type == 10) && std::fabs(sa_guest::rdf(vehicle + a::net::kMoveSpeed + 8)) < 0.06f;
        }

        // Why the game can't be saved at this moment, "" when it can
        const char *unsafeNow()
        {
            if (net::connected()) // the others' world goes on, and the place, the car and the weapons may belong to a race or a fight
                return TR_NOOP("You can't save in a multiplayer game.");
            const uint32_t ped = pedNow();
            if (!ped || trainer::pictureCovered() || rd8(kLeaveGame))
                return TR_NOOP("You can't save right now.");
            if (missionRuns() || trainer::missionReplay() || sa_guest::onMission())
                return TR_NOOP("You can't save during a mission.");
            if (rd32(kGangWarState))
                return TR_NOOP("You can't save during a gang war.");
            const uint32_t flags = rd32(ped + a::net::kPedFlags);
            const bool driving = flags & a::net::kPedInVehicle;
            if (driving && !onWheels(rd32(ped + a::net::kPedVehicle)))
                return TR_NOOP("Get out of the vehicle first.");
            if (!driving && !(flags & a::net::kPedOnGround))
                return TR_NOOP("You can't save in the air or in water.");
            if (rd32(a::kCurrArea))
                return TR_NOOP("Go outside first.");
            if (sa_guest::rd16(a::kPad0DisableControls) || rd8(a::kFadeValue) || rd32(ped + a::net::kPedHealth) == 0) // a fade: a script moves CJ, or the hospital
                return TR_NOOP("You can't save right now.");
            return "";
        }

        // ---- saving ----
        OverlaySwap g_card;
        std::atomic<int> g_askSlot{0};
        std::atomic<bool> g_askSave{false}, g_force{false}; // force: a check asks what a save at an unsafe moment does
        bool g_busy = false, g_due = false; // due: an autosave waits for a safe moment
        double g_beforeAt = 0.0;             // when the save before a mission was made, 0: none in this run
        int g_beforeSchool = 0;              // it was made at this school (files::School)
        std::atomic<bool> g_retryOffer{false}; // that mission failed: Quick load takes the save before it too
        double g_dueAt = 0.0;                // the one after a mission, 0: none
        double g_lastMs = 0.0;
        std::string g_last = "none";

        std::mutex g_filesMu;
        std::vector<Info> g_files;
        std::array<Info, files::kSlots> g_slots;
        bool g_filesKnown = false, g_slotsKnown = false;
        void filesChanged()
        {
            std::lock_guard<std::mutex> l(g_filesMu);
            g_filesKnown = g_slotsKnown = false;
        }

        // one file at a time, off the game thread; the end of the program waits for it
        struct Writer
        {
            std::thread t;
            void wait()
            {
                if (t.joinable())
                    t.join();
            }
            ~Writer() { wait(); }
        } g_writer;

        std::filesystem::path slotFolder() { return PS2Runtime::getIoPaths().mcRoot / files::kSlotFolder; }
        void writeOut(std::string save, Info info, int slot)
        {
            g_writer.wait();
            g_writer.t = std::thread([save = std::move(save), info, slot]() mutable {
                const std::string why = slot ? files::storeSlot(slotFolder(), save, slot, info) : files::storeSave(quickFolder(), save, info);
                filesChanged();
                logSave(why.empty() ? "saved " + sa_util::u8(info.path.filename()) : "not saved: " + why);
                if (why.empty() && info.kind == Kind::Mission) // silent: it is made at every visit
                    return;
                if (why.empty() && slot)
                    return trainer::showToast(ui::gametext::tagged("Saved in slot {0}", {std::to_string(slot)}));
                trainer::showToast(!why.empty() ? TR_NOOP("Not saved: the file could not be written.") : info.kind == Kind::Auto ? TR_NOOP("Autosaved") : TR_NOOP("Quick save made"));
            });
        }

        // the named zone the player stands in, the smallest one: where its text key is, 0 outside all of them
        uint32_t zoneKey()
        {
            const uint32_t at = rd32(pedNow() + a::net::kEntMatrix);
            const float pos[3] = {sa_guest::rdf(at + 0x30), sa_guest::rdf(at + 0x34), sa_guest::rdf(at + 0x38)};
            uint32_t best = 0;
            int smallest = INT32_MAX;
            for (uint32_t i = 0, n = std::min(sa_guest::rd16(kZoneCount), 400u); i < n; ++i)
            {
                const uint32_t zone = kZones + i * kZoneSize;
                int lo[3], hi[3];
                bool inside = true;
                for (uint32_t k = 0; k < 3; ++k)
                {
                    lo[k] = sa_guest::rd16s(zone + kZoneBox + 2 * k), hi[k] = sa_guest::rd16s(zone + kZoneBox + 6 + 2 * k);
                    inside = inside && pos[k] >= static_cast<float>(lo[k]) && pos[k] <= static_cast<float>(hi[k]);
                }
                if (const int size = hi[0] - lo[0] + hi[1] - lo[1]; inside && size < smallest)
                    smallest = size, best = zone + kZoneKey;
            }
            return best;
        }
        float headingDegrees() // counter-clockwise from north, as SET_CHAR_HEADING takes it
        {
            const uint32_t at = rd32(pedNow() + a::net::kEntMatrix);
            const float degrees = std::atan2(-sa_guest::rdf(at + 0x10), sa_guest::rdf(at + 0x14)) * 57.29578f;
            return degrees < 0.0f ? degrees + 360.0f : degrees;
        }

        void saveFailed(const std::string &why)
        {
            g_last = "failed: " + why;
            logSave(g_last);
            trainer::showToast(TR_NOOP("You can't save right now."));
        }

        struct Job
        {
            Info info;
            std::string save;
            int slot = 0; // the player's own, 0: a quick save or autosave
        };
        // The game leaves a player who sits in a vehicle out of the save (0x895774), and a load without one never ends: for the length
        // of the save call he counts as on foot. The save then has him standing where the vehicle is, without the vehicle.
        bool g_wasDriving = false;
        void countAsOnFoot(bool onFoot)
        {
            const uint32_t at = pedNow() + a::net::kPedFlags, flags = rd32(at);
            if (onFoot)
                g_wasDriving = flags & a::net::kPedInVehicle;
            if (g_wasDriving)
                sa_guest::writeIn(trainer::guestRam(), at, onFoot ? flags & ~a::net::kPedInVehicle : flags | a::net::kPedInVehicle);
        }

        // what the game wrote is complete: "" or why not
        std::string taken(Job &job, uint32_t answer)
        {
            g_lastMs = sa_clock::nowMsF() - g_lastMs;
            g_card.out();
            countAsOnFoot(false);
            job.save = std::move(*g_writing);
            g_writing.reset();
            g_last = fmt<96>("ok v0=%u bytes=%zu ms=%.2f", answer, job.save.size(), g_lastMs);
            if (answer == 0)
                return "the game could not save";
            job.info.time = std::time(nullptr);
            job.info.heading = headingDegrees();
            job.info.title = sa::textmod::gameToUtf8(job.save.substr(9, 100).c_str());
            return files::saveProblem(job.save);
        }

        // the steps: the game's save function, the name of the place, the file
        trainer::GuestStep saveStep(Job &job, uint32_t v0, int stage)
        {
            trainer::GuestStep s;
            if (stage == 0)
            {
                std::string why;
                if (!g_card.in("mc.nm", why))
                    return g_busy = false, saveFailed(why), s;
                mapsave::overlayLoaded(*g_runtime, "mc.nm"), cardOverlayLoaded(*g_runtime, "mc.nm");
                if (!g_on)
                    return g_card.out(), g_busy = false, saveFailed("no hooks"), s;
                g_writing.emplace().reserve(files::kSaveSize);
                g_lastMs = sa_clock::nowMsF();
                countAsOnFoot(true);
                return s.done = false, s.addr = kFnSave, s;
            }
            if (stage == 1)
            {
                if (const std::string why = taken(job, v0); !why.empty())
                    return g_busy = false, saveFailed(why), s;
                if (const uint32_t key = zoneKey())
                    return s.done = false, s.addr = a::kFnTextGet, s.a[0] = kTheText, s.a[1] = key, s;
            }
            else
                job.info.place = sa::textmod::gameToUtf8(sa_guest::readCString(trainer::guestRam(), v0, 40));
            g_busy = false;
            if (job.info.kind != Kind::Mission)
                g_played = 0.0, g_due = false;
            writeOut(std::move(job.save), job.info, job.slot);
            return s;
        }
        void startSave(Kind kind, int slot = 0)
        {
            auto job = std::make_shared<Job>();
            job->info.kind = kind, job->slot = slot;
            job->info.school = kind == Kind::Mission ? g_beforeSchool : 0;
            g_busy = trainer::postGuest([job](uint32_t, uint32_t v0, int stage) { return saveStep(*job, v0, stage); });
        }

        // ---- the autosave: the time played and the missions finished ----
        bool hiddenDefault(const char *setting) { return ps2control::hiddenMode() && !settings::overridden(setting); } // hidden test runs: only when asked for
        std::atomic<double> g_every{0.0}; // seconds, from the control command (checks); 0: the setting
        double autoSeconds() { return g_every > 0.0 ? g_every.load() : hiddenDefault("save.auto") ? 0.0 : settings::value("save.auto") * 60.0; }
        bool afterMission() { return settings::value("save.mission") != 0 && !hiddenDefault("save.mission"); }
        bool beforeMission() { return settings::value("save.before") != 0 && !hiddenDefault("save.before"); }
        constexpr double kAfterMissionSeconds = 6.0; // the "mission passed" text and its music come first

        constexpr double kBeforeSeconds = 300.0;         // a mission that starts this soon after the save near its letter is the one it is for
        constexpr double kSchoolSeconds = 3600.0;        // a school: one test after the other, and the tapes between them
        bool g_visited = false;                          // saved for this visit to a letter
        void askAgain()
        {
            ui::askcard::Ask ask;
            ask.title = g_beforeSchool ? TR_NOOP("Test failed") : TR_NOOP("Mission failed"), ask.text = TR_NOOP("Go back to before it and try again?");
            ask.yes = TR_NOOP("Try again"), ask.no = TR_NOOP("No");
            ask.key = settings::value(kLoadKey);
            ask.onYes = [] {
                g_retryOffer = false;
                for (const Info &i : quickSaves())
                    if (i.kind == Kind::Mission)
                        return load(i.path);
            };
            ui::askcard::showCard(std::move(ask));
        }
        void watchMissions()
        {
            static bool running = false, hasBefore = false; // hasBefore: there is a save from right before the one that runs
            static double tellUntil = 0.0;                  // a mission failed: say how to try again, once CJ is free
            static uint64_t passed = 0; // the last mission passed, when this one began
            static bool died = false;   // in it
            const uint64_t now = rd32(kLastMission) | uint64_t(rd32(kLastMission + 4)) << 32;
            const bool runs = missionRuns();
            if (runs && !running)
            {
                ui::askcard::hideCard();
                passed = now, tellUntil = 0.0, g_retryOffer = died = false;
                hasBefore = g_beforeAt > 0.0 && sa_clock::nowSeconds() - g_beforeAt < (g_beforeSchool ? kSchoolSeconds : kBeforeSeconds);
            }
            died |= runs && rd32(pedNow() + a::net::kPedHealth) == 0;
            const bool lost = died || !g_beforeSchool; // who walks out of a school has not failed
            if (!runs && running && now != passed && afterMission())
                g_dueAt = sa_clock::nowSeconds() + kAfterMissionSeconds;
            else if (!runs && running && now == passed && hasBefore && lost && beforeMission())
                tellUntil = sa_clock::nowSeconds() + 90.0, g_retryOffer = true, g_visited = true; // (no new save over it while he is still there)
            running = runs;
            if (tellUntil > 0.0 && !*unsafeNow()) // after the hospital or the police station
            {
                if (sa_clock::nowSeconds() < tellUntil)
                    askAgain();
                tellUntil = 0.0;
            }
        }

        // save.before: a silent save when the player comes near the letter of somebody who gives missions, one of them kept;
        // after a mission that failed a line says how to load it.
        // school: which one it is, when it is the icon of a school
        float missionLetter(const float *pos, int &school) // how far the nearest one on the radar is
        {
            constexpr uint8_t kSchool = 36;
            constexpr uint8_t kLetters[] = {8, 12, 13, 15, 16, 23, 24, 25, 28, 34, 37, 38, 40, 42, 43, 44, 46, 47}; // eRadarSprite: the contacts
            namespace n = a::net;
            float best = 1e9f;
            for (uint32_t i = 0; i < n::kTraceCount; ++i)
            {
                const uint32_t t = a::kRadarTrace + i * n::kTraceSize;
                const uint8_t sprite = rd8(t + n::kTraceSprite);
                if (!(rd8(t + n::kTraceFlags) & n::kTraceInUse) || (sprite != kSchool && !std::count(std::begin(kLetters), std::end(kLetters), sprite)))
                    continue;
                const float x = sa_guest::rdf(t + n::kTracePos), y = sa_guest::rdf(t + n::kTracePos + 4);
                if (const float far = std::hypot(x - pos[0], y - pos[1]); far < best) // Las Venturas, Bayside, San Fierro
                    best = far, school = sprite != kSchool ? files::NoSchool : x > 0.0f ? files::Bike : y > 1500.0f ? files::Boat : files::Driving;
            }
            // the flying school has no icon of its own, only the airstrip's, which changes; its script runs while it is open
            if (const float far = std::hypot(418.0f - pos[0], 2536.0f - pos[1]); far < best && far < 100.0f)
                if (std::string names; missionRuns(&names), (names + " ").find(" psch") != std::string::npos)
                    best = far, school = files::Flying;
            return best;
        }
        void beforeTick()
        {
            constexpr float kNear = 30.0f, kAway = 60.0f;
            const uint32_t at = rd32(pedNow() + a::net::kEntMatrix) + a::net::kMatrixPos;
            int school = 0;
            const float pos[2] = {sa_guest::rdf(at), sa_guest::rdf(at + 4)}, far = missionLetter(pos, school);
            if (far > kAway)
                g_visited = false;
            else if (far < kNear && !g_visited && !*unsafeNow())
                g_visited = true, g_beforeAt = sa_clock::nowSeconds(), g_beforeSchool = school, startSave(Kind::Mission);
        }
        void autosaveTick()
        {
            static double last = 0.0;
            const double t = sa_clock::nowSeconds();
            const double gap = sa_util::playtime::countedGap(t - std::exchange(last, t));
            if (!pedNow() || trainer::pictureCovered())
                return;
            watchMissions();
            g_played += gap;
            if (const double every = autoSeconds(); (every > 0.0 && g_played >= every) || (g_dueAt > 0.0 && t >= g_dueAt))
                g_due = true, g_dueAt = 0.0;
            static double calm = 0.0; // since when a save is safe: not in the second a door opens or a car lands
            if (*unsafeNow())
                calm = t;
            if (g_due && t - calm > 1.0)
                startSave(Kind::Auto);
            else if (beforeMission())
                beforeTick();
        }

        // ---- loading ----
        std::mutex g_loadMu;
        std::optional<std::filesystem::path> g_askLoad;

        float g_heading = 0.0f;
        constexpr double kLoadSeconds = 60.0; // a load that did not read the file until then will not
        double g_readUntil = 0.0;
        double g_turnUntil = 0.0; // after a load: the player still has to look the way he did

        void turnPlayer()
        {
            uint32_t handle = 0;
            if (sa_clock::nowSeconds() > g_turnUntil)
                g_turnUntil = 0.0;
            else if (pedNow() && cleo::memshim::handleOf({trainer::guestRam(), PS2_RAM_SIZE}, 'c', pedNow(), handle))
            {
                g_turnUntil = 0.0;
                script::call(0x0173, {script::Arg::integer(static_cast<int32_t>(handle)), script::Arg::real(g_heading)}, [](const script::Result &) {}); // SET_CHAR_HEADING
                script::call(0x0373, {}, [](const script::Result &) {});                                                                           // SET_CAMERA_BEHIND_PLAYER
            }
        }

        void startLoad(const std::filesystem::path &file)
        {
            Reading r;
            if (!sa_util::readFile(file, r.bytes))
                return trainer::showToast(TR_NOOP("The save is damaged."));
            if (const char *why = files::saveProblem(r.bytes); *why)
                return logSave(why), trainer::showToast(TR_NOOP("The save is damaged."));
            if (net::connected())
                return trainer::showToast(TR_NOOP("Leave the multiplayer game first."));
            if (!pedNow() || trainer::pictureCovered() || trainer::missionReplay() || g_busy)
                return trainer::showToast(TR_NOOP("You can't load right now."));
            uint8_t *ram = trainer::guestRam();
            Info info;
            files::readSaveInfo(r.bytes, info);
            g_heading = info.heading;
            g_reading = std::move(r);
            g_readUntil = sa_clock::nowSeconds() + kLoadSeconds;
            sa_guest::writeIn(ram, kLeaveGame, uint8_t(1));
            sa_guest::writeIn(ram, kLoadAsked, uint8_t(1));
            g_last = "loading";
            logSave("loading " + sa_util::u8(file.filename()));
        }

        // The game loads the newest of its own saves at the start; a newer one of ours is not loaded instead, the player is told
        void offerNewer()
        {
            namespace fs = std::filesystem;
            const std::vector<Info> ours = quickSaves();
            if (ours.empty())
                return;
            std::error_code ec;
            const fs::file_time_type mine = fs::last_write_time(ours.front().path, ec);
            for (fs::recursive_directory_iterator it(quickFolder().parent_path(), ec), end; !ec && it != end; it.increment(ec))
                if (it->path().extension() == ".b" && it->last_write_time() >= mine)
                    return;
            const std::string when = sa_clock::localStamp("%Y-%m-%d %H:%M", ours.front().time);
            trainer::showToast(ours.front().kind == Kind::Auto ? ui::gametext::tagged("There is a newer autosave ({0}): menu, Saves.", {when}) : ui::gametext::tagged("There is a newer quick save ({0}): menu, Saves.", {when}), 8.0f);
        }

        void tick() // every frame
        {
            if (g_reading)
            {
                if (sa_clock::nowSeconds() > g_readUntil)
                    return g_reading.reset(), logSave(g_last = "the game did not read the save");
                if (g_reading->closed >= 2)
                    g_reading.reset(), g_played = 0.0, g_due = false, g_dueAt = 0.0, g_turnUntil = g_heading < 0.0f ? 0.0 : sa_clock::nowSeconds() + 10.0, logSave(g_last = "loaded");
                return;
            }
            if (g_busy)
                return;
            if (g_turnUntil > 0.0)
                turnPlayer();
            static bool offered = false;
            if (!offered && pedNow() && !trainer::pictureCovered())
                offered = true, offerNewer();
            if (const int slot = g_askSlot.exchange(0); g_askSave.exchange(false) || slot)
            {
                if (const char *why = unsafeNow(); *why && !g_force)
                    trainer::showToast(why);
                else
                    startSave(Kind::Quick, slot);
                return;
            }
            std::optional<std::filesystem::path> file;
            if (rd32(a::kCutsceneLoadStatus) != 1) // a scene that still loads its people: the game takes down only one that is complete (0x27DD9C), so the load waits for that
            {
                std::lock_guard<std::mutex> l(g_loadMu);
                file.swap(g_askLoad);
            }
            if (file)
                return startLoad(*file);
            autosaveTick();
        }

        std::string quicksaveState()
        {
            std::string names;
            missionRuns(&names);
            const uint32_t ped = pedNow();
            return fmt<512>("ok flags=%08x vehicle=%d busy=%d played=%.0f last=[%s] area=%u gangwar=%u controls=%04x fade=%u mission=%d scene=%u why=[%s] scripts=", rd32(ped + a::net::kPedFlags), rd32(ped + a::net::kPedFlags) & a::net::kPedInVehicle ? rd8(rd32(ped + a::net::kPedVehicle) + kVehType) : -1, g_busy, g_played, g_last.c_str(), rd32(a::kCurrArea),
                            rd32(kGangWarState), sa_guest::rd16(a::kPad0DisableControls), rd8(a::kFadeValue), sa_guest::onMission(), rd32(a::kCutsceneLoadStatus), unsafeNow()) + names;
        }
    }

    void save() { g_askSave = true; }
    void saveTo(int slot) { g_askSlot = slot; }
    void lookAgain() { filesChanged(); }
    std::array<Info, files::kSlots> slots()
    {
        std::lock_guard<std::mutex> l(g_filesMu);
        if (!g_slotsKnown)
        {
            g_slots = files::listSlots(slotFolder()), g_slotsKnown = true;
            for (Info &i : g_slots)
                i.title = sa::textmod::gameToUtf8(i.title.c_str());
        }
        return g_slots;
    }
    void load(const std::filesystem::path &file)
    {
        std::lock_guard<std::mutex> l(g_loadMu);
        g_askLoad = file;
    }
    void loadNewest()
    {
        static std::filesystem::path asked;
        static double until = 0.0;
        for (const Info &i : quickSaves())
        {
            const bool before = i.kind == Kind::Mission;
            if (i.kind != Kind::Quick && !(before && g_retryOffer)) // the newest quick save; after a failed mission also the save before it
                continue;
            if (asked == i.path && sa_clock::nowSeconds() < until)
                return asked.clear(), g_retryOffer = false, load(i.path);
            asked = i.path, until = sa_clock::nowSeconds() + kAskSeconds;
            if (before)
                return trainer::showToast(TR_NOOP("Press again to go back to before the mission. What you did since is lost."), static_cast<float>(kAskSeconds));
            return trainer::showToast(ui::gametext::tagged("Press again to load the quick save of {0}. What you did since is lost.", {sa_clock::localStamp("%H:%M", i.time)}), static_cast<float>(kAskSeconds));
        }
        trainer::showToast(TR_NOOP("There is no quick save yet."));
    }
    std::filesystem::path quickFolder() { return PS2Runtime::getIoPaths().mcRoot / files::kFolder; }
    std::vector<Info> quickSaves()
    {
        std::lock_guard<std::mutex> l(g_filesMu);
        if (!g_filesKnown)
            g_files = files::listSaves(quickFolder()), g_filesKnown = true;
        return g_files;
    }
    std::string whyNotNow() { return unsafeNow(); }
    bool inUse() { return g_on; }

    void registerSettings()
    {
        const settings::Rows saving{"Game", "Saving"};
        saving.choice("save.auto", TR_NOOP("Autosave"), TR_NOOP("Saves by itself while you play, at a moment when that is safe. The three newest are kept, beside your own saves."),
                      {{TR_NOOP("Off"), 0}, {TR_NOOP("Every 5 minutes"), 5}, {TR_NOOP("Every 10 minutes"), 10}, {TR_NOOP("Every 15 minutes"), 15}}, 10, "SA_AUTOSAVE");
        saving.toggle("save.mission", TR_NOOP("Autosave after a mission"), TR_NOOP("Also saves after each mission you finish."), 1, "SA_AUTOSAVE_MISSION");
        saving.toggle("save.before", TR_NOOP("Save before a mission"), TR_NOOP("Saves when you come near a mission letter on the map or a school. If the mission fails, you can go back and try again. Only the newest is kept."), 1, "SA_AUTOSAVE_BEFORE");
        const settings::Rows keys{"Keyboard & mouse", "Menus"};
        keys.menuKey(kSaveKey, TR_NOOP("Quick save"), TR_NOOP("Saves where you stand, beside your own saves."), platform::KEY_F6);
        keys.menuKey(kLoadKey, TR_NOOP("Quick load"), TR_NOOP("Press it twice: loads the newest quick save."), platform::KEY_F7);
    }

    bool ownsKey(int key) { return g_on && key > 0 && (key == settings::value(kSaveKey) || key == settings::value(kLoadKey)); }
    std::string saveKeyText()
    {
        const int k = settings::value(kSaveKey);
        return k > 0 && !toolkeys::keylessScreen() ? platform::keyName(k) : "";
    }
    void frame()
    {
        if (!g_on || ui::settingsMenuWaitingForKey() || ui::settingsMenuBlocksInput())
            return;
        const auto pressed = [](const char *setting) {
            const int k = settings::value(setting);
            return k > 0 && (platform::keyPressed(k) || ps2control::keyPressed(k));
        };
        if (pressed(kSaveKey))
            save();
        else if (pressed(kLoadKey) && !ui::askcard::answerYes())
            loadNewest();
    }

    void cardOverlayLoaded(PS2Runtime &runtime, const char *name)
    {
        if (!g_on || g_close || std::strcmp(name, "mc.nm") != 0)
            return;
        const struct
        {
            uint32_t at;
            Fn hook, &orig;
        } hooks[] = {{kFnCardFolder, &folderHook, g_folder}, {kFnCardOpen, &cardOpenHook, g_open}, {kFnCardSize, &sizeHook, g_size},
                     {kFnCardRead, &readHook, g_read}, {kFnCardWrite, &writeHook, g_write}, {kFnCardClose, &closeHook, g_close}};
        for (const auto &h : hooks)
        {
            h.orig = runtime.lookupFunction(h.at);
            if (!h.orig || !ps2_overlay::wrap(h.orig, h.hook))
                g_on = false, logSave(fmt<64>("cannot hook 0x%x of MC.NM: off", h.at));
        }
    }

    void install(PS2Runtime &runtime)
    {
        g_on = sa_env::defaultOn("SA_QUICKSAVE") && trainer::guestAvailable();
        if (!g_on)
            return;
        g_runtime = &runtime;
        trainer::addFrameCallback(&tick);
        ps2control::addCommand("quicksave", [](const std::string &args, ps2control::Reply reply) {
            if (args == "save")
                return save(), reply("ok");
            if (args.rfind("saveto ", 0) == 0)
                return saveTo(std::atoi(args.c_str() + 7)), reply("ok");
            if (args.rfind("loadslot ", 0) == 0)
            {
                const int n = std::atoi(args.c_str() + 9);
                const std::filesystem::path p = n >= 1 && n <= files::kSlots ? slots()[static_cast<size_t>(n - 1)].path : std::filesystem::path();
                return p.empty() ? reply("err no save") : (load(p), reply("ok " + sa_util::u8(p.filename())));
            }
            if (args == "force 1" || args == "force 0")
                return g_force = args.back() == '1', reply("ok");
            if (args.rfind("every ", 0) == 0)
                return g_every = std::atof(args.c_str() + 6), reply("ok");
            if (args == "load") // the newest of both kinds, without the question
            {
                const std::vector<Info> all = quickSaves();
                return all.empty() ? reply("err no save") : (load(all.front().path), reply("ok " + sa_util::u8(all.front().path.filename())));
            }
            reply(quicksaveState());
        });
    }
}

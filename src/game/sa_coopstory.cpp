// [sa] Online co-op story missions: see sa_coopstory.h.
#include "game/sa_coopstory.h"
#include "game/sa_coopstory_core.h"

#include "game/sa_addr.h"
#include "game/sa_guest.h"
#include "game/sa_net.h"
#include "game/sa_net_freeroam.h"
#include "game/sa_net_world.h"
#include "game/sa_script.h"
#include "game/sa_storybuild.h"
#include "game/sa_storyhud.h"
#include "game/sa_storymarks.h"
#include "game/sa_storyprops.h"
#include "game/sa_storyscene.h"
#include "game/sa_storystage.h"
#include "game/sa_trainer.h"

#include "runtime/ps2_control.h"
#include "util/clock.h"
#include "util/env.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_set>
#include <utility>

namespace gtasa::coopstory
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        constexpr int kEveryMs = 500, kHostQuietMs = 3000, kSkipPulse = 8, kEndQuietFrames = 20;
        constexpr uint32_t kOffScriptIp = 0x14, kScriptIsMission = 0xDC;
        constexpr uint16_t kOpLaunchMission = 0x0417, kOpLoadCutscene = 0x02E4, kOpStartCutscene = 0x02E7, kOpClearCutscene = 0x02EA;
        constexpr uint16_t kOpCutsceneOffset = 0x0244, kOpMissionText = 0x054C, kOpPrintNow = 0x00BC, kOpPrintBig = 0x00BA, kOpPrintHelp = 0x03E5,
                           kOpPrint = 0x00BB, kOpPrintNumber = 0x01E4, kOpPrintNumberNow = 0x01E5, kOpPrintHelpOn = 0x0512; // 01E4 and 01E5: as PRINT and PRINT_NOW, with a number; 0512: a hint that stays until the script takes it away; [sa fork] PRINT: as PRINT_NOW, but behind the texts that wait
        constexpr uint16_t kOpClearPrints = 0x00BE, kOpClearHelp = 0x03E6; // [sa fork] they travel among the texts, with a label that is not one
        constexpr uint16_t kOpCutsceneLoaded = 0x06B9, kOpSelectInterior = 0x04BB, kOpRestoreCamera = 0x02EB, kOpFade = 0x016A;
        constexpr int kCutLoadMs = 20000, kCutPollFrames = 5;
        constexpr float kDrivesOnM = 150.0f; // [sa fork] who drives this near keeps the car after a scene
        constexpr float kLoadsM = 100.0f; // [sa fork] put on this far, the streets are loaded first
        constexpr float kHostJumpM = 30.0f; // the host's CJ, between two frames of the host's own game: nothing that drives or flies does that
        constexpr uint16_t kOpLoadSpecial = 0x023C, kOpUnloadSpecial = 0x0296, kOpLoadAllModels = 0x038B;
        // [sa] "MISSION PASSED!": the text with its cash / respect (PRINT_WITH_NUMBER_BIG), the jingle; an interior for a character
        constexpr uint16_t kOpPrintNumberBig = 0x01E3, kOpPassedTune = 0x0394, kOpAddScore = 0x0109, kOpCharArea = 0x0860;
        constexpr uint16_t kOpWarpOut = 0x0362; // [sa fork] WARP_CHAR_FROM_CAR_TO_COORD
        constexpr uint16_t kOpWantedClear = 0x0110, kOpWantedSet = 0x010D, kOpWantedAtLeast = 0x010E; // [sa fork]
        constexpr uint16_t kOpMaxWanted = 0x01F0, kOpCrime = 0x03C7; // [sa fork] SET_MAX_WANTED_LEVEL, SET_WANTED_MULTIPLIER
        constexpr uint16_t kOpDoor = 0x07FB; // [sa fork] SWITCH_ENTRY_EXIT: an entrance's name, 1 open, 0 shut
        constexpr uint32_t kOffScriptLocals = 0x3C; // a script's own 32 locals (sa_script.cpp); a mission's: addr::kMissionLocals
        constexpr int kSameTextMs = 250; // [sa fork] a script that shows its text again every frame

        const uint8_t *ram() { return trainer::guestRam(); }
        bool span(uint32_t a, uint32_t n) { return ram() && sa_guest::inSpan(a, n); }
        uint32_t r32(uint32_t a) { return span(a, 4) ? sa_guest::load<uint32_t>(ram(), a, true) : 0u; }
        uint16_t r16(uint32_t a)
        {
            uint16_t v = 0;
            if (span(a, 2))
                std::memcpy(&v, ram() + a, 2);
            return v;
        }

        // [sa fork] a variable of `script` (global: its byte offset in the script space, else its index), and the operands that may be one
        bool scriptWord(uint32_t script, bool global, uint32_t at, uint32_t &v)
        {
            const bool mission = ram()[script + kScriptIsMission] != 0;
            if (global ? at < 8 || at >= 0x20000 : at >= (mission ? 1024u : 32u))
                return false;
            const uint32_t from = global ? addr::kScriptSpace + at : (mission ? addr::kMissionLocals : script + kOffScriptLocals) + 4u * at;
            return span(from, 4) && (v = r32(from), true);
        }
        bool labelOf(uint32_t script, const uint8_t *p, size_t n, char out[9], size_t &len, bool asWritten = false)
        {
            if (labelOperand(p, n, out, len, asWritten))
                return true;
            bool global = false;
            uint32_t at = 0, w[2] = {};
            const auto word = [script](bool g, uint32_t a) { uint32_t v = 0; return scriptWord(script, g, a, v) ? v : ~0u; };
            if (!textVariable(p, n, word, global, at, len) || !scriptWord(script, global, at, w[0]) || !scriptWord(script, global, at + (global ? 4u : 1u), w[1]))
                return false;
            uint8_t raw[9] = {9};
            std::memcpy(raw + 1, w, 8);
            size_t rawLen = 0;
            return labelOperand(raw, sizeof raw, out, rawLen, asWritten) && out[0];
        }
        bool numberOf(uint32_t script, const uint8_t *p, size_t n, int32_t &v, size_t &len, bool &known)
        {
            int kind = 0;
            if (!numberOperand(p, n, v, len, kind))
                return false;
            uint32_t w = 0;
            known = kind == 0 || scriptWord(script, kind == 1, (uint32_t)v, w);
            if (kind)
                v = (int32_t)w;
            return true;
        }

        std::mutex g_mu;
        std::atomic<bool> g_onlineA{false}, g_joinedA{false};
        // the session (net thread)
        bool g_online = false, g_host = false;
        int g_myId = -1;
        std::set<int> g_players;
        float g_pos[3] = {};
        bool g_hostStill = false; // [sa fork] a joiner: the host's game stands still (its pause menu)
        // this game's own story (game thread, g_mu)
        struct Local
        {
            int16_t mission = -1;
            uint32_t missionSeq = 0, cutSeq = 0;
            bool inCut = false, sawThread = false;
            bool cutLoads = false, cutHeld = false; // [sa fork] LOAD_CUTSCENE ran, its start is to come; the host cannot move meanwhile: it is told
            bool shared = false; // one of the story's, not started as a joiner: everyone's while this game hosts (also when it was opened later)
            uint8_t ended = 0;
            char cutName[9] = {};
            int quiet = 0; // frames with no mission thread and ONMISSION clear
            float cutOffset[3] = {};
            char missionText[9] = {};
            uint32_t textSeq = 0;
            uint16_t textOp = 0;
            int16_t textFlag = 0;
            int32_t textTime = 0;
            char textLabel[9] = {};
            int32_t textNumber = 0; // [sa fork]
            TextMsg before[kTextsBefore] = {}; // [sa fork] the ones before it, the newest first
            Clock::time_point textAt{};
            bool printsGone = true, helpGone = true; // [sa fork] cleared, and none shown since
            uint8_t area = 0, cutArea = 0; // the interior its scripts last selected; the one its cutscene plays in
            char specials[10][9] = {};       // what its scripts loaded into the special character slots 1..10
            uint8_t here = 0;                // the interior its CJ is in now (net thread: netTick)
            uint32_t passSeq = 0;            // "mission passed" texts its missions showed
            char passLabel[9] = {};
            int32_t passNumber = 0, passTime = 5000;
            int16_t passStyle = 1;
            bool passHasNumber = false;
            uint8_t wantedSeq = 0, wanted = 0; // [sa fork]
            Clock::time_point wantedAt{};
            bool starsGiven = false, starsSeen = false; // the mission gave the players stars; and the host has had them
            Limits limits; // [sa fork] what its mission has set
            Doors doors;   // [sa fork] and opened
            float at[3] = {};     // where its CJ was at the last tick (netTick), and in which interior
            uint8_t atArea = 0, jumps = 0;
            bool atValid = false;
            Clock::time_point outAt{}; // [sa fork] its mission selected the streets (04BB 0) while its CJ was in a room, which was here
            float outFrom[3] = {};
        } L;
        std::atomic<bool> g_shareSpecials{false};  // the host: on a shared mission
        std::atomic<bool> g_followsA{false};       // [sa fork] a joiner: the host is on one and this game follows it
        std::atomic<uint16_t> g_specialReady{0};   // a joiner: bit k-1: slot k holds the host's character
        SkipVote g_vote; // the host's
        std::atomic<bool> g_watch{true};    // [sa fork] setWatch
        std::atomic<bool> g_inSceneA{false}; // [sa fork] inScene
        bool g_dirty = false;
        uint32_t g_skipCut = 0; // the host's game: the cutscene its vote passed for; Cross is pulsed until it ends (game thread)
        int g_skipTick = 0;
        Edge g_voteButton; // [sa fork] Cross on the host, Select on a joiner
        std::atomic<bool> g_voteRequest{false}; // `coopstory vote`
        bool g_playCuts = true; // SA_COOP_CUTSCENES=0: no joiner plays the host's cutscene: they walk around meanwhile
        // a joiner: the host's last state, and what this game did about it
        StateMsg H{};
        bool g_heard = false;
        Clock::time_point g_heardAt{}, g_fellAt{}; // g_fellAt: this player was dead or arrested
        // This game stood still (its pause menu): nothing was heard meanwhile, and that is not the host going away
        void restLocked()
        {
            static Clock::time_point last{};
            const auto now = Clock::now();
            if (g_heard && last != Clock::time_point{} && now - last > std::chrono::milliseconds(500))
                g_heardAt += now - last;
            last = now;
        }
        uint32_t g_myVoteCut = 0;
        Clock::time_point g_hostStoodAt{}; // [sa fork] the host was on the ground, or in a cutscene, for the last time
        struct Applied
        {
            uint32_t roamCut = 0;    // [sa fork] the host's cutscene (sceneOf) this player walks around during without seeing it, 0: none
            uint32_t watchedCut = 0; // or sees, and walks through (sa_storystage.h)
            uint32_t missionSeq = 0, textSeq = 0, passSeq = 0;
            uint8_t ended = 0, votes = 0xFF, wantedSeq = 0; // wantedSeq: [sa fork]
            bool passedShown = false; // the host's current mission showed "mission passed" here (no "mission is over" toast after it)
            bool first = true;
            bool catchUp = false; // [sa fork] and the host drove off then: brought again, once, when the host is on foot
            bool late = false; // [sa fork] came in the middle of the host's mission: still to be put beside the host
            char missionText[9] = {};
            char specials[10][9] = {};
            // the host's cutscene played on this game: none, loading (02E4 .. 02E5), playing (02E7 .. 02EA)
            enum Cut { kNone, kLoading, kPlaying } cut = kNone;
            uint32_t cutFor = 0; // the host's cutSeq it is for
            uint32_t cutTold = 0;  // "is playing" was said for this one
            uint8_t cutArea = 0;   // as it was loaded with
            float cutOffset[3] = {};
            uint8_t jumpSeq = 0;    // the host's jumps this game knows of
            uint8_t areaBefore = 0; // the interior this player was in when the host's cutscene took the screen
            int32_t carBefore = 0;  // [sa fork] and the vehicle this player drove (script handle): the game takes a driver out as a cutscene loads
            Clock::time_point cutEndedAt{}; // the host's last cutscene ended here: regroup checks follow
            int regroups = 0;
            Clock::time_point rodeAt{}; // [sa fork] rode along when they were to be put beside the host
            float hostAt[2] = {}; // [sa fork] where the host was then, or when this player was last brought to them
            Clock::time_point turnAt{}; // [sa fork] put beside the host, who stands: they look the same way, also when the script turns the host a little later
            float turned = 99.0f;       // as told last
            bool fell = false; // they follow the hospital or the police station here, not a cutscene
            Clock::time_point cutAt{};
            int poll = 0;
        } A;
        std::atomic<bool> g_cutLoaded{false}; // 02E5's answer (a script call's callback: no g_mu there)
        std::atomic<uint32_t> g_cutsPlayed{0}, g_cutsCleared{0}, g_textsShown{0}, g_passesShown{0};
        // a joiner's own story missions held back: the main script's marker checks that lead to a 0417 (missionTriggers), found once;
        // the one that just ran is answered "not there" when its script's next command starts (game thread)
        std::unordered_set<uint32_t> g_triggers;
        bool g_triggersFound = false;
        uint32_t g_holdPending = 0;
        std::atomic<uint32_t> g_triggersHeld{0}, g_triggerCount{0};
        constexpr uint32_t kOffScriptCond = 0xC5;
        void findTriggers()
        {
            g_triggersFound = true;
            const uint32_t base = addr::kScriptSpace;
            const uint32_t seg1 = r32(base + 3);
            if (!ram() || ram()[base] != 0x02 || seg1 < 16 || seg1 > 0x20000)
                return;
            const uint32_t seg2 = r32(base + seg1 + 3);
            const uint32_t mainSize = seg2 > seg1 && seg2 < 0x100000 ? r32(base + seg2 + 8) : 0;
            if (mainSize <= seg1 || mainSize > 0x40000 || !span(base, mainSize))
                return;
            for (uint32_t o : missionTriggers(ram() + base, seg1, mainSize))
                g_triggers.insert(base + o);
            g_triggerCount.store((uint32_t)g_triggers.size());
            std::fprintf(stderr, "[coopstory] %zu story mission triggers found in the main script (held back on joiners)\n", g_triggers.size());
        }
        uint8_t g_hostShownVotes = 0xFF;
        Clock::time_point g_sentAt{};
        uint32_t g_sent = 0, g_received = 0, g_votesIn = 0;

        bool missionThread()
        {
            uint32_t s = r32(addr::kActiveScripts);
            for (int i = 0; i < 100 && span(s, 0xE0); ++i, s = r32(s))
                if (ram()[s + kScriptIsMission])
                    return true;
            return false;
        }
        bool onMissionVar()
        {
            const uint32_t ofs = r32(addr::kOnMissionOfsVar);
            return ofs > 8 && ofs < 0x20000 && r32(addr::kScriptSpace + ofs) != 0;
        }
        int playersLocked() { return (int)g_players.size(); }
        int watchingLocked() { return g_vote.watching(g_players); } // [sa fork]
        bool sharedCutLocked()
        {
            if (!g_online)
                return false;
            if (g_host)
                return L.inCut && L.shared && playersLocked() > 1;
            // [sa fork] only who sees it: to a player who walks around without, the button is the game's
            return g_heard && (H.flags & kInCutscene) && A.watchedCut == H.cutSeq && Clock::now() - g_heardAt < std::chrono::milliseconds(kHostQuietMs);
        }
        std::string cutLabel(const char *name) { return name[0] ? std::string(name) : std::string("the cutscene"); }

        // [sa fork] A joiner's car on its way to the host: held where it was put until the ground is there
        struct Bringing
        {
            int32_t car = 0;
            float at[3] = {};
            Clock::time_point since{};
            int frames = 0;
        } g_brought; // game thread only
        std::atomic<bool> g_noRoad{false}; // no free spot for it: on foot, as before (a script call's callback: no g_mu there)

        // [sa fork] A joiner: the police limits of the host's mission count here while this game follows it, and its own come back whatever ends that. Said
        // again every few seconds, as the trainer's (a death may start the player's police anew). Nothing of it can get into a save: while a game follows a
        // mission the save disks are away and there is no quick save (sa_quicksave.cpp). The game tells its maximum (050F); the multiplier has no such command:
        // it is 1, or what this game's own scripts last set while connected (observe).
        Limits g_limits; // as set here now, -1: this game's own
        std::atomic<int> g_ownMax{-1};
        float g_ownCrime = 1.0f;
        bool g_ownAsked = false;
        // `open`: between missions while others are here, and in free roam: all six stars. The main script allows four from the start (free roam runs that
        // part of it as well), a phone call of the story five, the missions of Las Venturas six.
        void limitsLocked(bool follow, bool open)
        {
            static Clock::time_point again{};
            Limits want = follow ? limitsOf(H) : Limits{};
            if (open && !follow)
                want.max = 6;
            if (!follow && !open && g_limits.max < 0 && g_limits.crime < 0 && !g_ownAsked)
                return;
            if (!trainer::playerReady())
                return;
            const auto now = Clock::now();
            const bool due = now >= again;
            const auto crime = [](float v) { return script::call(kOpCrime, {script::Arg::real(v)}, [](const script::Result &) {}); };
            if (want.max >= 0 && !g_ownAsked)
                g_ownMax.store(-1), g_ownAsked = trainer::ownMaxWanted([](int level) { g_ownMax.store(level); });
            if (want.max >= 0 && g_ownMax.load() >= 0 && (want.max != g_limits.max || due) && trainer::setMaxWanted(want.max))
            {
                if (want.max != g_limits.max)
                    std::fprintf(stderr, "[coopstory] %s: at most %d stars (own: %d)\n", follow ? "the host's mission" : "online", want.max, g_ownMax.load());
                g_limits.max = want.max;
            }
            else if (want.max < 0 && g_ownAsked && (g_limits.max < 0 || trainer::setMaxWanted(std::max(0, g_ownMax.load()))))
                g_limits.max = -1, g_ownAsked = false;
            if (want.crime >= 0 && (want.crime != g_limits.crime || due) && crime(want.crime))
            {
                if (want.crime != g_limits.crime)
                    std::fprintf(stderr, "[coopstory] the host's mission: wanted multiplier %.2f (own: %.2f)\n", want.crime, g_ownCrime);
                g_limits.crime = want.crime;
            }
            else if (want.crime < 0 && g_limits.crime >= 0 && crime(g_ownCrime))
                g_limits.crime = -1.0f;
            if (due)
                again = now + std::chrono::seconds(5);
        }

        // [sa fork] A joiner: riots as in the host's game, between missions as well. One byte of the game; no save code reads it (its readers: kRiots).
        Riots g_riots;
        void riotsLocked(bool follow)
        {
            if (!span(addr::kRiots, 1) || !trainer::playerReady())
                return;
            const uint8_t was = ram()[addr::kRiots], now = g_riots.next(follow, H.riots == 1, was);
            if (now != was)
                sa_guest::wr8(addr::kRiots, now), std::fprintf(stderr, "[coopstory] riots: %s (own: %d)\n", now ? "on" : "off", g_riots.own < 0 ? now : g_riots.own);
        }

        // [sa fork] A joiner: the entrances the host's mission has open are opened here too, once each. They are never shut again: no command tells whether an
        // entrance is open, so shutting one could lock a door this player's own story has opened. What is open stays so until this
        // game loads a save, and may go into the ones it writes until then (coop/card-guest, or the player's own after the session). A door the mission shuts is not shut here for the same reason.
        // This game's own scripts may still shut one: it is not opened over their word.
        std::set<std::string> g_doorsHere;
        void doorsLocked(bool follow)
        {
            if (!follow || !trainer::playerReady()) // (a save being loaded: opened again after it)
                return g_doorsHere.clear();
            for (const std::string &name : doorsOf(H))
                if (!g_doorsHere.count(name) && script::call(kOpDoor, {script::Arg::text(name), script::Arg::integer(1)}, [](const script::Result &) {}))
                    g_doorsHere.insert(name), std::fprintf(stderr, "[coopstory] the host's mission opens the entrance %s\n", name.c_str());
        }

        // [sa fork] this player's wanted stars; -1: nobody to ask about
        int myStars()
        {
            namespace pop = ::gtasa::addr::worldrender::population;
            const uint32_t cj = r32(addr::kPlayersPed), data = cj && span(cj + pop::kPedPlayerData, 4) ? r32(cj + pop::kPedPlayerData) : 0u, wanted = data && span(data, 4) ? r32(data) : 0u;
            return wanted && span(wanted + pop::kWantedStars, 4) ? (int)r32(wanted + pop::kWantedStars) : -1;
        }
        uint8_t myArea() { return (uint8_t)(r32(addr::kCurrArea) & 0xFFu); }
        // [sa fork] The host stands somewhere another player can be put: on foot, with ground under them. A jump or a step off a kerb is nothing.
        bool hostStandsLocked()
        {
            const net::PlayerView &h = net::playerView(0);
            using State = sa_net::PlayerState;
            if (!h.known)
                return true;
            if (!(h.state.flags & State::InAir) || sceneOf(H))
                g_hostStoodAt = Clock::now();
            return !(h.state.flags & State::InVehicle) && h.state.pose() == State::NoPose &&
                   (!(h.state.flags & State::InAir) || (std::fabs(h.state.vel[2]) < 4.0f && Clock::now() - g_hostStoodAt < std::chrono::seconds(1)));
        }
        bool ridesHereLocked()
        {
            const net::PlayerView &me = net::playerView(g_myId);
            return me.known && (me.state.flags & sa_net::PlayerState::InVehicle);
        }
        // [sa fork] in the vehicle the host sits in: it takes this player along wherever the mission puts it
        bool ridesWithHostLocked()
        {
            const net::PlayerView &h = net::playerView(0), &me = net::playerView(g_myId);
            using State = sa_net::PlayerState;
            return h.known && me.known && me.vehicle && me.vehicle == h.vehicle && (h.state.flags & me.state.flags & State::InVehicle);
        }
        // this game's CJ to (x, y, z), out of a vehicle and out of a room first
        void bringTo(float x, float y, float z, bool rides, bool fromRoom)
        {
            if (fromRoom)
                script::call(kOpSelectInterior, {script::Arg::integer(0)}, [](const script::Result &) {});
            script::call(0x01F5, {script::Arg::integer(0), script::Arg::out()}, [=](const script::Result &r) {
                if (!r.ok || r.out.empty())
                    return;
                const script::Arg cj = script::Arg::integer(r.out[0].asInt());
                if (fromRoom)
                    script::call(kOpCharArea, {cj, script::Arg::integer(0)}, [](const script::Result &) {});
                script::call(rides ? kOpWarpOut : (uint16_t)0x00A1, {cj, script::Arg::real(x), script::Arg::real(y), script::Arg::real(z)}, [](const script::Result &) {});
            });
        }
        // The host drives, flies or swims: on the path near them (as freeroam::placeBeside), each player on a spot of their own and not where
        // the host's vehicle is. Without a path there (in the air, at sea) this player stays where they are.
        void toPathLocked(bool rides, bool fromRoom)
        {
            constexpr float kPathAway = 60.0f, kLevelAway = 25.0f, kClear = 4.0f;
            const float x = H.x, y = H.y, z = H.z;
            float sx = 0, sy = 0; // this seat's side, 2 m long
            besideHost(g_myId, 0.0f, 0.0f, sx, sy);
            script::call(0x04E4, {script::Arg::real(x), script::Arg::real(y)}, [](const script::Result &) {});                       // REQUEST_COLLISION
            script::call(0x03CB, {script::Arg::real(x), script::Arg::real(y), script::Arg::real(z)}, [](const script::Result &) {}); // LOAD_SCENE
            script::call(0x02C0, {script::Arg::real(x + 4.0f * sx), script::Arg::real(y + 4.0f * sy), script::Arg::real(z), script::Arg::out(), script::Arg::out(), script::Arg::out()},
                         [=](const script::Result &r) { // GET_CLOSEST_CHAR_NODE
                             if (!r.ok || r.out.size() < 3)
                                 return;
                             float tx = r.out[0].asFloat() + 0.5f * sx, ty = r.out[1].asFloat() + 0.5f * sy;
                             const float tz = r.out[2].asFloat();
                             if (std::hypot(tx - x, ty - y) > kPathAway || std::fabs(tz - z) > kLevelAway)
                                 return void(std::fprintf(stderr, "[coopstory] no path near the host (in the air, at sea): staying here\n"));
                             if (std::hypot(tx - x, ty - y) < kClear)
                                 tx = x + 0.5f * kClear * sx, ty = y + 0.5f * kClear * sy;
                             bringTo(tx, ty, tz, rides, fromRoom);
                         });
        }
        // [sa fork] the vehicle this player drives, 0: none
        int32_t drivesHere()
        {
            const uint32_t me = sa_guest::rd32(addr::kPlayersPed), car = me ? net::world::vehicleOf(me) : 0;
            return car && sa_guest::rd32(car + addr::net::kVehDriver) == me ? net::world::scriptHandleOf(addr::kVehPoolPtr, addr::kVehPoolStride, car) : 0;
        }
        // [sa fork] in the car another joiner drives: their game brings it, and this player with it
        bool ridesWithFriendLocked()
        {
            const net::PlayerView &me = net::playerView(g_myId);
            if (!ridesHereLocked() || !me.vehicle)
                return false;
            for (int p = 1; p < sa_net::kMaxPlayers; ++p)
                if (const net::PlayerView &v = net::playerView(p); p != g_myId && v.known && v.vehicle == me.vehicle && (v.state.flags & sa_net::PlayerState::InVehicle) && !v.state.rides())
                    return true;
            return false;
        }
        // [sa fork] The car this player drives goes along, with everybody in it: to a free place on the road near the host. False: it is none for the road.
        void tryRoadSpot(int32_t car, std::shared_ptr<const std::vector<RoadSpot>> spots, size_t k)
        {
            if (drivesHere() != car)
                return; // got out meanwhile
            if (k >= spots->size())
            {
                std::fprintf(stderr, "[coopstory] no free place on a road near the host: on foot\n");
                return g_noRoad.store(true);
            }
            const RoadSpot s = (*spots)[k];
            const auto real = [](float v) { return script::Arg::real(v); };
            const auto whole = [](int32_t v) { return script::Arg::integer(v); };
            script::call(0x0339, {real(s.pos[0] - 3.0f), real(s.pos[1] - 3.0f), real(s.pos[2] - 0.5f), real(s.pos[0] + 3.0f), real(s.pos[1] + 3.0f), real(s.pos[2] + 2.5f),
                                  whole(0), whole(1), whole(1), whole(1), whole(0)},
                         [=](const script::Result &r) { // IS_AREA_OCCUPIED: cars, people, objects
                             const uint32_t at = net::world::carOf(car);
                             if (r.ok && r.cond == 1)
                                 return tryRoadSpot(car, spots, k + 1);
                             if (!at || drivesHere() != car)
                                 return;
                             const float still[3] = {};
                             const auto none = [](const script::Result &) {};
                             net::world::writeVec(at + addr::net::kMoveSpeed, still), net::world::writeVec(at + addr::net::kTurnSpeed, still);
                             script::call(0x00AB, {whole(car), real(s.pos[0]), real(s.pos[1]), real(s.pos[2])}, none); // SET_CAR_COORDINATES
                             if (s.turned)
                                 script::call(0x0175, {whole(car), real(s.heading)}, none); // SET_CAR_HEADING
                             script::call(0x0519, {whole(car), whole(1)}, none);            // FREEZE_CAR_POSITION
                             script::call(0x0373, {}, none);                                // SET_CAMERA_BEHIND_PLAYER
                             if (g_brought.car && g_brought.car != car)
                                 script::call(0x0519, {whole(g_brought.car), whole(0)}, none);
                             g_brought = {car, {s.pos[0], s.pos[1], s.pos[2]}, Clock::now(), 0};
                             std::fprintf(stderr, "[coopstory] the car goes along: %.1f, %.1f, %.1f (place %zu of %zu)\n", s.pos[0], s.pos[1], s.pos[2], k + 1, spots->size());
                         });
        }
        bool bringCarLocked()
        {
            const int32_t car = drivesHere();
            const uint32_t at = car ? net::world::carOf(car) : 0;
            const uint8_t type = at ? sa_guest::rd8(at + 0x5D0u) : 0xFF; // eVehicleType: cars, big wheels, quads, bikes, bicycles (as sa_quicksave.cpp's onWheels)
            if (!(type <= 2 || type == 9 || type == 10) || !(sa_guest::rdf(at + addr::net::kVehHealth) > 0.0f))
                return false;
            struct Asked
            {
                std::vector<RoadSpot> nodes;
                int left = 0;
            };
            const auto asked = std::make_shared<Asked>();
            const std::array<float, 3> host{H.x, H.y, H.z};
            const int seat = g_myId;
            const auto answered = [=] {
                if (--asked->left == 0)
                    tryRoadSpot(car, std::make_shared<const std::vector<RoadSpot>>(roadSpots(asked->nodes, host.data(), seat)), 0);
            };
            script::call(0x04E4, {script::Arg::real(H.x), script::Arg::real(H.y)}, [](const script::Result &) {});                         // REQUEST_COLLISION
            script::call(0x03CB, {script::Arg::real(H.x), script::Arg::real(H.y), script::Arg::real(H.z)}, [](const script::Result &) {}); // LOAD_SCENE
            constexpr int kLooks = 17; // at the host, and all around them at 25 and 50 m
            asked->left = kLooks;
            for (int k = 0; k < kLooks; ++k)
            {
                const float out = k == 0 ? 0.0f : k <= 8 ? 25.0f : 50.0f, turn = 0.7853982f * static_cast<float>(k);
                if (!script::call(0x02C1, {script::Arg::real(H.x + out * std::cos(turn)), script::Arg::real(H.y + out * std::sin(turn)), script::Arg::real(H.z), script::Arg::out(), script::Arg::out(), script::Arg::out()},
                                  [=](const script::Result &r) { // GET_CLOSEST_CAR_NODE
                                      if (r.ok && r.out.size() >= 3)
                                          asked->nodes.push_back({{r.out[0].asFloat(), r.out[1].asFloat(), r.out[2].asFloat()}, 0.0f, false});
                                      answered();
                                  }))
                    answered();
            }
            return true;
        }
        // [sa fork] every frame, whatever became of the session: the car that was brought along is let go once the ground is there
        void holdBrought()
        {
            const int32_t car = g_brought.car;
            if (!car)
                return;
            const uint32_t at = net::world::carOf(car);
            if (!at)
                return void(g_brought = {});
            const float still[3] = {};
            net::world::writeVec(at + addr::net::kMoveSpeed, still), net::world::writeVec(at + addr::net::kTurnSpeed, still);
            const auto letGo = [car] {
                if (std::exchange(g_brought.car, 0) == car)
                    script::call(0x0519, {script::Arg::integer(car), script::Arg::integer(0)}, [](const script::Result &) {}); // FREEZE_CAR_POSITION
            };
            if (Clock::now() - g_brought.since > std::chrono::seconds(4))
                return letGo();
            if (++g_brought.frames % 5)
                return;
            const float z = g_brought.at[2];
            script::call(0x02CE, {script::Arg::real(g_brought.at[0]), script::Arg::real(g_brought.at[1]), script::Arg::real(z + 1.5f), script::Arg::out()}, [=](const script::Result &r) { // GET_GROUND_Z_FOR_3D_COORD
                if (r.ok && !r.out.empty() && r.out[0].asFloat() != 0.0f && std::fabs(r.out[0].asFloat() - z) < 3.0f && g_brought.car == car)
                    letGo();
            });
        }
        // [sa] Beside the host, outside: a joiner is never put into an interior (the entrance takes each player in by itself, with the
        // interior loaded; a teleport there left it unselected and CJ fell under the map: Ryder's barber, the pizza place). One that is
        // in an interior itself is brought out properly (back to the outside world first). False: the host is inside, nothing done.
        // [sa fork] `sceneOver`: the host's cutscene has just ended here: the interior the game shows is still the scene's, not this player's
        // `withCar`: who drives brings the car. `again`: the second look at who rode along (A.rodeAt)
        bool besideHostLocked(bool sceneOver = false, bool withCar = true, bool again = false)
        {
            if (H.area != 0)
            {
                std::fprintf(stderr, "[coopstory] the host is in interior %u: not following inside (walk in through the entrance)\n", H.area);
                return false;
            }
            if (ridesWithHostLocked()) // [sa fork] perhaps the host has just been put on foot, and that is not heard yet: another look
            {
                if (std::hypot(H.x - g_pos[0], H.y - g_pos[1]) > kLoadsM) // the streets there, for the car that arrives with them
                {
                    script::call(0x04E4, {script::Arg::real(H.x), script::Arg::real(H.y)}, [](const script::Result &) {});                         // REQUEST_COLLISION
                    script::call(0x03CB, {script::Arg::real(H.x), script::Arg::real(H.y), script::Arg::real(H.z)}, [](const script::Result &) {}); // LOAD_SCENE
                }
                return A.areaBefore = 0, A.rodeAt = Clock::now(), true;
            }
            const bool fromRoom = myArea() != 0 || A.areaBefore != 0, rides = ridesHereLocked(), stands = hostStandsLocked();
            // [sa fork] near enough, and one of the two rides (perhaps both in one car) or the host is in the air: nobody is pulled about
            if (A.areaBefore == 0 && (sceneOver || myArea() == 0) && (rides || !stands) && std::hypot(H.x - g_pos[0], H.y - g_pos[1]) < kNearM)
                return true;
            if (!fromRoom && ridesWithFriendLocked()) // [sa fork] not torn out: on foot only if that friend has left the wheel by then
            {
                if (!again)
                    A.rodeAt = Clock::now() + std::chrono::seconds(3);
                return true;
            }
            if (withCar && !fromRoom && bringCarLocked()) // [sa fork]
                return true;
            A.areaBefore = 0;
            if (!stands)
                return toPathLocked(rides, fromRoom), true;
            float x = H.x, y = H.y;
            besideHost(g_myId, H.x, H.y, x, y);
            bringTo(x, y, H.z + 0.5f, rides, fromRoom);
            A.turnAt = Clock::now(), A.turned = 99.0f;
            return true;
        }
        void turnWithHostLocked()
        {
            using State = sa_net::PlayerState;
            if (A.turnAt == Clock::time_point{})
                return;
            if (Clock::now() - A.turnAt > std::chrono::seconds(3))
                return void(A.turnAt = {});
            const net::PlayerView &h = net::playerView(0), &me = net::playerView(g_myId);
            if (!h.known || !me.known || ((h.state.flags | me.state.flags) & State::InVehicle) || H.area != 0 || myArea() != 0 || std::hypot(H.x - g_pos[0], H.y - g_pos[1]) > kNearM)
                return;
            // whoever walks looks where they want
            if (std::hypot(h.state.vel[0], h.state.vel[1]) > 0.5f || std::hypot(me.state.vel[0], me.state.vel[1]) > 0.5f || (A.turned < 90.0f && std::fabs(sa_net::Interpolator::wrapAngle(h.state.heading - A.turned)) < 0.35f))
                return;
            const float to = A.turned = h.state.heading;
            script::call(0x01F5, {script::Arg::integer(0), script::Arg::out()}, [to](const script::Result &r) {
                if (!r.ok || r.out.empty())
                    return;
                script::call(0x0173, {script::Arg::integer(r.out[0].asInt()), script::Arg::real(to * 180.0f / sa_net::kPi)}, [](const script::Result &) {}); // SET_CHAR_HEADING
                script::call(0x0373, {}, [](const script::Result &) {});                                                                                    // SET_CAMERA_BEHIND_PLAYER
            });
        }

        // [sa fork] after the host's cutscene: back to the wheel. False: this player did not drive, or the car is gone, taken or far from the host
        bool backAtWheelLocked()
        {
            const int32_t was = std::exchange(A.carBefore, 0);
            const uint32_t car = was ? net::world::carOf(was) : 0, me = sa_guest::rd32(addr::kPlayersPed);
            if (!car || !me || H.area != 0 || A.areaBefore != 0 || !(sa_guest::rdf(car + addr::net::kVehHealth) > 0.0f))
                return false;
            if (const uint32_t other = net::world::vehicleOf(me); other && other != car) // got into another one meanwhile
                return false;
            const uint32_t driver = sa_guest::rd32(car + addr::net::kVehDriver);
            float at[3];
            net::world::entityPosition(car, at);
            if ((driver && driver != me) || std::hypot(H.x - at[0], H.y - at[1]) > kDrivesOnM)
                return false;
            if (!driver)
                script::call(0x01F5, {script::Arg::integer(0), script::Arg::out()}, [was](const script::Result &r) {
                    if (r.ok && !r.out.empty() && net::world::carOf(was))
                        script::call(0x036A, {script::Arg::integer(r.out[0].asInt()), script::Arg::integer(was)}, [](const script::Result &) {}); // WARP_CHAR_INTO_CAR
                });
            return true;
        }

        // The host's cutscene on this game: its interior (04BB), LOAD_CUTSCENE <name> (+ SET_CUTSCENE_OFFSET), START_CUTSCENE once 06B9 says
        // it is loaded (02E5 answers no condition on this build, seen live) and a fade in,
        // and CLEAR_CUTSCENE, RESTORE_CAMERA_JUMPCUT and a fade in when the host's ends (what a mission script does after one).
        // Script calls only queue; their callbacks run later on the game thread and take no lock (g_cutLoaded).
        void cutLoadLocked()
        {
            char name[9] = {};
            std::memcpy(name, H.cutName, 8);
            g_cutLoaded.store(false);
            stage::begin(H.cutArea); // [sa fork]
            // the host's interior first: without it the scene plays in the dark (live: CJ's living room only showed with 04BB 3)
            script::call(kOpSelectInterior, {script::Arg::integer(H.cutArea)}, [](const script::Result &) {});
            script::call(kOpLoadCutscene, {script::Arg::text(name)}, [](const script::Result &r) {
                if (!r.ok)
                    std::fprintf(stderr, "[coopstory] LOAD_CUTSCENE failed: %s\n", r.error.c_str());
            });
            if (H.cutOffset[0] != 0.0f || H.cutOffset[1] != 0.0f || H.cutOffset[2] != 0.0f)
                script::call(kOpCutsceneOffset, {script::Arg::real(H.cutOffset[0]), script::Arg::real(H.cutOffset[1]), script::Arg::real(H.cutOffset[2])},
                             [](const script::Result &) {});
            std::memcpy(A.cutOffset, H.cutOffset, sizeof A.cutOffset);
            A.cutArea = H.cutArea;
            A.cut = Applied::kLoading, A.cutFor = sceneOf(H), A.cutAt = Clock::now(), A.poll = 0;
            std::fprintf(stderr, "[coopstory] loading the host's cutscene %s (#%u)\n", name, A.cutFor);
        }
        void cutClearLocked(const char *why)
        {
            script::call(kOpClearCutscene, {}, [](const script::Result &) {});
            if (float at[3]; stage::end(A.areaBefore, at)) // [sa fork] out of the scene's room: what follows goes by where this player is put
                std::copy(at, at + 3, g_pos);
            // back to where this player stood (a room stays the room: outside selected there, CJ fell under the map); besideHostLocked goes on outside
            script::call(kOpSelectInterior, {script::Arg::integer(A.areaBefore)}, [](const script::Result &) {});
            script::call(kOpRestoreCamera, {}, [](const script::Result &) {});
            script::call(kOpFade, {script::Arg::integer(500), script::Arg::integer(1)}, [](const script::Result &) {});
            std::fprintf(stderr, "[coopstory] the host's cutscene cleared here (%s)\n", why);
            g_cutsCleared.fetch_add(1);
            A.cut = Applied::kNone, A.cutFor = 0;
        }
        // every frame while this joiner follows a host cutscene
        void cutStepLocked()
        {
            const uint32_t scene = sceneOf(H);
            const bool plays = (H.flags & kInCutscene) != 0;
            if (A.cut == Applied::kLoading)
            {
                if (scene != A.cutFor)
                    cutClearLocked("the host's ended before it loaded here"); // not left dark until the 20 s give-up
                else if (g_cutLoaded.load())
                {
                    if (plays) // else it is ready before the host's: it waits
                    {
                        // the host's script may have named its place after the loading had begun
                        if (H.cutArea != A.cutArea)
                            script::call(kOpSelectInterior, {script::Arg::integer(H.cutArea)}, [](const script::Result &) {});
                        if (std::memcmp(H.cutOffset, A.cutOffset, sizeof A.cutOffset) != 0)
                            script::call(kOpCutsceneOffset, {script::Arg::real(H.cutOffset[0]), script::Arg::real(H.cutOffset[1]), script::Arg::real(H.cutOffset[2])},
                                         [](const script::Result &) {});
                        script::call(kOpStartCutscene, {}, [](const script::Result &) {});
                        script::call(kOpFade, {script::Arg::integer(500), script::Arg::integer(1)}, [](const script::Result &) {});
                        A.cut = Applied::kPlaying;
                        g_cutsPlayed.fetch_add(1);
                        std::fprintf(stderr, "[coopstory] playing the host's cutscene (#%u)\n", A.cutFor);
                    }
                }
                else if (Clock::now() - A.cutAt > std::chrono::milliseconds(kCutLoadMs))
                    cutClearLocked("did not load in 20 s");
                else if (++A.poll % kCutPollFrames == 0)
                    script::call(kOpCutsceneLoaded, {}, [](const script::Result &r) {
                        if (r.ok && r.cond == 1)
                            g_cutLoaded.store(true);
                    });
                return;
            }
            if (A.cut == Applied::kPlaying && scene != A.cutFor)
                cutClearLocked(scene ? "the host is on its next cutscene" : "the host's ended");
        }

        // once per game frame (game thread)
        void frame()
        {
            std::lock_guard<std::mutex> lock(g_mu);
            holdBrought(); // [sa fork]
            restLocked();
            g_inSceneA.store(g_online && (g_host ? L.inCut && L.shared && playersLocked() > 1 : A.cut == Applied::kPlaying), std::memory_order_relaxed);
            const bool watches = g_watch.load(std::memory_order_relaxed);
            const bool hears = g_online && !g_host && g_heard && Clock::now() - g_heardAt < std::chrono::milliseconds(kHostQuietMs);
            const bool follows = hears && (H.flags & kOnMission) && L.mission < 0;
            limitsLocked(follows, (g_online || net::freeroam::freeroamChosen()) && L.mission < 0), doorsLocked(follows), riotsLocked(hears);
            build::frame(follows); // [sa fork]
            if (!g_online || g_host)
                hud::frame(false), props::frame(false), marks::frame(false), scene::frame(scene::Host::Gone, g_pos, H.area, watches);
            if (!g_online && !A.watchedCut && L.mission < 0)
                return;
            // this game's own mission: over once its thread is gone and ONMISSION is clear for a moment
            if (L.mission >= 0)
            {
                const bool thread = missionThread();
                L.sawThread |= thread;
                L.quiet = (!thread && (!onMissionVar() || net::missionsHeld()) && L.sawThread) ? L.quiet + 1 : 0; // [sa fork] held: ONMISSION is a joiner's lock by now
                if (L.quiet >= kEndQuietFrames)
                {
                    std::fprintf(stderr, "[coopstory] mission %d ended\n", L.mission);
                    L.mission = -1, L.sawThread = false, L.quiet = 0, L.ended = (uint8_t)(L.ended + (L.shared ? 1 : 0)), g_dirty = true, L.shared = false;
                    hud::forgetMine(), props::forgetMine(), marks::forgetMine(), scene::forgetMine(), build::forgetMine();
                    L.limits = {}, L.doors = {};
                    L.inCut = L.cutLoads = L.cutHeld = false;
                }
            }
            if (!g_online && !A.watchedCut) // [sa fork] offline the own mission is only watched
                return;
            if (g_online && g_host)
            {
                if (L.inCut && L.shared && playersLocked() > 1)
                {
                    g_vote.keepOnly(g_players);
                    if (g_vote.passNow(watchingLocked()))
                    {
                        g_skipCut = L.cutSeq, g_skipTick = 0, g_dirty = true;
                        std::fprintf(stderr, "[coopstory] skip vote passed (%d/%d): skipping %s\n", g_vote.votes(), votesNeeded(watchingLocked()), L.cutName);
                        if (watchingLocked() > 1) // [sa fork] else the host has just pressed skip, as alone
                            trainer::showToast("Skip vote passed: skipping the cutscene");
                    }
                    else if (g_vote.votes() != g_hostShownVotes && g_vote.votes() > 0 && !g_vote.passed())
                        trainer::showToast("Skip " + cutLabel(L.cutName) + "? " + std::to_string(g_vote.votes()) + "/" +
                                               std::to_string(votesNeeded(watchingLocked())) + " voted. Cross: vote to skip",
                                           4.0f);
                    g_hostShownVotes = (uint8_t)g_vote.votes();
                }
                else
                    g_hostShownVotes = 0xFF;
                return;
            }
            // a joiner: follow the host's story
            const bool hostThere = g_online && g_heard && Clock::now() - g_heardAt < std::chrono::milliseconds(kHostQuietMs);
            g_followsA.store(hostThere && (H.flags & kOnMission) && L.mission < 0, std::memory_order_relaxed);
            hud::frame(hostThere && (H.flags & kOnMission) && L.mission < 0, g_hostStill), props::frame(hostThere && (H.flags & kOnMission) && L.mission < 0), marks::frame(hostThere && (H.flags & kOnMission) && L.mission < 0);
            using SceneHost = scene::Host;
            const SceneHost sceneHost = !g_online ? SceneHost::Gone : !hostThere ? SceneHost::Silent : (H.flags & kInCutscene) || A.watchedCut ? SceneHost::Cutscene
                                        : (H.flags & kOnMission) && L.mission < 0 ? SceneHost::Mission : SceneHost::Idle;
            if (const float at[3] = {H.x, H.y, H.z}; scene::frame(sceneHost, at, H.area, A.watchedCut || (watches && !A.roamCut)))
                besideHostLocked(); // out of the room the mission had taken everybody into
            if (!hostThere)
            {
                A.roamCut = 0; // [sa fork]
                if (A.cut != Applied::kNone)
                    cutClearLocked("the host is gone");
                if (A.watchedCut)
                {
                    A.watchedCut = 0, backAtWheelLocked();
                    std::fprintf(stderr, "[coopstory] the host is gone: no longer in its cutscene\n");
                }
                if (!g_online)
                    A = Applied{}, g_heard = false, g_specialReady.store(0), g_noRoad.store(false);
                return;
            }
            hostStandsLocked(); // keeps its time
            if (A.first && L.mission >= 0 && !A.watchedCut) // [sa fork] this player's own mission is still being ended: the host's comes after it
                return;
            if (A.first || H.missionSeq < A.missionSeq) // what the host did before this game joined (its offline opening missions too) is not news
            {
                A.missionSeq = H.missionSeq, A.ended = H.ended, A.textSeq = H.textSeq, A.passSeq = H.passSeq, A.jumpSeq = H.jumpSeq, A.wantedSeq = H.wantedSeq;
                if (H.flags & kOnMission) // but the mission the group is on is: beside the host, with its latest text
                {
                    A.late = true, A.textSeq -= H.textSeq ? 1u : 0u;
                    std::fprintf(stderr, "[coopstory] joined in the middle of the host's mission %d\n", H.mission);
                    trainer::showToast("Your friends are on a mission: you join them", 5.0f);
                }
            }
            // the mission's text table, then its texts (PRINT_NOW / PRINT_BIG / PRINT_HELP by key, in this game's language)
            if ((H.flags & kOnMission) && H.missionText[0] && std::strncmp(H.missionText, A.missionText, 8) != 0)
            {
                std::memcpy(A.missionText, H.missionText, 8);
                script::call(kOpMissionText, {script::Arg::text(A.missionText)}, [](const script::Result &) {});
                std::fprintf(stderr, "[coopstory] the host's mission text %s loaded\n", A.missionText);
            }
            // the host's special characters into the same slots here, so its Big Smoke is a copy of Big Smoke (sa_networld)
            for (int k = 0; k < 10; ++k)
            {
                char want[9] = {};
                if (H.flags & kOnMission)
                    std::memcpy(want, H.specials[k], 8);
                if (std::strncmp(want, A.specials[k], 8) == 0)
                    continue;
                std::memcpy(A.specials[k], want, 9);
                const uint16_t bit = (uint16_t)(1u << k);
                g_specialReady.fetch_and((uint16_t)~bit); // its copies go until it is loaded
                if (!want[0] || L.mission >= 0)
                    continue; // none, or this game's own mission uses the slots
                script::call(kOpLoadSpecial, {script::Arg::integer(k + 1), script::Arg::text(want)}, [](const script::Result &) {});
                script::call(kOpLoadAllModels, {}, [bit](const script::Result &r) {
                    if (r.ok)
                        g_specialReady.fetch_or(bit);
                });
                std::fprintf(stderr, "[coopstory] the host's special character %s loaded into slot %d\n", want, k + 1);
            }
            if (H.textSeq != A.textSeq)
            {
                // [sa fork] every one since the last state, in order; the mission's last ones ("MISSION FAILED!") also when it is over by now
                const bool its = (H.flags & kOnMission) || H.ended != A.ended;
                for (const TextMsg &t : textsSince(H, A.textSeq))
                {
                    if (!its)
                        break;
                    char label[9] = {};
                    std::memcpy(label, t.label, 8);
                    if (t.op == kOpPrintHelp)
                        script::call(kOpPrintHelp, {script::Arg::text(label)}, [](const script::Result &) {});
                    else if (t.op == kOpPrintNow || t.op == kOpPrintBig || t.op == kOpPrint)
                        script::call(t.op, {script::Arg::text(label), script::Arg::integer(t.time), script::Arg::integer(t.flag)}, [](const script::Result &) {});
                    else if (t.op == kOpPrintNumberBig || t.op == kOpPrintNumber || t.op == kOpPrintNumberNow) // [sa fork]
                        script::call(t.op, {script::Arg::text(label), script::Arg::integer(t.number), script::Arg::integer(t.time), script::Arg::integer(t.flag)}, [](const script::Result &) {});
                    else if (t.op == kOpClearPrints || t.op == kOpClearHelp)
                    {
                        script::call(t.op, {}, [](const script::Result &) {});
                        continue;
                    }
                    else
                        continue;
                    g_textsShown.fetch_add(1);
                    std::fprintf(stderr, "[coopstory] the host's text %s (%04X)\n", label, t.op);
                }
                A.textSeq = H.textSeq;
            }
            if (H.wantedSeq != A.wantedSeq) // [sa fork] the mission's word on the wanted level, once for each
            {
                A.wantedSeq = H.wantedSeq;
                if (((H.flags & kOnMission) || H.ended != A.ended) && L.mission < 0)
                {
                    const int level = wantedLevel(H.wanted);
                    const auto me = script::Arg::integer(0);
                    if (level || (H.wanted & kAtLeast))
                        script::call(H.wanted & kAtLeast ? kOpWantedAtLeast : kOpWantedSet, {me, script::Arg::integer(level)}, [](const script::Result &) {});
                    else
                        script::call(kOpWantedClear, {me}, [](const script::Result &) {});
                    std::fprintf(stderr, "[coopstory] the host's mission makes the wanted level %s%d\n", H.wanted & kAtLeast ? "at least " : "", level);
                }
            }
            if (H.missionSeq != A.missionSeq)
            {
                A.missionSeq = H.missionSeq, A.passedShown = false;
                if ((H.flags & kOnMission) && H.mission >= 0)
                {
                    std::fprintf(stderr, "[coopstory] the host started mission %d: beside the host\n", H.mission);
                    trainer::showToast("The host started a story mission: you play it together", 5.0f);
                    besideHostLocked();
                }
            }
            A.first = false;
            // [sa] the host passed the mission: the same "MISSION PASSED!" (and its jingle) here
            if (H.passSeq != A.passSeq)
            {
                A.passSeq = H.passSeq, A.passedShown = true;
                char label[9] = {};
                std::memcpy(label, H.passLabel, 8);
                if (label[0] && H.passHasNumber)
                    script::call(kOpPrintNumberBig, {script::Arg::text(label), script::Arg::integer(H.passNumber), script::Arg::integer(H.passTime > 0 ? H.passTime : 5000),
                                                     script::Arg::integer(H.passStyle)},
                                 [](const script::Result &) {});
                else
                    trainer::showToast("MISSION PASSED!", 5.0f);
                script::call(kOpPassedTune, {script::Arg::integer(1)}, [](const script::Result &) {});
                if (const int32_t cash = passCash(label, H.passHasNumber != 0, H.passNumber)) // everybody is paid what the text says; the story itself stays each one's own
                    script::call(kOpAddScore, {script::Arg::integer(0), script::Arg::integer(cash)}, [](const script::Result &) {});
                g_passesShown.fetch_add(1);
                std::fprintf(stderr, "[coopstory] the host passed the mission: %s %d\n", label[0] ? label : "-", H.passHasNumber ? H.passNumber : -1);
            }
            if (H.ended != A.ended)
            {
                A.ended = H.ended;
                if (!A.passedShown) // a pass already said so
                    trainer::showToast("The host's mission is over", 4.0f);
                A.passedShown = false;
            }
            // [sa fork] from the host's loading on: this game loads at the same time, so a slow one does not miss the end of the scene
            const uint32_t scene = sceneOf(H);
            const bool ownStory = L.mission >= 0 || L.inCut; // this game's own mission or cutscene: never a second one on top
            // [sa fork] who does not watch, or cannot, walks around until it is over. Chosen as it begins; who watches one sees those that follow it at once, too
            const bool roams = scene && !A.watchedCut && (A.roamCut || !watches || !g_playCuts || ownStory);
            if (roams && scene != A.roamCut)
            {
                std::fprintf(stderr, "[coopstory] the host's cutscene #%u: this player walks around meanwhile\n", scene);
                if (!A.roamCut)
                    trainer::showToast("The host is in a cutscene. Walk around until it is over", 5.0f);
                A.roamCut = scene;
            }
            if (scene && !roams && scene != A.watchedCut && ((H.flags & kInCutscene) || H.cutName[0]))
            {
                char name[9] = {};
                std::memcpy(name, H.cutName, 8);
                std::fprintf(stderr, "[coopstory] the host's cutscene %s (#%u): this player walks through it\n", name, scene);
                if (!A.watchedCut)
                    A.areaBefore = scene::leaving() ? uint8_t{0} : myArea(), A.carBefore = drivesHere();
                A.watchedCut = scene, A.votes = 0xFF;
                if (name[0] && !ownStory)
                {
                    if (A.cut != Applied::kNone)
                        cutClearLocked("the host is on its next cutscene");
                    cutLoadLocked();
                }
            }
            if ((H.flags & kInCutscene) && A.watchedCut && A.cutTold != H.cutSeq)
            {
                A.cutTold = H.cutSeq;
                trainer::showToast("You are in the host's cutscene: walk around in it. Camera button (V or Select): vote to skip", 6.0f);
            }
            // the mission moved the host's CJ: bring this player along again, so the group stays together (live: the host was put 70 m on
            // after INTRO1B and the friends were left behind). The host's game says so, frame by frame (netTick): between two states, 0.5 s
            // and more apart, a fast car or a plane goes as far.
            // [sa] not across an interior's door: the host walking into the barber or a restaurant is not the mission moving it
            if (H.jumpSeq != A.jumpSeq)
            {
                A.jumpSeq = H.jumpSeq;
                if ((H.flags & kOnMission) && !scene && !A.watchedCut && !A.roamCut && H.area == 0) // roamCut: seen to below
                {
                    std::fprintf(stderr, "[coopstory] the mission moved the host: beside the host\n");
                    A.hostAt[0] = H.x, A.hostAt[1] = H.y; // [sa fork]
                    besideHostLocked();
                }
            }
            if (A.rodeAt != Clock::time_point{} && Clock::now() - A.rodeAt > std::chrono::seconds(2)) // [sa fork]
            {
                A.rodeAt = {};
                if ((H.flags & kOnMission) && !scene && !A.watchedCut && H.area == 0 && !ridesWithHostLocked() && std::hypot(H.x - g_pos[0], H.y - g_pos[1]) > kNearM)
                    besideHostLocked(false, true, true);
            }
            if (g_noRoad.exchange(false) && (H.flags & kOnMission) && !scene && !A.watchedCut) // [sa fork]
                besideHostLocked(false, false);
            // after a cutscene the mission often walks or drives the host on by itself (live: 30 m over 20 s after INTRO1B):
            // three looks, 8, 21 and 27 s after it ended, bring this player back if it was left more than 20 m behind (live: 20 m behind
            // after about 17-20 s)
            static const int kRegroupS[] = {8, 21, 27};
            if (A.fell && std::hypot(H.x - g_pos[0], H.y - g_pos[1]) < kNearM) // [sa fork] back from the hospital: from now on as after a cutscene
                A.fell = false, A.hostAt[0] = H.x, A.hostAt[1] = H.y;
            if ((H.flags & kOnMission) && !scene && !A.roamCut && A.regroups < 3 && A.cutEndedAt != Clock::time_point{} &&
                Clock::now() - A.cutEndedAt > std::chrono::seconds(kRegroupS[A.regroups]))
            {
                ++A.regroups;
                const float dx = H.x - g_pos[0], dy = H.y - g_pos[1];
                // [sa] not while either is inside somewhere: a player who walked into a shop stays there
                if (leftBehind(std::hypot(dx, dy), std::hypot(H.x - A.hostAt[0], H.y - A.hostAt[1]), A.fell) && H.area == 0 && myArea() == 0)
                {
                    // [sa fork] who drives after the host, or was left behind by a host who drives or flies on, is not pulled along; only who comes from
                    // the hospital is, to the path near the host
                    if (ridesHereLocked() || (!hostStandsLocked() && !A.fell))
                        std::fprintf(stderr, "[coopstory] %.0f m behind the host, on the way: left alone\n", std::sqrt(dx * dx + dy * dy));
                    else
                    {
                        std::fprintf(stderr, "[coopstory] %.0f m behind the host (its cutscene, or the hospital here): beside the host\n", std::sqrt(dx * dx + dy * dy));
                        A.hostAt[0] = H.x, A.hostAt[1] = H.y;
                        besideHostLocked();
                    }
                }
            }
            if (A.cut != Applied::kNone)
                cutStepLocked();
            if (A.cut != Applied::kNone) // [sa fork]
                stage::frame(A.cut == Applied::kPlaying, H.cutArea, g_myId);
            if (!scene && A.watchedCut)
            {
                A.watchedCut = 0;
                const bool drives = backAtWheelLocked(); // [sa fork]
                const bool far = A.areaBefore != 0 || std::hypot(H.x - g_pos[0], H.y - g_pos[1]) > kNearM; // who walked about near the host stays where they are
                std::fprintf(stderr, "[coopstory] the host's cutscene ended: %s\n", drives ? "at the wheel again" : far ? "beside the host" : "near the host");
                if (!drives && far)
                    besideHostLocked(true);
                A.areaBefore = 0, A.cutEndedAt = Clock::now(), A.regroups = 0, A.fell = false, A.hostAt[0] = H.x, A.hostAt[1] = H.y;
            }
            if (!scene && A.roamCut) // [sa fork]
            {
                A.roamCut = 0;
                const float apart = std::hypot(H.x - g_pos[0], H.y - g_pos[1]);
                const bool down = Clock::now() - g_fellAt < std::chrono::seconds(1);
                const bool back = !ownStory && backFromRoaming(apart, (H.flags & kOnMission) != 0, down, myArea() != 0);
                std::fprintf(stderr, "[coopstory] the host's cutscene is over, %.0f m away: %s\n", apart, back ? "beside the host" : "left where this player is");
                if (back)
                {
                    trainer::showToast("The cutscene is over: back to the host", 4.0f);
                    besideHostLocked(), A.late = false;
                }
                A.cutEndedAt = Clock::now(), A.regroups = 0, A.fell = false, A.hostAt[0] = H.x, A.hostAt[1] = H.y;
            }
            // [sa fork] who came in the middle of the mission: beside the host, as soon as that is a place to be put. Then as after the hospital: looked at
            // three times more, for a host who was in the air or at sea
            if (!(H.flags & kOnMission))
                A.late = A.catchUp = false;
            else if (A.late && !scene && !A.roamCut && !A.watchedCut && H.area == 0 && trainer::playerReady())
            {
                std::fprintf(stderr, "[coopstory] came late: beside the host\n");
                A.catchUp = !hostStandsLocked();
                besideHostLocked();
                A.late = false, A.cutEndedAt = Clock::now(), A.regroups = 0, A.fell = true, A.hostAt[0] = H.x, A.hostAt[1] = H.y;
            }
            else if (A.catchUp && !scene && !A.roamCut && !A.watchedCut && H.area == 0 && trainer::playerReady() && hostStandsLocked())
            {
                A.catchUp = A.fell = false, A.regroups = 3; // the last word: who walks away now is not fetched by the looks above
                if (!ridesHereLocked() && myArea() == 0 && std::hypot(H.x - g_pos[0], H.y - g_pos[1]) > kNearM)
                    std::fprintf(stderr, "[coopstory] came late and was left behind: beside the host, who is on foot now\n"), besideHostLocked();
            }
            if (!scene && !A.roamCut && !A.watchedCut)
                turnWithHostLocked();
            if (A.watchedCut && (H.flags & kInCutscene) && H.votes != A.votes)
            {
                A.votes = H.votes;
                if (H.votes > 0)
                    trainer::showToast("Skip the cutscene? " + std::to_string(H.votes) + "/" + std::to_string(H.needed) + " voted" +
                                           (g_myVoteCut == H.cutSeq ? "" : ". Camera button (V or Select): vote to skip"),
                                       4.0f);
            }
        }

        // [sa fork] the host: its mission shows a text
        void noteText(uint16_t op, const char (&label)[9], int32_t time, int32_t flag, int32_t number)
        {
            const auto now = Clock::now();
            if (op == L.textOp && !std::memcmp(label, L.textLabel, 8) && now - L.textAt < std::chrono::milliseconds(kSameTextMs))
                return; // shown again every frame: it does not push the others out
            if (op == kOpClearPrints || op == kOpClearHelp)
            {
                if (std::exchange(op == kOpClearPrints ? L.printsGone : L.helpGone, true))
                    return; // some clear them every frame
            }
            else
                (op == kOpPrintHelp ? L.helpGone : L.printsGone) = false;
            for (int k = kTextsBefore - 1; k > 0; --k)
                L.before[k] = L.before[k - 1];
            L.before[0].op = L.textOp, L.before[0].flag = L.textFlag, L.before[0].time = L.textTime, L.before[0].number = L.textNumber;
            std::memcpy(L.before[0].label, L.textLabel, 8);
            std::memcpy(L.textLabel, label, 9);
            L.textOp = op, L.textTime = time, L.textFlag = (int16_t)flag, L.textNumber = number, L.textAt = now, ++L.textSeq, g_dirty = true;
        }

        std::string describe()
        {
            std::lock_guard<std::mutex> lock(g_mu);
            char b[1024];
            std::snprintf(b, sizeof b,
                          "ok online=%d host=%d me=%d players=%d mission=%d missionSeq=%u textSeq=%u inCut=%d cut=%s cutSeq=%u votes=%d/%d passed=%d "
                          "ended=%u passed=%u here=%u | hostState=%d hostMission=%d hostFlags=%u hostCut=%u hostVotes=%u/%u myVote=%u walksIn=%u roams=%u watching=%d cutHere=%d cutsPlayed=%u cutsCleared=%u texts=%u passesShown=%u hostArea=%u hostPassed=%u triggers=%u triggersHeld=%u specialsReady=%x shareSpecials=%d | sent=%u received=%u votesIn=%u",
                          g_online, g_host, g_myId, playersLocked(), L.mission, L.missionSeq, L.textSeq, L.inCut, L.cutName[0] ? L.cutName : "-", L.cutSeq,
                          g_vote.votes(), votesNeeded(watchingLocked()), g_vote.passed(), L.ended, L.passSeq, L.here, g_heard, H.mission, H.flags, H.cutSeq, H.votes,
                          H.needed, g_myVoteCut, A.watchedCut, A.roamCut, watchingLocked(), (int)A.cut, g_cutsPlayed.load(), g_cutsCleared.load(), g_textsShown.load(), g_passesShown.load(), H.area, H.passSeq, g_triggerCount.load(), g_triggersHeld.load(), (unsigned)g_specialReady.load(), (int)g_shareSpecials.load(), g_sent, g_received,
                          g_votesIn);
            std::string more(160, '\0'); // [sa fork]
            more.resize((size_t)std::snprintf(more.data(), more.size(), " maxWanted=%d crime=%.2f maxHere=%d,%d crimeHere=%.2f,%.2f", L.limits.max, L.limits.crime, g_limits.max, g_ownMax.load(), g_limits.crime, g_ownCrime));
            more += " riots=" + std::to_string(span(addr::kRiots, 1) ? ram()[addr::kRiots] : 0) + "," + std::to_string(g_riots.own);
            more += " doors=" + std::to_string(L.doors.open.size()) + " doorsHere=" + std::to_string(g_doorsHere.size());
            return b + more + hud::report() + props::report() + marks::report() + scene::report() + stage::report() + build::report();
        }
    }

    void observe(uint32_t script)
    {
        if (!ram() || !span(script, 0xE0))
            return;
        const uint32_t ip = r32(script + kOffScriptIp);
        if (g_joinedA.load(std::memory_order_relaxed))
        {
            // a joiner plays the host's story: its own mission markers answer "not there" (the condition byte only, between two
            // commands of one tick, as the front-door hold in sa_networld: nothing reaches a save)
            if (g_holdPending == script)
            {
                g_holdPending = 0;
                if (trainer::guestRam()[script + kOffScriptCond] != 0)
                {
                    trainer::guestRam()[script + kOffScriptCond] = 0;
                    if (g_triggersHeld.fetch_add(1) == 0)
                        std::fprintf(stderr, "[coopstory] a story mission marker held back on this joiner (the host's story is the group's)\n");
                }
            }
            if (!g_triggersFound)
                findTriggers();
            if (g_triggers.count(ip))
                g_holdPending = script;
        }
        else
            g_holdPending = 0;
        if (!span(ip, 24))
            return;
        const uint16_t op = r16(ip) & 0x7FFFu;
        if (hud::watches(op))
        {
            std::lock_guard<std::mutex> lock(g_mu);
            hud::observe(script, ip, op, ram()[script + kScriptIsMission] && L.mission >= 0 && L.shared);
        }
        if (props::watches(op))
        {
            std::lock_guard<std::mutex> lock(g_mu);
            props::observe(op, ram()[script + kScriptIsMission] && L.mission >= 0 && L.shared);
        }
        if (marks::watches(op))
        {
            std::lock_guard<std::mutex> lock(g_mu);
            marks::observe(script, ip, op, ram()[script + kScriptIsMission] && L.mission >= 0 && L.shared);
        }
        if (build::watches(op)) // [sa fork]
        {
            std::lock_guard<std::mutex> lock(g_mu);
            build::observe(script, ip, op, ram()[script + kScriptIsMission] && L.mission >= 0 && L.shared);
        }
        if (scene::watches(op))
        {
            std::lock_guard<std::mutex> lock(g_mu);
            scene::observe(op, ram() + ip + 2, ram()[script + kScriptIsMission] && L.mission >= 0 && L.shared);
        }
        if (op != kOpLaunchMission && op != kOpLoadCutscene && op != kOpStartCutscene && op != kOpClearCutscene && op != kOpCutsceneOffset &&
            op != kOpMissionText && op != kOpPrintNow && op != kOpPrintBig && op != kOpPrintHelp && op != kOpPrint && op != kOpSelectInterior && op != kOpLoadSpecial && op != kOpUnloadSpecial &&
            op != kOpPrintNumberBig && op != kOpPrintNumber && op != kOpPrintNumberNow && op != kOpPrintHelpOn && op != kOpClearPrints && op != kOpClearHelp && op != kOpWantedClear && op != kOpWantedSet && op != kOpWantedAtLeast && op != kOpMaxWanted && op != kOpCrime && op != kOpDoor)
            return;
        std::lock_guard<std::mutex> lock(g_mu);
        const uint8_t *p = ram() + ip + 2;
        switch (op)
        {
        case kOpLaunchMission:
        {
            int32_t idx = -1;
            size_t len = 0;
            if (!intOperand(p, 20, idx, len))
                return;
            L.mission = (int16_t)idx, L.sawThread = false, L.quiet = 0, g_dirty = true, L.inCut = L.cutLoads = L.cutHeld = false;
            L.shared = (!g_online || g_host) && storyMission(idx); // [sa fork] offline too: the game may be opened in the middle of it
            L.missionSeq += L.shared ? 1u : 0u;
            L.limits = {}, L.doors = {}; // [sa fork]
            hud::forgetMine(), props::forgetMine(), marks::forgetMine(), scene::forgetMine(), build::forgetMine();
            std::fprintf(stderr, "[coopstory] mission %d starts (%s)\n", idx, g_online ? (!g_host ? "joined: own story" : L.shared ? "host: shared" : "host: a side job, not shared") : "offline");
            break;
        }
        case kOpLoadCutscene:
            cutsceneName(p, 20, L.cutName);
            L.cutOffset[0] = L.cutOffset[1] = L.cutOffset[2] = 0.0f;
            L.cutLoads = L.mission >= 0 && L.shared && !L.inCut, L.cutHeld = false;
            break;
        case kOpCutsceneOffset:
        {
            size_t at = 0, len = 0;
            float v[3];
            for (int k = 0; k < 3; ++k, at += len)
                if (!floatOperand(p + at, 20 - at, v[k], len))
                    return;
            std::memcpy(L.cutOffset, v, sizeof v);
            break;
        }
        case kOpMissionText:
        {
            size_t len = 0;
            if (labelOf(script, p, 20, L.missionText, len))
                g_dirty = true;
            break;
        }
        case kOpPrintNow:
        case kOpPrintBig:
        case kOpPrint:
        case kOpPrintHelp:
        case kOpPrintHelpOn:
        {
            if (L.mission < 0 || !L.shared) // only a shared mission's texts are
                return;
            char label[9];
            size_t len = 0, l2 = 0, l3 = 0;
            int32_t time = 0, flag = 0;
            bool k1 = true, k2 = true;
            if (!labelOf(script, p, 20, label, len))
                return;
            if (op != kOpPrintHelp && op != kOpPrintHelpOn && (!numberOf(script, p + len, 20 - len, time, l2, k1) || !numberOf(script, p + len + l2, 20 - len - l2, flag, l3, k2) || !k1 || !k2))
                return; // a time or style this game cannot read: not shared
            noteText(op == kOpPrintHelpOn ? kOpPrintHelp : op, label, time, flag, 0); // a hint that stays: nobody tells the joiners when it goes, so theirs is an ordinary one
            break;
        }
        case kOpClearPrints: // [sa fork]
        case kOpClearHelp:
            if (L.mission >= 0 && L.shared && ram()[script + kScriptIsMission])
                noteText(op, "-\0\0\0\0\0\0\0", 0, 0, 0);
            break;
        case kOpLoadSpecial:
        case kOpUnloadSpecial:
        {
            int32_t slot = 0;
            size_t len = 0;
            if (!intOperand(p, 20, slot, len) || slot < 1 || slot > 10)
                return;
            char name[9] = {};
            size_t l2 = 0;
            if (op == kOpLoadSpecial && !labelOperand(p + len, 20 - len, name, l2))
                return;
            std::memcpy(L.specials[slot - 1], name, 9);
            g_dirty = true;
            break;
        }
        case kOpPrintNumber: // [sa fork]
        case kOpPrintNumberNow:
        case kOpPrintNumberBig: // [sa] the mission's "MISSION PASSED!" with its cash or respect
        {
            if (L.mission < 0 || !L.shared)
                return;
            char label[9];
            size_t len = 0, l2 = 0, l3 = 0, l4 = 0;
            int32_t number = 0, time = 5000, style = 1;
            bool known = true;
            if (!labelOf(script, p, 20, label, len) || !numberOf(script, p + len, 20 - len, number, l2, known))
                return;
            if (op != kOpPrintNumberBig || !missionPassedLabel(label)) // [sa fork] a text like the others, with a number in it
            {
                bool k1 = true, k2 = true;
                if (known && numberOf(script, p + len + l2, 20 - len - l2, time, l3, k1) && numberOf(script, p + len + l2 + l3, 20 - len - l2 - l3, style, l4, k2) && k1 && k2)
                    noteText(op, label, time, style, number);
                return;
            }
            if (intOperand(p + len + l2, 20 - len - l2, time, l3))
                intOperand(p + len + l2 + l3, 20 - len - l2 - l3, style, l4);
            std::memcpy(L.passLabel, label, 9);
            L.passNumber = number, L.passHasNumber = known, L.passTime = time, L.passStyle = (int16_t)style, ++L.passSeq, g_dirty = true;
            std::fprintf(stderr, "[coopstory] mission %d passed: %s %d%s\n", L.mission, label, number, known ? "" : " (a variable this game cannot read: not shared)");
            break;
        }
        case kOpWantedClear: // [sa fork]
        case kOpWantedSet:
        case kOpWantedAtLeast:
        {
            if (L.mission < 0 || !L.shared || !ram()[script + kScriptIsMission])
                return;
            int32_t player = 0, level = 0;
            size_t len = 0, l2 = 0;
            bool k1 = true, k2 = true;
            if (op != kOpWantedClear && (!numberOf(script, p, 20, player, len, k1) || !numberOf(script, p + len, 20 - len, level, l2, k2) || !k2))
                return;
            const auto now = Clock::now();
            const bool soon = L.wantedSeq && now - L.wantedAt < std::chrono::milliseconds(kEveryMs);
            const uint8_t was = L.wanted, word = wantedWord(level, op == kOpWantedAtLeast);
            L.wanted = soon ? wantedBoth(was, word) : word;
            ++L.wantedSeq, g_dirty = g_dirty || !soon || L.wanted != was; // one that says the same every frame goes along with the next state
            L.wantedAt = now;
            if (!soon || wantedLevel(L.wanted) != wantedLevel(was))
                L.starsGiven = wantedLevel(L.wanted) > 0, L.starsSeen = L.starsSeen && L.starsGiven;
            break;
        }
        case kOpMaxWanted: // [sa fork]
        case kOpCrime:
        {
            const bool theirs = L.mission >= 0 && L.shared && ram()[script + kScriptIsMission], calls = !std::memcmp(ram() + script + 8, "NATIVE", 6); // this program's own (sa_script.cpp)
            int32_t level = 0;
            float crime = 0;
            size_t len = 0;
            bool known = true;
            const auto word = [script](bool g, uint32_t a) { uint32_t v = 0; return scriptWord(script, g, a, v) ? v : ~0u; };
            if (calls || (op == kOpMaxWanted ? !numberOf(script, p, 20, level, len, known) || !known || level < 0 || level > 6 : !floatValue(p, 20, word, crime, len) || crime < 0.0f))
                return;
            if (theirs)
            {
                if (op == kOpMaxWanted ? std::exchange(L.limits.max, level) != level : std::exchange(L.limits.crime, crime) != crime)
                    g_dirty = true;
            }
            else if (op == kOpCrime)
                g_ownCrime = crime;
            else if (g_ownAsked) // this game's own scripts, while the mission's limit is on
                g_ownMax.store(level);
            break;
        }
        case kOpDoor: // [sa fork]
        {
            char name[9];
            int32_t open = 0;
            size_t len = 0, l2 = 0;
            bool known = true;
            if (L.mission >= 0 && L.shared && ram()[script + kScriptIsMission] && labelOf(script, p, 20, name, len, true) && numberOf(script, p + len, 20 - len, open, l2, known) && known && L.doors.note(name, open != 0))
                g_dirty = true;
            break;
        }
        case kOpSelectInterior:
        {
            int32_t area = 0;
            size_t len = 0;
            if (intOperand(p, 20, area, len) && area >= 0 && area < 256)
            {
                L.area = (uint8_t)area;
                if (area == 0 && L.here != 0 && L.mission >= 0 && L.shared && ram()[script + kScriptIsMission]) // [sa fork]
                    L.outAt = Clock::now(), std::memcpy(L.outFrom, g_pos, sizeof L.outFrom);
            }
            break;
        }
        case kOpStartCutscene:
            L.inCut = true, ++L.cutSeq, g_dirty = true, L.cutArea = L.area, L.cutLoads = L.cutHeld = false;
            g_vote.begin(L.cutSeq);
            std::fprintf(stderr, "[coopstory] cutscene %s starts (#%u)%s\n", L.cutName[0] ? L.cutName : "?", L.cutSeq,
                         g_online && g_host && L.shared && playersLocked() > 1 ? ": skipping is a vote" : "");
            break;
        case kOpClearCutscene:
            if (L.inCut)
                std::fprintf(stderr, "[coopstory] cutscene %s ends (#%u)\n", L.cutName[0] ? L.cutName : "?", L.cutSeq);
            L.inCut = L.cutLoads = L.cutHeld = false, g_dirty = true;
            break;
        default:
            break;
        }
    }

    void padFilter(uint16_t &btns, uint16_t crossMask, uint16_t cameraMask)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        const uint16_t voteMask = g_online && !g_host ? cameraMask : crossMask; // [sa fork] a friend walks and sprints meanwhile, the camera is the scene's
        if (g_skipCut && (!L.inCut || L.cutSeq != g_skipCut))
            g_skipCut = 0; // that cutscene is over
        if (g_skipCut)
        {
            // the host's skip: Cross pressed and released again and again until the cutscene ends (a press too early in a
            // cutscene is ignored by the game, seen live: INTRO1B played its whole 80 s after one press)
            if (g_skipTick++ % (2 * kSkipPulse) < kSkipPulse)
                btns &= (uint16_t)~crossMask;
            else
                btns |= crossMask;
            g_voteButton.down = true;
            return;
        }
        const bool asked = g_voteRequest.exchange(false);
        if (!sharedCutLocked())
        {
            g_voteButton.press(btns, voteMask);
            return;
        }
        if (g_voteButton.press(btns, voteMask) || asked)
        {
            if (g_host)
            {
                if (g_vote.add(g_myId, L.cutSeq))
                    g_dirty = true, std::fprintf(stderr, "[coopstory] the host votes to skip (%d)\n", g_vote.votes());
            }
            else if (g_myVoteCut != H.cutSeq)
            {
                g_myVoteCut = H.cutSeq;
                std::fprintf(stderr, "[coopstory] this player votes to skip the host's cutscene #%u\n", H.cutSeq);
                trainer::showToast("You voted to skip", 3.0f);
            }
        }
        btns |= voteMask; // the game does not see it: a vote, not a skip
    }

    bool ownMissionFree(bool host) // [sa fork]
    {
        OwnMission m;
        {
            std::lock_guard<std::mutex> lock(g_mu);
            m.index = L.mission, m.scene = L.inCut || L.cutLoads;
        }
        m.scene = m.scene || r16(addr::kPad0DisableControls) || (span(addr::kFadeValue, 1) && ram()[addr::kFadeValue]);
        return host ? mayHostIn(m) : mayInterrupt(m);
    }
    bool holdOwnStory() { return g_joinedA.load(std::memory_order_relaxed); }
    bool shareSpecials() { return g_shareSpecials.load(std::memory_order_relaxed) && g_onlineA.load(std::memory_order_relaxed); }
    bool followsMission() { return g_followsA.load(std::memory_order_relaxed) && g_joinedA.load(std::memory_order_relaxed); }
    bool inScene() { return g_inSceneA.load(std::memory_order_relaxed) && g_onlineA.load(std::memory_order_relaxed); }
    bool hostIsActor() { return inScene() && g_joinedA.load(std::memory_order_relaxed); }
    bool cameraIsHosts() { return hostIsActor() || (scene::shows() && g_joinedA.load(std::memory_order_relaxed)); }
    void setWatch(bool on) { g_watch.store(on, std::memory_order_relaxed); }
    bool specialReady(int model)
    {
        const int k = model - kSpecialModel0;
        return k >= 1 && k <= 10 && g_joinedA.load(std::memory_order_relaxed) && (g_specialReady.load() & (1u << (k - 1)));
    }

    void netTick(bool online, bool host, int myId, const std::set<int> &players, float x, float y, float z, uint8_t area, std::vector<Packet> &out, bool hostStill, bool down)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        restLocked();
        if (hostStill && !host && g_heard && Clock::now() - g_heardAt < std::chrono::milliseconds(kHostQuietMs))
            g_heardAt = Clock::now(); // the host's game stands still (its pause menu, a loading screen): it is there all the same
        if (down)
            g_fellAt = Clock::now();
        if (L.here != area && host)
            g_dirty = true; // walked in or out: joiners know at once (a mission's jump check looks at both)
        L.here = area;
        if (online != g_online || host != g_host)
        {
            g_myVoteCut = 0, g_heard = false, L.atValid = false;
            if (!A.watchedCut && A.cut == Applied::kNone) // else frame() still gives the control back, and forgets then
                A = Applied{}, g_specialReady.store(0);
            A.first = true; // another host's counters, or this one's started anew: nothing in them is news
        }
        g_online = online, g_host = host, g_myId = myId, g_players = players, g_hostStill = hostStill && !host;
        g_onlineA.store(online && myId >= 0, std::memory_order_relaxed);
        g_joinedA.store(online && !host && myId >= 0, std::memory_order_relaxed);
        g_pos[0] = x, g_pos[1] = y, g_pos[2] = z;
        if (!online || myId < 0)
        {
            g_shareSpecials.store(false);
            return;
        }
        if (host)
        {
            if (L.atValid && L.mission >= 0 && L.shared && !L.inCut && area == 0 && L.atArea == 0 && std::hypot(x - L.at[0], y - L.at[1], z - L.at[2]) > kHostJumpM)
                ++L.jumps, g_dirty = true;
            // [sa fork] and out of a room, when its script did that and no door (the pizza place in "Ryder")
            if (L.outAt != Clock::time_point{} && area == 0 && !L.inCut && std::hypot(x - L.outFrom[0], y - L.outFrom[1], z - L.outFrom[2]) > kHostJumpM)
            {
                if (L.mission >= 0 && L.shared && Clock::now() - L.outAt < std::chrono::seconds(5))
                    ++L.jumps, g_dirty = true;
                L.outAt = {};
            }
        }
        else if (L.atValid && g_heard && (H.flags & kOnMission) && !A.watchedCut && area == 0 && L.atArea == 0 && std::hypot(x - L.at[0], y - L.at[1], z - L.at[2]) > kHostJumpM &&
                 std::hypot(x - H.x, y - H.y) > 60.0f && g_fellAt != Clock::time_point{} && Clock::now() - g_fellAt < std::chrono::seconds(30))
            // this player was put somewhere else, away from the host: the hospital or the police station (not "Go to this player"). Back to the group in a moment (frame()'s regroup)
            A.cutEndedAt = Clock::now(), A.regroups = 0, A.fell = true;
        L.at[0] = x, L.at[1] = y, L.at[2] = z, L.atArea = area, L.atValid = true;
        const auto now = Clock::now();
        const bool due = now - g_sentAt >= std::chrono::milliseconds(kEveryMs);
        if (host)
        {
            hud::tell(sa_clock::nowMsF(), L.mission >= 0 && L.shared && players.size() > 1, out);
            props::tell(sa_clock::nowMsF(), L.mission >= 0 && L.shared && players.size() > 1, out);
            marks::tell(sa_clock::nowMsF(), L.mission >= 0 && L.shared && players.size() > 1, out);
            build::tell(sa_clock::nowMsF(), L.mission >= 0 && L.shared && players.size() > 1, out); // [sa fork]
            // the script holds the host's controls or has made the screen dark, as before nearly every scene: the friends can be held as well.
            // While the host still walks about they are not; then they begin with its start
            if (L.cutLoads && !L.cutHeld && (r16(addr::kPad0DisableControls) || (span(addr::kFadeValue, 1) && ram()[addr::kFadeValue])))
                L.cutHeld = true, g_dirty = true;
            scene::tell(sa_clock::nowMsF(), L.mission >= 0 && L.shared && players.size() > 1, L.inCut, L.area, out);
            // [sa fork] The stars the mission gave everybody are the group's: the host is rid of them (a spray shop), so are the friends. The mission's
            // own people can fill every seat of its car, so nobody else could have gone into the shop with it
            if (L.mission < 0 || !L.shared)
                L.starsGiven = L.starsSeen = false;
            else if (L.starsGiven)
            {
                if (const int stars = myStars(); stars > 0)
                    L.starsSeen = true;
                else if (!stars && L.starsSeen)
                {
                    L.starsGiven = L.starsSeen = false, L.wanted = wantedWord(0, false), ++L.wantedSeq, L.wantedAt = now, g_dirty = true;
                    std::fprintf(stderr, "[coopstory] the host has lost the mission's stars: the friends as well\n");
                }
            }
            if (!due && !g_dirty)
                return;
            StateMsg s{};
            s.sub = kSubState;
            // only one of the story's missions is the group's (not the host's own opening PROLOG1 still playing when a friend
            // joins: a joiner loading that copy on top of its own crashed in CWorld::Remove, seen live)
            const bool shared = L.mission >= 0 && L.shared;
            s.flags = (uint8_t)((shared ? kOnMission : 0) | (shared && L.inCut ? kInCutscene : 0) | (shared && L.cutHeld && !L.inCut ? kLoadsCutscene : 0) | (g_skipCut || g_vote.passed() ? kSkipping : 0));
            s.mission = shared ? L.mission : (int16_t)-1, s.missionSeq = L.missionSeq, s.cutSeq = L.cutSeq;
            s.votes = (uint8_t)g_vote.votes(), s.needed = (uint8_t)votesNeeded(watchingLocked()), s.ended = L.ended;
            s.x = x, s.y = y, s.z = z;
            std::memcpy(s.cutName, L.cutName, 8);
            std::memcpy(s.cutOffset, L.cutOffset, sizeof s.cutOffset);
            s.cutArea = L.cutHeld ? L.area : L.cutArea;
            std::memcpy(s.missionText, L.missionText, 8);
            s.textSeq = L.textSeq, s.textOp = L.textOp, s.textFlag = L.textFlag, s.textTime = L.textTime, s.textNumber = L.textNumber;
            std::memcpy(s.textLabel, L.textLabel, 8);
            std::memcpy(s.before, L.before, sizeof s.before);
            for (int k = 0; k < 10; ++k)
                std::memcpy(s.specials[k], L.specials[k], 8);
            s.area = area, s.jumpSeq = L.jumps, s.wantedSeq = L.wantedSeq, s.wanted = L.wanted;
            s.limits = (uint8_t)((L.limits.max >= 0 ? kLimitMax : 0) | (L.limits.crime >= 0 ? kLimitCrime : 0)); // [sa fork]
            s.maxWanted = (uint8_t)std::max(0, L.limits.max), s.crime = std::max(0.0f, L.limits.crime);
            L.doors.tell(s);
            s.riots = span(addr::kRiots, 1) && ram()[addr::kRiots] ? 1 : 0;
            s.passSeq = L.passSeq, s.passNumber = L.passNumber, s.passTime = L.passTime, s.passStyle = L.passStyle;
            s.passHasNumber = L.passHasNumber ? 1 : 0;
            std::memcpy(s.passLabel, L.passLabel, 8);
            g_shareSpecials.store(shared && players.size() > 1);
            Packet p(sizeof s);
            std::memcpy(p.data(), &s, sizeof s);
            out.push_back(std::move(p));
            g_dirty = false, g_sentAt = now, ++g_sent;
            return;
        }
        props::tellHits(out); // [sa fork]
        // a joiner: its vote, again and again while the cutscene runs (a lost one is sent again)
        // [sa fork] who walks around says so in the same way, from the host's loading on
        const bool roams = A.roamCut && A.roamCut == sceneOf(H);
        if (due && g_heard && (roams || ((H.flags & kInCutscene) && g_myVoteCut == H.cutSeq && g_myVoteCut)))
        {
            VoteMsg v{};
            v.sub = kSubVote, v.roams = roams ? 1 : 0, v.cutSeq = roams ? A.roamCut : g_myVoteCut;
            Packet p(sizeof v);
            std::memcpy(p.data(), &v, sizeof v);
            out.push_back(std::move(p));
            g_sentAt = now, ++g_sent;
        }
    }

    void netReceived(int from, const uint8_t *body, size_t n)
    {
        if (n < 1)
            return;
        std::lock_guard<std::mutex> lock(g_mu);
        ++g_received;
        if (g_host && body[0] == kSubVote && n >= sizeof(VoteMsg))
        {
            VoteMsg v;
            std::memcpy(&v, body, sizeof v);
            if (v.roams) // [sa fork]
            {
                if (g_vote.roams(from, v.cutSeq))
                    g_dirty = true, std::fprintf(stderr, "[coopstory] player %d walks around during cutscene #%u\n", from, v.cutSeq);
                return;
            }
            if (g_vote.add(from, v.cutSeq))
            {
                ++g_votesIn, g_dirty = true;
                std::fprintf(stderr, "[coopstory] player %d votes to skip (%d/%d)\n", from, g_vote.votes(), votesNeeded(watchingLocked()));
            }
            return;
        }
        if (g_host && body[0] == kSubHit && L.mission >= 0 && L.shared) // [sa fork]
            props::hitHeard(body, n);
        if (!g_host && from == 0 && body[0] == kSubBuild)
            build::heard(body, n);
        if (!g_host && from == 0 && body[0] == hud::kSubHud)
            hud::heard(body, n);
        if (!g_host && from == 0 && body[0] == props::kSubProps)
            props::heard(body, n);
        if (!g_host && from == 0 && body[0] == marks::kSubMarks)
            marks::heard(body, n);
        if (!g_host && from == 0 && body[0] == scene::kSubScene)
            scene::heard(body, n);
        if (!g_host && from == 0 && body[0] == kSubState && readState(body, n, H)) // an older host's is shorter (no area, no pass)
            g_heard = true, g_heardAt = Clock::now();
    }

    void install()
    {
        g_playCuts = sa_env::defaultOn("SA_COOP_CUTSCENES");
        trainer::addFrameCallback(frame);
        ps2control::addCommand("coopstory", [](const std::string &args, ps2control::Reply reply) {
                if (args == "props")
                {
                    std::lock_guard<std::mutex> lock(g_mu);
                    return reply(props::list());
                }
            if (args == "vote")
            {
                g_voteRequest.store(true);
                return reply("ok vote asked (counted at the next pad poll while a shared cutscene runs)");
            }
            reply(describe());
        });
    }
}

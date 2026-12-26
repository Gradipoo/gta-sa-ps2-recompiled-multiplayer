// [sa] Emotes NPCs react to: see sa_emotes.h (rules: sa_emotes_core.h; for players: docs/mods/emotes.md).
//
// This file: the shared parts (the network inbox, the game-thread job queue, peds, animation blocks, reactions, the menu, the
// frame) and the one-shot emotes. The freestyle dance and its beat (sa_emotes_dance.inc), the crew emotes
// (sa_emotes_crew.inc), the dance challenges and fans (sa_emotes_challenge.inc, their camera and arrows sa_emotes_stage.inc) and the gang wars (sa_emotes_war.inc) are
// included below, inside the same anonymous namespace.
#include "game/sa_emotes.h"
#include "game/sa_emotes_core.h"

#include "game/sa_addr.h"
#include "game/sa_controls.h"
#include "game/sa_coopmods.h"
#include "game/sa_coopstory.h"
#include "game/sa_guest.h"
#include "game/sa_lua_hud.h"
#include "game/sa_modscript.h"
#include "game/sa_net.h"
#include "game/sa_networld.h"
#include "game/sa_overlays.h"
#include "game/sa_puppet.h"
#include "game/sa_script.h"
#include "game/sa_trainer.h"

#include "platform/platform.h"
#include "runtime/ps2_control.h"
#include "settings/settings.h"
#include "util/clock.h"
#include "util/settings_rows.h"
#include "util/strfmt.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>

namespace gtasa::emotes
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        using script::Arg;

        // script commands (the game's own; the ones Trash Talk uses, and the rest checked in a hidden run)
        constexpr uint16_t kOpCreateChar = 0x009A, kOpSetCoords = 0x00A1, kOpAlterWantedNoDrop = 0x010E, kOpSetHeading = 0x0173;
        constexpr uint16_t kOpGiveWeapon = 0x01B2, kOpSetCurrentWeapon = 0x01B9, kOpNoLongerNeeded = 0x01C2;
        constexpr uint16_t kOpRequestModel = 0x0247, kOpHasModelLoaded = 0x0248, kOpReleaseModel = 0x0249, kOpCurrentWeapon = 0x0470;
        constexpr uint16_t kOpRequestAnim = 0x04ED, kOpHasAnimLoaded = 0x04EE, kOpRemoveAnim = 0x04EF, kOpRemoveWeapon = 0x0555;
        constexpr uint16_t kOpGoStraight = 0x05D3, kOpFleePoint = 0x05DC, kOpKillCharOnFoot = 0x05E2, kOpPlayAnim = 0x0605, kOpHandsUp = 0x05C4;
        constexpr uint16_t kOpAimAtChar = 0x0635, kOpClearTasks = 0x0687, kOpSetRelationship = 0x077A, kOpClearRelationship = 0x077B;
        constexpr uint16_t kOpFollowFootsteps = 0x0850, kOpSay = 0x0947, kOpPlayAnimSecondary = 0x0A1A, kOpLineClear = 0x06BD;
        constexpr int kCameraWeapon = 43, kCameraModel = 367;
        constexpr uint32_t kPedSize = 0x810u, kPedFlags = 0x4A4u, kPedInVehicle = 0x100u, kPedHealth = 0x580u, kPedType = 0x5D8u, kPedPlayerData = 0x4B8u;
        // CPad::Pads[0] NewState words (CControllerState): the left stick and the buttons that end a dance or a crew emote
        constexpr uint32_t kPadLeftX = 0x00u, kPadLeftY = 0x02u, kPadR1 = 0x0Cu, kPadSquare = 0x1Cu, kPadTriangle = 0x1Eu, kPadCross = 0x20u, kPadCircle = 0x22u;
        const char *const kBlocks[] = {"DANCING", "RIOT", "ON_LOOKERS", "GANGS", "RAPPING", "LOWRIDER"};
        constexpr int kBlockCount = 6;
        constexpr int kBlockKeepMs = 30000; // a block nobody used this long goes
        constexpr int kEmoteRepeats = 3, kReactRepeats = 2, kTalkEveryMs = 2000, kConfigEveryMs = 2000;
        constexpr float kPedScanRange = 26.0f;
        constexpr const char *kHudName = "emotes", *kStageName = "emotes stage";

        int64_t msNow() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }

        // ---- the switch and the settings ------------------------------------------------------------------------------
        std::atomic<bool> g_on{false};
        std::atomic<int> g_force{-1}; // `emotes force`: 1 on, 0 off, -1 the setting
        std::atomic<int> g_menuKey{platform::KEY_G}, g_talkKey{platform::KEY_N};
        void readSettings()
        {
            const int f = g_force.load();
            // [sa] the host switches the co-op mods for everyone (sa_coopmods.h): a joiner runs Emotes when the host has it on; offline,
            // the host, and a joiner of an older host: this game's own switch (as before). `force` does not overrule the host.
            const bool mine = settings::value("coop.emotes") != 0;
            coopmods::setLocal(coopmods::kEmotes, f >= 0 ? f == 1 : mine);
            g_on.store(f >= 0 && !coopmods::hostDecides() ? f == 1 : coopmods::on(coopmods::kEmotes, mine));
            g_menuKey.store(settings::value("coop.emote_menu_key"));
            coopmods::setKey(coopmods::kEmotes, g_menuKey.load());
            g_talkKey.store(settings::value("coop.emote_talk_key"));
        }
        Config localConfig()
        {
            Config c;
            c.dance = settings::value("coop.emote_dance") != 0;
            c.crew = settings::value("coop.emote_crew") != 0;
            c.challenges = settings::value("coop.emote_challenges") != 0;
            c.gangWar = std::clamp(settings::value("coop.emote_gang_war"), 0, 2);
            c.gunChance = std::clamp(settings::value("coop.emote_war_gun_chance"), 0, 100);
            c.biggerWar = settings::value("coop.emote_bigger_war") != 0;
            c.fansFight = settings::value("coop.emote_fans_fight") != 0;
            c.crowd = std::clamp(settings::value("coop.emote_crowd"), 0, 2);
            return c;
        }

        // ---- what the network thread and the game thread share ------------------------------------------------------
        struct In
        {
            int from;
            Event ev;
            int variant; // as the player's own game picked it
        };
        struct ReactIn
        {
            int owner;
            ReactRec rec;
        };
        struct Raw // a body of the newer kinds (dance, crew, challenge, war, config), parsed on the game thread
        {
            int from;
            Packet p;
            int64_t at;
        };
        struct Shared
        {
            bool online = false, host = false;
            int myId = -1;
            NetPlayer players[kMaxPlayers];
            std::deque<In> events;          // emotes heard (others')
            std::deque<ReactIn> reacts;     // reactions heard (other owners')
            std::deque<Raw> raw;
            bool talking[kMaxPlayers] = {}; // who talks (others')
            int64_t talkHeard[kMaxPlayers] = {};
            uint32_t emoteSeq[kMaxPlayers] = {}, talkSeq[kMaxPlayers] = {}, reactSeq[kMaxPlayers] = {};
            std::deque<uint32_t> rawSeqs[kMaxPlayers]; // the newer kinds: seqs seen lately (a repeat is dropped)
            // to send
            std::deque<std::pair<Packet, int>> out; // body, times still to send
            bool talkMine = false;
            int64_t talkSentAt = 0, configSentAt = 0;
            uint32_t mySeq = 0;
            uint32_t heardEmotes = 0, heardReacts = 0, sentEmotes = 0, sentReacts = 0, heardRaw = 0, sentRaw = 0;
            int64_t tickAt = 0; // the network layer's last tick (it stops ticking when the game is left)
            Config hostCfg;     // the host: what it sends; a joiner: what it heard
            int64_t hostCfgAt = 0;
        };
        std::mutex g_mu;
        Shared g_s;
        std::vector<Event> g_provokes; // [sa] Wingman's (provoke()), for the game thread (g_mu)

        template <class T> Packet bytes(const T &v) { return Packet((const uint8_t *)&v, (const uint8_t *)&v + sizeof v); }
        void queueOut(Packet p, int times)
        {
            if (g_s.out.size() < 96)
                g_s.out.push_back({std::move(p), times});
        }
        // a seq from a sender is new: newer, or much lower (they started again)
        bool fresh(uint32_t &last, uint32_t seq)
        {
            if (seq > last || seq + 1000 < last)
            {
                last = seq;
                return true;
            }
            return false;
        }
        ConfigMsg configMsg(const Config &c)
        {
            ConfigMsg m{};
            m.sub = kSubConfig, m.dance = c.dance, m.crew = c.crew, m.challenges = c.challenges;
            m.gangWar = (uint8_t)c.gangWar, m.gunChance = (uint8_t)c.gunChance, m.biggerWar = c.biggerWar, m.fansFight = c.fansFight, m.crowd = (uint8_t)c.crowd;
            return m;
        }
    }

    bool enabled() { return g_on.load(); }

    void netTick(bool online, bool host, int myId, const NetPlayer (&players)[kMaxPlayers], std::vector<Packet> &out)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_s.online = online && myId >= 0, g_s.host = host, g_s.myId = myId, g_s.tickAt = msNow();
        for (int p = 0; p < kMaxPlayers; ++p)
            if (g_s.players[p].active && !players[p].active) // [sa fork] left: whoever takes this seat counts from the start
            {
                g_s.emoteSeq[p] = g_s.talkSeq[p] = g_s.reactSeq[p] = 0, g_s.rawSeqs[p].clear();
                g_s.talking[p] = false;
            }
        std::copy(players, players + kMaxPlayers, g_s.players);
        if (!g_s.online || !g_on.load())
        {
            g_s.out.clear();
            return;
        }
        const int64_t now = msNow();
        if (g_s.talkMine && now - g_s.talkSentAt >= kTalkEveryMs) // talking: say so now and then (a late joiner sees it too)
        {
            g_s.talkSentAt = now;
            const TalkMsg t{kSubTalk, 1, {0, 0}, ++g_s.mySeq};
            queueOut(bytes(t), 1);
        }
        if (host && now - g_s.configSentAt >= kConfigEveryMs) // the host's settings count for everyone
        {
            g_s.configSentAt = now;
            ConfigMsg c = configMsg(g_s.hostCfg);
            c.seq = ++g_s.mySeq;
            queueOut(bytes(c), 1);
        }
        for (auto &p : g_s.out)
        {
            out.push_back(p.first), --p.second;
            // a dance body holds the anchor until it leaves: "ms into the beat" is worked out now, as it is sent, so the
            // time it waited here does not shift the beat on the other screens
            if (p.first.size() == sizeof(DanceMsg) && p.first[0] == kSubDance)
            {
                DanceMsg m;
                std::memcpy(&m, p.first.data(), sizeof m);
                m.sinceAnchor = (uint32_t)now - m.sinceAnchor;
                std::memcpy(out.back().data(), &m, sizeof m);
            }
        }
        while (!g_s.out.empty() && g_s.out.front().second <= 0)
            g_s.out.pop_front();
    }

    void netReceived(int from, const uint8_t *body, size_t n)
    {
        if (!g_on.load() || n < 1 || from < 0 || from >= kMaxPlayers)
            return;
        std::lock_guard<std::mutex> lock(g_mu);
        if (from == g_s.myId)
            return;
        if (body[0] == kSubEmote && n == sizeof(EmoteMsg))
        {
            EmoteMsg m;
            std::memcpy(&m, body, sizeof m);
            if (!fresh(g_s.emoteSeq[from], m.seq) || g_s.events.size() > 64)
                return;
            Event ev;
            ev.player = from, ev.emote = (Emote)m.emote, ev.inCar = m.inCar != 0, ev.x = m.x, ev.y = m.y, ev.z = m.z, ev.heading = m.heading;
            ev.seed = m.seed ^ (uint32_t)m.variant << 24;
            g_s.events.push_back({from, ev, m.variant});
            ++g_s.heardEmotes;
        }
        else if (body[0] == kSubTalk && n == sizeof(TalkMsg))
        {
            TalkMsg t;
            std::memcpy(&t, body, sizeof t);
            if (!fresh(g_s.talkSeq[from], t.seq))
                return;
            g_s.talking[from] = t.on != 0, g_s.talkHeard[from] = msNow();
        }
        else if (body[0] == kSubReact && n >= sizeof(ReactHead))
        {
            ReactHead h;
            std::memcpy(&h, body, sizeof h);
            const size_t cnt = std::min<size_t>(h.count, (n - sizeof h) / sizeof(ReactRec));
            if (!fresh(g_s.reactSeq[from], h.seq))
                return;
            for (size_t i = 0; i < cnt && g_s.reacts.size() < 128; ++i)
            {
                ReactRec r;
                std::memcpy(&r, body + sizeof h + i * sizeof r, sizeof r);
                g_s.reacts.push_back({from, r});
            }
            ++g_s.heardReacts;
        }
        else if (body[0] >= kSubDance && body[0] <= kSubConfig && n >= 8)
        {
            const size_t want = body[0] == kSubDance ? sizeof(DanceMsg) : body[0] == kSubCrew ? sizeof(CrewMsg) : body[0] == kSubChallenge ? sizeof(ChallengeMsg)
                                : body[0] == kSubConfig                                                       ? sizeof(ConfigMsg)
                                                                                                              : sizeof(WarHead);
            if (body[0] == kSubWar ? (n < want || (n - want) % sizeof(WarRec)) : n != want)
                return;
            uint32_t seq;
            std::memcpy(&seq, body + 4, 4);
            auto &seen = g_s.rawSeqs[from];
            if (std::find(seen.begin(), seen.end(), seq) != seen.end())
                return;
            seen.push_back(seq);
            if (seen.size() > 128)
                seen.pop_front();
            if (body[0] == kSubConfig)
            {
                ConfigMsg m;
                std::memcpy(&m, body, sizeof m);
                Config c;
                c.dance = m.dance, c.crew = m.crew, c.challenges = m.challenges, c.gangWar = std::min<int>(m.gangWar, 2), c.gunChance = std::min<int>(m.gunChance, 100);
                c.biggerWar = m.biggerWar, c.fansFight = m.fansFight, c.crowd = std::min<int>(m.crowd, 2);
                if (!g_s.host)
                    g_s.hostCfg = c, g_s.hostCfgAt = msNow();
                return;
            }
            if (g_s.raw.size() < 256)
                g_s.raw.push_back({from, Packet(body, body + n), msNow()});
            ++g_s.heardRaw;
        }
    }

    namespace
    {
        // ---- game thread: script commands, a few a frame ---------------------------------------------------------------
        struct Job
        {
            uint16_t op;
            std::vector<Arg> args;
            uint32_t ped; // checked against the ped pool right before (0: none)
            std::function<void(const script::Result &)> done;
            int64_t notBefore;
        };
        std::deque<Job> g_jobs;
        constexpr size_t kJobsPerFrame = 10, kMaxJobs = 300;

        bool pedLive(uint32_t h) { return h && script::liveHandle(::gtasa::addr::kPedPoolPtr, h); }
        void job(uint16_t op, std::vector<Arg> args, uint32_t ped, std::function<void(const script::Result &)> done = nullptr, int delayMs = 0)
        {
            if (g_jobs.size() < kMaxJobs)
                g_jobs.push_back({op, std::move(args), ped, std::move(done), delayMs ? msNow() + delayMs : 0});
        }
        void drainJobs()
        {
            const int64_t now = msNow();
            size_t ran = 0;
            for (auto it = g_jobs.begin(); it != g_jobs.end() && ran < kJobsPerFrame;)
            {
                if (it->notBefore > now)
                {
                    ++it;
                    continue;
                }
                Job j = std::move(*it);
                it = g_jobs.erase(it);
                if (j.ped && !pedLive(j.ped))
                    continue;
                auto done = j.done;
                ++ran;
                if (!script::call(j.op, std::move(j.args), [done](const script::Result &r) {
                        if (done)
                            done(r);
                    }))
                    break; // the game's queue is full: the rest wait
            }
        }
        // the jobs of a ped that are still waiting (a newer animation replaces them)
        void dropJobsOf(uint32_t ped)
        {
            for (auto it = g_jobs.begin(); it != g_jobs.end();)
                it = it->ped == ped && it->notBefore > 0 && (it->op == kOpPlayAnim || it->op == kOpPlayAnimSecondary) ? g_jobs.erase(it) : it + 1;
        }

        // ---- peds ------------------------------------------------------------------------------------------------------
        uint32_t pedEntity(uint32_t h)
        {
            const uint8_t *ram = trainer::guestRam();
            const uint32_t pool = sa_guest::rd32(::gtasa::addr::kPedPoolPtr), objs = sa_guest::rd32(pool), flags = sa_guest::rd32(pool + 4), n = sa_guest::rd32(pool + 8);
            const uint32_t slot = h >> 8;
            if (!ram || !h || !sa_guest::inRam(flags, 1) || slot >= n || n > 0x1000u || ram[flags + slot] != (h & 0xFFu))
                return 0;
            return objs + slot * kPedSize;
        }
        uint32_t pedHandle(uint32_t ent)
        {
            const uint8_t *ram = trainer::guestRam();
            const uint32_t pool = sa_guest::rd32(::gtasa::addr::kPedPoolPtr), objs = sa_guest::rd32(pool), flags = sa_guest::rd32(pool + 4), n = sa_guest::rd32(pool + 8);
            if (!ram || !objs || ent < objs || (ent - objs) % kPedSize || !sa_guest::inRam(flags, 1))
                return 0;
            const uint32_t slot = (ent - objs) / kPedSize;
            return slot < n && !(ram[flags + slot] & 0x80u) ? (slot << 8 | ram[flags + slot]) : 0u;
        }
        // free slots in the ped pool
        int pedPoolFree()
        {
            const uint8_t *ram = trainer::guestRam();
            const uint32_t pool = sa_guest::rd32(::gtasa::addr::kPedPoolPtr), flags = sa_guest::rd32(pool + 4), n = sa_guest::rd32(pool + 8);
            if (!ram || !sa_guest::inRam(flags, 1) || n > 0x1000u)
                return 0;
            int free = 0;
            for (uint32_t i = 0; i < n; ++i)
                free += (ram[flags + i] & 0x80u) != 0;
            return free;
        }
        bool pedPos(uint32_t ent, float (&p)[3])
        {
            if (!sa_guest::inRam(ent, kPedSize))
                return false;
            const uint32_t m = sa_guest::rd32(ent + 0x14u), at = sa_guest::inRam(m, 0x40) ? m + 0x30u : ent + 4u;
            for (int k = 0; k < 3; ++k)
                p[k] = sa_guest::rdf(at + 4u * (uint32_t)k);
            return true;
        }
        float pedHeading(uint32_t ent) // radians, atan2(forward y, forward x)
        {
            const uint32_t m = sa_guest::rd32(ent + 0x14u);
            return sa_guest::inRam(m, 0x40) ? std::atan2(sa_guest::rdf(m + 0x14u), sa_guest::rdf(m + 0x10u)) : 0.0f;
        }
        float healthOf(uint32_t ent) { return sa_guest::inRam(ent, kPedSize) ? sa_guest::rdf(ent + kPedHealth) : 0.0f; }
        bool inVehicle(uint32_t ent) { return sa_guest::inRam(ent, kPedSize) && (sa_guest::rd32(ent + kPedFlags) & kPedInVehicle); }
        uint32_t myCj() { return sa_guest::rd32(::gtasa::addr::kPlayersPed); }
        Kind kindOfEnt(uint32_t ent) { return kindOf((int)sa_guest::rd32(ent + kPedType), sa_guest::rd16s(ent + 0x22u)); }
        int wantedLevel()
        {
            const uint32_t cj = myCj(), pd = sa_guest::rd32(cj + kPedPlayerData), w = sa_guest::inRam(pd, 4) ? sa_guest::rd32(pd) : 0u;
            return sa_guest::inRam(w, 0x30) ? (int)sa_guest::rd32(w + 0x2Cu) : 0;
        }
        int16_t padWord(uint32_t off)
        {
            const uint8_t *ram = trainer::guestRam();
            int16_t v = 0;
            if (ram)
                std::memcpy(&v, ram + ::gtasa::addr::kPad0 + off, 2);
            return v;
        }
        // [sa fork] this game's own mission, or the host's that the group plays. In a story save the session sets the game's switch for it as well
        // (no missions while connected): that is none
        bool onMission() { return (sa_guest::onMission() && !net::missionsHeld()) || coopstory::followsMission(); }
        // degrees (the game's heading: 0 north, counter-clockwise) to the radians the rules use (atan2 of the forward vector)
        float headingRad(float deg) { return (deg + 90.0f) * 0.0174533f; }
        float headingDeg(float rad)
        {
            float d = rad * 57.29578f - 90.0f;
            while (d < 0)
                d += 360.0f;
            while (d >= 360.0f)
                d -= 360.0f;
            return d;
        }

        struct Snapshot
        {
            bool online = false, host = false;
            int myId = -1;
            NetPlayer players[kMaxPlayers];
            std::deque<In> events;
            std::deque<ReactIn> reacts;
            std::deque<Raw> raw;
            bool talking[kMaxPlayers] = {};
        };
        int ownerId(const Snapshot &s) { return s.online ? s.myId : 0; }
        bool playerHere(const Snapshot &s, int id) { return id == ownerId(s) || (s.online && id >= 0 && id < kMaxPlayers && s.players[id].active); }

        // the ped (script handle) of a player on this game: this game's CJ or their puppet
        uint32_t playerPed(const Snapshot &s, int id)
        {
            if (id < 0 || id >= kMaxPlayers)
                return 0;
            if (id == ownerId(s))
                return pedHandle(myCj());
            return s.online && s.players[id].active && s.players[id].puppet >= 0 ? puppet::scriptHandle(s.players[id].puppet) : 0u;
        }
        // where a player is (their ped here, else what the network layer heard)
        bool playerPos(const Snapshot &s, int id, float (&p)[3])
        {
            if (const uint32_t e = pedEntity(playerPed(s, id)); e && pedPos(e, p))
                return true;
            if (s.online && id >= 0 && id < kMaxPlayers && s.players[id].active)
            {
                p[0] = s.players[id].x, p[1] = s.players[id].y, p[2] = s.players[id].z;
                return true;
            }
            return false;
        }
        bool playerInCar(const Snapshot &s, int id)
        {
            if (id == ownerId(s))
                return inVehicle(myCj());
            return s.online && id >= 0 && id < kMaxPlayers && s.players[id].inVehicle;
        }

        // this game's own people near a point: not the players, puppets, copies of another game's, people in cars, the dead
        void ownPeds(float x, float y, std::vector<PedView> &out, float range = kPedScanRange)
        {
            out.clear();
            const uint8_t *ram = trainer::guestRam();
            const uint32_t pool = sa_guest::rd32(::gtasa::addr::kPedPoolPtr), objs = sa_guest::rd32(pool), flags = sa_guest::rd32(pool + 4), n = sa_guest::rd32(pool + 8);
            if (!ram || !sa_guest::inRam(objs, 4) || !sa_guest::inRam(flags, 1) || n > 0x1000u)
                return;
            const uint32_t cj = myCj(), p2 = sa_guest::rd32(::gtasa::addr::kPlayersPed + 0x1BCu);
            for (uint32_t slot = 0; slot < n; ++slot)
            {
                const uint8_t f = ram[flags + slot];
                if (f & 0x80u)
                    continue;
                const uint32_t ent = objs + slot * kPedSize;
                if (ent == cj || ent == p2 || inVehicle(ent) || sa_guest::rdf(ent + kPedHealth) <= 0.0f || puppet::isPlayerEntity(ent) || networld::isCopy(ent))
                    continue;
                float p[3];
                if (!pedPos(ent, p) || dist2(p[0], p[1], x, y) > range * range)
                    continue;
                PedView v;
                v.handle = slot << 8 | f;
                v.id = (uint16_t)v.handle;
                v.kind = kindOfEnt(ent);
                v.gang = v.kind == kGang ? (int)sa_guest::rd32(ent + kPedType) : -1;
                v.x = p[0], v.y = p[1], v.z = p[2];
                out.push_back(v);
            }
        }
        // this game's handle of its own ped by the id it shares it by (0: gone)
        uint32_t ownHandle(uint16_t id)
        {
            const uint8_t *ram = trainer::guestRam();
            const uint32_t pool = sa_guest::rd32(::gtasa::addr::kPedPoolPtr), flags = sa_guest::rd32(pool + 4), n = sa_guest::rd32(pool + 8);
            if (!ram || !sa_guest::inRam(flags, 1) || n > 0x1000u)
                return 0;
            for (uint32_t slot = 0; slot < n; ++slot)
                if (!(ram[flags + slot] & 0x80u) && (uint16_t)(slot << 8 | ram[flags + slot]) == id)
                    return slot << 8 | ram[flags + slot];
            return 0;
        }
        // a person on this game by its owner and id: this game's own, or its copy of another game's
        uint32_t personHandle(const Snapshot &s, int owner, uint16_t id)
        {
            if (owner == ownerId(s))
                return ownHandle(id);
            return networld::copyHandle(owner, id);
        }

        // ---- animation blocks and the camera model: asked for when an animation needs one, let go when unused -----------
        struct Block
        {
            bool asked = false, loaded = false;
            int64_t lastNeed = 0, checkAt = 0;
        };
        Block g_blocks[kBlockCount];
        bool g_cameraAsked = false, g_cameraLoaded = false;
        int64_t g_cameraNeed = 0, g_cameraCheckAt = 0;
        int blockIndex(const char *block)
        {
            for (int i = 0; i < kBlockCount; ++i)
                if (!std::strcmp(block, kBlocks[i]))
                    return i;
            return -1;
        }
        void wantBlock(int i, int64_t now)
        {
            if (i < 0)
                return;
            Block &b = g_blocks[i];
            b.lastNeed = now;
            if (now >= b.checkAt)
            {
                // the game can drop a block, or the request for it, by itself (a door into an interior): asked for again until it is
                // there, and looked at again now and then after that
                b.checkAt = now + (b.loaded ? 1000 : 300);
                if (!b.loaded)
                    b.asked = true, job(kOpRequestAnim, {Arg::text(kBlocks[i])}, 0);
                job(kOpHasAnimLoaded, {Arg::text(kBlocks[i])}, 0, [i](const script::Result &r) { g_blocks[i].loaded = g_blocks[i].asked && r.ok && r.cond == 1; });
            }
        }
        // Another interior: what was loaded may be gone, and a task with an animation that is not there shows nothing
        void checkBlocksAt(uint32_t area)
        {
            static uint32_t was = 0;
            if (area == was)
                return;
            was = area;
            for (Block &b : g_blocks)
                b.loaded = false, b.checkAt = 0;
        }
        void wantBlock(const char *block, int64_t now) { wantBlock(blockIndex(block), now); }
        void wantCamera(int64_t now)
        {
            g_cameraNeed = now;
            if (!g_cameraAsked)
                g_cameraAsked = true, job(kOpRequestModel, {Arg::integer(kCameraModel)}, 0);
            if (!g_cameraLoaded && now >= g_cameraCheckAt)
                g_cameraCheckAt = now + 500, job(kOpHasModelLoaded, {Arg::integer(kCameraModel)}, 0, [](const script::Result &r) { g_cameraLoaded = g_cameraAsked && r.ok && r.cond == 1; });
        }
        void releaseBlocks(int64_t now, bool all)
        {
            for (int i = 0; i < kBlockCount; ++i)
                if (g_blocks[i].asked && (all || now - g_blocks[i].lastNeed > kBlockKeepMs))
                {
                    job(kOpRemoveAnim, {Arg::text(kBlocks[i])}, 0);
                    g_blocks[i] = Block{};
                }
            if (g_cameraAsked && (all || now - g_cameraNeed > kBlockKeepMs))
                job(kOpReleaseModel, {Arg::integer(kCameraModel)}, 0), g_cameraAsked = g_cameraLoaded = false;
        }
        bool blockReady(const char *block)
        {
            if (!std::strcmp(block, "ped"))
                return true;
            const int i = blockIndex(block);
            return i >= 0 && g_blocks[i].loaded;
        }

        uint32_t g_anims = 0, g_lines = 0;
        // an animation of the game's on a ped (a block not loaded yet: asked for, and a stand-in from the always-loaded "ped"
        // block meanwhile). `ms`: how long, which can be longer than the animation. kOnce: it plays through one time
        constexpr int kOnce = -1, kUntilCleared = -1; // with loop on: until its task is cleared or replaced
        void playAnim(uint32_t ped, const Anim &a, bool loop, int ms, int delayMs = 0, const Anim *standIn = nullptr)
        {
            const int64_t now = msNow();
            wantBlock(a.block, now);
            Anim use = a;
            if (!blockReady(a.block))
            {
                use = standIn ? *standIn : Anim{loop ? "IDLE_chat" : "endchat_03", "ped"};
                if (!blockReady(use.block))
                    use = Anim{loop ? "IDLE_chat" : "endchat_03", "ped"};
            }
            ++g_anims;
            job(kOpPlayAnim, {Arg::integer((int32_t)ped), Arg::text(use.name), Arg::text(!std::strcmp(use.block, "ped") ? "PED" : use.block), Arg::real(4.0f),
                              Arg::integer(loop ? 1 : 0), Arg::integer(0), Arg::integer(0), Arg::integer(0), Arg::integer(ms)},
                ped, nullptr, delayMs);
        }
        void playOnce(uint32_t ped, const Anim &a, int delayMs = 0) { playAnim(ped, a, false, kOnce, delayMs); }
        // a partial (upper-body) animation over whatever the ped does: walking, jogging
        void playPartial(uint32_t ped, const Anim &a, int ms)
        {
            wantBlock(a.block, msNow());
            if (!blockReady(a.block))
                return;
            ++g_anims;
            job(kOpPlayAnimSecondary, {Arg::integer((int32_t)ped), Arg::text(a.name), Arg::text(a.block), Arg::real(4.0f), Arg::integer(1), Arg::integer(0),
                                       Arg::integer(0), Arg::integer(0), Arg::integer(ms)},
                ped);
        }
        void sayLine(uint32_t ped, int context, int fallback = -1, int delayMs = 0)
        {
            if (context < 0)
                return;
            ++g_lines;
            job(kOpSay, {Arg::integer((int32_t)ped), Arg::integer(context), Arg::out()}, ped,
                [ped, context, fallback](const script::Result &r) {
                    // a voice without that line: the fallback
                    if (r.ok && !r.out.empty() && r.out[0].asInt() < 0 && fallback >= 0 && fallback != context && pedLive(ped))
                        script::call(kOpSay, {Arg::integer((int32_t)ped), Arg::integer(fallback), Arg::out()}, [](const script::Result &) {});
                },
                delayMs);
        }
        void faceTo(uint32_t ped, float fromX, float fromY, float tx, float ty, int delayMs = 0)
        {
            float deg = std::atan2(-(tx - fromX), ty - fromY) * 57.29578f;
            if (deg < 0)
                deg += 360.0f;
            job(kOpSetHeading, {Arg::integer((int32_t)ped), Arg::real(deg)}, ped, nullptr, delayMs);
        }
        void clearTasks(uint32_t ped, int delayMs = 0) { job(kOpClearTasks, {Arg::integer((int32_t)ped)}, ped, nullptr, delayMs); }

        // ---- sending ---------------------------------------------------------------------------------------------------
        // A body of the newer kinds to every other game (its seq, at byte 4, set here); offline: nothing.
        void sendBody(const Snapshot &s, Packet p, int times)
        {
            if (!s.online || p.size() < 8)
                return;
            std::lock_guard<std::mutex> lock(g_mu);
            const uint32_t seq = ++g_s.mySeq;
            std::memcpy(p.data() + 4, &seq, 4);
            queueOut(std::move(p), times);
            ++g_s.sentRaw;
        }

        // ---- reactions -----------------------------------------------------------------------------------------------
        struct Managed
        {
            Reaction reaction = rNone;
            bool own = false, camera = false;
            int player = -1;
            int owner = -1;
            uint16_t id = 0;   // the owner's id
            int64_t until = 0, nextAt = 0;
            int step = 0;
        };
        std::map<uint32_t, Managed> g_managed; // ped handle (this game's) -> what it does
        uint32_t g_reactions = 0, g_wanted = 0;
        Rules g_rules;
        Config g_cfg; // the settings every game plays by: the host's
        std::vector<Decision> g_toSend;    // this game's decisions, to send
        int64_t g_talkTickAt[kMaxPlayers] = {};

        void letGo(uint32_t h, const Managed &m)
        {
            if (!pedLive(h))
                return;
            dropJobsOf(h);
            if (m.camera)
                job(kOpRemoveWeapon, {Arg::integer((int32_t)h), Arg::integer(kCameraWeapon)}, h);
            if (m.reaction != rFlee && m.reaction != rTalkBack)
                clearTasks(h); // back to what it was doing (a copy: the owner's movement again)
            if (m.own)
                g_rules.setBusy(m.id, false, msNow());
        }

        const Anim kWatch = {"lkup_loop", "ON_LOOKERS"}, kPointAnim = {"lkup_point", "ON_LOOKERS"}, kLaugh = {"Laugh_01", "RAPPING"};
        const Anim kAngry = {"riot_angry", "RIOT"}, kInsultAnim = {"fucku", "ped"}, kFlinch = {"EV_step", "ped"}, kWaveAnim = {"wave_loop", "ON_LOOKERS"};
        const Anim kPointShout = {"Pointup_shout", "ON_LOOKERS"}, kChallengeAnim = {"riot_challenge", "RIOT"}, kClap = {"bd_clap", "DANCING"};
        const Anim kShove = {"FightA_2", "ped"}, kBeckon = {"endchat_03", "ped"}, kGangTalk = {"prtial_gngtlkA", "GANGS"};

        bool dancing(const Snapshot &s, int player); // sa_emotes_dance.inc

        // How long a player's copy is left to its emote (holdsCopy()): `firmMs` whatever happens, then until `ms` or its first step
        struct Look
        {
            int64_t firm = 0, until = 0;
        };
        Look g_looks[kMaxPlayers];
        void keepLook(int player, int firmMs, int ms)
        {
            if (player >= 0 && player < kMaxPlayers)
                g_looks[player] = {msNow() + firmMs, msNow() + ms};
        }
        bool inWar(uint32_t h);                      // sa_emotes_war.inc: this game's version of a gang war's member

        // a cop gives chase: the player's own game makes them wanted, also when it has no copy of that cop just now
        void chased(const Snapshot &s, const Decision &d)
        {
            if (d.reaction != rCopChase || d.player != ownerId(s) || wantedLevel() >= 3)
                return;
            job(kOpAlterWantedNoDrop, {Arg::integer(0), Arg::integer(std::min(3, wantedLevel() + 1))}, 0);
            ++g_wanted;
            trainer::showToast("You pushed it too far: the cops are after you!");
        }

        // what a reaction looks and sounds like on a ped of this game (own: this game moves it too)
        void apply(const Snapshot &s, uint32_t h, bool own, int owner, const Decision &d)
        {
            const uint32_t ent = pedEntity(h);
            float at[3];
            if (!ent || !pedPos(ent, at) || inVehicle(ent))
                return;
            const uint32_t target = playerPed(s, d.player);
            const uint32_t tent = pedEntity(target);
            float tp[3] = {at[0], at[1], at[2]};
            if (tent)
                pedPos(tent, tp);
            const Kind kind = kindOfEnt(ent);
            const bool fem = kind == kCivFemale;
            const int64_t now = msNow();
            Managed &m = g_managed[h];
            if (m.reaction != rNone && m.reaction != d.reaction && m.camera) // a filmer that does something else: the camera goes
                job(kOpRemoveWeapon, {Arg::integer((int32_t)h), Arg::integer(kCameraWeapon)}, h), m.camera = false;
            dropJobsOf(h);
            m.reaction = d.reaction, m.own = own, m.player = d.player, m.owner = owner, m.id = d.ped, m.step = 0;
            m.until = now + reactionMs(d.reaction), m.nextAt = now + 1500;
            if (own && (d.reaction == rBrawl || d.reaction == rFan || d.reaction == rRing))
                g_rules.setBusy(d.ped, true, now);
            ++g_reactions;
            if (d.reaction != rFlee && tent)
                faceTo(h, at[0], at[1], tp[0], tp[1]);
            const int v = d.variant;
            switch (d.reaction)
            {
            case rGlance:
                if (v % 3 == 0)
                    playAnim(h, kWatch, false, 1800);
                break;
            case rWatch:
                playAnim(h, kWatch, true, kind == kCop ? 3500 : 6000);
                if (kind == kGang)
                    sayLine(h, say::kEyeingPlayer, -1, 400);
                if (kind == kCop)
                    m.until = now + 4000; // a few seconds, then he walks on
                break;
            case rRate:
            {
                static const int lines[] = {say::kDanceNot, say::kDanceLow, say::kDanceMed, say::kDanceHigh};
                playAnim(h, kWatch, true, 5000);
                sayLine(h, lines[v & 3], say::kShocked, 300 + 200 * (v & 3));
                break;
            }
            case rCheer:
                if (kind == kGang)
                    playPartial(h, kGangTalk, 3000), playAnim(h, def(kCheer).anims[v % variantCount(kCheer)], true, 6000, 1500);
                else if (v % 2)
                    playAnim(h, kClap, true, 7000, 0, &kWatch);
                else
                    playAnim(h, def(kCheer).anims[v % variantCount(kCheer)], true, 7000);
                sayLine(h, say::kBoxingCheer, say::kGangbangYes, 300 + 150 * (v % 5));
                break;
            case rJoinDance:
                playAnim(h, kGrooves[v % kGrooveCount], true, 60000, 200 * (v % 4));
                if (kind == kGang && v % 2)
                    sayLine(h, say::kGangbangYes, -1, 600);
                break;
            case rFilm:
                wantCamera(now);
                if (g_cameraLoaded && target)
                {
                    job(kOpGiveWeapon, {Arg::integer((int32_t)h), Arg::integer(kCameraWeapon), Arg::integer(1)}, h);
                    job(kOpSetCurrentWeapon, {Arg::integer((int32_t)h), Arg::integer(kCameraWeapon)}, h);
                    job(kOpAimAtChar, {Arg::integer((int32_t)h), Arg::integer((int32_t)target), Arg::integer(7000)}, h);
                    m.camera = true;
                }
                else
                    playAnim(h, kPointAnim, true, 6000);
                break;
            case rGather:
            {
                // a spot around the player, the same on every game (the owner walks it there; a copy follows)
                const float ang = (float)(mix(d.ped, (uint32_t)d.player) % 360u) * 0.0174533f, dist = 3.0f + (float)(v % 4);
                const float sx = tp[0] + std::cos(ang) * dist, sy = tp[1] + std::sin(ang) * dist;
                if (own)
                    job(kOpGoStraight, {Arg::integer((int32_t)h), Arg::real(sx), Arg::real(sy), Arg::real(tp[2]), Arg::integer(4), Arg::integer(6000)}, h);
                m.nextAt = now + 3500; // then cheer (frame: managedFrame)
                break;
            }
            case rLaugh:
                if (kind == kGang)
                    playOnce(h, kPointShout), playOnce(h, kLaugh, 1800);
                else
                    playOnce(h, kLaugh);
                if (v % 2 || kind == kGang)
                    sayLine(h, fem ? say::kInsultFemale : say::kInsultMale, say::kShocked, 500);
                break;
            case rInsult:
                playOnce(h, kind == kGang ? kPointShout : (v % 2 ? kInsultAnim : kAngry));
                sayLine(h, fem ? say::kInsultFemale : say::kInsultMale, say::kInsultMale, 200 + 150 * (v % 4));
                break;
            case rFlee:
            case rShocked:
                if (d.reaction == rShocked)
                {
                    playAnim(h, kWatch, false, 2500);
                    sayLine(h, say::kShocked, say::kPainPanic, 100 + 100 * (v % 4));
                    break;
                }
                if (own)
                    job(kOpFleePoint, {Arg::integer((int32_t)h), Arg::real(tp[0]), Arg::real(tp[1]), Arg::real(tp[2]), Arg::real(40.0f), Arg::integer(10000)}, h);
                sayLine(h, v % 2 ? say::kPainPanic : say::kShocked, say::kShocked);
                break;
            case rAngry:
                playOnce(h, kAngry);
                sayLine(h, say::kEyeingThreat, say::kInsultMale, 200);
                break;
            case rBrawl:
                // walk up and shove, then a fistfight (the owner's ped fights; a copy shoves and squares up)
                playOnce(h, kShove, 600);
                if (own && target)
                    job(kOpKillCharOnFoot, {Arg::integer((int32_t)h), Arg::integer((int32_t)target)}, h, nullptr, 1500);
                sayLine(h, say::kFight, say::kInsultMale, 100 + 250 * (v % 3));
                break;
            case rCopWarn:
                playOnce(h, kPointAnim);
                sayLine(h, say::kEyeingPlayer, say::kArrest, 200);
                break;
            case rCopChase:
                sayLine(h, say::kChaseFoot, say::kArrest);
                if (own)
                    chased(s, d);
                break;
            case rCopArrest:
                playOnce(h, kPointAnim);
                sayLine(h, (v & 3) >= 3 ? say::kSurrounded : say::kArrest, say::kArrest, 300);
                break;
            case rFlinch:
                playOnce(h, kFlinch);
                sayLine(h, say::kDodge, say::kShocked);
                break;
            case rWaveBack:
                playAnim(h, kWaveAnim, true, 2400, 300);
                sayLine(h, fem ? say::kHiFemale : say::kHiMale, say::kHiMale, 300);
                break;
            case rTalkBack:
            {
                static const int lines[] = {say::kAgreeGood, say::kAnsNo, say::kStateGood, say::kStateBad, say::kAgreeBad, say::kGreetMale, say::kDismiss, say::kChat};
                playPartial(h, kTalkAnims[v % kTalkAnimCount], 3000);
                int line = lines[v % 8];
                if (line == say::kGreetMale && fem)
                    line = say::kGreetFem;
                sayLine(h, line, say::kChat, 400);
                break;
            }
            case rRefuse:
                playOnce(h, kBeckon);
                sayLine(h, say::kDismiss, say::kAnsNo, 200);
                break;
            case rRing:
                playAnim(h, v & 1 ? kClap : kWatch, true, kRingMs, 150 * (v % 5), &kWatch);
                break;
            case rGloat:
                playOnce(h, kChallengeAnim);
                playOnce(h, kLaugh, 2400);
                sayLine(h, say::kGloat, fem ? say::kInsultFemale : say::kInsultMale, 200);
                break;
            case rFan:
                playOnce(h, kAngry);
                sayLine(h, say::kDanceHigh, say::kGangbangYes, 300);
                m.nextAt = now + 2200; // then follows (managedFrame)
                break;
            case rChant:
                playAnim(h, def(kCheer).anims[0], true, 5000, 200 * (v % 4));
                sayLine(h, say::kGangbangYes, say::kBoxingCheer, 300);
                break;
            default:
                break;
            }
        }

        // a few times a second: reactions that run on (a gathering crowd cheers once there; dancers and watchers stay while
        // their dancer dances; a fan follows); the ones that are over are let go
        void managedFrame(const Snapshot &s, int64_t now)
        {
            for (auto it = g_managed.begin(); it != g_managed.end();)
            {
                const uint32_t h = it->first;
                Managed &m = it->second;
                if (inWar(h)) // a fan fighting in a gang war: the war's (it follows again after)
                {
                    ++it;
                    continue;
                }
                if (!pedLive(h) || healthOf(pedEntity(h)) <= 0.0f)
                {
                    if (m.own)
                        g_rules.setBusy(m.id, false, now);
                    it = g_managed.erase(it);
                    continue;
                }
                const uint32_t target = playerPed(s, m.player), tent = pedEntity(target), ent = pedEntity(h);
                float tp[3] = {0, 0, 0}, at[3] = {0, 0, 0};
                const bool haveTarget = tent && pedPos(tent, tp);
                pedPos(ent, at);
                const bool danceCrowd = m.reaction == rJoinDance || m.reaction == rWatch || m.reaction == rRate || m.reaction == rCheer || m.reaction == rFilm;
                if (danceCrowd && dancing(s, m.player))
                    m.until = std::max(m.until, now + 1500); // stays while their dancer dances
                bool over = now >= m.until;
                if (m.reaction == rBrawl && (!haveTarget || dist2(at[0], at[1], tp[0], tp[1]) > 35.0f * 35.0f || healthOf(tent) <= 0.0f))
                    over = true; // its target is far away or down
                if (m.reaction == rFan && (!haveTarget || healthOf(tent) <= 0.0f))
                    over = true;
                if (over)
                {
                    letGo(h, m);
                    it = g_managed.erase(it);
                    continue;
                }
                if (now >= m.nextAt)
                {
                    m.nextAt = now + 1200;
                    if (m.reaction == rGather && haveTarget)
                    {
                        faceTo(h, at[0], at[1], tp[0], tp[1]);
                        playAnim(h, def(kCheer).anims[m.id % variantCount(kCheer)], true, 5000);
                        sayLine(h, say::kBoxingCheer, say::kGangbangYes, 200 * (m.id % 4));
                        m.reaction = rCheer, m.nextAt = m.until;
                    }
                    else if (m.reaction == rFan && haveTarget)
                    {
                        // a fan follows their CJ (the owner's ped; a copy goes where it goes), and dances when they dance
                        m.nextAt = now + 1500;
                        if (dancing(s, m.player))
                        {
                            if (m.step != 1)
                                playAnim(h, kGrooves[(m.id + 3) % kGrooveCount], true, kUntilCleared), m.step = 1;
                        }
                        else if (m.own && (m.step != 2 || dist2(at[0], at[1], tp[0], tp[1]) > 8.0f * 8.0f))
                        {
                            if (m.step == 1)
                                clearTasks(h);
                            job(kOpFollowFootsteps, {Arg::integer((int32_t)h), Arg::integer((int32_t)target)}, h);
                            m.step = 2, m.nextAt = now + 5000;
                        }
                        else if (!m.own && m.step == 1)
                            clearTasks(h), m.step = 0;
                    }
                    else if (m.reaction == rJoinDance && m.step++ % 8 == 7)
                        playAnim(h, kGrooves[(m.id + m.step) % kGrooveCount], true, 60000); // a new groove now and then
                }
                ++it;
            }
        }
        // the dancer stopped: the people dancing or watching for them go back to what they did
        void releaseDanceCrowd(int player)
        {
            for (auto it = g_managed.begin(); it != g_managed.end();)
            {
                const Managed &m = it->second;
                if (m.player == player && (m.reaction == rJoinDance || m.reaction == rWatch || m.reaction == rRate || m.reaction == rCheer || m.reaction == rFilm))
                {
                    letGo(it->first, m);
                    it = g_managed.erase(it);
                }
                else
                    ++it;
            }
        }
        int fansOf(int player, bool ownOnly)
        {
            int n = 0;
            for (const auto &m : g_managed)
                n += m.second.reaction == rFan && m.second.player == player && (!ownOnly || m.second.own);
            return n;
        }

        // ---- deciding for this game's own peds, and sending it -------------------------------------------------------
        void startWar(const Snapshot &s, const Calls &calls, float x, float y, int64_t now); // sa_emotes_war.inc
        void personChallenges(const Snapshot &s, uint16_t ped, int player, int64_t now);    // sa_emotes_challenge.inc

        void applyDecisions(const Snapshot &s, const std::vector<PedView> &peds, const std::vector<Decision> &ds)
        {
            for (const Decision &d : ds)
            {
                for (const PedView &p : peds)
                    if (p.id == d.ped)
                        apply(s, p.handle, true, ownerId(s), d);
                g_toSend.push_back(d);
            }
        }
        void handleCalls(const Snapshot &s, const Calls &calls, const Event &ev, int64_t now)
        {
            if (calls.war)
                startWar(s, calls, ev.x, ev.y, now);
            if (calls.challengePed && g_cfg.challenges)
                personChallenges(s, calls.challengePed, calls.challengePlayer, now);
        }
        EmoteListener g_listener; // [sa] Wingman: the cheers and point-and-laughs it counts as backup and heckles
        void decideAndApply(const Snapshot &s, const Event &ev, int dancers = 1)
        {
            if (g_listener && (ev.emote == kCheer || ev.emote == kPointLaugh) && !ev.inCar)
                g_listener(ev.player, (int)ev.emote, ev.x, ev.y, ev.heading);
            std::vector<PedView> peds;
            ownPeds(ev.x, ev.y, peds);
            std::vector<Decision> ds;
            Calls calls;
            g_rules.cfg = g_cfg;
            g_rules.onEmote(ev, peds, ds, calls, dancers);
            applyDecisions(s, peds, ds);
            handleCalls(s, calls, ev, ev.ms);
        }
        void sendDecisions(const Snapshot &s)
        {
            if (g_toSend.empty())
                return;
            if (!s.online)
            {
                g_toSend.clear();
                return;
            }
            std::lock_guard<std::mutex> lock(g_mu);
            for (size_t at = 0; at < g_toSend.size(); at += kMaxReactPerMsg)
            {
                const size_t cnt = std::min<size_t>(kMaxReactPerMsg, g_toSend.size() - at);
                const ReactHead head{kSubReact, (uint8_t)cnt, {0, 0}, ++g_s.mySeq};
                Packet p = bytes(head);
                for (size_t i = 0; i < cnt; ++i)
                {
                    const Decision &d = g_toSend[at + i];
                    const ReactRec r{d.ped, (uint8_t)d.reaction, (uint8_t)d.player, d.variant, 0};
                    const Packet rb = bytes(r);
                    p.insert(p.end(), rb.begin(), rb.end());
                }
                queueOut(std::move(p), kReactRepeats);
                ++g_s.sentReacts;
            }
            g_toSend.clear();
        }
        // one reaction of this game's own ped, played here and sent
        void react(const Snapshot &s, uint32_t h, Reaction r, int player, uint8_t variant)
        {
            const Decision d{(uint16_t)h, r, player, variant, true};
            apply(s, h, true, ownerId(s), d);
            g_toSend.push_back(d);
        }

        // ---- this game's player: the input, the menu, the prompt ----------------------------------------------------
        bool g_menuOpen = false, g_crewMenu = false, g_talk = false, g_keyWas[24] = {};
        int64_t g_menuUntil = 0, g_talkGestureAt = 0, g_talkLineAt = 0, g_remoteTalkAt[kMaxPlayers] = {}, g_remoteLineAt[kMaxPlayers] = {};
        int g_last = kWave, g_talkStep = 0;
        uint32_t g_fired = 0, g_menuOpens = 0;
        std::atomic<int> g_testDo{0}, g_testTalk{-1};
        float g_lastHealth = -1;
        bool g_hit = false; // this game's CJ was hurt this frame
        const char *g_lastLeave = "-"; // why this game's CJ last stopped dancing or left a crew (status, tests)
        const char *leaveWhy(bool car, bool hit, bool dead, bool mission)
        {
            return car ? "car" : hit ? "hit" : dead ? "dead" : mission ? "mission" : "buttons";
        }

        // the prompt (top left): one line the player can act on with the emote key
        std::string g_prompt;
        int64_t g_promptUntil = 0;
        void showHud(const std::string &t, int ms)
        {
            luahud::scriptHudModel().say(kHudName, luahud::Message::Help, t, (uint64_t)sa_clock::nowMs(), ms);
        }
        void clearHud() { luahud::scriptHudModel().clearMessages(kHudName); }
        void setPrompt(const std::string &t, int64_t until)
        {
            if (t != g_prompt || until > g_promptUntil + 500)
                showHud(t, (int)std::max<int64_t>(500, until - msNow()));
            g_prompt = t, g_promptUntil = until;
        }
        void clearPrompt()
        {
            if (!g_prompt.empty())
                clearHud();
            g_prompt.clear(), g_promptUntil = 0;
        }

        void showMenu(bool car)
        {
            std::string t;
            if (g_crewMenu)
            {
                t = "Crew emotes (with other players near)\n";
                for (int e = kRaise; e < kCrewEnd; ++e)
                    t += sa_str::fmt<64>("%d  %s\n", e - kRaise + 1, crewName(e));
            }
            else
            {
                t = "Emotes (G again: repeat)\n";
                for (int e = 1; e < kEmoteCount; ++e)
                {
                    if (car && (!def(e).inCar || e == 2))
                        continue;
                    t += sa_str::fmt<64>("%d  %s%s\n", e, def(e).name, e == kDance && !car ? " (stick: moves)" : "");
                }
                if (!car)
                    t += "8  Crew emotes...\n";
                t += std::string(platform::keyName(g_talkKey.load())) + "  Talk " + (g_talk ? "(on)" : "(off)");
            }
            showHud(t, 4000);
        }
        void closeMenu()
        {
            if (g_menuOpen)
                clearHud();
            g_menuOpen = false, g_crewMenu = false;
            g_prompt.clear();
        }

        bool edge(int slot, int key)
        {
            const bool down = key > 0 && ps2control::keyDown(key) && modscript::keysForGame(key);
            const bool was = g_keyWas[slot];
            g_keyWas[slot] = down;
            return down && !was;
        }
    }
}

// the features: each in its own file, inside this anonymous namespace (they use the parts above)
namespace gtasa::emotes
{
    namespace
    {
#include "game/sa_emotes_dance.inc"
#include "game/sa_emotes_crew.inc"
#include "game/sa_emotes_challenge.inc"
#include "game/sa_emotes_war.inc"
    }
}

namespace gtasa::emotes
{
    namespace
    {
        // ---- one-shot emotes ------------------------------------------------------------------------------------------
        const Anim &emoteAnim(Emote e, int variant) { return def(e).anims[e == kPointLaugh ? 0 : variant % variantCount(e)]; } // point always comes before the laugh
        struct Shown // the last one of each player on this game, for `emotes status`
        {
            int emote = 0, variant = 0;
            uint32_t count = 0;
        };
        Shown g_shown[kMaxPlayers];
        void playEmote(int player, uint32_t ped, Emote e, int variant, bool car)
        {
            if (player >= 0 && player < kMaxPlayers)
                g_shown[player] = {e, variant, g_shown[player].count + 1};
            const EmoteDef &d = def(e);
            if (car)
                return sayLine(ped, d.sayCar, -1);
            // a new emote replaces what is left of the last one (the laugh after a point); each plays one time
            dropJobsOf(ped);
            if (e == kSurrender) // the game's own: the hands go up once and stay there until the time is over
                job(kOpHandsUp, {Arg::integer((int32_t)ped), Arg::integer(d.ms)}, ped);
            else if (e == kPointLaugh) // point, then laugh
                playOnce(ped, emoteAnim(e, variant)), playOnce(ped, d.anims[1], 1400);
            else if (const Anim &a = emoteAnim(e, variant); a.name)
                playOnce(ped, a);
            sayLine(ped, d.sayFoot, e == kSurrender ? -1 : say::kInsultMale, 150);
        }

        // An emote waits until its animation is loaded, else something else is shown. The others' copies here are shown a little in the
        // past: theirs also waits until the copy stands, else its last steps end it.
        constexpr int kStandMs = 500, kLoadMs = 2000, kTheirLoadMs = 6000; // waits this long for each at most. Who does it had the list open meanwhile, the others only now begin to load
        struct Waiting
        {
            bool on = false;
            Emote emote = kNone;
            int variant = 0;
            int64_t since = 0, seenAt = 0;
            float x = 0, y = 0;
        };
        Waiting g_waiting[kMaxPlayers];
        void waitingFrame(const Snapshot &s, int64_t now)
        {
            for (int p = 0; p < kMaxPlayers; ++p)
            {
                Waiting &w = g_waiting[p];
                if (!w.on)
                    continue;
                const int64_t age = now - w.since;
                const int loadMs = p == ownerId(s) ? kLoadMs : kTheirLoadMs;
                const uint32_t ped = playerPed(s, p), ent = pedEntity(ped);
                float at[3];
                if (age > loadMs + 1000) // the mod was off or a cutscene ran meanwhile
                {
                    w.on = false;
                    continue;
                }
                if (!playerHere(s, p) || dancing(s, p) || !ent || !pedPos(ent, at))
                {
                    w.on = !dancing(s, p) && playerHere(s, p) && age < loadMs; // between two bodies, or gone
                    continue;
                }
                const bool car = inVehicle(ent);
                bool loaded = true, stands = p == ownerId(s);
                if (!car)
                {
                    const Anim &a = emoteAnim(w.emote, w.variant);
                    if (a.name)
                        wantBlock(a.block, now), loaded = blockReady(a.block);
                    if (w.emote == kPointLaugh)
                        wantBlock(def(w.emote).anims[1].block, now), loaded = loaded && blockReady(def(w.emote).anims[1].block);
                    if (!stands && w.seenAt && now > w.seenAt)
                        stands = std::sqrt(dist2(at[0], at[1], w.x, w.y)) * 1000.0f / (float)(now - w.seenAt) < 0.6f; // metres a second
                    if (now > w.seenAt)
                        w.x = at[0], w.y = at[1], w.seenAt = now;
                }
                if (!car && !stands && age > 1500) // walks again: over before it could be shown
                {
                    w.on = false;
                    continue;
                }
                if (!car && ((!loaded && age < loadMs) || (!stands && age < kStandMs)))
                    continue;
                w.on = false;
                if (!loaded)
                    std::fprintf(stderr, "[emotes] player %d's emote %d: its animation did not load in %d ms, a stand-in is shown (interior %u)\n", p, w.emote, loadMs, sa_guest::rd32(::gtasa::addr::kCurrArea));
                playEmote(p, ped, w.emote, w.variant, car);
                if (!car)
                    keepLook(p, 500, def(w.emote).ms + 1500);
            }
        }

        void fire(Snapshot &s, Emote e, int64_t now)
        {
            const uint32_t cj = myCj(), h = pedHandle(cj);
            float p[3];
            if (!h || !pedPos(cj, p))
                return;
            const bool car = inVehicle(cj);
            if (car && !def(e).inCar)
            {
                trainer::showToast(std::string(def(e).name) + " needs you on foot.");
                return;
            }
            if (onMission() && !car && e == kDance)
            {
                trainer::showToast("Not during a mission.");
                return;
            }
            g_last = e;
            if (e == kDance && !car)
                return startDance(s, now); // the freestyle (sa_emotes_dance.inc)
            if (g_dance.on)
                stopDance(s, now, false);
            ++g_fired;
            const uint32_t seed = mix((uint32_t)now, (uint32_t)(ownerId(s) + 1) * 7919u + g_fired);
            const int variant = (int)(seed % 7u);
            g_waiting[ownerId(s)] = {true, e, variant, now}; // waitingFrame() plays it, this same frame when it is loaded
            Event ev;
            ev.player = ownerId(s), ev.emote = e, ev.inCar = car, ev.x = p[0], ev.y = p[1], ev.z = p[2], ev.heading = pedHeading(cj);
            ev.seed = seed ^ (uint32_t)variant << 24, ev.ms = now;
            if (s.online)
            {
                std::lock_guard<std::mutex> lock(g_mu);
                const EmoteMsg m{kSubEmote, (uint8_t)e, (uint8_t)variant, (uint8_t)(car ? 1 : 0), ++g_s.mySeq, seed, p[0], p[1], p[2], ev.heading};
                queueOut(bytes(m), kEmoteRepeats);
                ++g_s.sentEmotes;
            }
            decideAndApply(s, ev);
        }

        void setTalk(Snapshot &s, bool on)
        {
            if (on == g_talk)
                return;
            g_talk = on;
            g_talkGestureAt = g_talkLineAt = 0;
            trainer::showToast(on ? "Talking (N to stop)" : "Stopped talking");
            if (s.online)
            {
                std::lock_guard<std::mutex> lock(g_mu);
                g_s.talkMine = on, g_s.talkSentAt = msNow();
                const TalkMsg t{kSubTalk, (uint8_t)(on ? 1 : 0), {0, 0}, ++g_s.mySeq};
                queueOut(bytes(t), kEmoteRepeats);
            }
        }

        void input(Snapshot &s, int64_t now)
        {
            const bool car = inVehicle(myCj());
            if (g_testKey.exchange(0)) // tests: the emote key
            {
                if (!promptKey(s, now) && g_dance.on)
                    clap(now);
            }
            if (edge(0, g_menuKey.load()))
            {
                // the emote key: a prompt first (join a crew, challenge, tag in), then the dance's clap, then the list
                if (promptKey(s, now))
                    closeMenu();
                else if (g_dance.on)
                    clap(now);
                else if (g_menuOpen && now < g_menuUntil && !g_crewMenu)
                {
                    closeMenu();
                    fire(s, (Emote)g_last, now);
                }
                else
                {
                    g_menuOpen = true, g_crewMenu = false, g_menuUntil = now + 4000, ++g_menuOpens;
                    showMenu(car);
                    for (const char *b : {"RIOT", "ON_LOOKERS", "RAPPING", "DANCING"}) // ready by the time a number is pressed
                        wantBlock(b, now);
                }
            }
            if (g_menuOpen)
            {
                if (now >= g_menuUntil)
                    closeMenu();
                else
                    for (int e = 1; e <= 9; ++e)
                        if (edge(1 + e, platform::KEY_ZERO + e))
                        {
                            if (g_crewMenu)
                            {
                                if (e <= kCrewEnd - kRaise)
                                {
                                    closeMenu();
                                    startCrew(s, kRaise + e - 1, now);
                                }
                            }
                            else if (e == 8 && !car)
                            {
                                g_crewMenu = true, g_menuUntil = now + 4000;
                                showMenu(car);
                            }
                            else if (e < kEmoteCount && !(car && e == 2))
                            {
                                closeMenu();
                                fire(s, (Emote)e, now);
                            }
                            break;
                        }
            }
            else
                for (int e = 1; e <= 9; ++e) // keep the edges current
                    edge(1 + e, platform::KEY_ZERO + e);
            if (edge(12, g_talkKey.load()))
                setTalk(s, !g_talk);
        }

        // talking: gestures over the walk and a line now and then, on this game's CJ and on the puppets of the ones who talk
        void talkFrame(Snapshot &s, int64_t now)
        {
            const uint32_t cj = myCj(), h = pedHandle(cj);
            if (g_talk && (inVehicle(cj) || g_dance.on))
                setTalk(s, false);
            if (g_talk && h)
            {
                if (now >= g_talkGestureAt)
                    g_talkGestureAt = now + kTalkGestureMs, playPartial(h, kTalkAnims[(g_talkStep * 3) % kTalkAnimCount], kTalkGestureMs + 400);
                if (now >= g_talkLineAt)
                    g_talkLineAt = now + kTalkLineMs, sayLine(h, kTalkLines[g_talkStep % kTalkLineCount], say::kChat), ++g_talkStep;
            }
            for (int id = 0; id < kMaxPlayers; ++id)
            {
                const bool mine = id == ownerId(s);
                const bool talking = mine ? g_talk : (s.online && s.talking[id] && s.players[id].active && !s.players[id].inVehicle);
                if (!talking)
                    continue;
                const uint32_t ph = playerPed(s, id), pe = pedEntity(ph);
                float pp[3];
                if (!pe || !pedPos(pe, pp))
                    continue;
                if (!mine)
                {
                    wantBlock("GANGS", now);
                    if (now >= g_remoteTalkAt[id])
                        g_remoteTalkAt[id] = now + kTalkGestureMs, playPartial(ph, kTalkAnims[(id + now / kTalkGestureMs) % kTalkAnimCount], kTalkGestureMs + 400);
                    if (now >= g_remoteLineAt[id])
                        g_remoteLineAt[id] = now + kTalkLineMs, sayLine(ph, kTalkLines[(id + now / kTalkLineMs) % kTalkLineCount], say::kChat);
                }
                // the owner of the people near them: now and then one answers
                if (now >= g_talkTickAt[id])
                {
                    g_talkTickAt[id] = now + 4000;
                    std::vector<PedView> peds;
                    ownPeds(pp[0], pp[1], peds);
                    Decision d;
                    if (g_rules.talkTick(id, pp[0], pp[1], mix((uint32_t)(now / 4000), (uint32_t)id), now, peds, d))
                    {
                        for (const PedView &p : peds)
                            if (p.id == d.ped)
                                apply(s, p.handle, true, ownerId(s), d);
                        g_toSend.push_back(d);
                    }
                }
            }
        }

        // a body of the newer kinds, from another game (or this one's own, delivered here too)
        void dispatch(Snapshot &s, int from, const Packet &p, int64_t at)
        {
            switch (p[0])
            {
            case kSubDance: if (p.size() == sizeof(DanceMsg)) { DanceMsg m; std::memcpy(&m, p.data(), sizeof m); onDance(s, from, m, at); } break;
            case kSubCrew: if (p.size() == sizeof(CrewMsg)) { CrewMsg m; std::memcpy(&m, p.data(), sizeof m); onCrew(s, from, m, at); } break;
            case kSubChallenge: if (p.size() == sizeof(ChallengeMsg)) { ChallengeMsg m; std::memcpy(&m, p.data(), sizeof m); onChallenge(s, from, m, at); } break;
            case kSubWar:
                if (p.size() >= sizeof(WarHead))
                {
                    WarHead h;
                    std::memcpy(&h, p.data(), sizeof h);
                    std::vector<WarRec> recs((p.size() - sizeof h) / sizeof(WarRec));
                    if (!recs.empty())
                        std::memcpy(recs.data(), p.data() + sizeof h, recs.size() * sizeof(WarRec));
                    onWar(s, from, h, recs, at);
                }
                break;
            default: break;
            }
        }

        void cleanupAll(Snapshot &s, int64_t now)
        {
            stopDance(s, now, true);
            leaveCrew(s, now, true);
            endChallenges(s, now);
            endWars(s, now);
            for (const auto &m : g_managed)
                letGo(m.first, m.second);
            g_managed.clear();
            g_rules.clear();
            g_toSend.clear();
            closeMenu();
            clearPrompt();
            g_talk = false;
            releaseBlocks(now, true);
        }

        bool g_wasActive = false, g_wasMission = false;
        uint32_t g_frame = 0;
        int64_t g_managedAt = 0, g_slowAt = 0;

        void frame()
        {
            ++g_frame;
            if (g_frame % 30 == 1)
                readSettings();
            const bool on = g_on.load();
            const bool safe = trainer::playerReady() && sa_overlays::sceneName() != "cutscene.nm" && !trainer::locksGame();
            if (!on || !safe)
            {
                if (g_wasActive && !on) // switched off: let everything go (once the game is safe to touch)
                {
                    if (safe)
                    {
                        Snapshot s;
                        cleanupAll(s, msNow());
                        drainJobs();
                    }
                    std::lock_guard<std::mutex> lock(g_mu);
                    g_s.events.clear(), g_s.reacts.clear(), g_s.raw.clear(), g_s.talkMine = false, g_s.out.clear();
                }
                if (!on)
                    g_wasActive = false;
                if (on && !safe)
                    closeMenu(), clearPrompt();
                if (!g_jobs.empty() && (on ? safe : true))
                    drainJobs();
                return;
            }
            g_wasActive = true;
            checkBlocksAt(sa_guest::rd32(::gtasa::addr::kCurrArea));
            Snapshot s;
            const int64_t now = msNow();
            {
                std::lock_guard<std::mutex> lock(g_mu);
                s.online = g_s.online && now - g_s.tickAt < 1000, s.myId = s.online ? g_s.myId : -1, s.host = s.online && g_s.host;
                std::copy(std::begin(g_s.players), std::end(g_s.players), s.players);
                s.events.swap(g_s.events);
                s.reacts.swap(g_s.reacts);
                s.raw.swap(g_s.raw);
                for (int i = 0; i < kMaxPlayers; ++i)
                {
                    if (g_s.talking[i] && now - g_s.talkHeard[i] > 3 * kTalkEveryMs)
                        g_s.talking[i] = false; // its talk messages stopped
                    s.talking[i] = g_s.talking[i];
                }
                // the settings: the host's for a joiner that heard them lately, else this game's own
                const Config mine = (g_frame % 30 == 1 || g_frame < 3) ? localConfig() : g_cfg;
                if (s.online && !s.host && now - g_s.hostCfgAt < 10000)
                    g_cfg = g_s.hostCfg;
                else
                    g_cfg = mine, g_s.hostCfg = mine;
            }
            g_rules.cfg = g_cfg;
            // this game's CJ hurt this frame (ends a dance or a crew emote)
            const float hp = healthOf(myCj());
            g_hit = g_lastHealth >= 0 && hp < g_lastHealth - 0.5f;
            g_lastHealth = hp;
            // a mission started here: this game's CJ leaves what it is in, and this game's wars end
            const bool mission = onMission();
            if (mission && !g_wasMission)
            {
                stopDance(s, now, false);
                leaveCrew(s, now, false);
                forfeitChallenges(s, now);
                endOwnWars(s, now, false);
            }
            g_wasMission = mission;

            input(s, now);
            if (const int e = g_testDo.exchange(0); e > 0)
            {
                if (isCrew(e))
                    startCrew(s, e, now);
                else
                    fire(s, (Emote)e, now);
            }
            if (const int t = g_testTalk.exchange(-1); t >= 0)
                setTalk(s, t == 1);
            // the others' emotes: played on their puppets, and this game's people react
            for (In &in : s.events)
            {
                in.ev.ms = now;
                if (in.ev.emote > kDance && in.ev.emote < kEmoteCount)
                    g_waiting[in.from] = {true, in.ev.emote, in.variant, now};
                else if (in.ev.inCar) // singing along
                    sayLine(playerPed(s, in.from), def(in.ev.emote).sayCar);
                decideAndApply(s, in.ev);
            }
            // the other owners' reactions, on this game's copies of their people
            for (const ReactIn &r : s.reacts)
            {
                if (r.rec.reaction == rNone || r.rec.reaction >= rReactionCount)
                    continue;
                const Decision d{r.rec.ped, (Reaction)r.rec.reaction, (int)r.rec.player, r.rec.variant, false};
                chased(s, d);
                const uint32_t h = networld::copyHandle(r.owner, r.rec.ped);
                if (!h || !pedLive(h) || inWar(h))
                    continue;
                apply(s, h, false, r.owner, d);
            }
            for (const Raw &r : s.raw)
                dispatch(s, r.from, r.p, r.at);
            waitingFrame(s, now); // after a dance's end, which clears the copy
            // [sa] Wingman's provocations (a slap by a gang member, a cop waving a pair off): decided like a flip-off for this game's people
            {
                std::vector<Event> pv;
                {
                    std::lock_guard<std::mutex> lock(g_mu);
                    pv.swap(g_provokes);
                }
                for (Event &ev : pv)
                    ev.ms = now, decideAndApply(s, ev);
            }
            crewFrame(s, now); // first: "emotes stop" in a crew leaves the crew (a Crew line's leader dances too)
            danceFrame(s, now);
            g_testStop.store(0); // "emotes stop" with nothing to stop does nothing later
            challengeFrame(s, now);
            warFrame(s, now);
            talkFrame(s, now);
            if (now >= g_managedAt)
                g_managedAt = now + 250, managedFrame(s, now);
            if (g_prompt.size() && now >= g_promptUntil)
                clearPrompt();
            sendDecisions(s);
            if (now >= g_slowAt)
                g_slowAt = now + 2000, releaseBlocks(now, false);
            drainJobs();
        }

        std::string statusText()
        {
            std::lock_guard<std::mutex> lock(g_mu);
            std::string out = sa_str::fmt<640>(
                "ok on=%d force=%d online=%d me=%d talk=%d fired=%u menu_opens=%u sent_emotes=%u heard_emotes=%u sent_reacts=%u heard_reacts=%u "
                "sent_raw=%u heard_raw=%u reactions=%u managed=%zu rules_peds=%zu anims=%u lines=%u wanted=%u jobs=%zu blocks=%d%d%d%d%d%d camera=%d "
                "mission=%d cfg=%d%d%d:%d:%d:%d%d:%d",
                g_on.load() ? 1 : 0, g_force.load(), g_s.online ? 1 : 0, g_s.myId, g_talk ? 1 : 0, g_fired, g_menuOpens, g_s.sentEmotes, g_s.heardEmotes,
                g_s.sentReacts, g_s.heardReacts, g_s.sentRaw, g_s.heardRaw, g_reactions, g_managed.size(), g_rules.pedCount(), g_anims, g_lines, g_wanted,
                g_jobs.size(), g_blocks[0].loaded, g_blocks[1].loaded, g_blocks[2].loaded, g_blocks[3].loaded, g_blocks[4].loaded, g_blocks[5].loaded,
                g_cameraLoaded ? 1 : 0, onMission() ? 1 : 0, g_cfg.dance, g_cfg.crew, g_cfg.challenges, g_cfg.gangWar, g_cfg.gunChance, g_cfg.biggerWar,
                g_cfg.fansFight, g_cfg.crowd);
            for (int i = 0; i < kMaxPlayers; ++i)
            {
                if (g_s.talking[i])
                    out += sa_str::fmt<32>(" talking=%d", i);
                if (g_shown[i].count)
                    out += sa_str::fmt<48>(" shown%d=%d:%d:%u", i, g_shown[i].emote, g_shown[i].variant, g_shown[i].count);
            }
            out += danceStatus() + crewStatus() + challengeStatus() + warStatus();
            return out;
        }
        std::string pedsText()
        {
            static const char *names[] = {"-", "glance", "watch", "rate", "cheer", "dance", "film", "gather", "laugh", "insult", "flee",
                                          "angry", "brawl", "copwarn", "copchase", "arrest", "flinch", "waveback", "talkback", "refuse",
                                          "ring", "gloat", "fan", "shocked", "chant"};
            static_assert(sizeof(names) / sizeof(names[0]) == rReactionCount, "a name for every reaction");
            std::string out = sa_str::fmt<64>("ok %zu", g_managed.size());
            const int64_t now = msNow();
            for (const auto &m : g_managed)
                out += sa_str::fmt<96>(" | %04x %s %s owner=%d id=%04x player=%d left_ms=%d", m.first, names[std::min<int>(m.second.reaction, rReactionCount - 1)],
                                       m.second.own ? "own" : "copy", m.second.owner, m.second.id, m.second.player, (int)(m.second.until - now));
            return out;
        }
        // this game's own people near its CJ, as the rules see them (tests)
        std::string nearText()
        {
            float me[3];
            if (!pedPos(myCj(), me))
                return "error no CJ";
            std::vector<PedView> peds;
            ownPeds(me[0], me[1], peds);
            std::string out = sa_str::fmt<32>("ok %zu", peds.size());
            for (const PedView &p : peds)
                out += sa_str::fmt<96>(" | %04x kind=%d gang=%d dist=%.1f busy=%d", p.handle, (int)p.kind, p.gang, std::sqrt(dist2(p.x, p.y, me[0], me[1])),
                                       g_rules.busy(p.id) ? 1 : 0);
            return out;
        }
    }

    // [sa] Wingman's ties (sa_emotes.h)
    int fanCount(int player) { return g_on.load() ? fansOf(player, false) : 0; }
    bool holdsCopy(int player, bool moves)
    {
        if (!g_on.load() || player < 0 || player >= kMaxPlayers)
            return false;
        Look &l = g_looks[player];
        const int64_t now = msNow();
        if (now < l.firm)
            return true;
        if (moves)
            l = {};
        return now < l.until;
    }
    bool camera(float src[3], float front[3], float up[3], float &fov)
    {
        const Stage &g = g_stage;
        if (!g.viewOn || !g_dance.on || msNow() - g.viewAt > kViewStaleMs)
            return false;
        float l = 0;
        for (int k = 0; k < 3; ++k)
            src[k] = g.view.pos[k], front[k] = g.view.at[k] - g.view.pos[k], l += front[k] * front[k];
        l = std::sqrt(l);
        const float flat = std::hypot(front[0], front[1]);
        if (!(flat > 0.05f))
            return false;
        for (int k = 0; k < 3; ++k)
            front[k] /= l;
        up[0] = -front[0] * front[2] * l / flat, up[1] = -front[1] * front[2] * l / flat, up[2] = flat / l;
        fov = g.view.fov;
        return true;
    }
    void setListener(EmoteListener fn) { g_listener = std::move(fn); }
    bool provoke(int player, float x, float y, float z, float heading)
    {
        if (!g_on.load() || player < 0 || player >= kMaxPlayers)
            return false;
        Event ev;
        ev.player = player, ev.emote = kTaunt, ev.x = x, ev.y = y, ev.z = z, ev.heading = heading;
        ev.seed = mix((uint32_t)msNow(), (uint32_t)player * 7919u + 0x5A1Au);
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_provokes.size() < 8)
            g_provokes.push_back(ev);
        return true;
    }

    void registerSettings()
    {
        const settings::Rows rows{"Gameplay", "Emotes"};
        rows.toggle("coop.emotes", "Emotes NPCs react to",
                    "Quick emotes (dance, wave, flip off, talk, crew emotes...) that people around react to, shared with your co-op friends. G opens the list, N talks.", 0,
                    "SA_EMOTES");
        for (int i = 0; i < 2; ++i)
        {
            settings::Spec s = rows.spec(i ? "coop.emote_talk_key" : "coop.emote_menu_key", i ? "Talk on / off" : "Emote list",
                                         i ? "Emotes: CJ chats with his hands while he walks, until you press it again."
                                           : "Emotes: opens the list; a number key fires one, this key again repeats the last; it also joins a crew emote, "
                                             "challenges someone to a dance and claps while dancing.",
                                         settings::Type::Key, i ? platform::KEY_N : platform::KEY_G);
            s.optional = true;
            settings::add(s);
        }
        rows.toggle("coop.emote_dance", "Freestyle dance", "Emotes: Dance starts a loop the move stick drives; CJs dancing near each other keep one beat. (The host's setting counts.)", 1);
        rows.toggle("coop.emote_crew", "Crew emotes", "Emotes: Raise 'em up, Crew line, Hype buddies and Handshake with other players near. (The host's setting counts.)", 1);
        rows.toggle("coop.emote_challenges", "Dance challenges", "Emotes: challenge people to a call-and-response dance; win and they become your fan. (The host's setting counts.)", 1);
        rows.choice("coop.emote_crowd", "Crowd", "Emotes: how many people react to a dance. (The host's setting counts.)", {{"Off", 0}, {"Small", 1}, {"Rowdy", 2}}, 2);
        const settings::Rows war{"Gameplay", "Emote gang wars"};
        war.choice("coop.emote_gang_war", "Flipping off a gang",
                   "Emotes: how far flipping off a gang group can go: insults only, a fistfight, or a gang war (two players flipping them off together start it "
                   "at once). Grove counts like any gang. Nothing is saved: no territory. (The host's setting counts.)",
                   {{"Insults", 0}, {"Brawl only", 1}, {"War", 2}}, 2);
        std::vector<settings::Choice> pct;
        for (int p = 0; p <= 100; p += 5)
            pct.push_back({std::to_string(p) + "%", p});
        war.choice("coop.emote_war_gun_chance", "Wars with guns", "Emotes: the chance a gang war's gang has pistols; otherwise fists only. (The host's setting counts.)", pct, 35);
        war.toggle("coop.emote_bigger_war", "Bigger wars", "Emotes: up to two waves of three more gang members join a war (only when the game has room). (The host's setting counts.)", 0);
        war.toggle("coop.emote_fans_fight", "Fans fight", "Emotes: fans you won in a dance challenge fight beside you in a gang war. (The host's setting counts.)", 1);
    }

    void install()
    {
        trainer::addFrameCallback(frame);
        coopmods::registerSwitch( // [sa] the Play online page's toggle (the host's switch counts for everyone)
            coopmods::kEmotes, [](bool on, std::string &why) { return settings::set("coop.emotes", on ? 1 : 0) || (why = "the setting refused it", false); },
            [] { return true; });
        ps2control::addCommand("emotes", [](const std::string &args, ps2control::Reply reply) {
            char verb[16] = {}, a1[24] = {}, a2[24] = {};
            std::sscanf(args.c_str(), "%15s %23s %23s", verb, a1, a2);
            const std::string v = verb, a = a1;
            if (v == "force") // tests: on / off whatever the setting, auto: the setting again
            {
                g_force.store(a == "on" ? 1 : a == "off" ? 0 : -1);
                readSettings();
                return reply(sa_str::fmt<64>("ok force=%d on=%d host_decides=%d", g_force.load(), g_on.load() ? 1 : 0, coopmods::hostDecides() ? 1 : 0));
            }
            if (v == "do" || v == "crew") // emotes do NAME|N: as if picked from the list; emotes crew raise|line|hype|shake
            {
                int e = v == "do" ? std::atoi(a1) : 0;
                std::string w = a;
                for (char &c : w)
                    c = (char)std::tolower((unsigned char)c);
                if (v == "crew")
                    e = w == "raise" ? kRaise : w == "line" ? kCrewLine : w == "hype" ? kHype : w == "shake" || w == "handshake" ? kHandshake : 0;
                for (int i = 1; i < kEmoteCount && e <= 0; ++i)
                {
                    std::string n = def(i).name;
                    for (char &c : n)
                        c = (char)std::tolower((unsigned char)c);
                    if (!w.empty() && (n.compare(0, w.size(), w) == 0 || (w == "taunt" && i == kTaunt)))
                        e = i;
                }
                if (e <= 0 || (e >= kEmoteCount && !isCrew(e)))
                    return reply("error usage: emotes do dance|surrender|wave|flip|point|fake|cheer|1..7 | emotes crew raise|line|hype|shake");
                if (!g_on.load())
                    return reply("error the mod is off (coop.emotes, or emotes force on)");
                g_testDo.store(e);
                return reply(sa_str::fmt<64>("ok %s", isCrew(e) ? crewName(e) : def(e).name));
            }
            if (v == "talk")
            {
                g_testTalk.store(a == "off" ? 0 : 1);
                return reply("ok");
            }
            if (v == "key") // as if the emote key was pressed (join, challenge, tag in, clap)
            {
                g_testKey.store(1);
                return reply("ok");
            }
            if (v == "stick") // a dance move as if the stick were held (up|down|left|right|none|off: the real stick again)
            {
                g_testStick.store(a == "up" ? mUp : a == "down" ? mDown : a == "left" ? mLeft : a == "right" ? mRight : a == "none" ? mGroove : -1);
                return reply("ok");
            }
            if (v == "stop") // stop dancing / leave the crew emote (as sprinting would)
            {
                g_testStop.store(1);
                return reply("ok");
            }
            if (v == "copy") // dance challenges judged here: perfect|miss|off (tests: as if the moves were copied on the beat, or not)
            {
                g_testCopy.store(a == "perfect" ? 1 : a == "miss" ? 0 : -1);
                return reply("ok");
            }
            if (v == "guns") // the next war this game starts: with guns|fists|auto
            {
                g_testGuns.store(a == "on" || a == "guns" ? 1 : a == "off" || a == "fists" ? 0 : -1);
                return reply("ok");
            }
            if (v == "warend") // tests: end the wars this game owns
            {
                g_testWarEnd.store(1);
                return reply("ok");
            }
            if (v == "peds" || v == "near" || v.empty() || v == "status")
            {
                if (!trainer::postGuest([reply, v](uint32_t, uint32_t, int) { // the rules and the reacting peds are the game thread's
                        reply(v == "peds" ? pedsText() : v == "near" ? nearText() : statusText());
                        return trainer::GuestStep{};
                    }))
                    reply("error the game is not ready");
                return;
            }
            reply("error usage: emotes [status] | do NAME|N | crew raise|line|hype|shake | key | stick up|down|left|right|none|off | stop | talk on|off | "
                  "copy perfect|miss|off | guns on|off|auto | warend | force on|off|auto | peds | near");
        });
    }
}

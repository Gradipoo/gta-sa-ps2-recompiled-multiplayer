// [sa] Wingman: see sa_wingman.h (rules: sa_wingman_core.h; for players: docs/mods/wingman.md).
//
// Who decides what (the same rule as the rest of co-op): the wingman's game the invite, the person, the start and the timing of his
// calls; the star's game the timing of his answers and what a slap does to him; the person's owner listening or not, the rounds'
// scores, the backup and heckles that landed, the verdict, the fan and the friend; the wingman's own game what a slap does to him.
// Every other game plays what it is told on its versions of the two CJs and the person.
#include "game/sa_wingman.h"
#include "game/sa_wingman_core.h"

#include "game/sa_addr.h"
#include "game/sa_coopmods.h"
#include "game/sa_coopstory.h"
#include "game/sa_emotes.h"
#include "game/sa_guest.h"
#include "game/sa_lua_hud.h"
#include "game/sa_mods.h"
#include "game/sa_modscript.h"
#include "game/sa_modsettings_host.h"
#include "game/sa_net.h"
#include "game/sa_net_crowd.h"
#include "game/sa_networld.h"
#include "game/sa_overlays.h"
#include "game/sa_puppet.h"
#include "game/sa_script.h"
#include "game/sa_trainer.h"
#include "game/sa_trashtalk.h"

#include "platform/platform.h"
#include "runtime/ps2_control.h"
#include "util/clock.h"
#include "util/str.h"
#include "util/strfmt.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>

namespace gtasa::wingman
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        using script::Arg;

        constexpr const char *kModName = "wingman", *kHudName = "wingman";
        constexpr int kRepeats = 3, kConfigEveryMs = 2000, kConfigLostMs = 6000;

        // script commands (the game's own; the same ones the emotes mod and Trash Talk use)
        constexpr uint16_t kOpSetCoords = 0x00A1, kOpSetHeading = 0x0173, kOpSetHealth = 0x0223;
        constexpr uint16_t kOpRequestAnim = 0x04ED, kOpHasAnimLoaded = 0x04EE;
        constexpr uint16_t kOpGoStraight = 0x05D3, kOpPlayAnim = 0x0605, kOpClearTasks = 0x0687, kOpFollowFootsteps = 0x0850;
        constexpr uint16_t kOpSay = 0x0947, kOpPlayAnimSecondary = 0x0A1A;
        constexpr uint32_t kPedSize = 0x810u, kPedFlags = 0x4A4u, kPedInVehicle = 0x100u, kPedHealth = 0x580u, kPedType = 0x5D8u;
        // CPad::Pads[0] NewState words: the left stick and the buttons that end a combo (sprint, aim, attack, use)
        constexpr uint32_t kPadLeftX = 0x00u, kPadLeftY = 0x02u, kPadR1 = 0x0Cu, kPadCross = 0x20u, kPadCircle = 0x22u, kPadTriangle = 0x1Eu;
        const char *const kBlocks[] = {"ON_LOOKERS", "DANCING", "GANGS", "RIOT", "RAPPING"};
        constexpr int kBlockCount = 5;

        const Anim kListen = {"lkup_loop", "ON_LOOKERS", false}, kLaugh = {"Laugh_01", "RAPPING", false}, kClap = {"bd_clap", "DANCING", false};
        const Anim kShake = {"endchat_03", "ped", false}, kCheer = {"riot_angry", "RIOT", false}, kSlapAnim = {"FightA_1", "ped", false};
        const Anim kHit = {"HIT_front", "ped", false}, kFumble = {"EV_step", "ped", false}, kStance = {"IDLE_chat", "ped", false};
        const Anim kPoint = {"lkup_point", "ON_LOOKERS", false}, kHanging = {"endchat_03", "ped", false};

        int64_t msNow() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }
        std::string who(int id) { return sa_str::fmt<32>("Player %d", id + 1); }

        // ---- the switch and the settings (the mod folder's; the host's count) -------------------------------------------
        std::atomic<bool> g_on{false};
        std::atomic<int> g_force{-1}; // `wingman force`: 1 on, 0 off, -1 the setting
        std::atomic<int> g_testSlaps{-1}, g_testHeat{-1}, g_testDamage{-1}, g_testKill{-1}; // `wingman cfg`: over the mod's settings (-1: the setting)
        std::mutex g_setMu;
        Config g_localCfg;
        int g_key = platform::KEY_Y;

        void readModSettings()
        {
            bool on = false;
            Config c;
            int key = platform::KEY_Y;
            if (mods::ModDisc *md = mods::current())
                for (const auto &e : md->enabledMods())
                    if (sa_util::lowerAscii(e.name) == kModName)
                    {
                        (void)modsettings::host::of(e.name, e.dir);
                        auto val = [&](const char *k) { return modsettings::host::valueOf(e.name, k); };
                        auto yes = [&](const char *k, bool def) {
                            const std::string v = sa_util::lowerAscii(val(k));
                            return v.empty() ? def : (v == "1" || v == "on" || v == "true" || v == "yes");
                        };
                        on = yes("enabled", false);
                        c.slaps = yes("slaps", true);
                        c.heat = yes("heat", true);
                        if (const std::string d = val("slap_damage"); !d.empty())
                            c.damage = std::clamp(std::atoi(d.c_str()), 0, 30);
                        if (const std::string k = val("slap_kill"); !k.empty())
                            c.killPct = std::clamp(std::atoi(k.c_str()), 0, 100);
                        const std::string k = sa_util::lowerAscii(val("key"));
                        for (int i = 1; i < platform::KEY_MOUSE_LEFT && !k.empty(); ++i)
                            if (sa_util::lowerAscii(platform::keyName(i)) == k)
                            {
                                key = i;
                                break;
                            }
                        break;
                    }
            if (g_testSlaps.load() >= 0)
                c.slaps = g_testSlaps.load() == 1;
            if (g_testHeat.load() >= 0)
                c.heat = g_testHeat.load() == 1;
            if (g_testDamage.load() >= 0)
                c.damage = g_testDamage.load();
            if (g_testKill.load() >= 0)
                c.killPct = g_testKill.load();
            const int f = g_force.load();
            const bool mine = f >= 0 ? f == 1 : on;
            coopmods::setLocal(coopmods::kWingman, mine);
            coopmods::setKey(coopmods::kWingman, key);
            g_on.store(f >= 0 && !coopmods::hostDecides() ? f == 1 : coopmods::on(coopmods::kWingman, false)); // [sa] a joiner: the host's, whatever `force` says
            std::lock_guard<std::mutex> lock(g_setMu);
            g_localCfg = c, g_key = key;
        }
        bool installedHere()
        {
            if (mods::ModDisc *md = mods::current())
                for (const auto &e : md->enabledMods())
                    if (sa_util::lowerAscii(e.name) == kModName)
                        return true;
            return false;
        }
        bool flipEnabled(bool want, std::string &why)
        {
            if (mods::ModDisc *md = mods::current())
                for (const auto &e : md->enabledMods())
                    if (sa_util::lowerAscii(e.name) == kModName)
                    {
                        (void)modsettings::host::of(e.name, e.dir);
                        const bool ok = modsettings::host::setValue(e.name, "enabled", want ? "on" : "off", why);
                        if (ok)
                            readModSettings();
                        return ok;
                    }
            why = "install the wingman mod folder first (F5 > Mods)";
            return false;
        }

        // ---- what the network thread and the game thread share ------------------------------------------------------
        struct Shared
        {
            bool online = false, host = false;
            int myId = -1;
            NetPlayer players[kMaxPlayers];
            int64_t tickAt = 0;
            std::deque<std::pair<WingMsg, int64_t>> inbox; // heard (with when)
            std::deque<std::pair<Packet, int>> out;        // to send, times still to send
            std::deque<uint32_t> seen[kMaxPlayers];        // seqs lately (a repeat is dropped)
            uint32_t mySeq = 0, sent = 0, heard = 0;
            Config hostCfg;
            int64_t hostCfgAt = 0, configSentAt = 0;
        };
        std::mutex g_mu;
        Shared g_s;
        std::atomic<uint32_t> g_rxRaw{0}, g_rxDropped{0}; // diagnostics: every body the net thread handed over, and those dropped at the door
        uint32_t g_unsafeFrames = 0, g_inboxDropped = 0;    // game thread: frames the mod sat out, and heard messages cleared unread
        const char *g_unsafeWhy = "-";

        template <class T> Packet bytes(const T &v) { return Packet((const uint8_t *)&v, (const uint8_t *)&v + sizeof v); }
    }

    bool enabled() { return g_on.load(); }

    void netTick(bool online, bool host, int myId, const NetPlayer (&players)[8], std::vector<Packet> &out)
    {
        Config local;
        {
            std::lock_guard<std::mutex> lock(g_setMu);
            local = g_localCfg;
        }
        std::lock_guard<std::mutex> lock(g_mu);
        g_s.online = online && myId >= 0, g_s.host = host, g_s.myId = myId, g_s.tickAt = msNow();
        for (int p = 0; p < kMaxPlayers; ++p)
            if (g_s.players[p].active && !players[p].active) // [sa fork] left: whoever takes this seat counts from the start
                g_s.seen[p].clear();
        std::copy(players, players + kMaxPlayers, g_s.players);
        if (!g_s.online || !g_on.load())
        {
            g_s.out.clear();
            if (!g_s.online)
                g_s.hostCfgAt = 0;
            return;
        }
        const int64_t now = msNow();
        if (host && now - g_s.configSentAt >= kConfigEveryMs) // the host's settings count for everyone
        {
            g_s.configSentAt = now;
            ConfigMsg c{};
            c.sub = kSubConfig, c.slaps = local.slaps, c.heat = local.heat, c.damage = (uint8_t)local.damage, c.seq = ++g_s.mySeq;
            c.killPct = (uint8_t)local.killPct;
            g_s.out.push_back({bytes(c), 1});
        }
        for (auto &p : g_s.out)
            out.push_back(p.first), --p.second;
        while (!g_s.out.empty() && g_s.out.front().second <= 0)
            g_s.out.pop_front();
    }

    void netReceived(int from, const uint8_t *body, size_t n)
    {
        g_rxRaw.fetch_add(1);
        if (!g_on.load() || n < 8 || from < 0 || from >= kMaxPlayers)
        {
            g_rxDropped.fetch_add(1);
            return;
        }
        std::lock_guard<std::mutex> lock(g_mu);
        if (from == g_s.myId)
            return;
        uint32_t seq;
        std::memcpy(&seq, body + 4, 4);
        auto &seen = g_s.seen[from];
        if (std::find(seen.begin(), seen.end(), seq) != seen.end())
            return;
        if (body[0] == kSubConfig && n == sizeof(ConfigMsg))
        {
            seen.push_back(seq);
            ConfigMsg c;
            std::memcpy(&c, body, sizeof c);
            if (!g_s.host && from == 0)
            {
                g_s.hostCfg.slaps = c.slaps != 0, g_s.hostCfg.heat = c.heat != 0;
                g_s.hostCfg.damage = std::min<int>(c.damage, 30), g_s.hostCfg.killPct = std::min<int>(c.killPct, 100);
                g_s.hostCfgAt = msNow();
            }
        }
        else if (body[0] == kSubWing && n == sizeof(WingMsg) && g_s.inbox.size() < 128)
        {
            seen.push_back(seq);
            WingMsg m;
            std::memcpy(&m, body, sizeof m);
            g_s.inbox.push_back({m, msNow()});
            ++g_s.heard;
        }
        while (seen.size() > 128)
            seen.pop_front();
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
        constexpr size_t kJobsPerFrame = 10, kMaxJobs = 200;

        bool live(uint32_t h) { return h && script::liveHandle(::gtasa::addr::kPedPoolPtr, h); }
        void queueJob(uint16_t op, std::vector<Arg> args, uint32_t ped, int delayMs = 0, std::function<void(const script::Result &)> done = nullptr)
        {
            if (g_jobs.size() < kMaxJobs)
                g_jobs.push_back({op, std::move(args), ped, std::move(done), delayMs ? msNow() + delayMs : 0});
        }
        void runJobs()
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
                if (j.ped && !live(j.ped))
                    continue;
                ++ran;
                auto done = j.done;
                if (!script::call(j.op, std::move(j.args), [done](const script::Result &r) {
                        if (done)
                            done(r);
                    }))
                    break;
            }
        }
        void forgetJobsOf(uint32_t ped)
        {
            for (auto it = g_jobs.begin(); it != g_jobs.end();)
                it = it->ped == ped && it->notBefore > 0 ? g_jobs.erase(it) : it + 1;
        }

        // ---- peds ------------------------------------------------------------------------------------------------------
        struct Pool
        {
            const uint8_t *ram = nullptr;
            uint32_t objs = 0, flags = 0, n = 0;
            bool ok() const { return ram && sa_guest::inRam(objs, 4) && sa_guest::inRam(flags, 1) && n <= 0x1000u; }
        };
        Pool pool()
        {
            Pool p;
            p.ram = trainer::guestRam();
            const uint32_t at = sa_guest::rd32(::gtasa::addr::kPedPoolPtr);
            p.objs = sa_guest::rd32(at), p.flags = sa_guest::rd32(at + 4), p.n = sa_guest::rd32(at + 8);
            return p;
        }
        uint32_t entityOf(uint32_t h)
        {
            const Pool p = pool();
            const uint32_t slot = h >> 8;
            if (!h || !p.ok() || slot >= p.n || p.ram[p.flags + slot] != (h & 0xFFu))
                return 0;
            return p.objs + slot * kPedSize;
        }
        uint32_t handleOf(uint32_t ent)
        {
            const Pool p = pool();
            if (!p.ok() || ent < p.objs || (ent - p.objs) % kPedSize)
                return 0;
            const uint32_t slot = (ent - p.objs) / kPedSize;
            return slot < p.n && !(p.ram[p.flags + slot] & 0x80u) ? (slot << 8 | p.ram[p.flags + slot]) : 0u;
        }
        bool posOf(uint32_t ent, float (&p)[3])
        {
            if (!sa_guest::inRam(ent, kPedSize))
                return false;
            const uint32_t m = sa_guest::rd32(ent + 0x14u), at = sa_guest::inRam(m, 0x40) ? m + 0x30u : ent + 4u;
            for (int k = 0; k < 3; ++k)
                p[k] = sa_guest::rdf(at + 4u * (uint32_t)k);
            return true;
        }
        float facingRad(uint32_t ent)
        {
            const uint32_t m = sa_guest::rd32(ent + 0x14u);
            return sa_guest::inRam(m, 0x40) ? std::atan2(sa_guest::rdf(m + 0x14u), sa_guest::rdf(m + 0x10u)) : 0.0f;
        }
        float hpOf(uint32_t ent) { return sa_guest::inRam(ent, kPedSize) ? sa_guest::rdf(ent + kPedHealth) : 0.0f; }
        bool inCar(uint32_t ent) { return sa_guest::inRam(ent, kPedSize) && (sa_guest::rd32(ent + kPedFlags) & kPedInVehicle); }
        uint32_t cjEntity() { return sa_guest::rd32(::gtasa::addr::kPlayersPed); }
        Kind kindOfPed(uint32_t ent) { return kindOf((int)sa_guest::rd32(ent + kPedType), sa_guest::rd16s(ent + 0x22u)); }
        int gangOf(uint32_t ent) { return (int)sa_guest::rd32(ent + kPedType); }
        int16_t pad(uint32_t off)
        {
            const uint8_t *ram = trainer::guestRam();
            int16_t v = 0;
            if (ram)
                std::memcpy(&v, ram + ::gtasa::addr::kPad0 + off, 2);
            return v;
        }
        bool missionOn() { return (sa_guest::onMission() && !net::missionsHeld()) || coopstory::followsMission(); } // [sa fork] as in sa_emotes.cpp
        float d2(float ax, float ay, float bx, float by) { return (ax - bx) * (ax - bx) + (ay - by) * (ay - by); }

        struct Snapshot
        {
            bool online = false, host = false;
            int myId = -1;
            NetPlayer players[kMaxPlayers];
        };
        Snapshot g_snap; // this frame's
        bool here(int id) { return id == g_snap.myId || (g_snap.online && id >= 0 && id < kMaxPlayers && g_snap.players[id].active); }
        // a player's ped on this game: this game's CJ or their puppet (script handle)
        uint32_t playerPed(int id)
        {
            if (id < 0 || id >= kMaxPlayers)
                return 0;
            if (id == g_snap.myId)
                return handleOf(cjEntity());
            return g_snap.online && g_snap.players[id].active && g_snap.players[id].puppet >= 0 ? puppet::scriptHandle(g_snap.players[id].puppet) : 0u;
        }
        bool playerAt(int id, float (&p)[3])
        {
            if (const uint32_t e = entityOf(playerPed(id)); e && posOf(e, p))
                return true;
            if (g_snap.online && id >= 0 && id < kMaxPlayers && g_snap.players[id].active)
            {
                p[0] = g_snap.players[id].x, p[1] = g_snap.players[id].y, p[2] = g_snap.players[id].z;
                return true;
            }
            return false;
        }
        // the person by owner and id: this game's own (the handle's low 16 bits are its id), or this game's copy of another's
        uint32_t ownById(uint16_t id)
        {
            const Pool p = pool();
            if (!p.ok())
                return 0;
            for (uint32_t slot = 0; slot < p.n; ++slot)
                if (!(p.ram[p.flags + slot] & 0x80u) && (uint16_t)(slot << 8 | p.ram[p.flags + slot]) == id)
                    return slot << 8 | p.ram[p.flags + slot];
            return 0;
        }
        uint32_t personPed(int owner, uint16_t id) { return owner == g_snap.myId ? ownById(id) : networld::copyHandle(owner, id); }

        // ---- animation blocks: asked for when an animation needs one, let go when unused ---------------------------------
        struct Block
        {
            bool asked = false, loaded = false;
            int64_t lastNeed = 0, checkAt = 0;
        };
        Block g_blocks[kBlockCount];
        int blockSlot(const char *name)
        {
            for (int i = 0; i < kBlockCount; ++i)
                if (!std::strcmp(name, kBlocks[i]))
                    return i;
            return -1;
        }
        bool blockLoaded(const char *name)
        {
            if (!std::strcmp(name, "ped"))
                return true;
            const int i = blockSlot(name);
            if (i < 0)
                return false;
            Block &b = g_blocks[i];
            const int64_t now = msNow();
            b.lastNeed = now;
            if (!b.asked)
                b.asked = true, queueJob(kOpRequestAnim, {Arg::text(kBlocks[i])}, 0);
            if (!b.loaded && now >= b.checkAt)
            {
                b.checkAt = now + 300;
                queueJob(kOpHasAnimLoaded, {Arg::text(kBlocks[i])}, 0, 0, [i](const script::Result &r) { g_blocks[i].loaded = g_blocks[i].asked && r.ok && r.cond == 1; });
            }
            return b.loaded;
        }
        // Every block here is one Emotes and CJ Trash Talk use too, and the three ask through the same script: a REMOVE from one
        // drops the block under the others (and their peds' animations). Wingman asks once and never removes; they are small.
        void freeBlocks(bool) {}
        void preload()
        {
            for (const char *b : kBlocks)
                (void)blockLoaded(b);
        }

        uint32_t g_anims = 0, g_lines = 0;
        // an animation of the game's on a ped (its block not loaded yet: a stand-in from the always-loaded "ped" block)
        void anim(uint32_t ped, const Anim &a, bool loop, int ms, int delayMs = 0)
        {
            if (!ped)
                return;
            ++g_anims;
            if (a.partial)
            {
                if (blockLoaded(a.block))
                    queueJob(kOpPlayAnimSecondary, {Arg::integer((int32_t)ped), Arg::text(a.name), Arg::text(a.block), Arg::real(4.0f), Arg::integer(0), Arg::integer(0),
                                                    Arg::integer(0), Arg::integer(0), Arg::integer(ms)},
                             ped, delayMs);
                return;
            }
            Anim use = blockLoaded(a.block) ? a : Anim{loop ? "IDLE_chat" : "endchat_03", "ped", false};
            queueJob(kOpPlayAnim, {Arg::integer((int32_t)ped), Arg::text(use.name), Arg::text(!std::strcmp(use.block, "ped") ? "PED" : use.block), Arg::real(4.0f),
                                   Arg::integer(loop ? 1 : 0), Arg::integer(0), Arg::integer(0), Arg::integer(0), Arg::integer(ms)},
                     ped, delayMs);
        }
        void line(uint32_t ped, int context, int delayMs = 0)
        {
            if (!ped || context < 0)
                return;
            ++g_lines;
            queueJob(kOpSay, {Arg::integer((int32_t)ped), Arg::integer(context), Arg::out()}, ped, delayMs);
        }
        void face(uint32_t ped, float tx, float ty, int delayMs = 0)
        {
            float p[3];
            if (!ped || !posOf(entityOf(ped), p))
                return;
            queueJob(kOpSetHeading, {Arg::integer((int32_t)ped), Arg::real(headingTo(p[0], p[1], tx, ty))}, ped, delayMs);
        }
        void stopTasks(uint32_t ped, int delayMs = 0)
        {
            if (ped)
                queueJob(kOpClearTasks, {Arg::integer((int32_t)ped)}, ped, delayMs);
        }

        // ---- the HUD (top left) for the two CJs -----------------------------------------------------------------------
        void hud(const std::string &t, int ms) { luahud::scriptHudModel().say(kHudName, luahud::Message::Help, t, (uint64_t)sa_clock::nowMs(), (uint64_t)ms); }
        void hudClear() { luahud::scriptHudModel().clearMessages(kHudName); }

        // ---- sending ---------------------------------------------------------------------------------------------------
        void onMsg(const WingMsg &m, int64_t at, bool mine);
        void send(WingMsg m)
        {
            m.sub = kSubWing;
            if (g_snap.online)
            {
                std::lock_guard<std::mutex> lock(g_mu);
                m.seq = ++g_s.mySeq;
                if (g_s.out.size() < 64)
                    g_s.out.push_back({bytes(m), kRepeats}), ++g_s.sent;
            }
            onMsg(m, msNow(), true); // this game plays it too
        }

        // ---- the combos ------------------------------------------------------------------------------------------------
        enum Phase { pInvited = 1, pJoined = 2, pAsked = 3, pRunning = 4, pVerdict = 5, pOver = 6 };
        struct Combo
        {
            uint32_t id = 0;
            int wingman = -1, star = -1, owner = -1;
            uint16_t ped = 0;
            uint32_t seed = 0;
            Phase phase = pInvited;
            int64_t since = 0, beat0 = 0, verdictAt = 0;
            Tally tally;
            Taste taste;
            Kind kind = kCivMale;
            int gang = -1;
            Ending end = eNone;
            int total = 0;
            uint16_t friendPed = 0;
            // this game's playing of it
            int shownBeat = -1;
            bool personHeld = false, placed = false;
            float place[3] = {0, 0, 0};
            // this game's judging (the wingman's calls / the star's answers)
            bool judged[kRounds] = {};
            int64_t pressAt[kRounds] = {};
            int pressSlackMs[kRounds] = {}; // how long the frame before the press was: the stick moved somewhere in it
            uint8_t pressDir[kRounds] = {};
            // the owner's
            bool roundSent[kRounds] = {}, resultSent = false, bonusChecked = false;
            // the slap on this game's CJ, and what came after
            bool slapped = false, heatDone = false, heatQueued = false, koWing = false, koStar = false, hitStar = false, hitWing = false;
        };
        std::map<uint32_t, Combo> g_combos;
        uint32_t g_comboCount = 0, g_invites = 0, g_started = 0, g_results = 0, g_slaps = 0, g_kos = 0, g_heatAsks = 0, g_helps = 0;
        int g_lastTotal = -1, g_lastEnding = 0;
        uint32_t g_inviteFor = 0; // the invite this game's CJ can answer
        int64_t g_inviteUntil = 0;
        std::atomic<int> g_testPress{-1}; // `wingman press`: 1 perfect, 0 bad (nothing pressed), -1 the stick
        std::atomic<int> g_testInvite{-1}, g_testJoin{0}, g_testLeave{0}, g_testHealth{-1};
        const char *g_lastWhy = "-";
        Config g_cfg; // the settings every game plays by: the host's

        // the owner's memory of its people: busy with a pair, or slapped someone lately (listens to nobody for 2 minutes)
        std::map<uint16_t, int64_t> g_noListen;
        // fans won by a combo, as every game knows them: (owner, id) -> the star and until when
        struct Fan
        {
            int owner, star;
            uint16_t id;
            int64_t until, nextAt;
            bool following = false;
        };
        std::vector<Fan> g_fans;
        int fansOf(int star)
        {
            int n = 0;
            for (const Fan &f : g_fans)
                n += f.star == star;
            return n + emotes::fanCount(star);
        }
        bool isFan(int owner, uint16_t id)
        {
            for (const Fan &f : g_fans)
                if (f.owner == owner && f.id == id)
                    return true;
            return false;
        }

        Combo *mine()
        {
            for (auto &c : g_combos)
                if (c.second.phase < pOver && (c.second.wingman == g_snap.myId || c.second.star == g_snap.myId))
                    return &c.second;
            return nullptr;
        }
        bool personTaken(int owner, uint16_t id, uint32_t except)
        {
            for (const auto &c : g_combos)
                if (c.first != except && c.second.phase >= pAsked && c.second.phase < pOver && c.second.owner == owner && c.second.ped == id)
                    return true;
            return false;
        }
        WingMsg msgOf(const Combo &c, WingKind kind)
        {
            WingMsg m{};
            m.sub = kSubWing, m.kind = kind, m.wingman = (uint8_t)c.wingman, m.star = (uint8_t)c.star, m.combo = c.id;
            m.ped = c.ped, m.owner = (uint8_t)(c.owner < 0 ? 255 : c.owner), m.seed = c.seed;
            return m;
        }
        void tasteFor(Combo &c)
        {
            if (const uint32_t e = entityOf(personPed(c.owner, c.ped)))
                c.kind = kindOfPed(e), c.gang = c.kind == kGang ? gangOf(e) : -1;
            c.taste = tasteOf(c.owner, c.ped, c.kind, c.gang);
        }

        // the person goes back to what they did (this game's version)
        void letPersonGo(Combo &c, int delayMs = 0)
        {
            if (!c.personHeld)
                return;
            c.personHeld = false;
            if (const uint32_t h = personPed(c.owner, c.ped))
            {
                if (!delayMs)
                    forgetJobsOf(h); // later: what the verdict queued plays first
                stopTasks(h, delayMs);
            }
        }
        // this game's CJ out of the combo's stance
        void freeMe(int delayMs = 0)
        {
            if (const uint32_t h = handleOf(cjEntity()))
                forgetJobsOf(h), stopTasks(h, delayMs);
        }
        void over(Combo &c, int personDelayMs = 0)
        {
            const bool wasMine = c.wingman == g_snap.myId || c.star == g_snap.myId;
            if (wasMine && c.phase >= pRunning && c.phase < pOver)
                freeMe();
            if (!isFan(c.owner, c.ped))
                letPersonGo(c, personDelayMs);
            c.phase = pOver, c.since = msNow();
            if (wasMine)
                hudClear();
        }
        // end what this game's CJ is in, with no verdict (a mission, a cutscene, the mod going off)
        void endMine(EndWhy why)
        {
            if (Combo *c = mine(); c && c->phase <= pRunning)
            {
                WingMsg m = msgOf(*c, wEnd);
                m.value = (int8_t)why;
                send(m);
            }
        }

        // ---- people who follow this game's CJ (the key at somebody on the street) ---------------------------------------
        // They are in the player's own group, as anybody recruited the game's way: they keep up, get into the car and fight along, and the
        // shared streets show them to everybody. Somebody of another player's streets becomes this game's first (net::crowd::recruit).
        struct Follower
        {
            uint32_t ped;
            int64_t since, checkAt;
            bool in = false, copy = false; // in the group for sure; taken from another player's streets
            bool told = false;             // this player has read that they follow
        };
        std::vector<Follower> g_followers;
        uint32_t g_recruits = 0;
        bool walksAlong(uint32_t h)
        {
            return h && std::any_of(g_followers.begin(), g_followers.end(), [h](const Follower &f) { return f.ped == h; });
        }
        void followerHeard(uint32_t h, bool in)
        {
            const auto it = std::find_if(g_followers.begin(), g_followers.end(), [h](const Follower &f) { return f.ped == h; });
            if (it == g_followers.end())
                return;
            if (in)
            {
                if (!it->in)
                    it->in = true, ++g_recruits;
                return;
            }
            trainer::showToast(it->in ? "Somebody stopped following you." : "They can't come along.", 2.5f);
            g_followers.erase(it);
        }
        // every frame: who died or left the group is no follower any more
        void followersFrame(int64_t now)
        {
            constexpr int kSureMs = 4000, kCheckEveryMs = 2000;
            constexpr int kOwnerSaysNoMs = 1500, kGiveUpMs = 10000; // a no comes this soon as a rule; later than that none counts (sa_net_crowd.cpp)
            for (auto it = g_followers.begin(); it != g_followers.end();)
            {
                const uint32_t e = entityOf(it->ped);
                if (!e || hpOf(e) <= 0.0f || (!it->in && now - it->since > kSureMs))
                {
                    if (!e && it->copy && now - it->since < kGiveUpMs) // their owner's game said no: that player was first
                        trainer::showToast("They're already with someone else.", 2.5f);
                    else if (e && !it->in && hpOf(e) > 0.0f)
                        trainer::showToast("They can't come along.", 2.5f);
                    it = g_followers.erase(it);
                    continue;
                }
                if (it->in && !it->told && (!it->copy || now - it->since >= kOwnerSaysNoMs))
                    it->told = true, trainer::showToast(sa_str::fmt<96>("They follow you now. Face them and press %s to send them off.", platform::keyName(g_key)), 3.5f);
                if (it->in && now >= it->checkAt)
                {
                    it->checkAt = now + kCheckEveryMs;
                    net::crowd::isRecruit((int32_t)it->ped, [h = it->ped](bool in) { followerHeard(h, in); });
                }
                ++it;
            }
        }
        void sendFollowersOff()
        {
            for (const Follower &f : g_followers)
                net::crowd::sendOff((int32_t)f.ped);
            g_followers.clear();
        }

        // ---- the person's owner: listening -----------------------------------------------------------------------------
        void answerAsk(Combo &c)
        {
            const uint32_t h = ownById(c.ped), e = entityOf(h);
            WingMsg a = msgOf(c, wAnswer);
            const int64_t now = msNow();
            if (personTaken(c.owner, c.ped, c.id))
                a.value = 2;
            else if (!e || hpOf(e) <= 0.0f || inCar(e) || isFan(c.owner, c.ped) || walksAlong(h) || (g_noListen.count(c.ped) && g_noListen[c.ped] > now))
                a.value = 0;
            else
            {
                const Kind k = kindOfPed(e);
                a.value = listens(k) ? 1 : 0;
                a.dir = k == kCop ? 1 : 0;
                if (k == kCop) // the existing cop warning (the emotes mod, when it runs): a second try within 30 s is a chase
                {
                    float p[3], q[3];
                    if (playerAt(c.wingman, p) && posOf(e, q))
                        emotes::provoke(c.wingman, p[0], p[1], p[2], std::atan2(q[1] - p[1], q[0] - p[0]));
                }
            }
            send(a);
        }

        // ---- the wingman's game: the person to impress ------------------------------------------------------------------
        // the nearest on-foot person in a 60° cone in front of the star within kRangeTarget, else the nearest within it of the pair;
        // not the players, people in cars, the dead, fans, people with a pair already, cops are fine (they wave you off)
        bool pickPerson(const Combo &c, int &owner, uint16_t &id)
        {
            float sp[3], wp[3];
            const uint32_t se = entityOf(playerPed(c.star));
            if (!se || !posOf(se, sp) || !playerAt(c.wingman, wp))
                return false;
            const float head = facingRad(se);
            const Pool p = pool();
            if (!p.ok())
                return false;
            const uint32_t cj = cjEntity(), p2 = sa_guest::rd32(::gtasa::addr::kPlayersPed + 0x1BCu);
            float bestFront = kRangeTarget * kRangeTarget, bestAny = bestFront;
            uint32_t front = 0, any = 0;
            for (uint32_t slot = 0; slot < p.n; ++slot)
            {
                if (p.ram[p.flags + slot] & 0x80u)
                    continue;
                const uint32_t ent = p.objs + slot * kPedSize;
                float q[3];
                if (ent == cj || ent == p2 || puppet::isPlayerEntity(ent) || inCar(ent) || hpOf(ent) <= 0.0f || !posOf(ent, q) || kindOfPed(ent) == kOther)
                    continue;
                int o = g_snap.myId;
                uint16_t pid = (uint16_t)(slot << 8 | p.ram[p.flags + slot]);
                if (networld::isCopy(ent) && !networld::copyKey(slot << 8 | p.ram[p.flags + slot], o, pid))
                    continue;
                if (isFan(o, pid) || personTaken(o, pid, 0) || walksAlong(handleOf(ent)))
                    continue;
                const float ds = d2(q[0], q[1], sp[0], sp[1]);
                const float dx = q[0] - sp[0], dy = q[1] - sp[1], dd = std::sqrt(std::max(ds, 1e-4f));
                const bool inFront = (dx * std::cos(head) + dy * std::sin(head)) / dd >= std::cos(30.0f * 0.0174533f);
                if (inFront && ds < bestFront)
                    bestFront = ds, front = ent;
                const float dpair = std::min(ds, d2(q[0], q[1], wp[0], wp[1]));
                if (dpair < bestAny)
                    bestAny = dpair, any = ent;
            }
            const uint32_t ent = front ? front : any;
            if (!ent)
                return false;
            const uint32_t h = handleOf(ent);
            owner = g_snap.myId, id = (uint16_t)h;
            if (networld::isCopy(ent))
                return networld::copyKey(h, owner, id);
            return true;
        }

        // ---- playing the combo on this game ----------------------------------------------------------------------------
        void holdPerson(Combo &c)
        {
            const uint32_t h = personPed(c.owner, c.ped);
            float sp[3];
            if (!h || !playerAt(c.star, sp))
                return;
            c.personHeld = true;
            forgetJobsOf(h);
            if (c.owner == g_snap.myId)
                stopTasks(h);
            face(h, sp[0], sp[1], 100);
            anim(h, kListen, true, 60000, 150);
        }
        // the two CJs to their places: each game moves its own CJ (the others' copies follow their players)
        void placeMe(Combo &c)
        {
            const uint32_t ph = personPed(c.owner, c.ped), pe = entityOf(ph), cj = cjEntity(), me = handleOf(cj);
            float pp[3], sp[3], wp[3], mp[3];
            if (!pe || !posOf(pe, pp) || !playerAt(c.star, sp) || !playerAt(c.wingman, wp) || !me || !posOf(cj, mp))
                return;
            Place star, wing;
            places(pp[0], pp[1], sp[0], sp[1], wp[0], wp[1], star, wing);
            const Place &p = c.star == g_snap.myId ? star : wing;
            c.place[0] = p.x, c.place[1] = p.y, c.place[2] = mp[2];
            c.placed = true;
            forgetJobsOf(me);
            queueJob(kOpSetCoords, {Arg::integer((int32_t)me), Arg::real(p.x), Arg::real(p.y), Arg::real(mp[2] - 1.0f)}, me);
            queueJob(kOpSetHeading, {Arg::integer((int32_t)me), Arg::real(p.heading)}, me);
            anim(me, kStance, true, 60000, 100);
        }

        // a call or an answer on the CJ's ped here (and the stance again after it)
        void playMove(uint32_t ped, bool isCall, int dir, bool hit, bool myCj)
        {
            if (!ped)
                return;
            const CallDef &d = callDef(dir);
            forgetJobsOf(ped);
            if (dir == dNone)
            {
                if (isCall)
                    anim(ped, kFumble, false, 900); // a missed call: he fumbles
            }
            else
            {
                const Anim &a = isCall ? d.callAnim : d.answerAnim;
                if (a.partial)
                    anim(ped, kStance, true, 2 * kBeatMs), anim(ped, a, false, 2 * kBeatMs, 50);
                else
                    anim(ped, a, false, 2 * kBeatMs);
                line(ped, isCall ? d.callLine : d.answerLine, 100);
            }
            (void)hit;
            if (myCj)
                anim(ped, kStance, true, 60000, 2 * kBeatMs);
        }

        void roundReaction(Combo &c, int r, int score)
        {
            const uint32_t h = personPed(c.owner, c.ped);
            if (!h)
                return;
            const RoundReact rr = roundReact(score);
            forgetJobsOf(h);
            if (rr == rrLove)
                anim(h, (c.id + r) % 2 ? kLaugh : kClap, false, 1400), line(h, say::kAgreeGood, 100);
            else if (rr == rrMeh)
                anim(h, kShake, false, 1400), line(h, say::kDismiss, 100);
            anim(h, kListen, true, 60000, rr == rrWatch ? 0 : 1400);
        }

        void showStatusHud(const Combo &c, int64_t now)
        {
            if (c.wingman != g_snap.myId && c.star != g_snap.myId)
                return;
            const int b = (int)((now - c.beat0) / kBeatMs);
            if (b == c.shownBeat || b < -1 || b >= comboBeats())
                return;
            const_cast<Combo &>(c).shownBeat = b;
            const int r = std::max(0, b) / kBeatsPerRound, k = std::max(0, b) % kBeatsPerRound;
            const bool wing = c.wingman == g_snap.myId;
            std::string t = sa_str::fmt<64>("Wingman  round %d/3  ", r + 1);
            const int called = c.tally.callHeard[r] ? c.tally.call[r].dir : (int)dNone;
            if (b < 0)
                t += wing ? "get ready: call a hype move on the next beat (stick)" : "get ready: answer his call";
            else if (k == bCall)
                t += wing ? "CALL NOW: ^ Big up  < Clap  > Shout-out  v Present" : "watch his call...";
            else if (k == bShow)
                t += called ? sa_str::fmt<64>("call: %s %s", arrow(called), callDef(called).call) : std::string("no call");
            else if (k == bAnswer)
                t += wing ? sa_str::fmt<64>("he answers %s...", arrow(called)) : (called ? sa_str::fmt<64>("ANSWER NOW: %s %s", arrow(called), callDef(called).answer) : std::string("no call to answer"));
            else
                t += c.tally.scored[r] ? sa_str::fmt<32>("round: %+d", c.tally.score[r]) : std::string("they react...");
            hud(t, kBeatMs + 200);
        }

        // ---- the verdict ------------------------------------------------------------------------------------------------
        void addFan(int owner, uint16_t id, int star, int64_t now)
        {
            for (const Fan &f : g_fans)
                if (f.owner == owner && f.id == id)
                    return;
            g_fans.push_back({owner, star, id, now + kFanMs, now + 2200, false});
        }
        uint16_t pickFriend(const Combo &c)
        {
            const uint32_t pe = entityOf(ownById(c.ped));
            float pp[3];
            if (!pe || !posOf(pe, pp))
                return 0;
            const Pool p = pool();
            if (!p.ok())
                return 0;
            const uint32_t cj = cjEntity();
            float best = kRangeFriend * kRangeFriend;
            uint16_t out = 0;
            for (uint32_t slot = 0; slot < p.n; ++slot)
            {
                if (p.ram[p.flags + slot] & 0x80u)
                    continue;
                const uint32_t ent = p.objs + slot * kPedSize;
                const uint16_t id = (uint16_t)(slot << 8 | p.ram[p.flags + slot]);
                float q[3];
                if (ent == pe || ent == cj || puppet::isPlayerEntity(ent) || networld::isCopy(ent) || inCar(ent) || hpOf(ent) <= 0.0f || !posOf(ent, q))
                    continue;
                if (kindOfPed(ent) != c.kind || isFan(c.owner, id) || personTaken(c.owner, id, 0))
                    continue;
                const float dd = d2(q[0], q[1], pp[0], pp[1]);
                if (dd < best)
                    best = dd, out = id;
            }
            return out;
        }
        void playVerdict(Combo &c, int64_t now)
        {
            const uint32_t h = personPed(c.owner, c.ped);
            const bool own = c.owner == g_snap.myId, party = c.wingman == g_snap.myId || c.star == g_snap.myId;
            float sp[3] = {0, 0, 0};
            playerAt(c.star, sp);
            if (h)
                forgetJobsOf(h);
            switch (c.end)
            {
            case eFriend:
            case eFollow:
                if (h)
                {
                    anim(h, kCheer, false, 2000), line(h, say::kGangbangYes, 300);
                    addFan(c.owner, c.ped, c.star, now);
                    c.personHeld = false; // the fan's now
                }
                if (c.end == eFriend && c.friendPed)
                {
                    if (const uint32_t fh = personPed(c.owner, c.friendPed))
                    {
                        forgetJobsOf(fh);
                        face(fh, sp[0], sp[1]);
                        anim(fh, kCheer, false, 2000, 400), line(fh, say::kGangbangYes, 600);
                    }
                    addFan(c.owner, c.friendPed, c.star, now);
                }
                if (c.star == g_snap.myId)
                    trainer::showToast(c.end == eFriend ? "Perfect! They're your fan, and they brought a friend." : "They're your fan now: they follow you for a minute.", 4.0f);
                else if (c.wingman == g_snap.myId)
                    trainer::showToast(sa_str::fmt<64>("Nice! They're %s's fan now.", who(c.star).c_str()), 4.0f);
                break;
            case eFull:
                if (h)
                    anim(h, kCheer, false, 2000), line(h, say::kGangbangYes, 300);
                if (c.star == g_snap.myId)
                    trainer::showToast("They loved it, but your crew is full (3 fans).", 4.0f);
                letPersonGo(c, 2500);
                break;
            case eShrug:
                if (h)
                    anim(h, kShake, false, 1600), line(h, say::kAnsNo, 100);
                if (party)
                    trainer::showToast("They shrug and walk on.", 3.0f);
                letPersonGo(c, 2000);
                break;
            case eSlap:
                // the person walks up to the star, slaps him, turns and slaps the wingman (the owner moves the real one; copies follow)
                if (h && own)
                {
                    float pp[3];
                    if (posOf(entityOf(h), pp))
                    {
                        const float dx = pp[0] - sp[0], dy = pp[1] - sp[1], d = std::max(0.1f, std::sqrt(dx * dx + dy * dy));
                        queueJob(kOpGoStraight, {Arg::integer((int32_t)h), Arg::real(sp[0] + dx / d * 0.8f), Arg::real(sp[1] + dy / d * 0.8f), Arg::real(pp[2]), Arg::integer(4),
                                                 Arg::integer(1500)},
                                 h);
                    }
                }
                if (h)
                {
                    float wp[3] = {0, 0, 0};
                    playerAt(c.wingman, wp);
                    face(h, sp[0], sp[1], 900);
                    anim(h, kSlapAnim, false, 400, 1000);
                    line(h, c.kind == kCivFemale ? say::kInsultFemale : say::kInsultMale, 1000);
                    face(h, wp[0], wp[1], 1000 + kSlapGapMs - 100);
                    anim(h, kSlapAnim, false, 400, 1000 + kSlapGapMs);
                    if (c.kind == kGang)
                        anim(h, kCheer, false, 1500, 1600 + kSlapGapMs);
                }
                if (own)
                    g_noListen[c.ped] = now + kListenRefuseMs; // a person who slapped a pair listens to nobody for 2 minutes
                if (party)
                    trainer::showToast("Bad combo! Slapped!", 3.0f);
                // the people near point and laugh (this game's own, a glance at the two)
                letPersonGo(c, 4000);
                break;
            default:
                letPersonGo(c);
                break;
            }
        }

        // what a slap does to this game's CJ (his own game decides, as for any damage in co-op)
        void slapMe(Combo &c)
        {
            const uint32_t cj = cjEntity(), h = handleOf(cj);
            if (!h || c.slapped)
                return;
            c.slapped = true;
            ++g_slaps;
            forgetJobsOf(h);
            anim(h, kHit, false, 700);
            line(h, say::kPainPanic, 50);
            const SlapResult r = slap(hpOf(cj), g_cfg.damage, g_cfg.killPct, c.seed, g_snap.myId);
            queueJob(kOpSetHealth, {Arg::integer((int32_t)h), Arg::integer((int32_t)std::lround(std::max(0.0f, r.health)))}, h);
            if (r.knockout)
            {
                ++g_kos;
                WingMsg m = msgOf(c, wKo);
                m.value = (int8_t)g_snap.myId;
                send(m);
            }
            hud(r.knockout ? "Slapped! Knocked out cold." : sa_str::fmt<64>("Slapped! -%d health", (int)std::lround(std::min(hpOf(cj), (float)g_cfg.damage))), 2500);
        }

        // ---- the messages ----------------------------------------------------------------------------------------------
        void onMsg(const WingMsg &m, int64_t at, bool fromMe)
        {
            if (m.wingman >= kMaxPlayers || m.star >= kMaxPlayers || m.wingman == m.star)
                return;
            const int me = g_snap.myId;
            const int64_t now = msNow();
            auto it = g_combos.find(m.combo);
            if (it == g_combos.end())
            {
                if (m.kind != wInvite && m.kind != wAsk && m.kind != wStart)
                    return; // the rest only mean something for a combo this game follows
                Combo c;
                c.id = m.combo, c.wingman = m.wingman, c.star = m.star, c.since = now;
                it = g_combos.emplace(m.combo, c).first;
            }
            Combo &c = it->second;
            if (c.phase == pOver && m.kind != wKo)
                return;
            const bool party = c.wingman == me || c.star == me;
            switch (m.kind)
            {
            case wInvite:
                if (c.star == me && !fromMe)
                {
                    if (mine() && mine() != &c)
                        return; // busy: the invite lapses
                    g_inviteFor = c.id, g_inviteUntil = now + kInviteMs;
                    hud(sa_str::fmt<96>("%s wants to be your wingman: press %s", who(c.wingman).c_str(), platform::keyName(g_key)), kInviteMs);
                }
                return;
            case wJoin:
                if (c.phase > pJoined)
                    return;
                c.phase = pJoined;
                if (c.wingman == me)
                {
                    int owner = -1;
                    uint16_t id = 0;
                    if (!pickPerson(c, owner, id))
                    {
                        WingMsg e = msgOf(c, wEnd);
                        e.value = endNobody;
                        send(e);
                        return;
                    }
                    c.owner = owner, c.ped = id, c.seed = mix((uint32_t)now, pedKey(owner, id) ^ c.id);
                    send(msgOf(c, wAsk));
                }
                return;
            case wAsk:
                c.owner = m.owner, c.ped = m.ped, c.seed = m.seed;
                if (c.phase < pAsked)
                    c.phase = pAsked, c.since = now;
                if (c.owner == me)
                    answerAsk(c);
                return;
            case wAnswer:
                if (c.phase >= pRunning)
                    return;
                if (m.value != 1)
                {
                    if (party)
                        trainer::showToast(m.value == 2 ? "They're busy with someone else." : m.dir == 1 ? "A cop: \"Move along.\"" : "They're not interested.", 3.0f);
                    if (m.dir == 1)
                        if (const uint32_t h = personPed(c.owner, c.ped))
                            anim(h, kShake, false, 1500), line(h, say::kArrest, 100);
                    over(c);
                    return;
                }
                if (c.wingman == me)
                {
                    WingMsg s = msgOf(c, wStart);
                    s.offMs = (int16_t)-kStartDelayMs;
                    send(s);
                }
                return;
            case wStart:
                if (c.phase == pRunning)
                    return;
                c.owner = m.owner, c.ped = m.ped, c.seed = m.seed;
                c.phase = pRunning, c.since = now;
                c.beat0 = at - (int64_t)m.offMs;
                ++g_started;
                preload();
                tasteFor(c);
                holdPerson(c);
                if (party)
                {
                    placeMe(c);
                    if (g_inviteFor == c.id)
                        g_inviteFor = 0;
                    trainer::showToast(c.wingman == me ? "Hype him up! Call a move with the stick on the beat." : "Answer each call with the same direction on the beat.", 3.5f);
                }
                return;
            case wCall:
            case wReply:
            {
                if (c.phase != pRunning || m.round >= kRounds)
                    return;
                const bool isCall = m.kind == wCall;
                Press &p = isCall ? c.tally.call[m.round] : c.tally.answer[m.round];
                bool &heard = isCall ? c.tally.callHeard[m.round] : c.tally.answerHeard[m.round];
                if (heard)
                    return;
                heard = true;
                p.dir = m.dir < dCount ? m.dir : (uint8_t)dNone, p.hit = m.value == 1;
                const int player = isCall ? c.wingman : c.star;
                playMove(playerPed(player), isCall, p.dir, p.hit, player == me);
                return;
            }
            case wRound:
                if (c.phase != pRunning || m.round >= kRounds || c.tally.scored[m.round])
                    return;
                c.tally.score[m.round] = m.value, c.tally.scored[m.round] = true;
                roundReaction(c, m.round, m.value);
                return;
            case wHelp:
                if (party && m.dir < kMaxPlayers)
                    trainer::showToast(sa_str::fmt<64>("%s %s", who(m.dir).c_str(), m.value > 0 ? "backs you up!" : "heckles you!"), 2.5f);
                if (m.value < 0)
                    if (const uint32_t h = personPed(c.owner, c.ped))
                    {
                        float hp[3];
                        if (playerAt(m.dir, hp))
                            face(h, hp[0], hp[1]), anim(h, kListen, true, 60000, 1200);
                    }
                return;
            case wResult:
                if (c.phase >= pVerdict)
                    return;
                c.phase = pVerdict, c.verdictAt = now;
                c.total = m.value, c.end = (Ending)(m.dir < 7 ? m.dir : (int)eShrug), c.friendPed = (uint16_t)(m.seed & 0xFFFFu), c.seed = m.seed;
                ++g_results;
                g_lastTotal = c.total, g_lastEnding = c.end;
                if (party)
                {
                    static const char *const names[] = {"-", "slap", "shrug", "a fan", "a fan and a friend", "crew full", "refused"};
                    hud(sa_str::fmt<64>("Wingman  total %d: %s", c.total, names[std::min<int>(c.end, 6)]), 3500);
                    freeMe(c.end == eSlap ? 0 : 300);
                }
                playVerdict(c, now);
                return;
            case wLeave:
            {
                if (c.phase < pRunning || c.phase >= pVerdict)
                {
                    over(c);
                    return;
                }
                const int left = m.value, stayed = left == c.wingman ? c.star : c.wingman;
                float lp[3];
                if (const uint32_t h = personPed(c.owner, c.ped); h && playerAt(left, lp))
                    forgetJobsOf(h), face(h, lp[0], lp[1]), anim(h, kLaugh, false, 2000, 100);
                if (const uint32_t s = playerPed(stayed))
                    forgetJobsOf(s), anim(s, kHanging, false, 1500), line(s, say::kInsultMale, 200);
                if (stayed == me)
                    trainer::showToast(sa_str::fmt<64>("%s left you hanging.", who(left).c_str()), 3.0f);
                g_lastWhy = "left";
                over(c, 2500);
                return;
            }
            case wEnd:
                if (party && (m.value == endNobody || !fromMe))
                    trainer::showToast(m.value == endNobody ? "Nobody here to impress." : "The wingman combo ended.", 3.0f);
                g_lastWhy = m.value == endNobody ? "nobody" : m.value == endMission ? "mission" : m.value == endPerson ? "person" : m.value == endOff ? "off" : "silent";
                over(c);
                return;
            case wKo:
                if (m.value == c.wingman)
                    c.koWing = true;
                if (m.value == c.star)
                    c.koStar = true;
                if (m.value < kMaxPlayers && m.value != me)
                    trainer::showToast(sa_str::fmt<64>("%s got slapped out cold!", who(m.value).c_str()), 3.0f);
                return;
            default:
                return;
            }
        }

        // ---- this game's player: the key -------------------------------------------------------------------------------
        int g_facedTest = -1;
        std::string g_faceInfo = "-";
        int g_facedNow = -1;           // g_mu: the last periodic look, for the status
        std::string g_facedShown = "-", g_keyFace = "-"; // diagnostics: the last player the key looked at (distance, how square in front)
        int facedPlayer()
        {
            if (g_facedTest >= 0)
                return g_facedTest;
            const uint32_t cj = cjEntity();
            float me[3];
            if (!posOf(cj, me))
                return -1;
            const float head = facingRad(cj);
            g_faceInfo.clear();
            int best = -1;
            float bestD = kRangePair * kRangePair;
            for (int i = 0; i < kMaxPlayers; ++i)
            {
                float p[3];
                if (i == g_snap.myId || !here(i) || g_snap.players[i].inVehicle || !playerAt(i, p))
                    continue;
                const float dd = d2(p[0], p[1], me[0], me[1]);
                const float dx = p[0] - me[0], dy = p[1] - me[1], d = std::sqrt(std::max(dd, 1e-4f));
                if (g_faceInfo.size() < 120)
                    g_faceInfo += sa_str::fmt<40>("%sp%d:%.1fm:%.2f", g_faceInfo.empty() ? "" : ",", i, d, (dx * std::cos(head) + dy * std::sin(head)) / d);
                if (dd < bestD && (dd < 0.25f || (dx * std::cos(head) + dy * std::sin(head)) / d >= std::cos(35.0f * 0.0174533f)))
                    bestD = dd, best = i;
            }
            return best;
        }
        // the nearest person on foot this game's CJ faces (`dist`: how far), players left out; 0: nobody. Somebody new comes before a
        // follower, however near: followers crowd around the CJ, and the key would send one off instead of asking
        uint32_t facedPerson(float &dist)
        {
            const uint32_t cj = cjEntity();
            const Pool p = pool();
            float me[3];
            if (!posOf(cj, me) || !p.ok())
                return 0;
            const uint32_t p2 = sa_guest::rd32(::gtasa::addr::kPlayersPed + 0x1BCu);
            const float head = facingRad(cj);
            uint32_t best = 0;
            bool bestNew = false;
            dist = kRangeRecruit;
            for (uint32_t slot = 0; slot < p.n; ++slot)
            {
                const uint32_t ent = p.objs + slot * kPedSize;
                float q[3];
                if (p.ram[p.flags + slot] & 0x80u || ent == cj || ent == p2 || puppet::isPlayerEntity(ent) || inCar(ent) || hpOf(ent) <= 0.0f || !posOf(ent, q))
                    continue;
                const float dx = q[0] - me[0], dy = q[1] - me[1], d = std::sqrt(dx * dx + dy * dy);
                if (d >= kRangeRecruit || std::abs(q[2] - me[2]) >= 2.0f || !facing(dx, dy, head))
                    continue;
                const uint32_t h = handleOf(ent);
                if (const bool fresh = !walksAlong(h); fresh != bestNew ? fresh : d < dist)
                    dist = d, best = h, bestNew = fresh;
            }
            return best;
        }
        const char *g_recruitWhy = "-"; // diagnostics: what the last person asked said
        void askAlong(uint32_t h, int64_t now)
        {
            const uint32_t e = entityOf(h);
            if (walksAlong(h))
            {
                g_recruitWhy = "sent_off";
                std::erase_if(g_followers, [h](const Follower &f) { return f.ped == h; });
                net::crowd::sendOff((int32_t)h);
                line(h, say::kDismiss);
                trainer::showToast("You send them off.", 2.5f);
                return;
            }
            int owner = g_snap.myId;
            uint16_t id = (uint16_t)h;
            const bool copy = networld::isCopy(e);
            const bool known = !copy || networld::copyKey(h, owner, id);
            const auto fan = std::find_if(g_fans.begin(), g_fans.end(), [&](const Fan &f) { return f.owner == owner && f.id == id; });
            const bool othersFan = fan != g_fans.end() && fan->star != g_snap.myId;
            const bool sore = !copy && g_noListen.count(id) && g_noListen[id] > now;
            const uint32_t cj = handleOf(cjEntity());
            line(cj, say::kHiMale);
            switch (recruitAnswer(kindOfPed(e), known && !othersFan && !personTaken(owner, id, 0) && net::crowd::mayRecruit((int32_t)h), sore, (int)g_followers.size()))
            {
            case rcCop:
                g_recruitWhy = "cop";
                line(h, say::kArrest, 600);
                return trainer::showToast("A cop: \"Move along.\"", 3.0f);
            case rcNo:
                g_recruitWhy = "no";
                line(h, say::kAnsNo, 600);
                return trainer::showToast("They're not interested.", 3.0f);
            case rcBusy:
                g_recruitWhy = "busy";
                return trainer::showToast("They're busy with someone else.", 3.0f);
            case rcFull:
                g_recruitWhy = "full";
                return trainer::showToast("Your crew is full.", 3.0f);
            case rcJoins: break;
            }
            g_recruitWhy = "joins";
            if (fan != g_fans.end())
                g_fans.erase(fan); // a fan of this CJ's stays for good
            constexpr uint16_t kOpRelationship = 0x077A; // SET_CHAR_RELATIONSHIP, as the trainer's "friendly": a rival gang member would fight
            queueJob(kOpRelationship, {Arg::integer((int32_t)h), Arg::integer(1), Arg::integer(0)}, h);
            forgetJobsOf(h);
            g_followers.push_back({h, now, 0, false, copy});
            line(h, say::kAgreeGood, 600);
            if (!net::crowd::recruit((int32_t)h, sa_clock::nowMsF(), [h](bool in) { followerHeard(h, in); }))
                followerHeard(h, false);
        }
        uint32_t g_keyEdges = 0;    // diagnostics: key presses seen, and what the last one did
        const char *g_keyWhy = "-";
        void keyPressed(int64_t now)
        {
            ++g_keyEdges, g_keyWhy = "invite";
            if (inCar(cjEntity()))
                return void(g_keyWhy = "car");
            if (missionOn())
            {
                g_keyWhy = "mission";
                trainer::showToast("Not during a mission.", 2.5f);
                return;
            }
            if (g_inviteFor && now < g_inviteUntil)
            {
                auto it = g_combos.find(g_inviteFor);
                g_inviteFor = 0, g_keyWhy = "join";
                hudClear();
                if (it != g_combos.end() && it->second.phase == pInvited && here(it->second.wingman))
                    send(msgOf(it->second, wJoin));
                return;
            }
            if (mine())
                return void(g_keyWhy = "busy");
            int other = g_snap.online ? facedPlayer() : -1;
            float personDist = 0, op[3], mp[3];
            const uint32_t person = g_facedTest >= 0 ? 0 : facedPerson(personDist);
            // the nearer of the two; somebody who follows already does not stand in the way of a CJ
            if (other >= 0 && person && !walksAlong(person) && playerAt(other, op) && posOf(cjEntity(), mp) && d2(op[0], op[1], mp[0], mp[1]) > personDist * personDist)
                other = -1;
            if (other < 0 && person)
            {
                g_keyWhy = "person";
                return askAlong(person, now);
            }
            {
                std::lock_guard<std::mutex> lock(g_mu);
                g_keyFace = g_faceInfo.empty() ? "-" : g_faceInfo;
            }
            if (other < 0)
            {
                g_keyWhy = "nobody_faced";
                trainer::showToast("Face somebody (within 3 m): a person follows you, a CJ gets a wingman.", 3.0f);
                return;
            }
            Combo c;
            c.id = comboId(g_snap.myId, ++g_comboCount), c.wingman = g_snap.myId, c.star = other, c.since = now;
            g_combos[c.id] = c;
            ++g_invites;
            send(msgOf(c, wInvite));
            trainer::showToast(sa_str::fmt<64>("You offer to be %s's wingman...", who(other).c_str()), 3.0f);
        }

        // ---- every frame: the combos ----------------------------------------------------------------------------------
        bool g_keyWas = false;
        int g_lastStick = dNone;

        // this game's CJ's press for its part (wingman: calls; star: answers): the first new stick direction near the beat
        int g_frameGapMs = 0; // the time since the frame before this one (at most 250 ms: a hitch is no excuse)
        void judge(Combo &c, int64_t now, int stick, bool stickNew)
        {
            const bool wing = c.wingman == g_snap.myId;
            const int beatInRound = wing ? bCall : bAnswer;
            const int test = g_testPress.load();
            for (int r = 0; r < kRounds; ++r)
            {
                if (c.judged[r])
                    continue;
                const int64_t t = beatMs(c.beat0, beatOf(r, beatInRound));
                if (now < t + kPressFromMs)
                    break;
                WingMsg m = msgOf(c, wing ? wCall : wReply);
                m.round = (uint8_t)r;
                if (test == 1) // perfect: on the beat, a loved call (the wingman), the call heard (the star)
                {
                    if (now < t)
                        break;
                    int dir = dNone;
                    if (wing)
                    {
                        for (int d = 1; d < dCount && dir == dNone; ++d)
                            if (c.taste.of[d] > 0)
                                dir = d;
                        if (dir == dNone)
                            dir = dUp;
                    }
                    else
                        dir = c.tally.callHeard[r] ? c.tally.call[r].dir : (int)dNone;
                    c.judged[r] = true;
                    m.dir = (uint8_t)dir, m.value = dir != dNone ? 1 : 0, m.offMs = 0;
                    send(m);
                    continue;
                }
                if (test == -1 && stickNew && stick != dNone && now <= t + kPressToMs && !c.pressDir[r])
                    c.pressDir[r] = (uint8_t)stick, c.pressAt[r] = now, c.pressSlackMs[r] = g_frameGapMs;
                if (c.pressDir[r] || now > t + kPressToMs)
                {
                    c.judged[r] = true;
                    int off = c.pressDir[r] ? (int)(c.pressAt[r] - t) : 0;
                    // a slow frame: the stick moved some time since the last one, so a late-looking press may have been on the beat
                    if (off > 0)
                        off = std::max(0, off - c.pressSlackMs[r]);
                    m.dir = c.pressDir[r], m.value = c.pressDir[r] && onBeat(off) ? 1 : 0, m.offMs = (int16_t)std::clamp(off, -32000, 32000);
                    send(m);
                }
            }
        }

        // the owner: the rounds and the verdict
        void ownerFrame(Combo &c, int64_t now)
        {
            if (!c.bonusChecked && now >= c.beat0)
            {
                c.bonusChecked = true;
                float sp[3];
                if (playerAt(c.star, sp))
                    for (const Fan &f : g_fans)
                    {
                        float fp[3];
                        if (f.star == c.star && posOf(entityOf(personPed(f.owner, f.id)), fp) && d2(fp[0], fp[1], sp[0], sp[1]) <= kRangeHelp * kRangeHelp)
                        {
                            c.tally.bonus = 1;
                            if (const uint32_t fh = personPed(f.owner, f.id))
                                anim(fh, kCheer, false, 2000);
                            break;
                        }
                    }
                if (!c.tally.bonus && emotes::fanCount(c.star) > 0)
                    c.tally.bonus = 1;
            }
            // the person: gone, dead, in a car: no verdict
            const uint32_t pe = entityOf(ownById(c.ped));
            if (!pe || hpOf(pe) <= 0.0f || inCar(pe))
            {
                WingMsg e = msgOf(c, wEnd);
                e.value = endPerson;
                send(e);
                return;
            }
            for (int r = 0; r < kRounds; ++r)
                if (!c.roundSent[r] && now >= beatMs(c.beat0, beatOf(r, bReact)) + 300)
                {
                    c.roundSent[r] = true;
                    WingMsg m = msgOf(c, wRound);
                    m.round = (uint8_t)r;
                    m.value = (int8_t)c.tally.scoreRound(r, c.taste);
                    m.dir = roundReact(m.value);
                    c.tally.scored[r] = false; // the message sets it (and plays the reaction) on every game, this one too
                    send(m);
                }
            if (!c.resultSent && c.roundSent[kRounds - 1] && now >= beatMs(c.beat0, comboBeats()) + 300)
            {
                c.resultSent = true;
                const int total = c.tally.total();
                const Ending e = ending(total, g_cfg.slaps, fansOf(c.star));
                WingMsg m = msgOf(c, wResult);
                m.value = (int8_t)std::clamp(total, -100, 100);
                m.dir = e;
                const uint16_t fr = e == eFriend ? pickFriend(c) : 0;
                m.seed = (c.seed & 0xFFFF0000u) | fr;
                c.seed = m.seed;
                send(m);
            }
        }

        // backup and heckles: another CJ's cheer / point-and-laugh near a pair whose person this game owns (the emotes mod's events)
        void onEmote(int player, int emote, float x, float y, float)
        {
            const int64_t now = msNow();
            for (auto &kv : g_combos)
            {
                Combo &c = kv.second;
                if (c.phase != pRunning || c.owner != g_snap.myId || player == c.wingman || player == c.star || now < c.beat0)
                    continue;
                float sp[3];
                if (!playerAt(c.star, sp) || d2(x, y, sp[0], sp[1]) > kRangeHelp * kRangeHelp)
                    continue;
                const int r = (int)((now - c.beat0) / (kBeatMs * kBeatsPerRound));
                const int v = emote == 7 ? 1 : -1;
                if (r >= kRounds || c.roundSent[r] || !c.tally.help(r, v))
                    continue;
                ++g_helps;
                WingMsg m = msgOf(c, wHelp);
                m.round = (uint8_t)r, m.value = (int8_t)v, m.dir = (uint8_t)player;
                send(m);
            }
        }

        void combosFrame(int64_t now, int stick, bool stickNew)
        {
            const int me = g_snap.myId;
            for (auto it = g_combos.begin(); it != g_combos.end();)
            {
                Combo &c = it->second;
                if (c.phase == pOver)
                {
                    if (now - c.since > 10000)
                    {
                        it = g_combos.erase(it);
                        continue;
                    }
                    ++it;
                    continue;
                }
                const bool party = c.wingman == me || c.star == me;
                // stale steps: an invite nobody took, an ask nobody answered, a quiet member or owner
                if ((c.phase == pInvited && now - c.since > kInviteMs + 1000) || (c.phase == pJoined && now - c.since > 3000) ||
                    (c.phase == pAsked && now - c.since > kSilenceMs))
                {
                    if (c.phase == pInvited && c.wingman == me)
                        trainer::showToast(sa_str::fmt<64>("%s did not join.", who(c.star).c_str()), 2.5f);
                    over(c);
                    ++it;
                    continue;
                }
                if (c.phase >= pRunning && (!here(c.wingman) || !here(c.star) || (c.owner >= 0 && !here(c.owner))))
                {
                    if (party)
                        trainer::showToast("The wingman combo ended: a player went quiet.", 3.0f);
                    g_lastWhy = "silent";
                    over(c);
                    ++it;
                    continue;
                }
                if (c.phase == pRunning)
                {
                    showStatusHud(c, now);
                    if (party)
                    {
                        // leaving: a car, sprint, aim, attack, use, dead, a mission, too far from the place
                        const uint32_t cj = cjEntity();
                        float p[3] = {0, 0, 0};
                        posOf(cj, p);
                        const bool far = c.placed && now - c.beat0 > 0 && d2(p[0], p[1], c.place[0], c.place[1]) > kLeaveAt * kLeaveAt;
                        const bool buttons = pad(kPadCross) || pad(kPadR1) || pad(kPadCircle) || pad(kPadTriangle);
                        if (g_testLeave.exchange(0) || inCar(cj) || hpOf(cj) <= 0.0f || buttons || far)
                        {
                            g_lastWhy = inCar(cj) ? "car" : far ? "far" : buttons ? "buttons" : "left";
                            WingMsg m = msgOf(c, wLeave);
                            m.value = (int8_t)me;
                            send(m);
                            ++it;
                            continue;
                        }
                        judge(c, now, stick, stickNew);
                    }
                    if (c.owner == me)
                        ownerFrame(c, now);
                    // keep the person listening on this game (a copy that streamed in late, a reaction that ended)
                    if (!c.personHeld && now - c.since > 500)
                        holdPerson(c);
                }
                else if (c.phase == pVerdict)
                {
                    const int64_t t = now - c.verdictAt;
                    if (c.end == eSlap && !c.slapped)
                    {
                        if ((c.star == me && t >= 1100) || (c.wingman == me && t >= 1100 + kSlapGapMs))
                            slapMe(c);
                    }
                    // the head snap on the others' versions of the two (each CJ's own game plays and decides his)
                    if (c.end == eSlap && !c.hitStar && t >= 1100)
                    {
                        c.hitStar = true;
                        if (c.star != me)
                            if (const uint32_t h = playerPed(c.star))
                                forgetJobsOf(h), anim(h, kHit, false, 700);
                    }
                    if (c.end == eSlap && !c.hitWing && t >= 1100 + kSlapGapMs)
                    {
                        c.hitWing = true;
                        if (c.wingman != me)
                            if (const uint32_t h = playerPed(c.wingman))
                                forgetJobsOf(h), anim(h, kHit, false, 700);
                    }
                    // a slap starts or heats up a Trash Talk feud: the star blames the wingman (unless the slap knocked one out)
                    if (c.end == eSlap && c.star == me && !c.heatDone && t >= 1100 + kSlapGapMs + 1200)
                    {
                        c.heatDone = true;
                        if (g_cfg.heat && !c.koStar && !c.koWing && hpOf(cjEntity()) > 0.0f)
                            trashtalk::requestTaunt(c.wingman), ++g_heatAsks;
                    }
                    // a rival gang member's slap is a step of that gang's heat (the emotes mod's, when it runs); Grove does not count
                    if (c.end == eSlap && c.owner == me && !c.heatQueued && t >= 1100 + kSlapGapMs + 600)
                    {
                        c.heatQueued = true;
                        float sp[3], pp[3];
                        if (c.kind == kGang && c.gang != kGrove && playerAt(c.star, sp) && posOf(entityOf(ownById(c.ped)), pp))
                            emotes::provoke(c.star, sp[0], sp[1], sp[2], std::atan2(pp[1] - sp[1], pp[0] - sp[0]));
                    }
                    if (t > 5000)
                        over(c, 0);
                }
                ++it;
            }
        }

        // fans: the owner's follow their star (the copies follow their owner's); a minute, or until the star is gone
        void fansFrame(int64_t now)
        {
            for (auto it = g_fans.begin(); it != g_fans.end();)
            {
                Fan &f = *it;
                const uint32_t h = personPed(f.owner, f.id), star = playerPed(f.star);
                const uint32_t se = entityOf(star);
                const bool gone = !h || hpOf(entityOf(h)) <= 0.0f;
                if (gone || now >= f.until || !here(f.star) || !se || hpOf(se) <= 0.0f)
                {
                    if (!gone && f.owner == g_snap.myId)
                        stopTasks(h);
                    it = g_fans.erase(it);
                    continue;
                }
                if (f.owner == g_snap.myId && now >= f.nextAt)
                {
                    float fp[3], sp[3];
                    const bool farAway = posOf(entityOf(h), fp) && posOf(se, sp) && d2(fp[0], fp[1], sp[0], sp[1]) > 8.0f * 8.0f;
                    if (!f.following || farAway)
                        queueJob(kOpFollowFootsteps, {Arg::integer((int32_t)h), Arg::integer((int32_t)star)}, h), f.following = true;
                    f.nextAt = now + 5000;
                }
                ++it;
            }
        }

        void cleanupAll(bool tell)
        {
            if (tell)
                endMine(endOff);
            for (auto &c : g_combos)
                if (c.second.phase < pOver)
                    over(c.second);
            g_combos.clear();
            for (const Fan &f : g_fans)
                if (f.owner == g_snap.myId)
                    if (const uint32_t h = ownById(f.id))
                        stopTasks(h);
            g_fans.clear();
            g_noListen.clear();
            g_inviteFor = 0;
            hudClear();
            freeBlocks(true);
        }

        bool keyEdge()
        {
            int key;
            {
                std::lock_guard<std::mutex> lock(g_setMu);
                key = g_key;
            }
            const bool down = ps2control::keyDown(key) && modscript::keysForGame(key), edge = down && !g_keyWas;
            g_keyWas = down;
            return edge;
        }
        bool g_wasActive = false, g_wasMission = false;
        uint32_t g_frame = 0;
        int64_t g_slowAt = 0;
        std::deque<std::pair<WingMsg, int64_t>> g_inbox;

        void frame()
        {
            ++g_frame;
            {
                static int64_t last = 0;
                const int64_t t = msNow();
                g_frameGapMs = last ? (int)std::clamp<int64_t>(t - last, 0, 250) : 0;
                last = t;
            }
            if (g_frame % 30 == 1)
                readModSettings();
            else if (g_force.load() < 0 || coopmods::hostDecides()) // the host's switch every frame: 30 frames can be seconds on a slow computer
                g_on.store(coopmods::on(coopmods::kWingman, false));
            const bool on = g_on.load();
            const bool safe = trainer::playerReady() && sa_overlays::sceneName() != "cutscene.nm" && !trainer::locksGame();
            const int64_t now = msNow();
            {
                std::lock_guard<std::mutex> lock(g_mu);
                g_snap.online = g_s.online && now - g_s.tickAt < 1000, g_snap.myId = g_snap.online ? g_s.myId : -1, g_snap.host = g_snap.online && g_s.host;
                std::copy(std::begin(g_s.players), std::end(g_s.players), g_snap.players);
                g_inbox.swap(g_s.inbox);
                g_s.inbox.clear();
                if (g_snap.online && !g_snap.host && now - g_s.hostCfgAt < kConfigLostMs)
                    g_cfg = g_s.hostCfg;
                else
                {
                    std::lock_guard<std::mutex> lk(g_setMu);
                    g_cfg = g_localCfg;
                }
            }
            if (!on && safe && !g_followers.empty())
                sendFollowersOff();
            if (on && safe)
                followersFrame(now);
            if (!on || !safe || !g_snap.online)
            {
                if (on && g_snap.online)
                {
                    ++g_unsafeFrames, g_inboxDropped += (uint32_t)g_inbox.size();
                    g_unsafeWhy = !trainer::playerReady() ? "player" : trainer::locksGame() ? "menu" : "cutscene";
                }
                if (g_wasActive)
                {
                    // switched off, a cutscene or a pause, the game left: end what this game's CJ is in and let everything go
                    // (the commands wait until the game is safe to touch)
                    cleanupAll(on && g_snap.online);
                    g_wasActive = false;
                }
                g_inbox.clear();
                if (on && safe) // alone: people on the street still come along
                {
                    if (keyEdge() | (g_testJoin.exchange(0) != 0))
                        keyPressed(now);
                }
                else
                    g_keyWas = false;
                if (!g_jobs.empty() && safe)
                    runJobs();
                return;
            }
            g_wasActive = true;
            // a mission started here: this game's CJ leaves what it is in
            const bool mission = missionOn();
            if (mission && !g_wasMission)
                endMine(endMission);
            g_wasMission = mission;
            if (const int h = g_testHealth.exchange(-1); h >= 0)
                if (const uint32_t me = handleOf(cjEntity()))
                    queueJob(kOpSetHealth, {Arg::integer((int32_t)me), Arg::integer(h)}, me);
            for (const auto &in : g_inbox)
            {
                if (in.first.kind == wInvite || in.first.kind == wJoin || in.first.kind == wAsk || in.first.kind == wStart)
                    std::fprintf(stderr, "[wingman] heard kind=%d combo=%08x wing=%d star=%d (me %d)\n", (int)in.first.kind, in.first.combo, in.first.wingman,
                                 in.first.star, g_snap.myId);
                onMsg(in.first, in.second, false);
            }
            g_inbox.clear();
            // the key (or a test's)
            if (keyEdge() | (g_testJoin.exchange(0) != 0))
                keyPressed(now);
            if (const int t = g_testInvite.exchange(-1); t >= 0)
            {
                g_facedTest = t;
                g_inviteFor = 0;
                keyPressed(now);
                g_facedTest = -1;
            }
            if (g_inviteFor && now >= g_inviteUntil)
                g_inviteFor = 0;
            if (g_frame % 10 == 0 && !mine()) // diagnostics: who the key would pick now (a test waits for it before pressing)
            {
                const int f = facedPlayer();
                std::lock_guard<std::mutex> lock(g_mu);
                g_facedNow = f, g_facedShown = g_faceInfo.empty() ? "-" : g_faceInfo;
            }
            const int stick = stickDir(pad(kPadLeftX), pad(kPadLeftY));
            const bool stickNew = stick != g_lastStick;
            g_lastStick = stick;
            combosFrame(now, stick, stickNew);
            fansFrame(now);
            if (now >= g_slowAt)
                g_slowAt = now + 2000, freeBlocks(false);
            runJobs();
        }

        std::string statusText()
        {
            std::string out;
            std::string overlayNow = sa_overlays::sceneName(); // cutscene.nm: the mod sits out (a test waits until no game has it)
            if (overlayNow.empty())
                overlayNow = "-";
            {
                std::lock_guard<std::mutex> lock(g_mu);
                out = sa_str::fmt<1024>("ok on=%d force=%d online=%d me=%d sent=%u heard=%u invites=%u started=%u results=%u slaps=%u kos=%u heat_asks=%u helps=%u "
                                       "last_total=%d last_end=%d why=%s anims=%u lines=%u jobs=%zu fans=%zu cfg=%d%d:%d:%d mission=%d overlay=%s keys=%u:%s:%s faced=%d:%s rx=%u rx_dropped=%u unsafe=%u:%s inbox_dropped=%u",
                                       g_on.load() ? 1 : 0, g_force.load(), g_s.online ? 1 : 0, g_s.myId, g_s.sent, g_s.heard, g_invites, g_started, g_results, g_slaps,
                                       g_kos, g_heatAsks, g_helps, g_lastTotal, g_lastEnding, g_lastWhy, g_anims, g_lines, g_jobs.size(), g_fans.size(), g_cfg.slaps,
                                       g_cfg.heat, g_cfg.damage, g_cfg.killPct, missionOn() ? 1 : 0, overlayNow.c_str(), g_keyEdges, g_keyWhy, g_keyFace.c_str(), g_facedNow, g_facedShown.c_str(), g_rxRaw.load(), g_rxDropped.load(), g_unsafeFrames,
                                       g_unsafeWhy, g_inboxDropped);
            }
            for (const auto &kv : g_combos)
            {
                const Combo &c = kv.second;
                out += sa_str::fmt<240>(" | combo=%08x phase=%d wing=%d star=%d owner=%d ped=%04x total=%d end=%d scores=%d,%d,%d bonus=%d t=%lld calls=%d%d,%d%d,%d%d "
                                        "answers=%d%d,%d%d,%d%d",
                                        c.id, (int)c.phase, c.wingman, c.star, c.owner, c.ped, c.total, (int)c.end, c.tally.score[0], c.tally.score[1], c.tally.score[2],
                                        c.tally.bonus, (long long)(c.phase == pRunning ? msNow() - c.beat0 : 0), c.tally.call[0].dir, c.tally.call[0].hit,
                                        c.tally.call[1].dir, c.tally.call[1].hit, c.tally.call[2].dir, c.tally.call[2].hit, c.tally.answer[0].dir, c.tally.answer[0].hit,
                                        c.tally.answer[1].dir, c.tally.answer[1].hit, c.tally.answer[2].dir, c.tally.answer[2].hit);
            }
            out += sa_str::fmt<96>(" | recruits=%u recruit_why=%s followers=%zu", g_recruits, g_recruitWhy, g_followers.size());
            for (const Follower &f : g_followers)
                out += sa_str::fmt<64>(" | follower ped=%u in=%d copy=%d", f.ped, f.in ? 1 : 0, f.copy ? 1 : 0);
            for (const Fan &f : g_fans)
                out += sa_str::fmt<96>(" | fan owner=%d id=%04x star=%d left_ms=%d", f.owner, f.id, f.star, (int)(f.until - msNow()));
            return out;
        }
        std::string tasteText()
        {
            for (const auto &kv : g_combos)
                if (kv.second.phase >= pRunning)
                {
                    const Combo &c = kv.second;
                    return sa_str::fmt<128>("ok kind=%d up=%d left=%d right=%d down=%d", (int)c.kind, c.taste.of[dUp], c.taste.of[dLeft], c.taste.of[dRight], c.taste.of[dDown]);
                }
            return "error no combo running";
        }
    }

    void install()
    {
        trainer::addFrameCallback(frame);
        coopmods::registerSwitch(coopmods::kWingman, flipEnabled, installedHere);
        emotes::setListener(onEmote);
        ps2control::addCommand("wingman", [](const std::string &args, ps2control::Reply reply) {
            char verb[16] = {}, a1[24] = {};
            std::sscanf(args.c_str(), "%15s %23s", verb, a1);
            const std::string v = verb, a = a1;
            if (v == "force") // tests: on / off whatever the mod's setting, auto: the setting again
            {
                g_force.store(a == "on" ? 1 : a == "off" ? 0 : -1);
                readModSettings();
                return reply(sa_str::fmt<64>("ok force=%d on=%d host_decides=%d", g_force.load(), g_on.load() ? 1 : 0, coopmods::hostDecides() ? 1 : 0));
            }
            if (v == "invite") // wingman invite ID: as if the key were pressed facing that player
            {
                const int id = std::atoi(a1);
                if (a.empty() || id < 0 || id >= kMaxPlayers)
                    return reply("error usage: wingman invite ID");
                if (!g_on.load())
                    return reply("error the mod is off");
                g_testInvite.store(id);
                return reply("ok");
            }
            if (v == "join") // as if the key were pressed (with an invite up: joins; facing a person: they follow, or are sent off)
            {
                g_testJoin.store(1);
                return reply("ok");
            }
            if (v == "press") // perfect|bad|auto: this game's presses in the combos it plays
            {
                g_testPress.store(a == "perfect" ? 1 : a == "bad" ? 0 : -1);
                return reply(sa_str::fmt<32>("ok press=%d", g_testPress.load()));
            }
            if (v == "leave")
            {
                g_testLeave.store(1);
                return reply("ok");
            }
            if (v == "cfg") // tests: wingman cfg slaps|heat on|off|auto, damage|kill N|auto (over the mod's settings; the host's count)
            {
                char a2[16] = {};
                std::sscanf(args.c_str(), "%*15s %*23s %15s", a2);
                const std::string w = a2;
                const int val = w == "on" ? 1 : w == "off" ? 0 : w == "auto" ? -1 : std::atoi(a2);
                if (a == "slaps")
                    g_testSlaps.store(val);
                else if (a == "heat")
                    g_testHeat.store(val);
                else if (a == "damage")
                    g_testDamage.store(w == "auto" ? -1 : std::clamp(val, 0, 30));
                else if (a == "kill")
                    g_testKill.store(w == "auto" ? -1 : std::clamp(val, 0, 100));
                else
                    return reply("error usage: wingman cfg slaps|heat on|off|auto | damage|kill N|auto");
                readModSettings();
                return reply("ok");
            }
            if (v == "health") // tests: this game's CJ's health
            {
                g_testHealth.store(std::clamp(std::atoi(a1), 0, 200));
                return reply("ok");
            }
            if (v == "taste" || v.empty() || v == "status")
            {
                if (!trainer::postGuest([reply, v](uint32_t, uint32_t, int) { // the combos are the game thread's
                        reply(v == "taste" ? tasteText() : statusText());
                        return trainer::GuestStep{};
                    }))
                    reply("error the game is not ready");
                return;
            }
            reply("error usage: wingman [status] | invite ID | join | press perfect|bad|auto | leave | taste | health N | cfg KEY VALUE | force on|off|auto");
        });
    }
}

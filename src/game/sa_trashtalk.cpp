// [sa] CJ Trash Talk: see sa_trashtalk.h (the rules: sa_trashtalk_core.h; for players: docs/TRASH_TALK.md).
#include "game/sa_trashtalk.h"
#include "game/sa_trashtalk_core.h"

#include "game/sa_addr.h"
#include "game/sa_coopmods.h"
#include "game/sa_guest.h"
#include "game/sa_modscript.h"
#include "game/sa_mods.h"
#include "game/sa_modsettings_host.h"
#include "game/sa_networld.h"
#include "game/sa_puppet.h"
#include "game/sa_script.h"
#include "game/sa_trainer.h"

#include "platform/platform.h"
#include "runtime/ps2_control.h"
#include "util/str.h"
#include "util/strfmt.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>

namespace gtasa::trashtalk
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        using script::Arg;

        constexpr const char *kModName = "trash-talk";
        constexpr int kStatusEveryMs = 500, kStatusLostMs = 3000, kTauntRepeats = 3;

        // script commands (the game's own; operand kinds checked against the game's code, tools/cleo_arity.py)
        constexpr uint16_t kOpRequestModel = 0x0247, kOpHasModelLoaded = 0x0248, kOpReleaseModel = 0x0249;
        constexpr uint16_t kOpSetHeading = 0x0173, kOpGiveWeapon = 0x01B2, kOpSetCurrentWeapon = 0x01B9, kOpGetCurrentWeapon = 0x0470;
        constexpr uint16_t kOpRequestAnim = 0x04ED, kOpHasAnimLoaded = 0x04EE, kOpRemoveAnim = 0x04EF, kOpRemoveWeapon = 0x0555;
        constexpr uint16_t kOpGoStraight = 0x05D3, kOpFleePoint = 0x05DC, kOpPlayAnim = 0x0605, kOpAimAtChar = 0x0635;
        constexpr uint16_t kOpClearTasks = 0x0687, kOpSay = 0x0947;
        constexpr int kCameraWeapon = 43, kCameraModel = 367;
        constexpr uint32_t kPedSize = 0x810u, kPedFlags = 0x4A4u, kPedInVehicle = 0x100u, kPedHealth = 0x580u;
        const char *const kBlocks[] = {"RIOT", "ON_LOOKERS", "GANGS"};

        std::string who(int id) { return sa_str::fmt<32>("Player %d", id + 1); }

        // ---- settings (game thread reads the mod's; the network thread reads the copies) -------------------------------
        std::mutex g_setMu;
        bool g_localOn = false;     // the mod is enabled and its Enabled setting is on (this game's own)
        int g_force = -1;           // `trashtalk force`: 1 on, 0 off, -1 the setting
        Params g_localParams;
        int g_key = platform::KEY_T;
        std::atomic<bool> g_punchBackup{true};

        void readTalkSettings()
        {
            bool on = false;
            Params p;
            int key = platform::KEY_T;
            if (mods::ModDisc *md = mods::current())
                for (const auto &e : md->enabledMods())
                    if (sa_util::lowerAscii(e.name) == kModName)
                    {
                        (void)modsettings::host::of(e.name, e.dir); // reads the declarations and settings.ini (cached)
                        auto val = [&](const char *k) { return modsettings::host::valueOf(e.name, k); };
                        const std::string en = sa_util::lowerAscii(val("enabled"));
                        on = en == "1" || en == "on" || en == "true" || en == "yes";
                        if (const int h = std::atoi(val("heat").c_str()))
                            p.heatToFight = std::clamp(h, 2, 6);
                        if (const int s = std::atoi(val("fight_seconds").c_str()))
                            p.fightSeconds = std::clamp(s, 20, 120);
                        const std::string c = sa_util::lowerAscii(val("crowd"));
                        p.crowd = c == "off" ? 0 : c == "small" ? 1 : 2;
                        const std::string k = sa_util::lowerAscii(val("key"));
                        for (int i = 1; i < platform::KEY_MOUSE_LEFT && !k.empty(); ++i)
                            if (sa_util::lowerAscii(platform::keyName(i)) == k)
                            {
                                key = i;
                                break;
                            }
                        break;
                    }
            std::lock_guard<std::mutex> lock(g_setMu);
            g_localOn = g_force >= 0 ? g_force == 1 : on;
            g_localParams = p, g_key = key;
            coopmods::setLocal(coopmods::kTrashTalk, g_localOn); // [sa] the Play online page's list (the host's counts for everyone)
            coopmods::setKey(coopmods::kTrashTalk, key);
        }
        // [sa] the Play online page's toggle: the mod's Enabled setting, when the mod folder is enabled in the Mod Manager
        bool flipEnabled(bool want, std::string &why)
        {
            if (mods::ModDisc *md = mods::current())
                for (const auto &e : md->enabledMods())
                    if (sa_util::lowerAscii(e.name) == kModName)
                    {
                        (void)modsettings::host::of(e.name, e.dir);
                        const bool ok = modsettings::host::setValue(e.name, "enabled", want ? "on" : "off", why);
                        if (ok)
                            readTalkSettings();
                        return ok;
                    }
            why = "install the trash-talk mod folder first (F5 > Mods)";
            return false;
        }
        bool installed()
        {
            if (mods::ModDisc *md = mods::current())
                for (const auto &e : md->enabledMods())
                    if (sa_util::lowerAscii(e.name) == kModName)
                        return true;
            return false;
        }

        // ---- what the network thread and the game thread share ------------------------------------------------------
        struct Shared
        {
            bool online = false, host = false;
            int myId = -1;
            NetPlayer players[kMaxPlayers];
            bool hostOn = false;            // the session has it on (the host's setting)
            Clock::time_point statusAt{};   // a joiner: the host's last status
            Params params;                  // the host's
            std::vector<BrawlWire> brawls;  // the host's last status
            std::deque<TauntMsg> toPlay;    // taunts to play on this game
            std::vector<int> requests;      // this game's taunts (target ids), for the host
            uint32_t lastSeq = 0;
        };
        std::mutex g_mu;
        Shared g_s;
        Referee g_ref;                                         // the host's (g_mu)
        std::deque<std::pair<TauntMsg, int>> g_sendTaunts;     // the host: taunts still to send, and how many more times
        Clock::time_point g_statusSent{};
        bool g_wasOn = false;
        int g_offRepeats = 0;
        uint32_t g_tauntsCounted = 0, g_statusHeard = 0;

        int64_t msNow() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }

        void views(const NetPlayer (&p)[kMaxPlayers], PlayerView (&v)[kMaxPlayers])
        {
            for (int i = 0; i < kMaxPlayers; ++i)
                v[i].active = p[i].active, v[i].onFoot = !p[i].inVehicle, v[i].x = p[i].x, v[i].y = p[i].y, v[i].z = p[i].z, v[i].health = p[i].health;
        }

        // g_mu held: a status message (the host's own, or one heard) becomes what this game shows
        void takeStatus(const uint8_t *body, size_t n)
        {
            StatusHead h;
            if (n < sizeof h)
                return;
            std::memcpy(&h, body, sizeof h);
            const size_t count = std::min<size_t>(h.count, (n - sizeof h) / sizeof(BrawlWire));
            g_s.hostOn = h.on != 0;
            g_s.statusAt = Clock::now();
            g_s.params.heatToFight = h.heatToFight, g_s.params.crowd = h.crowd, g_s.params.fightSeconds = h.fightSeconds;
            g_s.brawls.resize(count);
            for (size_t i = 0; i < count; ++i)
                std::memcpy(&g_s.brawls[i], body + sizeof h + i * sizeof(BrawlWire), sizeof(BrawlWire));
            ++g_statusHeard;
        }

        // g_mu held, the host: a taunt or a hype (its own or a joiner's) to the referee
        void refereeTaunt(int from, int to)
        {
            PlayerView v[kMaxPlayers];
            views(g_s.players, v);
            TauntMsg t{};
            if (!(to == kHypeTarget ? g_ref.hype(from, msNow(), v, t) : g_ref.taunt(from, to, msNow(), v, t)))
                return;
            ++g_tauntsCounted;
            g_s.toPlay.push_back(t);
            g_sendTaunts.push_back({t, kTauntRepeats});
            g_statusSent = Clock::time_point{}; // the heat changed: a status now
        }
    }

    void netTick(bool online, bool host, int myId, const NetPlayer (&players)[kMaxPlayers], std::vector<Packet> &toHost, std::vector<Packet> &toAll)
    {
        bool localOn;
        Params localParams;
        {
            std::lock_guard<std::mutex> lock(g_setMu);
            localOn = g_localOn, localParams = g_localParams;
        }
        std::lock_guard<std::mutex> lock(g_mu);
        g_s.online = online, g_s.host = host, g_s.myId = myId;
        std::copy(players, players + kMaxPlayers, g_s.players);
        if (!online || myId < 0)
        {
            g_s.hostOn = false, g_s.brawls.clear(), g_s.requests.clear(), g_s.toPlay.clear(), g_s.lastSeq = 0;
            g_ref.clear(), g_sendTaunts.clear(), g_wasOn = false;
            return;
        }
        const auto now = Clock::now();
        if (!host)
        {
            if (now - g_s.statusAt > std::chrono::milliseconds(kStatusLostMs))
                g_s.hostOn = false, g_s.brawls.clear();
            for (int to : g_s.requests)
                if (g_s.hostOn)
                {
                    const RequestMsg r{kRequest, (uint8_t)to};
                    toHost.emplace_back((const uint8_t *)&r, (const uint8_t *)&r + sizeof r);
                }
            g_s.requests.clear();
            return;
        }
        // the host: its own setting is the session's
        g_s.params = localParams;
        g_ref.params = localParams;
        if (!localOn)
        {
            g_s.hostOn = false, g_s.brawls.clear(), g_s.requests.clear();
            g_ref.clear(), g_sendTaunts.clear();
            if (g_wasOn)
                g_offRepeats = 4; // tell the joiners a few times, then nothing more is sent
            g_wasOn = false;
            if (g_offRepeats > 0 && now - g_statusSent >= std::chrono::milliseconds(kStatusEveryMs))
            {
                --g_offRepeats, g_statusSent = now;
                toAll.push_back(g_ref.status(false, msNow()));
            }
            return;
        }
        g_wasOn = true, g_s.hostOn = true;
        for (int to : g_s.requests)
            refereeTaunt(myId, to);
        g_s.requests.clear();
        PlayerView v[kMaxPlayers];
        views(g_s.players, v);
        g_ref.update(msNow(), v);
        for (auto &t : g_sendTaunts)
            toAll.emplace_back((const uint8_t *)&t.first, (const uint8_t *)&t.first + sizeof(TauntMsg)), --t.second;
        while (!g_sendTaunts.empty() && g_sendTaunts.front().second <= 0)
            g_sendTaunts.pop_front();
        if (now - g_statusSent >= std::chrono::milliseconds(kStatusEveryMs))
        {
            g_statusSent = now;
            const Packet st = g_ref.status(true, msNow());
            takeStatus(st.data(), st.size());
            toAll.push_back(st);
        }
    }

    void netReceived(int from, const uint8_t *body, size_t n)
    {
        if (n < 1)
            return;
        // [sa] a joiner with another version of the mod than the host's sits it out (sa_coopmods.h): its messages may mean other things
        const bool sameVersion = coopmods::compatible(coopmods::kTrashTalk);
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_s.host)
        {
            RequestMsg r;
            if (body[0] == kRequest && n == sizeof r && g_s.hostOn && from > 0 && from < kMaxPlayers)
            {
                std::memcpy(&r, body, sizeof r);
                refereeTaunt(from, r.to);
            }
            return;
        }
        if (from != 0)
            return;
        if (!sameVersion)
        {
            g_s.hostOn = false, g_s.brawls.clear();
            return;
        }
        if (body[0] == kStatus)
            takeStatus(body, n);
        else if (body[0] == kTaunt && n == sizeof(TauntMsg) && g_s.hostOn)
        {
            TauntMsg t;
            std::memcpy(&t, body, sizeof t);
            // each taunt comes three times; a much lower number: the host started a new game
            if (t.seq > g_s.lastSeq || t.seq + 1000 < g_s.lastSeq)
                g_s.lastSeq = t.seq, g_s.toPlay.push_back(t);
        }
    }

    namespace
    {
        // ---- game thread ------------------------------------------------------------------------------------------
        struct Snapshot
        {
            bool active = false;
            int myId = -1;
            NetPlayer players[kMaxPlayers];
            Params params;
            std::vector<BrawlWire> brawls;
            std::deque<TauntMsg> toPlay;
        };

        // script commands, at most a few a frame; a ped handle is checked against the pool right before its command runs
        struct Job
        {
            uint16_t op;
            std::vector<Arg> args;
            uint32_t ped; // checked (0: none)
            std::function<void(const script::Result &)> done;
            uint64_t seed = 0; // [sa] non-zero: the game's rand() seeded for the command (script::callSeeded): the same pick on every game
        };
        std::deque<Job> g_jobs;
        constexpr size_t kJobsPerFrame = 8, kMaxJobs = 160;

        bool pedLive(uint32_t h) { return h && script::liveHandle(::gtasa::addr::kPedPoolPtr, h); }
        void queueJob(uint16_t op, std::vector<Arg> args, uint32_t ped, std::function<void(const script::Result &)> done = nullptr, uint64_t seed = 0)
        {
            if (g_jobs.size() < kMaxJobs)
                g_jobs.push_back({op, std::move(args), ped, std::move(done), seed});
        }
        void drainJobs()
        {
            for (size_t i = 0; i < kJobsPerFrame && !g_jobs.empty(); ++i)
            {
                Job j = std::move(g_jobs.front());
                g_jobs.pop_front();
                if (j.ped && !pedLive(j.ped))
                    continue;
                auto done = j.done;
                auto after = [done](const script::Result &r) {
                    if (done)
                        done(r);
                };
                if (!(j.seed ? script::callSeeded(j.op, std::move(j.args), j.seed, after) : script::call(j.op, std::move(j.args), after)))
                    break; // the game's queue is full: the rest wait
            }
        }

        // a ped entity <-> its script handle
        uint32_t pedEntity(uint32_t h)
        {
            const uint8_t *ram = trainer::guestRam();
            const uint32_t pool = sa_guest::rd32(::gtasa::addr::kPedPoolPtr), objs = sa_guest::rd32(pool), flags = sa_guest::rd32(pool + 4), n = sa_guest::rd32(pool + 8);
            const uint32_t slot = h >> 8;
            if (!ram || !sa_guest::inRam(flags, 1) || slot >= n || n > 0x1000u || ram[flags + slot] != (h & 0xFFu))
                return 0;
            return objs + slot * kPedSize;
        }
        uint32_t pedScriptHandle(uint32_t ent)
        {
            const uint8_t *ram = trainer::guestRam();
            const uint32_t pool = sa_guest::rd32(::gtasa::addr::kPedPoolPtr), objs = sa_guest::rd32(pool), flags = sa_guest::rd32(pool + 4), n = sa_guest::rd32(pool + 8);
            if (!ram || !objs || ent < objs || (ent - objs) % kPedSize || !sa_guest::inRam(flags, 1))
                return 0;
            const uint32_t slot = (ent - objs) / kPedSize;
            return slot < n && !(ram[flags + slot] & 0x80u) ? (slot << 8 | ram[flags + slot]) : 0u;
        }
        bool talkPedPos(uint32_t ent, float (&p)[3])
        {
            if (!sa_guest::inRam(ent, kPedSize))
                return false;
            const uint32_t m = sa_guest::rd32(ent + 0x14u), at = sa_guest::inRam(m, 0x40) ? m + 0x30u : ent + 4u;
            for (int k = 0; k < 3; ++k)
                p[k] = sa_guest::rdf(at + 4u * (uint32_t)k);
            return true;
        }
        bool pedForward(uint32_t ent, float &fx, float &fy)
        {
            const uint32_t m = sa_guest::rd32(ent + 0x14u);
            if (!sa_guest::inRam(m, 0x40))
                return false;
            fx = sa_guest::rdf(m + 0x10u), fy = sa_guest::rdf(m + 0x14u);
            return true;
        }
        void movePedXY(uint32_t ent, float x, float y)
        {
            const uint32_t m = sa_guest::rd32(ent + 0x14u), at = sa_guest::inRam(m, 0x40) ? m + 0x30u : ent + 4u;
            sa_guest::writeIn(trainer::guestRam(), at, x);
            sa_guest::writeIn(trainer::guestRam(), at + 4u, y);
        }
        uint32_t myCj() { return sa_guest::rd32(::gtasa::addr::kPlayersPed); }

        // the ped (script handle) of a player on this game: this game's CJ or their puppet
        uint32_t playerPedOf(const Snapshot &s, int id)
        {
            if (id < 0 || id >= kMaxPlayers)
                return 0;
            if (id == s.myId)
                return pedScriptHandle(myCj());
            return s.players[id].puppet >= 0 ? puppet::scriptHandle(s.players[id].puppet) : 0u;
        }

        // ---- animation blocks and the camera model ----------------------------------------------------------------
        bool g_blockAsked = false, g_blockLoaded[3] = {}, g_cameraLoaded = false;
        int64_t g_blockCheckAt = 0, g_lastNeedMs = 0;
        void wantBlocks(int64_t now)
        {
            g_lastNeedMs = now;
            if (!g_blockAsked)
            {
                g_blockAsked = true;
                for (const char *b : kBlocks)
                    queueJob(kOpRequestAnim, {Arg::text(b)}, 0);
                queueJob(kOpRequestModel, {Arg::integer(kCameraModel)}, 0);
            }
            if (now < g_blockCheckAt)
                return;
            g_blockCheckAt = now + 1000;
            for (int i = 0; i < 3; ++i)
                if (!g_blockLoaded[i])
                    queueJob(kOpHasAnimLoaded, {Arg::text(kBlocks[i])}, 0, [i](const script::Result &r) { g_blockLoaded[i] = r.ok && r.cond == 1; });
            if (!g_cameraLoaded)
                queueJob(kOpHasModelLoaded, {Arg::integer(kCameraModel)}, 0, [](const script::Result &r) { g_cameraLoaded = r.ok && r.cond == 1; });
        }
        void releaseBlocks()
        {
            if (!g_blockAsked)
                return;
            g_blockAsked = false;
            for (int i = 0; i < 3; ++i)
                queueJob(kOpRemoveAnim, {Arg::text(kBlocks[i])}, 0), g_blockLoaded[i] = false;
            queueJob(kOpReleaseModel, {Arg::integer(kCameraModel)}, 0);
            g_cameraLoaded = false;
        }
        bool blockReady(const char *block)
        {
            if (!std::strcmp(block, "ped"))
                return true;
            for (int i = 0; i < 3; ++i)
                if (!std::strcmp(block, kBlocks[i]))
                    return g_blockLoaded[i];
            return false;
        }

        // play an animation of the game's on a ped (a block not loaded yet: a stand-in from the always-loaded "ped" block)
        void playAnim(uint32_t ped, const Anim &a, bool loop, int ms)
        {
            const Anim use = blockReady(a.block) ? a : Anim{loop ? "IDLE_chat" : "endchat_03", "ped"};
            queueJob(kOpPlayAnim, {Arg::integer((int32_t)ped), Arg::text(use.name), Arg::text(!std::strcmp(use.block, "ped") ? "PED" : use.block), Arg::real(4.0f),
                                Arg::integer(loop ? 1 : 0), Arg::integer(0), Arg::integer(0), Arg::integer(0), Arg::integer(ms)},
                  ped);
        }
        // [sa] a seed every game in the session shares for one line a CJ says (the taunt's seq from the host's referee, a brawl's
        // id): the game picks one of several recordings for a line at random, and with the same seed it picks the same one
        // everywhere. Never 0 (0: unseeded).
        uint64_t lineSeed(uint32_t a, uint32_t b, uint32_t c)
        {
            uint64_t x = ((uint64_t)a << 32 | b) ^ ((uint64_t)c * 0x9E3779B97F4A7C15ull);
            x ^= x >> 31, x *= 0xBF58476D1CE4E5B9ull, x ^= x >> 29;
            return x | 1u;
        }
        // seed 0: the game's own random pick (bystanders: each game's own people)
        void sayLine(uint32_t ped, int context, int fallback = kSayInsult, uint64_t seed = 0)
        {
            queueJob(kOpSay, {Arg::integer((int32_t)ped), Arg::integer(context), Arg::out()}, ped, [ped, context, fallback, seed](const script::Result &r) {
                // a voice without that line: the fallback (an insult)
                if (r.ok && !r.out.empty() && r.out[0].asInt() < 0 && fallback != context && pedLive(ped))
                {
                    std::vector<Arg> a = {Arg::integer((int32_t)ped), Arg::integer(fallback), Arg::out()};
                    if (seed)
                        script::callSeeded(kOpSay, std::move(a), seed, [](const script::Result &) {});
                    else
                        script::call(kOpSay, std::move(a), [](const script::Result &) {});
                }
            }, seed);
        }
        void faceTo(uint32_t ped, const float (&from)[3], float tx, float ty)
        {
            float deg = std::atan2(-(tx - from[0]), ty - from[1]) * 57.29578f;
            if (deg < 0)
                deg += 360.0f;
            queueJob(kOpSetHeading, {Arg::integer((int32_t)ped), Arg::real(deg)}, ped);
        }

        // ---- the bystanders --------------------------------------------------------------------------------------
        struct Managed
        {
            uint16_t brawl = 0;
            Role role = kIgnore;
            bool own = false, camera = false, fled = false, seen = false;
            int64_t nextAt = 0;
        };
        std::map<uint32_t, Managed> g_managed; // ped handle -> its part

        void letGo(uint32_t h, const Managed &m)
        {
            if (!pedLive(h))
                return;
            if (m.camera)
                queueJob(kOpRemoveWeapon, {Arg::integer((int32_t)h), Arg::integer(kCameraWeapon)}, h);
            if (!m.fled)
                queueJob(kOpClearTasks, {Arg::integer((int32_t)h)}, h); // back to what it was doing (a copy: the owner's movement again)
        }
        void letGoBrawl(uint16_t id)
        {
            for (auto it = g_managed.begin(); it != g_managed.end();)
                if (it->second.brawl == id)
                    letGo(it->first, it->second), it = g_managed.erase(it);
                else
                    ++it;
        }

        // one brawl's crowd, a few times a second
        void crowd(const Snapshot &s, const BrawlWire &b, int64_t now)
        {
            const int fighters = bitCount(b.members);
            const int want = crowdSize(b.phase, b.heat, fighters, s.params.crowd, b.hype);
            if (b.phase == kOver || want <= 0)
                return letGoBrawl(b.id);
            std::vector<networld::Person> people;
            networld::peopleNear(b.cx, b.cy, b.cz, 35.0f, people);
            std::sort(people.begin(), people.end(), [](const networld::Person &x, const networld::Person &y) { return x.d2 < y.d2; });
            uint32_t fighterPed = 0; // the films point at one of the fighters
            for (int i = 0; i < kMaxPlayers && !fighterPed; ++i)
                if ((b.members >> i & 1) && !(b.out >> i & 1))
                    fighterPed = playerPedOf(s, i);
            int chosen = 0;
            std::set<uint32_t> seen;
            for (const networld::Person &p : people)
            {
                const Role role = roleOf(b.seed, p.owner, p.id, s.params.crowd, fighters);
                if (role == kIgnore || (role == kFlee && b.phase != kFight))
                    continue;
                auto it = g_managed.find(p.handle);
                if (it != g_managed.end() && it->second.brawl != b.id)
                    continue; // another brawl's
                const float d = std::sqrt(p.d2);
                if (p.own)
                {
                    // this game's own: the nearest ones join in, and this game moves them
                    if (it == g_managed.end() && chosen >= want)
                        continue;
                    ++chosen;
                }
                else if (!p.standing || d > (b.phase == kFight ? 11.0f : 20.0f))
                    continue; // a copy: only once its owner has put it near and still
                Managed &m = g_managed[p.handle];
                m.brawl = b.id, m.role = role, m.own = p.own;
                seen.insert(p.handle);
                if (now < m.nextAt)
                    continue;
                const float at[3] = {p.x, p.y, p.z};
                if (b.phase == kTalking)
                {
                    // the talk: stop, turn, look
                    faceTo(p.handle, at, b.cx, b.cy);
                    playAnim(p.handle, kWatch, true, 7000);
                    m.nextAt = now + 6500;
                    continue;
                }
                if (role == kFlee)
                {
                    if (!m.fled && p.own)
                        queueJob(kOpFleePoint, {Arg::integer((int32_t)p.handle), Arg::real(b.cx), Arg::real(b.cy), Arg::real(b.cz), Arg::real(45.0f), Arg::integer(10000)}, p.handle);
                    if (!m.fled)
                        sayLine(p.handle, (p.id & 1) ? kSayPanic : kSayShocked, kSayShocked);
                    m.fled = true, m.nextAt = now + 60000;
                    continue;
                }
                float ang, dist;
                ringSpot(b.seed, p.owner, p.id, ang, dist);
                const float sx = b.cx + std::cos(ang) * dist, sy = b.cy + std::sin(ang) * dist;
                const float off = std::hypot(sx - p.x, sy - p.y);
                if (p.own && off > 1.5f)
                {
                    queueJob(kOpGoStraight, {Arg::integer((int32_t)p.handle), Arg::real(sx), Arg::real(sy), Arg::real(b.cz), Arg::integer(off > 12.0f ? 6 : 4), Arg::integer(8000)},
                          p.handle);
                    m.nextAt = now + 1500;
                    continue;
                }
                faceTo(p.handle, at, b.cx, b.cy);
                if (role == kFilm && g_cameraLoaded && fighterPed)
                {
                    if (!m.camera)
                    {
                        queueJob(kOpGiveWeapon, {Arg::integer((int32_t)p.handle), Arg::integer(kCameraWeapon), Arg::integer(1)}, p.handle);
                        queueJob(kOpSetCurrentWeapon, {Arg::integer((int32_t)p.handle), Arg::integer(kCameraWeapon)}, p.handle);
                        m.camera = true;
                    }
                    queueJob(kOpAimAtChar, {Arg::integer((int32_t)p.handle), Arg::integer((int32_t)fighterPed), Arg::integer(6000)}, p.handle);
                }
                else
                    playAnim(p.handle, cheerOf(b.seed, p.owner, p.id), true, 6000);
                m.nextAt = now + 5500;
            }
            // the ones no longer there or no longer near and still (a copy walking off): let go
            for (auto it = g_managed.begin(); it != g_managed.end();)
                if (it->second.brawl == b.id && !seen.count(it->first) && !it->second.fled)
                    letGo(it->first, it->second), it = g_managed.erase(it);
                else
                    ++it;
        }

        // a crowd shout now and then: one of the bystanders, louder (more often) with more CJs in it
        void shout(const BrawlWire &b, int64_t &nextAt, int64_t now)
        {
            if (now < nextAt)
                return;
            nextAt = now + shoutEveryMs(b.phase, bitCount(b.members), b.hype);
            std::vector<uint32_t> in;
            for (const auto &m : g_managed)
                if (m.second.brawl == b.id && !m.second.fled)
                    in.push_back(m.first);
            if (in.empty())
                return;
            const uint32_t h = in[(size_t)(mixSeed((uint32_t)now, b.seed) % in.size())];
            sayLine(h, b.phase == kFight ? ((now / 1000) % 3 ? kSayCheer : kSayFight) : kSayInsult, kSayFight);
        }

        // ---- this game's own CJ in a fight --------------------------------------------------------------------------
        struct Local
        {
            uint16_t brawl = 0;          // the fight this CJ is in (0: none)
            int savedWeapon = -1;        // the weapon in hand before it, given back after
            int64_t weaponCheckAt = 0, ringToastAt = 0;
            uint16_t prevButtons[kMaxPlayers] = {};
            struct Swing { int64_t dueAt; float health; };
            std::deque<Swing> swings;
            uint32_t backupHits = 0;
        };
        Local g_me;

        void fightFrame(const Snapshot &s, const BrawlWire &b, int64_t now)
        {
            const uint32_t cj = myCj();
            const uint32_t h = pedScriptHandle(cj);
            if (!h || (sa_guest::rd32(cj + kPedFlags) & kPedInVehicle))
                return;
            float me[3];
            if (!talkPedPos(cj, me))
                return;
            // fists only
            if (now >= g_me.weaponCheckAt)
            {
                g_me.weaponCheckAt = now + 500;
                queueJob(kOpGetCurrentWeapon, {Arg::integer((int32_t)h), Arg::out()}, h, [h](const script::Result &r) {
                    if (!r.ok || r.out.empty() || r.out[0].asInt() == 0)
                        return;
                    if (g_me.savedWeapon < 0)
                        g_me.savedWeapon = r.out[0].asInt();
                    if (pedLive(h))
                        script::call(kOpSetCurrentWeapon, {Arg::integer((int32_t)h), Arg::integer(0)}, [](const script::Result &) {});
                });
            }
            // the ring: no walking away
            const float dx = me[0] - b.cx, dy = me[1] - b.cy, d = std::hypot(dx, dy);
            if (d > kRingRadius + 1.0f && d < kFledRange)
            {
                movePedXY(cj, b.cx + dx / d * kRingRadius, b.cy + dy / d * kRingRadius);
                if (now >= g_me.ringToastAt)
                    g_me.ringToastAt = now + 4000, trainer::showToast("No running! The crowd pushes you back in.");
            }
            // a punch that lands but the game did not count (an opponent's puppet swinging at us up close): a few points
            const float health = sa_guest::rdf(cj + kPedHealth);
            for (int i = 0; i < kMaxPlayers; ++i)
            {
                const uint16_t btn = s.players[i].buttons, was = g_me.prevButtons[i];
                g_me.prevButtons[i] = btn;
                if (i == s.myId || !(b.members >> i & 1) || (b.out >> i & 1) || !(btn & puppet::kCircle) || (was & puppet::kCircle) || !g_punchBackup.load())
                    continue;
                const uint32_t ent = pedEntity(playerPedOf(s, i));
                float them[3], fx, fy;
                if (!ent || !talkPedPos(ent, them) || !pedForward(ent, fx, fy))
                    continue;
                const float ex = me[0] - them[0], ey = me[1] - them[1], ed = std::hypot(ex, ey);
                if (ed < 1.8f && std::fabs(me[2] - them[2]) < 1.5f && (ed < 0.3f || (fx * ex + fy * ey) / ed > 0.35f))
                    g_me.swings.push_back({now + 350, health});
            }
            while (!g_me.swings.empty() && now >= g_me.swings.front().dueAt)
            {
                const Local::Swing sw = g_me.swings.front();
                g_me.swings.pop_front();
                if (health >= sw.health - 0.5f && health > kOutHealth + 6.0f) // the game took nothing for it
                {
                    sa_guest::writeIn(trainer::guestRam(), cj + kPedHealth, health - 5.0f);
                    sayLine(h, kSayHurt, kSayHurt);
                    ++g_me.backupHits;
                }
            }
        }

        void leaveFight()
        {
            const uint32_t h = pedScriptHandle(myCj());
            if (g_me.savedWeapon > 0 && h)
                queueJob(kOpSetCurrentWeapon, {Arg::integer((int32_t)h), Arg::integer(g_me.savedWeapon)}, h);
            g_me.brawl = 0, g_me.savedWeapon = -1, g_me.swings.clear();
        }

        // ---- per brawl, what this game already showed ---------------------------------------------------------------
        struct Seen
        {
            uint8_t phase = 0;
            int64_t shoutAt = 0, crowdAt = 0;
        };
        std::map<uint16_t, Seen> g_seen;

        float distTo(const float (&me)[3], const BrawlWire &b) { return std::hypot(me[0] - b.cx, me[1] - b.cy); }

        void phaseChanged(const Snapshot &s, const BrawlWire &b, uint8_t was, const float (&me)[3])
        {
            const bool mine = s.myId >= 0 && (b.members >> s.myId & 1);
            const bool near = mine || distTo(me, b) < 60.0f;
            if (b.phase == kFight)
            {
                if (near)
                    trainer::showToast(mine ? "FIGHT! Fists only, stay in the ring." : sa_str::fmt<96>("A fight broke out: %d CJs going at it!", bitCount(b.members)), 4.0f);
                for (int i = 0; i < kMaxPlayers; ++i)
                    if (b.members >> i & 1)
                        if (const uint32_t p = playerPedOf(s, i))
                            sayLine(p, kSayFight, kSayInsult, lineSeed(b.id, (uint32_t)i, 1));
                if (mine)
                    g_me.brawl = b.id, g_me.savedWeapon = -1, std::fill(std::begin(g_me.prevButtons), std::end(g_me.prevButtons), 0);
            }
            else if (b.phase == kOver && was != 0)
            {
                if (g_me.brawl == b.id)
                    leaveFight();
                if (b.reason == kFizzled)
                {
                    if (mine)
                        trainer::showToast("The trash talk fizzled out.");
                    return;
                }
                if (was != kFight)
                    return;
                if (near)
                {
                    if (b.winner < 0)
                        trainer::showToast("Nobody won. The crowd boos.", 4.0f);
                    else if (b.winner == s.myId)
                        trainer::showToast("You won the fight!", 4.0f);
                    else
                        trainer::showToast(who(b.winner) + " won the fight!", 4.0f);
                }
                for (int i = 0; i < kMaxPlayers; ++i)
                    if (b.members >> i & 1)
                        if (const uint32_t p = playerPedOf(s, i))
                        {
                            if (i == b.winner)
                                playAnim(p, kWin, false, -1), sayLine(p, kSayWon, kSayFight, lineSeed(b.id, (uint32_t)i, 2));
                            else if (!s.players[i].inVehicle)
                                playAnim(p, kLose, false, -1);
                        }
            }
        }

        void playTaunt(const Snapshot &s, const TauntMsg &t)
        {
            if (t.to == kHypeTarget) // a CJ at the ringside pumping up the crowd
            {
                if (const uint32_t p = playerPedOf(s, t.from))
                {
                    playAnim(p, kCheers[t.line % (sizeof(kCheers) / sizeof(kCheers[0]))], false, -1);
                    sayLine(p, kSayCheer, kSayFight, lineSeed(t.seq, (uint32_t)t.from << 8 | t.to, t.line));
                }
                for (const BrawlWire &b : s.brawls)
                    if (b.id == t.brawl && s.myId >= 0 && ((b.members >> s.myId & 1) || t.from == s.myId))
                        trainer::showToast(t.from == s.myId ? sa_str::fmt<64>("You hype the crowd (%d/%d)", t.heat, kMaxHype)
                                                            : who(t.from) + sa_str::fmt<64>(" is hyping the crowd (%d/%d)", t.heat, kMaxHype));
                return;
            }
            const uint32_t from = playerPedOf(s, t.from);
            if (from && !s.players[t.from].inVehicle)
            {
                playAnim(from, kGestures[std::min<int>(t.gesture, kGestureCount - 1)], false, -1);
                // the same recording on every screen: the seed is the host's taunt (its seq, who and which line)
                sayLine(from, kTauntLines[std::min<int>(t.line, kTauntLineCount - 1)], kSayInsult, lineSeed(t.seq, (uint32_t)t.from << 8 | t.to, t.line));
            }
            const int heatToFight = std::max(2, s.params.heatToFight);
            if (t.to == s.myId)
            {
                const std::string key = platform::keyName(g_key);
                trainer::showToast(t.heat >= heatToFight ? who(t.from) + " went too far!"
                                                         : who(t.from) + sa_str::fmt<96>(" is talking trash. Press %s to fire back (heat %d/%d).", key.c_str(), t.heat, heatToFight),
                                   4.0f);
            }
            else if (t.from == s.myId && t.heat < heatToFight)
                trainer::showToast(sa_str::fmt<64>("Heat %d/%d", t.heat, heatToFight));
        }

        // the taunt key: the nearest other CJ on foot; next to a fight you are not in (or are out of): in the ring you jump in
        // with a taunt, outside it you hype the crowd
        void tauntKeyPressed(const Snapshot &s)
        {
            const NetPlayer &me = s.players[s.myId];
            if (me.inVehicle)
                return;
            for (const BrawlWire &b : s.brawls)
            {
                const bool fighting = (b.members >> s.myId & 1) && !(b.out >> s.myId & 1);
                const float d = std::hypot(me.x - b.cx, me.y - b.cy);
                if (b.phase == kFight && !fighting && d <= kHypeRange && ((b.out >> s.myId & 1) || d > kJoinRange))
                {
                    std::lock_guard<std::mutex> lock(g_mu);
                    if (g_s.requests.size() < 4)
                        g_s.requests.push_back(kHypeTarget);
                    return;
                }
            }
            int best = -1;
            float bestD = kTauntRange * kTauntRange;
            for (int i = 0; i < kMaxPlayers; ++i)
            {
                const NetPlayer &p = s.players[i];
                if (i == s.myId || !p.active || p.inVehicle)
                    continue;
                const float dx = p.x - me.x, dy = p.y - me.y, dz = p.z - me.z, d = dx * dx + dy * dy + dz * dz;
                if (d < bestD)
                    best = i, bestD = d;
            }
            if (best < 0)
            {
                trainer::showToast("Get closer to another CJ to talk trash.");
                return;
            }
            std::lock_guard<std::mutex> lock(g_mu);
            if (g_s.requests.size() < 4)
                g_s.requests.push_back(best);
        }

        bool g_keyWas = false;
        std::atomic<int> g_testTaunt{-1}; // `trashtalk taunt ID`
        uint32_t g_frame = 0;

        void cleanupAll()
        {
            for (const auto &m : g_managed)
                letGo(m.first, m.second);
            g_managed.clear();
            if (g_me.brawl)
                leaveFight();
            g_seen.clear();
            releaseBlocks();
        }

        void frame()
        {
            ++g_frame;
            if (g_frame % 60 == 1)
                readTalkSettings();
            Snapshot s;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                s.active = g_s.online && g_s.hostOn && g_s.myId >= 0;
                s.myId = g_s.myId;
                std::copy(std::begin(g_s.players), std::end(g_s.players), s.players);
                s.params = g_s.params;
                s.brawls = g_s.brawls;
                s.toPlay.swap(g_s.toPlay);
            }
            if (!s.active)
            {
                if (!g_managed.empty() || g_me.brawl || g_blockAsked || !g_seen.empty())
                    cleanupAll();
                drainJobs();
                g_keyWas = false;
                return;
            }
            const int64_t now = msNow();
            // the taunt key (or a test's taunt)
            int key;
            {
                std::lock_guard<std::mutex> lock(g_setMu);
                key = g_key;
            }
            const bool down = ps2control::keyDown(key) && modscript::keysForGame(key) && trainer::playerReady();
            if (down && !g_keyWas)
                tauntKeyPressed(s);
            g_keyWas = down;
            if (const int t = g_testTaunt.exchange(-1); t >= 0)
            {
                std::lock_guard<std::mutex> lock(g_mu);
                g_s.requests.push_back(t);
            }
            for (const TauntMsg &t : s.toPlay)
                playTaunt(s, t);
            float me[3] = {0, 0, 0};
            talkPedPos(myCj(), me);
            bool any = false;
            std::set<uint16_t> live;
            for (const BrawlWire &b : s.brawls)
            {
                live.insert(b.id);
                if (distTo(me, b) > 150.0f && !(b.members >> s.myId & 1))
                    continue;
                any = true;
                wantBlocks(now);
                Seen &sn = g_seen[b.id];
                if (sn.phase != b.phase)
                {
                    phaseChanged(s, b, sn.phase, me);
                    sn.phase = b.phase;
                }
                if (b.phase == kFight && (b.members >> s.myId & 1) && !(b.out >> s.myId & 1))
                {
                    if (g_me.brawl != b.id)
                        g_me.brawl = b.id;
                    fightFrame(s, b, now);
                }
                else if (g_me.brawl == b.id)
                    leaveFight(); // out of it (knocked out, chickened out)
                if (now >= sn.crowdAt)
                    sn.crowdAt = now + 300, crowd(s, b, now);
                if (b.phase != kOver)
                    shout(b, sn.shoutAt, now);
            }
            // brawls the host no longer lists
            for (auto it = g_seen.begin(); it != g_seen.end();)
                if (!live.count(it->first))
                {
                    letGoBrawl(it->first);
                    if (g_me.brawl == it->first)
                        leaveFight();
                    it = g_seen.erase(it);
                }
                else
                    ++it;
            for (auto it = g_managed.begin(); it != g_managed.end();)
                it = (!live.count(it->second.brawl) || !pedLive(it->first)) ? (letGo(it->first, it->second), g_managed.erase(it)) : std::next(it);
            if (!any && g_blockAsked && now - g_lastNeedMs > 30000)
                releaseBlocks();
            drainJobs();
        }

        std::string talkStatusText()
        {
            std::lock_guard<std::mutex> lock(g_mu);
            bool localOn;
            int force;
            Params lp;
            {
                std::lock_guard<std::mutex> l2(g_setMu);
                localOn = g_localOn, force = g_force, lp = g_localParams;
            }
            std::string out = sa_str::fmt<400>(
                "ok online=%d host=%d me=%d mine=%d force=%d session=%d heat_to_fight=%d fight_s=%d crowd=%d counted=%u status_heard=%u managed=%zu jobs=%zu blocks=%d%d%d camera=%d backup_hits=%u",
                g_s.online ? 1 : 0, g_s.host ? 1 : 0, g_s.myId, localOn ? 1 : 0, force, g_s.hostOn ? 1 : 0, g_s.params.heatToFight, g_s.params.fightSeconds,
                g_s.params.crowd, g_tauntsCounted, g_statusHeard, g_managed.size(), g_jobs.size(), g_blockLoaded[0], g_blockLoaded[1], g_blockLoaded[2],
                g_cameraLoaded ? 1 : 0, g_me.backupHits);
            for (const BrawlWire &b : g_s.brawls)
                out += sa_str::fmt<220>(" | brawl %u phase=%u heat=%u members=%03x out=%03x winner=%d reason=%u hype=%u at=%.1f,%.1f,%.1f left_ms=%u", b.id, b.phase,
                                        b.heat, b.members, b.out, b.winner, b.reason, b.hype, b.cx, b.cy, b.cz, b.msLeft);
            return out;
        }
    }

    // [sa] Wingman (sa_wingman.h): a slap adds a heat step, the same request the taunt key sends (game thread)
    void requestTaunt(int to)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (to >= 0 && to < kMaxPlayers && g_s.online && g_s.hostOn && g_s.requests.size() < 4)
            g_s.requests.push_back(to);
    }

    void install()
    {
        trainer::addFrameCallback(frame);
        coopmods::registerSwitch(coopmods::kTrashTalk, flipEnabled, installed);
        ps2control::addCommand("trashtalk", [](const std::string &args, ps2control::Reply reply) {
            char verb[16] = {}, a1[16] = {};
            std::sscanf(args.c_str(), "%15s %15s", verb, a1);
            const std::string v = verb, a = a1;
            if (v == "hype") // trashtalk hype: as if the key were pressed outside the ring of a fight
            {
                g_testTaunt.store(kHypeTarget);
                return reply("ok");
            }
            if (v == "taunt") // trashtalk taunt ID: as if the key were pressed with that player nearest
            {
                const int id = std::atoi(a1);
                if (a.empty() || id < 0 || id >= kMaxPlayers)
                    return reply("error usage: trashtalk taunt PLAYER_ID");
                g_testTaunt.store(id);
                return reply("ok");
            }
            if (v == "force") // tests: on / off whatever the mod's setting, auto: the setting again
            {
                std::lock_guard<std::mutex> lock(g_setMu);
                g_force = a == "on" ? 1 : a == "off" ? 0 : -1;
                if (g_force >= 0) // at once: the settings are read again only every 60 frames (seconds on a slow computer)
                    g_localOn = g_force == 1;
                return reply(sa_str::fmt<32>("ok force=%d", g_force));
            }
            if (v == "punch")
            {
                g_punchBackup.store(a != "off");
                return reply(g_punchBackup.load() ? "ok punch backup on" : "ok punch backup off");
            }
            if (v.empty() || v == "status")
                return reply(talkStatusText());
            reply("error usage: trashtalk [status] | taunt ID | hype | force on|off|auto | punch on|off");
        });
    }
}

// [sa] Emotes NPCs react to: see sa_emotes.h (rules: sa_emotes_core.h; for players: docs/mods/emotes.md).
#include "game/sa_emotes.h"
#include "game/sa_emotes_core.h"

#include "game/sa_addr.h"
#include "game/sa_guest.h"
#include "game/sa_lua_hud.h"
#include "game/sa_modscript.h"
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

        // script commands (the game's own; the ones Trash Talk uses, and 0x0A1A / 0x05E2 / 0x010E / 0x0611 checked in a hidden run)
        constexpr uint16_t kOpRequestModel = 0x0247, kOpHasModelLoaded = 0x0248, kOpReleaseModel = 0x0249;
        constexpr uint16_t kOpSetHeading = 0x0173, kOpGiveWeapon = 0x01B2, kOpSetCurrentWeapon = 0x01B9;
        constexpr uint16_t kOpRequestAnim = 0x04ED, kOpHasAnimLoaded = 0x04EE, kOpRemoveAnim = 0x04EF, kOpRemoveWeapon = 0x0555;
        constexpr uint16_t kOpGoStraight = 0x05D3, kOpFleePoint = 0x05DC, kOpKillCharOnFoot = 0x05E2, kOpPlayAnim = 0x0605;
        constexpr uint16_t kOpAimAtChar = 0x0635, kOpClearTasks = 0x0687, kOpSay = 0x0947, kOpPlayAnimSecondary = 0x0A1A;
        constexpr uint16_t kOpAlterWantedNoDrop = 0x010E;
        constexpr int kCameraWeapon = 43, kCameraModel = 367;
        constexpr uint32_t kPedSize = 0x810u, kPedFlags = 0x4A4u, kPedInVehicle = 0x100u, kPedHealth = 0x580u, kPedType = 0x5D8u, kPedPlayerData = 0x4B8u;
        const char *const kBlocks[] = {"DANCING", "RIOT", "ON_LOOKERS", "GANGS", "RAPPING"};
        constexpr int kBlockCount = 5;
        constexpr int kEmoteRepeats = 3, kReactRepeats = 2, kTalkEveryMs = 2000;
        constexpr float kPedScanRange = 26.0f;
        constexpr const char *kHudName = "emotes";

        int64_t msNow() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }

        // ---- the switch -----------------------------------------------------------------------------------------------
        std::atomic<bool> g_on{false};
        std::atomic<int> g_force{-1}; // `emotes force`: 1 on, 0 off, -1 the setting
        std::atomic<int> g_menuKey{platform::KEY_G}, g_talkKey{platform::KEY_N};
        void readSettings()
        {
            const int f = g_force.load();
            g_on.store(f >= 0 ? f == 1 : settings::value("coop.emotes") != 0);
            g_menuKey.store(settings::value("coop.emote_menu_key"));
            g_talkKey.store(settings::value("coop.emote_talk_key"));
        }

        // ---- what the network thread and the game thread share ------------------------------------------------------
        struct In
        {
            int from;
            Event ev;
        };
        struct ReactIn
        {
            int owner;
            ReactRec rec;
        };
        struct Shared
        {
            bool online = false, host = false;
            int myId = -1;
            NetPlayer players[kMaxPlayers];
            std::deque<In> events;          // emotes heard (others')
            std::deque<ReactIn> reacts;     // reactions heard (other owners')
            bool talking[kMaxPlayers] = {}; // who talks (others')
            int64_t talkHeard[kMaxPlayers] = {};
            uint32_t emoteSeq[kMaxPlayers] = {}, talkSeq[kMaxPlayers] = {}, reactSeq[kMaxPlayers] = {};
            // to send
            std::deque<std::pair<Packet, int>> out; // body, times still to send
            bool talkMine = false;
            int64_t talkSentAt = 0;
            uint32_t mySeq = 0;
            uint32_t heardEmotes = 0, heardReacts = 0, sentEmotes = 0, sentReacts = 0;
            int64_t tickAt = 0; // the network layer's last tick (it stops ticking when the game is left)
        };
        std::mutex g_mu;
        Shared g_s;

        template <class T> Packet bytes(const T &v) { return Packet((const uint8_t *)&v, (const uint8_t *)&v + sizeof v); }
        void queueOut(Packet p, int times)
        {
            if (g_s.out.size() < 64)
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
    }

    bool enabled() { return g_on.load(); }

    void netTick(bool online, bool host, int myId, const NetPlayer (&players)[10], std::vector<Packet> &out)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_s.online = online && myId >= 0, g_s.host = host, g_s.myId = myId, g_s.tickAt = msNow();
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
        for (auto &p : g_s.out)
            out.push_back(p.first), --p.second;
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
            g_s.events.push_back({from, ev});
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
        constexpr size_t kJobsPerFrame = 8, kMaxJobs = 200;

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
        bool pedPos(uint32_t ent, float (&p)[3])
        {
            if (!sa_guest::inRam(ent, kPedSize))
                return false;
            const uint32_t m = sa_guest::rd32(ent + 0x14u), at = sa_guest::inRam(m, 0x40) ? m + 0x30u : ent + 4u;
            for (int k = 0; k < 3; ++k)
                p[k] = sa_guest::rdf(at + 4u * (uint32_t)k);
            return true;
        }
        float pedHeading(uint32_t ent)
        {
            const uint32_t m = sa_guest::rd32(ent + 0x14u);
            return sa_guest::inRam(m, 0x40) ? std::atan2(sa_guest::rdf(m + 0x14u), sa_guest::rdf(m + 0x10u)) : 0.0f;
        }
        bool inVehicle(uint32_t ent) { return sa_guest::inRam(ent, kPedSize) && (sa_guest::rd32(ent + kPedFlags) & kPedInVehicle); }
        uint32_t myCj() { return sa_guest::rd32(::gtasa::addr::kPlayersPed); }
        Kind kindOfEnt(uint32_t ent) { return kindOf((int)sa_guest::rd32(ent + kPedType), sa_guest::rd16s(ent + 0x22u)); }
        int wantedLevel()
        {
            const uint32_t cj = myCj(), pd = sa_guest::rd32(cj + kPedPlayerData), w = sa_guest::inRam(pd, 4) ? sa_guest::rd32(pd) : 0u;
            return sa_guest::inRam(w, 0x30) ? (int)sa_guest::rd32(w + 0x2Cu) : 0;
        }

        struct Snapshot
        {
            bool online = false;
            int myId = -1;
            NetPlayer players[kMaxPlayers];
            std::deque<In> events;
            std::deque<ReactIn> reacts;
            bool talking[kMaxPlayers] = {};
        };
        int ownerId(const Snapshot &s) { return s.online ? s.myId : 0; }

        // the ped (script handle) of a player on this game: this game's CJ or their puppet
        uint32_t playerPed(const Snapshot &s, int id)
        {
            if (id < 0 || id >= kMaxPlayers)
                return 0;
            if (id == ownerId(s))
                return pedHandle(myCj());
            return s.online && s.players[id].puppet >= 0 ? puppet::scriptHandle(s.players[id].puppet) : 0u;
        }

        // this game's own people near a point: not the players, puppets, copies of another game's, people in cars, the dead
        void ownPeds(float x, float y, std::vector<PedView> &out)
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
                if (!pedPos(ent, p) || dist2(p[0], p[1], x, y) > kPedScanRange * kPedScanRange)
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

        // ---- animation blocks and the camera model ---------------------------------------------------------------------
        bool g_blockAsked = false, g_blockLoaded[kBlockCount] = {}, g_cameraLoaded = false;
        int64_t g_blockCheckAt = 0, g_lastNeedMs = 0;
        void wantBlocks(int64_t now)
        {
            g_lastNeedMs = now;
            if (!g_blockAsked)
            {
                g_blockAsked = true;
                for (const char *b : kBlocks)
                    job(kOpRequestAnim, {Arg::text(b)}, 0);
                job(kOpRequestModel, {Arg::integer(kCameraModel)}, 0);
            }
            if (now < g_blockCheckAt)
                return;
            g_blockCheckAt = now + 500;
            for (int i = 0; i < kBlockCount; ++i)
                if (!g_blockLoaded[i])
                    job(kOpHasAnimLoaded, {Arg::text(kBlocks[i])}, 0, [i](const script::Result &r) { g_blockLoaded[i] = r.ok && r.cond == 1; });
            if (!g_cameraLoaded)
                job(kOpHasModelLoaded, {Arg::integer(kCameraModel)}, 0, [](const script::Result &r) { g_cameraLoaded = r.ok && r.cond == 1; });
        }
        void releaseBlocks()
        {
            if (!g_blockAsked)
                return;
            g_blockAsked = false;
            for (int i = 0; i < kBlockCount; ++i)
                job(kOpRemoveAnim, {Arg::text(kBlocks[i])}, 0), g_blockLoaded[i] = false;
            job(kOpReleaseModel, {Arg::integer(kCameraModel)}, 0);
            g_cameraLoaded = false;
        }
        bool blockReady(const char *block)
        {
            if (!std::strcmp(block, "ped"))
                return true;
            for (int i = 0; i < kBlockCount; ++i)
                if (!std::strcmp(block, kBlocks[i]))
                    return g_blockLoaded[i];
            return false;
        }

        uint32_t g_anims = 0, g_lines = 0;
        // an animation of the game's on a ped (a block not loaded yet: a stand-in from the always-loaded "ped" block)
        void playAnim(uint32_t ped, const Anim &a, bool loop, int ms, int delayMs = 0)
        {
            const Anim use = blockReady(a.block) ? a : Anim{loop ? "IDLE_chat" : "endchat_03", "ped"};
            ++g_anims;
            job(kOpPlayAnim, {Arg::integer((int32_t)ped), Arg::text(use.name), Arg::text(!std::strcmp(use.block, "ped") ? "PED" : use.block), Arg::real(4.0f),
                              Arg::integer(loop ? 1 : 0), Arg::integer(0), Arg::integer(0), Arg::integer(0), Arg::integer(ms)},
                ped, nullptr, delayMs);
        }
        // a partial (upper-body) animation over whatever the ped does: walking, jogging
        void playPartial(uint32_t ped, const Anim &a, int ms)
        {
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
        void faceTo(uint32_t ped, float fromX, float fromY, float tx, float ty)
        {
            float deg = std::atan2(-(tx - fromX), ty - fromY) * 57.29578f;
            if (deg < 0)
                deg += 360.0f;
            job(kOpSetHeading, {Arg::integer((int32_t)ped), Arg::real(deg)}, ped);
        }

        // ---- the emotes on a CJ (this game's own or a puppet) ----------------------------------------------------------
        void playEmote(uint32_t ped, Emote e, int variant, bool car)
        {
            const EmoteDef &d = def(e);
            if (car)
                return sayLine(ped, d.sayCar, -1);
            const Anim &a = d.anims[variant % variantCount(e)];
            if (a.name)
                playAnim(ped, a, d.loop, d.ms);
            if (e == kPointLaugh) // point, then laugh
                playAnim(ped, d.anims[1], false, 1800, 1400);
            sayLine(ped, d.sayFoot, e == kSurrender ? -1 : say::kInsultMale, e == kDance ? -1 : 150);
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
        };
        std::map<uint32_t, Managed> g_managed; // ped handle (this game's) -> what it does
        uint32_t g_reactions = 0, g_wanted = 0, g_punchHits = 0;
        int64_t g_warToastAt = 0;
        Rules g_rules;
        std::vector<Decision> g_toSend;    // this game's decisions, to send
        int64_t g_talkTickAt[kMaxPlayers] = {};

        void letGo(uint32_t h, const Managed &m)
        {
            if (!pedLive(h))
                return;
            if (m.camera)
                job(kOpRemoveWeapon, {Arg::integer((int32_t)h), Arg::integer(kCameraWeapon)}, h);
            if (m.reaction != rFlee && m.reaction != rTalkBack)
                job(kOpClearTasks, {Arg::integer((int32_t)h)}, h); // back to what it was doing (a copy: the owner's movement again)
            if (m.own)
                g_rules.ended(m.id);
        }

        const Anim kWatch = {"lkup_loop", "ON_LOOKERS"}, kPointAnim = {"lkup_point", "ON_LOOKERS"}, kLaugh = {"Laugh_01", "RAPPING"};
        const Anim kAngry = {"riot_angry", "RIOT"}, kInsultAnim = {"fucku", "ped"}, kFlinch = {"EV_step", "ped"}, kWaveAnim = {"wave_loop", "ON_LOOKERS"};
        const Anim kPunch = {"FightA_1", "ped"};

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
            m.reaction = d.reaction, m.own = own, m.player = d.player, m.owner = owner, m.id = d.ped;
            m.until = now + reactionMs(d.reaction), m.nextAt = now + 1500;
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
                playAnim(h, kWatch, true, 6000);
                if (kind == kGang)
                    sayLine(h, say::kEyeingPlayer, -1, 400);
                break;
            case rRate:
            {
                static const int lines[] = {say::kDanceNot, say::kDanceLow, say::kDanceMed, say::kDanceHigh};
                playAnim(h, kWatch, true, 5000);
                sayLine(h, lines[v & 3], say::kShocked, 300 + 200 * (v & 3));
                break;
            }
            case rCheer:
                playAnim(h, def(kCheer).anims[v % variantCount(kCheer)], true, 7000);
                sayLine(h, say::kBoxingCheer, say::kGangbangYes, 300 + 150 * (v % 5));
                break;
            case rJoinDance:
                playAnim(h, def(kDance).anims[v % variantCount(kDance)], true, 8000, 200 * (v % 4));
                if (kind == kGang && v % 2)
                    sayLine(h, say::kGangbangYes, -1, 600);
                break;
            case rFilm:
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
                const float ang = (float)(mix(d.ped, (uint32_t)d.player) % 360u) * 0.0174533f, dist = 4.0f + (float)(v % 4);
                const float sx = tp[0] + std::cos(ang) * dist, sy = tp[1] + std::sin(ang) * dist;
                if (own)
                    job(kOpGoStraight, {Arg::integer((int32_t)h), Arg::real(sx), Arg::real(sy), Arg::real(tp[2]), Arg::integer(4), Arg::integer(6000)}, h);
                m.nextAt = now + 3500; // then cheer (frame: managedFrame)
                break;
            }
            case rLaugh:
                playAnim(h, kLaugh, false, 2500);
                if (v % 2)
                    sayLine(h, fem ? say::kInsultFemale : say::kInsultMale, say::kShocked, 500);
                break;
            case rInsult:
                playAnim(h, v % 2 ? kInsultAnim : kAngry, false, 2500);
                sayLine(h, fem ? say::kInsultFemale : say::kInsultMale, say::kInsultMale, 200);
                break;
            case rFlee:
                if (own)
                    job(kOpFleePoint, {Arg::integer((int32_t)h), Arg::real(tp[0]), Arg::real(tp[1]), Arg::real(tp[2]), Arg::real(40.0f), Arg::integer(10000)}, h);
                sayLine(h, v % 2 ? say::kPainPanic : say::kShocked, say::kShocked);
                break;
            case rAngry:
                playAnim(h, kAngry, false, 3000);
                sayLine(h, say::kEyeingThreat, say::kInsultMale, 200);
                break;
            case rBrawl:
            case rGangWar:
                if (own && target)
                    job(kOpKillCharOnFoot, {Arg::integer((int32_t)h), Arg::integer((int32_t)target)}, h);
                sayLine(h, d.reaction == rGangWar && v % 2 ? say::kEyeingThreat : say::kFight, say::kInsultMale, 100 + 250 * (v % 3));
                if (d.reaction == rGangWar && d.player == ownerId(s) && now - g_warToastAt > 8000)
                {
                    g_warToastAt = now;
                    trainer::showToast("GANG WAR! You flipped off the wrong crew.", 4.0f);
                }
                break;
            case rDanceOff:
                // a challenger steps up and dances back; round 0 is the challenge itself
                playAnim(h, def(kDance).anims[(v + d.ped) % variantCount(kDance)], true, 6000, 400);
                if (v == 0)
                {
                    sayLine(h, kind == kGang ? say::kGangbangYes : say::kDanceLow, say::kEyeingPlayer, 200);
                    if (d.player == ownerId(s))
                        trainer::showToast(sa_str::fmt<96>("DANCE-OFF! Someone steps up. Keep dancing: %d more rounds.", kDuelRounds), 4.0f);
                }
                else if (d.player == ownerId(s))
                    trainer::showToast(sa_str::fmt<48>("Dance-off: round %d of %d", v, kDuelRounds));
                break;
            case rDanceWin:
                playAnim(h, kLaugh, false, 2500);
                sayLine(h, say::kDanceNot, fem ? say::kInsultFemale : say::kInsultMale, 200);
                if (d.player == ownerId(s))
                    trainer::showToast("You lost the dance-off. They are laughing at you.", 4.0f);
                break;
            case rDanceLose:
                playAnim(h, kind == kGang ? kAngry : def(kCheer).anims[v % variantCount(kCheer)], false, 3000);
                sayLine(h, kind == kGang ? say::kEyeingThreat : say::kDanceHigh, say::kDanceHigh, 200);
                if (d.player == ownerId(s))
                    trainer::showToast((v >= 2 ? std::string("Your crew carried it: ") : std::string()) + "You won the dance-off!", 4.0f);
                break;
            case rCopWarn:
                playAnim(h, kPointAnim, false, 2500);
                sayLine(h, say::kEyeingPlayer, say::kArrest, 200);
                break;
            case rCopChase:
                sayLine(h, say::kChaseFoot, say::kArrest);
                if (d.player == ownerId(s) && wantedLevel() < 3) // this game's CJ: the police are after him
                {
                    job(kOpAlterWantedNoDrop, {Arg::integer(0), Arg::integer(std::min(3, wantedLevel() + 1))}, 0);
                    ++g_wanted;
                    trainer::showToast("You pushed it too far: the cops are after you!");
                }
                break;
            case rCopArrest:
                playAnim(h, kPointAnim, false, 3000);
                sayLine(h, (v & 3) >= 3 ? say::kSurrounded : say::kArrest, say::kArrest, 300);
                break;
            case rFlinch:
                playAnim(h, kFlinch, false, 1200);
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
            default:
                break;
            }
        }

        // a few times a second: reactions that run on (a gathering crowd cheers once there; a brawling copy throws punches at
        // its target when close; this game's CJ takes the punches a copy lands); the ones that are over are let go
        void managedFrame(const Snapshot &s, int64_t now)
        {
            const uint32_t cj = myCj();
            float me[3] = {0, 0, 0};
            pedPos(cj, me);
            for (auto it = g_managed.begin(); it != g_managed.end();)
            {
                const uint32_t h = it->first;
                Managed &m = it->second;
                if (!pedLive(h))
                {
                    if (m.own)
                        g_rules.ended(m.id);
                    it = g_managed.erase(it);
                    continue;
                }
                const uint32_t target = playerPed(s, m.player), tent = pedEntity(target), ent = pedEntity(h);
                float tp[3] = {0, 0, 0}, at[3] = {0, 0, 0};
                const bool haveTarget = tent && pedPos(tent, tp);
                pedPos(ent, at);
                bool over = now >= m.until;
                if ((m.reaction == rBrawl || m.reaction == rGangWar) && (!haveTarget || dist2(at[0], at[1], tp[0], tp[1]) > 35.0f * 35.0f || sa_guest::rdf(tent + kPedHealth) <= 0.0f))
                    over = true; // its target is far away or down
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
                    else if ((m.reaction == rBrawl || m.reaction == rGangWar) && !m.own && haveTarget && dist2(at[0], at[1], tp[0], tp[1]) < 1.6f * 1.6f)
                    {
                        // a copy throws a punch at its target; this game's own CJ feels it (the owner's real ped hits the puppet)
                        faceTo(h, at[0], at[1], tp[0], tp[1]);
                        playAnim(h, kPunch, false, 800);
                        if (target == pedHandle(cj) && !inVehicle(cj))
                        {
                            const float hp = sa_guest::rdf(cj + kPedHealth);
                            if (hp > 10.0f)
                                sa_guest::writeIn(const_cast<uint8_t *>(trainer::guestRam()), cj + kPedHealth, hp - 4.0f), ++g_punchHits;
                        }
                    }
                }
                ++it;
            }
        }

        // ---- deciding for this game's own peds, and sending it -------------------------------------------------------
        void decideAndApply(const Snapshot &s, const Event &ev)
        {
            std::vector<PedView> peds;
            ownPeds(ev.x, ev.y, peds);
            std::vector<Decision> ds;
            g_rules.onEmote(ev, peds, ds);
            for (const Decision &d : ds)
            {
                for (const PedView &p : peds)
                    if (p.id == d.ped)
                        apply(s, p.handle, true, ownerId(s), d);
                g_toSend.push_back(d);
            }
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

        // ---- this game's player --------------------------------------------------------------------------------------
        bool g_menuOpen = false, g_talk = false, g_keyWas[16] = {};
        int64_t g_menuUntil = 0, g_talkGestureAt = 0, g_talkLineAt = 0, g_remoteTalkAt[kMaxPlayers] = {}, g_remoteLineAt[kMaxPlayers] = {};
        int g_last = kDance, g_talkStep = 0;
        uint32_t g_fired = 0, g_menuOpens = 0;
        std::atomic<int> g_testDo{0}, g_testTalk{-1};

        void showMenu(bool car)
        {
            std::string t = "Emotes (G again: repeat)\n";
            for (int e = 1; e < kEmoteCount; ++e)
            {
                if (car && (!def(e).inCar || e == 2))
                    continue;
                t += sa_str::fmt<64>("%d  %s\n", e, def(e).name);
            }
            t += std::string(platform::keyName(g_talkKey.load())) + "  Talk " + (g_talk ? "(on)" : "(off)");
            luahud::scriptHudModel().say(kHudName, luahud::Message::Help, t, (uint64_t)sa_clock::nowMs(), 4000);
        }
        void closeMenu()
        {
            if (g_menuOpen)
                luahud::scriptHudModel().clearMessages(kHudName);
            g_menuOpen = false;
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
            g_last = e;
            ++g_fired;
            const uint32_t seed = mix((uint32_t)now, (uint32_t)(ownerId(s) + 1) * 7919u + g_fired);
            const int variant = (int)(seed % 7u);
            wantBlocks(now);
            playEmote(h, e, variant, car);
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

        bool edge(int slot, int key)
        {
            const bool down = key > 0 && ps2control::keyDown(key) && modscript::keysForGame(key);
            const bool was = g_keyWas[slot];
            g_keyWas[slot] = down;
            return down && !was;
        }

        void input(Snapshot &s, int64_t now)
        {
            const bool car = inVehicle(myCj());
            if (edge(0, g_menuKey.load()))
            {
                if (g_menuOpen && now < g_menuUntil)
                {
                    closeMenu();
                    fire(s, (Emote)g_last, now);
                }
                else
                {
                    g_menuOpen = true, g_menuUntil = now + 4000, ++g_menuOpens;
                    showMenu(car);
                    wantBlocks(now); // ready by the time a number is pressed
                }
            }
            if (g_menuOpen)
            {
                if (now >= g_menuUntil)
                    closeMenu();
                else
                    for (int e = 1; e < kEmoteCount; ++e)
                        if (edge(1 + e, platform::KEY_ZERO + e) && !(car && e == 2))
                        {
                            closeMenu();
                            fire(s, (Emote)e, now);
                            break;
                        }
            }
            else
                for (int e = 1; e < kEmoteCount; ++e) // keep the edges current
                    edge(1 + e, platform::KEY_ZERO + e);
            if (edge(10, g_talkKey.load()))
                setTalk(s, !g_talk);
        }

        // talking: gestures over the walk and a line now and then, on this game's CJ and on the puppets of the ones who talk
        void talkFrame(Snapshot &s, int64_t now)
        {
            const uint32_t cj = myCj(), h = pedHandle(cj);
            if (g_talk && inVehicle(cj))
                setTalk(s, false);
            bool anyone = g_talk;
            if (g_talk && h)
            {
                wantBlocks(now);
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
                anyone = true;
                const uint32_t ph = playerPed(s, id), pe = pedEntity(ph);
                float pp[3];
                if (!pe || !pedPos(pe, pp))
                    continue;
                if (!mine)
                {
                    wantBlocks(now);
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
            (void)anyone;
        }

        void cleanupAll()
        {
            for (const auto &m : g_managed)
                letGo(m.first, m.second);
            g_managed.clear();
            g_rules.clear();
            g_toSend.clear();
            closeMenu();
            g_talk = false;
            releaseBlocks();
        }

        bool g_wasActive = false;
        uint32_t g_frame = 0;
        int64_t g_managedAt = 0;

        void frame()
        {
            ++g_frame;
            if (g_frame % 30 == 1)
                readSettings();
            const bool on = g_on.load();
            const bool safe = trainer::playerReady() && sa_overlays::activeName() != "cutscene.nm" && !trainer::locksGame();
            if (!on || !safe)
            {
                if (g_wasActive && !on) // switched off: let everything go
                {
                    cleanupAll();
                    std::lock_guard<std::mutex> lock(g_mu);
                    g_s.events.clear(), g_s.reacts.clear(), g_s.talkMine = false, g_s.out.clear();
                }
                if (!on)
                    g_wasActive = false;
                if (on && !safe)
                    closeMenu();
                if (!g_jobs.empty() && (on ? safe : true))
                    drainJobs();
                return;
            }
            g_wasActive = true;
            Snapshot s;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                s.online = g_s.online && msNow() - g_s.tickAt < 1000, s.myId = s.online ? g_s.myId : -1;
                std::copy(std::begin(g_s.players), std::end(g_s.players), s.players);
                s.events.swap(g_s.events);
                s.reacts.swap(g_s.reacts);
                const int64_t now = msNow();
                for (int i = 0; i < kMaxPlayers; ++i)
                {
                    if (g_s.talking[i] && now - g_s.talkHeard[i] > 3 * kTalkEveryMs)
                        g_s.talking[i] = false; // its talk messages stopped
                    s.talking[i] = g_s.talking[i];
                }
            }
            const int64_t now = msNow();
            input(s, now);
            if (const int e = g_testDo.exchange(0); e > 0)
                fire(s, (Emote)e, now);
            if (const int t = g_testTalk.exchange(-1); t >= 0)
                setTalk(s, t == 1);
            // the others' emotes: played on their puppets, and this game's people react
            for (In &in : s.events)
            {
                in.ev.ms = now;
                wantBlocks(now);
                if (const uint32_t ph = playerPed(s, in.from))
                    playEmote(ph, in.ev.emote, (int)(in.ev.seed >> 24), in.ev.inCar || inVehicle(pedEntity(ph)));
                decideAndApply(s, in.ev);
            }
            // the other owners' reactions, on this game's copies of their people
            for (const ReactIn &r : s.reacts)
            {
                if (r.rec.reaction == rNone || r.rec.reaction >= rReactionCount)
                    continue;
                const uint32_t h = networld::copyHandle(r.owner, r.rec.ped);
                if (!h || !pedLive(h))
                    continue;
                wantBlocks(now);
                Decision d{r.rec.ped, (Reaction)r.rec.reaction, (int)r.rec.player, r.rec.variant, false};
                apply(s, h, false, r.owner, d);
            }
            talkFrame(s, now);
            if (now >= g_managedAt)
                g_managedAt = now + 250, managedFrame(s, now);
            sendDecisions(s);
            if (g_blockAsked && g_managed.empty() && !g_talk && now - g_lastNeedMs > 60000)
                releaseBlocks();
            drainJobs();
        }

        std::string statusText()
        {
            std::lock_guard<std::mutex> lock(g_mu);
            std::string out = sa_str::fmt<512>(
                "ok on=%d force=%d online=%d me=%d talk=%d fired=%u menu_opens=%u sent_emotes=%u heard_emotes=%u sent_reacts=%u heard_reacts=%u reactions=%u "
                "managed=%zu rules_peds=%zu anims=%u lines=%u wanted=%u punch_hits=%u jobs=%zu blocks=%d%d%d%d%d camera=%d",
                g_on.load() ? 1 : 0, g_force.load(), g_s.online ? 1 : 0, g_s.myId, g_talk ? 1 : 0, g_fired, g_menuOpens, g_s.sentEmotes, g_s.heardEmotes,
                g_s.sentReacts, g_s.heardReacts, g_reactions, g_managed.size(), g_rules.pedCount(), g_anims, g_lines, g_wanted, g_punchHits, g_jobs.size(),
                g_blockLoaded[0], g_blockLoaded[1], g_blockLoaded[2], g_blockLoaded[3], g_blockLoaded[4], g_cameraLoaded ? 1 : 0);
            for (int i = 0; i < kMaxPlayers; ++i)
                if (g_s.talking[i])
                    out += sa_str::fmt<32>(" talking=%d", i);
            for (int i = 0; i < kMaxPlayers; ++i)
            {
                uint16_t ped;
                int rounds;
                if (g_rules.duelOf(i, ped, rounds))
                    out += sa_str::fmt<48>(" duel=%d:%04x:%d", i, ped, rounds);
            }
            return out;
        }
        std::string pedsText()
        {
            static const char *names[] = {"-", "glance", "watch", "rate", "cheer", "dance", "film", "gather", "laugh", "insult", "flee",
                                          "angry", "brawl", "copwarn", "copchase", "arrest", "flinch", "waveback", "talkback",
                                          "danceoff", "dancewin", "dancelose", "gangwar"};
            std::string out = sa_str::fmt<64>("ok %zu", g_managed.size());
            const int64_t now = msNow();
            for (const auto &m : g_managed)
                out += sa_str::fmt<96>(" | %04x %s %s owner=%d id=%04x player=%d left_ms=%d", m.first, names[std::min<int>(m.second.reaction, rReactionCount - 1)],
                                       m.second.own ? "own" : "copy", m.second.owner, m.second.id, m.second.player, (int)(m.second.until - now));
            return out;
        }
    }

    void registerSettings()
    {
        const settings::Rows rows{"Gameplay", "Online co-op"};
        rows.toggle("coop.emotes", "Emotes NPCs react to",
                    "Quick emotes (dance, wave, taunt, talk...) that people around react to, shared with your co-op friends. G opens the list, N talks.", 0,
                    "SA_EMOTES");
        for (int i = 0; i < 2; ++i)
        {
            settings::Spec s = rows.spec(i ? "coop.emote_talk_key" : "coop.emote_menu_key", i ? "Talk on / off" : "Emote list",
                                         i ? "Emotes: CJ chats with his hands while he walks, until you press it again." : "Emotes: opens the list; a number key fires one, this key again repeats the last.",
                                         settings::Type::Key, i ? platform::KEY_N : platform::KEY_G);
            s.optional = true;
            settings::add(s);
        }
    }

    void install()
    {
        trainer::addFrameCallback(frame);
        ps2control::addCommand("emotes", [](const std::string &args, ps2control::Reply reply) {
            char verb[16] = {}, a1[24] = {};
            std::sscanf(args.c_str(), "%15s %23s", verb, a1);
            const std::string v = verb, a = a1;
            if (v == "force") // tests: on / off whatever the setting, auto: the setting again
            {
                g_force.store(a == "on" ? 1 : a == "off" ? 0 : -1);
                readSettings();
                return reply(sa_str::fmt<32>("ok force=%d on=%d", g_force.load(), g_on.load() ? 1 : 0));
            }
            if (v == "do") // emotes do NAME|N: as if picked from the list
            {
                int e = std::atoi(a1);
                for (int i = 1; i < kEmoteCount && e <= 0; ++i)
                {
                    std::string n = def(i).name, w = a;
                    for (char &c : n)
                        c = (char)std::tolower((unsigned char)c);
                    for (char &c : w)
                        c = (char)std::tolower((unsigned char)c);
                    if (!w.empty() && n.compare(0, w.size(), w) == 0)
                        e = i;
                }
                if (e <= 0 || e >= kEmoteCount)
                    return reply("error usage: emotes do dance|surrender|wave|taunt|point|punch|cheer|1..7");
                if (!g_on.load())
                    return reply("error the mod is off (coop.emotes, or emotes force on)");
                g_testDo.store(e);
                return reply(sa_str::fmt<64>("ok %s", def(e).name));
            }
            if (v == "talk")
            {
                g_testTalk.store(a == "off" ? 0 : 1);
                return reply("ok");
            }
            if (v == "peds")
            {
                if (!trainer::postGuest([reply](uint32_t, uint32_t, int) {
                        reply(pedsText());
                        return trainer::GuestStep{};
                    }))
                    reply("error the game is not ready");
                return;
            }
            if (v.empty() || v == "status")
            {
                if (!trainer::postGuest([reply](uint32_t, uint32_t, int) { // the rules and the reacting peds are the game thread's
                        reply(statusText());
                        return trainer::GuestStep{};
                    }))
                    reply("error the game is not ready");
                return;
            }
            reply("error usage: emotes [status] | do NAME|N | talk on|off | force on|off|auto | peds");
        });
    }
}

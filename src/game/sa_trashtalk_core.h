// [sa] CJ Trash Talk, the part without the game (header-only; tests/trashtalk/check.cpp, python3 tools/trashtalk_check.py).
//
// The wire format of the co-op message type 12 (sa_net.cpp), the host's referee (who is feuding with whom, the heat, when talk
// turns into a fistfight, who is out, who won) and the choices every game must make the same way (which line, which gesture,
// which bystander cheers, films or runs). The game side (taunts played on the peds, the crowd, the ring) is sa_trashtalk.cpp.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace gtasa::trashtalk
{
    constexpr int kMaxPlayers = 10;     // the co-op seats (sa_net.cpp)
    constexpr int kMaxBrawls = 4;

    // ---- the wire: the body of a co-op message of type 12 (after its 8-byte header) --------------------------------------
    enum Sub : uint8_t
    {
        kRequest = 1, // a player -> the host: "I taunt `to`" (kHypeTarget: "I hype the crowd of the fight I stand by")
        kTaunt = 2,   // the host -> everyone: a taunt that counted (played on every game)
        kStatus = 3,  // the host -> everyone, twice a second while the host has the mod on: the settings and every brawl
    };
#pragma pack(push, 1)
    constexpr uint8_t kHypeTarget = 0xFF; // a request's / taunt's `to` for a hype: a CJ outside the ring pumping up the crowd
    struct RequestMsg
    {
        uint8_t sub, to;
    };
    struct TauntMsg
    {
        uint8_t sub;
        uint8_t from, to, heat, line, gesture; // a hype: to = kHypeTarget, heat = the crowd's hype
        uint16_t brawl;
        uint32_t seq;
    };
    struct BrawlWire
    {
        uint16_t id;
        uint8_t phase, heat;
        uint16_t members, out; // bit per player id
        int8_t winner;         // Over: the player who won, -1 none (a draw, or the talk fizzled out)
        uint8_t reason;        // Over: an EndReason
        float cx, cy, cz;      // the middle of it (fixed once the fight starts: the ring)
        uint32_t seed;         // the bystanders' roles
        uint16_t msLeft;       // Fight: time left; Over: until it is gone
        uint8_t hype, reserved; // how pumped the crowd is (0..kMaxHype): the CJs outside the ring hyping it
    };
    struct StatusHead
    {
        uint8_t sub, on, heatToFight, crowd; // crowd: 0 off, 1 small, 2 rowdy
        uint8_t fightSeconds, count, reserved[2];
    };
#pragma pack(pop)
    static_assert(sizeof(RequestMsg) == 2 && sizeof(TauntMsg) == 12 && sizeof(BrawlWire) == 30 && sizeof(StatusHead) == 8, "wire sizes");

    enum Phase : uint8_t { kTalking = 1, kFight = 2, kOver = 3 };
    enum EndReason : uint8_t { kNone = 0, kFizzled = 1, kKnockedOut = 2, kTimeUp = 3, kEveryoneLeft = 4 };

    struct Params
    {
        int heatToFight = 4;   // taunts back and forth before the fight (2..6)
        int fightSeconds = 60; // a fight's longest (20..120)
        int crowd = 2;         // 0 off, 1 small, 2 rowdy
    };

    // ---- what every game picks the same way --------------------------------------------------------------------------
    inline uint32_t mixSeed(uint32_t a, uint32_t b)
    {
        uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u + (a << 6) + (a >> 2));
        h ^= h >> 16, h *= 0x85EBCA6Bu, h ^= h >> 13, h *= 0xC2B2AE35u, h ^= h >> 16;
        return h;
    }

    // Speech contexts (the game's global speech contexts, CTX_GLOBAL_*; SET_CHAR_SAY_CONTEXT 0x0947). A CJ says his own version.
    constexpr int kSayInsult = 110;  // GENERIC_INSULT_MALE
    constexpr int kSayFight = 89;    // FIGHT
    constexpr int kSayCheer = 321;   // BOXING_CHEER
    constexpr int kSayShocked = 181; // SHOCKED
    constexpr int kSayPanic = 347;   // PAIN_PANIC
    constexpr int kSayHurt = 349;    // PAIN_CJ_BOXING
    constexpr int kSayWon = 258;     // ENEMY_GANG_WASTED (gloating)
    constexpr int kSayRun = 178;     // RUN_FROM_FIGHT
    // a taunt's line: the "I don't like your ..." lines first (car, clothes, hair, body, shoes, smell, tattoo), insults, fight talk
    constexpr int kTauntLines[] = {49, 50, 51, 52, 53, 48, 54, 110, 110, 87, 20, 89, 164};
    constexpr int kTauntLineCount = (int)(sizeof(kTauntLines) / sizeof(kTauntLines[0]));

    struct Anim
    {
        const char *name, *block; // block "ped" is always loaded
    };
    // dup-ok: a table of the game's animation names, not code
    // gestures by heat: 1 a dismissive wave, 2 gang talk, 3 in your face, 4+ the finger and the chest bump
    constexpr Anim kGestures[] = {
        {"endchat_03", "ped"},          {"IDLE_chat", "ped"},             {"prtial_gngtlkA", "GANGS"}, {"prtial_gngtlkD", "GANGS"},
        {"prtial_gngtlkH", "GANGS"},    {"riot_challenge", "RIOT"},       {"riot_angry", "RIOT"},      {"riot_angry_B", "RIOT"},
        {"fucku", "ped"},               {"riot_fuku", "RIOT"},
    };
    constexpr int kGestureCount = (int)(sizeof(kGestures) / sizeof(kGestures[0]));
    inline int gestureFor(int heat, uint32_t rnd) // two gestures a step: 1 -> 0..1, 2 -> 2..3 ...
    {
        const int base = std::clamp(heat - 1, 0, 4) * 2;
        return std::min(kGestureCount - 1, base + (int)(rnd % 2u));
    }
    constexpr Anim kCheers[] = {{"riot_chant", "RIOT"}, {"riot_shout", "RIOT"}, {"riot_punches", "RIOT"}, {"shout_01", "ON_LOOKERS"}, {"shout_02", "ON_LOOKERS"}, {"pointup_shout", "ON_LOOKERS"}};
    constexpr Anim kWatch = {"lkup_loop", "ON_LOOKERS"};
    constexpr Anim kWin = {"riot_challenge", "RIOT"};
    constexpr Anim kLose = {"riot_angry", "RIOT"};

    enum Role : uint8_t { kIgnore = 0, kCheer = 1, kFilm = 2, kFlee = 3 };
    // A bystander's part in a brawl: the same on every game, from the brawl's seed and the id the bystander's owner shares it by.
    // crowd 0: nobody; 1: fewer join in; rowdy: most of them. More CJs in it: fewer run, more cheer.
    inline Role roleOf(uint32_t seed, int owner, uint16_t id, int crowd, int fighters)
    {
        if (crowd <= 0)
            return kIgnore;
        const uint32_t r = mixSeed(seed, (uint32_t)owner << 16 | id) % 100u;
        const uint32_t flee = (uint32_t)std::max(6, 22 - 4 * fighters), film = 18;
        const uint32_t ignore = crowd == 1 ? 45u : 10u;
        if (r < flee)
            return kFlee;
        if (r < flee + film)
            return kFilm;
        if (r < 100u - ignore)
            return kCheer;
        return kIgnore;
    }
    inline const Anim &cheerOf(uint32_t seed, int owner, uint16_t id)
    {
        return kCheers[mixSeed(seed ^ 0xC4EEu, (uint32_t)owner << 16 | id) % (sizeof(kCheers) / sizeof(kCheers[0]))];
    }
    // where a bystander stands around the ring (angle in radians, distance from the middle)
    inline void ringSpot(uint32_t seed, int owner, uint16_t id, float &angle, float &dist)
    {
        const uint32_t h = mixSeed(seed ^ 0x5107u, (uint32_t)owner << 16 | id);
        angle = (float)(h % 3600u) * (6.2831853f / 3600.0f);
        dist = 6.0f + (float)((h >> 12) % 25u) * 0.1f;
    }
    constexpr int kMaxHype = 5;
    // how many bystanders a brawl draws: a few while the talk heats up, a crowd for the fight, bigger with every CJ in it and
    // with every hype from the ringside
    inline int crowdSize(int phase, int heat, int fighters, int crowd, int hype = 0)
    {
        if (crowd <= 0)
            return 0;
        int n = phase == kTalking ? 1 + heat : 4 + 3 * fighters + 2 * hype;
        if (crowd == 1)
            n = (n + 1) / 2;
        return std::clamp(n, 0, 18);
    }
    // ms between two crowd shouts: louder (more often) with more CJs in it and more hype
    inline int shoutEveryMs(int phase, int fighters, int hype = 0)
    {
        const int base = phase == kFight ? 2400 : 4500;
        return std::max(350, base / std::max(1, fighters - 1) / (1 + hype));
    }

    // ---- the host's referee ----------------------------------------------------------------------------------------------
    struct PlayerView
    {
        bool active = false, onFoot = false;
        float x = 0, y = 0, z = 0, health = 0;
    };

    constexpr float kTauntRange = 8.0f;     // metres between the two CJs
    constexpr float kRingRadius = 8.0f;     // the fighters are kept this near the middle
    constexpr float kJoinRange = kRingRadius + 2.0f; // a CJ this near a fight's middle (in the ring) jumps in with a taunt
    constexpr float kHypeRange = 25.0f;     // outside the ring but this near: a taunt key press hypes the crowd instead
    constexpr int kHypeDecayMs = 6000;      // the crowd calms down one step this long after the last hype
    constexpr float kFledRange = 30.0f;     // farther than this from the ring: out (ran off, drove off)
    constexpr int kCooldownMs = 1200;       // one counted taunt per player per this
    constexpr int kTalkTimeoutMs = 25000;   // talk with no taunt for this long fizzles out
    constexpr int kOverMs = 8000;           // the end is shown this long
    constexpr float kOutDamage = 40.0f;     // health lost in the fight that puts a CJ out
    constexpr float kOutHealth = 15.0f;     // or health under this

    struct Brawl
    {
        uint16_t id = 0;
        Phase phase = kTalking;
        int heat = 0;
        uint16_t members = 0, out = 0;
        int lastTaunter = -1;
        int winner = -1;
        EndReason reason = kNone;
        float cx = 0, cy = 0, cz = 0;
        uint32_t seed = 0;
        int64_t lastTauntMs = 0, fightStartMs = 0, overAtMs = 0;
        float startHealth[kMaxPlayers] = {};
        int hype = 0;
        int64_t hypeAtMs = 0;
    };

    inline int bitCount(uint16_t m)
    {
        int n = 0;
        for (; m; m &= (uint16_t)(m - 1))
            ++n;
        return n;
    }

    class Referee
    {
    public:
        Params params;

        // a player's taunt: true and `out` filled when it counts (the caller sends it to everyone and plays it)
        bool taunt(int from, int to, int64_t nowMs, const PlayerView (&pl)[kMaxPlayers], TauntMsg &out)
        {
            if (from < 0 || to < 0 || from >= kMaxPlayers || to >= kMaxPlayers || from == to)
                return false;
            const PlayerView &a = pl[from], &b = pl[to];
            if (!a.active || !b.active || !a.onFoot || !b.onFoot || dist2(a, b) > kTauntRange * kTauntRange)
                return false;
            if (nowMs - m_lastTaunt[from] < kCooldownMs)
                return false;
            Brawl *br = find(from), *other = find(to);
            if (!br)
                br = other;
            else if (other && other != br)
                return false; // the two are in different brawls: one at a time
            if (br && br->phase == kFight)
            {
                // a fighter keeps talking: flavour only; someone at the ringside taunting a fighter: jumps in
                const uint16_t bit = (uint16_t)(1u << from), tbit = (uint16_t)(1u << to);
                if (!(br->members & tbit) || (br->out & (bit | tbit)))
                    return false;
                if (!(br->members & bit))
                {
                    if (dist2c(a, *br) > kJoinRange * kJoinRange)
                        return false;
                    br->members |= bit, br->startHealth[from] = a.health;
                }
            }
            else if (!br)
            {
                if ((int)m_brawls.size() >= kMaxBrawls)
                    return false;
                Brawl nb;
                nb.id = ++m_nextId ? m_nextId : ++m_nextId;
                nb.seed = nextRand();
                nb.members = (uint16_t)(1u << from | 1u << to);
                m_brawls.push_back(nb);
                br = &m_brawls.back();
                br->heat = 1;
            }
            else
            {
                const bool newcomer = !(br->members & (1u << from));
                br->members |= (uint16_t)(1u << from | 1u << to);
                if (newcomer)
                    br->heat += 2; // a pile-on heats it up faster
                else if (from != br->lastTaunter)
                    br->heat += 1; // a comeback
                // the same CJ again and again: no hotter
            }
            br->lastTaunter = from;
            br->lastTauntMs = nowMs;
            m_lastTaunt[from] = nowMs;
            if (br->phase == kTalking)
            {
                centre(*br, pl);
                if (br->heat >= params.heatToFight)
                    startFight(*br, nowMs, pl);
            }
            out.sub = kTaunt, out.from = (uint8_t)from, out.to = (uint8_t)to;
            out.heat = (uint8_t)std::min(br->heat, 255);
            const uint32_t r = nextRand();
            out.line = (uint8_t)(r % (uint32_t)kTauntLineCount);
            out.gesture = (uint8_t)gestureFor(br->heat, r >> 8);
            out.brawl = br->id;
            out.seq = ++m_seq;
            return true;
        }

        // a CJ outside the ring (not fighting, or already out) pumps up the crowd of the fight they stand by: true and `out` filled
        // when it counts (out.to = kHypeTarget, out.heat = the hype now)
        bool hype(int from, int64_t nowMs, const PlayerView (&pl)[kMaxPlayers], TauntMsg &out)
        {
            if (from < 0 || from >= kMaxPlayers || !pl[from].active || !pl[from].onFoot || nowMs - m_lastTaunt[from] < kCooldownMs)
                return false;
            Brawl *best = nullptr;
            float bestD = kHypeRange * kHypeRange;
            for (Brawl &b : m_brawls)
            {
                const bool fighting = (b.members >> from & 1) && !(b.out >> from & 1);
                const float d = dist2c(pl[from], b);
                if (b.phase == kFight && !fighting && d <= bestD)
                    best = &b, bestD = d;
            }
            if (!best)
                return false;
            best->hype = std::min(best->hype + 1, kMaxHype);
            best->hypeAtMs = nowMs;
            m_lastTaunt[from] = nowMs;
            const uint32_t r = nextRand();
            out.sub = kTaunt, out.from = (uint8_t)from, out.to = kHypeTarget, out.heat = (uint8_t)best->hype;
            out.line = (uint8_t)(r % (sizeof(kCheers) / sizeof(kCheers[0]))); // which cheer the hype man does
            out.gesture = 0;
            out.brawl = best->id;
            out.seq = ++m_seq;
            return true;
        }

        void update(int64_t nowMs, const PlayerView (&pl)[kMaxPlayers])
        {
            for (Brawl &b : m_brawls)
            {
                if (b.hype > 0 && nowMs - b.hypeAtMs >= kHypeDecayMs)
                    --b.hype, b.hypeAtMs = nowMs;
                if (b.phase == kTalking)
                {
                    for (int i = 0; i < kMaxPlayers; ++i)
                        if ((b.members >> i & 1) && !pl[i].active)
                            b.members = (uint16_t)(b.members & ~(1u << i));
                    if (bitCount(b.members) < 2)
                        end(b, nowMs, -1, kEveryoneLeft);
                    else if (nowMs - b.lastTauntMs > kTalkTimeoutMs)
                        end(b, nowMs, -1, kFizzled);
                    else
                        centre(b, pl);
                }
                else if (b.phase == kFight)
                {
                    for (int i = 0; i < kMaxPlayers; ++i)
                    {
                        if (!(b.members >> i & 1) || (b.out >> i & 1))
                            continue;
                        const PlayerView &p = pl[i];
                        if (!p.active || !p.onFoot || p.health < kOutHealth || p.health <= b.startHealth[i] - kOutDamage ||
                            dist2c(p, b) > kFledRange * kFledRange)
                            b.out = (uint16_t)(b.out | 1u << i);
                    }
                    const uint16_t standing = (uint16_t)(b.members & ~b.out);
                    if (bitCount(standing) <= 1)
                        end(b, nowMs, standing ? lowest(standing) : -1, standing ? kKnockedOut : kEveryoneLeft);
                    else if (nowMs - b.fightStartMs >= (int64_t)params.fightSeconds * 1000)
                    {
                        // time: the one who lost the least health wins; a tie is a draw
                        int best = -1;
                        float bestLoss = 1e9f;
                        bool tie = false;
                        for (int i = 0; i < kMaxPlayers; ++i)
                            if (standing >> i & 1)
                            {
                                const float loss = b.startHealth[i] - pl[i].health;
                                if (loss < bestLoss - 0.5f)
                                    best = i, bestLoss = loss, tie = false;
                                else if (std::fabs(loss - bestLoss) <= 0.5f)
                                    tie = true;
                            }
                        end(b, nowMs, tie ? -1 : best, kTimeUp);
                    }
                }
            }
            m_brawls.erase(std::remove_if(m_brawls.begin(), m_brawls.end(), [&](const Brawl &b) { return b.phase == kOver && nowMs >= b.overAtMs; }),
                           m_brawls.end());
        }

        // the status message: head + one BrawlWire per brawl
        std::vector<uint8_t> status(bool on, int64_t nowMs) const
        {
            StatusHead h{};
            h.sub = kStatus, h.on = on ? 1 : 0;
            h.heatToFight = (uint8_t)params.heatToFight, h.crowd = (uint8_t)params.crowd, h.fightSeconds = (uint8_t)params.fightSeconds;
            h.count = (uint8_t)(on ? m_brawls.size() : 0);
            std::vector<uint8_t> out(sizeof h + h.count * sizeof(BrawlWire));
            std::memcpy(out.data(), &h, sizeof h);
            for (size_t i = 0; i < h.count; ++i)
            {
                const Brawl &b = m_brawls[i];
                BrawlWire w{};
                w.id = b.id, w.phase = b.phase, w.heat = (uint8_t)std::min(b.heat, 255);
                w.members = b.members, w.out = b.out, w.winner = (int8_t)b.winner, w.reason = b.reason;
                w.cx = b.cx, w.cy = b.cy, w.cz = b.cz, w.seed = b.seed;
                int64_t left = 0;
                if (b.phase == kFight)
                    left = b.fightStartMs + (int64_t)params.fightSeconds * 1000 - nowMs;
                else if (b.phase == kOver)
                    left = b.overAtMs - nowMs;
                w.msLeft = (uint16_t)std::clamp<int64_t>(left, 0, 65535);
                w.hype = (uint8_t)b.hype;
                std::memcpy(out.data() + sizeof h + i * sizeof w, &w, sizeof w);
            }
            return out;
        }

        const std::vector<Brawl> &brawls() const { return m_brawls; }
        void clear() { m_brawls.clear(); }

    private:
        std::vector<Brawl> m_brawls;
        int64_t m_lastTaunt[kMaxPlayers] = {-100000, -100000, -100000, -100000, -100000, -100000, -100000, -100000, -100000, -100000};
        uint16_t m_nextId = 0;
        uint32_t m_seq = 0, m_rand = 0x2545F491u;

        uint32_t nextRand() { return m_rand = mixSeed(m_rand, m_seq + 0x51u); }
        static float dist2(const PlayerView &a, const PlayerView &b)
        {
            const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
            return dx * dx + dy * dy + dz * dz;
        }
        static float dist2c(const PlayerView &a, const Brawl &b)
        {
            const float dx = a.x - b.cx, dy = a.y - b.cy;
            return dx * dx + dy * dy;
        }
        static int lowest(uint16_t m)
        {
            for (int i = 0; i < kMaxPlayers; ++i)
                if (m >> i & 1)
                    return i;
            return -1;
        }
        Brawl *find(int player)
        {
            for (Brawl &b : m_brawls)
                if (b.phase != kOver && (b.members >> player & 1))
                    return &b;
            return nullptr;
        }
        static void centre(Brawl &b, const PlayerView (&pl)[kMaxPlayers])
        {
            float s[3] = {0, 0, 0};
            int n = 0;
            for (int i = 0; i < kMaxPlayers; ++i)
                if ((b.members >> i & 1) && pl[i].active)
                    s[0] += pl[i].x, s[1] += pl[i].y, s[2] += pl[i].z, ++n;
            if (n)
                b.cx = s[0] / (float)n, b.cy = s[1] / (float)n, b.cz = s[2] / (float)n;
        }
        static void startFight(Brawl &b, int64_t nowMs, const PlayerView (&pl)[kMaxPlayers])
        {
            b.phase = kFight;
            b.fightStartMs = nowMs;
            for (int i = 0; i < kMaxPlayers; ++i)
                b.startHealth[i] = pl[i].health;
        }
        static void end(Brawl &b, int64_t nowMs, int winner, EndReason why)
        {
            b.phase = kOver, b.winner = winner, b.reason = why, b.overAtMs = nowMs + kOverMs;
        }
    };
}

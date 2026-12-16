// [sa] Emotes NPCs react to, the part without the game (header-only; tests/emotes/check.cpp, python3 tools/emotes_check.py).
//
// The wire format of the co-op message type 13 (sa_net.cpp), the emote table, and the rules a ped's owner uses to pick its
// reaction: per ped, from the emote, the ped's kind, the distance, and how many different CJs did the same kind of thing near
// it lately (stacking and escalation). The game side (animations, speech, tasks, the menu) is sa_emotes.cpp; the design and
// why the owner decides: docs/mods/emotes.md.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <vector>

namespace gtasa::emotes
{
    constexpr int kMaxPlayers = 10; // the co-op seats (sa_net.cpp)

    // ---- the emotes ------------------------------------------------------------------------------------------------------
    enum Emote : uint8_t
    {
        kNone = 0,
        kDance = 1,
        kSurrender = 2,
        kWave = 3,
        kTaunt = 4,
        kPointLaugh = 5,
        kFakePunch = 6,
        kCheer = 7,
        kEmoteCount = 8,
        kTalk = 9, // not in the menu: the talk toggle (its own key)
    };

    struct Anim
    {
        const char *name, *block; // block "ped" is always loaded
    };

    // Speech contexts (the game's global speech contexts, CTX_GLOBAL_*; SET_CHAR_SAY_CONTEXT 0x0947)
    namespace say
    {
        constexpr int kChat = 45, kDanceHigh = 70, kDanceLow = 71, kDanceMed = 72, kDanceNot = 73, kDodge = 74, kDuck = 85;
        constexpr int kEyeingThreat = 87, kEyeingPlayer = 88, kFight = 89, kGangbangYes = 107, kHiMale = 108, kHiFemale = 109;
        constexpr int kInsultMale = 110, kInsultFemale = 111, kArrest = 13, kChaseFoot = 43, kCriminalPlead = 69, kCarSingalong = 41;
        constexpr int kAgreeBad = 161, kAgreeGood = 162, kAnsNo = 163, kDismiss = 164, kGreetFem = 165, kGreetMale = 166;
        constexpr int kQuestion = 169, kStateBad = 170, kStateGood = 171, kRunFromFight = 178, kShocked = 181, kSurrounded = 207;
        constexpr int kDriveThroughTaunt = 254, kBoxingCheer = 321, kPainPanic = 347;
    }

    struct EmoteDef
    {
        const char *name;   // for the menu and the control channel
        Anim anims[4];      // variants (null name: fewer)
        bool loop;
        int ms;             // how long it plays
        int sayFoot, sayCar; // the CJ's line (-1: none)
        bool inCar;         // can be done in a vehicle (a line, no animation)
        bool provoke;       // counts as a provocation (gangs, cops)
    };
    // dup-ok: a table of the game's animation names and speech contexts, not code
    inline const EmoteDef &def(int e)
    {
        static const EmoteDef k[] = {
            {"-", {}, false, 0, -1, -1, false, false},
            {"Dance", {{"dnce_M_a", "DANCING"}, {"dnce_M_b", "DANCING"}, {"dnce_M_d", "DANCING"}, {"DAN_Loop_A", "DANCING"}}, true, 6000, -1, say::kCarSingalong, true, false},
            {"Surrender", {{"handsup", "ped"}}, false, 4000, say::kCriminalPlead, -1, false, false},
            {"Wave", {{"wave_loop", "ON_LOOKERS"}}, true, 2600, say::kHiMale, say::kHiMale, true, false},
            {"Taunt", {{"riot_fuku", "RIOT"}, {"fucku", "ped"}, {"riot_challenge", "RIOT"}}, false, 2500, say::kInsultMale, say::kDriveThroughTaunt, true, true},
            {"Point and laugh", {{"point_loop", "ON_LOOKERS"}, {"Laugh_01", "RAPPING"}}, false, 2600, say::kInsultMale, say::kInsultMale, true, true},
            {"Fake punch", {{"FightA_1", "ped"}}, false, 900, say::kFight, -1, false, true},
            {"Cheer", {{"riot_chant", "RIOT"}, {"riot_shout", "RIOT"}, {"Pointup_shout", "ON_LOOKERS"}}, false, 3000, say::kBoxingCheer, say::kBoxingCheer, true, false},
        };
        return k[(e > 0 && e < kEmoteCount) ? e : 0];
    }
    inline int variantCount(int e)
    {
        int n = 0;
        while (n < 4 && def(e).anims[n].name)
            ++n;
        return std::max(1, n);
    }
    // the talk gestures: the gang-talk partial (upper-body) animations, played as a secondary task over walking
    constexpr Anim kTalkAnims[] = {{"prtial_gngtlkA", "GANGS"}, {"prtial_gngtlkB", "GANGS"}, {"prtial_gngtlkC", "GANGS"}, {"prtial_gngtlkD", "GANGS"},
                                   {"prtial_gngtlkE", "GANGS"}, {"prtial_gngtlkF", "GANGS"}, {"prtial_gngtlkG", "GANGS"}, {"prtial_gngtlkH", "GANGS"}};
    constexpr int kTalkAnimCount = 8;
    constexpr int kTalkLines[] = {say::kGreetMale, say::kQuestion, say::kStateGood, say::kChat, say::kAgreeGood, say::kStateBad, say::kDismiss};
    constexpr int kTalkLineCount = 7;
    constexpr int kTalkGestureMs = 3200, kTalkLineMs = 3600;

    // ---- the reactions ---------------------------------------------------------------------------------------------------
    enum Reaction : uint8_t
    {
        rNone = 0,
        rGlance,    // turn and look
        rWatch,     // stop, turn, watch for a while
        rRate,      // watch and rate the dancing (DANCE_IMPR_*)
        rCheer,     // cheer along
        rJoinDance, // dance along
        rFilm,      // hold up a camera at the player
        rGather,    // walk over to the crowd, then cheer (the owner moves it)
        rLaugh,     // point and laugh
        rInsult,    // insult back
        rFlee,      // run off (the owner moves it)
        rAngry,     // a gang member squares up
        rBrawl,     // attacks the player (the owner moves it)
        rCopWarn,   // a cop warns
        rCopChase,  // a cop gives chase: the player gets a wanted level (the player's own game)
        rCopArrest, // a cop orders a surrendering CJ down
        rFlinch,    // dodges a fake punch
        rWaveBack,  // waves back
        rTalkBack,  // turns, gestures and answers
        rDanceOff,  // a dance-off: steps up to the dancing CJ and dances back (variant: the round)
        rDanceWin,  // the dance-off is over and the ped won: laughs at the CJ's moves
        rDanceLose, // the dance-off is over and the CJ won: the ped gives it up (a gang member is sore about it)
        rGangWar,   // a gang war: the whole group goes for the CJs who flipped them off (the owner moves them)
        rReactionCount
    };
    inline bool movesPed(Reaction r) { return r == rGather || r == rFlee || r == rBrawl || r == rGangWar; }
    inline int reactionMs(Reaction r)
    {
        switch (r)
        {
        case rGlance: return 2500;
        case rWatch: case rRate: return 6000;
        case rCheer: case rJoinDance: case rFilm: case rGather: return 8000;
        case rFlee: return 12000;
        case rBrawl: return 20000;
        case rGangWar: return 30000;
        case rDanceOff: return 7000;
        case rDanceWin: case rDanceLose: return 4000;
        case rTalkBack: return 3500;
        case rFlinch: return 1500;
        default: return 3500;
        }
    }

    // the ped's kind, from its ped type (CPed +0x5D8) and model
    enum Kind : uint8_t { kCivMale = 0, kCivFemale = 1, kGang = 2, kCop = 3, kOther = 4 };
    inline Kind kindOf(int pedType, int model)
    {
        if (pedType == 6 || (model >= 280 && model <= 288))
            return kCop;
        if (pedType >= 7 && pedType <= 16)
            return kGang;
        if (pedType == 5 || pedType == 22)
            return kCivFemale;
        if (pedType == 4 || pedType == 20 || pedType == 21 || pedType == 17)
            return kCivMale;
        return kOther; // medics, firemen, mission peds: left alone
    }

    // ---- what every game picks the same way --------------------------------------------------------------------------
    inline uint32_t mix(uint32_t a, uint32_t b)
    {
        uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u + (a << 6) + (a >> 2));
        h ^= h >> 16, h *= 0x85EBCA6Bu, h ^= h >> 13, h *= 0xC2B2AE35u, h ^= h >> 16;
        return h;
    }

    // ---- the wire: the body of a co-op message of type 13 (after its 8-byte header) --------------------------------------
    enum Sub : uint8_t { kSubEmote = 1, kSubTalk = 2, kSubReact = 3 };
#pragma pack(push, 1)
    struct EmoteMsg
    {
        uint8_t sub;      // kSubEmote
        uint8_t emote, variant, inCar;
        uint32_t seq;     // per sender; the same emote comes three times
        uint32_t seed;
        float x, y, z, heading; // heading: radians, atan2(forward y, forward x)
    };
    struct TalkMsg
    {
        uint8_t sub; // kSubTalk
        uint8_t on, reserved[2];
        uint32_t seq;
    };
    struct ReactRec
    {
        uint16_t ped;    // the owner's id for it (as the shared world shares it)
        uint8_t reaction, player, variant, reserved;
    };
    struct ReactHead
    {
        uint8_t sub; // kSubReact
        uint8_t count, reserved[2];
        uint32_t seq;
    };
#pragma pack(pop)
    static_assert(sizeof(EmoteMsg) == 28 && sizeof(TalkMsg) == 8 && sizeof(ReactRec) == 6 && sizeof(ReactHead) == 8, "wire sizes");
    constexpr int kMaxReactPerMsg = 12;

    // ---- the owner's rules -----------------------------------------------------------------------------------------------
    // An emote as the rules see it (from this game's player or another's).
    struct Event
    {
        int player = -1;
        Emote emote = kNone;
        bool inCar = false;
        float x = 0, y = 0, z = 0, heading = 0;
        uint32_t seed = 0;
        int64_t ms = 0;
    };
    // a ped of this game's own, as the rules see it
    struct PedView
    {
        uint16_t id = 0;       // as the shared world shares it (the handle's low 16 bits)
        uint32_t handle = 0;   // the script handle on this game
        Kind kind = kCivMale;
        int gang = -1;         // the ped type of a gang member (its gang)
        float x = 0, y = 0, z = 0;
    };
    struct Decision
    {
        uint16_t ped = 0;
        Reaction reaction = rNone;
        int player = -1;
        uint8_t variant = 0;
        bool escalation = false; // a brawl or a chase: goes through even when the ped reacted a moment ago
    };

    constexpr float kRangeCrowd = 20.0f;   // dance, cheer: people this near take notice
    constexpr float kRangeWave = 15.0f;
    constexpr float kRangeProvoke = 12.0f; // taunt, point and laugh
    constexpr float kRangePunch = 3.5f;    // fake punch: in front, this near
    constexpr float kRangeCop = 20.0f;
    constexpr float kRangeTalk = 6.0f;
    constexpr int kStackMs = 8000;         // emotes this recent count for the stack
    constexpr int kHeatMs = 15000;         // provocations this recent count for a ped's heat
    constexpr int kCopMemoryMs = 30000;    // a second provocation in front of a cop this soon: chase
    constexpr int kPedCooldownMs = 2500;
    constexpr int kBrawlDistinct = 3, kBrawlTotal = 4; // provokers / provocations at one gang member that start a brawl
    constexpr int kBrawlHelpers = 2;                   // more of his gang that join in
    constexpr float kRangeDuel = 5.0f;     // a dance-off: a ped this near a dancing CJ may challenge them
    constexpr int kDuelRounds = 3;         // the CJ's dances after the challenge; then the verdict
    constexpr int kDuelTimeoutMs = 10000;  // a CJ who stops dancing this long has lost (the ped walks off laughing)
    constexpr float kRangeGroup = 12.0f;   // a gang group: members of one gang this near the CJ who flips them off
    constexpr int kWarGroup = 3;           // members it takes to be a group
    constexpr int kWarDistinct = 2, kWarTotal = 3; // CJs / taunts at one group within kHeatMs that start a gang war
    constexpr float kRangeWar = 25.0f;     // the gang's members this near join the war
    constexpr int kWarMax = 8;

    inline float dist2(float ax, float ay, float bx, float by) { return (ax - bx) * (ax - bx) + (ay - by) * (ay - by); }
    inline bool provoke(Emote e) { return e == kTaunt || e == kPointLaugh || e == kFakePunch; }
    inline int family(Emote e) { return provoke(e) ? 100 : (int)e; } // the stack counts the same family

    // The owner's memory: recent emotes (everyone's) and, per ped, its heat and the cops' warnings.
    class Rules
    {
    public:
        struct PedMem
        {
            int64_t lastMs = -100000;          // last reaction
            std::deque<std::pair<int, int64_t>> provokes; // (player, ms)
            int64_t copWarned[kMaxPlayers] = {}; // ms of the last warning to a player (0: none)
            bool brawling = false;
        };

        void clear() { events_.clear(), peds_.clear(), duels_.clear(), gangProv_.clear(); }
        const std::deque<Event> &events() const { return events_; }
        PedMem *mem(uint16_t ped)
        {
            auto it = peds_.find(ped);
            return it == peds_.end() ? nullptr : &it->second;
        }
        size_t pedCount() const { return peds_.size(); }

        // distinct players who did this emote's family within `range` of (x, y) in the last kStackMs (incl. ones on foot only
        // for full-body emotes)
        int stackAt(Emote e, float x, float y, float range, int64_t now) const
        {
            uint16_t seen = 0;
            for (const Event &ev : events_)
                if (now - ev.ms <= kStackMs && family(ev.emote) == family(e) && dist2(ev.x, ev.y, x, y) <= range * range && ev.player >= 0 && ev.player < 16)
                    seen |= (uint16_t)(1u << ev.player);
            int n = 0;
            for (; seen; seen &= (uint16_t)(seen - 1))
                ++n;
            return n;
        }

        // A new emote: remember it, and decide the reactions of this game's own peds `peds` (any order). The results are what
        // this game plays on its peds and sends to the others.
        void onEmote(const Event &ev, const std::vector<PedView> &peds, std::vector<Decision> &out)
        {
            out.clear();
            events_.push_back(ev);
            while (!events_.empty() && (ev.ms - events_.front().ms > kHeatMs || events_.size() > 256))
                events_.pop_front();
            prune(ev.ms);
            if (ev.emote == kNone || ev.emote == kTalk || ev.emote >= kEmoteCount)
                return;
            const int stack = stackAt(ev.emote, ev.x, ev.y, kRangeCrowd, ev.ms);
            // the target of a provocation: the nearest ped in front (else the nearest) within range
            int target = -1;
            if (provoke(ev.emote))
            {
                const float fx = std::cos(ev.heading), fy = std::sin(ev.heading);
                const float range = ev.emote == kFakePunch ? kRangePunch : kRangeProvoke;
                float best = 1e9f;
                for (size_t i = 0; i < peds.size(); ++i)
                {
                    const PedView &p = peds[i];
                    if (p.kind == kOther)
                        continue;
                    const float d2 = dist2(p.x, p.y, ev.x, ev.y);
                    if (d2 > range * range)
                        continue;
                    const float d = std::sqrt(d2);
                    const float front = d < 0.3f ? 1.0f : ((p.x - ev.x) * fx + (p.y - ev.y) * fy) / d;
                    const float score = d - 4.0f * front; // in front counts as 4 m nearer
                    if (score < best)
                        best = score, target = (int)i;
                }
            }
            // the events of their own first: a dance-off, a gang war (the peds in them sit out the ordinary reactions)
            std::vector<uint16_t> taken;
            if (ev.emote == kDance && !ev.inCar)
                danceOff(ev, peds, stack, out, taken);
            if (ev.emote == kTaunt && !ev.inCar && target >= 0 && peds[(size_t)target].kind == kGang)
                gangWar(ev, peds, peds[(size_t)target].gang, out, taken);
            int brawlGang = -1;
            uint16_t brawlPed = 0;
            for (size_t i = 0; i < peds.size(); ++i)
            {
                if (std::find(taken.begin(), taken.end(), peds[i].id) != taken.end())
                    continue;
                Decision d = decide(ev, peds[i], stack, (int)i == target);
                if (d.reaction == rNone)
                    continue;
                if (d.reaction == rRate || d.reaction == rCopArrest)
                    d.variant = (uint8_t)std::min(stack, 3); // how good the dancing looks / how many have their hands up
                if (d.reaction == rBrawl)
                    brawlGang = peds[i].gang, brawlPed = peds[i].id;
                out.push_back(d);
            }
            // his homies join the brawl
            if (brawlGang >= 0)
            {
                int helpers = 0;
                const PedView *bp = nullptr;
                for (const PedView &p : peds)
                    if (p.id == brawlPed)
                        bp = &p;
                for (const PedView &p : peds)
                {
                    if (helpers >= kBrawlHelpers || !bp || p.id == brawlPed || p.kind != kGang || p.gang != brawlGang || dist2(p.x, p.y, bp->x, bp->y) > 15.0f * 15.0f)
                        continue;
                    PedMem &m = peds_[p.id];
                    if (m.brawling)
                        continue;
                    auto it = std::find_if(out.begin(), out.end(), [&](const Decision &d) { return d.ped == p.id; });
                    Decision d{p.id, rBrawl, ev.player, 0, true};
                    if (it != out.end())
                        *it = d;
                    else
                        out.push_back(d);
                    m.brawling = true, m.lastMs = ev.ms;
                    ++helpers;
                }
            }
        }

        // the dance-off a player is in (the challenger's id, the rounds danced), for the status; false: none
        bool duelOf(int player, uint16_t &ped, int &rounds) const
        {
            auto it = duels_.find(player);
            if (it == duels_.end())
                return false;
            ped = it->second.ped, rounds = it->second.rounds;
            return true;
        }

        // A reaction ended (the game side lets the ped go): it can brawl again later.
        void ended(uint16_t ped)
        {
            if (PedMem *m = mem(ped))
                m->brawling = false;
        }

        // Talk: while a player talks, every few seconds one of this game's peds near them may answer.
        bool talkTick(int player, float x, float y, uint32_t seed, int64_t now, const std::vector<PedView> &peds, Decision &out)
        {
            const PedView *best = nullptr;
            float bestD = kRangeTalk * kRangeTalk;
            for (const PedView &p : peds)
            {
                const float d2 = dist2(p.x, p.y, x, y);
                if (p.kind == kOther || d2 > bestD)
                    continue;
                auto it = peds_.find(p.id);
                if (it != peds_.end() && (now - it->second.lastMs < 6000 || it->second.brawling))
                    continue;
                best = &p, bestD = d2;
            }
            if (!best)
                return false;
            const uint32_t r = mix(seed, best->id) % 100u;
            const uint32_t chance = best->kind == kCop ? 10u : best->kind == kGang ? 25u : 40u;
            if (r >= chance)
                return false;
            PedMem &m = peds_[best->id];
            m.lastMs = now;
            out = Decision{best->id, rTalkBack, player, (uint8_t)(mix(seed ^ 0x7A1Bu, best->id) % 8u), false};
            return true;
        }

    private:
        void prune(int64_t now)
        {
            for (auto it = peds_.begin(); it != peds_.end();)
            {
                PedMem &m = it->second;
                while (!m.provokes.empty() && now - m.provokes.front().second > kHeatMs)
                    m.provokes.pop_front();
                if (m.provokes.empty() && !m.brawling && now - m.lastMs > 60000)
                    it = peds_.erase(it);
                else
                    ++it;
            }
        }

        Decision decide(const Event &ev, const PedView &p, int stack, bool isTarget)
        {
            Decision d{p.id, rNone, ev.player, 0, false};
            if (p.kind == kOther)
                return d;
            const float dd = std::sqrt(dist2(p.x, p.y, ev.x, ev.y));
            const uint32_t r = mix(ev.seed, p.id) % 100u;
            d.variant = (uint8_t)(mix(ev.seed ^ 0xBEEFu, p.id) % 8u);
            PedMem &m = peds_[p.id];
            const bool cooling = ev.ms - m.lastMs < kPedCooldownMs;
            auto take = [&](Reaction re, bool esc = false) {
                if ((cooling || m.brawling) && !esc)
                    return d;
                d.reaction = re, d.escalation = esc;
                m.lastMs = ev.ms;
                if (re == rBrawl)
                    m.brawling = true;
                return d;
            };
            const Emote e = ev.emote;
            // cops: provocations in front of them
            if (p.kind == kCop)
            {
                if (provoke(e) && dd <= kRangeCop && ev.player >= 0 && ev.player < kMaxPlayers && !ev.inCar)
                {
                    int64_t &w = m.copWarned[ev.player];
                    if (w && ev.ms - w <= kCopMemoryMs)
                    {
                        w = 0;
                        return take(rCopChase, true);
                    }
                    w = ev.ms;
                    return take(rCopWarn);
                }
                if (e == kSurrender && dd <= kRangeCop)
                    return take(rCopArrest);
                if ((e == kDance || e == kCheer) && dd <= kRangeCrowd && r < 25)
                    return take(rGlance);
                return d;
            }
            switch (e)
            {
            case kDance:
            case kCheer:
            {
                if (dd > kRangeCrowd || ev.inCar)
                    return e == kDance && ev.inCar && dd < 10.0f && r < 30 ? take(rGlance) : d;
                if (p.kind == kGang)
                {
                    if (e == kDance && stack >= 3)
                        return take(r < 70 ? rJoinDance : rCheer);
                    if (e == kDance && stack == 2)
                        return take(r < 40 ? rJoinDance : rWatch);
                    return r < 30 ? take(rGlance) : d;
                }
                if (stack >= 3)
                {
                    if (e == kCheer)
                        return take(r < 80 ? (dd > 8.0f ? rGather : rCheer) : rFilm);
                    if (r < 15)
                        return take(rFilm);
                    if (r < 60)
                        return take(dd > 8.0f ? rGather : rCheer);
                    if (r < 85)
                        return take(rJoinDance);
                    return take(rRate);
                }
                if (stack == 2)
                {
                    if (r < 50)
                        return take(e == kDance ? rRate : rCheer);
                    if (r < 70)
                        return take(e == kDance ? rCheer : rWatch);
                    return d;
                }
                return r < (e == kDance ? 40u : 30u) && dd < 15.0f ? take(rGlance) : d;
            }
            case kWave:
                if (dd > kRangeWave)
                    return d;
                if (p.kind == kGang)
                    return take(r < 30 ? rWaveBack : rGlance);
                return r < 50 ? take(rWaveBack) : r < 70 ? take(rGlance) : d;
            case kSurrender:
                if (dd > kRangeProvoke)
                    return d;
                if (p.kind == kGang)
                    return take(r < 70 ? rLaugh : rGlance);
                return r < 50 ? take(rLaugh) : r < 80 ? take(rWatch) : d;
            case kTaunt:
            case kPointLaugh:
            case kFakePunch:
            {
                if (ev.inCar && e == kFakePunch)
                    return d;
                const float range = e == kFakePunch ? kRangePunch : kRangeProvoke;
                if (e == kFakePunch && dd <= range)
                {
                    // everyone close in front flinches; a gang member also counts it
                    if (p.kind == kGang && isTarget)
                        return provoked(ev, p, m, take, r);
                    return take(rFlinch);
                }
                if (dd > range)
                    return d;
                if (p.kind == kGang)
                {
                    if (isTarget)
                        return provoked(ev, p, m, take, r);
                    return r < 35 ? take(rGlance) : d; // his homies glare
                }
                if (!isTarget)
                    return r < 25 ? take(e == kPointLaugh ? rLaugh : rGlance) : d;
                if (p.kind == kCivFemale)
                    return take(r < 50 ? rFlee : rInsult);
                if (e == kPointLaugh)
                    return take(r < 40 ? rLaugh : r < 80 ? rInsult : rGlance);
                return take(r < 60 ? rInsult : r < 85 ? rFlee : rLaugh);
            }
            default:
                return d;
            }
        }

        template <class Take> Decision provoked(const Event &ev, const PedView &, PedMem &m, Take &take, uint32_t r)
        {
            m.provokes.push_back({ev.player, ev.ms});
            uint16_t who = 0;
            for (const auto &pv : m.provokes)
                if (pv.first >= 0 && pv.first < 16)
                    who |= (uint16_t)(1u << pv.first);
            int distinct = 0;
            for (; who; who &= (uint16_t)(who - 1))
                ++distinct;
            if (!m.brawling && (distinct >= kBrawlDistinct || (int)m.provokes.size() >= kBrawlTotal))
            {
                m.provokes.clear();
                return take(rBrawl, true);
            }
            if (ev.emote == kFakePunch)
                return take(r < 60 ? rFlinch : rAngry);
            return take(rAngry);
        }

        // ---- the dance-off: a ped steps up to a dancing CJ and dances back, round by round; then the verdict ----
        struct Duel
        {
            uint16_t ped = 0;
            int rounds = 0;
            int64_t lastMs = 0;
        };
        void danceOff(const Event &ev, const std::vector<PedView> &peds, int stack, std::vector<Decision> &out, std::vector<uint16_t> &taken)
        {
            auto pedAt = [&](uint16_t id) -> const PedView * {
                for (const PedView &p : peds)
                    if (p.id == id)
                        return &p;
                return nullptr;
            };
            auto it = duels_.find(ev.player);
            if (it != duels_.end())
            {
                Duel &du = it->second;
                const PedView *p = pedAt(du.ped);
                const bool lapsed = ev.ms - du.lastMs > kDuelTimeoutMs;
                if (!p || dist2(p->x, p->y, ev.x, ev.y) > 4.0f * kRangeDuel * kRangeDuel)
                {
                    duels_.erase(it); // the challenger is gone (or this game no longer owns it)
                    return;
                }
                PedMem &m = peds_[du.ped];
                m.lastMs = ev.ms;
                taken.push_back(du.ped);
                if (lapsed)
                {
                    out.push_back({du.ped, rDanceWin, ev.player, 0, true}); // they stopped dancing for too long: the ped won
                    duels_.erase(it);
                    return;
                }
                du.lastMs = ev.ms;
                if (++du.rounds < kDuelRounds)
                {
                    out.push_back({du.ped, rDanceOff, ev.player, (uint8_t)du.rounds, true});
                    return;
                }
                // the verdict: friends dancing along win it for the CJ; alone it is a coin toss
                const bool cjWins = stack >= 2 || mix(ev.seed, du.ped ^ 0xD00Du) % 100u < 50u;
                out.push_back({du.ped, cjWins ? rDanceLose : rDanceWin, ev.player, (uint8_t)std::min(stack, 3), true});
                if (cjWins && p->kind == kGang)
                    m.provokes.push_back({ev.player, ev.ms}); // a sore loser: it counts toward a brawl
                duels_.erase(it);
                return;
            }
            // a new challenge: the nearest civilian or gang member close by, not busy, not in another dance-off
            const PedView *best = nullptr;
            float bestD = kRangeDuel * kRangeDuel;
            for (const PedView &p : peds)
            {
                const float d2 = dist2(p.x, p.y, ev.x, ev.y);
                if ((p.kind != kCivMale && p.kind != kCivFemale && p.kind != kGang) || d2 > bestD)
                    continue;
                bool dueling = false;
                for (const auto &d : duels_)
                    dueling |= d.second.ped == p.id;
                const PedMem *pm = mem(p.id);
                if (dueling || (pm && (pm->brawling || ev.ms - pm->lastMs < kPedCooldownMs)))
                    continue;
                best = &p, bestD = d2;
            }
            if (!best || mix(ev.seed, best->id ^ 0xDA7Cu) % 100u >= (best->kind == kGang ? 70u : 45u))
                return;
            duels_[ev.player] = Duel{best->id, 0, ev.ms};
            peds_[best->id].lastMs = ev.ms;
            taken.push_back(best->id);
            out.push_back({best->id, rDanceOff, ev.player, 0, true});
        }

        // ---- a gang war: CJs flipping off a group of one gang; the whole group comes for them ----
        void gangWar(const Event &ev, const std::vector<PedView> &peds, int gang, std::vector<Decision> &out, std::vector<uint16_t> &taken)
        {
            int group = 0;
            for (const PedView &p : peds)
                group += p.kind == kGang && p.gang == gang && dist2(p.x, p.y, ev.x, ev.y) <= kRangeGroup * kRangeGroup;
            if (group < kWarGroup)
                return; // one or two: an ordinary taunt
            auto &prov = gangProv_[gang];
            prov.push_back({ev.player, ev.ms});
            while (!prov.empty() && ev.ms - prov.front().second > kHeatMs)
                prov.pop_front();
            std::vector<int> who;
            for (const auto &pv : prov)
                if (std::find(who.begin(), who.end(), pv.first) == who.end())
                    who.push_back(pv.first);
            if ((int)who.size() < kWarDistinct && (int)prov.size() < kWarTotal)
                return;
            prov.clear();
            // the gang's members near, nearest first, each after one of the CJs who flipped them off
            std::vector<std::pair<float, const PedView *>> near;
            for (const PedView &p : peds)
                if (p.kind == kGang && p.gang == gang && dist2(p.x, p.y, ev.x, ev.y) <= kRangeWar * kRangeWar)
                    near.push_back({dist2(p.x, p.y, ev.x, ev.y), &p});
            std::sort(near.begin(), near.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
            for (size_t i = 0; i < near.size() && (int)i < kWarMax; ++i)
            {
                const PedView &p = *near[i].second;
                PedMem &m = peds_[p.id];
                m.brawling = true, m.lastMs = ev.ms, m.provokes.clear();
                taken.push_back(p.id);
                out.push_back({p.id, rGangWar, who[i % who.size()], (uint8_t)std::min<size_t>(near.size(), 255), true});
            }
        }

        std::deque<Event> events_;
        std::map<uint16_t, PedMem> peds_;
        std::map<int, Duel> duels_;                                // by player
        std::map<int, std::deque<std::pair<int, int64_t>>> gangProv_; // by gang (ped type): (player, ms) taunts at the group
    };
}

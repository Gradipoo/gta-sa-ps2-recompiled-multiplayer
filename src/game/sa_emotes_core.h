// [sa] Emotes NPCs react to, the part without the game (header-only; tests/emotes/check.cpp, python3 tools/emotes_check.py).
//
// The wire format of the co-op message type 13 (sa_net.cpp), the emote and move tables, the beat, the crew slots, the dance
// challenge's moves and verdict, the gang war's targets and weapons, and the rules a ped's owner uses to pick its reaction:
// per ped, from the emote, the ped's kind, the distance, and how many different CJs did the same kind of thing near it lately.
// The game side (animations, speech, tasks, the menu) is sa_emotes.cpp; the design and why the owner decides:
// docs/mods/emotes.md.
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
    constexpr int kMaxPlayers = 8; // the co-op seats (sa_net.cpp)

    // ---- the emotes ------------------------------------------------------------------------------------------------------
    enum Emote : uint8_t
    {
        kNone = 0,
        kDance = 1, // freestyle: a loop the move stick drives (see Move), not a one-shot
        kSurrender = 2,
        kWave = 3,
        kTaunt = 4, // the flip-off
        kPointLaugh = 5,
        kFakePunch = 6,
        kCheer = 7,
        kEmoteCount = 8,
        kTalk = 9, // not in the menu: the talk toggle (its own key)
        // crew emotes (two or more CJs: invite, join, lock)
        kRaise = 10,    // Raise 'em up: a huddle, arms (and guns) up, then a step forward together
        kCrewLine = 11, // a V behind the starter, everyone on the starter's moves
        kHype = 12,     // Hype buddies: shoulder to shoulder, bob and pump a fist
        kHandshake = 13,
        kCrewEnd = 14,
    };
    inline bool isCrew(int e) { return e >= kRaise && e < kCrewEnd; }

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
        constexpr int kGangbang = 252, kDriveThroughTaunt = 254, kGloat = 258, kBoxingCheer = 321, kPainPanic = 347;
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
            {"Dance", {{"dance_loop", "DANCING"}}, true, 0, -1, say::kCarSingalong, true, false},
            {"Surrender", {{"handsup", "ped"}}, false, 4000, say::kCriminalPlead, -1, false, false},
            {"Wave", {{"wave_loop", "ON_LOOKERS"}}, true, 2600, say::kHiMale, say::kHiMale, true, false},
            {"Flip off", {{"riot_fuku", "RIOT"}, {"fucku", "ped"}}, false, 2500, say::kInsultMale, say::kDriveThroughTaunt, true, true},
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
    inline const char *crewName(int e)
    {
        static const char *const k[] = {"Raise 'em up", "Crew line", "Hype buddies", "Handshake"};
        return isCrew(e) ? k[e - kRaise] : "-";
    }
    // the talk gestures: the gang-talk partial (upper-body) animations, played as a secondary task over walking
    constexpr Anim kTalkAnims[] = {{"prtial_gngtlkA", "GANGS"}, {"prtial_gngtlkB", "GANGS"}, {"prtial_gngtlkC", "GANGS"}, {"prtial_gngtlkD", "GANGS"},
                                   {"prtial_gngtlkE", "GANGS"}, {"prtial_gngtlkF", "GANGS"}, {"prtial_gngtlkG", "GANGS"}, {"prtial_gngtlkH", "GANGS"}};
    constexpr int kTalkAnimCount = 8;
    constexpr int kTalkLines[] = {say::kGreetMale, say::kQuestion, say::kStateGood, say::kChat, say::kAgreeGood, say::kStateBad, say::kDismiss};
    constexpr int kTalkLineCount = 7;
    constexpr int kTalkGestureMs = 3200, kTalkLineMs = 3600;

    // ---- the dance: moves and the beat -------------------------------------------------------------------------------------
    // The move stick picks the move while dancing (released: the groove); the emote key again claps. The four directions are
    // the steps of the game's own dance minigame (DANCING block).
    enum Move : uint8_t { mGroove = 0, mUp = 1, mDown = 2, mLeft = 3, mRight = 4, mClap = 5, mMoveCount = 6 };
    constexpr Anim kGrooves[] = {{"dnce_M_a", "DANCING"}, {"dnce_M_b", "DANCING"}, {"dnce_M_c", "DANCING"},
                                 {"dnce_M_d", "DANCING"}, {"dnce_M_e", "DANCING"}, {"dance_loop", "DANCING"}};
    constexpr int kGrooveCount = 6;
    inline Anim moveAnim(int move, int who)
    {
        switch (move)
        {
        case mUp: return {"DAN_Up_A", "DANCING"};
        case mDown: return {"DAN_Down_A", "DANCING"};
        case mLeft: return {"DAN_Left_A", "DANCING"};
        case mRight: return {"DAN_Right_A", "DANCING"};
        case mClap: return {"bd_clap", "DANCING"};
        default: return kGrooves[(unsigned)who % kGrooveCount];
        }
    }
    // the stick (the pad's left stick, -128..127; y negative is up) as a move: past half, the nearer axis
    inline Move stickMove(int sx, int sy)
    {
        if (std::abs(sx) < 64 && std::abs(sy) < 64)
            return mGroove;
        if (std::abs(sx) > std::abs(sy))
            return sx < 0 ? mLeft : mRight;
        return sy < 0 ? mUp : mDown;
    }
    constexpr int kBeatMs = 600;            // 100 beats a minute
    constexpr float kRangeBeatLock = 10.0f; // a CJ who starts dancing this near a dancer joins their beat
    // the beat number at `now` for a beat that started at `anchor` (all in this game's ms), and when the next one falls
    inline int64_t beatAt(int64_t anchor, int64_t now) { return now < anchor ? -1 - (anchor - now - 1) / kBeatMs : (now - anchor) / kBeatMs; }
    inline int64_t nextBeatMs(int64_t anchor, int64_t now) { return anchor + (beatAt(anchor, now) + 1) * kBeatMs; }
    // how far `t` is from the nearest beat (signed ms; negative: early)
    inline int offBeatMs(int64_t anchor, int64_t t)
    {
        const int64_t b = beatAt(anchor, t), a = anchor + b * kBeatMs, n = a + kBeatMs;
        return (int)(t - a <= n - t ? t - a : t - n);
    }

    // ---- crew emotes: who stands where -------------------------------------------------------------------------------------
    constexpr int kCrewMax = 10;
    constexpr int kCrewInviteMs = 5000, kCrewStartDelayMs = 600, kCrewSilenceMs = 3000, kCrewDropMs = 2000;
    constexpr int kCrewLineBeats = 16; // 8 counts of two beats
    struct CrewSpec
    {
        int minPlayers, maxPlayers;
        float range;   // invitees this near the starter
        float leaveAt; // a member this far from their slot has left
        bool pair;
    };
    inline CrewSpec crewSpec(int e)
    {
        switch (e)
        {
        case kRaise: return {2, 10, 6.0f, 10.0f, false};
        case kCrewLine: return {2, 6, 8.0f, 10.0f, false};
        case kHype: return {2, 2, 2.5f, 3.0f, true};
        case kHandshake: return {2, 2, 2.5f, 3.0f, true};
        default: return {2, 2, 0.0f, 0.0f, true};
        }
    }
    // A member's slot, in the starter's frame (metres to the right, metres forward), and the heading to face (degrees added to
    // the starter's). Slot 0 is the starter.
    struct Slot
    {
        float right, forward, turn;
    };
    inline Slot crewSlot(int e, int index, int count)
    {
        if (index <= 0)
            return {0, 0, 0};
        switch (e)
        {
        case kRaise:
        {
            // a ring of radius 1.2 around a point 1.2 m ahead of the starter, everyone facing in; the starter closes it
            const float a = 3.14159265f * (1.5f + 2.0f * (float)index / (float)std::max(2, count)); // the starter sits at 270° (behind the middle)
            return {1.2f * std::cos(a), 1.2f + 1.2f * std::sin(a), 0.0f};
        }
        case kCrewLine:
        {
            const int row = (index + 1) / 2;
            const float side = (index % 2) ? -1.0f : 1.0f;
            return {side * 1.5f * (float)row, -1.5f * (float)row, 0.0f};
        }
        case kHype: return {0.6f, 0.0f, 0.0f};
        case kHandshake: return {0.0f, 1.0f, 180.0f};
        default: return {0, 0, 0};
        }
    }

    // ---- dance challenges with people: call and response ---------------------------------------------------------------
    // The time line counts in steps of two beats: one move a step, so that a move can be seen, read and answered. After the
    // opening each round is: the person's moves, "get ready", the CJ's copies of them, the round's score.
    constexpr int kChallengeRounds = 3;
    constexpr int kHitWindowMs = 150; // Crew line: a move counts as together with the leader's this near the beat
    constexpr int kChallengeStepMs = 2 * kBeatMs;
    constexpr int kOpeningSteps = 3, kReadySteps = 2, kScoreSteps = 2;
    constexpr int kCopyEarlyMs = 250;  // a copied move also counts this long before its step begins
    constexpr int kCopyWrongTries = 2; // ... and after this many other directions in its step
    constexpr float kRangeChallenge = 4.0f;
    constexpr int kChallengeFaceMs = 2000; // dance facing someone this long: the challenge prompt
    constexpr int kFanMs = 60000, kMaxFans = 3;
    inline int challengeLen(int round) { return 3 + round; } // 3, 4, 5 moves
    inline int challengeTotal()
    {
        int n = 0;
        for (int r = 0; r < kChallengeRounds; ++r)
            n += challengeLen(r);
        return n;
    }
    // the person's i-th move of a round: one of the four steps, from the owner's seed, never the same one twice running
    inline Move challengeMove(uint32_t seed, int round, int i);
    inline int roundSteps(int round) { return 2 * challengeLen(round) + kReadySteps + kScoreSteps; }
    inline int roundStart(int round)
    {
        int b = kOpeningSteps;
        for (int r = 0; r < round; ++r)
            b += roundSteps(r);
        return b;
    }
    inline int copyStart(int round) { return roundStart(round) + challengeLen(round) + kReadySteps; }
    inline int copyEnd(int round) { return copyStart(round) + challengeLen(round); }
    inline int challengeSteps() { return roundStart(kChallengeRounds); }
    // the step at `now` (negative: before the challenge's beat 0)
    inline int stepAt(int64_t beat0, int64_t now) { return (int)(now < beat0 ? -1 - (beat0 - now - 1) / kChallengeStepMs : (now - beat0) / kChallengeStepMs); }
    enum class Part : uint8_t { Opening, Watch, Ready, Copy, Score, Over };
    struct Place
    {
        Part part = Part::Opening;
        int round = 0, i = 0; // i: the step within the part
    };
    inline Place placeAt(int step)
    {
        if (step < kOpeningSteps)
            return {Part::Opening, 0, std::max(0, step)};
        for (int r = 0; r < kChallengeRounds; ++r)
        {
            const int n = challengeLen(r);
            int i = step - roundStart(r);
            if (i < n)
                return {Part::Watch, r, i};
            if ((i -= n) < kReadySteps)
                return {Part::Ready, r, i};
            if ((i -= kReadySteps) < n)
                return {Part::Copy, r, i};
            if ((i -= n) < kScoreSteps)
                return {Part::Score, r, i};
        }
        return {Part::Over, kChallengeRounds - 1, step - challengeSteps()};
    }
    // Was `want` danced between `from` and `to` (ms)? `stick`: every change of the stick, in order (mGroove: let go). A stick already held
    // that way counts; swinging it through every direction does not.
    inline bool copied(const std::vector<std::pair<int, int64_t>> &stick, int want, int64_t from, int64_t to)
    {
        int held = mGroove, wrong = 0;
        for (const auto &[move, t] : stick)
        {
            if (t >= to)
                break;
            if (t < from)
            {
                held = move;
                continue;
            }
            if (held == want)
                return true;
            if (move == want)
                return wrong <= kCopyWrongTries;
            wrong += move != mGroove;
        }
        return held == want && to > from;
    }
    // The camera's shots of a challenge, from where the two stand (`me` the dancer, `them` the person: the middle of the body).
    enum class Shot : uint8_t { Both, Them, Me, Won, Lost, Count };
    struct ShotView
    {
        float pos[3], at[3], fov;
    };
    constexpr int kShotWays = 4; // the same shot from the right, from the left, and both from nearer (a wall in the way)
    inline ShotView shotView(Shot shot, int way, const float (&me)[3], const float (&them)[3], float t) // t: 0..1 along the shot
    {
        float d[2] = {them[0] - me[0], them[1] - me[1]};
        const float l = std::sqrt(d[0] * d[0] + d[1] * d[1]);
        if (l > 0.05f)
            d[0] /= l, d[1] /= l;
        else
            d[0] = 0, d[1] = 1;
        const float side = way & 1 ? -1.0f : 1.0f, near = way & 2 ? 0.6f : 1.0f;
        const float mid[3] = {(me[0] + them[0]) * 0.5f, (me[1] + them[1]) * 0.5f, (me[2] + them[2]) * 0.5f};
        // `along` towards the person, `across` to the side, `up`: metres from `o`
        const auto from = [&](const float (&o)[3], float along, float across, float up, const float (&at)[3], float atUp, float fov) {
            along *= near, across *= near * side;
            return ShotView{{o[0] + d[0] * along + d[1] * across, o[1] + d[1] * along - d[0] * across, o[2] + up}, {at[0], at[1], at[2] + atUp}, fov};
        };
        switch (shot)
        {
        case Shot::Them: return from(me, -1.9f + 0.4f * t, 1.1f, 0.75f, them, 0.0f, 60.0f);
        case Shot::Me: return from(them, 1.3f - 0.4f * t, 1.1f, 0.55f, me, 0.0f, 60.0f);
        case Shot::Won: return from(me, 0.9f, 3.0f - 0.6f * t, 0.1f, me, 0.1f, 55.0f);
        case Shot::Lost: return from(them, -0.9f, 3.0f - 0.6f * t, 0.1f, them, 0.1f, 55.0f);
        default:
        {
            const float a = -0.7f + 0.9f * t, r = 3.2f + 0.5f * l;
            return from(mid, r * std::sin(a), r * std::cos(a), 0.9f - 0.4f * t, mid, 0.0f, 60.0f);
        }
        }
    }
    // the CJ wins with 60 % of the moves copied on the beat
    inline bool challengeWon(int score) { return score * 10 >= challengeTotal() * 6; }

    // the ring of people stays for a whole challenge; its end lets it go
    constexpr int kRingMs = 60000;

    // ---- the reactions ---------------------------------------------------------------------------------------------------
    enum Reaction : uint8_t
    {
        rNone = 0,
        rGlance,    // turn and look
        rWatch,     // stop, turn, watch for a while (a cop: a few seconds, then walks on)
        rRate,      // watch and rate the dancing (DANCE_IMPR_*)
        rCheer,     // cheer along (a gang member: gang talk and a cheer)
        rJoinDance, // dance along (variant: the groove)
        rFilm,      // hold up a camera at the player
        rGather,    // walk over to the crowd, then cheer (the owner moves it)
        rLaugh,     // point and laugh
        rInsult,    // insult back
        rFlee,      // run off (the owner moves it)
        rAngry,     // a gang member squares up
        rBrawl,     // a fistfight with the CJ (the owner moves it)
        rCopWarn,   // a cop warns
        rCopChase,  // a cop gives chase: the player gets a wanted level (the player's own game)
        rCopArrest, // a cop orders a surrendering CJ down
        rFlinch,    // dodges a fake punch
        rWaveBack,  // waves back
        rTalkBack,  // turns, gestures and answers
        rRefuse,    // turns down a dance challenge (a wave-off)
        rRing,      // stands in the ring of a dance challenge (variant: 0 the CJ's side, 1 the person's)
        rGloat,     // won a dance challenge: gloats at the CJ
        rFan,       // lost a dance challenge: sore for a moment, then the CJ's fan (follows them for a minute)
        rShocked,   // Raise 'em up with guns: shocked
        rChant,     // a Grove member joins a Raise 'em up chant
        rReactionCount
    };
    inline bool movesPed(Reaction r) { return r == rGather || r == rFlee || r == rBrawl || r == rFan; }
    inline int reactionMs(Reaction r)
    {
        switch (r)
        {
        case rGlance: return 2500;
        case rWatch: case rRate: return 6000;
        case rCheer: case rJoinDance: case rFilm: case rGather: return 8000;
        case rFlee: return 12000;
        case rBrawl: return 20000;
        case rRing: return kRingMs; // let go by the challenge's end
        case rFan: return kFanMs;
        case rGloat: return 4000;
        case rTalkBack: return 3500;
        case rFlinch: return 1500;
        case rChant: return 6000;
        default: return 3500;
        }
    }

    // the ped's kind, from its ped type (CPed +0x5D8) and model
    enum Kind : uint8_t { kCivMale = 0, kCivFemale = 1, kGang = 2, kCop = 3, kOther = 4, kBum = 5 };
    constexpr int kGrove = 8; // the Grove Street Families' ped type (GANG2)
    inline Kind kindOf(int pedType, int model)
    {
        if (pedType == 6 || (model >= 280 && model <= 288))
            return kCop;
        if (pedType >= 7 && pedType <= 16)
            return kGang;
        if (pedType == 21)
            return kBum;
        if (pedType == 5 || pedType == 22)
            return kCivFemale;
        if (pedType == 4 || pedType == 20)
            return kCivMale;
        return kOther; // dealers, medics, firemen, mission peds: left alone
    }
    inline const char *gangName(int pedType)
    {
        static const char *const k[] = {"Ballas", "Grove", "Vagos", "Rifa", "Da Nang", "Mafia", "Triads", "Aztecas", "Gang", "Gang"};
        return pedType >= 7 && pedType <= 16 ? k[pedType - 7] : "Gang";
    }

    // ---- what every game picks the same way --------------------------------------------------------------------------
    inline uint32_t mix(uint32_t a, uint32_t b)
    {
        uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u + (a << 6) + (a >> 2));
        h ^= h >> 16, h *= 0x85EBCA6Bu, h ^= h >> 13, h *= 0xC2B2AE35u, h ^= h >> 16;
        return h;
    }
    inline Move challengeMove(uint32_t seed, int round, int i)
    {
        int m = (int)(mix(seed, (uint32_t)(round * 16)) % 4u);
        for (int k = 1; k <= i; ++k)
            m = (m + 1 + (int)(mix(seed, (uint32_t)(round * 16 + k)) % 3u)) % 4;
        return (Move)(1 + m);
    }
    // a person's key on every game: the owner's id and the owner's id for the ped
    inline uint32_t pedKey(int owner, uint16_t id) { return (uint32_t)owner << 16 | id; }

    // ---- the host's settings (every game plays by the host's) ----------------------------------------------------------
    struct Config
    {
        bool dance = true, crew = true, challenges = true;
        int gangWar = 2;    // 0 off, 1 brawls only, 2 wars
        int gunChance = 35; // % of wars the gang has guns
        bool biggerWar = false, fansFight = true;
        int crowd = 2; // 0 off, 1 small, 2 rowdy
        int crowdMax() const { return crowd <= 0 ? 0 : crowd == 1 ? 5 : 12; }
    };

    // ---- gang wars: who goes after whom, and with what --------------------------------------------------------------------
    constexpr int kWarMs = 120000, kWarRosterEveryMs = 500, kWarMaxMembers = 24;
    constexpr float kRangeWarCall = 80.0f;  // members of the gang this near join the war
    constexpr float kRangeWarFlee = 30.0f;  // bystanders this near run
    constexpr int kWarGun = 22, kWarGunModel = 346; // the pistol
    inline bool warGuns(uint32_t seed, int chance) { return (int)(mix(seed, 0x6A11u) % 100u) < chance; }
    // Spread the members evenly over the CJs in the war, the same on every game: members in (seed, key) order take the CJs in
    // turn. `players` is sorted; returns the player for each member, in the members' order.
    inline std::vector<int> warTargets(uint32_t seed, const std::vector<uint32_t> &members, const std::vector<int> &players)
    {
        std::vector<int> out(members.size(), -1);
        if (players.empty())
            return out;
        std::vector<std::pair<uint32_t, size_t>> order;
        for (size_t i = 0; i < members.size(); ++i)
            order.push_back({mix(seed, members[i]), i});
        std::sort(order.begin(), order.end());
        for (size_t k = 0; k < order.size(); ++k)
            out[order[k].second] = players[(k + seed % players.size()) % players.size()];
        return out;
    }

    // ---- the wire: the body of a co-op message of type 13 (after its 8-byte header) --------------------------------------
    // The first byte names the kind; a game that does not know a kind (or gets one of the wrong size) drops it.
    enum Sub : uint8_t { kSubEmote = 1, kSubTalk = 2, kSubReact = 3, kSubDance = 4, kSubCrew = 5, kSubChallenge = 6, kSubWar = 7, kSubConfig = 8 };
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
    // the dancer's game: a dance starts, its move changes (on a beat), it stops; again every second while it lasts
    struct DanceMsg
    {
        uint8_t sub;   // kSubDance
        uint8_t on, move, crewLead; // crewLead: the starter of the Crew line this dancer leads (+1; 0: none)
        uint32_t seq;
        uint32_t sinceAnchor; // ms from the beat's start to the sending (as int32: negative for a beat that starts soon)
        uint32_t danceNo;     // the dancer's dance count (the people pick once per dance)
    };
    enum CrewKind : uint8_t { cInvite = 1, cJoin = 2, cStart = 3, cLeave = 4, cState = 5, cEnd = 6, cTight = 7 };
    struct CrewMsg
    {
        uint8_t sub; // kSubCrew
        uint8_t kind, emote, starter;
        uint32_t seq;
        uint32_t crewId;   // the starter's (starter << 24 | count)
        uint8_t count, leader, armed, reserved;
        uint8_t roster[kCrewMax]; // players, slot order (255: free)
        uint16_t delayMs;
        float x, y, z, heading; // the starter's spot and heading (degrees)
    };
    enum ChallengeKind : uint8_t { hAsk = 1, hAnswer = 2, hStart = 3, hScore = 4, hResult = 5, hTagIn = 6, hDancer = 7 };
    struct ChallengeMsg
    {
        uint8_t sub; // kSubChallenge
        uint8_t kind, owner, dancer;
        uint32_t seq;
        uint16_t ped;      // the owner's id for the person
        uint8_t round, value; // hAnswer: 1 accept; hScore: the round's score; hResult: 1 the CJ won
        uint32_t seed;
        uint32_t sinceStart; // hStart, hDancer: ms from the challenge's beat 0 to the sending
    };
    enum WarKind : uint8_t { wStart = 1, wRoster = 2, wEnd = 3, wDown = 4, wCops = 5 };
    struct WarHead
    {
        uint8_t sub; // kSubWar
        uint8_t kind, gang, guns;
        uint32_t seq;
        uint32_t warId; // owner << 24 | the owner's war count
        uint32_t seed;
        uint8_t owner, count, scoreCj, scoreGang;
    };
    struct WarRec
    {
        uint16_t ped;
        uint8_t target; // a player (255: none)
        uint8_t flags;  // 1 still in, 2 a fan (fights with `target`), 4 the gang's reinforcement
    };
    struct ConfigMsg
    {
        uint8_t sub; // kSubConfig
        uint8_t dance, crew, challenges;
        uint32_t seq;
        uint8_t gangWar, gunChance, biggerWar, fansFight, crowd, reserved[3];
    };
#pragma pack(pop)
    static_assert(sizeof(EmoteMsg) == 28 && sizeof(TalkMsg) == 8 && sizeof(ReactRec) == 6 && sizeof(ReactHead) == 8, "wire sizes");
    static_assert(sizeof(DanceMsg) == 16 && sizeof(CrewMsg) == 44 && sizeof(ChallengeMsg) == 20 && sizeof(WarHead) == 20 && sizeof(WarRec) == 4 &&
                      sizeof(ConfigMsg) == 16,
                  "wire sizes");
    constexpr int kMaxReactPerMsg = 12;

    // ---- the owner's rules -----------------------------------------------------------------------------------------------
    // An emote as the rules see it (from this game's player or another's).
    struct Event
    {
        int player = -1;
        Emote emote = kNone;
        bool inCar = false, armed = false; // armed: Raise 'em up with a gun out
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
    // what the rules ask the game for besides reactions
    struct Calls
    {
        bool war = false;          // start a gang war (this game owns the group)
        int warGang = -1;
        std::vector<int> warPlayers; // the CJs who flipped them off (sorted)
        std::vector<uint16_t> warGroup;
        uint16_t challengePed = 0; // a rival gang member challenges a dancer (0: none)
        int challengePlayer = -1;
    };

    constexpr float kRangeCrowd = 20.0f;   // dance, cheer: people this near take notice
    constexpr float kRangeWave = 15.0f;
    constexpr float kRangeProvoke = 12.0f; // taunt, point and laugh
    constexpr float kRangePunch = 3.5f;    // fake punch: in front, this near
    constexpr float kRangeCop = 20.0f;
    constexpr float kRangeTalk = 6.0f;
    constexpr int kStackMs = 8000;         // emotes this recent count for the stack
    constexpr int kHeatMs = 20000;         // flip-offs this recent count for a group's (or a ped's) heat
    constexpr int kGroupEmoteMs = 4000;    // two CJs flipping off the same group this close together: war at once
    constexpr int kCopMemoryMs = 30000;    // a second provocation in front of a cop this soon: chase
    constexpr int kPedCooldownMs = 2500;
    constexpr float kRangeGroupFront = 15.0f; // a gang group: in a 60° cone in front of the CJ, this near
    constexpr float kRangeGroupClose = 3.0f; // a gang member this close counts as in front (he is in your face: a fistfight)
    constexpr float kRangeGroupSpread = 6.0f; // ... members of one gang this near the nearest one
    constexpr int kGroupMin = 2;
    constexpr float kRangeDanceFace = 5.0f; // dancing in a rival group's face ...
    constexpr int kDanceFaceMs = 10000;     // ... this long: one step of heat

    inline float dist2(float ax, float ay, float bx, float by) { return (ax - bx) * (ax - bx) + (ay - by) * (ay - by); }
    inline bool provoke(Emote e) { return e == kTaunt || e == kPointLaugh || e == kFakePunch; }
    inline int family(Emote e) { return provoke(e) ? 100 : (int)e; } // the stack counts the same family
    // (x, y) lies in the 60° cone in front of a CJ at (ex, ey) facing `heading` (radians), within `range`
    inline bool inFront(float ex, float ey, float heading, float x, float y, float range, float halfDeg = 30.0f)
    {
        const float d2 = dist2(x, y, ex, ey);
        if (d2 > range * range)
            return false;
        if (d2 < 0.25f)
            return true;
        const float d = std::sqrt(d2), c = ((x - ex) * std::cos(heading) + (y - ey) * std::sin(heading)) / d;
        return c >= std::cos(halfDeg * 0.0174533f);
    }

    // The owner's memory: recent emotes (everyone's) and, per ped, its heat and the cops' warnings.
    class Rules
    {
    public:
        struct PedMem
        {
            int64_t lastMs = -100000;          // last reaction
            std::deque<std::pair<int, int64_t>> flips; // (player, ms) flip-offs at it (or its group)
            int64_t copWarned[kMaxPlayers] = {}; // ms of the last warning to a player (0: none)
            bool busy = false;                 // brawling, at war, in a challenge, a fan: the ordinary reactions skip it
            bool brawling = false;             // busy with a fistfight (its group can still be flipped off up to a war)
        };

        Config cfg;

        void clear() { events_.clear(), peds_.clear(), face_.clear(); }
        const std::deque<Event> &events() const { return events_; }
        PedMem *mem(uint16_t ped)
        {
            auto it = peds_.find(ped);
            return it == peds_.end() ? nullptr : &it->second;
        }
        size_t pedCount() const { return peds_.size(); }
        void setBusy(uint16_t ped, bool on, int64_t now)
        {
            PedMem &m = peds_[ped];
            m.busy = on, m.lastMs = now;
            if (!on)
                m.brawling = false;
        }
        bool busy(uint16_t ped) const
        {
            auto it = peds_.find(ped);
            return it != peds_.end() && it->second.busy;
        }
        // busy with something other than a fistfight (a war, a challenge, a fan)
        bool engaged(uint16_t ped) const
        {
            auto it = peds_.find(ped);
            return it != peds_.end() && it->second.busy && !it->second.brawling;
        }

        // distinct players who did this emote's family within `range` of (x, y) in the last kStackMs
        int stackAt(Emote e, float x, float y, float range, int64_t now) const
        {
            uint16_t seen = 0;
            for (const Event &ev : events_)
                if (now - ev.ms <= kStackMs && family(ev.emote) == family(e) && dist2(ev.x, ev.y, x, y) <= range * range && ev.player >= 0 && ev.player < 16)
                    seen |= (uint16_t)(1u << ev.player);
            return popcount(seen);
        }

        // A new emote: remember it, and decide the reactions of this game's own peds `peds` (any order). The results are what
        // this game plays on its peds and sends to the others; `calls`: a war to start, a challenge a person makes.
        // `dancers`: how many CJs dance near (ev.x, ev.y) now (for a dance).
        int lastHeat = 0, lastHeatGroup = 0; // the last flip-off at a group: its step, the group's size, the CJs in it (status, tests)
        uint32_t lastHeatWho = 0;
        void onEmote(const Event &ev, const std::vector<PedView> &peds, std::vector<Decision> &out, Calls &calls, int dancers = 1)
        {
            out.clear();
            calls = Calls{};
            events_.push_back(ev);
            while (!events_.empty() && (ev.ms - events_.front().ms > kHeatMs || events_.size() > 256))
                events_.pop_front();
            prune(ev.ms);
            if (ev.emote == kNone || ev.emote == kTalk || (ev.emote >= kEmoteCount && ev.emote != kRaise && ev.emote != kCrewLine))
                return;
            const int stack = ev.emote == kDance ? std::max(dancers, 1) : stackAt(ev.emote, ev.x, ev.y, kRangeCrowd, ev.ms);
            // nearest first: the crowd cap keeps the nearest
            std::vector<size_t> order(peds.size());
            for (size_t i = 0; i < order.size(); ++i)
                order[i] = i;
            std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return dist2(peds[a].x, peds[a].y, ev.x, ev.y) < dist2(peds[b].x, peds[b].y, ev.x, ev.y); });
            std::vector<uint16_t> taken;
            // a flip-off (or Raise 'em up with guns) at a gang group in front: the group's heat, up to a war
            if ((ev.emote == kTaunt || (ev.emote == kRaise && ev.armed)) && !ev.inCar)
                groupHeat(ev, peds, out, calls, taken);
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
            const int cap = (ev.emote == kDance || ev.emote == kCheer || ev.emote == kCrewLine) ? cfg.crowdMax() : 1000;
            int crowd = 0;
            for (size_t i : order)
            {
                if (std::find(taken.begin(), taken.end(), peds[i].id) != taken.end())
                    continue;
                Decision d = decide(ev, peds[i], stack, (int)i == target, calls);
                if (d.reaction == rNone)
                    continue;
                if (d.reaction != rGlance && cap < 1000 && crowd++ >= cap)
                    continue;
                if (d.reaction == rRate || d.reaction == rCopArrest)
                    d.variant = (uint8_t)std::min(stack, 3); // how good the dancing looks / how many have their hands up
                out.push_back(d);
            }
        }

        // Dancing in a rival gang group's face: called now and then for a CJ who dances; kDanceFaceMs in front of one counts
        // as a flip-off (one step of the group's heat).
        void danceFace(const Event &ev, const std::vector<PedView> &peds, std::vector<Decision> &out, Calls &calls)
        {
            out.clear();
            calls = Calls{};
            if (ev.player < 0 || ev.player >= kMaxPlayers)
                return;
            bool facing = false;
            for (const PedView &p : peds)
                facing |= p.kind == kGang && p.gang != kGrove && !engaged(p.id) && inFront(ev.x, ev.y, ev.heading, p.x, p.y, kRangeDanceFace, 45.0f);
            int64_t &since = face_[ev.player];
            if (!facing)
            {
                since = 0;
                return;
            }
            if (!since)
                since = ev.ms;
            if (ev.ms - since < kDanceFaceMs)
                return;
            since = 0;
            Event f = ev;
            f.emote = kTaunt;
            std::vector<uint16_t> taken;
            groupHeat(f, peds, out, calls, taken);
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
                if (it != peds_.end() && (now - it->second.lastMs < 6000 || it->second.busy))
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

        // A dance challenge asked of a person: accepted? (bums always, Grove 90 %, rival gangs 70 %, civilians 40 %, cops never)
        static bool accepts(Kind k, int gang, uint32_t seed, uint16_t id)
        {
            const uint32_t r = mix(seed, id ^ 0xACCEu) % 100u;
            switch (k)
            {
            case kBum: return true;
            case kGang: return r < (gang == kGrove ? 90u : 70u);
            case kCivMale: case kCivFemale: return r < 40u;
            default: return false;
            }
        }

    private:
        static int popcount(uint32_t v)
        {
            int n = 0;
            for (; v; v &= v - 1)
                ++n;
            return n;
        }
        void prune(int64_t now)
        {
            for (auto it = peds_.begin(); it != peds_.end();)
            {
                PedMem &m = it->second;
                while (!m.flips.empty() && now - m.flips.front().second > kHeatMs)
                    m.flips.pop_front();
                if (m.flips.empty() && !m.busy && now - m.lastMs > 60000)
                    it = peds_.erase(it);
                else
                    ++it;
            }
        }

        // The gang group in front of the CJ: the nearest gang member on foot in the 60° cone within kRangeGroupFront, and the
        // members of his gang within kRangeGroupSpread of him. Two or more make a group: each flip-off is a step of its heat
        // (1: an insult back, 2: a fistfight with the group, 3: war); a second CJ flipping off the same group within
        // kGroupEmoteMs, or Raise 'em up with guns, starts the war at once.
        void groupHeat(const Event &ev, const std::vector<PedView> &peds, std::vector<Decision> &out, Calls &calls, std::vector<uint16_t> &taken)
        {
            const PedView *lead = nullptr;
            float best = 1e9f;
            for (const PedView &p : peds)
                if (p.kind == kGang && !engaged(p.id) &&
                    (inFront(ev.x, ev.y, ev.heading, p.x, p.y, kRangeGroupFront) || dist2(p.x, p.y, ev.x, ev.y) <= kRangeGroupClose * kRangeGroupClose))
                {
                    const float d2 = dist2(p.x, p.y, ev.x, ev.y);
                    if (d2 < best)
                        best = d2, lead = &p;
                }
            if (!lead)
                return;
            std::vector<const PedView *> group;
            for (const PedView &p : peds)
                if (p.kind == kGang && p.gang == lead->gang && !engaged(p.id) && dist2(p.x, p.y, lead->x, lead->y) <= kRangeGroupSpread * kRangeGroupSpread)
                    group.push_back(&p);
            if ((int)group.size() < kGroupMin)
                return; // one: an ordinary provocation (decide())
            bool together = ev.emote == kRaise;
            int steps = 0;
            uint32_t who = 0;
            for (const PedView *p : group)
            {
                PedMem &m = peds_[p->id];
                for (const auto &f : m.flips)
                {
                    if (f.first != ev.player && ev.ms - f.second <= kGroupEmoteMs)
                        together = true;
                    if (f.first >= 0 && f.first < 32)
                        who |= 1u << f.first;
                }
                m.flips.push_back({ev.player, ev.ms});
                steps = std::max(steps, (int)m.flips.size());
            }
            if (ev.player >= 0 && ev.player < 32)
                who |= 1u << ev.player;
            int level = together ? 3 : std::min(steps, 3);
            lastHeat = level, lastHeatWho = who, lastHeatGroup = (int)group.size();
            if (cfg.gangWar <= 0)
                level = 1;
            else if (cfg.gangWar == 1)
                level = std::min(level, 2);
            for (const PedView *p : group)
                taken.push_back(p->id);
            if (level >= 3)
            {
                calls.war = true, calls.warGang = lead->gang;
                for (int i = 0; i < 32; ++i)
                    if (who & (1u << i))
                        calls.warPlayers.push_back(i);
                for (const PedView *p : group)
                {
                    calls.warGroup.push_back(p->id);
                    peds_[p->id].flips.clear();
                }
                return;
            }
            for (const PedView *p : group)
            {
                PedMem &m = peds_[p->id];
                const uint8_t v = (uint8_t)(mix(ev.seed, p->id) % 8u);
                if (level == 2)
                {
                    m.busy = m.brawling = true, m.lastMs = ev.ms;
                    out.push_back({p->id, rBrawl, ev.player, v, true});
                }
                else
                {
                    m.lastMs = ev.ms;
                    out.push_back({p->id, rInsult, ev.player, v, true});
                }
            }
        }

        Decision decide(const Event &ev, const PedView &p, int stack, bool isTarget, Calls &calls)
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
                if ((cooling || m.busy) && !esc)
                    return d;
                if (m.busy)
                    return d; // a brawl, a war, a challenge, a fan: busy whatever comes
                d.reaction = re, d.escalation = esc;
                m.lastMs = ev.ms;
                if (re == rBrawl)
                    m.busy = m.brawling = true;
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
                if ((e == kDance || e == kCrewLine) && dd <= kRangeCrowd && !ev.inCar)
                    return r < 60 ? take(rWatch) : d; // watch for a bit, then walk on
                if (e == kCheer && dd <= kRangeCrowd && r < 25)
                    return take(rGlance);
                return d;
            }
            switch (e)
            {
            case kDance:
            case kCrewLine:
            {
                if (ev.inCar)
                    return dd < 10.0f && r < 30 ? take(rGlance) : d;
                if (dd > kRangeCrowd)
                    return d;
                const int crew = e == kCrewLine ? stack + 1 : stack; // a crew draws a bigger crowd
                if (p.kind == kBum)
                {
                    d.variant = (uint8_t)((ev.player + 1 + d.variant % 4) % kGrooveCount); // always joins, on another groove
                    return take(rJoinDance);
                }
                if (p.kind == kGang && p.gang == kGrove)
                    return take(r < 50 ? rJoinDance : rCheer);
                if (p.kind == kGang)
                {
                    // a rival: points and laughs; one close by may step up and challenge the dancer
                    if (e == kDance && cfg.challenges && dd <= kRangeChallenge + 1.0f && !calls.challengePed && mix(ev.seed, p.id ^ 0xC4A1u) % 4u == 0)
                    {
                        calls.challengePed = p.id, calls.challengePlayer = ev.player;
                        return d;
                    }
                    return r < 60 ? take(rLaugh) : take(rGlance);
                }
                const uint32_t join = crew >= 3 ? 35u : crew == 2 ? 20u : 10u;
                if (r < join)
                    return take(rJoinDance);
                if (r < join + 12)
                    return take(rFilm);
                if (r < join + 40)
                    return take(crew >= 2 ? rRate : rWatch);
                if (r < join + 60)
                    return take(rCheer); // claps along
                return dd < 15.0f ? take(rGlance) : d;
            }
            case kCheer:
            {
                if (dd > kRangeCrowd || ev.inCar)
                    return d;
                if (p.kind == kGang)
                    return r < 30 ? take(rGlance) : d;
                if (stack >= 3)
                    return take(r < 80 ? (dd > 8.0f ? rGather : rCheer) : rFilm);
                if (stack == 2)
                    return r < 50 ? take(rCheer) : r < 70 ? take(rWatch) : d;
                return r < 30u && dd < 15.0f ? take(rGlance) : d;
            }
            case kRaise:
                // a huddle: Grove members near join the chant; with guns out, civilians are shocked and some run
                if (p.kind == kGang && p.gang == kGrove && dd <= 15.0f)
                    return take(rChant);
                if (ev.armed && (p.kind == kCivMale || p.kind == kCivFemale || p.kind == kBum) && dd <= 20.0f)
                    return take(r < 20 ? rFlee : rShocked);
                return dd <= 12.0f && r < 40 ? take(rWatch) : d;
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
                        return provoked(ev, m, take, r);
                    return take(rFlinch);
                }
                if (dd > range)
                    return d;
                if (p.kind == kGang)
                {
                    if (isTarget)
                        return provoked(ev, m, take, r);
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

        // a lone gang member provoked: squares up; a second time within kHeatMs (anyone's): a fistfight
        template <class Take> Decision provoked(const Event &ev, PedMem &m, Take &take, uint32_t r)
        {
            m.flips.push_back({ev.player, ev.ms});
            if (cfg.gangWar >= 1 && m.flips.size() >= 2)
            {
                m.flips.clear();
                return take(rBrawl, true);
            }
            if (ev.emote == kFakePunch)
                return take(r < 60 ? rFlinch : rAngry);
            return take(rAngry, true);
        }

        std::deque<Event> events_;
        std::map<uint16_t, PedMem> peds_;
        std::map<int, int64_t> face_; // per player: dancing in a rival group's face since (ms; 0: not)
    };
}

// [sa] Wingman, the part without the game (header-only; tests/wingman/check.cpp, python3 tools/wingman_check.py).
//
// The calls and answers, the person's taste, a round's score and the ending, the slap's damage and knockout roll, the places the
// two CJs stand, the beat, and the wire format of co-op message type 14 (sa_net.cpp). The game side (animations, speech, the
// person's reactions, the key, the HUD) is sa_wingman.cpp; for players: docs/mods/wingman.md.
#pragma once

#include "game/sa_emotes_core.h" // the ped kinds, the hash and the beat the emotes mod uses (no game code)

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace gtasa::wingman
{
    constexpr int kMaxPlayers = 8; // the co-op seats (sa_net.cpp)

    // ---- timing -----------------------------------------------------------------------------------------------------------
    constexpr int kBeatMs = emotes::kBeatMs; // 100 a minute, the emotes mod's beat
    constexpr int kRounds = 3, kBeatsPerRound = 4;
    constexpr int kHitWindowMs = 150;     // a press this near its beat counts
    constexpr int kPressFromMs = -300, kPressToMs = 450; // a press this far from its beat belongs to it (later: too late)
    constexpr int kStartDelayMs = 600;    // the start goes out this long before beat 0
    constexpr int kInviteMs = 5000, kSilenceMs = 3000, kListenRefuseMs = 120000, kFanMs = 60000;
    constexpr int kSlapGapMs = 1000;      // the wingman is slapped this long after the star
    constexpr int kMaxFans = 3;           // fans per CJ (the emotes mod's cap; its fans count too)
    // beats: 0 the wingman calls, 1 the call plays out, 2 the star answers, 3 the person reacts
    enum Beat : int { bCall = 0, bShow = 1, bAnswer = 2, bReact = 3 };
    inline int beatOf(int round, int b) { return round * kBeatsPerRound + b; }
    inline int64_t beatMs(int64_t beat0, int beat) { return beat0 + (int64_t)beat * kBeatMs; }
    inline int comboBeats() { return kRounds * kBeatsPerRound; }

    // ---- ranges -----------------------------------------------------------------------------------------------------------
    constexpr float kRangePair = 3.0f;      // invite the CJ you face this near
    constexpr float kRangeTarget = 6.0f;    // the person: this near
    constexpr float kRangeHelp = 8.0f;      // other CJs this near back up or heckle; a fan this near cheers
    constexpr float kRangeFriend = 10.0f;   // a perfect combo's friend: of the same kind, this near the person
    constexpr float kRangeRing = 25.0f;     // no combo this near a Trash Talk fight
    constexpr float kLeaveAt = 4.0f;        // a CJ this far from his place has left
    constexpr float kStarGap = 1.5f, kWingSide = 0.8f;

    // ---- the four calls and their answers -------------------------------------------------------------------------------
    enum Dir : uint8_t { dNone = 0, dUp = 1, dLeft = 2, dRight = 3, dDown = 4, dCount = 5 };
    struct Anim
    {
        const char *name, *block; // block "ped" is always loaded
        bool partial;             // an upper-body animation over the stance (the gang-talk ones)
    };
    struct CallDef
    {
        const char *call, *answer; // what the HUD says
        Anim callAnim, answerAnim;
        int callLine, answerLine;  // speech contexts (CTX_GLOBAL_*)
    };
    namespace say
    {
        constexpr int kHiMale = 108, kInsultMale = 110, kInsultFemale = 111, kGangbangYes = 107, kAgreeGood = 162, kAnsNo = 163;
        constexpr int kDismiss = 164, kGreetMale = 166, kStateGood = 171, kBoxingCheer = 321, kPainPanic = 347, kArrest = 13;
    }
    inline const CallDef &callDef(int d)
    {
        // dup-ok: a table of the game's animation names and speech contexts, not code
        static const CallDef k[] = {
            {"-", "-", {"endchat_03", "ped", false}, {"endchat_03", "ped", false}, -1, -1},
            {"Big up", "Flex", {"Pointup_shout", "ON_LOOKERS", false}, {"riot_chant", "RIOT", false}, say::kBoxingCheer, say::kGangbangYes},
            {"Clap him up", "Show a step", {"bd_clap", "DANCING", false}, {"DAN_Left_A", "DANCING", false}, say::kAgreeGood, -1},
            {"Shout-out", "Cool nod", {"prtial_gngtlkH", "GANGS", true}, {"prtial_gngtlkD", "GANGS", true}, say::kStateGood, say::kGreetMale},
            {"Present him", "Smooth wave", {"endchat_03", "ped", false}, {"wave_loop", "ON_LOOKERS", false}, -1, say::kHiMale},
        };
        return k[d > 0 && d < dCount ? d : 0];
    }
    inline const char *arrow(int d)
    {
        static const char *const k[] = {"-", "^", "<", ">", "v"};
        return d > 0 && d < dCount ? k[d] : "-";
    }
    // the move stick (-128..127, y negative is up) as a call: past half, the nearer axis
    inline Dir stickDir(int sx, int sy)
    {
        if (std::abs(sx) < 64 && std::abs(sy) < 64)
            return dNone;
        if (std::abs(sx) > std::abs(sy))
            return sx < 0 ? dLeft : dRight;
        return sy < 0 ? dUp : dDown;
    }

    // ---- the person -------------------------------------------------------------------------------------------------------
    // the person's kind, from its ped type and model (the emotes mod's rule: cops, gangs, bums, civilians, the rest left alone)
    using emotes::Kind, emotes::kindOf, emotes::kCivMale, emotes::kCivFemale, emotes::kGang, emotes::kCop, emotes::kOther, emotes::kBum, emotes::kGrove;
    inline bool listens(Kind k) { return k == kCivMale || k == kCivFemale || k == kGang || k == kBum; }

    using emotes::mix, emotes::pedKey; // the same picks on every game

    // What the person thinks of each call: +1 loves it, -1 hates it, 0 does not care. Two loved, one hated, from (owner, id), so every
    // game gets the same; the kind leans it (gang members: Big up and Shout-out; civilians: Clap and Present; bums love all but one).
    struct Taste
    {
        int8_t of[dCount] = {};
        int loved() const
        {
            int n = 0;
            for (int d = 1; d < dCount; ++d)
                n += of[d] > 0;
            return n;
        }
    };
    inline Taste tasteOf(int owner, uint16_t id, Kind k, int gang)
    {
        Taste t;
        const uint32_t h = mix(pedKey(owner, id), 0x7A57Eu);
        if (k == kBum)
        {
            for (int d = 1; d < dCount; ++d)
                t.of[d] = 1;
            t.of[dDown] = -1; // bums love everything but being presented to
            return t;
        }
        // the leaning pair: the kind's favourites come first, then the others in an order from the hash
        int order[4];
        if (k == kGang && gang != kGrove)
            order[0] = dUp, order[1] = dRight, order[2] = dLeft, order[3] = dDown;
        else if (k == kGang)
            order[0] = dRight, order[1] = dUp, order[2] = dDown, order[3] = dLeft;
        else
            order[0] = dLeft, order[1] = dDown, order[2] = dRight, order[3] = dUp;
        // one time in four the second favourite swaps with a later one: people differ
        if (h % 4u == 0)
            std::swap(order[1], order[2 + (h >> 4) % 2u]);
        t.of[order[0]] = 1, t.of[order[1]] = 1;
        t.of[order[2 + (h >> 8) % 2u]] = -1;
        return t;
    }

    // ---- following: the Wingman key at somebody on the street (no other CJ needed) ---------------------------------------
    constexpr float kRangeRecruit = 3.0f; // they stand this near in front
    constexpr int kMaxFollowers = 7;      // the game's groups hold a leader and seven
    enum Recruit : uint8_t { rcJoins = 0, rcCop, rcNo, rcBusy, rcFull };
    // `free`: nobody else's (a script's, another player's fan, in a combo); `sore`: slapped a pair lately; `followers`: walking with the CJ now
    inline Recruit recruitAnswer(Kind k, bool free, bool sore, int followers)
    {
        if (k == kCop)
            return rcCop;
        if (!listens(k) || sore)
            return rcNo;
        if (!free)
            return rcBusy;
        return followers >= kMaxFollowers ? rcFull : rcJoins;
    }
    // (dx, dy) from somebody who looks along `head` (radians) lies within 35 degrees of that; right on top of them counts
    inline bool facing(float dx, float dy, float head)
    {
        const float d = std::sqrt(dx * dx + dy * dy);
        return d < 0.5f || (dx * std::cos(head) + dy * std::sin(head)) / d >= std::cos(35.0f * 0.0174533f);
    }

    // ---- scoring ----------------------------------------------------------------------------------------------------------
    struct Press
    {
        uint8_t dir = dNone;
        bool hit = false; // within kHitWindowMs of its beat
    };
    inline bool onBeat(int offMs) { return std::abs(offMs) <= kHitWindowMs; }
    constexpr int kMaxBackup = 1, kMaxHeckle = 2; // per round, from all the other CJs together
    // A round: the wingman's call on the beat +1; the star's answer, the same direction on the beat +1 (only for a call that landed);
    // the person's taste of a call that landed +1 / -1; backup +1 (at most 1), heckles -1 each (at most 2). From -3 to 4.
    inline int roundScore(const Press &call, const Press &answer, const Taste &t, int backups, int heckles)
    {
        int s = 0;
        const bool landed = call.hit && call.dir > dNone && call.dir < dCount;
        if (landed)
        {
            s += 1;
            if (answer.hit && answer.dir == call.dir)
                s += 1;
            s += t.of[call.dir];
        }
        s += std::clamp(backups, 0, kMaxBackup);
        s -= std::clamp(heckles, 0, kMaxHeckle);
        return s;
    }
    enum Ending : uint8_t { eNone = 0, eSlap = 1, eShrug = 2, eFollow = 3, eFriend = 4, eFull = 5, eRefused = 6 };
    // the total: 9 or more a fan and a friend, 6 to 8 a fan, 3 to 5 a shrug, 2 or less a slap (a shrug when slaps are off). A star
    // with a full crew gets the cheer but no fan (eFull).
    inline Ending ending(int total, bool slaps, int starFans)
    {
        if (total >= 6)
            return starFans >= kMaxFans ? eFull : total >= 9 ? eFriend : eFollow;
        if (total >= 3)
            return eShrug;
        return slaps ? eSlap : eShrug;
    }
    // the round's reaction: 3 or more a laugh and a clap, 1 or 2 keeps watching, 0 or less a head shake
    enum RoundReact : uint8_t { rrWatch = 0, rrLove = 1, rrMeh = 2 };
    inline RoundReact roundReact(int score) { return score >= 3 ? rrLove : score >= 1 ? rrWatch : rrMeh; }

    // ---- the slap ---------------------------------------------------------------------------------------------------------
    constexpr float kKoHealth = 25.0f; // at or under this, a slap can knock out for good
    struct SlapResult
    {
        float health;  // after the slap
        bool knockout; // dead
    };
    // `damage` health off; a CJ at or under kKoHealth before the slap is knocked out with `killPct` % (the roll from the combo's seed
    // and the player, so every screen agrees); otherwise the slap leaves at least 1 health.
    inline bool koRoll(uint32_t seed, int player, int killPct) { return (int)(mix(seed, 0x51A9u + (uint32_t)player) % 100u) < std::clamp(killPct, 0, 100); }
    inline SlapResult slap(float health, int damage, int killPct, uint32_t seed, int player)
    {
        if (health <= 0.0f)
            return {health, false};
        if (health <= kKoHealth && koRoll(seed, player, killPct))
            return {0.0f, true};
        return {std::max(1.0f, health - (float)std::max(damage, 0)), false};
    }

    // ---- places -----------------------------------------------------------------------------------------------------------
    // The star stands kStarGap in front of the person, facing them; the wingman kWingSide to the star's side (the side he is on now),
    // half turned toward the star. Headings in degrees (the game's: 0 north, counter-clockwise).
    struct Place
    {
        float x, y, heading;
    };
    inline float headingTo(float fx, float fy, float tx, float ty)
    {
        float deg = std::atan2(-(tx - fx), ty - fy) * 57.29578f;
        return deg < 0 ? deg + 360.0f : deg;
    }
    inline void places(float px, float py, float sx, float sy, float wx, float wy, Place &star, Place &wing)
    {
        float dx = sx - px, dy = sy - py;
        float d = std::sqrt(dx * dx + dy * dy);
        if (d < 0.05f)
            dx = 0, dy = 1, d = 1;
        dx /= d, dy /= d;
        star = {px + dx * kStarGap, py + dy * kStarGap, headingTo(px + dx * kStarGap, py + dy * kStarGap, px, py)};
        // a side of the star (perpendicular to the line to the person): the one the wingman is on now
        const float rx = dy, ry = -dx;
        const float side = ((wx - star.x) * rx + (wy - star.y) * ry) >= 0 ? 1.0f : -1.0f;
        wing.x = star.x + rx * side * kWingSide + dx * 0.3f;
        wing.y = star.y + ry * side * kWingSide + dy * 0.3f;
        // half turned toward the star: between facing the person and facing the star
        const float toPerson = headingTo(wing.x, wing.y, px, py), toStar = headingTo(wing.x, wing.y, star.x, star.y);
        float diff = toStar - toPerson;
        while (diff > 180.0f)
            diff -= 360.0f;
        while (diff < -180.0f)
            diff += 360.0f;
        wing.heading = toPerson + diff * 0.5f;
        if (wing.heading < 0)
            wing.heading += 360.0f;
        if (wing.heading >= 360.0f)
            wing.heading -= 360.0f;
    }

    // ---- the host's settings (every game plays by the host's) ----------------------------------------------------------
    struct Config
    {
        bool slaps = true, heat = true;
        int damage = 15;  // health a slap takes, 0..30
        int killPct = 35; // % a slap knocks out a CJ at or under kKoHealth
    };

    // ---- the wire: the body of a co-op message of type 14 (after its 8-byte header) --------------------------------------
    // The first byte names the kind; a game that does not know a kind (or gets one of the wrong size) drops it.
    enum Sub : uint8_t { kSubWing = 1, kSubConfig = 2 };
    enum WingKind : uint8_t
    {
        wInvite = 1, // the wingman's game: star = the CJ asked
        wJoin = 2,   // the star's game
        wAsk = 3,    // the wingman's game: owner + ped = the person, seed = the combo's
        wAnswer = 4, // the person's owner: value 1 listens, 0 refuses (dir 1: a cop waved them off), 2 busy with another pair
        wStart = 5,  // the wingman's game: offMs = ms from beat 0 at the sending (negative: it starts soon)
        wCall = 6,   // the wingman's game: round, dir (0: none), value 1 on the beat, offMs
        wReply = 7,  // the star's game: round, dir, value 1 on the beat, offMs
        wRound = 8,  // the owner: round, value = the round's score, dir = the reaction (RoundReact)
        wResult = 9, // the owner: value = the total, dir = the ending, seed's low 16 bits = the friend (0: none)
        wHelp = 10,  // the owner: round, value +1 backup / -1 heckle, dir = the helper (player)
        wLeave = 11, // a CJ's game: value = who left (the other is left hanging)
        wEnd = 12,   // anyone: the combo ends with no verdict (value: why)
        wKo = 13,    // a CJ's game: value = the player the slap knocked out
    };
    enum EndWhy : uint8_t { endNobody = 1, endMission = 2, endPerson = 3, endSilent = 4, endOff = 5, endRing = 6 };
#pragma pack(push, 1)
    struct WingMsg
    {
        uint8_t sub; // kSubWing
        uint8_t kind, wingman, star;
        uint32_t seq;    // per sender; each body goes out 3 times
        uint32_t combo;  // the wingman's: wingman << 24 | his combo count
        uint16_t ped;    // the owner's id for the person
        uint8_t owner, round;
        int8_t value;
        uint8_t dir;
        int16_t offMs;
        uint32_t seed;
    };
    struct ConfigMsg
    {
        uint8_t sub; // kSubConfig
        uint8_t slaps, heat, damage;
        uint32_t seq;
        uint8_t killPct, reserved[3];
    };
#pragma pack(pop)
    static_assert(sizeof(WingMsg) == 24 && sizeof(ConfigMsg) == 12, "wire sizes");
    inline uint32_t comboId(int wingman, uint32_t count) { return (uint32_t)wingman << 24 | (count & 0xFFFFFFu); }

    // ---- the combo as every game follows it ------------------------------------------------------------------------------
    // The owner adds the rounds up and gives the verdict; every game keeps the same record to show it.
    struct Tally
    {
        Press call[kRounds], answer[kRounds];
        bool callHeard[kRounds] = {}, answerHeard[kRounds] = {};
        int backups[kRounds] = {}, heckles[kRounds] = {};
        int score[kRounds] = {};
        bool scored[kRounds] = {};
        int bonus = 0; // a fan of the star cheering nearby: +1 once
        int total() const
        {
            int t = bonus;
            for (int r = 0; r < kRounds; ++r)
                t += score[r];
            return t;
        }
        // the owner: one more backup / heckle in round r (false: the round's cap is reached)
        bool help(int r, int value)
        {
            if (r < 0 || r >= kRounds)
                return false;
            if (value > 0)
                return backups[r] < kMaxBackup ? (++backups[r], true) : false;
            return heckles[r] < kMaxHeckle ? (++heckles[r], true) : false;
        }
        int scoreRound(int r, const Taste &t)
        {
            score[r] = roundScore(call[r], answer[r], t, backups[r], heckles[r]);
            scored[r] = true;
            return score[r];
        }
    };
}

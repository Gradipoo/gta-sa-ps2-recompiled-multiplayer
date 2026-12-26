#pragma once
// [sa] Co-op story missions (sa_coopstory.h): the wire and the skip vote, with no game in them (tests/coopstory/check.cpp).
//
// The host's story is the group's: the host sends its story state (co-op message type 18, sa_net.cpp) twice a second and at once
// when it changes; a joiner sends its vote while a shared cutscene runs. Whole state each time, so a lost packet is replaced by
// the next one.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace gtasa::coopstory
{
#pragma pack(push, 1)
    struct TextMsg // [sa fork] one of the texts before the state's newest one
    {
        uint16_t op;
        int16_t flag;
        int32_t time;
        char label[8];
        int32_t number; // 01E3 PRINT_WITH_NUMBER_BIG: the number in it
    };
    constexpr int kMostDoors = 8; // [sa fork]
    constexpr int kTextsBefore = 7; // [sa fork] so a state carries the last eight
    struct StateMsg // host -> joiners
    {
        uint8_t sub;        // kSubState
        uint8_t flags;      // kOnMission | kInCutscene | kSkipping | kLoadsCutscene
        int16_t mission;    // the mission table index (the operand of 0417), -1: none
        uint32_t missionSeq; // +1 for each mission the host starts
        uint32_t cutSeq;    // +1 for each cutscene the host starts
        uint8_t votes, needed; // the skip vote of cutscene cutSeq
        uint8_t ended;      // the host's missions ended so far (mod 256): a change is one more ended
        uint8_t cutArea;    // the interior the host's cutscene plays in (its last SELECT_INTERIOR 04BB before START_CUTSCENE)
        float x, y, z;      // the host's CJ
        char cutName[8];    // the cutscene's name (LOAD_CUTSCENE), not terminated when 8 long
        float cutOffset[3]; // where the cutscene plays (SET_CUTSCENE_OFFSET 0244); all 0: not given
        char missionText[8]; // the mission's text table (LOAD_MISSION_TEXT 054C): the texts below and the cutscene's subtitles
        uint32_t textSeq;   // +1 for each text the host's mission shows
        uint16_t textOp;    // the command that showed it: 00BC PRINT_NOW, 00BA PRINT_BIG, 03E5 PRINT_HELP, [sa fork] 01E3 PRINT_WITH_NUMBER_BIG (textNumber)
        int16_t textFlag;   // its third operand (PRINT_NOW / PRINT_BIG: the style or flag)
        int32_t textTime;   // its time in ms
        char textLabel[8];  // its key in the text table
        char specials[10][8]; // the story's special characters the host loaded (LOAD_SPECIAL_CHARACTER 023C) in slots 1..10
                              // (models 290..299): "SMOKE", "SWEET" ...; empty: none
        // ---- [0.4.2] appended (kStateSizeV1 before): an older host sends only the part above, an older joiner reads only that ----
        uint8_t area;         // the interior the host's CJ is in now (CGame::currArea, 0: outside; walking in at an entrance counts)
        uint8_t passHasNumber; // 0: the number below was in a variable the host could not read (joiners show the text without it)
        int16_t passStyle;    // the "mission passed" text's style (01E3's fourth operand)
        uint32_t passSeq;     // +1 for each "mission passed" text the host's mission shows (01E3 PRINT_WITH_NUMBER_BIG M_PASS..)
        char passLabel[8];    // its key: M_PASS (cash), M_PASSR (respect) ...
        int32_t passNumber;   // its number (the cash or the respect)
        int32_t passTime;     // its time in ms
        uint8_t jumpSeq;      // [0.5.1] +1 each time the mission put the host somewhere else (a jump within one frame of its game)
        uint8_t wantedSeq;    // [sa fork] +1 for each time the mission sets or clears the wanted level
        uint8_t wanted;       // what the last one made of it: 0 to 6, | kAtLeast: only when it is less
        uint8_t riots;        // [sa fork] 1: the host's streets riot (06C8), in a mission or not
        int32_t textNumber;   // [sa fork] the newest text's number
        TextMsg before[kTextsBefore]; // [sa fork] the texts textSeq - 1, textSeq - 2 ...: two in one frame, or a state that got lost; op 0: none
        // [sa fork] the police limits the mission has set (01F0 SET_MAX_WANTED_LEVEL, 03C7 SET_WANTED_MULTIPLIER): see limitsOf
        uint8_t limits;       // kLimitMax | kLimitCrime: which of the two
        uint8_t maxWanted;    // 0 to 6 stars
        uint8_t reserved3[2];
        float crime;          // how fast stars come: 1 is the game's own
        char doors[kMostDoors][8]; // [sa fork] the entrances the mission has open (07FB SWITCH_ENTRY_EXIT), by name as its script writes it; empty: none
    };
    struct VoteMsg // joiner -> host
    {
        uint8_t sub; // kSubVote
        uint8_t roams; // [sa fork] 1: no vote: this player walks around meanwhile, and is not asked about skipping
        uint8_t reserved[2];
        uint32_t cutSeq; // the cutscene voted on, or walked around during (that may be the next one: sceneOf)
    };
#pragma pack(pop)
    constexpr size_t kStateSizeV1 = 156; // StateMsg before the 0.4.2 fields (area, mission passed)
    static_assert(sizeof(TextMsg) == 20 && sizeof(StateMsg) == 188 + kTextsBefore * sizeof(TextMsg) + 8 + 8 * kMostDoors && offsetof(StateMsg, area) == kStateSizeV1 && sizeof(VoteMsg) == 8, "wire sizes");
    // A host's state as received (n bytes): whole, or an older host's first kStateSizeV1 with the rest zero. False: too short.
    inline bool readState(const uint8_t *body, size_t n, StateMsg &out)
    {
        if (n < kStateSizeV1)
            return false;
        std::memset(&out, 0, sizeof out);
        std::memcpy(&out, body, std::min(n, sizeof out));
        return true;
    }
    // [sa fork] The texts of a state that come after number `seen`, the oldest first; at most those the state still carries
    inline std::vector<TextMsg> textsSince(const StateMsg &s, uint32_t seen)
    {
        std::vector<TextMsg> out;
        const uint32_t many = s.textSeq - seen;
        for (uint32_t back = std::min<uint32_t>(many, kTextsBefore + 1); back-- > 0;)
        {
            TextMsg t{};
            if (back)
                t = s.before[back - 1];
            else
                t.op = s.textOp, t.flag = s.textFlag, t.time = s.textTime, t.number = s.textNumber, std::memcpy(t.label, s.textLabel, 8);
            if (t.op && t.label[0])
                out.push_back(t);
        }
        return out;
    }
    constexpr int kSpecialModel0 = 289; // slot k (1..10) is model 289 + k
    constexpr uint8_t kSubState = 1, kSubVote = 2;
    constexpr uint8_t kOnMission = 1, kInCutscene = 2, kSkipping = 4, kLoadsCutscene = 8; // [sa fork] kLoadsCutscene: the next one (cutSeq + 1), with its name, its start is still to come
    // [sa fork] the number of the cutscene the host plays or loads, 0: none
    inline uint32_t sceneOf(const StateMsg &s) { return (s.flags & kInCutscene) ? s.cutSeq : (s.flags & kLoadsCutscene) ? s.cutSeq + 1 : 0u; }

    // [sa fork] The mission's word on the wanted level (0110 clears it, 010D sets it, 010E sets it unless it is higher). Two that come before the
    // friends have heard of the first (`before`: that one) are told as one.
    constexpr uint8_t kAtLeast = 8;
    inline uint8_t wantedWord(int32_t level, bool atLeast) { return (uint8_t)(std::clamp(level, 0, 6) | (atLeast ? kAtLeast : 0)); }
    inline uint8_t wantedBoth(uint8_t before, uint8_t now) { return now & kAtLeast ? (uint8_t)((before & kAtLeast) | std::max(before & 7, now & 7)) : now; }
    inline int wantedLevel(uint8_t word) { return std::min(word & 7, 6); }

    // [sa fork] The mission's police limits, as heard; -1: the mission has set none (or not one the game knows)
    constexpr uint8_t kLimitMax = 1, kLimitCrime = 2;
    struct Limits
    {
        int max = -1;
        float crime = -1.0f;
    };
    inline Limits limitsOf(const StateMsg &s)
    {
        Limits l;
        if ((s.limits & kLimitMax) && s.maxWanted <= 6)
            l.max = s.maxWanted;
        if ((s.limits & kLimitCrime) && s.crime >= 0.0f && s.crime <= 100.0f) // no NaN either
            l.crime = s.crime;
        return l;
    }

    // [sa fork] Whether the streets riot: the host's word counts in a joiner's game while it follows the host's story, and its own comes back after it.
    // Its own scripts may change theirs meanwhile: what is found there and was not put there is this player's own.
    struct Riots
    {
        int own = -1; // -1: nothing is put there
        uint8_t put = 0;
        uint8_t next(bool follow, bool hosts, uint8_t is) // what goes there now
        {
            if (own >= 0 && is != put)
                own = is;
            if (!follow)
                return own < 0 ? is : static_cast<uint8_t>(std::exchange(own, -1));
            if (own < 0)
                own = is;
            return put = hosts ? 1 : 0;
        }
    };

    // [sa fork] The entrances the mission has open: the latest word on each name counts; of more than kMostDoors the oldest goes.
    inline bool doorName(const std::string &name)
    {
        return !name.empty() && name.size() <= 8 && std::all_of(name.begin(), name.end(), [](char c) { return c > ' ' && c < 127; });
    }
    struct Doors
    {
        std::vector<std::string> open;
        bool note(const std::string &name, bool opens) // true: news
        {
            if (!doorName(name))
                return false;
            const auto it = std::find(open.begin(), open.end(), name);
            if (opens == (it != open.end()))
                return false;
            if (!opens)
                return open.erase(it), true;
            if (open.size() >= kMostDoors)
                open.erase(open.begin());
            return open.push_back(name), true;
        }
        void tell(StateMsg &s) const
        {
            std::memset(s.doors, 0, sizeof s.doors);
            for (size_t k = 0; k < open.size() && k < kMostDoors; ++k)
                std::memcpy(s.doors[k], open[k].data(), std::min<size_t>(8, open[k].size()));
        }
    };
    inline std::vector<std::string> doorsOf(const StateMsg &s)
    {
        std::vector<std::string> out;
        for (const char (&d)[8] : s.doors)
        {
            const std::string name(d, std::find(d, d + 8, '\0'));
            if (doorName(name))
                out.push_back(name);
        }
        return out;
    }

    // [sa fork] A joiner's shots at a thing the host's mission has made (its copy here, sa_storyprops.h): joiner -> host
    constexpr uint8_t kSubHit = 7, kSubBuild = 8;
#pragma pack(push, 1)
    struct HitMsg
    {
        uint8_t sub, weapon, times, reserved; // times: a shotgun's pellets, or shots that came in one frame
        uint32_t which;                       // Prop::which
        float from[3], at[3];                 // where the bullet came from, where it hit
    };
    // [sa fork] What the mission's script does to a building of the map: another model in its place (03B6), or there / not there (0363). host -> joiners
    struct Swap
    {
        float pos[3], radius;
        uint16_t base, now;  // the model that stood there, the one that stands there now (0363: both the model)
        uint8_t there;       // 0363: 0 or 1; kOtherModel: 03B6
        uint8_t reserved[3];
        bool operator==(const Swap &o) const { return !std::memcmp(this, &o, sizeof o); }
    };
#pragma pack(pop)
    static_assert(sizeof(HitMsg) == 32 && sizeof(Swap) == 24, "wire sizes");
    constexpr uint8_t kOtherModel = 2, kMostTimes = 30;
    constexpr size_t kMostSwaps = 12;
    inline bool placeOk(const float (&v)[3])
    {
        return std::all_of(v, v + 3, [](float f) { return f > -10000.0f && f < 10000.0f; }); // (no NaN either)
    }
    // false: not such a message, or one no game would send
    inline bool readHit(const uint8_t *body, size_t n, HitMsg &h)
    {
        if (n != sizeof h || body[0] != kSubHit)
            return false;
        std::memcpy(&h, body, sizeof h);
        const bool gun = (h.weapon >= 22 && h.weapon <= 34) || h.weapon == 38;
        return gun && h.times >= 1 && h.times <= kMostTimes && placeOk(h.from) && placeOk(h.at) && std::hypot(h.from[0] - h.at[0], h.from[1] - h.at[1], h.from[2] - h.at[2]) < 400.0f;
    }
    inline bool swapOk(const Swap &s)
    {
        return placeOk(s.pos) && s.radius > 0.0f && s.radius <= 300.0f && s.base && s.now && s.there <= kOtherModel && (s.there == kOtherModel || s.base == s.now);
    }
    inline bool samePlace(const Swap &x, const Swap &y)
    {
        return x.base == y.base && (x.there == kOtherModel) == (y.there == kOtherModel) && std::hypot(x.pos[0] - y.pos[0], x.pos[1] - y.pos[1], x.pos[2] - y.pos[2]) < 0.1f;
    }
    // The script's next word on a building joins what it has said before: `base` stays what stood there first, so that it can be put back
    inline void noteSwap(std::vector<Swap> &all, Swap s)
    {
        if (!swapOk(s))
            return;
        if (s.there == kOtherModel)
            for (Swap &o : all)
            {
                Swap first = s;
                first.base = o.base;
                if (samePlace(o, first) && o.now == s.base)
                    return void(o.now = s.now);
            }
        else
            for (Swap &o : all)
                if (samePlace(o, s))
                    return void(o.there = s.there);
        if (all.size() < kMostSwaps)
            all.push_back(s);
    }
    inline std::vector<uint8_t> packSwaps(const std::vector<Swap> &all)
    {
        const size_t many = std::min(all.size(), kMostSwaps);
        std::vector<uint8_t> b{kSubBuild, static_cast<uint8_t>(many), 0, 0};
        b.resize(4 + many * sizeof(Swap));
        if (many)
            std::memcpy(b.data() + 4, all.data(), many * sizeof(Swap));
        return b;
    }
    inline bool readSwaps(const uint8_t *body, size_t n, std::vector<Swap> &out)
    {
        if (n < 4 || body[0] != kSubBuild || body[1] > kMostSwaps || n != 4 + body[1] * sizeof(Swap))
            return false;
        std::vector<Swap> all(body[1]);
        if (!all.empty())
            std::memcpy(all.data(), body + 4, all.size() * sizeof(Swap));
        if (!std::all_of(all.begin(), all.end(), swapOk))
            return false;
        out = std::move(all);
        return true;
    }

    // more than half of the players in the game (the host counts)
    inline int votesNeeded(int players) { return std::max(1, players) / 2 + 1; }

    // The skip vote of one cutscene (the host keeps it). A player votes by pressing skip; a vote counts for the cutscene it was cast
    // in only, and a player that leaves takes its vote along.
    class SkipVote
    {
    public:
        void begin(uint32_t cut)
        {
            m_cut = cut;
            m_voters.clear();
            m_passed = false;
        }
        uint32_t cut() const { return m_cut; }
        // false: not this cutscene's (a late vote for the last one) or already counted
        bool add(int player, uint32_t cut)
        {
            if (cut != m_cut || m_cut == 0)
                return false;
            return m_voters.insert(player).second;
        }
        // [sa fork] this player walks around during cutscene `cut` (told before it starts, too): not one of those who are asked. True: news
        bool roams(int player, uint32_t cut)
        {
            if (cut == 0 || (cut != m_cut && cut != m_cut + 1))
                return false;
            uint32_t &of = m_roams[player];
            return std::exchange(of, cut) != cut;
        }
        int watching(const std::set<int> &players) const // how many of them see the cutscene; the vote is theirs
        {
            return (int)std::count_if(players.begin(), players.end(), [this](int p) {
                const auto it = m_roams.find(p);
                return it == m_roams.end() || it->second != m_cut;
            });
        }
        void keepOnly(const std::set<int> &players) // the players still in the game
        {
            for (auto it = m_roams.begin(); it != m_roams.end();)
                it = players.count(it->first) ? std::next(it) : m_roams.erase(it);
            for (auto it = m_voters.begin(); it != m_voters.end();)
                it = players.count(*it) ? std::next(it) : m_voters.erase(it);
        }
        int votes() const { return (int)m_voters.size(); }
        bool voted(int player) const { return m_voters.count(player) != 0; }
        // true once, the first time the votes reach more than half of `players`
        bool passNow(int players)
        {
            if (m_passed || m_cut == 0 || votes() < votesNeeded(players))
                return false;
            m_passed = true;
            return true;
        }
        bool passed() const { return m_passed; }

    private:
        uint32_t m_cut = 0;
        std::set<int> m_voters;
        std::map<int, uint32_t> m_roams; // [sa fork] player -> the last cutscene they walk around during
        bool m_passed = false;
    };

    // A pad button's press (active low bit `mask` goes from up to down) seen across polls.
    struct Edge
    {
        bool down = false;
        bool press(uint16_t btns, uint16_t mask)
        {
            const bool now = !(btns & mask);
            const bool edge = now && !down;
            down = now;
            return edge;
        }
    };

    // Where a joiner stands next to the host: a ring around the host's CJ by seat, 2 m out.
    inline void besideHost(int seat, float hx, float hy, float &x, float &y)
    {
        static const float kDir[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {0.7f, 0.7f}, {-0.7f, 0.7f}, {0.7f, -0.7f}, {-0.7f, -0.7f}};
        const float *d = kDir[(seat < 0 ? 0 : seat) % 8];
        x = hx + 2.0f * d[0];
        y = hy + 2.0f * d[1];
    }

    // [sa fork] The host's cutscene, for a friend who walks in it: the one of its people and things (`all`: where they stand) with the least way to the others.
    // Counted up to 100 m each, so that one who waits far off for their turn does not pull it away. -1: there are none.
    inline int middleOf(const std::vector<std::array<float, 3>> &all)
    {
        int best = -1;
        float least = 0.0f;
        for (size_t k = 0; k < all.size(); ++k)
        {
            float way = 0.0f;
            for (const auto &o : all)
                way += std::min(100.0f, std::hypot(o[0] - all[k][0], o[1] - all[k][1], o[2] - all[k][2]));
            if (best < 0 || way < least)
                best = static_cast<int>(k), least = way;
        }
        return best;
    }
    // Where they are put first, from that middle: beside it as the camera sees it (`toX`, `toY`: from the middle to the camera), not in front of it. Each seat
    // begins at another spot; the first one with a floor is taken.
    inline std::vector<std::array<float, 2>> stageSpots(int seat, float toX, float toY)
    {
        const float len = std::hypot(toX, toY), cx = len > 0.01f ? toX / len : 0.0f, cy = len > 0.01f ? toY / len : 1.0f;
        constexpr float kSpots[8][2] = {{2.0f, 0.0f}, {-2.0f, 0.0f}, {2.0f, 1.5f}, {-2.0f, 1.5f}, {2.0f, -1.5f}, {-2.0f, -1.5f}, {3.2f, 0.0f}, {-3.2f, 0.0f}}; // to the side, toward the camera
        std::vector<std::array<float, 2>> out;
        for (int k = 0; k < 8; ++k)
        {
            const float *s = kSpots[(std::max(0, seat) + k) % 8];
            out.push_back({s[0] * cy + s[1] * cx, -s[0] * cx + s[1] * cy});
        }
        return out;
    }

    // [sa fork] Where a joiner's car is put when the mission starts or moves the host: `nodes` are the road's points around the host, as the game gave
    // them. Each player begins with another one, never nearer to the host than kRoadClear; the first of the list that is free is taken. `turned`: `heading` (degrees,
    // 0 north, against the clock) is along the road, to the next point; without another point near, the car keeps its own.
    struct RoadSpot
    {
        float pos[3];
        float heading;
        bool turned;
    };
    constexpr float kRoadAway = 60.0f, kRoadClear = 8.0f, kRoadLevel = 25.0f;
    inline std::vector<RoadSpot> roadSpots(const std::vector<RoadSpot> &nodes, const float host[3], int seat)
    {
        const auto apart = [](const float *a, const float *b) { return std::hypot(a[0] - b[0], a[1] - b[1]); };
        std::vector<RoadSpot> all, own, out;
        for (const RoadSpot &n : nodes)
            if (apart(n.pos, host) <= kRoadAway && std::fabs(n.pos[2] - host[2]) <= kRoadLevel && // (no NaN either)
                std::none_of(all.begin(), all.end(), [&](const RoadSpot &o) { return apart(o.pos, n.pos) < kRoadClear; }))
                all.push_back({{n.pos[0], n.pos[1], n.pos[2]}, 0.0f, false});
        std::sort(all.begin(), all.end(), [&](const RoadSpot &a, const RoadSpot &b) { return apart(a.pos, host) < apart(b.pos, host); });
        // `on` metres along the road from it
        const auto put = [&](const RoadSpot &n, float on) {
            const RoadSpot *next = nullptr;
            for (const RoadSpot &o : all)
                if (const float d = apart(o.pos, n.pos); d > 0.0f && (!next || d < apart(next->pos, n.pos)))
                    next = &o;
            RoadSpot s = n;
            if (next)
            {
                const float part = on / apart(next->pos, n.pos);
                for (int k = 0; k < 3; ++k)
                    s.pos[k] += (next->pos[k] - n.pos[k]) * part;
                s.turned = true, s.heading = std::atan2(n.pos[0] - next->pos[0], next->pos[1] - n.pos[1]) * 57.29578f;
                if (part > 0.6f)
                    return;
            }
            else if (on != 0.0f)
                return;
            if (apart(s.pos, host) >= kRoadClear)
                out.push_back(s);
        };
        for (const RoadSpot &n : all)
            if (apart(n.pos, host) >= kRoadClear)
                own.push_back(n);
        const size_t many = own.size(), first = static_cast<size_t>(std::max(1, seat) - 1);
        if (!many)
            return out;
        put(own[first % many], kRoadClear * static_cast<float>(first / many));
        for (size_t k = 0; k < many; ++k) // taken: a car's length on from one of them, which is nobody's first
            put(own[(first + k) % many], kRoadClear * static_cast<float>(first / many + 1));
        for (size_t k = 0; first >= many && k < 2 * many; ++k) // more drivers than places: any that is free
            put(own[(first + k) % many], k < many ? kRoadClear : 0.0f);
        return out;
    }

    // [sa fork] One of the looks after a cutscene (or the hospital: `fell`): is this player, `apart` metres from the host, brought to them? Only when the
    // host has gone on since then (`hostWent` metres); who walked away from a host who stands there is not.
    constexpr float kNearM = 20.0f; // together
    inline bool leftBehind(float apart, float hostWent, bool fell) { return apart > kNearM && (fell || hostWent > kNearM); }

    // [sa fork] The host's cutscene is over: is a player who walked around meanwhile, `apart` metres from the host, put beside them? Who is dead or
    // arrested comes back from the hospital or the police station (leftBehind), who went into a building stays there, and after the mission everybody
    // is on their own.
    inline bool backFromRoaming(float apart, bool onMission, bool down, bool inBuilding) { return onMission && !down && !inBuilding && apart > kNearM; }

    // A text label operand at `p` (at most `n` bytes): a raw 8-byte label, or type 9 (8 bytes) / 14 (length byte, then text) / 15
    // (16 bytes). Its upper-case text in `out` (9 bytes, at most 8 characters kept) and its length in the script; false when unknown.
    // [sa fork] `asWritten`: its small letters stay small.
    inline bool labelOperand(const uint8_t *p, size_t n, char out[9], size_t &len, bool asWritten = false)
    {
        std::memset(out, 0, 9);
        if (n == 0)
            return false;
        size_t at = 0, width = 8;
        if (p[0] == 9)
            at = 1, width = 8;
        else if (p[0] == 14 && n > 1)
            at = 2, width = p[1];
        else if (p[0] == 15)
            at = 1, width = 16;
        else if (p[0] < 32)
            return false; // another operand type
        len = at + width;
        for (size_t i = 0; i < width && i < 8 && at + i < n && p[at + i]; ++i)
        {
            const char c = (char)p[at + i];
            out[i] = (c >= 'a' && c <= 'z' && !asWritten) ? (char)(c - 32) : c;
        }
        return len <= n;
    }

    // [sa fork] A text held in a script variable at `p`: types 10 / 11 (8 bytes, global / local), 16 / 17 (16 bytes) and arrays of them (12 / 13,
    // 18 / 19: base, index variable, size, flags; 0x80: the index is a global), as sa_cleo.cpp reads them. `at`: a global's byte offset in the
    // script space, a local's index. `word(global, at)`: the value of a variable. False: no such operand, or outside its array.
    template <class Word>
    bool textVariable(const uint8_t *p, size_t n, Word word, bool &global, uint32_t &at, size_t &len)
    {
        const uint8_t t = n ? p[0] : 0;
        const auto u16 = [p](size_t k) { return (uint32_t)(p[k] | p[k + 1] << 8); };
        if ((t == 10 || t == 11 || t == 16 || t == 17) && n >= 3)
            return global = !(t & 1), at = u16(1), len = 3, true;
        if ((t != 12 && t != 13 && t != 18 && t != 19) || n < 7)
            return false;
        global = !(t & 1), len = 7;
        const uint32_t index = word((p[6] & 0x80) != 0, u16(3)), words = t < 16 ? 2u : 4u;
        if (index >= (p[5] ? p[5] : 256u))
            return false;
        at = u16(1) + index * words * (global ? 4u : 1u);
        return true;
    }

    // The cutscene name from LOAD_CUTSCENE's operand bytes `p` (at most `n`): see labelOperand.
    inline void cutsceneName(const uint8_t *p, size_t n, char out[9])
    {
        size_t len = 0;
        labelOperand(p, n, out, len);
    }

    // A float operand at `p` (type 6: 4 bytes): false for anything else.
    inline bool floatOperand(const uint8_t *p, size_t n, float &v, size_t &len)
    {
        if (n < 5 || p[0] != 6)
            return false;
        std::memcpy(&v, p + 1, 4), len = 5;
        return true;
    }

    // An integer operand at `p` (type byte, then the value): its value and its length, false for a variable or anything else.
    inline bool intOperand(const uint8_t *p, size_t n, int32_t &v, size_t &len)
    {
        if (n < 2)
            return false;
        switch (p[0])
        {
        case 4:
            v = (int8_t)p[1], len = 2;
            return true;
        case 5:
            if (n < 3)
                return false;
            v = (int16_t)(p[1] | (p[2] << 8)), len = 3;
            return true;
        case 1:
            if (n < 5)
                return false;
            v = (int32_t)(p[1] | (p[2] << 8) | (p[3] << 16) | ((uint32_t)p[4] << 24)), len = 5;
            return true;
        default:
            return false;
        }
    }
    // An integer operand that may be a variable: a constant (intOperand: kind 0, its value in v), a global variable (type 2: kind 1, v its
    // byte offset in the script space) or a local one (type 3: kind 2, v its index). False for anything else.
    inline bool numberOperand(const uint8_t *p, size_t n, int32_t &v, size_t &len, int &kind)
    {
        if (intOperand(p, n, v, len))
            return kind = 0, true;
        if (n < 3 || (p[0] != 2 && p[0] != 3))
            return false;
        v = (int32_t)(p[1] | (p[2] << 8)), len = 3, kind = p[0] == 2 ? 1 : 2;
        return true;
    }
    // "Mission passed" texts: MISSION PASSED! with the cash (M_PASS), the respect (M_PASSR), both (M_PASSS) ...
    inline bool missionPassedLabel(const char *label) { return std::strncmp(label, "M_PASS", 6) == 0; }

    // The cash in such a text, for the joiners as well: M_PASS and M_PASSS show "$" and the number; M_PASSR and the like have no cash. 0: none.
    // The number comes from another game: one no mission pays is not taken.
    inline int32_t passCash(const char *label, bool hasNumber, int32_t number)
    {
        const bool cash = std::strncmp(label, "M_PASS", 8) == 0 || std::strncmp(label, "M_PASSS", 8) == 0;
        return cash && hasNumber && number > 0 && number <= 1000000 ? number : 0;
    }

    // The mission table's story part; the rest are side jobs (schools, pool, races ...): the host's own business, nobody is brought along
    inline bool storyMission(int32_t index) { return index >= 11 && index <= 112; }
    // [sa fork] Hosting or joining while this game is on a mission. The ones before the story's first are the opening of a new game: they start the story's
    // scripts and have to run to their end. -1: none is known of.
    struct OwnMission
    {
        int32_t index = -1;
        bool scene = false; // a cutscene, a dark screen, or its script holds the controls
    };
    inline bool mayHostIn(const OwnMission &m) { return m.index >= 11; }
    inline bool mayInterrupt(const OwnMission &m) { return mayHostIn(m) && !m.scene; }

    // ---- the story's mission triggers, found in the main script (sa_coopstory.cpp holds them back on joiners) ----
    // The length of the operand at `p` (its type byte first), 0 when it is not one this reader knows.
    inline size_t operandLen(const uint8_t *p, size_t n)
    {
        if (n == 0)
            return 0;
        size_t len = 0;
        switch (p[0])
        {
        case 1: case 6: len = 5; break;              // int32, float
        case 2: case 3: case 10: case 11: len = 3; break; // global / local (text) variables
        case 4: len = 2; break;                      // int8
        case 5: len = 3; break;                      // int16
        case 7: case 8: case 12: case 13: len = 7; break; // arrays
        case 9: len = 9; break;                      // 8-byte text
        case 14: len = n > 1 ? 2u + p[1] : 0; break; // text with its length
        case 15: len = 17; break;                    // 16-byte text
        default: return 0;
        }
        return len <= n ? len : 0;
    }

    // A LOCATE_CHAR_* check (on foot / in a car / any means / stopped, 2D or 3D), not the NOT form: the commands a story contact's
    // script waits on before it launches a mission (its marker drawn or not: most contacts draw theirs elsewhere, seen in the
    // PS2 main script: 104 of 118 have the flag 0). `p` is at its opcode; true with its length.
    inline bool markerLocate(const uint8_t *p, size_t n, size_t &len)
    {
        if (n < 2 || (p[1] & 0x80))
            return false;
        const uint16_t op = (uint16_t)(p[0] | (p[1] << 8));
        int params = 0;
        if (op >= 0x00EC && op <= 0x00EE)
            params = 6; // char, x, y, rx, ry, sphere
        else if (op >= 0x00FE && op <= 0x0103)
            params = 8; // char, x, y, z, rx, ry, rz, sphere
        else
            return false;
        size_t at = 2;
        for (int k = 0; k < params; ++k)
        {
            const size_t l = operandLen(p + at, n - at);
            if (!l)
                return false;
            if (k == 0 && p[at] != 2 && p[at] != 3)
                return false; // the char: a variable
            if (k > 0 && k < params - 1 && p[at] != 6 && p[at] != 2 && p[at] != 3)
                return false; // coordinates and radii: floats or variables
            if (k == params - 1 && !(p[at] == 4 && p[at + 1] <= 1))
                return false; // the marker flag: int8 0 or 1
            at += l;
        }
        len = at;
        return true;
    }

    // [sa fork] A number at `p` that a constant, a variable or an array of them holds (types 7 / 8, laid out as textVariable's arrays).
    template <class Word>
    bool floatValue(const uint8_t *p, size_t n, Word word, float &v, size_t &len)
    {
        if (floatOperand(p, n, v, len))
            return true;
        const uint8_t t = n ? p[0] : 0;
        const auto u16 = [p](size_t k) { return (uint32_t)(p[k] | p[k + 1] << 8); };
        const bool array = t == 7 || t == 8;
        if ((t != 2 && t != 3 && !array) || n < (array ? 7u : 3u))
            return false;
        const bool global = t == 2 || t == 7;
        uint32_t at = u16(1);
        if (array)
        {
            const uint32_t index = word((p[6] & 0x80) != 0, u16(3));
            if (index >= (p[5] ? p[5] : 256u))
                return false;
            at += index * (global ? 4u : 1u);
        }
        const uint32_t w = word(global, at);
        std::memcpy(&v, &w, 4), len = array ? 7 : 3;
        return v > -20000.0f && v < 20000.0f; // no NaN either
    }

    // [sa fork] The red cylinder a LOCATE_CHAR_* (as markerLocate, in both forms) or LOCATE_CAR_3D (01B0) check draws while its last operand is 1.
    // `ground`: it has no height of its own. `p`: the operands.
    struct Sphere
    {
        float pos[3] = {}, radius = 0;
        bool ground = false;
    };
    inline bool drawsSphere(uint16_t op) { return (op >= 0x00EC && op <= 0x00EE) || (op >= 0x00FE && op <= 0x0103) || op == 0x01B0; }
    template <class Word>
    bool locateSphere(uint16_t op, const uint8_t *p, size_t n, Word word, Sphere &s)
    {
        if (!drawsSphere(op))
            return false;
        const int axes = op <= 0x00EE ? 2 : 3;
        size_t at = operandLen(p, n), len = 0;
        float v[6] = {};
        if (!at)
            return false; // whom it asks about
        for (int k = 0; k < 2 * axes; ++k, at += len)
            if (!floatValue(p + at, n - at, word, v[k], len))
                return false;
        int32_t on = 0;
        int kind = 0;
        if (!numberOperand(p + at, n - at, on, len, kind) || !(kind ? word(kind == 1, (uint32_t)on) : (uint32_t)on))
            return false;
        s.pos[0] = v[0], s.pos[1] = v[1], s.pos[2] = axes == 3 ? v[2] : 0.0f;
        s.radius = std::max(v[axes], v[axes + 1]);
        s.ground = axes == 2 || v[2] <= -100.0f;
        return s.radius > 0.0f && s.radius < 200.0f;
    }

    // The offsets in `img[from, to)` of the marker checks that lead to a story mission. The main script is cut into its scripts at
    // each 03A4 SCRIPT_NAME; each 0417 LOAD_AND_LAUNCH_MISSION <11..112> claims the nearest marker check before it in the same
    // script, at most `window` bytes back. One contact checks its marker once and then picks one of its missions, so a check can
    // be claimed by several launches. (PS2 main script: 51 checks, 119 of the 121 launches of 11..112; CESAR's and BCESAR's
    // launch of 35 / 48 have none before them.)
    inline std::vector<uint32_t> missionTriggers(const uint8_t *img, size_t from, size_t to, size_t window = 1536)
    {
        std::vector<uint32_t> out;
        long lastLoc = -1;
        for (size_t o = from; o + 4 < to; ++o)
        {
            size_t len = 0;
            char name[9];
            if (img[o] == 0xA4 && img[o + 1] == 0x03 && labelOperand(img + o + 2, to - o - 2, name, len) && name[0])
            {
                lastLoc = -1; // another script
                continue;
            }
            if (markerLocate(img + o, to - o, len))
            {
                lastLoc = (long)o;
                continue;
            }
            int32_t idx = 0;
            if (img[o] == 0x17 && img[o + 1] == 0x04 && intOperand(img + o + 2, to - o - 2, idx, len) && storyMission(idx) &&
                lastLoc >= 0 && (size_t)lastLoc + window >= o)
                if (out.empty() || out.back() != (uint32_t)lastLoc)
                    out.push_back((uint32_t)lastLoc);
        }
        return out;
    }
}

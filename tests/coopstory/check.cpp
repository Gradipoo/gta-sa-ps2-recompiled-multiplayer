// [sa] Co-op story missions: headless check of src/game/sa_coopstory_core.h (the skip vote, the wire, the operand readers).
// python3 tools/coopstory_check.py
#include <array>
#include "game/sa_coopstory_core.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace gtasa::coopstory;

static int g_fail = 0;
static void check(bool ok, const std::string &what)
{
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++g_fail;
}

int main()
{
    // more than half of the players
    check(votesNeeded(1) == 1, "1 player: 1 vote");
    check(votesNeeded(2) == 2, "2 players: both");
    check(votesNeeded(3) == 2, "3 players: 2");
    check(votesNeeded(4) == 3, "4 players: 3");
    check(votesNeeded(8) == 5, "8 players: 5");
    check(votesNeeded(0) == 1, "no players counted: 1");

    SkipVote v;
    check(!v.add(1, 0), "no cutscene yet: a vote does not count");
    v.begin(7);
    check(v.add(0, 7), "the host's vote counts");
    check(!v.add(0, 7), "twice from one player counts once");
    check(!v.add(1, 6), "a late vote for the last cutscene does not count");
    check(!v.passNow(4), "1 of 4: not yet");
    check(v.add(2, 7) && !v.passNow(4), "2 of 4: not yet");
    check(v.add(3, 7) && v.passNow(4), "3 of 4: passes");
    check(!v.passNow(4) && v.passed(), "passes once");
    v.begin(8);
    check(v.votes() == 0 && !v.passed(), "a new cutscene: a new vote");
    v.add(1, 8), v.add(2, 8);
    v.keepOnly({0, 1, 3});
    check(v.votes() == 1 && v.voted(1) && !v.voted(2), "a player who left takes the vote along");
    check(!v.passNow(3) && v.add(3, 8) && v.passNow(3), "2 of 3 after the leave: passes");

    // who walks around during a cutscene is not one of those who are asked
    SkipVote w;
    w.begin(4);
    const std::set<int> four{0, 1, 2, 3};
    check(w.watching(four) == 4, "nobody said anything: all four are asked");
    check(w.roams(1, 4) && !w.roams(1, 4), "one walks around: told again and again, news once");
    check(w.watching(four) == 3 && votesNeeded(w.watching(four)) == 2, "three are left, two votes needed");
    check(w.add(0, 4) && !w.passNow(w.watching(four)), "the host alone: not yet");
    check(w.roams(2, 4) && w.roams(3, 4) && w.watching(four) == 1 && w.passNow(w.watching(four)), "everybody else walks around: the host's own press is enough");
    check(w.roams(1, 5) && !w.roams(2, 3) && !w.roams(2, 9) && !w.roams(2, 0), "said while the next one loads; not for an old one, or one that is not coming");
    w.begin(5);
    check(w.watching(four) == 3, "the next cutscene: only who said so for it walks around");
    w.keepOnly({0, 2, 3});
    check(w.watching(four) == 4, "a player who left is forgotten, whoever has the number next is asked");
    // and after it
    check(backFromRoaming(21.0f, true, false, false) && !backFromRoaming(19.0f, true, false, false), "far off: beside the host; near: left alone");
    check(!backFromRoaming(500.0f, false, false, false), "the mission ended with its cutscene: nobody is moved");
    check(!backFromRoaming(500.0f, true, true, false) && !backFromRoaming(500.0f, true, false, true), "nor who is dead or arrested, nor who is in a building");
    VoteMsg vm{};
    {
        using At = std::array<float, 3>;
        check(middleOf({}) == -1 && middleOf({At{5, 5, 5}}) == 0, "nobody in the scene, or one");
        check(middleOf({At{900, 0, 0}, At{0, 0, 0}, At{1, 0, 0}, At{2, 0, 0}, At{0, 0, -500}}) == 2, "the middle of the scene: those far off do not pull it away");
        const auto spots = stageSpots(0, 0.0f, 10.0f), other = stageSpots(1, 0.0f, 10.0f), none = stageSpots(-1, 0.0f, 0.0f);
        bool clear = spots.size() == 8 && none.size() == 8;
        for (const auto &s : spots)
            clear = clear && std::fabs(s[0]) >= 1.9f && std::hypot(s[0], s[1]) < 4.0f; // the camera looks along y
        check(clear, "a friend begins beside the scene's people, not between them and the camera");
        check(spots[0] != other[0] && spots[1] == other[0], "each player begins with another spot");
        const auto turned = stageSpots(0, 10.0f, 0.0f);
        check(std::fabs(turned[0][0]) < 0.01f && std::fabs(turned[0][1]) > 1.9f, "to the side as the camera sees it");
    }
    check(sizeof vm == 8 && offsetof(VoteMsg, roams) == 1 && offsetof(VoteMsg, cutSeq) == 4, "the message: as long as before");

    // pad edges (active low)
    Edge e;
    const uint16_t X = 0x4000;
    check(!e.press(0xFFFF, X), "up: no press");
    check(e.press((uint16_t)~X, X), "down: a press");
    check(!e.press((uint16_t)~X, X), "held: no second press");
    check(!e.press(0xFFFF, X) && e.press((uint16_t)~X, X), "up, then down again: a press");

    // beside the host: 2 m out, a different spot per seat
    float ax, ay, bx, by;
    besideHost(1, 10.0f, 20.0f, ax, ay);
    besideHost(2, 10.0f, 20.0f, bx, by);
    check((ax - 10) * (ax - 10) + (ay - 20) * (ay - 20) > 3.9f && (ax != bx || ay != by), "seats 1 and 2 stand apart, 2 m out");

    // operands
    int32_t i = 0;
    size_t len = 0;
    const uint8_t i8[] = {4, 11}, i16[] = {5, 0x2C, 0x01}, i32[] = {1, 0x10, 0, 0, 0}, var[] = {2, 0x40, 0x07};
    check(intOperand(i8, 2, i, len) && i == 11 && len == 2, "int8 operand (0417 11: Big Smoke)");
    check(intOperand(i16, 3, i, len) && i == 300 && len == 3, "int16 operand");
    check(intOperand(i32, 5, i, len) && i == 16 && len == 5, "int32 operand");
    check(!intOperand(var, 3, i, len), "a variable is not read");
    char name[9];
    const uint8_t raw[] = {'i', 'n', 't', 'r', 'o', '1', 'a', 0};
    cutsceneName(raw, sizeof raw, name);
    check(std::string(name) == "INTRO1A", "raw label, upper case");
    const uint8_t t9[] = {9, 'I', 'N', 'T', 'R', 'O', '1', 'B', 0};
    cutsceneName(t9, sizeof t9, name);
    check(std::string(name) == "INTRO1B", "type 9 label");
    const uint8_t t14[] = {14, 3, 'a', 'b', 'c', 'x'};
    cutsceneName(t14, sizeof t14, name);
    check(std::string(name) == "ABC", "type 14 text with its length");

    char lab[9];
    const uint8_t pn[] = {9, 'i', 'n', 't', '1', '_', 'a', 0, 0, 4, 0x10};
    check(labelOperand(pn, sizeof pn, lab, len) && std::string(lab) == "INT1_A" && len == 9, "PRINT_NOW's label: type 9, 9 bytes");
    check(intOperand(pn + len, sizeof pn - len, i, len) && i == 16, "then its time");
    const uint8_t rawl[] = {'H', 'E', 'L', 'P', '1', 0, 0, 0, 4, 1};
    check(labelOperand(rawl, sizeof rawl, lab, len) && std::string(lab) == "HELP1" && len == 8, "raw 8-byte label");
    const uint8_t notl[] = {4, 1};
    check(!labelOperand(notl, sizeof notl, lab, len), "an int is not a label");
    float f = 0;
    const uint8_t fl[] = {6, 0, 0, 0x80, 0x3F};
    check(floatOperand(fl, sizeof fl, f, len) && f == 1.0f && len == 5, "float operand (SET_CUTSCENE_OFFSET)");
    check(!floatOperand(i8, sizeof i8, f, len), "an int is not a float");

    // mission triggers: SCRIPT_NAME 'SWEET', a 00FF on-foot check ($PLAYER_ACTOR, 3 floats, 3 floats, int8 0), then two launches
    {
        std::vector<uint8_t> img(64, 0x00);
        auto put = [&](std::initializer_list<int> b) { for (int x : b) img.push_back((uint8_t)x); };
        auto fl = [&]() { put({6, 0, 0, 0x80, 0x3F}); };
        auto locate = [&](int flag, int hi) { put({0xFF, hi, 2, 0x30, 0x00}); fl(); fl(); fl(); fl(); fl(); fl(); put({4, flag}); };
        put({0xA4, 0x03, 9, 'S', 'W', 'E', 'E', 'T', 0, 0, 0});
        const size_t locAt = img.size();
        locate(0, 0x00);
        put({0x4D, 0x00, 1, 0, 0, 0, 0}); // GOTO_IF_FALSE
        put({0x17, 0x04, 4, 13});
        put({0x17, 0x04, 4, 14}); // the same check leads to the contact's next mission
        size_t l = 0;
        check(markerLocate(img.data() + locAt, img.size() - locAt, l) && l == 2 + 3 + 6 * 5 + 2, "00FF with its marker flag 0 is a marker check");
        const auto t = missionTriggers(img.data(), 0, img.size());
        check(t.size() == 1 && t[0] == locAt, "one contact check claimed by both of its launches");
        // NOT form, and a check in another script, are not claimed
        put({0xA4, 0x03, 9, 'R', 'Y', 'D', 'E', 'R', 0, 0, 0});
        const size_t notAt = img.size();
        locate(0, 0x80);
        put({0x17, 0x04, 4, 12});
        check(!markerLocate(img.data() + notAt, img.size() - notAt, l), "the NOT form is not a marker check");
        check(missionTriggers(img.data(), 0, img.size()).size() == 1, "a launch in another script does not claim SWEET's check, nor a NOT check");
        // a launch outside the story range claims nothing
        put({0xA4, 0x03, 9, 'O', 'D', 'D', 0, 0, 0, 0, 0});
        locate(1, 0x00);
        put({0x17, 0x04, 4, 120});
        check(missionTriggers(img.data(), 0, img.size()).size() == 1, "a side job (120) launch claims nothing");
        std::vector<uint8_t> far(img.begin(), img.begin() + (long)locAt + 37);
        far.insert(far.end(), 2000, 0);
        far.insert(far.end(), {0x17, 0x04, 4, 11});
        check(missionTriggers(far.data(), 0, far.size()).empty(), "a check 2000 bytes before a launch is not claimed");
    }

    // wire
    StateMsg s{};
    s.sub = kSubState, s.flags = kOnMission | kInCutscene, s.mission = 11, s.cutSeq = 2, s.votes = 1, s.needed = 2;
    uint8_t buf[sizeof s];
    std::memcpy(buf, &s, sizeof s);
    StateMsg r;
    std::memcpy(&r, buf, sizeof r);
    check(sizeof(StateMsg) == 400 && r.mission == 11 && r.cutSeq == 2 && (r.flags & kInCutscene), "state message round trip (400 bytes)");

    // [0.4.2] the host's interior and its "mission passed", appended: an older host's 156 bytes still read, with them zero
    StateMsg full{};
    full.sub = kSubState, full.mission = 4, full.area = 5, full.passSeq = 3, full.passNumber = 200, full.passHasNumber = 1;
    std::memcpy(full.passLabel, "M_PASS", 6);
    uint8_t wire[sizeof(StateMsg)];
    std::memcpy(wire, &full, sizeof full);
    StateMsg in;
    check(readState(wire, sizeof wire, in) && in.area == 5 && in.passSeq == 3 && in.passNumber == 200 && missionPassedLabel(in.passLabel),
          "a new host's state: interior and mission passed read");
    std::memset(&in, 0xEE, sizeof in);
    check(readState(wire, kStateSizeV1, in) && in.mission == 4 && in.area == 0 && in.passSeq == 0 && in.passHasNumber == 0,
          "an older host's 156 bytes: read, the new fields zero");
    check(!readState(wire, kStateSizeV1 - 1, in), "shorter than an older host's: not read");
    check(missionPassedLabel("M_PASSR") && missionPassedLabel("M_PASSS") && !missionPassedLabel("M_FAIL") && !missionPassedLabel("M_PAS"),
          "mission passed texts: M_PASS.., not M_FAIL");
    check(wantedWord(2, false) == 2 && wantedWord(9, false) == 6 && wantedWord(-1, true) == kAtLeast && wantedLevel(0xFF) == 6 && wantedLevel(wantedWord(3, true)) == 3,
          "a wanted level: 0 to 6");
    check(wantedBoth(4, 0) == 0 && wantedBoth(0, wantedWord(2, true)) == 2 && wantedBoth(4, wantedWord(2, true)) == 4 &&
              wantedBoth(wantedWord(1, true), wantedWord(3, true)) == wantedWord(3, true) && wantedBoth(wantedWord(5, true), 1) == 1,
          "two words on the wanted level told as one");
    full.wantedSeq = 7, full.wanted = wantedWord(2, true);
    std::memcpy(wire, &full, sizeof full);
    check(readState(wire, sizeof wire, in) && in.wantedSeq == 7 && in.wanted == (2 | kAtLeast) && readState(wire, kStateSizeV1, in) && in.wantedSeq == 0,
          "the wanted level's word travels, an older host has none");
    full.riots = 1;
    std::memcpy(wire, &full, sizeof full);
    check(readState(wire, sizeof wire, in) && in.riots == 1 && readState(wire, kStateSizeV1, in) && in.riots == 0, "the host's riots travel, an older host has none");
    {
        Riots q;
        check(q.next(false, true, 1) == 1 && q.own == -1, "riots: nobody to follow, nothing is touched");
        check(q.next(true, true, 0) == 1 && q.next(true, true, 1) == 1 && q.next(true, false, 1) == 0 && q.next(false, false, 0) == 0 && q.own == -1, "riots as the host has them, then this player's own (none)");
        check(q.next(true, false, 1) == 0 && q.next(true, false, 0) == 0 && q.next(false, false, 0) == 1 && q.next(false, false, 1) == 1, "this player's own riots come back");
        check(q.next(true, true, 0) == 1 && q.next(true, true, 0) == 1 && q.next(true, false, 1) == 0 && q.next(true, false, 1) == 0 && q.next(false, false, 0) == 1, "what this player's own scripts say meanwhile is kept for later");
    }
    full.limits = kLimitMax | kLimitCrime, full.maxWanted = 3, full.crime = 0.5f;
    std::memcpy(wire, &full, sizeof full);
    check(readState(wire, sizeof wire, in) && limitsOf(in).max == 3 && limitsOf(in).crime == 0.5f, "the mission's police limits travel");
    check(readState(wire, offsetof(StateMsg, limits), in) && limitsOf(in).max == -1 && limitsOf(in).crime == -1.0f, "a state without them: this player's own stay");
    in = full, in.limits = kLimitMax, in.maxWanted = 0;
    check(limitsOf(in).max == 0 && limitsOf(in).crime == -1.0f, "no police at all is a limit too, and one comes without the other");
    in = full, in.maxWanted = 7, in.crime = NAN;
    check(limitsOf(in).max == -1 && limitsOf(in).crime == -1.0f, "limits the game does not know are not taken");
    in.crime = -1.0f;
    check(limitsOf(in).crime == -1.0f, "nor one below zero");
    {
        Doors d;
        check(d.note("CSCHP", true) && !d.note("CSCHP", true) && d.note("barb2", true) && !d.note("X", false), "a door the mission opens is news once");
        check(d.note("CSCHP", false) && d.open == std::vector<std::string>{"barb2"}, "one it shuts again is no longer open");
        check(!d.note("", true) && !d.note("a b", true) && !d.note("NINELONGG", true) && !d.note("\x01", true), "no name of a door");
        d.note("EIGHTLNG", true), d.tell(full);
        std::memcpy(wire, &full, sizeof full);
        check(readState(wire, sizeof wire, in) && doorsOf(in) == std::vector<std::string>({"barb2", "EIGHTLNG"}), "the open doors travel, small letters and eight of them too");
        std::memcpy(in.doors[0], "a\nb", 4);
        check(doorsOf(in) == std::vector<std::string>{"EIGHTLNG"} && readState(wire, kStateSizeV1, in) && doorsOf(in).empty(), "a name with something else in it is not taken; an older host opens none");
        for (int k = 0; k < 9; ++k)
            d.note("D" + std::to_string(k), true);
        check(d.open.size() == kMostDoors && d.open.back() == "D8" && d.open.front() == "D1", "too many: the oldest goes");
        const uint8_t small[] = {9, 'b', 'a', 'r', 'b', '2', 0, 0, 0};
        char name[9];
        size_t n = 0;
        check(labelOperand(small, 9, name, n, true) && !std::strcmp(name, "barb2") && labelOperand(small, 9, name, n) && !std::strcmp(name, "BARB2"), "a door's name as the script writes it");
    }
    check(storyMission(11) && storyMission(112) && !storyMission(10) && !storyMission(120), "a side job is not the story's");
    check(passCash("M_PASS", true, 5000) == 5000 && passCash("M_PASSS", true, 200) == 200 && passCash("M_PASSR", true, 5) == 0 && passCash("M_PASS", false, 5000) == 0 &&
              passCash("M_PASS", true, -5) == 0 && passCash("M_PASS", true, 2000000000) == 0,
          "the cash joiners get: what the text shows, no respect, nothing absurd");

    // [sa fork] the last texts travel together: none lost, none twice
    {
        StateMsg t{};
        const auto put = [&t](uint16_t op, const char *label) {
            for (int k = kTextsBefore - 1; k > 0; --k)
                t.before[k] = t.before[k - 1];
            t.before[0].op = t.textOp, t.before[0].time = t.textTime, t.before[0].number = t.textNumber, std::memcpy(t.before[0].label, t.textLabel, 8);
            t.textOp = op, t.textTime = 5000, t.textNumber = (int32_t)t.textSeq * 10, ++t.textSeq, std::memset(t.textLabel, 0, 8), std::memcpy(t.textLabel, label, std::strlen(label));
        };
        check(textsSince(t, 0).empty(), "no text yet: none");
        put(0x00BC, "SWE_DEA"), put(0x00BA, "M_FAIL");
        auto got = textsSince(t, 0);
        check(got.size() == 2 && !std::strncmp(got[0].label, "SWE_DEA", 8) && got[0].op == 0x00BC && !std::strncmp(got[1].label, "M_FAIL", 8), "two texts of one frame: both, in order");
        check(got[0].number == 0 && got[1].number == 10, "each text keeps its own number");
        check(textsSince(t, 1).size() == 1 && textsSince(t, 2).empty(), "one seen: only the other; both seen: none twice");
        for (int k = 0; k < 20; ++k)
            put(0x00BC, k & 1 ? "ODD" : "EVEN");
        got = textsSince(t, 2);
        check(got.size() == kTextsBefore + 1 && !std::strncmp(got.back().label, "ODD", 8), "a long gap: the last ones that still travel");
        put(0x03E5, "12345678");
        check(!std::strncmp(textsSince(t, t.textSeq - 1)[0].label, "12345678", 8), "a label of eight characters");
    }
    {
        StateMsg c{};
        c.cutSeq = 4;
        check(sceneOf(c) == 0, "no scene");
        c.flags = kOnMission | kLoadsCutscene;
        const uint32_t loads = sceneOf(c);
        c.flags = kOnMission | kInCutscene, ++c.cutSeq;
        check(loads == 5 && sceneOf(c) == loads, "a cutscene has one number from its loading on");
    }
    check(!leftBehind(60.0f, 0.0f, false) && !leftBehind(60.0f, 5.0f, false), "who walks away from a host who stands there is left alone");
    check(leftBehind(30.0f, 30.0f, false) && !leftBehind(15.0f, 30.0f, false), "the host went on: whoever is behind is brought along");
    check(leftBehind(300.0f, 0.0f, true) && !leftBehind(10.0f, 0.0f, true), "from the hospital: back to the host");
    // [sa fork] a joiner's car goes along: where to
    {
        const float host[3] = {100.0f, 100.0f, 10.0f};
        const auto node = [](float x, float y, float z) { return RoadSpot{{x, y, z}, 0.0f, false}; };
        // a road to the north, one point beside the host; twice the same; too far; another level; no number
        const std::vector<RoadSpot> road = {node(102, 100, 10), node(102, 120, 10), node(102, 120, 10), node(102, 140, 10), node(102, 80, 10), node(300, 100, 10), node(110, 110, 90), node(NAN, 0, 0)};
        const auto apart = [](const RoadSpot &a, const RoadSpot &b) { return std::hypot(a.pos[0] - b.pos[0], a.pos[1] - b.pos[1]); };
        std::vector<RoadSpot> first;
        bool clear = true, sane = true;
        for (int seat = 1; seat <= 7; ++seat)
        {
            const std::vector<RoadSpot> spots = roadSpots(road, host, seat);
            sane = sane && !spots.empty();
            for (const RoadSpot &s : spots)
                clear = clear && std::hypot(s.pos[0] - 100.0f, s.pos[1] - 100.0f) >= kRoadClear && std::hypot(s.pos[0] - 100.0f, s.pos[1] - 100.0f) <= kRoadAway && s.pos[0] == 102.0f && s.pos[2] == 10.0f && s.turned;
            if (seat <= 3 && sane)
                first.push_back(spots[0]);
        }
        check(sane && clear, "a car goes to the road near the host, never to the host's own place, and along the road");
        check(first.size() == 3 && apart(first[0], first[1]) >= kRoadClear && apart(first[0], first[2]) >= kRoadClear && apart(first[1], first[2]) >= kRoadClear, "each driver a place of their own");
        check(std::fabs(std::fabs(std::fmod(first[0].heading, 180.0f))) < 0.1f, "it faces along the road (north or south)");
        const std::vector<RoadSpot> west = roadSpots({node(120, 100, 10), node(100, 100, 10)}, host, 1);
        check(!west.empty() && std::fabs(west[0].heading - 90.0f) < 0.1f, "west is 90 degrees");
        const std::vector<RoadSpot> one = roadSpots({node(120, 100, 10)}, host, 1);
        check(one.size() == 1 && !one[0].turned, "one point only: the car keeps its direction");
        check(roadSpots({}, host, 1).empty() && roadSpots({node(101, 100, 10), node(300, 100, 10)}, host, 1).empty(), "no road near: no place");
    }
    // [sa fork] a label in a script variable
    {
        const auto word = [](bool global, uint32_t at) { return global && at == 0x40 ? 2u : !global && at == 5 ? 1u : 99u; };
        bool g = false;
        uint32_t at = 0;
        size_t n = 0;
        const uint8_t v10[] = {10, 0x34, 0x12}, v11[] = {11, 7, 0}, v12[] = {12, 0, 1, 0x40, 0, 3, 0x80}, v13[] = {13, 20, 0, 5, 0, 3, 0}, out[] = {13, 20, 0, 6, 0, 3, 0};
        check(textVariable(v10, 3, word, g, at, n) && g && at == 0x1234 && n == 3, "label: a global text variable");
        check(textVariable(v11, 3, word, g, at, n) && !g && at == 7 && n == 3, "label: a local text variable");
        check(textVariable(v12, 7, word, g, at, n) && g && at == 0x100 + 2 * 8 && n == 7, "label: a global array, its index a global");
        check(textVariable(v13, 7, word, g, at, n) && !g && at == 22 && n == 7, "label: a local array, its index a local");
        check(!textVariable(out, 7, word, g, at, n) && !textVariable(v10, 2, word, g, at, n) && !textVariable(var, 3, word, g, at, n), "label: outside its array, cut off, or a number: not one");
    }

    // 01E3's number: a constant, a global (its offset), a local (its index)
    {
        int32_t v = 0;
        size_t len = 0;
        int kind = -1;
        const uint8_t k16[] = {5, 0xE8, 0x03}, glob[] = {2, 0x34, 0x12}, loc[] = {3, 7, 0}, flt[] = {6, 0, 0, 0x80, 0x3F};
        check(numberOperand(k16, 3, v, len, kind) && kind == 0 && v == 1000 && len == 3, "number: a 16-bit constant");
        check(numberOperand(glob, 3, v, len, kind) && kind == 1 && v == 0x1234 && len == 3, "number: a global variable's offset");
        check(numberOperand(loc, 3, v, len, kind) && kind == 2 && v == 7 && len == 3, "number: a local variable's index");
        check(!numberOperand(flt, 5, v, len, kind), "number: a float is not one");
    }
    // [sa fork] the cylinder of a LOCATE check
    {
        const auto bits = [](float f) { uint32_t w; std::memcpy(&w, &f, 4); return w; };
        const auto word = [&](bool global, uint32_t at) { return global && at == 0x40 ? bits(10.0f) : global && at == 0x48 ? bits(12.5f) : !global && at == 5 ? 2u : ~0u; };
        std::vector<uint8_t> p;
        const auto put = [&p](float f) { p.push_back(6), p.resize(p.size() + 4), std::memcpy(&p[p.size() - 4], &f, 4); };
        p = {3, 1, 0, 2, 0x40, 0}; // a local's char, x in a global
        put(20.0f), put(3.0f), put(4.0f), put(2.0f), put(2.0f), p.insert(p.end(), {4, 1});
        Sphere s;
        check(locateSphere(0x00FE, p.data(), p.size(), word, s) && s.pos[0] == 10.0f && s.pos[1] == 20.0f && s.pos[2] == 3.0f && s.radius == 4.0f && !s.ground, "LOCATE_CHAR_ANY_MEANS_3D: place and size");
        check(!locateSphere(0x00FE, p.data(), p.size() - 1, word, s) && !locateSphere(0x00FE, p.data(), 0, word, s), "cut off: no cylinder");
        check(!locateSphere(0x00F2, p.data(), p.size(), word, s), "another command: none");
        p.back() = 0;
        check(!locateSphere(0x00FE, p.data(), p.size(), word, s), "its flag is off: none");
        p = {3, 1, 0, 7, 0x40, 0, 5, 0, 4, 0}; // element 2 of an array
        put(1.0f), put(2.0f), put(5.0f), p.insert(p.end(), {4, 1});
        check(locateSphere(0x00EC, p.data(), p.size(), word, s) && s.pos[0] == 12.5f && s.radius == 5.0f && s.ground, "2D, out of an array: on the ground");
        p[8] = 2; // an array of two
        check(!locateSphere(0x00EC, p.data(), p.size(), word, s), "outside its array: none");
        p = {3, 1, 0, 2, 0x60, 0};
        put(1.0f), put(2.0f), put(5.0f), p.insert(p.end(), {4, 1});
        check(!locateSphere(0x00EC, p.data(), p.size(), word, s), "a variable with no number in it: none");
    }
    // [sa fork] a joiner's bullet into a thing of the mission
    {
        HitMsg h{kSubHit, 30, 1, 0, 0x501, {1, 2, 3}, {10, 2, 3}}, r;
        const auto reads = [&r](const HitMsg &m, size_t n = sizeof(HitMsg)) { return readHit(reinterpret_cast<const uint8_t *>(&m), n, r); };
        const auto with = [&h](auto change) { HitMsg m = h; change(m); return m; };
        check(reads(h) && r.which == 0x501 && r.weapon == 30 && r.at[0] == 10.0f, "a hit arrives as it was");
        check(!reads(h, sizeof h - 1) && !readHit(nullptr, 0, r), "cut off: none");
        check(!reads(with([](HitMsg &m) { m.weapon = 35; })) && !reads(with([](HitMsg &m) { m.weapon = 0; })) && reads(with([](HitMsg &m) { m.weapon = 38; })), "only what fires bullets");
        check(!reads(with([](HitMsg &m) { m.times = 0; })) && !reads(with([](HitMsg &m) { m.times = 31; })), "between 1 and 30 at a time");
        check(!reads(with([](HitMsg &m) { m.at[1] = NAN; })) && !reads(with([](HitMsg &m) { m.from[2] = INFINITY; })) && !reads(with([](HitMsg &m) { m.at[0] = 900.0f; })), "no such place, or farther than a bullet goes");
    }
    // [sa fork] what the mission does to the map's buildings
    {
        const auto model = [](float x, uint16_t from, uint16_t to) { return Swap{{x, 0, 0}, 20.0f, from, to, kOtherModel, {}}; };
        const auto shown = [](float x, uint16_t m, uint8_t there) { return Swap{{x, 0, 0}, 40.0f, m, m, there, {}}; };
        std::vector<Swap> all, back;
        noteSwap(all, model(5, 100, 200)), noteSwap(all, model(5, 200, 100));
        check(all.size() == 1 && all[0].base == 100 && all[0].now == 100, "a building swapped and swapped back: one, as it was");
        noteSwap(all, model(5, 100, 200)), noteSwap(all, model(5, 200, 400));
        check(all.size() == 1 && all[0].base == 100 && all[0].now == 400, "swapped twice: what stood there first is still known");
        noteSwap(all, model(50, 100, 200)), noteSwap(all, shown(5, 300, 0)), noteSwap(all, shown(5, 301, 1)), noteSwap(all, shown(5, 300, 1));
        check(all.size() == 4 && all[2].there == 1, "another place, another model: each its own; the last word counts");
        const std::vector<uint8_t> b = packSwaps(all);
        check(readSwaps(b.data(), b.size(), back) && back == all, "they arrive as they were");
        check(!readSwaps(b.data(), b.size() - 1, back) && !readSwaps(b.data(), 0, back) && back == all, "cut off: nothing changes");
        std::vector<uint8_t> bad = b;
        bad[4 + 20] = 3;
        check(!readSwaps(bad.data(), bad.size(), back), "neither there, gone nor swapped: not taken");
        for (int k = 0; k < 40; ++k)
            noteSwap(all, shown(100.0f + 10.0f * k, 300, 0));
        check(all.size() == kMostSwaps && packSwaps(all).size() == 4 + kMostSwaps * sizeof(Swap), "never more than a message carries");
        check(readSwaps(packSwaps({}).data(), 4, back) && back.empty(), "none at all is a message too");
        noteSwap(back, model(NAN, 1, 2)), noteSwap(back, model(5, 0, 2));
        check(back.empty(), "a place or a model that is none is left out");
    }
    // [sa fork] hosting or joining from a mission
    check(mayInterrupt({11, false}) && mayInterrupt({112, false}) && mayInterrupt({130, false}), "in the story's missions and the side jobs: yes");
    check(!mayInterrupt({2, false}) && !mayInterrupt({10, false}), "in the opening of a new game: no, it starts the story's scripts");
    check(mayHostIn({11, true}) && !mayHostIn({2, false}) && !mayHostIn({}), "hosting goes in a scene too, not in the opening");
    check(!mayInterrupt({11, true}) && !mayInterrupt({}), "in a scene, or in a mission nobody has seen start: no");
    check(sizeof(VoteMsg) == 8, "vote message 8 bytes");

    std::printf(g_fail ? "FAIL: %d\n" : "PASS\n", g_fail);
    return g_fail ? 1 : 0;
}

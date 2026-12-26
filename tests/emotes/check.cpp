// [sa] Emotes NPCs react to: headless check of the parts without the game (src/game/sa_emotes_core.h): the rules, the beat,
// the crew slots, the dance challenge, the gang war's targets and guns, the wire. python3 tools/emotes_check.py
#include "game/sa_emotes_core.h"

#include <cstdio>
#include <set>
#include <string>

using namespace gtasa::emotes;

static int g_fail = 0;
static void check(bool ok, const std::string &what)
{
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++g_fail;
}

// heading 0: facing +x (the rules' radians)
static Event ev(int player, Emote e, int64_t ms, float x = 0, float y = 0, uint32_t seed = 1234, bool car = false)
{
    Event v;
    v.player = player, v.emote = e, v.ms = ms, v.x = x, v.y = y, v.heading = 0.0f, v.seed = seed, v.inCar = car;
    return v;
}
static PedView ped(uint16_t id, Kind k, float x, float y, int gang = -1)
{
    PedView p;
    p.id = id, p.handle = id, p.kind = k, p.x = x, p.y = y, p.gang = gang;
    return p;
}
static int countOf(const std::vector<Decision> &ds, Reaction r)
{
    int n = 0;
    for (const Decision &d : ds)
        n += d.reaction == r;
    return n;
}
static const Decision *find(const std::vector<Decision> &ds, uint16_t id)
{
    for (const Decision &d : ds)
        if (d.ped == id)
            return &d;
    return nullptr;
}
static std::string n(int v) { return std::to_string(v); }

int main()
{
    check(sizeof(EmoteMsg) == 28 && sizeof(TalkMsg) == 8 && sizeof(ReactRec) == 6 && sizeof(ReactHead) == 8 && sizeof(DanceMsg) == 16 && sizeof(CrewMsg) == 44 &&
              sizeof(ChallengeMsg) == 20 && sizeof(WarHead) == 20 && sizeof(WarRec) == 4 && sizeof(ConfigMsg) == 16,
          "wire sizes");
    check(kindOf(6, 280) == kCop && kindOf(8, 105) == kGang && kindOf(5, 10) == kCivFemale && kindOf(4, 7) == kCivMale && kindOf(18, 274) == kOther &&
              kindOf(21, 77) == kBum && kindOf(17, 28) == kOther,
          "ped kinds (bums their own, dealers left alone)");
    for (int e = 1; e < kEmoteCount; ++e)
        check(def(e).name && variantCount(e) >= 1, std::string("emote table: ") + def(e).name);
    for (int e = kRaise; e < kCrewEnd; ++e)
        check(isCrew(e) && crewSpec(e).maxPlayers >= 2 && crewSpec(e).range > 0, std::string("crew emote: ") + crewName(e));

    // ---- the beat ----
    {
        check(beatAt(1000, 1000) == 0 && beatAt(1000, 1599) == 0 && beatAt(1000, 1600) == 1 && beatAt(1000, 999) == -1 && beatAt(1000, 400) == -1 && beatAt(1000, 399) == -2,
              "beat numbers");
        check(nextBeatMs(1000, 1000) == 1600 && nextBeatMs(1000, 1599) == 1600 && nextBeatMs(1000, 500) == 1000, "the next beat");
        check(offBeatMs(1000, 1650) == 50 && offBeatMs(1000, 2150) == -50 && offBeatMs(1000, 1000) == 0, "how far off the beat");
        check(stickMove(0, 0) == mGroove && stickMove(10, -20) == mGroove && stickMove(0, -128) == mUp && stickMove(0, 127) == mDown && stickMove(-128, 30) == mLeft &&
                  stickMove(127, -60) == mRight,
              "the stick picks the move");
        check(std::string(moveAnim(mUp, 0).name) == "DAN_Up_A" && std::string(moveAnim(mClap, 0).block) == "DANCING" && moveAnim(mGroove, 1).name != moveAnim(mGroove, 2).name,
              "move animations (a groove per CJ)");
    }

    // ---- crew slots ----
    {
        const Slot s0 = crewSlot(kCrewLine, 0, 3), s1 = crewSlot(kCrewLine, 1, 3), s2 = crewSlot(kCrewLine, 2, 3), s3 = crewSlot(kCrewLine, 3, 5);
        check(s0.right == 0 && s0.forward == 0, "slot 0 is the starter");
        check(s1.forward < 0 && s2.forward < 0 && s1.right * s2.right < 0 && s3.forward < s1.forward, "Crew line: a V behind the starter");
        std::set<std::pair<int, int>> spots;
        bool ring = true;
        for (int i = 0; i < 6; ++i)
        {
            const Slot s = crewSlot(kRaise, i, 6);
            spots.insert({(int)std::lround(s.right * 10), (int)std::lround(s.forward * 10)});
            ring &= std::fabs(std::sqrt(s.right * s.right + (s.forward - 1.2f) * (s.forward - 1.2f)) - 1.2f) < 0.01f;
        }
        check(spots.size() == 6 && ring, "Raise 'em up: six apart on a ring round the middle");
        check(crewSlot(kHandshake, 1, 2).forward > 0.5f && crewSlot(kHandshake, 1, 2).turn == 180.0f && crewSpec(kHandshake).pair, "Handshake: face to face");
        check(crewSlot(kHype, 1, 2).right > 0.3f && crewSlot(kHype, 1, 2).right < 1.0f, "Hype buddies: shoulder to shoulder");
    }

    // ---- the dance challenge ----
    {
        check(challengeLen(0) == 3 && challengeLen(2) == 5 && challengeTotal() == 12, "3, 4, 5 moves");
        check(challengeWon(8) && !challengeWon(7), "60 % of the moves wins");
        check(kChallengeStepMs >= 1000 && kChallengeStepMs % kBeatMs == 0, "a move a second or slower, on the beat");
        check(challengeSteps() * kChallengeStepMs < kRingMs, "the ring of people stays for the whole challenge");
        // the time line: every step belongs to one part, the parts in their order, each as long as it should be
        {
            check(placeAt(-5).part == Part::Opening && placeAt(challengeSteps()).part == Part::Over && placeAt(challengeSteps() + 9).part == Part::Over, "before and after the rounds");
            check(stepAt(5000, 4999) == -1 && stepAt(5000, 5000) == 0 && stepAt(5000, 5000 + kChallengeStepMs) == 1, "steps from the first beat");
            bool line = true;
            for (int r = 0; r < kChallengeRounds; ++r)
                for (int k = 0; k < roundSteps(r); ++k)
                {
                    const Place p = placeAt(roundStart(r) + k);
                    const int n = challengeLen(r);
                    const Part want = k < n ? Part::Watch : k < n + kReadySteps ? Part::Ready : k < 2 * n + kReadySteps ? Part::Copy : Part::Score;
                    line &= p.part == want && p.round == r;
                    if (p.part == Part::Copy)
                        line &= roundStart(r) + k == copyStart(r) + p.i;
                }
            check(line && placeAt(copyEnd(1)).part == Part::Score, "watch, get ready, copy, the score");
        }
        // copying: anywhere while the arrow is lit
        {
            using Stick = std::vector<std::pair<int, int64_t>>;
            const int64_t a = 10000, b = a + kChallengeStepMs;
            check(copied(Stick{{mUp, a + 20}}, mUp, a, b) && copied(Stick{{mUp, b - 20}, {mGroove, b + 90}}, mUp, a, b), "copied early or late in its step");
            check(copied(Stick{{mUp, a - 300}, {mGroove, a + 50}}, mUp, a, b) && copied(Stick{{mUp, a - 300}}, mUp, a, b), "already held that way: counts");
            check(!copied(Stick{{mUp, a - 300}, {mGroove, a - 100}}, mUp, a, b) && !copied(Stick{{mUp, b}}, mUp, a, b) && !copied(Stick{}, mUp, a, b), "too early, too late, not at all: missed");
            check(copied(Stick{{mLeft, a + 100}, {mGroove, a + 300}, {mUp, a + 500}}, mUp, a, b), "a wrong direction can be put right");
            check(!copied(Stick{{mLeft, a + 100}, {mDown, a + 200}, {mRight, a + 300}, {mUp, a + 400}}, mUp, a, b), "swinging the stick around is no copy");
            check(!copied(Stick{{mLeft, a + 100}}, mUp, a, b), "the wrong move is no copy");
        }
        bool twice = false;
        for (uint32_t seed = 1; seed <= 500; ++seed)
            for (int r = 0; r < kChallengeRounds; ++r)
                for (int i = 1; i < challengeLen(r); ++i)
                    twice |= challengeMove(seed, r, i) == challengeMove(seed, r, i - 1);
        check(!twice, "never the same move twice running");
        // the camera: whoever a shot shows is in the picture, not hidden behind the other one, and the camera does not stand in anybody
        {
            bool sees = true, free = true, same = true;
            for (const float gap : {1.0f, 2.5f, 4.0f})
                for (int shot = 0; shot < (int)Shot::Count; ++shot)
                    for (int way = 0; way < kShotWays; ++way)
                        for (const float t : {0.0f, 0.5f, 1.0f})
                        {
                            const float me[3] = {100, 200, 13}, them[3] = {100 + gap * 0.6f, 200 + gap * 0.8f, 13};
                            const ShotView v = shotView((Shot)shot, way, me, them, t);
                            const auto away = [&](const float (&p)[3]) { return std::hypot(v.pos[0] - p[0], v.pos[1] - p[1]); };
                            free &= away(me) > 0.55f && away(them) > 0.55f && std::isfinite(v.pos[2]) && v.pos[2] > 12.4f;
                            const float(&who)[3] = shot == (int)Shot::Me || shot == (int)Shot::Won ? me : them;
                            const float(&other)[3] = shot == (int)Shot::Me || shot == (int)Shot::Won ? them : me;
                            const float fx = v.at[0] - v.pos[0], fy = v.at[1] - v.pos[1], fl = std::hypot(fx, fy);
                            if (shot != (int)Shot::Both)
                            {
                                sees &= std::hypot(v.at[0] - who[0], v.at[1] - who[1]) < 0.01f;
                                // how far the other one stands from the line of sight, when between the two
                                const float ox = other[0] - v.pos[0], oy = other[1] - v.pos[1], along = (ox * fx + oy * fy) / fl, off = std::fabs(ox * fy - oy * fx) / fl;
                                sees &= along < 0 || along > fl || off > 0.25f;
                            }
                            // both sides are mirror pictures
                            const ShotView o = shotView((Shot)shot, way ^ 1, me, them, t);
                            same &= std::fabs(std::hypot(o.pos[0] - me[0], o.pos[1] - me[1]) - away(me)) < 0.01f;
                        }
            check(sees, "shots: the one shown is in the middle and not covered by the other");
            check(free, "shots: the camera stands clear of both and above the ground");
            check(same, "shots: left and right alike");
            const float at[3] = {5, 5, 5};
            check(std::isfinite(shotView(Shot::Me, 0, at, at, 0.5f).pos[0]), "shots: both in one spot");
        }
        bool range = true, varied = false;
        for (int i = 0; i < 6; ++i)
        {
            const Move m = challengeMove(777, 1, i);
            range &= m >= mUp && m <= mRight;
            varied |= m != challengeMove(777, 1, 0);
        }
        check(range && varied && challengeMove(777, 1, 3) == challengeMove(777, 1, 3), "the person's moves: steps, from the seed");
        int bum = 0, cop = 0, grove = 0, rival = 0, civ = 0;
        for (uint32_t seed = 0; seed < 1000; ++seed)
        {
            bum += Rules::accepts(kBum, -1, seed, 0x30);
            cop += Rules::accepts(kCop, -1, seed, 0x30);
            grove += Rules::accepts(kGang, kGrove, seed, 0x30);
            rival += Rules::accepts(kGang, 7, seed, 0x30);
            civ += Rules::accepts(kCivMale, -1, seed, 0x30);
        }
        check(bum == 1000 && cop == 0 && grove > 850 && grove < 950 && rival > 640 && rival < 760 && civ > 340 && civ < 460,
              "accepts: bums always, Grove " + n(grove / 10) + " %, rivals " + n(rival / 10) + " %, civilians " + n(civ / 10) + " %, cops never");
        // a rival gang member close to a dancer sometimes steps up himself
        int steps = 0;
        for (uint32_t seed = 1; seed <= 200; ++seed)
        {
            Rules r;
            std::vector<Decision> ds;
            Calls calls;
            r.onEmote(ev(0, kDance, 1000, 0, 0, seed * 977u), {ped(0x80, kGang, 2, 0, 7)}, ds, calls);
            steps += calls.challengePed == 0x80 && calls.challengePlayer == 0;
        }
        check(steps > 25 && steps < 80, "a rival steps up to challenge about 1 in 4 (" + n(steps) + " of 200)");
    }

    // ---- gang wars: targets and guns ----
    {
        std::vector<uint32_t> members;
        for (uint16_t i = 0; i < 7; ++i)
            members.push_back(pedKey(0, (uint16_t)(0x100 + i * 3)));
        const std::vector<int> t = warTargets(99, members, {0, 2});
        int a = 0, b = 0;
        for (int p : t)
            a += p == 0, b += p == 2;
        check(a + b == 7 && std::abs(a - b) <= 1, "war targets: spread evenly over the CJs (" + n(a) + " / " + n(b) + ")");
        check(warTargets(99, members, {0, 2}) == t, "war targets: the same on every game");
        int guns = 0, never = 0, always = 0;
        for (uint32_t seed = 0; seed < 1000; ++seed)
            guns += warGuns(mix(seed, 5), 35), never += warGuns(seed, 0), always += warGuns(seed, 100);
        check(guns > 300 && guns < 400 && never == 0 && always == 1000, "guns in " + n(guns / 10) + " % of wars at 35 %, never at 0, always at 100");
    }

    // a crowd of 30 civilians around the dancers, spread 2..18 m out
    std::vector<PedView> crowd;
    for (int i = 0; i < 30; ++i)
        crowd.push_back(ped((uint16_t)(0x100 + i), i % 2 ? kCivFemale : kCivMale, 2.0f + (float)(i % 9) * 2.0f, (float)(i % 5) - 2.0f));

    // ---- the dance: who joins, by ped type and the number of dancers ----
    {
        auto joined = [&](int dancers, int crowdSetting) {
            int j = 0, any = 0;
            for (uint32_t seed = 1; seed <= 20; ++seed)
            {
                Rules r;
                r.cfg.crowd = crowdSetting;
                std::vector<Decision> ds;
                Calls calls;
                r.onEmote(ev(0, kDance, 1000, 0, 0, seed * 131u), crowd, ds, calls, dancers);
                j += countOf(ds, rJoinDance);
                for (const Decision &d : ds)
                    any += d.reaction != rGlance;
            }
            return std::make_pair(j, any);
        };
        const auto one = joined(1, 2), three = joined(3, 2), small = joined(3, 1), off = joined(3, 0);
        check(one.first > 0 && three.first > one.first, "more dancers, more people join (" + n(one.first) + " -> " + n(three.first) + " in 20 dances)");
        check(three.second <= 20 * 12 && small.second <= 20 * 5 && off.second == 0, "the crowd setting caps who takes part (rowdy " + n(three.second) + ", small " + n(small.second) + ", off 0)");
        Rules r;
        std::vector<Decision> ds;
        Calls calls;
        r.onEmote(ev(0, kDance, 1000), {ped(0x10, kBum, 3, 0), ped(0x11, kCop, 4, 0), ped(0x12, kOther, 3, 1)}, ds, calls);
        const Decision *bum = find(ds, 0x10), *cop = find(ds, 0x11);
        check(bum && bum->reaction == rJoinDance && !find(ds, 0x12), "a bum always dances along; a medic ignores it");
        check(!cop || cop->reaction == rWatch, "a cop only watches");
        int grove = 0, rivalJoin = 0;
        for (uint32_t seed = 1; seed <= 200; ++seed)
        {
            Rules g;
            g.onEmote(ev(0, kDance, 1000, 0, 0, seed * 7u), {ped(0x20, kGang, 8, 0, kGrove), ped(0x21, kGang, 9, 2, 9)}, ds, calls);
            const Decision *gd = find(ds, 0x20), *rd = find(ds, 0x21);
            grove += gd && gd->reaction == rJoinDance;
            rivalJoin += rd && rd->reaction == rJoinDance;
        }
        check(grove > 70 && grove < 130 && rivalJoin == 0, "Grove join about half the time (" + n(grove) + " of 200), rivals never");
    }

    // ---- a gang group: one flip-off an insult, two a fistfight, three a war ----
    {
        // three Ballas in front of the CJ (who faces +x), a Vagos, a civilian
        const std::vector<PedView> g = {ped(0x700, kGang, 5, 0, 7), ped(0x701, kGang, 6, 2, 7), ped(0x702, kGang, 7, -2, 7), ped(0x703, kGang, 6, 4, 9), ped(0x704, kCivMale, 6, -6)};
        Rules r;
        std::vector<Decision> ds;
        Calls calls;
        r.onEmote(ev(0, kTaunt, 1000), g, ds, calls);
        check(countOf(ds, rInsult) == 3 && !calls.war && (!find(ds, 0x703) || find(ds, 0x703)->reaction != rInsult), "flip-off 1: the group insults back (the Vagos not)");
        r.onEmote(ev(0, kTaunt, 6000), g, ds, calls);
        check(countOf(ds, rBrawl) == 3 && !calls.war, "flip-off 2 within 20 s: a fistfight with the group");
        Rules r3;
        for (int i = 0; i < 3; ++i)
            r3.onEmote(ev(0, kTaunt, 1000 + i * 6000, 0, 0, 7 + i), g, ds, calls);
        check(calls.war && calls.warGang == 7 && calls.warGroup.size() == 3 && calls.warPlayers == std::vector<int>{0}, "flip-off 3: war on that CJ");
        // the fistfight brought them up close, beside the CJ: the third flip-off still counts
        Rules rc;
        rc.onEmote(ev(0, kTaunt, 1000), g, ds, calls);
        rc.onEmote(ev(0, kTaunt, 6000), g, ds, calls);
        const std::vector<PedView> close = {ped(0x700, kGang, 0.5f, 1.0f, 7), ped(0x701, kGang, -0.8f, -0.5f, 7), ped(0x702, kGang, 1.0f, -1.2f, 7)};
        rc.onEmote(ev(0, kTaunt, 11000), close, ds, calls);
        check(calls.war && calls.warGroup.size() == 3, "flip-off 3 at the group fighting you up close: war");
        // two CJs within 4 s: war at once
        Rules t;
        t.onEmote(ev(0, kTaunt, 1000), g, ds, calls);
        t.onEmote(ev(1, kTaunt, 3500, 0, 1, 55), g, ds, calls);
        check(calls.war && calls.warPlayers == std::vector<int>({0, 1}), "two CJs flip them off together: war at once, on both");
        Rules late;
        late.onEmote(ev(0, kTaunt, 1000), g, ds, calls);
        late.onEmote(ev(1, kTaunt, 6000, 0, 1, 55), g, ds, calls);
        check(!calls.war && countOf(ds, rBrawl) == 3, "5 s apart: not together (the second step: a fistfight)");
        // behind the CJ: no group
        Rules b;
        Event back = ev(0, kTaunt, 1000);
        back.heading = 3.14159f;
        b.onEmote(back, g, ds, calls);
        check(countOf(ds, rInsult) == 0, "a group behind the CJ is not flipped off");
        // Grove works the same
        std::vector<PedView> grove = g;
        for (auto &p : grove)
            if (p.gang == 7)
                p.gang = kGrove;
        Rules gr;
        for (int i = 0; i < 3; ++i)
            gr.onEmote(ev(0, kTaunt, 1000 + i * 6000, 0, 0, 7 + i), grove, ds, calls);
        check(calls.war && calls.warGang == kGrove, "Grove goes to war the same way");
        // the host's setting
        Rules ins, brawl;
        ins.cfg.gangWar = 0, brawl.cfg.gangWar = 1;
        for (int i = 0; i < 3; ++i)
        {
            ins.onEmote(ev(0, kTaunt, 1000 + i * 6000, 0, 0, 7 + i), g, ds, calls);
            check(!calls.war && countOf(ds, rInsult) == 3, "setting Insults: flip-off " + n(i + 1) + " stays an insult");
        }
        for (int i = 0; i < 3; ++i)
            brawl.onEmote(ev(0, kTaunt, 1000 + i * 6000, 0, 0, 7 + i), g, ds, calls);
        check(!calls.war && countOf(ds, rBrawl) == 3, "setting Brawl only: the third flip-off stays a fistfight");
        // Raise 'em up with guns at a group: war at once
        Rules ra;
        Event raise = ev(0, kRaise, 1000);
        raise.armed = true;
        ra.onEmote(raise, g, ds, calls);
        check(calls.war && calls.warGang == 7, "Raise 'em up with guns at a gang group: war");
        // a lone gang member: squares up, then a fistfight
        Rules lone;
        lone.onEmote(ev(0, kTaunt, 1000), {ped(0x900, kGang, 3, 0, 9)}, ds, calls);
        check(ds.size() == 1 && ds[0].reaction == rAngry, "a lone gang member squares up");
        lone.onEmote(ev(1, kTaunt, 5000), {ped(0x900, kGang, 3, 0, 9)}, ds, calls);
        check(ds.size() == 1 && ds[0].reaction == rBrawl && ds[0].player == 1, "again within 20 s: a fistfight");
        // dancing in a rival group's face for 10 s counts as a step
        Rules f;
        int64_t t0 = 1000;
        bool stepped = false;
        for (int i = 0; i <= 11; ++i)
        {
            Event d = ev(2, kDance, t0 + i * 1000);
            f.danceFace(d, {ped(0x600, kGang, 3, 0, 7), ped(0x601, kGang, 4, 1, 7)}, ds, calls);
            stepped |= countOf(ds, rInsult) == 2;
            if (i < 9)
                check(ds.empty(), "dancing in their face " + n(i) + " s: nothing yet");
        }
        check(stepped, "dancing in a rival group's face for 10 s: they insult back (a step of heat)");
    }

    // ---- Raise 'em up: Grove chant, civilians shocked with guns ----
    {
        int shocked = 0, fled = 0, chant = 0;
        for (uint32_t seed = 1; seed <= 50; ++seed)
        {
            Rules r;
            std::vector<Decision> ds;
            Calls calls;
            Event e = ev(0, kRaise, 1000, 0, 0, seed * 3u);
            e.armed = true;
            e.heading = 3.14159f; // away from them: no group in front
            r.onEmote(e, {ped(0x40, kCivMale, 8, 0), ped(0x41, kGang, 6, 3, kGrove)}, ds, calls);
            const Decision *c = find(ds, 0x40), *g = find(ds, 0x41);
            shocked += c && c->reaction == rShocked, fled += c && c->reaction == rFlee, chant += g && g->reaction == rChant;
        }
        check(chant == 50 && shocked + fled == 50 && fled > 3 && fled < 20, "Raise 'em up with guns: Grove chant, civilians shocked, about 1 in 5 run (" + n(fled) + " of 50)");
    }

    // ---- cops: warn, then chase ----
    {
        Rules r;
        std::vector<PedView> cop = {ped(0x300, kCop, 5, 0)};
        std::vector<Decision> ds;
        Calls calls;
        r.onEmote(ev(1, kTaunt, 1000), cop, ds, calls);
        check(ds.size() == 1 && ds[0].reaction == rCopWarn, "flip-off in front of a cop: a warning");
        r.onEmote(ev(1, kPointLaugh, 5000), cop, ds, calls);
        check(ds.size() == 1 && ds[0].reaction == rCopChase && ds[0].player == 1, "again within 30 s: chase");
        r.onEmote(ev(1, kTaunt, 9000), cop, ds, calls);
        check(ds.size() == 1 && ds[0].reaction == rCopWarn, "after a chase the count starts over");
        Rules r3;
        r3.onEmote(ev(0, kSurrender, 1000), cop, ds, calls);
        r3.onEmote(ev(1, kSurrender, 4000), cop, ds, calls);
        r3.onEmote(ev(2, kSurrender, 7000), cop, ds, calls);
        check(ds.size() == 1 && ds[0].reaction == rCopArrest && ds[0].variant == 3, "3 CJs surrender to a cop: he is surrounded");
    }

    // ---- fake punch, cooldown, talk ----
    {
        Rules r;
        std::vector<PedView> p = {ped(0x400, kCivMale, 1.5f, 0), ped(0x401, kCivFemale, 2.5f, 0.5f), ped(0x402, kCivMale, 10, 0)};
        std::vector<Decision> ds;
        Calls calls;
        r.onEmote(ev(0, kFakePunch, 1000), p, ds, calls);
        check(countOf(ds, rFlinch) == 2 && !find(ds, 0x402), "fake punch: the two close flinch");
        r.onEmote(ev(0, kFakePunch, 1000, 0, 0, 5, true), p, ds, calls);
        check(ds.empty(), "fake punch from a car: nothing");
        Rules c;
        int reacted = 0;
        for (int i = 0; i < 20; ++i)
        {
            c.onEmote(ev(i % 3, kWave, 1000 + i * 200, 0, 0, (uint32_t)i * 31), {ped(0x500, kCivMale, 3, 0)}, ds, calls);
            reacted += (int)ds.size();
        }
        check(reacted <= 2, "wave spam (20 in 4 s): the ped reacts at most twice (" + n(reacted) + ")");
        Rules t;
        std::vector<PedView> tp = {ped(0x600, kCivMale, 3, 0), ped(0x601, kCivFemale, 4, 1), ped(0x602, kCivMale, 30, 0)};
        int answers = 0, far = 0;
        for (int i = 0; i < 40; ++i)
        {
            Decision d;
            if (t.talkTick(0, 0, 0, mix((uint32_t)i, 0), 1000 + i * 4000, tp, d))
                ++answers, far += d.ped == 0x602;
        }
        check(answers >= 4 && answers <= 30 && far == 0, "talk: " + n(answers) + " answers in 40 ticks, none from 30 m");
    }

    // ---- the same event and peds give the same decisions (every owner game is deterministic) ----
    {
        Rules a, b;
        std::vector<Decision> da, db;
        Calls ca, cb;
        a.onEmote(ev(0, kDance, 1000, 0, 0, 4242), crowd, da, ca, 2);
        b.onEmote(ev(0, kDance, 1000, 0, 0, 4242), crowd, db, cb, 2);
        bool same = da.size() == db.size() && !da.empty();
        for (size_t i = 0; same && i < da.size(); ++i)
            same = da[i].ped == db[i].ped && da[i].reaction == db[i].reaction && da[i].variant == db[i].variant;
        check(same, "deterministic");
    }

    std::printf("emotes check: %s\n", g_fail ? "FAILED" : "ok");
    return g_fail ? 1 : 0;
}

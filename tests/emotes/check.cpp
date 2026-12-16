// [sa] Emotes NPCs react to: headless check of the rules (src/game/sa_emotes_core.h). python3 tools/emotes_check.py
#include "game/sa_emotes_core.h"

#include <cstdio>
#include <string>

using namespace gtasa::emotes;

static int g_fail = 0;
static void check(bool ok, const std::string &what)
{
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++g_fail;
}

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

int main()
{
    check(sizeof(EmoteMsg) == 28 && sizeof(TalkMsg) == 8 && sizeof(ReactRec) == 6 && sizeof(ReactHead) == 8, "wire sizes");
    check(kindOf(6, 280) == kCop && kindOf(8, 105) == kGang && kindOf(5, 10) == kCivFemale && kindOf(4, 7) == kCivMale && kindOf(18, 274) == kOther, "ped kinds");
    for (int e = 1; e < kEmoteCount; ++e)
        check(def(e).name && variantCount(e) >= 1, std::string("emote table: ") + def(e).name);

    // a crowd of 30 civilians around the dancers, spread 2..18 m out
    std::vector<PedView> crowd;
    for (int i = 0; i < 30; ++i)
        crowd.push_back(ped((uint16_t)(0x100 + i), i % 2 ? kCivFemale : kCivMale, 2.0f + (float)(i % 9) * 2.0f, (float)(i % 5) - 2.0f));

    // stacking: one dancer draws glances, three draw a crowd
    {
        Rules r;
        std::vector<Decision> ds;
        r.onEmote(ev(0, kDance, 1000), crowd, ds);
        const int one = (int)ds.size();
        check(countOf(ds, rGather) + countOf(ds, rCheer) + countOf(ds, rFilm) + countOf(ds, rJoinDance) == 0, "1 dancer: no crowd yet");
        check(one > 0 && countOf(ds, rGlance) == one, "1 dancer: a few glance (" + std::to_string(one) + ")");
        Rules r3;
        r3.onEmote(ev(0, kDance, 1000), crowd, ds);
        r3.onEmote(ev(1, kDance, 4000, 1, 0, 99), crowd, ds); // past the cooldown of the first
        r3.onEmote(ev(2, kDance, 7000, 0, 1, 777), crowd, ds);
        const int crowdNow = countOf(ds, rGather) + countOf(ds, rCheer) + countOf(ds, rFilm) + countOf(ds, rJoinDance);
        check(r3.stackAt(kDance, 0, 0, kRangeCrowd, 7000) == 3, "3 dancers stack to 3");
        check(crowdNow > one && crowdNow >= 10, "3 dancers: a crowd (" + std::to_string(crowdNow) + " cheer, film, dance, gather)");
        check(countOf(ds, rFilm) >= 1, "3 dancers: someone films");
        // the same player dancing three times is still a stack of 1
        Rules rs;
        rs.onEmote(ev(0, kDance, 1000), crowd, ds);
        rs.onEmote(ev(0, kDance, 4000), crowd, ds);
        rs.onEmote(ev(0, kDance, 7000), crowd, ds);
        check(rs.stackAt(kDance, 0, 0, kRangeCrowd, 7000) == 1 && countOf(ds, rGather) == 0, "one CJ spamming dance does not stack");
        // old emotes fall out of the stack
        check(r3.stackAt(kDance, 0, 0, kRangeCrowd, 7000 + kStackMs + 1) == 0, "the stack forgets after 8 s");
    }

    // gang escalation: three CJs taunting the same gang member start a brawl, and his homies join
    {
        Rules r;
        // one Families member close, two more of his a little further (not a group in front of the CJs), a Vagos
        std::vector<PedView> gang = {ped(0x200, kGang, 3, 0, 8), ped(0x201, kGang, 14, 3, 8), ped(0x202, kGang, 14, -3, 8), ped(0x203, kGang, 8, 0, 9), ped(0x204, kCivMale, 30, 30)};
        std::vector<Decision> ds;
        r.onEmote(ev(0, kTaunt, 1000), gang, ds);
        const Decision *d = find(ds, 0x200);
        check(d && d->reaction == rAngry, "taunt 1: the nearest gang member in front gets angry");
        r.onEmote(ev(1, kTaunt, 4000, 0, 0, 55), gang, ds);
        d = find(ds, 0x200);
        check(d && d->reaction == rAngry, "taunt 2 (another CJ): angry");
        r.onEmote(ev(2, kTaunt, 7000, 0, 0, 77), gang, ds);
        d = find(ds, 0x200);
        check(d && d->reaction == rBrawl && d->player == 2 && d->escalation, "taunt 3 (a third CJ): brawl, at the last taunter");
        check(countOf(ds, rBrawl) == 1 + kBrawlHelpers, "his gang joins (" + std::to_string(countOf(ds, rBrawl)) + " brawling)");
        const Decision *other = find(ds, 0x203);
        check(!other || other->reaction != rBrawl, "another gang does not join");
        // one CJ taunting four times also starts it
        Rules r1;
        for (int i = 0; i < 4; ++i)
            r1.onEmote(ev(0, kTaunt, 1000 + i * 3000, 0, 0, 10 + i), gang, ds);
        d = find(ds, 0x200);
        check(d && d->reaction == rBrawl, "one CJ taunting 4 times: brawl");
        // a brawler does not start another brawl while brawling; after it ends it can
        r1.onEmote(ev(1, kTaunt, 14000), gang, ds);
        d = find(ds, 0x200);
        check(!d || d->reaction != rBrawl, "no second brawl while brawling");
    }

    // gang war: two CJs flipping off a group of three Families: the whole gang near comes for them, split between the two
    {
        Rules r;
        std::vector<PedView> g = {ped(0x700, kGang, 3, 0, 8), ped(0x701, kGang, 4, 2, 8), ped(0x702, kGang, 5, -2, 8), ped(0x703, kGang, 18, 0, 8),
                                  ped(0x704, kGang, 4, 4, 9), ped(0x705, kCivMale, 6, 0)};
        std::vector<Decision> ds;
        r.onEmote(ev(0, kTaunt, 1000), g, ds);
        check(countOf(ds, rGangWar) == 0, "flipping off a group once: no war yet");
        r.onEmote(ev(1, kTaunt, 3000, 0, 0, 91), g, ds);
        check(countOf(ds, rGangWar) == 4, "a second CJ flips them off: gang war, all 4 Families near (" + std::to_string(countOf(ds, rGangWar)) + ")");
        bool both = false, none9 = !find(ds, 0x704) || find(ds, 0x704)->reaction != rGangWar;
        int at0 = 0, at1 = 0;
        for (const Decision &d : ds)
            if (d.reaction == rGangWar)
                at0 += d.player == 0, at1 += d.player == 1;
        both = at0 > 0 && at1 > 0;
        check(both && none9, "the war goes after both CJs, the Vagos stay out");
        Rules r2; // two members are not a group
        std::vector<PedView> two = {ped(0x710, kGang, 3, 0, 8), ped(0x711, kGang, 4, 2, 8)};
        r2.onEmote(ev(0, kTaunt, 1000), two, ds);
        r2.onEmote(ev(1, kTaunt, 3000), two, ds);
        check(countOf(ds, rGangWar) == 0, "two gang members: no war");
        Rules r3; // one CJ, three times
        for (int i = 0; i < 3; ++i)
            r3.onEmote(ev(0, kTaunt, 1000 + i * 3000, 0, 0, 7 + i), g, ds);
        check(countOf(ds, rGangWar) == 4, "one CJ flipping off a group 3 times: war");
    }

    // dance-off: a ped steps up, the CJ dances three more times, a verdict; stopping loses
    {
        int started = 0, wins = 0, losses = 0;
        for (uint32_t seed = 1; seed <= 60; ++seed)
        {
            Rules r;
            std::vector<PedView> p = {ped(0x800, kCivMale, 2, 0), ped(0x801, kCivFemale, 15, 0)};
            std::vector<Decision> ds;
            r.onEmote(ev(0, kDance, 1000, 0, 0, seed * 977u), p, ds);
            const Decision *d = find(ds, 0x800);
            if (!d || d->reaction != rDanceOff)
                continue;
            ++started;
            uint16_t pid = 0;
            int rounds = -1;
            bool ok = r.duelOf(0, pid, rounds) && pid == 0x800 && rounds == 0;
            for (int k = 1; k <= kDuelRounds && ok; ++k)
            {
                r.onEmote(ev(0, kDance, 1000 + k * 3000, 0, 0, seed * 31u + k), p, ds);
                d = find(ds, 0x800);
                if (k < kDuelRounds)
                    ok = d && d->reaction == rDanceOff && d->variant == k;
                else
                    ok = d && (d->reaction == rDanceWin || d->reaction == rDanceLose), wins += d && d->reaction == rDanceLose, losses += d && d->reaction == rDanceWin;
            }
            if (!ok)
                check(false, "dance-off rounds go 0, 1, 2, verdict (seed " + std::to_string(seed) + ")");
            check(!r.duelOf(0, pid, rounds), "dance-off over");
        }
        check(started >= 10 && started <= 45, "a dancer gets challenged sometimes (" + std::to_string(started) + " of 60)");
        check(wins > 0 && losses > 0, "alone, the CJ wins some and loses some (" + std::to_string(wins) + " / " + std::to_string(losses) + ")");
        // stopping: the next dance after 10 s loses
        Rules r;
        std::vector<PedView> p = {ped(0x900, kGang, 2, 0, 8)};
        std::vector<Decision> ds;
        uint32_t seed = 1;
        for (; seed < 200; ++seed)
        {
            Rules t;
            t.onEmote(ev(0, kDance, 1000, 0, 0, seed), p, ds);
            if (find(ds, 0x900))
                break;
        }
        r.onEmote(ev(0, kDance, 1000, 0, 0, seed), p, ds);
        r.onEmote(ev(0, kDance, 1000 + kDuelTimeoutMs + 500, 0, 0, 5), p, ds);
        const Decision *d = find(ds, 0x900);
        check(d && d->reaction == rDanceWin, "stopped dancing for 10 s: the ped wins");
        // friends dancing along win it
        Rules rf;
        rf.onEmote(ev(0, kDance, 1000, 0, 0, seed), p, ds);
        for (int k = 1; k <= kDuelRounds; ++k)
        {
            rf.onEmote(ev(1, kDance, 1000 + k * 3000 - 500, 1, 0, 400 + k), p, ds); // a friend dances alongside
            rf.onEmote(ev(0, kDance, 1000 + k * 3000, 0, 0, 500 + k), p, ds);
        }
        d = find(ds, 0x900);
        check(d && d->reaction == rDanceLose, "with a friend dancing along the CJ wins the dance-off");
    }

    // cops: warn, then chase
    {
        Rules r;
        std::vector<PedView> cop = {ped(0x300, kCop, 5, 0)};
        std::vector<Decision> ds;
        r.onEmote(ev(1, kTaunt, 1000), cop, ds);
        check(ds.size() == 1 && ds[0].reaction == rCopWarn, "taunt in front of a cop: a warning");
        r.onEmote(ev(1, kPointLaugh, 5000), cop, ds);
        check(ds.size() == 1 && ds[0].reaction == rCopChase && ds[0].player == 1, "again within 30 s: chase");
        r.onEmote(ev(1, kTaunt, 9000), cop, ds);
        check(ds.size() == 1 && ds[0].reaction == rCopWarn, "after a chase the count starts over");
        Rules r2;
        r2.onEmote(ev(1, kTaunt, 1000), cop, ds);
        r2.onEmote(ev(1, kTaunt, 1000 + kCopMemoryMs + 1000), cop, ds);
        check(ds.size() == 1 && ds[0].reaction == rCopWarn, "after 30 s: a warning again");
        Rules r3;
        r3.onEmote(ev(0, kSurrender, 1000), cop, ds);
        r3.onEmote(ev(1, kSurrender, 4000), cop, ds);
        r3.onEmote(ev(2, kSurrender, 7000), cop, ds);
        check(ds.size() == 1 && ds[0].reaction == rCopArrest && ds[0].variant == 3, "3 CJs surrender to a cop: he is surrounded");
    }

    // fake punch: the people close in front flinch, not the ones far away
    {
        Rules r;
        std::vector<PedView> p = {ped(0x400, kCivMale, 1.5f, 0), ped(0x401, kCivFemale, 2.5f, 0.5f), ped(0x402, kCivMale, 10, 0)};
        std::vector<Decision> ds;
        r.onEmote(ev(0, kFakePunch, 1000), p, ds);
        check(countOf(ds, rFlinch) == 2 && !find(ds, 0x402), "fake punch: the two close flinch");
        r.onEmote(ev(0, kFakePunch, 1000, 0, 0, 5, true), p, ds);
        check(ds.empty(), "fake punch from a car: nothing");
    }

    // cooldown: a ped reacts at most every 2.5 s
    {
        Rules r;
        std::vector<PedView> p = {ped(0x500, kCivMale, 3, 0)};
        std::vector<Decision> ds;
        int reacted = 0;
        for (int i = 0; i < 20; ++i)
        {
            r.onEmote(ev(i % 3, kWave, 1000 + i * 200, 0, 0, (uint32_t)i * 31), p, ds);
            reacted += (int)ds.size();
        }
        check(reacted <= 2, "wave spam (20 in 4 s): the ped reacts at most twice (" + std::to_string(reacted) + ")");
    }

    // talk: an answer now and then, never from far away
    {
        Rules r;
        std::vector<PedView> p = {ped(0x600, kCivMale, 3, 0), ped(0x601, kCivFemale, 4, 1), ped(0x602, kCivMale, 30, 0)};
        int answers = 0, far = 0;
        for (int i = 0; i < 40; ++i)
        {
            Decision d;
            if (r.talkTick(0, 0, 0, mix((uint32_t)i, 0), 1000 + i * 4000, p, d))
                ++answers, far += d.ped == 0x602, check(d.reaction == rTalkBack, "talk answer is a talk-back");
        }
        check(answers >= 4 && answers <= 30 && far == 0, "talk: " + std::to_string(answers) + " answers in 40 ticks, none from 30 m");
    }

    // the same event and peds give the same decisions (every owner game is deterministic)
    {
        Rules a, b;
        std::vector<Decision> da, db;
        a.onEmote(ev(0, kCheer, 1000, 0, 0, 4242), crowd, da);
        b.onEmote(ev(0, kCheer, 1000, 0, 0, 4242), crowd, db);
        bool same = da.size() == db.size();
        for (size_t i = 0; same && i < da.size(); ++i)
            same = da[i].ped == db[i].ped && da[i].reaction == db[i].reaction && da[i].variant == db[i].variant;
        check(same, "deterministic");
    }

    std::printf("emotes check: %s\n", g_fail ? "FAILED" : "ok");
    return g_fail ? 1 : 0;
}

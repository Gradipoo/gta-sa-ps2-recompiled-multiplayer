// [sa] Wingman: headless check of the parts without the game (src/game/sa_wingman_core.h): the taste, the round scores at the edges of
// the beat window, the totals and endings, the help caps, the slap and its knockout roll, the places, the wire. python3 tools/wingman_check.py
#include "game/sa_wingman_core.h"
#include "game/sa_coopmods.h"

#include <cmath>
#include <cstdio>
#include <string>

using namespace gtasa::wingman;

static int g_fail = 0;
static void check(bool ok, const std::string &what)
{
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++g_fail;
}
static std::string n(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}
static Press press(int dir, int offMs) { return Press{(uint8_t)dir, dir != dNone && onBeat(offMs)}; }

int main()
{
    check(sizeof(WingMsg) == 24 && sizeof(ConfigMsg) == 12 && sizeof(gtasa::coopmods::ListMsg) == 8, "wire sizes: WingMsg 24, ConfigMsg 12, the mods list 8");
    check(comboId(3, 7) == (3u << 24 | 7u), "combo id: wingman << 24 | count");

    // the taste: the same from (owner, id) on every game; two loved and one hated (a bum: three loved, one hated)
    {
        bool same = true, shape = true, bumOk = true;
        int gangUp = 0, civClap = 0, gangs = 0, civs = 0;
        for (int owner = 0; owner < 4; ++owner)
            for (uint16_t id = 1; id < 400; id += 7)
            {
                const Kind kinds[] = {kCivMale, kCivFemale, kGang, kBum};
                for (Kind k : kinds)
                {
                    const int gang = k == kGang ? 7 + id % 3 : -1;
                    const Taste a = tasteOf(owner, id, k, gang), b = tasteOf(owner, id, k, gang);
                    int hated = 0;
                    for (int d = 1; d < dCount; ++d)
                        same &= a.of[d] == b.of[d], hated += a.of[d] < 0;
                    if (k == kBum)
                        bumOk &= a.loved() == 3 && hated == 1 && a.of[dDown] < 0;
                    else
                        shape &= a.loved() == 2 && hated == 1;
                    if (k == kGang && gang != kGrove)
                        ++gangs, gangUp += a.of[dUp] > 0;
                    if (k == kCivMale)
                        ++civs, civClap += a.of[dLeft] > 0;
                }
            }
        check(same, "the taste is the same every time from (owner, id)");
        check(shape, "two calls loved and one hated");
        check(bumOk, "bums love everything but Present");
        check(gangUp == gangs && civClap == civs, "rival gangs always love Big up, civilians always love Clap him up (" + n(gangUp) + "/" + n(gangs) + ")");
        check(tasteOf(0, 5, kCivMale, -1).of[dUp] != 9 && tasteOf(1, 5, kCivMale, -1).loved() == 2, "another owner's person with the same id has a taste of its own");
    }

    // a round's score at the edges of the beat window
    {
        Taste t;
        t.of[dUp] = 1, t.of[dLeft] = 1, t.of[dDown] = -1;
        check(roundScore(press(dUp, 0), press(dUp, 0), t, 0, 0) == 3, "a loved call and the matching answer, both on the beat: 3");
        check(roundScore(press(dUp, 150), press(dUp, -150), t, 0, 0) == 3, "150 ms off still counts");
        check(roundScore(press(dUp, 151), press(dUp, 0), t, 0, 0) == 0, "a call 151 ms late is no call: the answer and the taste do not count");
        check(roundScore(press(dUp, 0), press(dUp, 151), t, 0, 0) == 2, "a late answer: the call and the taste only");
        check(roundScore(press(dUp, 0), press(dLeft, 0), t, 0, 0) == 2, "the wrong pose: no point for it");
        check(roundScore(press(dDown, 0), press(dDown, 0), t, 0, 0) == 1, "a hated call: +1 +1 -1");
        check(roundScore(press(dRight, 0), press(dRight, 0), t, 0, 0) == 2, "a call they do not care about: 2");
        check(roundScore(press(dNone, 0), press(dNone, 0), t, 0, 0) == 0, "nothing pressed: 0");
        check(roundScore(press(dUp, 0), press(dUp, 0), t, 3, 0) == 4, "backup: +1 at most per round");
        check(roundScore(press(dNone, 0), press(dNone, 0), t, 0, 5) == -2, "heckles: -1 each, at most 2 per round");
        Tally tl;
        bool a = tl.help(0, 1), b = tl.help(0, 1), c = tl.help(0, -1), d = tl.help(0, -1), e = tl.help(0, -1);
        check(a && !b && c && d && !e, "the owner counts 1 backup and 2 heckles in a round, no more");
        check(!tl.help(3, 1) && !tl.help(-1, 1), "no help outside the 3 rounds");
    }

    // totals and endings
    {
        check(ending(9, true, 0) == eFriend && ending(12, true, 0) == eFriend, "9 or more: a fan and a friend");
        check(ending(8, true, 0) == eFollow && ending(6, true, 2) == eFollow, "6 to 8: a fan");
        check(ending(6, true, 3) == eFull && ending(9, true, 3) == eFull, "a star with 3 fans already: the cheer, no fan");
        check(ending(5, true, 0) == eShrug && ending(3, true, 0) == eShrug, "3 to 5: a shrug");
        check(ending(2, true, 0) == eSlap && ending(-3, true, 0) == eSlap, "2 or less: a slap");
        check(ending(2, false, 0) == eShrug, "slaps off: a shrug instead");
        check(roundReact(3) == rrLove && roundReact(4) == rrLove && roundReact(1) == rrWatch && roundReact(2) == rrWatch && roundReact(0) == rrMeh &&
                  roundReact(-2) == rrMeh,
              "round reactions: 3+ love it, 1-2 watch, 0- head shake");
        // a perfect combo on a loved call is 9
        Taste t = tasteOf(0, 77, kCivMale, -1);
        int loved = dNone;
        for (int d = 1; d < dCount && loved == dNone; ++d)
            if (t.of[d] > 0)
                loved = d;
        Tally tl;
        for (int r = 0; r < kRounds; ++r)
            tl.call[r] = press(loved, 10), tl.answer[r] = press(loved, -20), tl.scoreRound(r, t);
        check(tl.total() == 9 && ending(tl.total(), true, 0) == eFriend, "three perfect rounds on a loved call: 9, a friend comes too");
        Tally bad;
        for (int r = 0; r < kRounds; ++r)
            bad.scoreRound(r, t);
        check(bad.total() == 0 && ending(bad.total(), true, 0) == eSlap, "nothing pressed: 0, a slap");
        bad.bonus = 1;
        check(bad.total() == 1, "the fan bonus adds 1");
    }

    // the slap
    {
        const uint32_t seed = 0xC0FFEEu;
        SlapResult r = slap(100.0f, 15, 35, seed, 1);
        check(!r.knockout && std::fabs(r.health - 85.0f) < 0.01f, "100 health: 85 after a slap");
        r = slap(40.0f, 15, 100, seed, 1);
        check(!r.knockout && std::fabs(r.health - 25.0f) < 0.01f, "40 health never dies, even at 100 %");
        r = slap(26.0f, 30, 100, seed, 1);
        check(!r.knockout && r.health >= 1.0f, "over 25 health a slap leaves at least 1");
        r = slap(20.0f, 15, 100, seed, 1);
        check(r.knockout && r.health == 0.0f, "20 health and a 100 % chance: knocked out");
        r = slap(25.0f, 15, 100, seed, 2);
        check(r.knockout, "25 health counts as 25 or less");
        r = slap(20.0f, 15, 0, seed, 1);
        check(!r.knockout && std::fabs(r.health - 5.0f) < 0.01f, "20 health and a 0 % chance: 5 left");
        r = slap(10.0f, 15, 0, seed, 1);
        check(!r.knockout && std::fabs(r.health - 1.0f) < 0.01f, "10 health and 0 %: at least 1 left");
        r = slap(80.0f, 0, 35, seed, 1);
        check(std::fabs(r.health - 80.0f) < 0.01f, "damage 0: nothing");
        int kos = 0;
        for (uint32_t s = 0; s < 2000; ++s)
            kos += koRoll(s * 2654435761u, (int)(s % 4), 35);
        check(kos > 2000 * 30 / 100 && kos < 2000 * 40 / 100, "the knockout roll at 35 %: " + n(kos / 20.0) + " %");
        check(koRoll(seed, 3, 35) == koRoll(seed, 3, 35), "the roll is the same on every game");
    }

    // places
    {
        Place star, wing;
        places(0, 0, 0, 3, 1, 3, star, wing);
        check(std::fabs(star.x) < 0.01f && std::fabs(star.y - kStarGap) < 0.01f, "the star 1.5 m in front of the person, on his side");
        check(std::fabs(star.heading - 180.0f) < 0.5f, "the star faces the person (" + n(star.heading) + ")");
        const float dw = std::hypot(wing.x - star.x, wing.y - star.y);
        check(dw > 0.7f && dw < 1.0f && wing.x > 0, "the wingman about 0.8 m beside the star, on his side (" + n(dw) + " m)");
        check(wing.heading > 90.0f && wing.heading < 180.0f, "the wingman half turned toward the star (" + n(wing.heading) + ")");
        places(0, 0, 0, 3, -1, 3, star, wing);
        check(wing.x < 0, "a wingman on the other side stays there");
        places(5, 5, 5, 5, 6, 5, star, wing);
        check(std::isfinite(star.x) && std::isfinite(wing.heading), "a star on top of the person: still places");
    }

    // the stick
    check(stickDir(0, -128) == dUp && stickDir(0, 127) == dDown && stickDir(-128, 0) == dLeft && stickDir(127, 0) == dRight && stickDir(30, -40) == dNone,
          "the stick past half picks the call");
    check(beatOf(2, bReact) == 11 && comboBeats() == 12 && beatMs(1000, 3) == 1000 + 3 * kBeatMs, "the beats: 3 rounds of 4");
    check(kindOf(6, 100) == kCop && kindOf(8, 100) == kGang && kindOf(21, 100) == kBum && kindOf(4, 100) == kCivMale && kindOf(19, 100) == kOther,
          "kinds by ped type");
    check(!listens(kCop) && !listens(kOther) && listens(kBum) && listens(kGang), "cops and mission people never listen");

    // following: who comes along when the key is pressed at them
    check(recruitAnswer(kCivMale, true, false, 0) == rcJoins && recruitAnswer(kCivFemale, true, false, 0) == rcJoins && recruitAnswer(kBum, true, false, 0) == rcJoins &&
              recruitAnswer(kGang, true, false, kMaxFollowers - 1) == rcJoins,
          "civilians, bums and gang members come along");
    check(recruitAnswer(kGang, true, false, kMaxFollowers) == rcFull, "the eighth does not");
    check(recruitAnswer(kCop, true, false, 0) == rcCop && recruitAnswer(kOther, true, false, 0) == rcNo && recruitAnswer(kCivMale, true, true, 0) == rcNo,
          "nor a cop, a medic, or somebody who slapped a pair lately");
    check(recruitAnswer(kCivMale, false, false, 0) == rcBusy, "nor somebody who is another's");
    check(facing(0, 2, 1.5707963f) && facing(1, 2, 1.5707963f) && !facing(2, 1, 1.5707963f) && !facing(0, -2, 1.5707963f) && facing(0, -0.2f, 1.5707963f),
          "faced: within 35 degrees of straight ahead, or right there");

    std::printf("wingman check: %s\n", g_fail ? "FAILED" : "ok");
    return g_fail ? 1 : 0;
}

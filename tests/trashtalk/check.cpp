// CJ Trash Talk without the game (src/game/sa_trashtalk_core.h): the host's referee (heat, the pile-on, the fight, who is out,
// who wins), the wire sizes, and the picks every game must make alike. Run: python3 tools/trashtalk_check.py
#include "game/sa_trashtalk_core.h"

#include <cstdio>

using namespace gtasa::trashtalk;

namespace
{
    int g_failed = 0;

    // dup-ok: a headless check's own assert, no shared test header
    void expect(bool ok, const char *what)
    {
        if (!ok)
        {
            std::printf("FAIL: %s\n", what);
            ++g_failed;
        }
    }

    void seat(PlayerView (&pl)[kMaxPlayers], int id, float x, float y, float health = 100.0f)
    {
        pl[id].active = true, pl[id].onFoot = true;
        pl[id].x = x, pl[id].y = y, pl[id].z = 10.0f, pl[id].health = health;
    }
}

int main()
{
    // two CJs: back and forth until the fight
    {
        Referee ref;
        PlayerView pl[kMaxPlayers] = {};
        seat(pl, 0, 0, 0), seat(pl, 1, 3, 0);
        TauntMsg t{};
        int64_t now = 1000;
        expect(!ref.taunt(0, 0, now, pl, t), "no taunting yourself");
        expect(!ref.taunt(0, 5, now, pl, t), "no taunting an empty seat");
        expect(ref.taunt(0, 1, now, pl, t) && t.heat == 1 && t.from == 0 && t.to == 1, "first taunt: heat 1");
        expect(ref.brawls().size() == 1 && ref.brawls()[0].phase == kTalking, "a brawl in talk");
        expect(!ref.taunt(0, 1, now + 500, pl, t), "cooldown");
        expect(ref.taunt(0, 1, now += 1500, pl, t) && t.heat == 1, "the same CJ again: no hotter");
        expect(ref.taunt(1, 0, now += 1500, pl, t) && t.heat == 2, "a comeback: hotter");
        expect(ref.taunt(0, 1, now += 1500, pl, t) && t.heat == 3, "and back");
        expect(t.gesture < kGestureCount && t.line < kTauntLineCount, "line and gesture in range");
        expect(ref.taunt(1, 0, now += 1500, pl, t) && t.heat == 4, "heat 4");
        expect(ref.brawls()[0].phase == kFight, "heat 4: fight");
        expect(ref.brawls()[0].cx == 1.5f, "the ring is between them");
        // 1 takes 40 damage: out, 0 wins
        pl[1].health = 59.0f;
        ref.update(now += 2000, pl);
        expect(ref.brawls()[0].phase == kOver && ref.brawls()[0].winner == 0 && ref.brawls()[0].reason == kKnockedOut, "knocked out: 0 wins");
        ref.update(now += kOverMs + 1, pl);
        expect(ref.brawls().empty(), "gone after the end is shown");
    }
    // the pile-on: a third CJ makes it hotter faster; a fourth jumps into the fight
    {
        Referee ref;
        PlayerView pl[kMaxPlayers] = {};
        seat(pl, 0, 0, 0), seat(pl, 1, 3, 0), seat(pl, 2, 0, 4), seat(pl, 3, 5, 5);
        TauntMsg t{};
        int64_t now = 1000;
        expect(ref.taunt(0, 1, now, pl, t) && t.heat == 1, "pile: 1");
        expect(ref.taunt(2, 1, now += 100, pl, t) && t.heat == 3, "a newcomer: +2");
        expect(ref.taunt(1, 2, now += 1300, pl, t) && t.heat == 4 && ref.brawls()[0].phase == kFight, "fight with three");
        expect(bitCount(ref.brawls()[0].members) == 3, "three fighters");
        expect(ref.taunt(3, 0, now += 100, pl, t) && bitCount(ref.brawls()[0].members) == 4, "a fourth jumps in");
        pl[7].active = true, pl[7].onFoot = true, pl[7].x = 100, pl[7].health = 100;
        expect(!ref.taunt(7, 0, now += 100, pl, t), "too far to jump in");
        expect(!ref.hype(7, now, pl, t), "too far to hype");
        // a CJ at the ringside who does not join: hypes the crowd, up to the top, and it calms down again
        seat(pl, 5, 15, 0);
        expect(!ref.taunt(5, 0, now, pl, t), "outside the ring: no jumping in");
        expect(ref.hype(5, now, pl, t) && t.to == kHypeTarget && t.heat == 1 && ref.brawls()[0].hype == 1, "hype 1");
        expect(!ref.hype(5, now + 100, pl, t), "hype cooldown");
        expect(!ref.hype(0, now + 2000, pl, t), "a fighter cannot hype");
        for (int i = 2; i <= 7; ++i)
            ref.hype(5, now += 1300, pl, t);
        expect(ref.brawls()[0].hype == kMaxHype, "hype tops out");
        expect(bitCount(ref.brawls()[0].members) == 4, "hyping is not joining");
        ref.update(now + kHypeDecayMs, pl);
        expect(ref.brawls()[0].hype == kMaxHype - 1, "the crowd calms down");
        {
            StatusHead h;
            BrawlWire w;
            const std::vector<uint8_t> st = ref.status(true, now);
            std::memcpy(&h, st.data(), sizeof h), std::memcpy(&w, st.data() + sizeof h, sizeof w);
            expect(w.hype == kMaxHype - 1, "hype in the status");
        }
        pl[5].active = false;
        // one gets in a car: out; one leaves the game: out; time runs out between the other two
        pl[2].onFoot = false;
        pl[3].active = false;
        pl[0].health = 90.0f, pl[1].health = 80.0f;
        ref.update(now += 1000, pl);
        expect(ref.brawls()[0].phase == kFight && (ref.brawls()[0].out & 0xC) == 0xC, "car and leaver are out");
        ref.update(now += 61000, pl);
        expect(ref.brawls()[0].phase == kOver && ref.brawls()[0].winner == 0 && ref.brawls()[0].reason == kTimeUp, "time: least hurt wins");
    }
    // talk that goes nowhere fizzles; out of range, in a car, too many brawls
    {
        Referee ref;
        PlayerView pl[kMaxPlayers] = {};
        for (int i = 0; i < kMaxPlayers; ++i)
            seat(pl, i, (float)(i / 2) * 100.0f, (float)(i % 2) * 2.0f);
        TauntMsg t{};
        int64_t now = 1000;
        expect(!ref.taunt(0, 2, now, pl, t), "too far apart");
        pl[1].onFoot = false;
        expect(!ref.taunt(0, 1, now, pl, t), "not someone in a car");
        pl[1].onFoot = true;
        for (int i = 0; i < 6; i += 2)
            expect(ref.taunt(i, i + 1, now, pl, t), "a brawl per pair");
        expect(ref.taunt(6, 7, now, pl, t) && (int)ref.brawls().size() == kMaxBrawls, "four brawls fill all 8 seats");
        ref.update(now + kTalkTimeoutMs + 1, pl);
        expect(ref.brawls()[0].phase == kOver && ref.brawls()[0].reason == kFizzled && ref.brawls()[0].winner == -1, "fizzled");
    }
    // the status message round-trips
    {
        Referee ref;
        ref.params.heatToFight = 3;
        PlayerView pl[kMaxPlayers] = {};
        seat(pl, 4, 10, 10), seat(pl, 7, 12, 10);
        TauntMsg t{};
        ref.taunt(4, 7, 5000, pl, t);
        const std::vector<uint8_t> st = ref.status(true, 6000);
        expect(st.size() == sizeof(StatusHead) + sizeof(BrawlWire), "one brawl in the status");
        StatusHead h;
        BrawlWire w;
        std::memcpy(&h, st.data(), sizeof h);
        std::memcpy(&w, st.data() + sizeof h, sizeof w);
        expect(h.sub == kStatus && h.on == 1 && h.heatToFight == 3 && h.count == 1, "head");
        expect(w.members == (1u << 4 | 1u << 7) && w.phase == kTalking && w.cx == 11.0f, "brawl");
        expect(ref.status(false, 6000).size() == sizeof(StatusHead), "off: no brawls sent");
    }
    // the picks: the same input, the same answer; crowd off means nobody
    {
        expect(roleOf(42, 1, 0x1203, 0, 2) == kIgnore, "crowd off: ignored");
        int counts[4] = {};
        for (uint16_t id = 0; id < 2000; ++id)
        {
            const Role r = roleOf(99, 0, id, 2, 2);
            expect(r == roleOf(99, 0, id, 2, 2), "role is stable");
            ++counts[r];
        }
        expect(counts[kCheer] > counts[kFilm] && counts[kFilm] > 0 && counts[kFlee] > 0, "mostly cheering, some film, some run");
        int fleeMore = 0;
        for (uint16_t id = 0; id < 2000; ++id)
            fleeMore += roleOf(7, 2, id, 2, 4) == kFlee;
        expect(fleeMore < counts[kFlee], "more CJs: fewer run");
        expect(crowdSize(kFight, 4, 4, 2) > crowdSize(kFight, 4, 2, 2) && crowdSize(kFight, 4, 10, 2) == 18, "bigger crowd with more CJs, capped");
        expect(crowdSize(kTalking, 2, 2, 1) < crowdSize(kTalking, 2, 2, 2), "small crowd setting");
        expect(shoutEveryMs(kFight, 4) < shoutEveryMs(kFight, 2), "louder with more CJs");
        expect(crowdSize(kFight, 4, 2, 2, 3) > crowdSize(kFight, 4, 2, 2, 0) && shoutEveryMs(kFight, 2, 3) < shoutEveryMs(kFight, 2, 0), "hype: bigger, louder crowd");
        expect(gestureFor(1, 0) == 0 && gestureFor(4, 1) == 7 && gestureFor(9, 1) == kGestureCount - 1, "gestures by heat");
        float a, d;
        ringSpot(5, 1, 77, a, d);
        expect(a >= 0 && a < 6.3f && d >= 6.0f && d <= 8.5f, "ring spot");
    }
    std::printf("%s\n", g_failed ? "trashtalk: FAILED" : "trashtalk: ok");
    return g_failed ? 1 : 0;
}

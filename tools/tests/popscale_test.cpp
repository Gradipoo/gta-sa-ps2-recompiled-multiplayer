// Headless test of src/game/sa_popscale.h: who is scaled by the population settings, and that no scaled cap stays behind.
// Run: python3 tools/popscale_check.py
#include "game/sa_popscale.h"

#include <cstdio>

using namespace gtasa::population;

static int g_bad = 0;
static void check(bool ok, const char *what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    g_bad += ok ? 0 : 1;
}

int main()
{
    const PedScale out = pedScale(3.0f, 2.0f, true, 0, true), in = pedScale(3.0f, 2.0f, true, 5, true), old = pedScale(3.0f, 2.0f, true, 5, false);
    check(out.amount == 3.0f && out.tries == 3.0f && out.distance == 2.0f, "outside: the settings");
    check(in.amount == 1.0f && in.tries == 1.0f && in.distance == 1.0f, "inside: the game's own");
    check(old.amount == 3.0f && old.tries == 3.0f && old.distance == 2.0f, "inside with SA_PED_INDOOR_PS2=0: the settings");
    const PedScale low = pedScale(0.25f, 1.0f, true, 0, true), lowIn = pedScale(0.25f, 1.0f, true, 1, true);
    check(low.amount == 0.25f && low.tries == 1.0f, "outside at 25%: fewer people, the same pace");
    check(lowIn.amount == 1.0f, "inside at 25%: not fewer either");

    ScaledCount c;
    int32_t cap = 10;
    cap = c.enter(cap, 1.5f);
    check(cap == 15, "during the call: scaled");
    cap = c.leave(cap);
    check(cap == 10, "after the call: the game's");
    for (int i = 0; i < 5; ++i)
        cap = c.enter(cap, 1.5f); // five calls cut short in a row
    check(cap == 15 && c.leftovers == 4, "calls cut short do not add up");
    cap = c.leave(c.enter(cap, 1.0f));
    check(cap == 10, "a leftover is undone at 100% (going inside)");
    cap = c.enter(cap, 3.0f);
    cap = 4; // the next door sets another cap during the call
    check(c.leave(cap) == 4, "a cap the game changed during the call stays");
    check(c.enter(4, 2.0f) == 8 && c.leave(8) == 4, "and is the new base");
    check(c.enter(0, 3.0f) == 0 && c.leave(0) == 0, "0 (left the interior) stays 0");
    check(c.enter(8, 1.0f) == 8, "and forgets the old base");

    check(pedRange(1.25f, 1.0f, 1.0f) == 1.25f && pedRange(1.0f, 1.0f, 1.5f) == 1.0f, "Original draw distance: the spawn distance alone");
    check(pedRange(1.25f, 3.0f, 1.0f) == 3.0f && pedRange(1.25f, 3.0f, 1.5f) == 2.0f, "Very far: as far as people are drawn, at speed too");
    check(pedRange(2.0f, 1.25f, 1.0f) == 2.0f, "never less than the spawn distance");
    check(carRange(1.25f, 1.0f) == 1.25f && carRange(1.0f, 1.25f) == 1.0f && carRange(2.0f, 3.0f) == 2.0f, "cars: the spawn distance alone at Original and Normal, or when it is longer");
    check(carRange(1.25f, 2.0f) > 1.3f && carRange(1.25f, 3.0f) > 1.79f && carRange(1.25f, 3.0f) < 1.81f, "cars: further at Far and Very far");
    check(carCapFactor(0, 20.0f) == 1.0f && carCapFactor(4, 20.0f) == 1.2f && carCapFactor(30, 20.0f) == 1.4f && carCapFactor(3, 0.0f) == 1.0f, "far cars take no place near the player, up to their own cap");
    check(farShare(1.25f, 1.25f) == 0.0f && farShare(1.6f, 1.25f) > 0.3f && farShare(1.6f, 1.25f) < 0.4f && farShare(3.0f, 1.0f) == 0.6f, "far people: none, some, the limit");
    check(countShown(30, 12, false, 1.0f) == 18 && countShown(30, 12, true, 1.0f) == 12, "near calls count the near, far calls the far");
    check(countShown(30, 10, true, 1.25f) == 8 && countShown(3, 5, false, 1.0f) == 0, "against the far cap, and never below 0");
    // four stars allow 6: police made in either street until the game says enough, all of them running to the player
    int police = 0;
    for (int call = 0; call < 200; ++call)
        police += policeShown(police, call & 1) < 6 ? 1 : 0;
    check(police == 6 && policeShown(2, false) == 2 && policeShown(0, true) >= 10, "police: every one counts, wherever he is, and none is made far away");
    FadeStep f{0.0f, 0};
    float ms = 0;
    for (; f.level < 255.0f && ms < 9000.0f; ms += 33.0f)
        f = farFade(f.level, false, 33.0f);
    check(ms > 2400.0f && ms < 2600.0f && farFade(0.0f, false, 33.0f).write == 0 && f.write == 239, "a person far out fades in over 2.5 s");
    check(farFade(100.0f, true, 10.0f).write == 106 && farFade(1.0f, true, 33.0f).write == 0, "and out, to 0, where the game takes him away");
    check(edgeOpacity(12.0f) == 255 && edgeOpacity(5.0f) == 119 && edgeOpacity(-3.0f) == -16, "the last 10 units of the draw distance");
    std::printf("%s\n", g_bad ? "FAILED" : "all passed");
    return g_bad ? 1 : 0;
}

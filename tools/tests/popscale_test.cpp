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
    std::printf("%s\n", g_bad ? "FAILED" : "all passed");
    return g_bad ? 1 : 0;
}

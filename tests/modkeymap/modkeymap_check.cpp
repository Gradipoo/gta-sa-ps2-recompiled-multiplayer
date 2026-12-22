// Plain C++ check of the stored part of the mod key remapping (src/core/mods/mod_keymap_core.*, docs/MODS.md "Changing a mod's keys"): rules, words,
// pad targets, two mods sharing one key with different remaps, reset, a damaged file, the mentions in a readme. Synthetic text only.
#include "core/mods/mod_keymap_core.h"

#include <cstdio>
#include <string>

static int g_fail = 0;
#define CHECK(c)                                                       \
    do                                                                 \
    {                                                                  \
        if (!(c))                                                      \
        {                                                              \
            std::printf("FAIL line %d: %s\n", __LINE__, #c);          \
            ++g_fail;                                                  \
        }                                                              \
    } while (0)

using namespace core::modkeymap;

int main()
{
    // set, find, replace, remove
    std::string t = "# my own comment\nsomething_else = 4\n";
    bool ok = false;
    t = withRule(t, {"CarMenu", "garage.cs", Kind::Key, "F7", "K"}, &ok);
    CHECK(ok);
    t = withRule(t, {"CarMenu", "garage.cs", Kind::Word, "HESOYAM", "F9"});
    t = withRule(t, {"Other Mod", "main.cs", Kind::Key, "F7", "pad:r1+cross"});
    t = withRule(t, {"Lua Mod", "", Kind::Lua, "Keypad .", "L"});
    Doc d = readKeyDoc(t);
    CHECK(d.rules.size() == 4);
    CHECK(d.damaged == 0);
    CHECK(t.find("# my own comment") != std::string::npos && t.find("something_else = 4") != std::string::npos);
    const Rule *a = findRule(d, "CarMenu", "garage.cs", Kind::Key, "F7");
    const Rule *b = findRule(d, "Other Mod", "main.cs", Kind::Key, "F7");
    CHECK(a && a->target == "K");
    CHECK(b && b->target == "pad:r1+cross"); // two mods share F7 with different remaps
    CHECK(!findRule(d, "CarMenu", "other.cs", Kind::Key, "F7")); // another script file of the same mod: no rule
    CHECK(findRule(d, "CarMenu", "garage.cs", Kind::Word, "HESOYAM")->target == "F9");
    CHECK(findRule(d, "Lua Mod", "", Kind::Lua, "Keypad .") && findRule(d, "Lua Mod", "", Kind::Lua, "Keypad .")->target == "L"); // a dot in the ask survives
    t = withRule(t, {"CarMenu", "garage.cs", Kind::Key, "F7", "J"}); // replaced, not duplicated
    d = readKeyDoc(t);
    CHECK(d.rules.size() == 4 && findRule(d, "CarMenu", "garage.cs", Kind::Key, "F7")->target == "J");
    CHECK(countFor(d, "CarMenu") == 2 && countFor(d, "Other Mod") == 1);
    // reset one key, then a whole mod
    t = withoutRule(t, {"CarMenu", "garage.cs", Kind::Key, "F7", ""});
    d = readKeyDoc(t);
    CHECK(d.rules.size() == 3 && !findRule(d, "CarMenu", "garage.cs", Kind::Key, "F7") && findRule(d, "Other Mod", "main.cs", Kind::Key, "F7"));
    t = withoutMod(t, "CarMenu");
    d = readKeyDoc(t);
    CHECK(d.rules.size() == 2 && countFor(d, "CarMenu") == 0);
    CHECK(t.find("something_else = 4") != std::string::npos);
    // a mod called like another's prefix is not swept by the reset
    t = withRule(t, {"Car", "a.cs", Kind::Key, "A", "B"});
    t = withRule(t, {"CarMenu", "a.cs", Kind::Key, "A", "C"});
    t = withoutMod(t, "Car");
    d = readKeyDoc(t);
    CHECK(countFor(d, "Car") == 0 && countFor(d, "CarMenu") == 1);
    // refused targets
    bool ok2 = true;
    const std::string same = withRule(t, {"M", "f.cs", Kind::Key, "A", ""}, &ok2);
    CHECK(!ok2 && same == t);
    withRule(t, {"M", "f.cs", Kind::Key, "A", "bad\ntarget"}, &ok2);
    CHECK(!ok2);
    // notified / seeded
    t = withNotified(withSeeded(t), "Some Mod");
    d = readKeyDoc(t);
    CHECK(d.seeded && wasNotified(d, "Some Mod") && !wasNotified(d, "Other"));
    t = withNotified(t, "Some Mod");
    CHECK(readKeyDoc(t).notified.size() == 1);
    // names with the separators in them
    Rule odd{"A|B=C;D#E.F%G", "scripts/x y.cs", Kind::Key, "Keypad |", "K"};
    t = withRule(t, odd);
    const Doc od = readKeyDoc(t);
    const Rule *o = findRule(od, odd.mod, odd.file, Kind::Key, odd.ask);
    CHECK(o && o->target == "K");
    // a damaged file: junk lines, a half rule, a bad escape, no newline at the end: the good rules still read
    const std::string bad = "modkey.A|f|k|F7.t = K\nmodkey.broken = 1\nmodkey.A|f|q|F7.t = K\nmodkey.A%G|f|k|F7.t = K\nmodkey.A|f|k|F8.t =\n"
                            "\x01\x02 garbage\n= = =\nmodkey.B|g|w|HELLO.t = pad:l1+r1";
    Doc bd = readKeyDoc(bad);
    CHECK(bd.rules.size() == 2);
    CHECK(bd.damaged == 4);
    CHECK(findRule(bd, "A", "f", Kind::Key, "F7") && findRule(bd, "B", "g", Kind::Word, "HELLO"));
    CHECK(readKeyDoc("").rules.empty() && readKeyDoc("\r\n\r\n").rules.empty() && readKeyDoc(std::string(4000, 'x')).rules.empty());
    // CRLF file written by an editor
    CHECK(readKeyDoc("modkey.A|f|k|F7.t = K\r\nmodkey.A|f|k|F8.t = L\r\n").rules.size() == 2);
    // pad targets
    CHECK(isPadTarget("pad:l1") && !isPadTarget("F7"));
    CHECK(padTarget({"cross", "L1", "r1", "nonsense"}) == "pad:cross+l1+r1");
    CHECK(padTarget({"nonsense"}).empty());
    CHECK(padButtons("pad:r1+cross+zzz").size() == 2 && padButtons("pad:r1+cross")[0] == "cross");
    CHECK(targetLabel("pad:cross+l1+r1") == "Cross + L1 + R1" && targetLabel("F7") == "F7");
    CHECK(targetLabel("pad:up+l3") == "Up + L3");
    // what the mod says
    const std::string readme = "Garage menu\n===========\nPress F7 to open the garage menu.\nHold Ctrl and press X to sell.\nthe letter k is not a key here, kerb\nPress K to stop\n";
    CHECK(mentionIn(readme, "F7") == "Press F7 to open the garage menu.");
    CHECK(mentionIn(readme, "f7") == "Press F7 to open the garage menu.");
    CHECK(mentionIn(readme, "X") == "Hold Ctrl and press X to sell.");
    CHECK(mentionIn(readme, "K") == "Press K to stop");
    CHECK(mentionIn(readme, "F8").empty() && mentionIn(readme, "G").empty() && mentionIn("", "F7").empty());
    CHECK(mentionIn("the F70 value", "F7").empty()); // not a whole word
    CHECK(mentionIn("open it with \"Q\" or so", "Q") == "open it with \"Q\" or so");
    // waiting for a key: what is held at the start does not count, Esc cancels, a key is taken as it goes down
    {
        using Step = KeyCapture::Step;
        KeyCapture c;
        CHECK(c.frame({257}, 256, 0, true) == Step::Waiting && !c.armed); // the Enter that opened it
        CHECK(c.frame({}, 256, 0, false) == Step::Waiting && c.armed);
        CHECK(c.frame({84, 85}, 256, 0, true) == Step::Key && c.key == 84);
        CHECK(c.frame({86}, 256, 0, true) == Step::Key && c.key == 86); // the first was refused by the caller: the next one counts
        CHECK(c.frame({256}, 256, 0, true) == Step::Cancelled);
        // pad buttons held together are one combination, taken when the last is let go
        KeyCapture p;
        CHECK(p.frame({}, 256, 1u << 4, false) == Step::Waiting && !p.armed); // Cross still down from the press that opened it
        p.frame({}, 256, 0, false);
        CHECK(p.frame({}, 256, 1u << 8, false) == Step::Waiting);
        CHECK(p.frame({}, 256, 1u << 8 | 1u << 4, false) == Step::Waiting);
        CHECK(p.frame({}, 256, 1u << 4, false) == Step::Waiting);
        CHECK(p.frame({}, 256, 0, false) == Step::Pad && p.target == "pad:cross+l1");
        CHECK(p.frame({}, 256, 0, false) == Step::Waiting);
    }
    std::printf(g_fail ? "modkeymap-check: %d FAILED\n" : "modkeymap-check: all ok\n", g_fail);
    return g_fail ? 1 : 0;
}

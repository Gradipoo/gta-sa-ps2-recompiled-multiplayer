// Co-op look gate (src/game/sa_lookgate.h): when CClothes::RebuildPlayer may run (never with CUTSCENE.NM loaded, other overlays
// only outside the front end) and the held-back looks (latest per player wins, the replaced one cancelled, taken in order).
// Run: python3 tools/lookgate_check.py
#include "game/sa_lookgate.h"

#include <cstdio>
#include <string>
#include <vector>

namespace
{
    int g_fail = 0;
    void expect(const char *what, bool got, bool want)
    {
        std::printf("%-64s got %d want %d %s\n", what, got, want, got == want ? "ok" : "FAIL");
        g_fail += got != want;
    }
    void expectStr(const char *what, const std::string &got, const std::string &want)
    {
        std::printf("%-64s got %-8s want %-8s %s\n", what, got.c_str(), want.c_str(), got == want ? "ok" : "FAIL");
        g_fail += got != want;
    }
}

int main()
{
    using sa_lookgate::rebuildMayRun;
    expect("no overlay loaded", rebuildMayRun("", false), true);
    expect("no overlay loaded, front end up", rebuildMayRun("", true), true);
    expect("clothes.nm (the game's own rebuild left it)", rebuildMayRun("clothes.nm", false), true);
    expect("cutscene.nm: a cutscene is loaded or playing", rebuildMayRun("cutscene.nm", false), false);
    expect("cutscene.nm, front end up", rebuildMayRun("cutscene.nm", true), false);
    expect("mc.nm left loaded after boot, in game", rebuildMayRun("mc.nm", false), true);
    expect("mc.nm with the front end up (saving / loading)", rebuildMayRun("mc.nm", true), false);

    std::string log;
    sa_lookgate::Pending q;
    auto run = [&log](const char *s) { return [&log, s] { log += s; }; };
    auto cancel = [&log](const char *s) { return [&log, s] { log += "x"; log += s; }; };
    expect("empty at first", q.empty(), true);
    q.put(-1, run("A"), cancel("A"));
    q.put(0x100, run("P"), cancel("P"));
    auto replaced = q.put(-1, run("B"), cancel("B")); // self again: B replaces A
    expect("a replaced look hands back its cancel", static_cast<bool>(replaced), true);
    if (replaced)
        replaced();
    expect("one entry per key", q.size() == 2, true);
    for (auto &f : q.take())
        f();
    expectStr("latest per key, in the order the latest was put", log, "xAPB");
    expect("empty after take", q.empty(), true);
    expect("nothing to take twice", q.take().empty(), true);
    expect("a first put replaces nothing", static_cast<bool>(q.put(7, run("C"), nullptr)), false);

    std::printf("%s\n", g_fail ? "FAIL" : "all ok");
    return g_fail ? 1 : 0;
}

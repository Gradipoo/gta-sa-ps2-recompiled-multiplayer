// [sa fork] The Open map mod: who decides whether the map is open (src/game/sa_openmap.h). python3 tools/openmap_check.py
#include "game/sa_openmap.h"

#include <cstdio>

using gtasa::openmap::mapOpen;
static int g_fail = 0;
static void check(bool ok, const char *what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    g_fail += ok ? 0 : 1;
}

int main()
{
    check(!mapOpen({}), "alone, the mod off: the map is as the story has it");
    check(mapOpen({.mod = true}), "alone, the mod on: open");
    check(mapOpen({.ownMission = true, .mod = true}), "and it stays open during a mission");
    check(mapOpen({.rule = true}), "a host with the rule: open");
    check(!mapOpen({.rule = true, .ownMission = true}), "the rule alone stops for a mission of the own story");
    check(mapOpen({.rule = true, .ownMission = true, .mod = true}), "a host with the mod: open in the mission too");
    check(mapOpen({.guest = true, .rule = true}), "a guest follows the host: open");
    check(!mapOpen({.guest = true, .mod = true}), "a guest's own mod does not open what the host keeps closed");
    check(!mapOpen({.guest = true, .rule = true, .ownMission = true, .mod = true}), "nor in a mission of the guest's own story");
    std::printf(g_fail ? "%d failed\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}

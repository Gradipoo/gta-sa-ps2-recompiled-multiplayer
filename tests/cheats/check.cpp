// [sa fork] The original cheats and how a guest's game follows the host's: headless check of src/game/sa_cheats_core.h and of the trainer's list
// (src/game/sa_trainer_lists.cpp) against it. python3 tools/cheats_check.py
#include "game/sa_cheats_core.h"
#include "game/sa_newids.h"
#include "game/sa_trainer_lists.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>

namespace gtasa::newids // the vehicle list asks for the mods' new ones: none here
{
    std::vector<NewModel> models() { return {}; }
}
using namespace gtasa::cheats;
namespace lists = gtasa::trainer::lists;

static int g_fail = 0;
static void check(bool ok, const std::string &what)
{
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++g_fail;
}

// the game: 92 bytes, and what its functions do to the bytes of others (v1.03: 0x59F000, 0x59F320, 0x59EE20, 0x59EE60)
struct Game
{
    bool b[kSlots] = {};
    int runs = 0;
    void flip(int id)
    {
        ++runs;
        b[id] = !b[id];
        if (id == 40)
            b[15] = !b[15], b[16] = b[40];
        if (id == 32 && b[32])
            b[33] = false;
        if (id == 33 && b[33])
            b[32] = false;
        if (id == 44 && b[44] != b[33])
            flip(33);
    }
    State state() const
    {
        State s;
        for (int k = 0; k < kSlots; ++k)
            s.set(k, b[k]);
        return s;
    }
    bool operator==(const Game &o) const { return !std::memcmp(b, o.b, sizeof b); }
};
static bool follow(Mirror &m, const Game &host, Game &guest)
{
    for (int n = 0; n < 200; ++n)
    {
        const int id = m.next(host.state(), [&](int k) { return guest.b[k]; });
        if (id < 0)
            return true;
        guest.flip(id);
    }
    return false; // it never ends
}

int main()
{
    // the list
    std::set<int> known, shown;
    for (const Cheat &c : kCheats)
        known.insert(c.id);
    check(known.size() == std::size(kCheats), "every cheat has a number of its own");
    std::set<std::string> cats, names;
    for (const auto &c : lists::cheatCategories())
        cats.insert(c.name);
    bool placed = true;
    for (const auto &i : lists::cheats())
        shown.insert(i.id), names.insert(i.name), placed = placed && cats.count(i.cat);
    check(shown == known && lists::cheats().size() == known.size(), "the menu has every cheat, once");
    check(names.size() == known.size() && placed, "each has a name of its own and a category");
    std::set<int> reached;
    for (const Cheat &c : kCheats)
        reached.insert(c.run < 0 ? c.id : c.run);
    std::string missing;
    for (int k = 0; k < kSlots; ++k)
        if (!reached.count(k) && !known.count(k))
            missing += std::to_string(k) + " ";
    check(missing == "59 90 ", "of the 92 slots only 59 (does nothing) and 90 (a reward) are left out: " + missing);
    check(!toldOnce(29) && toldOnce(3) && toldOnce(17) && !toldOnce(9) && !toldOnce(61), "suicide, the weather and the switches are not told as used once");

    // over the network
    State s, r;
    s.set(61, true), s.set(91, true), s.set(11, true), s.speed = -2;
    check(readState(packState(s), r) && r == s, "what is on comes through");
    std::vector<uint8_t> bad = packState(s);
    bad[1] = 3;
    check(!readState(bad, r), "a speed the game does not have is refused");
    bad = packState(s), bad.pop_back();
    check(!readState(bad, r) && !readState({}, r) && !readState(packOnce(3), r), "so is a message of another length or kind");
    bad = packState(s), bad[2] |= 1u << 3; // 3: health, armour, money
    check(readState(bad, r) && r == s, "what is not a switch is left out");
    check(readOnce(packOnce(17)) == 17 && readOnce(packOnce(29)) == -1 && readOnce(packOnce(61)) == -1 && readOnce({2, 200}) == -1 && readOnce({2}) == -1, "only what is told once is taken as that");
    int p = 9;
    check(powerOf(4.0f, p) && p == 2 && powerOf(0.25f, p) && p == -2 && powerOf(1.0f, p) && p == 0 && !powerOf(0.3f, p) && !powerOf(8.0f, p), "the speeds of the two cheats");

    // following
    {
        Mirror m;
        Game host, guest;
        host.flip(61), host.flip(30);
        check(follow(m, host, guest) && guest == host && guest.runs == 2 && m.fromHost(61), "what the host has on goes on, each once");
        guest.flip(61);
        check(follow(m, host, guest) && guest == host, "a guest cannot leave it");
        host.flip(61);
        check(follow(m, host, guest) && guest == host && !m.fromHost(61), "and it goes off with the host's");
        guest.flip(62);
        check(follow(m, host, guest) && guest.b[62], "a guest's own stays");
        host.flip(62), follow(m, host, guest), host.flip(62);
        check(follow(m, host, guest) && guest.b[62], "also after the host had it on for a while");
        check(follow(m, Game{}, guest) && !guest.b[30] && guest.b[62] && !m.any(), "after the game only the guest's own is left");
    }
    for (const int id : {40, 44, 32, 33, 15, 16})
    {
        Mirror m;
        Game host, guest;
        host.flip(id);
        const bool on = follow(m, host, guest) && guest == host;
        host.flip(id);
        check(on && follow(m, host, guest) && guest == Game{}, "on and off again: " + std::to_string(id));
    }
    {
        Mirror m;
        Game host, guest;
        host.flip(40), follow(m, host, guest), host.flip(16);
        check(follow(m, host, guest) && guest == host, "one that came with another can go alone");
    }
    std::srand(1);
    bool same = true, ends = true;
    for (int round = 0; round < 3000; ++round)
    {
        Mirror m;
        Game host, guest;
        for (int k = 0; k < 6; ++k)
        {
            static const int pick[] = {14, 15, 16, 32, 33, 40, 44, 61, 75};
            host.flip(pick[std::rand() % 9]);
            if (std::rand() % 2)
                ends = follow(m, host, guest) && ends, same = same && guest == host;
        }
        ends = follow(m, host, guest) && ends, same = same && guest == host;
        ends = follow(m, Game{}, guest) && ends, same = same && guest == Game{};
    }
    check(ends, "it always comes to an end");
    check(same, "in 3000 games with random cheats the guest has what the host has, and nothing afterwards");
    std::printf(g_fail ? "%d failed\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}

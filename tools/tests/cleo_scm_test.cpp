// Headless check of src/game/sa_cleo_scm_core.h (tools/cleo_scm_check.py): script memory, typed keys, the entry-loop test.
#include "game/sa_cleo_scm_core.h"

#include <cstdio>

using namespace gtasa::cleoscm;

static int g_checks = 0, g_failed = 0;
#define CHECK(x) (++g_checks, (x) ? void() : (++g_failed, void(std::printf("FAIL line %d: %s\n", __LINE__, #x))))

int main()
{
    // memory: guest regions, the host heap, GXT key tokens
    Memory m;
    uint8_t guest[64] = {};
    const std::vector<Region> regions{{0x1000u, sizeof guest, guest}};
    CHECK(m.at(regions, 0x1000u, 4) == guest);
    CHECK(m.at(regions, 0x103Cu, 4) == guest + 60);
    CHECK(!m.at(regions, 0x103Du, 4));
    CHECK(!m.at(regions, 0x0FFFu, 1));
    CHECK(!m.at(regions, 0xFFFFFFFFu, 4));
    const uint32_t a = m.alloc(300), b = m.alloc(10000);
    CHECK(a == kHeapBase && b > a + 299);
    CHECK(m.at(regions, b, 10000) && !m.at(regions, b + 1, 10000));
    CHECK(m.alloc(0) == 0 && m.alloc(kHeapLimit) == 0);
    std::string s;
    CHECK(m.write(regions, a, "hello") && m.read(regions, a, s) && s == "hello");
    CHECK(!m.write(regions, 0x1000u + 60, "too long"));
    const uint32_t t = m.token("DYOMTXT");
    CHECK(t == m.token("DYOMTXT") && m.keyOf(t) && *m.keyOf(t) == "DYOMTXT");
    CHECK(!m.keyOf(t + 1) && !m.keyOf(a) && !m.at(regions, t, 1));

    // characters to keys
    Key k;
    CHECK(scmKeyFor('a', k) && k.vk == 'A' && !k.shift);
    CHECK(scmKeyFor('A', k) && k.vk == 'A' && k.shift);
    CHECK(scmKeyFor('!', k) && k.vk == '1' && k.shift);
    CHECK(scmKeyFor('.', k) && k.vk == 190);
    CHECK(!scmKeyFor('-', k) && !scmKeyFor('\t', k));
    const auto q = typedKeys(2, "Ab-");
    CHECK(q.size() == 5 && q[0].vk == kVkBack && q[2].vk == 'A' && q[2].shift && !q[3].shift && q[4].vk == kVkEnter);

    // each key: down once, up at the next test; Shift only while a capital is down
    VirtualKeys v;
    v.set(typedKeys(0, "Ab"), 100);
    CHECK(!v.test('B', 100));
    CHECK(!v.test(kVkShift, 100)); // not reported down yet
    CHECK(v.test('A', 101));
    CHECK(v.test(kVkShift, 101));
    CHECK(!v.test('A', 102));
    CHECK(v.test('B', 103) && !v.test(kVkShift, 103) && !v.test('B', 104));
    CHECK(v.test(kVkEnter, 105) && !v.test(kVkEnter, 106) && !v.busy());
    // a key the script never tests is dropped
    v.set(typedKeys(0, "a1"), 200);
    CHECK(!v.test('1', 210));
    CHECK(v.test('1', 200 + VirtualKeys::kStale + 1));

    // an entry loop polls Backspace, the digits (and letters) and Enter in one frame; a menu does not
    EntryWatch w;
    CHECK(w.saw(kVkEnter, 1) == EntryWatch::None);
    for (int c = '0'; c <= '9'; ++c)
        w.saw(static_cast<uint32_t>(c), 2);
    w.saw(kVkBack, 2);
    CHECK(w.saw(kVkEnter, 2) == EntryWatch::Number);
    for (int c = 'A'; c <= 'Z'; ++c)
        w.saw(static_cast<uint32_t>(c), 3);
    w.saw(kVkBack, 3);
    CHECK(w.saw(kVkEnter, 3) == EntryWatch::Text);
    w.saw(kVkBack, 4);
    CHECK(w.saw(kVkEnter, 5) == EntryWatch::None);

    std::printf("cleo-scm-check: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}

// The mark qword of ps2_chain_mark.h: an imm wider than VIF MARK's 16 bits (the host mod drawer's slot index and
// registry parity) comes back whole, the length word and the VIFcodes stay what the walker and the interpreter expect.
#include "runtime/ps2_chain_mark.h"
#include "runtime/ps2_chain_observer.h"

#include <cstdio>

namespace
{
    int g_fail = 0;
    void check(bool ok, const char *what, uint32_t v)
    {
        if (!ok && g_fail++ < 20)
            std::printf("FAIL %s (%08x)\n", what, v);
    }

    // what the interpreter hands the mark handler for this qword
    uint32_t markRoundTrip(const uint32_t (&q)[4], uint32_t avail = 12u)
    {
        return ps2chain::markImm(q[0] & 0xFFFFu, reinterpret_cast<const uint8_t *>(q + 1), avail);
    }
}

int main()
{
    const uint32_t top = (1u << ps2chain::kMarkImmBits) - 1u;
    const uint32_t imms[] = {0u, 1u, 0x7FFEu, 0x7FFFu, 0x8000u, 0xFFFFu, 0x10000u, 112345u, 0x00FFFFFFu, 0x01000000u, 0x01FFFFFFu, top};
    for (const uint32_t imm : imms)
    {
        uint32_t q[4];
        ps2chain::markQword(imm, ps2chain::kSkippedLength, q);
        check(markRoundTrip(q) == imm, "round trip", imm);
        check((q[0] >> 24) == 0x07u, "word 0 is MARK without interrupt", q[0]);
        check(q[1] == ps2chain::kSkippedLength, "length word", q[1]);
        check((q[2] >> 16) == 0u && q[3] == 0u, "words 2 and 3 are NOPs", q[2]);
    }
    // every 24-bit slot of both registries, as the drawer packs them
    for (uint32_t i = 0; i < (1u << 25); i += 4093u)
    {
        uint32_t q[4];
        ps2chain::markQword(i, 0u, q);
        check(markRoundTrip(q) == i, "round trip (sweep)", i);
    }
    // a MARK of the game's own: whatever follows it, only a NOP-shaped third word adds bits
    uint32_t guest[4] = {0x07001234u, 0u, 0x6C018000u, 0u};
    check(markRoundTrip(guest) == 0x1234u, "guest mark before an UNPACK", markRoundTrip(guest));
    ps2chain::markQword(0x00ABCDEFu, 0u, guest);
    check(markRoundTrip(guest, 4u) == 0xCDEFu, "stream ends before the third word", markRoundTrip(guest, 4u));
    check(ps2chain::markImm(0x1234u, nullptr, 0u) == 0x1234u, "no stream", 0u);
    if (g_fail)
        return 1;
    std::printf("moddraw_mark_check: ok\n");
    return 0;
}

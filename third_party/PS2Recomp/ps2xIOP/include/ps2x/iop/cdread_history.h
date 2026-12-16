// [sa] GSC-9: the last 16 reads the game asked CDSTREAM for (EE client fn 1 read(channel, dest, lsn, size)), kept so a refused
// IOP sceCdRead can show what the game requested just before (the "read request failed" boot freeze, 12/15).
#pragma once

#include <cstdint>
#include <string>

namespace ps2x::iop::cdread
{
    void noteStreamRead(uint32_t channel, uint32_t dest, uint32_t lsn, int32_t size);
    std::string streamReadHistory();
}

// Runs converted functions on made-up registers and memory and prints one number for everything they did (tools/guest_fast_check.py
// compiles this twice, with and without runtime/ps2_guest_fast.h). Included after the runtime's headers, before the functions. What
// the converted code calls in the runtime is replaced by stand-ins that note their arguments and change the registers as a call may.
#pragma once
#include <atomic>
#include <bit>
#include <cstdio>
#include <vector>

namespace rig
{
    inline uint64_t seen = 1469598103934665603ull; // everything noted so far
    inline void addSeen(uint64_t v)
    {
        seen = (seen ^ v) * 1099511628211ull;
        seen ^= seen >> 29;
    }
    inline void addQuad(const void *p)
    {
        uint64_t half[2];
        std::memcpy(half, p, sizeof(half));
        addSeen(half[0]);
        addSeen(half[1]);
    }

    inline uint64_t state = 88172645463325252ull;
    inline uint64_t next()
    {
        state ^= state << 13;
        state ^= state >> 7;
        return state ^= state << 17;
    }

    constexpr uint32_t kLow = 0x00FFF000u, kHigh = 0x01010000u; // the guest memory the registers point into
    inline uint64_t guestPointer() { return (0x01000000u + next() % 0xE000u) & ~15u; }

    struct Stop // enough calls: leave the function
    {
    };
    inline int callsLeft = 0, checkpointsLeft = 0;

    inline EeFastClock clock;
    inline std::atomic<bool> pending{false};
    inline std::atomic<uint64_t> deadline{0u};
    inline uint8_t scratchpad[65536];

    template <auto Member>
    struct Private
    {
        friend inline EeFastClock *&clockOfRuntime(PS2Runtime &r) { return r.*Member; }
    };
    inline EeFastClock *&clockOfRuntime(PS2Runtime &r);
    template struct Private<&PS2Runtime::m_eeClock>;

    inline void addRegisters(const R5900Context *c)
    {
        for (int i = 1; i < 32; ++i)
            addQuad(&c->r[i]);
    }

    inline void run(const char *name, PS2Runtime::RecompiledFunction function, uint32_t address, uint8_t *ram, PS2Runtime *runtime)
    {
        static R5900Context c;
        for (int n = 0; n < 24; ++n)
        {
            std::memset(static_cast<void *>(&c), 0, sizeof(c));
            const bool wild = next() % 3u == 0u;
            for (int i = 1; i < 32; ++i)
            {
                const uint64_t value = wild ? next() : next() % 3u ? guestPointer() : next() % 40u - 5u;
                const uint64_t quad[2] = {value, next()};
                std::memcpy(&c.r[i], quad, sizeof(quad));
            }
            const uint64_t stack = 0x01008000u + (next() % 64u) * 16u;
            std::memcpy(&c.r[29], &stack, sizeof(stack));
            for (float &f : c.f)
                f = next() & 7u ? static_cast<float>(static_cast<int>(next() % 2000u) - 1000) / 7.0f : std::bit_cast<float>(static_cast<uint32_t>(next()));
            for (auto &v : c.vu0_vf)
            {
                const float lanes[4] = {static_cast<float>(next() % 5u), 2.0f, static_cast<float>(next() % 9u), 1.0f};
                std::memcpy(&v, lanes, sizeof(lanes));
            }
            c.hi = next();
            c.lo = next();
            c.pc = address;
            callsLeft = 40;
            checkpointsLeft = 0;
            clock.cycle = clock.fedCycle = 0u;
            clock.sliceEnd = 400u;
            try
            {
                function(ram, &c, runtime);
            }
            catch (const Stop &)
            {
                addSeen(7u);
            }
            addSeen(c.pc);
            addRegisters(&c);
            for (const float f : c.f)
                addSeen(std::bit_cast<uint32_t>(f));
            for (const auto &v : c.vu0_vf)
                addQuad(&v);
            addSeen(c.hi);
            addSeen(c.lo);
            if (n % 6 == 5)
                for (uint32_t a = kLow; a < kHigh; a += 16u)
                    addQuad(ram + a);
        }
        std::printf("%s %016llx\n", name, static_cast<unsigned long long>(seen));
    }

    struct Function
    {
        const char *name;
        PS2Runtime::RecompiledFunction function;
        uint32_t address;
    };

    inline int runAll(const std::vector<Function> &functions, PS2Runtime::RecompiledFunction *table, uint32_t base)
    {
        std::vector<uint8_t> memory(PS2_RAM_SIZE + 65536u); // the largest guest address, and room for a 16-byte access after it
        for (uint32_t a = kLow; a < kHigh; a += 8u)
        {
            const uint64_t v = next() & 1u ? guestPointer() : next() % 9u;
            std::memcpy(memory.data() + a, &v, sizeof(v));
        }
        alignas(64) static uint8_t raw[sizeof(PS2Runtime)]; // never constructed: the converted code reads two members of it
        auto *const runtime = reinterpret_cast<PS2Runtime *>(raw);
        clock.pending = &pending;
        clock.deadline = &deadline;
        clockOfRuntime(*runtime) = &clock;
        g_ps2ScratchpadHost = scratchpad;
        for (const Function &f : functions)
            table[(f.address - base) >> 2] = f.function;
        for (const Function &f : functions)
            run(f.name, f.function, f.address, memory.data(), runtime);
        return 0;
    }
}

bool g_checkpointUnwind = false;
void ps2ReadWatchHit(uint32_t, uint32_t, const R5900Context *) {} // dup-ok: stand-in of the test
void ps2WriteWatchHit(uint32_t, uint32_t, uint64_t, const char *, const R5900Context *) {} // dup-ok: stand-in of the test
void ps2ReportUnlistedResume(const R5900Context *c, uint32_t) { rig::addSeen(c->pc); }

bool PS2Runtime::dispatchGuestBranchSlow(uint8_t *, R5900Context *c, uint32_t target, uint32_t source, uint32_t after, GuestBranchKind kind, const char *name)
{
    for (const uint64_t v : {static_cast<uint64_t>(target), static_cast<uint64_t>(source), static_cast<uint64_t>(after), static_cast<uint64_t>(kind),
                             static_cast<uint64_t>(name[0])})
        rig::addSeen(v);
    rig::addRegisters(c);
    if (--rig::callsLeft < 0)
        throw rig::Stop{};
    if (kind != GuestBranchKind::DirectCall && kind != GuestBranchKind::IndirectCall)
    {
        c->pc = target;
        return false;
    }
    for (const int r : {2, 3, 4, 5, 6, 7, 8, 9, 10, 11})
    {
        const uint64_t v = rig::next() & 1u ? rig::guestPointer() : rig::next() % 7u;
        std::memcpy(&c->r[r], &v, sizeof(v));
    }
    c->pc = after;
    return true;
}

bool PS2Runtime::eeCheckpointDueSlow(uint32_t) noexcept { return --rig::checkpointsLeft < 0; } // a loop's end: leave it
void PS2Runtime::drainCompletedDmacHandlers(uint8_t *) { rig::addSeen(5u); }
void PS2Runtime::SignalException(R5900Context *, PS2Exception e) { rig::addSeen(static_cast<uint64_t>(e)); }
void PS2Runtime::handleSyscall(uint8_t *, R5900Context *) { rig::addSeen(11u); }
void PS2Runtime::handleSyscall(uint8_t *, R5900Context *, uint32_t id) { rig::addSeen(id); }
void PS2Runtime::handleBreak(uint8_t *, R5900Context *) { rig::addSeen(12u); }
void PS2Runtime::clearLLBit(R5900Context *) { rig::addSeen(13u); }
void PS2Runtime::vu0StartMicroProgram(uint8_t *, R5900Context *, uint32_t address) { rig::addSeen(address); }
void PS2Runtime::executeVU0Microprogram(uint8_t *, R5900Context *c, uint32_t address)
{
    rig::addSeen(address);
    for (const auto &v : c->vu0_vf)
        rig::addQuad(&v);
}

#define RIG_ACCESS(type, bits)                                                                  \
    type PS2Runtime::loadSlow##bits(uint8_t *, R5900Context *c, uint32_t address)               \
    {                                                                                           \
        rig::addSeen(address);                                                                     \
        rig::addSeen(c->pc);                                                                       \
        const uint64_t quad[2] = {rig::next(), rig::next()};                                    \
        type value;                                                                             \
        std::memcpy(&value, quad, sizeof(value));                                               \
        return value;                                                                           \
    }                                                                                           \
    void PS2Runtime::storeSlow##bits(uint8_t *, R5900Context *c, uint32_t address, type value)  \
    {                                                                                           \
        uint64_t quad[2] = {};                                                                  \
        std::memcpy(quad, &value, sizeof(value));                                               \
        rig::addSeen(address);                                                                     \
        rig::addSeen(c->pc);                                                                       \
        rig::addQuad(quad);                                                                    \
    }
RIG_ACCESS(uint8_t, 8)
RIG_ACCESS(uint16_t, 16)
RIG_ACCESS(uint32_t, 32)
RIG_ACCESS(uint64_t, 64)
RIG_ACCESS(__m128i, 128)
#undef RIG_ACCESS

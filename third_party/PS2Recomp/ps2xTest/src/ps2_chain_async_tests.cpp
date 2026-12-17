// [sa] The asynchronous VIF1 chain walk completes the channel when the walk is done and not before (ps2_memory.cpp), and
// the write watch's ranges (ps2_write_watch_ranges.h) give a page a new generation whenever its bytes may have changed.
#include "MiniTest.h"
#include "runtime/ps2_chain_async.h"
#include "runtime/ps2_memory.h"
#include "runtime/ps2_render_worker.h"
#include "runtime/ps2_write_watch_ranges.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

namespace
{
    constexpr uint32_t kVif1 = 0x10009000u, kDStat = 0x1000E010u, kChain = 0x00030000u;

    void writeTag(PS2Memory &mem, uint32_t at, uint32_t id, uint32_t qwc, uint32_t addr)
    {
        mem.write32(at, (id << 28) | qwc);
        mem.write32(at + 4u, addr);
        mem.write32(at + 8u, 0u); // VIF NOPs
        mem.write32(at + 12u, 0u);
    }

    void kick(PS2Memory &mem, bool deferrable)
    {
        mem.writeIORegister(kVif1 + 0x30u, kChain);
        ps2chain::setKickDeferrable(deferrable);
        mem.writeIORegister(kVif1, 0x145u);
        ps2chain::setKickDeferrable(false);
    }
}

void register_ps2_chain_async_tests()
{
    MiniTest::Case("PS2ChainAsync", [](TestCase &tc)
    {
        tc.Run("write watch ranges: no changed page keeps its generation", [](TestCase &t)
        {
            constexpr uint32_t kPages = 3000u; // not a whole number of blocks
            std::vector<uint8_t> dirty(kPages, 0);
            std::vector<uint32_t> bytes(kPages, 0), gens(kPages, 1u); // a page's "bytes": a counter
            struct Kept
            {
                uint32_t page = 0, gen = 0, value = 0;
            };
            std::vector<Kept> kept;
            ps2writewatch::Ranges ranges;
            ranges.configure(kPages);
            uint64_t scanned = 0;
            auto scan = [&](uint32_t first, uint32_t pages) {
                scanned += pages;
                for (uint32_t p = first; p < first + pages; ++p)
                    if (dirty[p])
                    {
                        dirty[p] = 0;
                        ++gens[p];
                    }
            };
            std::mt19937 rng(7u);
            uint32_t wrong = 0, reused = 0;
            for (uint32_t kickNo = 0; kickNo < 4000u; ++kickNo)
            {
                for (int i = 0; i < 20; ++i)
                {
                    const uint32_t p = rng() % kPages;
                    ++bytes[p];
                    dirty[p] = 1;
                }
                ranges.beginKick();
                // long quiet spells for the upper blocks, so that blocks go idle and come back
                const uint32_t span = (kickNo / 600u) % 2u ? 700u : kPages;
                for (int i = 0; i < 12; ++i)
                {
                    const uint32_t p = rng() % span;
                    ranges.touch(p, 1u, gens, scan);
                    bool found = false;
                    for (Kept &k : kept)
                        if (k.page == p)
                        {
                            found = true;
                            if (k.gen == gens[p])
                            {
                                ++reused;
                                wrong += k.value != bytes[p];
                            }
                            k = {p, gens[p], bytes[p]};
                        }
                    if (!found)
                        kept.push_back({p, gens[p], bytes[p]});
                }
            }
            t.Equals(wrong, 0u, "a page with an unchanged generation holds the bytes it held then");
            t.IsTrue(reused > 1000u, "unchanged pages are recognised");
            t.IsTrue(scanned < uint64_t(kPages) * 4000u, "less than everything is scanned");
        });

        tc.Run("asynchronous walk: the channel is busy until the walk is done", [](TestCase &t)
        {
            // read once, at the first kick: both walks made and compared, the asynchronous one 5 ms late
#if defined(_WIN32)
            _putenv_s("PS2X_CHAIN_ASYNC", "verify");
            _putenv_s("PS2X_CHAIN_ASYNC_DELAY_US", "5000");
#else
            setenv("PS2X_CHAIN_ASYNC", "verify", 1);
            setenv("PS2X_CHAIN_ASYNC_DELAY_US", "5000", 1);
#endif
            ps2_render_worker::configure(true);
            PS2Memory mem;
            t.IsTrue(mem.initialize(), "PS2Memory initialize should succeed");
            writeTag(mem, kChain, 3u, 2u, 0x00040000u); // REF
            writeTag(mem, kChain + 16u, 7u, 0u, 0u);    // END
            static std::vector<uint64_t> events;        // (the hook runs before the walk counts as done: read after it)
            events.clear();
            ps2chain::setAsyncDoneHook([](void *, uint64_t serial) { events.push_back(serial); }, nullptr);

            kick(mem, true);
            t.IsTrue(ps2chain::asyncWalkPending(), "the walk is in flight");
            t.IsFalse(mem.hasCompletedDmacCauses(), "no completion at the kick");
            ps2chain::waitAsyncWalk();
            t.IsFalse(mem.hasCompletedDmacCauses(), "nor when the walk is done, before its event");
            t.Equals(events.size(), size_t(1), "one event");
            ps2chain::completeAsyncWalk(events.empty() ? 0u : events[0] + 1u);
            t.IsTrue(ps2chain::asyncWalkPending(), "another walk's event does not complete it");
            ps2chain::completeAsyncWalk(events.empty() ? 0u : events[0]);
            t.IsFalse(ps2chain::asyncWalkPending(), "its event does");
            t.Equals(mem.consumeCompletedDmacCauses().size(), size_t(1), "one DMAC cause");
            t.Equals(mem.readIORegister(kVif1 + 0x30u), kChain + 16u, "TADR at the END tag, as a walk at the kick leaves it");

            kick(mem, true);
            t.Equals(mem.readIORegister(kVif1) & 0x100u, 0u, "a CHCR read waits for the walk: STR clear");
            t.IsFalse(ps2chain::asyncWalkPending(), "and the channel has completed");
            t.Equals(mem.consumeCompletedDmacCauses().size(), size_t(1), "with its cause");

            mem.writeIORegister(kDStat, 2u); // the bit of channel 1 cleared
            kick(mem, true);
            t.Equals(mem.readIORegister(kDStat) & 2u, 0u, "D_STAT has no bit for a busy channel");
            t.IsTrue(ps2chain::asyncWalkPending(), "and reading it does not wait");
            ps2chain::finishAsyncWalk();
            t.Equals(mem.readIORegister(kDStat) & 2u, 2u, "it has it once the DMA is done");
            mem.consumeCompletedDmacCauses();

            kick(mem, true);
            kick(mem, true); // the second waits for the first
            t.Equals(mem.consumeCompletedDmacCauses().size(), size_t(1), "the first completed before the second began");
            ps2chain::finishAsyncWalk();
            t.Equals(mem.consumeCompletedDmacCauses().size(), size_t(1), "then the second");

            kick(mem, false);
            t.IsFalse(ps2chain::asyncWalkPending(), "a kick from anywhere else is walked at once");
            t.Equals(mem.consumeCompletedDmacCauses().size(), size_t(1), "and completes at once");

            // the check itself: equal walks count as equal, data overwritten before the DMA is done is found
            ps2_render_worker::fence(ps2_render_worker::FenceReason::Other);
            const ps2chain::VerifyCounts clean = ps2chain::asyncVerifyCounts();
            t.Equals(clean.compared, uint64_t(5), "every asynchronous walk was compared");
            t.Equals(clean.differed, uint64_t(0), "and nothing changed under them");
            kick(mem, true);
            mem.write32(0x00040010u, 0x12345678u); // the payload, while the channel is busy
            ps2chain::finishAsyncWalk();
            mem.consumeCompletedDmacCauses();
            ps2_render_worker::fence(ps2_render_worker::FenceReason::Other);
            t.Equals(ps2chain::asyncVerifyCounts().differed, uint64_t(1), "a write into a busy chain is found");

            // a texture: the asynchronous walk takes it from the image store, compared as the bytes it stands for
            const auto kickTexture = [&] {
                writeTag(mem, kChain, 3u, 32u, 0x00050000u);
                mem.write32(kChain + 12u, 0x50000020u); // DIRECT of the payload's 32 qwords
                kick(mem, true);
            };
            const ps2chain::VerifyCounts before = ps2chain::asyncVerifyCounts();
            for (uint32_t i = 0; i < 3u; ++i) // made, reused, written in between
            {
                if (i == 2u)
                    mem.write32(0x00050100u, 77u);
                kickTexture();
                ps2chain::finishAsyncWalk();
                mem.consumeCompletedDmacCauses();
            }
            ps2_render_worker::fence(ps2_render_worker::FenceReason::Other);
            t.Equals(ps2chain::asyncVerifyCounts().compared - before.compared, uint64_t(3), "three texture chains compared");
            t.Equals(ps2chain::asyncVerifyCounts().differed - before.differed, uint64_t(0), "a stored texture is what RAM holds");
            kickTexture();
            mem.write32(0x00050100u, 78u);
            ps2chain::finishAsyncWalk();
            mem.consumeCompletedDmacCauses();
            ps2_render_worker::fence(ps2_render_worker::FenceReason::Other);
            t.Equals(ps2chain::asyncVerifyCounts().differed - before.differed, uint64_t(1), "a texture written under the walk is found");

            // an observer's marks (PC models): made from the chain's record they are the same however late the walk is; made from
            // the game's state at the time of the walk they are not
            static std::atomic<uint32_t> state{1u};
            static std::atomic<bool> observing{false}, live{false};
            ps2chain::setKickRecordSource([](uint32_t) -> ps2chain::KickRecord { return std::make_shared<const uint32_t>(state.load()); });
            ps2chain::setObserverActive([] { return observing.load(); });
            ps2chain::setAsyncWithObserver(true);
            ps2chain::addTagObserver([](uint32_t, uint32_t id, uint32_t, uint32_t, uint32_t, uint64_t, uint32_t, bool) -> uint32_t {
                if (!observing || id != 3u)
                    return 0u;
                const uint32_t value = live ? state.load() : *static_cast<const uint32_t *>(ps2chain::kickRecord().get());
                return ps2chain::kReplaceWithMark | ps2chain::kSkipWithMark | value;
            });
            observing = true;
            writeTag(mem, kChain, 3u, 2u, 0x00040000u);
            const auto kickObserved = [&] {
                const uint64_t differed = ps2chain::asyncVerifyCounts().differed;
                for (int i = 0; i < 3; ++i) // (the first chain parsed again makes no marks)
                {
                    kick(mem, true);
                    t.IsTrue(ps2chain::asyncWalkPending(), "an observed chain is walked beside the game");
                    ++state;
                    ps2chain::finishAsyncWalk();
                    mem.consumeCompletedDmacCauses();
                }
                ps2_render_worker::fence(ps2_render_worker::FenceReason::Other);
                return ps2chain::asyncVerifyCounts().differed - differed;
            };
            t.Equals(kickObserved(), uint64_t(0), "marks from the record do not change with the game");
            live = true;
            t.Equals(kickObserved(), uint64_t(3), "marks from the live state do, and the compare finds it");
            observing = live = false;
            ps2chain::setKickRecordSource(nullptr);

            ps2chain::setWalkNowPredicate([] { return true; });
            kick(mem, true);
            t.IsFalse(ps2chain::asyncWalkPending(), "nor deferred while the game waits for it");
            ps2chain::setWalkNowPredicate(nullptr);
            ps2chain::stopAsyncWalks();
            ps2_render_worker::fence(ps2_render_worker::FenceReason::Other);
            ps2_render_worker::configure(false);
        });
    });
}

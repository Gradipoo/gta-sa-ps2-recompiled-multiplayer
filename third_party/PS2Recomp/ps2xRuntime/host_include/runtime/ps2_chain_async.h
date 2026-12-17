// [sa] The asynchronous VIF1 chain walk: what the runtime and the game tell each other (ps2_memory.cpp). Not in include/: the
// recompiled code does not use it, and the interface id of released packs covers that folder.
#pragma once

#include "runtime/ps2_chain_observer.h"

#include <cstdint>
#include <memory>

namespace ps2chain
{
    // [sa] PS2X_CHAIN_ASYNC (ps2_memory.cpp "asynchronous chain walk"): the walk of a VIF1 chain on its own thread, as the
    // PS2's DMA runs beside the EE. The channel is busy (CHCR.STR, no D_STAT bit, no DMAC interrupt) until the walk has read
    // the last byte; then it completes. A game that is right on the hardware - whose DMA takes many times longer - is right
    // here. Only kicks stored by a guest instruction named with addAsyncKickPc, and only where the game takes the completion
    // as an interrupt; every other kick waits for the walk in flight and is walked at once.
    // (waitAsyncWalk, ps2_chain_observer.h: until the walk in flight has read it all; it completes later.)
    void addAsyncKickPc(uint32_t guestPc);
    bool asyncKickPc(uint32_t guestPc);
    void setKickDeferrable(bool on); // the runtime, around such a store
    // the walk's end, called on the walk's thread (posts an EeEventType::Dmac event with the serial); game thread: the event
    void setAsyncDoneHook(void (*hook)(void *user, uint64_t serial), void *user);
    void completeAsyncWalk(uint64_t serial); // the registers and the DMAC cause of that walk, if it has not completed yet
    // game thread: a walk has not completed yet / wait for it and complete it (PS2Runtime::drainCompletedDmacHandlers next)
    bool asyncWalkPending();
    void finishAsyncWalk();
    // a kick now is walked at once (the game waits for it anyway, or is about to sleep)
    void setWalkNowPredicate(bool (*walkNow)());
    void stopAsyncWalks(); // shutdown: no walk running afterwards, none completes

    // PS2X_CHAIN_ASYNC=verify: asynchronous walks compared with the walk at the kick so far, and how many differed
    struct VerifyCounts
    {
        uint64_t compared = 0, differed = 0;
    };
    VerifyCounts asyncVerifyCounts();

    // [sa] Whether the tag observers have anything to mark just now (game thread, asked at every kick; null: always). When
    // not, the chain is walked without them: no call per tag, no parse of the VIF commands for their boundaries.
    void setObserverActive(bool (*active)());
    // [sa] What the observers have to know of the game for a chain (frame number, vehicles, who owns a packet ...): made on the
    // game thread, never changed afterwards. The source is asked at every VIF1 chain kick, with the address of the chain's first
    // tag, before setObserverActive's question. kickRecord: of the chain being walked, on the thread that walks it - observers
    // read the game's state there and nowhere else, so it does not matter how late the walk runs.
    using KickRecord = std::shared_ptr<const void>;
    void setKickRecordSource(KickRecord (*source)(uint32_t firstTag));
    const KickRecord &kickRecord();
    // [sa] PS2X_CHAIN_ASYNC=verify: the walk made at the kick, for the compare
    bool referenceWalk();
}

// Game thread: what ps2WaitHostTick (ps2_present.h) would do now - 1 return at once, 0 wait for a tick, -1 no host pacing (false)
int ps2HostTickState();

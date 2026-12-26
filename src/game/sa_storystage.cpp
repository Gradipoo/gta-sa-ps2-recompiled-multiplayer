// [sa fork] See sa_storystage.h.
#include "game/sa_storystage.h"
#include "core/guest/hook.h"
#include "game/sa_camview.h"
#include "game/sa_coopstory_core.h"
#include "game/sa_net_world.h"
#include "util/clock.h"
#include "util/strfmt.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <utility>
#include <vector>

namespace gtasa::coopstory::stage
{
    using namespace net::world;
    namespace
    {
        namespace c = a::cutscene;
        constexpr uint16_t kSelectArea = 0x04BB, kCharArea = 0x0860, kNeedGround = 0x04E4, kLoadScene = 0x03CB, kPutChar = 0x00A1, kFreeze = 0x04D7, kGroundAt = 0x02CE,
                           kClearLine = 0x06BD, kFade = 0x016A, kControl = 0x01B4;
        constexpr float kNearStage = 12.0f, kFell = 25.0f; // metres
        constexpr double kFloorMs = 8000.0, kLookMs = 150.0, kOutMs = 1500.0;

        std::atomic<bool> g_on{false}; // begin() .. end()
        // Waits: for the start; Floor: held in the air beside the scene's people until the floor is there; Free: on their own feet; Refused: no floor
        enum class Way { Waits, Floor, Free, Refused } g_way = Way::Waits;
        bool g_held = false;     // frozen by us
        bool g_elsewhere = false; // the scene's room is not the one this player was in
        uint8_t g_area = 0;
        int g_seat = 0;
        float g_back[3] = {}, g_goal[3] = {}, g_floor = 0;
        double g_since = 0, g_nextLook = 0, g_outSince = 0, g_endedAt = -1e9;
        uint8_t g_backArea = 0;
        int g_floors = 0;     // looks in a row that found it
        uint32_t g_turn = 0;  // an answer to an earlier question is dropped
        uint32_t g_placed = 0, g_refused = 0, g_skips = 0;

        PS2Runtime::RecompiledFunction g_skipPressed = nullptr;
        // Is the button that skips a cutscene pressed? Not for a friend who walks in it: Cross is their sprint, and skipping is a vote.
        PS2_GUEST_CC void skipHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            g_skipPressed(rdram, ctx, runtime);
            if (g_on.load(std::memory_order_relaxed) && !g_checkpointUnwind && getRegU32(ctx, 2))
            {
                ++g_skips;
                SET_GPR_U32(ctx, 2, 0);
            }
        }

        uint32_t cj() { return rd32(a::kPlayersPed); }
        int32_t cjHandle() { return scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, cj()); }
        bool cjThere() { return sa_guest::inRam(cj(), n::kPedPoolStride) && sa_guest::inRam(rd32(cj() + n::kEntMatrix), 0x40u); }
        void freezeCj(bool on) { g_held = on, run(kFreeze, {i(cjHandle()), i(on)}); }
        void putCj(const float to[3], uint8_t area)
        {
            run(kSelectArea, {i(area)}), run(kCharArea, {i(cjHandle()), i(area)});
            run(kNeedGround, {f(to[0]), f(to[1])}), run(kLoadScene, {f(to[0]), f(to[1]), f(to[2])});
            run(kPutChar, {i(cjHandle()), f(to[0]), f(to[1]), f(to[2] - 1.0f)});
        }
        // Loading a cutscene takes the controls away, hides CJ and makes him safe. The first two are undone, also when a script does it again.
        void undoLocks()
        {
            if (const uint16_t locks = sa_guest::rd16(a::kPad0DisableControls); locks & c::kPadLocks)
                sa_guest::wr16(a::kPad0DisableControls, static_cast<uint16_t>(locks & ~c::kPadLocks));
            if (const int flags = sa_guest::rd8(cj() + n::kEntFlags); !(flags & c::kEntVisible))
                sa_guest::wr8(cj() + n::kEntFlags, static_cast<uint8_t>(flags | c::kEntVisible));
        }
        // the one of the scene's people and things who stands most in the middle of them
        bool middle(float to[3])
        {
            std::vector<std::array<float, 3>> all;
            const uint32_t many = std::min(rd32(c::kObjectCount), c::kMostObjects);
            for (uint32_t k = 0; k < many; ++k)
                if (const uint32_t o = rd32(c::kObjects + 4u * k); sa_guest::inRam(o, 0x40u))
                {
                    std::array<float, 3> at{};
                    entityPosition(o, at.data());
                    all.push_back(at);
                }
            const int best = middleOf(all);
            if (best < 0)
                return false;
            std::copy(all[static_cast<size_t>(best)].begin(), all[static_cast<size_t>(best)].end(), to);
            return true;
        }
        void toFloor(double now)
        {
            g_way = Way::Floor, g_since = now, g_nextLook = now + 300.0, g_floors = 0, ++g_turn;
            freezeCj(true), putCj(g_goal, g_area);
        }
        // the first of the spots around the scene's middle that has a floor and nothing solid in between; else the middle itself
        void trySpot(uint32_t turn, std::vector<std::array<float, 2>> spots, size_t k)
        {
            if (turn != g_turn)
                return;
            const bool none = k >= spots.size();
            const float x = g_goal[0] + (none ? 0.0f : spots[k][0]), y = g_goal[1] + (none ? 0.0f : spots[k][1]), z = g_floor;
            const auto take = [=] {
                if (turn != g_turn)
                    return;
                run(kPutChar, {i(cjHandle()), f(x), f(y), f(z)}), freezeCj(false);
                g_way = Way::Free, g_outSince = 0, ++g_placed;
                std::fprintf(stderr, "[coopstory] in the host's cutscene: %.1f, %.1f, %.1f (room %u, place %zu of %zu)\n", x, y, z, g_area, k + 1, spots.size() + 1);
            };
            if (none)
                return take();
            const auto next = [=] { trySpot(turn, spots, k + 1); };
            const bool asked = script::call(kClearLine, {f(g_goal[0]), f(g_goal[1]), f(z + 1.0f), f(x), f(y), f(z + 1.0f), i(1), i(0), i(0), i(1), i(0)}, [=](const script::Result &r) {
                if (!r.ok || r.cond != 1)
                    return next();
                if (!script::call(kGroundAt, {f(x), f(y), f(z + 1.0f), Arg::out()}, [=](const script::Result &g) {
                        g.ok && !g.out.empty() && std::fabs(g.out[0].asFloat() - z) < 0.6f ? take() : next();
                    }))
                    next();
            });
            if (!asked)
                take();
        }
        void lookForFloor(double now)
        {
            if (g_floors >= 3)
            {
                g_floors = -1000; // once
                float toward[2] = {0.0f, 1.0f};
                if (const camview::View v = camview::readView(); v.ok)
                    toward[0] = v.pos[0] - g_goal[0], toward[1] = v.pos[1] - g_goal[1];
                return trySpot(g_turn, stageSpots(g_seat, toward[0], toward[1]), 0);
            }
            if (g_floors >= 0 && now - g_since > kFloorMs)
            {
                std::fprintf(stderr, "[coopstory] no floor in the host's cutscene (room %u): only watching\n", g_area);
                ++g_turn, ++g_refused, g_way = Way::Refused;
                run(kPutChar, {i(cjHandle()), f(g_back[0]), f(g_back[1]), f(g_back[2] - 1.0f)}); // the scene's room stays the one in the picture
                if (!g_elsewhere)
                    freezeCj(false);
                return;
            }
            if (g_floors < 0 || now < g_nextLook)
                return;
            g_nextLook = now + kLookMs;
            const float z = g_goal[2];
            script::call(kGroundAt, {f(g_goal[0]), f(g_goal[1]), f(z + 0.5f), Arg::out()}, [z, turn = g_turn](const script::Result &r) {
                if (turn != g_turn || g_floors < 0)
                    return;
                const float floor = r.ok && !r.out.empty() ? r.out[0].asFloat() : -1e9f;
                const bool there = floor != 0.0f && std::fabs(z - floor) < 2.5f; // 0: also the answer for "nothing there"
                g_floors = there ? g_floors + 1 : 0, g_floor = floor;
            });
        }
    }

    void install(PS2Runtime &runtime) { core::hook::replace(runtime, ::gtasa::addr::cutscene::kFnSkipPressed, &skipHook, g_skipPressed, "coopstory"); }

    void begin(uint8_t area)
    {
        if (!cjThere())
            return;
        g_on = true, g_way = Way::Waits, g_area = area, ++g_turn, g_outSince = 0;
        // the next cutscene right after the last: this player is on the way back from it, and that is where they belong
        if (sa_clock::nowMsF() - g_endedAt > 1000.0)
            entityPosition(cj(), g_back), g_backArea = static_cast<uint8_t>(rd32(a::kCurrArea));
        g_elsewhere = area != g_backArea;
        if (g_elsewhere) // the ground here goes with the room's coming: held where they are, and nothing to be seen until the scene begins
            freezeCj(true), run(kFade, {i(0), i(0)});
    }

    void frame(bool plays, uint8_t area, int seat)
    {
        if (!g_on || !cjThere())
            return;
        undoLocks();
        if (!plays || rd32(a::kCutsceneLoadStatus) != 2 || !sa_guest::rd8(c::kRunning))
            return;
        const double now = sa_clock::nowMsF();
        float mine[3];
        entityPosition(cj(), mine);
        g_seat = seat;
        switch (g_way)
        {
        case Way::Waits:
            if (area != g_area) // the host's script named it after the loading had begun
                g_area = area, g_elsewhere = true;
            if (!middle(g_goal))
            {
                g_way = g_elsewhere ? Way::Refused : Way::Free;
                break;
            }
            if (g_elsewhere || (!vehicleOf(cj()) && metresApart(mine, g_goal) > kNearStage))
                toFloor(now);
            else
                g_way = Way::Free;
            break;
        case Way::Floor:
            lookForFloor(now);
            break;
        case Way::Free:
            // out of the scene's room, by a door or through its floor: in again, or the picture would stay dark
            if (static_cast<uint8_t>(rd32(a::kCurrArea)) == g_area && !(g_area && mine[2] < g_goal[2] - kFell && !vehicleOf(cj()) && metresApart(mine, g_goal) < 200.0f))
                g_outSince = 0;
            else if (g_outSince == 0)
                g_outSince = now;
            else if (now - g_outSince > kOutMs)
                g_outSince = 0, toFloor(now);
            break;
        case Way::Refused:
            break;
        }
    }

    bool end(uint8_t areaBefore, float at[3])
    {
        if (!g_on.exchange(false))
            return false;
        ++g_turn;
        run(kControl, {i(0), i(1)}); // clearing it does this too; not if it had only begun to load
        const bool back = std::exchange(g_elsewhere, false) && cjThere();
        if (back)
            putCj(g_back, areaBefore), std::copy(g_back, g_back + 3, at), g_backArea = areaBefore, g_endedAt = sa_clock::nowMsF();
        if (g_held && cjThere())
            freezeCj(false);
        g_held = false;
        return back;
    }

    std::string report()
    {
        return sa_str::fmt<96>(" stage=%d,%d,%u stagePlaced=%u stageRefused=%u skipsHeld=%u", g_on.load(), static_cast<int>(g_way), g_area, g_placed, g_refused, g_skips);
    }
}

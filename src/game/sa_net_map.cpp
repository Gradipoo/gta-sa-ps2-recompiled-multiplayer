// [sa] See sa_net_map.h. How the game closes a part of the map (disassembly of the v1.03 executable and the disc's main.scm, 2026-12-15): stat
// 181 counts what is open. Below 1 and below 2 kFnClosedPolice compares the player's place with an area each and gives four stars, again
// and again. The roadblocks are two groups of map objects, BARRIERS1 (gone with stat 1) and BARRIERS2 (gone with stat 2).
#include "game/sa_net_map.h"

#include "game/sa_addr.h"
#include "game/sa_guest.h"
#include "core/guest/hook.h"
#include "game/sa_net_world.h"
#include "game/sa_trainer.h"
#include "ui/gametext.h"
#include "util/strfmt.h"

#include <algorithm>
#include <atomic>

namespace gtasa::net::wholemap
{
    namespace
    {
        namespace m = ::gtasa::addr::worldrender::wholemap;
        constexpr double kGraceMs = 180000.0; // to drive back when the map closes around somebody
        constexpr double kAgainMs = 1000.0;   // a command that had no effect yet is given again after this long
        constexpr uint16_t kShowGroup = 0x0776, kRemoveGroup = 0x0777; // CREATE_IPL / REMOVE_IPL by name

        struct Roadblocks
        {
            const char *name;
            uint32_t corners; // the area they close off: x, y, z each
            int count;
            uint32_t group = 0;
            bool taken = false; // they stood there and this file took them away
            double nextTry = 0;
        };
        Roadblocks g_blocks[2] = {{"BARRIERS1", m::kClosedAtZero, m::kClosedAtZeroCorners}, {"BARRIERS2", m::kClosedAtOne, m::kClosedAtOneCorners}};
        bool g_open = false;
        double g_graceUntil = 0, g_homeSince = 0;
        std::atomic<bool> g_noPolice{false};
        PS2Runtime::RecompiledFunction g_police = nullptr;

        PS2_GUEST_CC void policeHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == m::kFnClosedPolice && g_noPolice.load(std::memory_order_relaxed))
            {
                ctx->pc = getRegU32(ctx, 31);
                return;
            }
            g_police(rdram, ctx, runtime);
        }

        int32_t opened() { return static_cast<int32_t>(sa_guest::rd32(m::kStatMapOpen)); }
        uint32_t itemOf(uint32_t group)
        {
            const uint32_t pool = sa_guest::rd32(m::kIplPoolPtr), flags = sa_guest::rd32(pool + 4u);
            return group < sa_guest::rd32(pool + 8u) && !(sa_guest::rd8(flags + group) & 0x80u) ? sa_guest::rd32(pool) + group * m::kIplStride : 0u;
        }
        bool iplIsCalled(uint32_t item, const char *name)
        {
            for (uint32_t k = 0; k < 16; ++k)
            {
                const char c = static_cast<char>(sa_guest::rd8(item + m::kIplName + k));
                if ((c >= 'a' && c <= 'z' ? c - 32 : c) != name[k])
                    return false;
                if (!name[k])
                    return true;
            }
            return false;
        }
        uint32_t roadblockGroup(Roadblocks &b)
        {
            if (const uint32_t item = b.group ? itemOf(b.group) : 0u; item && iplIsCalled(item, b.name))
                return item;
            const uint32_t size = std::min(sa_guest::rd32(sa_guest::rd32(m::kIplPoolPtr) + 8u), 256u);
            for (b.group = 1; b.group < size; ++b.group)
                if (const uint32_t item = itemOf(b.group); item && iplIsCalled(item, b.name))
                    return item;
            return b.group = 0;
        }
        // as the game says it in a save: the group is in the world, and for good
        bool stands(uint32_t item) { return sa_guest::rd8(item + m::kIplLoaded) && sa_guest::rd8(item + m::kIplFixed); }

        bool inClosedArea(const Roadblocks &b, float x, float y)
        {
            bool in = false;
            for (int i = 0, j = b.count - 1; i < b.count; j = i++)
            {
                const float xi = sa_guest::rdf(b.corners + 12u * static_cast<uint32_t>(i)), yi = sa_guest::rdf(b.corners + 12u * static_cast<uint32_t>(i) + 4u);
                const float xj = sa_guest::rdf(b.corners + 12u * static_cast<uint32_t>(j)), yj = sa_guest::rdf(b.corners + 12u * static_cast<uint32_t>(j) + 4u);
                if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi)
                    in = !in;
            }
            return in;
        }
        // does the player stand where the own story has not been yet?
        bool inClosedPart()
        {
            const uint32_t ped = sa_guest::rd32(::gtasa::addr::kPlayersPed), matrix = sa_guest::inRam(ped, 0x40u) ? sa_guest::rd32(ped + ::gtasa::addr::net::kEntMatrix) : 0u;
            if (!sa_guest::inRam(matrix, 0x40u) || sa_guest::rdf(matrix + 0x38u) > 950.0f) // up there are the interiors
                return false;
            for (int i = 0; i < 2; ++i)
                if (opened() <= i && inClosedArea(g_blocks[i], sa_guest::rdf(matrix + 0x30u), sa_guest::rdf(matrix + 0x34u)))
                    return true;
            return false;
        }
    }

    void frame(bool open, bool here, double now)
    {
        const bool waiting = g_open || g_graceUntil > 0 || g_blocks[0].taken || g_blocks[1].taken;
        if (!here || (!open && !waiting))
            return;
        const bool closed = opened() < 2 && inClosedPart();
        if (g_open && !open && closed)
        {
            g_graceUntil = now + kGraceMs;
            trainer::showToast(ui::gametext::trs("This part of the map is still closed in your own game. Drive back: the police come in 3 minutes."), 12.0f);
        }
        if (g_open != open)
            g_open = open, g_homeSince = 0;
        if (open || !closed)
            g_graceUntil = 0;
        else if (g_graceUntil > 0 && now > g_graceUntil)
            g_graceUntil = 0;
        g_noPolice = open || g_graceUntil > 0;
        if (closed)
            g_homeSince = 0;
        else if (g_homeSince <= 0)
            g_homeSince = now;
        const bool home = !closed && now - g_homeSince > 5000.0; // the way back stays free until the player has driven it
        for (int i = 0; i < 2; ++i)
        {
            Roadblocks &b = g_blocks[i];
            const uint32_t item = roadblockGroup(b);
            if (!item || opened() > i)
            {
                b.taken = false; // the own story has removed them
                continue;
            }
            const bool there = stands(item), wanted = !open && home;
            if (open ? !there : !b.taken)
                continue;
            if (!open && there)
            {
                b.taken = false;
                continue;
            }
            if ((open || wanted) && now >= b.nextTry)
            {
                b.nextTry = now + kAgainMs;
                b.taken = true;
                world::run(open ? kRemoveGroup : kShowGroup, {script::Arg::text(b.name)});
            }
        }
    }

    bool standsInSave(uint32_t group)
    {
        for (int i = 0; i < 2; ++i)
            if (g_blocks[i].taken && g_blocks[i].group == group && opened() <= i)
                return true;
        return false;
    }

    void otherWorld()
    {
        for (Roadblocks &b : g_blocks)
            b.taken = false;
        g_graceUntil = g_homeSince = 0;
    }

    bool storyKeepsClosed() { return opened() < 2; }

    std::string report()
    {
        std::string t = sa_str::fmt<128>("ok open=%d police=%d stat=%d closed=%d", g_open, !g_noPolice.load(), opened(), inClosedPart());
        for (Roadblocks &b : g_blocks)
        {
            const uint32_t item = roadblockGroup(b);
            t += sa_str::fmt<96>(" %s=%u,%s,%s", b.name, b.group, item && stands(item) ? "there" : "gone", b.taken ? "taken" : "own");
        }
        return t;
    }

    void install(PS2Runtime &runtime) { core::hook::replace(runtime, m::kFnClosedPolice, &policeHook, g_police, "net"); }
}

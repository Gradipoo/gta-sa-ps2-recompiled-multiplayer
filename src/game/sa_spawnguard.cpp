// [sa] Spawn guard: see sa_spawnguard.h.
//
// What the game does (SLUS_209.46 v1.03, disassembly 2026-12-03):
// - CPopulation::AddPed(pedType, model, CVector *, makeWander) 0x1ABD60 switches on the ped type through the jump table
//   0x64BDC0 (types 4..31). Types 0..3 (the players), 21 and 32 and up land on 0x1AC100, which makes no ped and goes on with
//   the ped pointer in $s3 as the CALLER left it: it writes the position through it and calls CWorld::Add($s3) (0x1AC1E0).
//   The callers (CPopulation::AddToPopulation 0x1AA4A0 and others) use the returned ped without a null test.
// - CWorld::Add(entity) 0x27DEA0 calls a virtual function through the entity's vtable (0x27DEF0). With $s3 = 1 (a flag
//   AddToPopulation keeps in $s3) the vtable came from address 1 and the call went to 0x53d48cc5: the runtime reports
//   "[guest-branch:missing-target]" and the game's main thread ends (Android, Misterix 3 v3.1, game frame 5 of a new game).
// - AddToPopulation's ped type is the chosen model's CPedModelInfo type (+0x28), or CPopulation's "all random peds this
//   type" int (0x6650B0) when that is > 0. Every disc ped model has a type AddPed makes a ped for (checked live: 297 model
//   infos, every ped group member); the game itself only ever writes -1 to 0x6650B0.
//
// The guard (SA_SPAWN_GUARD=0: off, =2: only the CWorld::Add check):
// - AddPed with a type it makes no ped for: the type becomes the model's own ped type when the model is a loaded ped model
//   with a type AddPed handles, else CIVMALE (4) with the model kept when it is a loaded ped model, else model 7 (MALE01,
//   always loaded). Only when none of that is possible does the call go to the game as it is. Logged (the first 8, then
//   counted) with the caller, the model, the model's type and 0x6650B0, so the source of the type can be found.
// - CWorld::Add with an entity that is not a pointer into guest RAM (or not 4-aligned): refused, logged once per caller.
// - RwFrameForAllObjects(0x33F018) with no frame: nothing to walk, returns at once. The game walks a list at address 0x90 then and
//   never finishes (a freeze: getting out of an RC vehicle, whose model has no door frame).
// - A wandering ped looking for somebody to talk to (0x458900) calls a method of each neighbour's active task. A neighbour whose
//   task is already destroyed has none there ("[guest-branch:missing-target] source=0x458a70 target=0x0", seen once with four
//   games in one street): it counts as one without a task, which the game skips.
#include "game/sa_spawnguard.h"
#include "game/sa_addr.h" // game addresses (SLUS_209.46)
#include "game/sa_diag.h" // plugin health (docs/REPORTING.md)
#include "game/sa_guest.h" // guest RAM view (rd32 / inRam)
#include "game/sa_hook.h" // sa_hook::replace
#include "game/sa_wideids.h" // the model-info table's address
#include "util/strfmt.h" // sa_str::fmt
#include "util/env.h" // environment switches: the one parser (docs/HELPERS.md)

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ps2_control.h"

#include <atomic>
#include <cstdio>
#include <string>

namespace gtasa::spawnguard
{
    namespace
    {
        using namespace ::gtasa::addr::worldrender::spawnguard; // kAllRandomPedsType, kAddPedNoPed
        using ::gtasa::addr::kFnAddPed, ::gtasa::addr::kFnWorldAdd, ::gtasa::addr::kFnFrameForAllObjects;
        using sa_guest::rd32, sa_guest::inRam;
        constexpr uint32_t kModelInfoPtrs = ::gtasa::wideids::kModelInfoPtrs;
        constexpr uint32_t kModelSlots = ::gtasa::wideids::kModelSlots;
        constexpr uint32_t kMiPedType = 0x28u, kMiClump = 0x1Cu; // CPedModelInfo::m_pedType (AddToPopulation 0x1AA93C), the loaded clump (0x1AADC0)
        constexpr uint32_t kCivMale = 4u, kMale01 = 7u;

        PS2Runtime::RecompiledFunction g_origAddPed = nullptr, g_origWorldAdd = nullptr, g_origForAllObjects = nullptr, g_origActiveTask = nullptr;
        std::atomic<uint32_t> g_pedFixed{0}, g_pedLeft{0}, g_addRefused{0}, g_noFrame{0}, g_deadTask{0}, g_taskAsked{0};
        std::atomic<uint32_t> g_lastBadType{0}, g_lastBadCaller{0};

        // AddPed's jump table (0x64BDC0) sends these to a constructor; the rest to kAddPedNoPed
        bool makesPed(uint32_t type) { return type >= 4u && type <= 31u && type != 21u; }

        // a loaded ped model: its info has CPedModelInfo's vtable (the player's model 0 is always one) and a clump
        uint32_t pedInfo(uint32_t model)
        {
            if (model >= kModelSlots)
                return 0;
            const uint32_t mi = rd32(kModelInfoPtrs + 4u * model), player = rd32(kModelInfoPtrs);
            if (!inRam(mi, 0x40u) || !inRam(player, 4u) || rd32(mi) != rd32(player) || rd32(mi + kMiClump) == 0)
                return 0;
            return mi;
        }

        PS2_GUEST_CC void addPedHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t type = GPR_U32(ctx, 4), model = GPR_U32(ctx, 5), ra = GPR_U32(ctx, 31);
            if (!makesPed(type))
            {
                const uint32_t mi = pedInfo(model), own = mi ? rd32(mi + kMiPedType) : 0xFFFFFFFFu;
                uint32_t newType = type, newModel = model;
                if (mi && makesPed(own))
                    newType = own;
                else if (mi)
                    newType = kCivMale;
                else if (pedInfo(kMale01))
                    newType = kCivMale, newModel = kMale01;
                const bool fixed = newType != type;
                const uint32_t n = (fixed ? g_pedFixed : g_pedLeft).fetch_add(1) + 1;
                g_lastBadType = type;
                g_lastBadCaller = ra;
                if (g_pedFixed.load() + g_pedLeft.load() <= 8)
                {
                    std::fprintf(stderr,
                                 "[sa-spawnguard] AddPed ped type %d (no ped is made for it: 0x%x) from ra=0x%x, model %d (info 0x%x, its type %d), "
                                 "all-random-peds type %d: %s (#%u)\n",
                                 static_cast<int>(type), kAddPedNoPed, ra, static_cast<int>(model), mi, static_cast<int>(own),
                                 static_cast<int>(rd32(kAllRandomPedsType)),
                                 fixed ? (newModel != model ? "made a MALE01 civilian instead" : "made with the model's own / a civilian type")
                                       : "left as it is (no loaded ped model to use)",
                                 n);
                    gtasa::diag::health::note("spawnguard", sa_str::fmt<128>("AddPed with ped type %d from 0x%x", static_cast<int>(type), ra));
                }
                SET_GPR_U32(ctx, 4, newType);
                SET_GPR_U32(ctx, 5, newModel);
            }
            g_origAddPed(rdram, ctx, runtime);
        }

        PS2_GUEST_CC void worldAddHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t e = GPR_U32(ctx, 4);
            if ((e & 3u) || !inRam(e, 0x40u) || !inRam(rd32(e), 4u))
            {
                const uint32_t ra = GPR_U32(ctx, 31);
                if (g_addRefused.fetch_add(1) < 8)
                {
                    std::fprintf(stderr, "[sa-spawnguard] CWorld::Add(0x%x) from ra=0x%x refused: not an entity (vtable 0x%x)\n", e, ra,
                                 (e & 3u) ? 0u : rd32(e));
                    gtasa::diag::health::note("spawnguard", sa_str::fmt<128>("CWorld::Add of a non-entity from 0x%x", ra));
                }
                ctx->pc = ra;
                return;
            }
            g_origWorldAdd(rdram, ctx, runtime);
        }

        PS2_GUEST_CC void forAllObjectsHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t frame = GPR_U32(ctx, 4);
            if (!inRam(frame, 0x98u))
            {
                const uint32_t ra = GPR_U32(ctx, 31);
                if (g_noFrame.fetch_add(1) < 8)
                {
                    std::fprintf(stderr, "[sa-spawnguard] RwFrameForAllObjects(0x%x) from ra=0x%x: no frame, skipped\n", frame, ra);
                    gtasa::diag::health::note("spawnguard", sa_str::fmt<128>("RwFrameForAllObjects without a frame from 0x%x", ra));
                }
                SET_GPR_U32(ctx, 2, frame);
                ctx->pc = ra;
                return;
            }
            g_origForAllObjects(rdram, ctx, runtime);
        }

        PS2_GUEST_CC void activeTaskHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const bool chat = GPR_U32(ctx, 31) == kRaChatNeighbourTask;
            g_origActiveTask(rdram, ctx, runtime);
            if (!chat || ctx->pc != kRaChatNeighbourTask)
                return;
            const uint32_t task = GPR_U32(ctx, 2);
            if (!task)
                return;
            g_taskAsked.fetch_add(1, std::memory_order_relaxed);
            const uint32_t table = !(task & 3u) && inRam(task, 4u) ? rd32(task) : 0u;
            if (table && !(table & 3u) && inRam(table + kTaskTypeMethod, 4u) && runtime->hasFunction(rd32(table + kTaskTypeMethod)))
                return;
            if (g_deadTask.fetch_add(1) < 8)
            {
                std::fprintf(stderr, "[sa-spawnguard] a neighbour's task 0x%x is destroyed (method table 0x%x): nobody to talk to\n", task, table);
                gtasa::diag::health::note("spawnguard", "a destroyed task of a neighbour skipped");
            }
            SET_GPR_U32(ctx, 2, 0u);
        }
    }

    void install(PS2Runtime &runtime)
    {
        const bool on = sa_env::defaultOn("SA_SPAWN_GUARD");
        gtasa::diag::health::add("spawnguard", "AddPed / CWorld::Add sanity: a ped type no ped is made for, a non-entity (SA_SPAWN_GUARD=0: off)", on);
        // SA_SPAWN_GUARD=2: only the CWorld::Add check (a test of that backstop: AddPed then runs as the game has it)
        const bool worldOnly = sa_env::firstIs("SA_SPAWN_GUARD", '2');
        bool ped = worldOnly, add = false;
        if (on)
        {
            if (!worldOnly)
                ped = sa_hook::replace(runtime, kFnAddPed, &addPedHook, g_origAddPed, "spawnguard", "spawnguard");
            add = sa_hook::replace(runtime, kFnWorldAdd, &worldAddHook, g_origWorldAdd, "spawnguard", "spawnguard");
            add = sa_hook::replace(runtime, kFnFrameForAllObjects, &forAllObjectsHook, g_origForAllObjects, "spawnguard", "spawnguard") && add;
            add = sa_hook::replace(runtime, kFnActiveTask, &activeTaskHook, g_origActiveTask, "spawnguard", "spawnguard") && add;
        }
        std::fprintf(stderr, "[sa-spawnguard] %s\n",
                     !on ? "off (SA_SPAWN_GUARD=0)" : !(ped && add) ? "on, a hook failed" : worldOnly ? "CWorld::Add check only (SA_SPAWN_GUARD=2)" : "on");
        // spawnguard -> counters
        ps2control::addCommand("spawnguard", [on](const std::string &, ps2control::Reply reply) {
            char buf[240];
            std::snprintf(buf, sizeof buf, "ok on=%d ped_fixed=%u ped_left=%u add_refused=%u no_frame=%u task_asked=%u dead_task=%u last_type=%d last_caller=0x%x", on ? 1 : 0,
                          g_pedFixed.load(), g_pedLeft.load(), g_addRefused.load(), g_noFrame.load(), g_taskAsked.load(), g_deadTask.load(), static_cast<int>(g_lastBadType.load()),
                          g_lastBadCaller.load());
            reply(buf);
        });
    }
}

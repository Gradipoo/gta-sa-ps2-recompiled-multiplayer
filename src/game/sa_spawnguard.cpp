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
// - A ped's task slot can hold a value that is no task (0x64e, a crash on a black fade, public issue 53). Both readers of the
//   slots (0x45FA90 active task, 0x45FAE0 its last sub-task) empty such a slot first (SA_TASK_SLOT_GUARD=0: off). Symptom only.
//
// The follow camera and a player with no task (JOINFREEZE, SA_CAM_TASK_GUARD=0: off):
// - The on-foot follow camera 0x207ED0 (a CCam mode function; the CCam in $a0, its target entity at +0x21C) takes the target
//   player's CPedIntelligence (+0x4B4), asks its CTaskManager (+4) for the active task (0x45FA90: the first of the 5 primary
//   tasks, NULL when all are empty) and calls that task's GetTaskType (vtable +0x18) at 0x209418 with no NULL test. A player
//   always has a default task (on foot or driving), so the game never needed one. A player left with none (seen on a Windows
//   joiner, 0.4.1: a bike deleted under CJ as he got on it, just after his mission ended) made it a call to address 0: the
//   game's main thread ended and the picture froze.
// - The guard: while the camera's target is a ped whose five primary task slots are all empty, the camera keeps last
//   frame's view (the call is skipped) and the local player gets his default task back (CLEAR_CHAR_TASKS_IMMEDIATELY 0792,
//   which gives a player CTaskSimplePlayerOnFoot again, as the trainer's drive-in uses it). Logged (the first 8, then counted).
#include "game/sa_spawnguard.h"
#include "game/sa_addr.h" // game addresses (SLUS_209.46)
#include "game/sa_diag.h" // plugin health (docs/REPORTING.md)
#include "game/sa_guest.h" // guest RAM view (rd32 / inRam)
#include "core/guest/hook.h" // core::hook::replace
#include "game/sa_script.h" // [sa fork] script::call (the player's task back)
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

        PS2Runtime::RecompiledFunction g_origAddPed = nullptr, g_origWorldAdd = nullptr, g_origForAllObjects = nullptr, g_origActiveTask = nullptr,
                                      g_origSimplestTask = nullptr;
        std::atomic<uint32_t> g_pedFixed{0}, g_pedLeft{0}, g_addRefused{0}, g_noFrame{0}, g_deadTask{0}, g_taskAsked{0}, g_badSlot{0};
        bool g_slotGuard = false; // set once by install(), before the game runs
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

        // a task the game can call: a pointer into RAM with a method table whose sub-task method is a game function
        bool callableTask(uint32_t task, PS2Runtime *runtime)
        {
            if ((task & 3u) || !inRam(task, 4u))
                return false;
            const uint32_t table = rd32(task);
            return table && !(table & 3u) && inRam(table + kTaskSubTaskMethod, 4u) && runtime->hasFunction(rd32(table + kTaskSubTaskMethod));
        }

        // Both readers of a ped's task slots take the first non-zero one. A value there that is no task is zeroed, so this call
        // and every later one go on to the next slot. It treats the symptom: who wrote the value is not known.
        void dropBadSlots(uint32_t slots, uint32_t ra, PS2Runtime *runtime)
        {
            if (!g_slotGuard || (slots & 3u) || !inRam(slots, 4u * kTaskSlots))
                return;
            for (uint32_t i = 0; i < kTaskSlots; ++i)
            {
                const uint32_t task = rd32(slots + 4u * i);
                if (!task)
                    continue;
                if (callableTask(task, runtime))
                    return;
                sa_guest::wr32(slots + 4u * i, 0u);
                if (g_badSlot.fetch_add(1) < 8)
                {
                    const uint32_t ped = rd32(slots - kIntelTaskSlots);
                    std::fprintf(stderr, "[sa-spawnguard] ped 0x%x task slot %u holds 0x%x, which is no task: emptied (asked from ra=0x%x)\n", ped, i, task, ra);
                    gtasa::diag::health::note("spawnguard", sa_str::fmt<128>("no task in a ped's slot %u: 0x%x, emptied", i, task));
                }
            }
        }

        PS2_GUEST_CC void simplestTaskHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            dropBadSlots(GPR_U32(ctx, 4), GPR_U32(ctx, 31), runtime);
            g_origSimplestTask(rdram, ctx, runtime);
        }

        PS2_GUEST_CC void activeTaskHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const bool chat = GPR_U32(ctx, 31) == kRaChatNeighbourTask;
            dropBadSlots(GPR_U32(ctx, 4), GPR_U32(ctx, 31), runtime);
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

    namespace
    {
        // the follow camera (see the top): a CCam mode function, its target entity, a ped's intelligence and task manager
        constexpr uint32_t kFnFollowPedCam = 0x00207ED0u;
        constexpr uint32_t kCamTargetEntity = 0x21Cu, kEntityTypeByte = 0x36u, kEntityTypePed = 3u;
        constexpr uint32_t kPedIntelligence = ::gtasa::addr::kPedIntelligence, kIntelTaskManager = 0x4u, kPrimaryTasks = 5u;
        constexpr uint16_t kOpGetPlayerChar = 0x01F5, kOpClearTasksNow = 0x0792; // GET_PLAYER_CHAR, CLEAR_CHAR_TASKS_IMMEDIATELY
        PS2Runtime::RecompiledFunction g_origFollowPedCam = nullptr;
        std::atomic<uint32_t> g_camSkipped{0}, g_taskRepairs{0};
        std::atomic<bool> g_repairing{false};

        // a ped with no primary task at all: what the camera's unchecked call cannot cope with
        bool pedWithoutTask(uint32_t ped)
        {
            if (!inRam(ped, 0x800u) || (sa_guest::rd8(ped + kEntityTypeByte) & 7u) != kEntityTypePed)
                return false;
            const uint32_t intel = rd32(ped + kPedIntelligence);
            if (!inRam(intel, 0x40u))
                return true; // no intelligence: the camera would read the tasks of address 4
            for (uint32_t i = 0; i < kPrimaryTasks; ++i)
                if (rd32(intel + kIntelTaskManager + 4u * i))
                    return false;
            return true;
        }

        // the local player's default task back (game thread: a queued script command)
        void repairPlayer()
        {
            if (g_repairing.exchange(true))
                return; // one at a time
            const bool queued = gtasa::script::call(kOpGetPlayerChar, {gtasa::script::Arg::integer(0), gtasa::script::Arg::out()}, [](const gtasa::script::Result &r) {
                if (!r.ok || r.out.empty() ||
                    !gtasa::script::call(kOpClearTasksNow, {gtasa::script::Arg::integer(r.out[0].asInt())}, [](const gtasa::script::Result &r2) {
                        if (r2.ok)
                            g_taskRepairs.fetch_add(1);
                        g_repairing.store(false);
                    }))
                    g_repairing.store(false);
            });
            if (!queued)
                g_repairing.store(false);
        }

        PS2_GUEST_CC void followPedCamHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t cam = GPR_U32(ctx, 4);
            const uint32_t target = inRam(cam + kCamTargetEntity, 4u) ? rd32(cam + kCamTargetEntity) : 0u;
            if (target && pedWithoutTask(target))
            {
                const uint32_t ra = GPR_U32(ctx, 31);
                const bool local = target == rd32(::gtasa::addr::kPlayersPed);
                const uint32_t n = g_camSkipped.fetch_add(1) + 1;
                if (n <= 8)
                {
                    std::fprintf(stderr,
                                 "[sa-spawnguard] the follow camera's player %08x has no task (from ra=0x%x): camera held this frame%s (#%u)\n",
                                 target, ra, local ? ", his default task given back" : "", n);
                    gtasa::diag::health::note("spawnguard", sa_str::fmt<128>("camera target %08x without a task", target));
                }
                if (local)
                    repairPlayer();
                ctx->pc = ra;
                return;
            }
            g_origFollowPedCam(rdram, ctx, runtime);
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
                ped = core::hook::replace(runtime, kFnAddPed, &addPedHook, g_origAddPed, "spawnguard", "spawnguard");
            add = core::hook::replace(runtime, kFnWorldAdd, &worldAddHook, g_origWorldAdd, "spawnguard", "spawnguard");
            add = core::hook::replace(runtime, kFnFrameForAllObjects, &forAllObjectsHook, g_origForAllObjects, "spawnguard", "spawnguard") && add;
            add = core::hook::replace(runtime, kFnActiveTask, &activeTaskHook, g_origActiveTask, "spawnguard", "spawnguard") && add;
            g_slotGuard = sa_env::defaultOn("SA_TASK_SLOT_GUARD");
            if (g_slotGuard)
                add = core::hook::replace(runtime, kFnSimplestActiveTask, &simplestTaskHook, g_origSimplestTask, "spawnguard", "spawnguard") && add;
        }
        // [sa] JOINFREEZE: the follow camera and a player with no task (see the top); its own switch
        const bool camOn = sa_env::defaultOn("SA_CAM_TASK_GUARD");
        const bool cam = camOn && core::hook::replace(runtime, kFnFollowPedCam, &followPedCamHook, g_origFollowPedCam, "spawnguard", "spawnguard");
        std::fprintf(stderr, "[sa-spawnguard] %s; camera task guard %s\n",
                     !on ? "off (SA_SPAWN_GUARD=0)" : !(ped && add) ? "on, a hook failed" : worldOnly ? "CWorld::Add check only (SA_SPAWN_GUARD=2)" : "on",
                     !camOn ? "off (SA_CAM_TASK_GUARD=0)" : cam ? "on" : "failed");
        // spawnguard -> counters
        ps2control::addCommand("spawnguard", [on](const std::string &, ps2control::Reply reply) {
            char buf[320];
            std::snprintf(buf, sizeof buf, "ok on=%d ped_fixed=%u ped_left=%u add_refused=%u no_frame=%u task_asked=%u dead_task=%u bad_slot=%u last_type=%d last_caller=0x%x cam_skipped=%u task_repairs=%u", on ? 1 : 0,
                          g_pedFixed.load(), g_pedLeft.load(), g_addRefused.load(), g_noFrame.load(), g_taskAsked.load(), g_deadTask.load(), g_badSlot.load(), static_cast<int>(g_lastBadType.load()),
                          g_lastBadCaller.load(), g_camSkipped.load(), g_taskRepairs.load());
            reply(buf);
        });
    }
}

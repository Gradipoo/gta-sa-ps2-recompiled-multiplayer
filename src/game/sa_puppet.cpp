// [sa] See sa_puppet.h. Addresses: SLUS_209.46 v1.03 (disassembly of CPlayerPed::SetupPlayerPed 0x1A06E0).
#include "game/sa_puppet.h"
#include "game/sa_fork.h"
#include "game/sa_addr.h"
#include "game/sa_guest.h"
#include "core/guest/hook.h"
#include "game/sa_keygen.h"
#include "game/sa_lookgate.h"
#include "game/sa_networld.h"
#include "game/sa_overlays.h"
#include "game/sa_script.h"
#include "game/sa_trainer.h"

#include "ps2_runtime.h"
#include "runtime/ps2_control.h"
#include "runtime/ps2_memory.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <vector>

namespace gtasa::puppet
{
    namespace
    {
        constexpr uint32_t kFnNew = 0x00190D40u;           // CPed operator new(size): the ped pool
        constexpr uint32_t kPlayerPedSize = 0x7E0u;        // sizeof(CPlayerPed) as SetupPlayerPed asks for it
        constexpr uint32_t kFnPlayerPedCtor = 0x001A03D0u; // CPlayerPed::CPlayerPed(this, playerIndex)
        constexpr uint32_t kFnSetCharCreatedBy = 0x00190DA0u; // CPed::SetCharCreatedBy(this, by): sb by, 0x4BC(this) + its ranges
        constexpr uint32_t kFnFlagToDestroy = 0x0019D2C0u;    // CPed::FlagToDestroyWhenNextProcessed(this): called by CVehicle::~CVehicle on occupants
        constexpr uint32_t kCreatedBy = 0x4BCu, kCreatedByMission = 2u;
        constexpr uint32_t kFnWorldAdd = 0x0027DEA0u;      // CWorld::Add(entity)
        // the game's reset of a player ped when it brings CJ back after dying (traced: the respawn writes m_nPedState = 1 from here,
        // called by fn_002A1E10 <- fn_002A0410, the game logic update; PC CPlayerPed::SetInitialState): state, collision, flags
        constexpr uint32_t kFnPlayerSetInitialState = 0x001A0940u;
        // CPlayerPed::ProcessControl (vtable 0x65BDB0, slot 10 after the two GCC 2 header words)
        constexpr uint32_t kFnPlayerProcessControl = 0x001A0CD0u;
        // CWorld::Players[1] (CPlayerInfo, 0x1BC bytes): the constructor points the ped's player data (+0x4B8) at its +4
        constexpr uint32_t kPlayerInfoSize = 0x1BCu;
        // CPlayerInfo::Process(info, index): once per frame for each player (entering / leaving vehicles and the rest of the
        // per-player logic); called with (&Players[0], 0) and, while player 2 plays, (&Players[1], 1)
        constexpr uint32_t kFnPlayerInfoProcess = 0x00260490u;
        constexpr uint32_t kPlayers1 = ::gtasa::addr::kPlayersPed + kPlayerInfoSize;
        // CPad::Pads (CPad::GetPad 0x248E70: Pads + n * 0x94); NewState +0, OldState +0x30, DisablePlayerControls +0x6E
        constexpr uint32_t kPadSize = 0x94u;
        constexpr uint32_t kPad1 = ::gtasa::addr::kPad0 + kPadSize;
        constexpr uint32_t kPadStateSize = 0x30u;
        constexpr uint32_t kPedVehicle = 0x5CCu; // CPed::m_pVehicle (sa_trainer.cpp): still the last one after getting out
        constexpr uint32_t kPedFlags = 0x4A4u, kPedInVehicle = 0x100u; // CPed flag word: bInVehicle
        constexpr uint32_t kVehDriver = 0x468u;  // CVehicle::m_pDriver; passengers follow (+0x46C ...)
        constexpr uint32_t kVehColours = ::gtasa::addr::kVehColours, kVehHealth = 0x4C8u;
        constexpr uint32_t kEntityArea = 0x2Fu; // [sa] CEntity's area byte: the interior it belongs to (sa_trainer.cpp kEntityArea)
        constexpr uint32_t kMoveSpeed = 0x44u; // CPhysical::m_vecMoveSpeed (x, y, z floats)
        // [sa] car damage (sa_vehfeat.cpp): the vehicle type (+0x5D0) and an automobile's CDamageManager (+0x5E0): tyres +0x05,
        // doors +0x09, lights +0x10, panels +0x14
        constexpr uint32_t kVehType = 0x5D0u, kDmgWheels = 0x5E5u, kDmgDoors = 0x5E9u, kDmgLights = 0x5F0u, kDmgPanels = 0x5F4u;
        bool hasDamageManager(uint32_t veh);
        // a car copy a puppet drives is steered to its driver's and takes its health and damage from there: its own bumps (two
        // cars meeting where the copy was made, scenery while it catches up) are not real, and they blew the copy up
        constexpr uint8_t kCopyProofs = 0x10u | 0x80u; // collision and explosion proof (sa_addr.h kPhysProofs), as the shared world's copies
        // CPed health / max health / armour (sa_aimbar, sa_cleo_memshim: verified), m_nPedState (+0x568: 1 alive, 0x37 after KILL_CHAR, measured)
        constexpr uint32_t kPedHealth = 0x580u, kPedMaxHealth = 0x584u, kPedArmour = 0x588u, kPedState = 0x568u;
        constexpr uint32_t kPedStateIdle = 1u, kPedStateDie = 54u, kPedStateDead = 55u;
        constexpr uint32_t kPedPoolSize = 0x810u, kVehPoolSize = 0xA80u; // pool element sizes (sa_trainer_player.inc)
        constexpr uint32_t kPedType = 0x5D8u;
        // weapons: 13 CWeapon slots of 0x1C bytes from +0x5E0 (type first), the current slot byte +0x758 (the constructor clears
        // it); CPlayerInfo +0x24: the slot the player chose (read live: CJ given a pistol -> 2 in both)
        constexpr uint32_t kPedWeapons = 0x5E0u, kWeaponSize = 0x1Cu, kPedCurrentSlot = 0x758u, kInfoChosenSlot = 0x24u;
        constexpr int kWeaponSlots = 13;
        // CPlayerInfo +8: CPlayerPedData::m_pPedClothesDesc (Players[0]: 0x15AB1E0, the afro test changed its keys [1] and [11])
        constexpr uint32_t kInfoClothesDesc = 8u;
        // CClothes::RebuildPlayer(ped, 0): the call 070D BUILD_PLAYER_MODEL makes with CJ (SA_FNTRACE diff of one 070D; it
        // reads ped->m_pPlayerData->m_pPedClothesDesc, so the puppet's info must be in the Players[1] slot it points at, and it
        // first overwrites the desc's fat / muscle with CStats float stats 21 / 23, so those are set to the puppet's for the call)
        constexpr uint32_t kFnRebuildPlayer = 0x004C0EA0u;
        constexpr uint32_t kStatFat = 0x008021B4u, kStatMuscle = 0x008021BCu; // CStats float array 0x802160 + 4 * id

        // a puppet's controller this frame: CControllerState shorts (sticks -128..127, buttons 0 / 255)
        struct Input
        {
            int16_t lx = 0, ly = 0, rx = 0, ry = 0;
            bool cross = false, square = false, circle = false, triangle = false, l1 = false, r1 = false, l2 = false, r2 = false;
            bool l3 = false; // [sa] the horn (in a vehicle only)
            // the heading (radians, atan2 of its forward y / x) of the camera the stick was pushed against: the remote player's.
            // The game reads a player's left stick against the local camera, so on foot the stick is turned by the difference.
            // NaN: no camera sent, the stick is used as it is
            float cam = std::numeric_limits<float>::quiet_NaN();
        };

        using Bones = std::vector<std::pair<int, std::pair<float, float>>>; // HAnim node id -> (length, thickness)

        struct Puppet
        {
            uint32_t ped = 0;
            uint8_t info[kPlayerInfoSize] = {}; // its own CPlayerInfo, swapped into Players[1] while the game processes it
            uint8_t pad[kPadSize] = {};         // its own CPad, swapped into Pads[1] likewise
            Input in;
            uint32_t processed = 0, infoRuns = 0;
            // the look (spike B): per HAnim node id, a bone-length factor (its offset from its parent) and a thickness factor
            // (its own matrix rows); applied to the ped's RpHAnimHierarchy after every update
            // hier is found again whenever the ped's clump changes (a clothes rebuild makes a new one)
            uint32_t hier = 0, clump = 0, findAt = 0, holder = 0; // holder: the word that points at clump (hier at +0x40)
            Bones bones;
            uint32_t scaled = 0;
            // where the remote player says it is (online co-op): the puppet is pulled there while on foot
            float tx = 0, ty = 0, tz = 0;
            bool hasTarget = false;
            uint8_t area = 0;      // [sa] the interior its player is in (setArea; 0: outside)
            uint32_t heldAway = 0; // frames it was held at its player's spot while in another interior than this game
            uint32_t snaps = 0;
            uint32_t sinks = 0; // frames it had sunk more than 1 m under its target and was lifted back
            // its player's own health and armour (online co-op), and what was done to follow them
            float th = 0, ta = 0;
            bool hasHealth = false;
            uint32_t killAt = 0, reviveAt = 0, kills = 0, revives = 0;
            // its clothes (spike B): a CPedClothesDesc of its own (model keys [10], texture keys [18], fat, muscle), copied
            // from CJ's on the first change. Players[1]'s desc is shared by every puppet, so this is written into it per rebuild
            uint8_t clothes[kClothesDescSize] = {};
            bool clothesSet = false;
            // its car (online co-op): a copy of the remote player's, following it
            NetCar car;
            bool wantCar = false, carIsMine = false; // carIsMine: a passenger in the local player's car
            int carDriverPuppet = -1;
            std::chrono::steady_clock::time_point carHeard;
            uint32_t carVeh = 0;                     // the copy it drives / last drove (reused when it gets back in)
            bool carBusy = false;                    // getting in
            uint32_t carRetryAt = 0, boards = 0, warpsOut = 0, carSnaps = 0;
            bool outWaiting = false;
            std::chrono::steady_clock::time_point outSince{}, warpRetryAt{};
            // [sa] what its player holds (online co-op): the weapon in their hand and their phone; kept in step by gearFrame
            bool hasGear = false, wantPhone = false, phoneOn = false, gearBusy = false, phoneBusy = false;
            int wantWeapon = 0;
            uint32_t gearRetryAt = 0, phoneRetryAt = 0, gives = 0, switches = 0;
            // [sa] its blip on the radar and map (script handle; 0: none)
            bool wantBlip = false, blipBusy = false;
            int32_t blip = 0;
            uint32_t blipCheckAt = 0, blips = 0;
            // [sa] the car copy it drives: proofs this code added (taken off again once it is out), blown up once its driver's was,
            // when its damage was last matched, and whether it sat in a vehicle last frame (car radio: lastCarChange)
            uint32_t proofVeh = 0;
            uint8_t proofAdded = 0;
            bool carBlown = false, wasInCar = false;
            uint32_t damageAt = 0;
            uint8_t dmgWant[17] = {}, dmgTries[17] = {}; // per door (6), panel (7), tyre (4): what was asked, how often (at most 2)
        };
        std::mutex g_mu;
        std::vector<Puppet> g_puppets;
        std::atomic<int64_t> g_lastCarChange{0}; // [sa] steady_clock ticks: a puppet got into or out of a vehicle (lastCarChange)
        uint32_t g_frame = 0; // local player frames (CPlayerInfo::Process of player 1)
        uint32_t r32(uint32_t a);
        bool inRam(uint32_t a);
        float rf(uint32_t a);
        void wf(uint32_t a, float v);
        uint32_t posAddr(uint32_t e);
        void sampleLocal(uint8_t *rdram);
        void followCar(Puppet &p, uint32_t veh);
        uint32_t vehicleOf(uint32_t ped); // the vehicle the ped is in now; 0 on foot
        // the RC models (RC Bandit, Baron, Raider, Goblin, Tiger, Cam): driven by remote control in the game, never left on foot
        bool isRcModel(int16_t model)
        {
            switch (model)
            {
            case 441: case 464: case 465: case 501: case 564: case 594: return true;
            default: return false;
            }
        }
        bool isRcVehicle(uint32_t veh) { return isRcModel((int16_t)(r32(veh + 0x22u) & 0xFFFFu)); }

        uint8_t *g_ram = nullptr;
        PS2Runtime::RecompiledFunction g_origProcess = nullptr, g_origInfo = nullptr;
        std::atomic<uint32_t> g_unwound{0};

        const uint8_t *ram() { return gtasa::trainer::guestRam(); }

        void fillPad(Puppet &p)
        {
            std::memcpy(p.pad + kPadStateSize, p.pad, kPadStateSize); // OldState = last NewState
            int16_t st[24] = {};
            st[0] = p.in.lx, st[1] = p.in.ly, st[2] = p.in.rx, st[3] = p.in.ry;
            if (!std::isnan(p.in.cam) && inRam(p.ped) && !vehicleOf(p.ped) && (p.in.lx || p.in.ly))
            {
                // camera frame (right, forward) is right-handed: v_local = R(remote - local) v_remote, v = (lx, -ly)
                const float fx = rf(::gtasa::addr::kCameraMatrix + 0x10u), fy = rf(::gtasa::addr::kCameraMatrix + 0x14u);
                const float d = p.in.cam - std::atan2(fy, fx), c = std::cos(d), sn = std::sin(d);
                const float vx = p.in.lx, vy = -p.in.ly;
                const float ox = vx * c - vy * sn, oy = vx * sn + vy * c;
                st[0] = (int16_t)std::clamp(std::lround(ox), -128L, 127L);
                st[1] = (int16_t)std::clamp(std::lround(-oy), -128L, 127L);
            }
            // [sa] on foot L2 / R2 cycle the weapons: the puppet holds what its player holds (gearFrame), so they are left out there
            const bool onFoot = !vehicleOf(p.ped);
            st[4] = p.in.l1 ? 255 : 0, st[5] = p.in.l2 && !onFoot ? 255 : 0, st[6] = p.in.r1 ? 255 : 0, st[7] = p.in.r2 && !onFoot ? 255 : 0;
            // RC cars are never left by the triangle: the game's own leave-car task never ends for one (every other game hung
            // when a player got out of an RC Bandit), so a puppet in one is warped out instead (processHook)
            const uint32_t pv = vehicleOf(p.ped);
            const bool triangle = !p.wantCar && pv != 0 && !isRcVehicle(pv) && ((p.processed & 3u) == 0u);
            st[14] = p.in.square ? 255 : 0, st[15] = triangle ? 255 : 0, st[16] = p.in.cross ? 255 : 0, st[17] = p.in.circle ? 255 : 0;
            st[18] = p.in.l3 && pv ? 255 : 0; // [sa] the horn: L3 in a vehicle (on foot it would crouch)
            std::memcpy(p.pad, st, kPadStateSize);
            p.pad[0x6E] = 0; // DisablePlayerControls
        }

        // A puppet's CPlayerInfo and CPad in the player 2 slots while the game runs code for it; the slots' own contents back after
        struct Swap
        {
            uint8_t *rdram;
            Puppet &p;
            uint8_t saveInfo[kPlayerInfoSize], savePad[kPadSize];
            Swap(uint8_t *r, Puppet &q, bool newInput) : rdram(r), p(q)
            {
                std::memcpy(saveInfo, rdram + kPlayers1, kPlayerInfoSize);
                std::memcpy(savePad, rdram + kPad1, kPadSize);
                if (newInput)
                    fillPad(p);
                std::memcpy(rdram + kPlayers1, p.info, kPlayerInfoSize);
                std::memcpy(rdram + kPlayers1, &p.ped, 4); // m_pPed: the puppet, while it runs
                std::memcpy(rdram + kPad1, p.pad, kPadSize);
            }
            ~Swap()
            {
                std::memcpy(p.info, rdram + kPlayers1, kPlayerInfoSize);
                std::memcpy(p.pad, rdram + kPad1, kPadSize);
                std::memcpy(rdram + kPlayers1, saveInfo, kPlayerInfoSize);
                std::memcpy(rdram + kPad1, savePad, kPadSize);
            }
        };

        // SA_PUPPET_REMOVELOG: where in a frame a puppet's bRemoveFromWorld (entity flag byte 0x1D bit 3) first gets set
        void rmWatch(uint8_t *rdram, uint32_t ped, const char *where)
        {
            static const bool on = std::getenv("SA_PUPPET_REMOVELOG") != nullptr;
            static uint32_t seen[8] = {};
            if (!on || !ped)
                return;
            const bool set = (rdram[(ped + 0x1Du) & sa_guest::kKsegMask] & 0x08u) != 0;
            for (uint32_t &q : seen)
                if (q == ped)
                {
                    if (!set)
                        q = 0;
                    return;
                }
            if (!set)
                return;
            for (uint32_t &q : seen)
                if (!q)
                {
                    q = ped;
                    break;
                }
            std::fprintf(stderr, "[puppet] bRemoveFromWorld set on puppet %08x, seen %s (cj veh %08x)"  "\n", ped, where,
                         vehicleOf(r32(::gtasa::addr::kPlayersPed)));
        }

        // CVehicle::~CVehicle (0x1678B0) unconditionally calls CPed::FlagToDestroyWhenNextProcessed (0x19D2C0) on its driver
        // and every passenger, even when the ped is MISSION_CHAR (by=2). For a live puppet, that sets bRemoveFromWorld and
        // PEDSTATE_DEAD (0x37), freeing the puppet out from under sa_puppet and crashing with JALR-to-0 at 0x461d10.
        // Let the original function cleanly unseat the puppet from its dying vehicle, while preserving its live puppet state.
        PS2Runtime::RecompiledFunction g_origFlagToDestroy = nullptr;
        std::atomic<uint32_t> g_destroyBlocked{0};
        PS2_GUEST_CC void flagToDestroyHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t ped = GPR_U32(ctx, 4) & sa_guest::kKsegMask;
            bool isPuppet = false;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                for (const Puppet &q : g_puppets)
                    if (q.ped == ped)
                        isPuppet = true;
            }
            if (!isPuppet || g_checkpointUnwind)
                return g_origFlagToDestroy(rdram, ctx, runtime);

            const uint32_t ra = GPR_U32(ctx, 31);
            const uint8_t prevFlags1D = rdram[(ped + 0x1Du) & sa_guest::kKsegMask];
            const uint32_t prevState = r32(ped + kPedState);
            const uint32_t oldVeh = vehicleOf(ped);

            // Temporarily hide by=2 so 0x19D2C0 calls SetPedState(0) instead of SetPedState(0x37 = PEDSTATE_DEAD)
            rdram[(ped + kCreatedBy) & sa_guest::kKsegMask] = 1u;
            {
                core::hook::CheckpointDefer defer(&runtime->eeScheduler());
                g_origFlagToDestroy(rdram, ctx, runtime);
                if (!g_checkpointUnwind && ctx->pc != ra)
                    core::hook::finishGuestCall(ra, rdram, ctx, runtime);
            }
            rdram[(ped + kCreatedBy) & sa_guest::kKsegMask] = (uint8_t)kCreatedByMission;
            rdram[(ped + 0x1Du) & sa_guest::kKsegMask] = (uint8_t)((rdram[(ped + 0x1Du) & sa_guest::kKsegMask] & ~0x08u) | (prevFlags1D & 0x08u));
            const uint32_t nextState = (prevState == kPedStateDie || prevState == kPedStateDead) ? prevState : 1u;
            std::memcpy(rdram + ((ped + kPedState) & sa_guest::kKsegMask), &nextState, 4);
            if (oldVeh)
            {
                std::lock_guard<std::mutex> lock(g_mu);
                for (Puppet &q : g_puppets)
                    if (q.ped == ped && q.carVeh == oldVeh)
                        q.carVeh = 0;
            }
            const uint32_t n = g_destroyBlocked.fetch_add(1, std::memory_order_relaxed) + 1;
            if (n <= 8)
                std::fprintf(stderr, "[puppet] blocked FlagToDestroyWhenNextProcessed on puppet %08x (unseated from veh %08x, ra 0x%06x)\n",
                             ped, oldVeh, ra);
        }

                // SA_PUPPET_REMOVELOG: every game function that stores the entity flag byte 0x1D, wrapped to name the one that sets a
        // puppet's bRemoveFromWorld (GSC-14d diagnosis)
        std::atomic<uint32_t> g_watchPed[4] = {};
        constexpr uint32_t kFlagWriters[] = {0x148c70u, 0x154790u, 0x1958b0u, 0x19d2c0u, 0x1b0970u, 0x1b0be0u, 0x1b4770u, 0x1b5290u, 0x1f6280u, 0x1f6e70u, 0x1f8ad0u, 0x1f9dd0u, 0x21aa20u, 0x222820u, 0x22d7b0u, 0x22dba0u, 0x231360u, 0x2325f0u, 0x24e110u, 0x24e320u, 0x25d530u, 0x26fff0u, 0x271130u, 0x271260u, 0x271e10u, 0x273d10u, 0x2922b0u, 0x295c40u, 0x2968b0u, 0x296900u, 0x2a1e10u, 0x2d9390u, 0x2d9740u, 0x2d9d50u, 0x2dc080u, 0x2dc100u, 0x2de580u, 0x2dff10u, 0x2e0810u, 0x2e0a30u, 0x2e0c10u, 0x303fd0u, 0x313390u, 0x32b9e0u, 0x32fe20u, 0x3b68d0u, 0x3bb520u, 0x3c4260u, 0x3c43a0u, 0x3c4500u, 0x3c4610u, 0x3c9ec0u, 0x3da710u, 0x3ee790u, 0x41b910u, 0x41baa0u, 0x41d030u, 0x41d280u, 0x41d7b0u, 0x41ed50u, 0x4227f0u, 0x422ad0u, 0x42e820u, 0x42ea50u, 0x42ed70u, 0x42f350u, 0x4318d0u, 0x4383a0u, 0x4395b0u, 0x43eef0u, 0x46d860u, 0x472690u, 0x4727a0u, 0x472900u, 0x472a50u, 0x4d0f90u, 0x4d9820u, 0x501690u, 0x525710u, 0x55fc60u, 0x55fed0u, 0x5603e0u, 0x560810u, 0x5616c0u, 0x5640a0u, 0x564480u};
        PS2Runtime::RecompiledFunction g_flagOrig[sizeof(kFlagWriters) / sizeof(kFlagWriters[0])] = {};
        PS2_GUEST_CC void flagWriterHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t fn = ctx->pc, ra = GPR_U32(ctx, 31);
            PS2Runtime::RecompiledFunction orig = nullptr;
            for (size_t i = 0; i < sizeof(kFlagWriters) / sizeof(kFlagWriters[0]); ++i)
                if (kFlagWriters[i] == fn)
                    orig = g_flagOrig[i];
            if (!orig)
                return;
            uint32_t peds[4];
            bool before[4];
            for (int i = 0; i < 4; ++i)
            {
                peds[i] = g_watchPed[i].load(std::memory_order_relaxed);
                before[i] = peds[i] && (rdram[(peds[i] + 0x1Du) & sa_guest::kKsegMask] & 0x08u);
            }
            const uint32_t a0 = GPR_U32(ctx, 4);
            orig(rdram, ctx, runtime);
            for (int i = 0; i < 4; ++i)
                if (peds[i] && !before[i] && (rdram[(peds[i] + 0x1Du) & sa_guest::kKsegMask] & 0x08u))
                    std::fprintf(stderr, "[puppet] bRemoveFromWorld set on puppet %08x inside fn 0x%06x (ra 0x%06x, a0 %08x, cj veh %08x)"  "\n",
                                 peds[i], fn, ra, a0, vehicleOf(r32(::gtasa::addr::kPlayersPed)));
        }
        void hookFlagWriters(PS2Runtime &runtime)
        {
            if (!std::getenv("SA_PUPPET_REMOVELOG"))
                return;
            int n = 0;
            for (size_t i = 0; i < sizeof(kFlagWriters) / sizeof(kFlagWriters[0]); ++i)
                n += core::hook::tryReplace(runtime, kFlagWriters[i], flagWriterHook, g_flagOrig[i]) ? 1 : 0;
            std::fprintf(stderr, "[puppet] SA_PUPPET_REMOVELOG: %d flag writers wrapped"  "\n", n);
        }

        // CPlayerInfo::Process: after player 1's, each puppet's with its own info and pad in the player 2 slots, on a copy of the
        // context below the stack pointer (as sa_population's line-of-sight test), checkpoints deferred
        std::atomic<uint32_t> g_infoCut{0};
        std::atomic<uint32_t> g_infoUnfinished{0}, g_infoFinished{0};
        PS2_GUEST_CC void infoHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t info = GPR_U32(ctx, 4) & sa_guest::kKsegMask;
            const R5900Context entry = *ctx;
            g_origInfo(rdram, ctx, runtime);
            if (info != ::gtasa::addr::kPlayersPed || g_checkpointUnwind)
                return;
            // TREEFLICK (core::hook::finishGuestCall): player 1's Process can come back here before it has finished (pc inside a
            // callee, e.g. 0x18DB14 at sp 0x0FFFFCA0) with its frames below entry.sp still live. The puppets' runs below would
            // overwrite them (its saved ra -> 0, a jump to 0 once the scheduler resumes it: the main thread goes dormant), so it
            // runs on to its end first; cut short, the scheduler finishes it and the puppets wait for the next frame.
            const uint32_t entryRa = getRegU32(&entry, 31);
            if (ctx->pc != entryRa)
            {
                const uint32_t n = g_infoUnfinished.fetch_add(1, std::memory_order_relaxed) + 1;
                std::fprintf(stderr, "[puppet] CPlayerInfo::Process returned unfinished (pc=0x%08x sp=0x%08x, #%u): finishing it before the puppets\n",
                             ctx->pc, GPR_U32(ctx, 29), n);
                if (!core::hook::finishGuestCall(entryRa, rdram, ctx, runtime))
                {
                    std::fprintf(stderr, "[puppet] CPlayerInfo::Process finish cut short (pc=0x%08x, #%u): the scheduler finishes it, puppets skip this frame\n", ctx->pc, n);
                    return;
                }
                g_infoFinished.fetch_add(1, std::memory_order_relaxed);
                std::fprintf(stderr, "[puppet] CPlayerInfo::Process finished (#%u)\n", n);
            }
            ++g_frame;
            sampleLocal(rdram);
            std::lock_guard<std::mutex> lock(g_mu);
            for (size_t i = 0; i < 4; ++i)
                g_watchPed[i].store(i < g_puppets.size() ? g_puppets[i].ped : 0u, std::memory_order_relaxed);
            for (Puppet &p : g_puppets)
            {
                rmWatch(rdram, p.ped, "before its CPlayerInfo::Process");
                Swap swap(rdram, p, false);
                R5900Context cc = entry;
                R5900Context *c = &cc;
                const uint32_t sp = (GPR_U32(c, 29) - 0x100u) & ~0xFu;
                SET_GPR_U32(c, 29, sp);
                SET_GPR_U32(c, 4, kPlayers1);
                SET_GPR_U32(c, 5, 1u);
                SET_GPR_U32(c, 31, ::gtasa::addr::kTrainerReturnPad);
                cc.pc = kFnPlayerInfoProcess;
                {
                    core::hook::CheckpointDefer defer(&runtime->eeScheduler());
                    g_origInfo(rdram, &cc, runtime);
                    if (!g_checkpointUnwind && cc.pc != ::gtasa::addr::kTrainerReturnPad)
                        core::hook::finishGuestCall(::gtasa::addr::kTrainerReturnPad, rdram, &cc, runtime);
                }
                if (g_checkpointUnwind || cc.pc != ::gtasa::addr::kTrainerReturnPad)
                    g_infoCut.fetch_add(1, std::memory_order_relaxed);
                rmWatch(rdram, p.ped, "after its CPlayerInfo::Process");
                ++p.infoRuns;
            }
        }

        // A puppet's vehicle: its ProcessControl (vtable +0x30, the slot CPlayerPed's is in) reads the driver's pad, so it runs with
        // the puppet's pad and info swapped in too. Each vehicle class has its own function: hooked when a puppet first sits in one.
        constexpr uint32_t kVtProcessControl = 0x30u;
        PS2Runtime *g_runtime = nullptr;
        std::mutex g_vehMu;
        std::vector<std::pair<uint32_t, PS2Runtime::RecompiledFunction>> g_vehOrig; // function address -> the original
        std::atomic<uint32_t> g_vehSwaps{0};
        PS2_GUEST_CC void vehHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t fn = ctx->pc, veh = GPR_U32(ctx, 4) & sa_guest::kKsegMask;
            PS2Runtime::RecompiledFunction orig = nullptr;
            {
                std::lock_guard<std::mutex> lock(g_vehMu);
                for (auto &e : g_vehOrig)
                    if (e.first == fn)
                        orig = e.second;
            }
            if (!orig)
                return;
            Puppet *p = nullptr;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                for (Puppet &q : g_puppets)
                    if (vehicleOf(q.ped) == veh && r32(veh + kVehDriver) == q.ped)
                        p = &q;
            }
            if (!p || g_checkpointUnwind)
                return orig(rdram, ctx, runtime);
            struct Follow
            {
                Puppet &p;
                uint32_t veh;
                ~Follow() { followCar(p, veh); }
            } follow{*p, veh};
            rmWatch(rdram, p->ped, "before its vehicle's ProcessControl");
            Swap swap(rdram, *p, false);
            const uint32_t ra = GPR_U32(ctx, 31);
            core::hook::CheckpointDefer defer(&runtime->eeScheduler());
            orig(rdram, ctx, runtime);
            if (!g_checkpointUnwind && ctx->pc != ra)
                core::hook::finishGuestCall(ra, rdram, ctx, runtime);
            g_vehSwaps.fetch_add(1, std::memory_order_relaxed);
            rmWatch(rdram, p->ped, "after its vehicle's ProcessControl");
        }
        uint32_t handle(uint32_t poolPtr, uint32_t size, uint32_t ent) // a script handle (as CPool::GetRef); 0: not in the pool
        {
            const uint32_t pool = r32(poolPtr), objs = r32(pool), flags = r32(pool + 4), n = r32(pool + 8);
            if (!inRam(pool) || !objs || ent < objs || (ent - objs) % size || n > 0x10000u)
                return 0;
            const uint32_t slot = (ent - objs) / size;
            if (slot >= n)
                return 0;
            const uint8_t f = ram()[flags + slot];
            return (f & 0x80u) ? 0 : (slot << 8 | f);
        }
        uint32_t pedHandle(uint32_t ped) { return handle(::gtasa::addr::kPedPoolPtr, kPedPoolSize, ped); }
        uint32_t vehHandle(uint32_t veh) { return handle(::gtasa::addr::kVehPoolPtr, kVehPoolSize, veh); }
        // [sa fork] a ped's script handle back to its address (0: not that ped any more)
        uint32_t pedFromHandle(uint32_t h)
        {
            const uint32_t pool = r32(::gtasa::addr::kPedPoolPtr), objs = r32(pool), flags = r32(pool + 4), n = r32(pool + 8), slot = h >> 8;
            if (!inRam(pool) || !objs || n > 0x10000u || slot >= n || ram()[flags + slot] != (h & 0xFFu))
                return 0;
            return objs + slot * kPedPoolSize;
        }
        uint16_t r16(uint32_t a) { return sa_guest::load<uint16_t>(ram(), a, sa_guest::inSpan(a, 2)); }
        // [sa] the car of that model nearest (x, y, z), within 6 m and not a wreck (a passenger whose driver is no player: a story
        // ride, an AI ped's car, as this game has it - the shared world's copy, the mission's own car); 0: none here
        uint32_t carNear(int16_t model, const float pos[3])
        {
            const uint32_t pool = r32(::gtasa::addr::kVehPoolPtr), objs = r32(pool), flags = r32(pool + 4), n = r32(pool + 8);
            if (!inRam(pool) || !inRam(objs) || !inRam(flags) || n > 0x1000u)
                return 0;
            uint32_t best = 0;
            float bestD = 6.0f * 6.0f;
            for (uint32_t i = 0; i < n; ++i)
            {
                if (ram()[flags + i] & 0x80u)
                    continue;
                const uint32_t v = objs + i * kVehPoolSize;
                if ((int16_t)(r32(v + 0x22u) & 0xFFFFu) != model || rf(v + kVehHealth) <= 0.0f)
                    continue;
                const uint32_t pa = posAddr(v);
                const float dx = rf(pa) - pos[0], dy = rf(pa + 4) - pos[1], dz = rf(pa + 8) - pos[2], d2 = dx * dx + dy * dy + dz * dz;
                if (d2 < bestD)
                    bestD = d2, best = v;
            }
            return best;
        }

        void placeCar(uint32_t veh, const NetCar &c, bool all)
        {
            const uint32_t m = r32(veh + 0x14u);
            if (!inRam(m))
                return;
            bool rotOk = true;
            for (int k = 0; k < 9 && rotOk; ++k)
                rotOk = std::isfinite(c.rot[k]);
            if (rotOk)
                for (int r = 0; r < 3; ++r)
                    for (int k = 0; k < 3; ++k)
                        wf(m + 0x10u * (uint32_t)r + 4u * (uint32_t)k, c.rot[3 * r + k]);
            if (all && std::isfinite(c.pos[0]) && std::isfinite(c.pos[1]) && std::isfinite(c.pos[2]))
                for (int k = 0; k < 3; ++k)
                    wf(m + 0x30u + 4u * (uint32_t)k, c.pos[k]);
            if (std::isfinite(c.move[0]) && std::isfinite(c.move[1]) && std::isfinite(c.move[2]))
                for (int k = 0; k < 3; ++k)
                    wf(veh + 0x44u + 4u * (uint32_t)k, c.move[k]);
            if (std::isfinite(c.turn[0]) && std::isfinite(c.turn[1]) && std::isfinite(c.turn[2]))
                for (int k = 0; k < 3; ++k)
                    wf(veh + 0x50u + 4u * (uint32_t)k, c.turn[k]);
            std::memcpy(const_cast<uint8_t *>(ram()) + veh + kVehColours, c.colours, 4);
            wf(veh + kVehHealth, c.health);
        }

        // [sa] the copy a puppet drives: collision and explosion proof while it does (kCopyProofs); only the bits this code added
        // come off again (unprotect), so a mission car's own proofs stay
        std::atomic<uint32_t> g_claims{0}, g_blown{0}, g_damageFixes{0};
        void protectCopy(Puppet &p, uint32_t veh)
        {
            if (!inRam(veh + ::gtasa::addr::kPhysProofs) || p.proofVeh == veh)
                return;
            uint8_t *pr = const_cast<uint8_t *>(ram()) + veh + ::gtasa::addr::kPhysProofs;
            p.proofVeh = veh, p.proofAdded = (uint8_t)(kCopyProofs & ~*pr), p.carBlown = rf(veh + kVehHealth) <= 0.0f;
            *pr |= kCopyProofs;
        }
        void unprotect(Puppet &p)
        {
            if (p.proofVeh && vehHandle(p.proofVeh) && inRam(p.proofVeh + ::gtasa::addr::kPhysProofs))
                const_cast<uint8_t *>(ram())[p.proofVeh + ::gtasa::addr::kPhysProofs] &= (uint8_t)~p.proofAdded;
            p.proofVeh = 0, p.proofAdded = 0;
        }
        bool hasDamageManager(uint32_t veh)
        {
            // automobiles (sa_vehfeat.cpp): car, monster truck, quad, helicopter, plane, the two flying types, trailer; not bikes, boats, trains
            const uint32_t t = inRam(veh + kVehType) ? ram()[veh + kVehType] : 0xFFu; // a byte (sa_vehfeat.cpp)
            return t <= 4u || t == 7u || t == 8u || t == 11u;
        }
        // [sa] the driver's damage on the copy, the game's own way (doors and panels change their models, tyres their state): a few
        // script commands each time, until the two match. Lights are only a state: copied. g_mu held (the commands are queued).
        void matchDamage(Puppet &p, uint32_t veh)
        {
            const NetCar &c = p.car;
            if (!c.hasDamage || !hasDamageManager(veh) || g_frame < p.damageAt)
                return;
            p.damageAt = g_frame + 10;
            const uint32_t h = vehHandle(veh);
            if (!h)
                return;
            uint8_t *rd = const_cast<uint8_t *>(ram());
            std::memcpy(rd + veh + kDmgLights, &c.lights, 4);
            using gtasa::script::Arg;
            int budget = 4;
            auto cmd = [&](uint16_t op, std::vector<Arg> args) {
                --budget, g_damageFixes.fetch_add(1, std::memory_order_relaxed);
                gtasa::script::call(op, std::move(args), [](const gtasa::script::Result &) {});
            };
            const Arg car = Arg::integer((int32_t)h);
            // one component at most twice for what the driver's shows (a command that does not give that state is not repeated)
            auto tryOnce = [&](int k, uint8_t want) {
                if (p.dmgWant[k] != want)
                    p.dmgWant[k] = want, p.dmgTries[k] = 0;
                return p.dmgTries[k] < 2 ? (++p.dmgTries[k], true) : false;
            };
            for (int d = 0; d < 6 && budget > 0; ++d)
            {
                const uint8_t want = c.doors[d], have = rd[veh + kDmgDoors + (uint32_t)d];
                if (want == have || want > 4 || !tryOnce(d, want))
                    continue;
                if (want == 4)
                    cmd(0x0689, {car, Arg::integer(d), Arg::integer(1)}); // POP_CAR_DOOR (it falls off, seen)
                else if (want >= 2 && have < 2)
                    cmd(0x073C, {car, Arg::integer(d)}); // DAMAGE_CAR_DOOR
                else if (want < 2 && have >= 2)
                    cmd(0x068A, {car, Arg::integer(d)}); // FIX_CAR_DOOR (a respray, a repair)
                else if (have == 4)
                    cmd(0x068A, {car, Arg::integer(d)}); // back on first, damaged on the next pass
            }
            uint32_t havePanels;
            std::memcpy(&havePanels, rd + veh + kDmgPanels, 4);
            for (int i = 0; i < 7 && budget > 0; ++i)
            {
                const uint32_t want = (c.panels >> (4 * i)) & 0xFu, have = (havePanels >> (4 * i)) & 0xFu;
                if (want == have || !tryOnce(6 + i, (uint8_t)want))
                    continue;
                if (want == 0)
                    cmd(0x0698, {car, Arg::integer(i)}); // FIX_CAR_PANEL
                else if (want >= 3 && have < 3)
                    cmd(0x0697, {car, Arg::integer(i), Arg::integer(1)}); // POP_CAR_PANEL (it drops)
                else if (have == 0)
                    cmd(0x0730, {car, Arg::integer(i)}); // DAMAGE_CAR_PANEL
            }
            for (int w = 0; w < 4 && budget > 0; ++w)
            {
                const uint8_t want = c.wheels[w], have = rd[veh + kDmgWheels + (uint32_t)w];
                if ((want != 0) == (have != 0) || !tryOnce(13 + w, want))
                    continue;
                if (want)
                    cmd(0x04FE, {car, Arg::integer(w)}); // BURST_CAR_TYRE
                else
                    cmd(0x0699, {car, Arg::integer(w)}); // FIX_CAR_TYRE
            }
        }

        // after the copy's own update: steered toward where the remote car is now (its last position moved on by its speed),
        // through its speed so the wheels and the collision stay the game's; far off (a teleport, a lost run of packets) at once
        void followCar(Puppet &p, uint32_t veh)
        {
            std::lock_guard<std::mutex> lock(g_mu);
            if (!p.wantCar || !p.car.driver || r32(veh + kVehDriver) != p.ped || (int16_t)(r32(veh + 0x22u) & 0xFFFFu) != p.car.model)
                return;
            const uint32_t m = r32(veh + 0x14u);
            if (!inRam(m))
                return;
            protectCopy(p, veh);
            // [sa] the driver's car blew up: this one too, once (it is explosion proof only against its own bumps). A wreck is not steered.
            if (p.car.health <= 0.0f)
            {
                if (!p.carBlown)
                {
                    p.carBlown = true;
                    g_blown.fetch_add(1, std::memory_order_relaxed);
                    unprotect(p);
                    wf(veh + kVehHealth, 0.0f);
                    if (const uint32_t h = vehHandle(veh))
                        gtasa::script::call(0x020B, {gtasa::script::Arg::integer((int32_t)h)}, [](const gtasa::script::Result &) {}); // EXPLODE_CAR
                }
                return;
            }
            matchDamage(p, veh);
            const float steps = std::min(0.5f, std::chrono::duration<float>(std::chrono::steady_clock::now() - p.carHeard).count()) * 50.0f;
            float err[3], d2 = 0;
            for (int k = 0; k < 3; ++k)
                err[k] = p.car.pos[k] + p.car.move[k] * steps - rf(m + 0x30u + 4u * (uint32_t)k), d2 += err[k] * err[k];
            if (d2 > 36.0f)
            {
                NetCar c = p.car;
                for (int k = 0; k < 3; ++k)
                    c.pos[k] += c.move[k] * steps;
                placeCar(veh, c, true);
                ++p.carSnaps;
                return;
            }
            NetCar c = p.car;
            for (int k = 0; k < 3; ++k)
                c.move[k] += err[k] / 12.0f;
            placeCar(veh, c, false);
        }

        // into its car: the driver's copy (the one it drove last when still near, else a new one of that model, made by the
        // game's vehicle cheat and moved where the remote one is), or, for a passenger, the car of its driver here
        void board(int index)
        {
            Puppet &p = g_puppets[(size_t)index];
            p.carBusy = true;
            p.carRetryAt = g_frame + 60;
            const NetCar car = p.car;
            const bool mine = p.carIsMine;
            const int drv = p.carDriverPuppet;
            auto veh = std::make_shared<uint32_t>(0);
            const uint32_t reuse = p.carVeh;
            const bool ok = gtasa::trainer::postGuest([index, car, mine, drv, veh, reuse](uint32_t scratch, uint32_t v0, int stage) {
                gtasa::trainer::GuestStep gs;
                std::lock_guard<std::mutex> lock(g_mu);
                Puppet &p = g_puppets[(size_t)index];
                auto finish = [&](uint32_t v) {
                    p.carBusy = false;
                    rmWatch(const_cast<uint8_t *>(ram()), p.ped, "when its boarding finished");
                    if (v)
                        p.carVeh = v, p.carRetryAt = 0, ++p.boards;
                    return gs;
                };
                if (vehicleOf(p.ped) && stage == 0)
                    return finish(0);
                if (!car.driver)
                {
                    // a passenger: WARP_CHAR_INTO_CAR_AS_PASSENGER in the first free seat of the driver's car
                    const uint32_t dped = mine ? r32(::gtasa::addr::kPlayersPed) : (drv >= 0 && drv < (int)g_puppets.size() ? g_puppets[(size_t)drv].ped : 0u);
                    // [sa] no player drives it (a story ride): the car of that model where its player sits, if this game has one
                    const uint32_t v = !mine && drv < 0 ? carNear(car.model, car.pos) : vehicleOf(dped);
                    const uint32_t hv = inRam(v) ? vehHandle(v) : 0u, hp = pedHandle(p.ped);
                    if (!hv || !hp)
                        return finish(0);
                    // [sa] the first free seat the vehicle has: GET_MAXIMUM_NUMBER_OF_PASSENGERS first. A bike has one passenger
                    // seat and a BMX none; warping a second rider into a seat a bike does not have crashed the game.
                    p.carRetryAt = g_frame + 20;
                    const bool asked = gtasa::script::call(0x01EA, {gtasa::script::Arg::integer((int32_t)hv), gtasa::script::Arg::out()},
                                        [index, v, hv, hp](const gtasa::script::Result &r) {
                                            std::lock_guard<std::mutex> lock(g_mu);
                                            if (index >= (int)g_puppets.size())
                                                return;
                                            Puppet &q = g_puppets[(size_t)index];
                                            q.carBusy = false;
                                            const int seats = r.ok && !r.out.empty() ? std::clamp(r.out[0].asInt(), 0, 3) : 0;
                                            if (vehHandle(v) != hv || pedHandle(q.ped) != hp || vehicleOf(q.ped))
                                                return;
                                            int seat = -1;
                                            for (int i = 0; i < seats && seat < 0; ++i)
                                                if (!r32(v + kVehDriver + 4u + 4u * (uint32_t)i))
                                                    seat = i;
                                            if (seat < 0)
                                                return; // no seat for it (a full car, a BMX): it stays on foot by the car
                                            ++q.boards;
                                            gtasa::script::call(0x0430, {gtasa::script::Arg::integer((int32_t)hp), gtasa::script::Arg::integer((int32_t)hv), gtasa::script::Arg::integer(seat)},
                                                                [index, v](const gtasa::script::Result &) {
                                                                    std::lock_guard<std::mutex> lock(g_mu);
                                                                    if (index < (int)g_puppets.size())
                                                                        g_puppets[(size_t)index].carVeh = v;
                                                                });
                                        });
                    if (!asked)
                        p.carBusy = false;
                    return gs;
                }
                if (stage == 0)
                {
                    // the copy it drove last, when it is still a car of that model, empty and near
                    if (reuse && vehHandle(reuse) && (int16_t)(r32(reuse + 0x22u) & 0xFFFFu) == car.model && !r32(reuse + kVehDriver) &&
                        rf(reuse + kVehHealth) > 0.0f)
                    {
                        const uint32_t m = r32(reuse + 0x14u);
                        const float dx = rf(m + 0x30u) - car.pos[0], dy = rf(m + 0x34u) - car.pos[1];
                        if (inRam(m) && dx * dx + dy * dy < 50.0f * 50.0f)
                            *veh = reuse;
                    }
                    // [sa] the car already there: this game's copy of the owner's car, or its own car the remote player got into
                    // (networld::claimCar). A second one made on top of it pushed the two apart and blew one up.
                    if (!*veh)
                    {
                        std::vector<uint32_t> skip;
                        for (const Puppet &q : g_puppets)
                            if (&q != &p && q.carVeh)
                                skip.push_back(q.carVeh);
                        if (const uint32_t c = gtasa::networld::claimCar(car.model, car.pos[0], car.pos[1], car.pos[2], skip))
                            *veh = c, p.carVeh = c, ++g_claims;
                    }
                    if (!*veh)
                    {
                        gs.done = false, gs.addr = ::gtasa::addr::kFnVehicleCheat, gs.a[0] = (uint32_t)car.model;
                        return gs;
                    }
                }
                if (!*veh)
                {
                    *veh = v0;
                    if (!v0)
                        return finish(0);
                }
                if (stage <= 1)
                {
                    protectCopy(p, *veh);
                    placeCar(*veh, car, true);
                    for (uint32_t off = 0; off < 0x40; off += 4)
                        std::memset(const_cast<uint8_t *>(ram()) + scratch + 0x100 + off, 0, 4);
                    std::memcpy(const_cast<uint8_t *>(ram()) + scratch + 0x110, veh.get(), 4);
                    const_cast<uint8_t *>(ram())[scratch + 0x118] = 1; // warp
                    gs.done = false, gs.addr = ::gtasa::addr::kFnSetPedInAsDriver, gs.a[0] = scratch + 0x100, gs.a[1] = p.ped;
                    return gs;
                }
                return finish(*veh);
            });
            if (!ok)
                p.carBusy = false;
        }
        // out of the car at once, to (x, y, z) (when getting out by the triangle did not happen, or the player warped/switched cars)
        void warpOut(Puppet &p, float x, float y, float z)
        {
            const uint32_t h = pedHandle(p.ped);
            if (!h)
                return;
            p.warpRetryAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
            ++p.warpsOut;
            gtasa::script::call(0x0362, {gtasa::script::Arg::integer((int32_t)h), gtasa::script::Arg::real(x), gtasa::script::Arg::real(y), gtasa::script::Arg::real(z)},
                                [](const gtasa::script::Result &) {});
        }

        // The local player's triangle next to a car another player drives: in as a passenger (the game would pull the driver
        // out). Before CJ's own update, so the game never sees that press.
        std::atomic<uint32_t> g_rides{0};
        void rideAlong(uint8_t *rdram, uint32_t cj)
        {
            constexpr uint32_t kTriangleNew = 15u * 2u, kTriangleOld = kPadStateSize + 15u * 2u;
            static bool held = false; // the press that got us in: hidden from the game until it is let go
            int16_t now, before;
            const int16_t zero = 0;
            std::memcpy(&now, rdram + ::gtasa::addr::kPad0 + kTriangleNew, 2);
            std::memcpy(&before, rdram + ::gtasa::addr::kPad0 + kTriangleOld, 2);
            if (held)
            {
                if (now <= 0)
                    held = false;
                else
                    std::memcpy(rdram + ::gtasa::addr::kPad0 + kTriangleNew, &zero, 2);
                return;
            }
            if (now <= 0 || before > 0 || vehicleOf(cj))
                return;
            const uint32_t pa = posAddr(cj);
            uint32_t best = 0;
            float bestD = 6.0f * 6.0f;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                for (const Puppet &q : g_puppets)
                {
                    const uint32_t v = vehicleOf(q.ped);
                    if (!v || r32(v + kVehDriver) != q.ped)
                        continue;
                    const uint32_t va = posAddr(v);
                    const float dx = rf(va) - rf(pa), dy = rf(va + 4) - rf(pa + 4), dz = rf(va + 8) - rf(pa + 8);
                    if (dx * dx + dy * dy + dz * dz < bestD)
                        bestD = dx * dx + dy * dy + dz * dz, best = v;
                }
            }
            const uint32_t hv = best ? vehHandle(best) : 0u, hp = pedHandle(cj);
            if (!hv || !hp)
                return;
            std::memcpy(rdram + ::gtasa::addr::kPad0 + kTriangleNew, &zero, 2);
            held = true;
            g_rides.fetch_add(1);
            gtasa::script::call(0x0430, {gtasa::script::Arg::integer((int32_t)hp), gtasa::script::Arg::integer((int32_t)hv), gtasa::script::Arg::integer(-1)},
                                [](const gtasa::script::Result &) {});
        }

        void hookVehicleClass(uint32_t veh)
        {
            if (!inRam(veh) || !g_runtime)
                return;
            const uint32_t vt = r32(veh);
            if (!inRam(vt))
                return;
            const uint32_t fn = r32(vt + kVtProcessControl);
            std::lock_guard<std::mutex> lock(g_vehMu);
            for (auto &e : g_vehOrig)
                if (e.first == fn)
                    return;
            PS2Runtime::RecompiledFunction orig = nullptr;
            if (core::hook::replace(*g_runtime, fn, vehHook, orig, "puppet"))
            {
                g_vehOrig.push_back({fn, orig});
                std::fprintf(stderr, "[puppet] vehicle class ProcessControl 0x%x hooked (vtable 0x%x)\n", fn, vt);
            }
        }


        // [sa] CJ's phone (observeScript): out since this local frame (0: put away); dropped when he dies, or after kPhoneMaxFrames
        // in case the script that took it out ended without putting it away
        std::atomic<uint32_t> g_phoneSince{0};
        constexpr uint32_t kPhoneMaxFrames = 30u * 120u;
        // [sa] coming back from dying (game thread): the seat for the step aside (setRespawnSlot), and when to check for it
        std::atomic<int> g_respawnSlot{-1};
        bool g_selfDown = false;
        uint32_t g_respawnCheckAt = 0;
        std::atomic<uint32_t> g_respawnMoves{0};
        bool pedDown(uint32_t ped)
        {
            const uint32_t state = r32(ped + kPedState);
            return rf(ped + kPedHealth) <= 0.0f || state == kPedStateDie || state == kPedStateDead;
        }
        int currentWeapon(uint32_t ped)
        {
            const uint32_t slot = r32(ped + kPedCurrentSlot) & 0xFFu;
            if (slot >= (uint32_t)kWeaponSlots)
                return 0;
            const int type = (int)r32(ped + kPedWeapons + slot * kWeaponSize);
            return type > 0 && type < 47 ? type : 0;
        }
        // ---- spike B: bone proportions ---------------------------------------------------------------------------------
        // RpHAnimHierarchy (live, 0xca8f50 for CJ): +0 flags, +4 numNodes, +8 matrix array (world-space RwMatrix, 0x40 each:
        // right +0, up +0x10, at +0x20, pos +0x30), +0x10 node info (0x10 each: id, index, flags, frame; flags 2 push, 1 pop).
        // The ped's skinned atomic holds its clump at some +X and its hierarchy at +X+0x40 (found live for CJ and a puppet).
        constexpr uint32_t kFnHAnimUpdateMatrices = 0x0039D928u; // RpHAnimHierarchyUpdateMatrices(hierarchy) (traced: a0 = each ped's)
        PS2Runtime::RecompiledFunction g_origHAnim = nullptr;
        constexpr int kHAnimPush = 2, kHAnimPop = 1;
        constexpr int kBoneLFoot = 43, kBoneRFoot = 53;

        bool isHierarchy(uint32_t h)
        {
            const uint32_t n = r32(h + 4);
            return inRam(h) && n >= 16 && n <= 64 && inRam(r32(h + 8)) && inRam(r32(h + 0x10));
        }
        uint32_t findHierarchy(uint32_t clump, uint32_t *holder = nullptr)
        {
            for (uint32_t a = 0x100000u; a + 0x44 < 0x2000000u; a += 4)
                if (r32(a) == clump && isHierarchy(r32(a + 0x40)))
                {
                    if (holder)
                        *holder = a;
                    return r32(a + 0x40);
                }
            return 0;
        }

        void applyBones(uint8_t *rdram, uint32_t h, const Bones &bones)
        {
            const uint32_t n = r32(h + 4), mats = r32(h + 8), info = r32(h + 0x10);
            if (n > 64)
                return;
            float pos[64][3], out[64][3];
            int par[64], ids[64];
            int stack[64], sp = 0, cur = -1;
            for (uint32_t i = 0; i < n; ++i)
            {
                ids[i] = (int)r32(info + i * 0x10u);
                const int fl = (int)r32(info + i * 0x10u + 8);
                par[i] = cur;
                if ((fl & kHAnimPush) && sp < 64)
                    stack[sp++] = cur;
                cur = (fl & kHAnimPop) ? (sp > 0 ? stack[--sp] : -1) : (int)i;
                for (int c = 0; c < 3; ++c)
                    pos[i][c] = rf(mats + i * 0x40u + 0x30u + 4u * (uint32_t)c);
            }
            auto factor = [&](int id, bool thick) {
                for (auto &b : bones)
                    if (b.first == id)
                        return thick ? b.second.second : b.second.first;
                return 1.0f;
            };
            float footOld = 1e9f, footNew = 1e9f;
            for (uint32_t i = 0; i < n; ++i)
            {
                const float k = factor(ids[i], false);
                for (int c = 0; c < 3; ++c)
                    out[i][c] = par[i] < 0 ? pos[i][c] : out[par[i]][c] + k * (pos[i][c] - pos[par[i]][c]);
                if (ids[i] == kBoneLFoot || ids[i] == kBoneRFoot)
                    footOld = std::min(footOld, pos[i][2]), footNew = std::min(footNew, out[i][2]);
            }
            // longer or shorter legs: the feet stay where the game put them, the body moves up or down
            const float dz = footOld < 1e8f ? footOld - footNew : 0.0f;
            for (uint32_t i = 0; i < n; ++i)
            {
                const uint32_t m = mats + i * 0x40u;
                for (int c = 0; c < 3; ++c)
                    std::memcpy(rdram + m + 0x30u + 4u * (uint32_t)c, &out[i][c], 4);
                float z = out[i][2] + dz;
                std::memcpy(rdram + m + 0x38u, &z, 4);
                const float t = factor(ids[i], true);
                if (t != 1.0f)
                    for (uint32_t r = 0; r < 3; ++r)
                        for (uint32_t c = 0; c < 3; ++c)
                        {
                            const uint32_t a = m + r * 0x10u + 4u * c;
                            float v;
                            std::memcpy(&v, rdram + a, 4);
                            v *= t;
                            std::memcpy(rdram + a, &v, 4);
                        }
            }
        }

        // [sa fork] peds of CJ's model that are not puppets (upstream's ghosts) dressed in a player's look (dressPed); g_mu
        struct Dressed
        {
            uint32_t ped = 0;
            Bones bones;
            uint32_t hier = 0, clump = 0, findAt = 0, holder = 0;
        };
        std::vector<Dressed> g_dressed;

        // CJ's own proportions (the local player's starting look); found again when his clump changes
        Bones g_selfBones;
        uint32_t g_selfHier = 0, g_selfClump = 0, g_selfFindAt = 0, g_selfHolder = 0;

        // the ped's hierarchy, looked up again when its clump changed (at most every 30 frames while not found).
        // [sa] The game rebuilds CJ (a barber, a clothes shop, coming back from the hospital) by freeing his clump and making a
        // new one, which the allocator often puts at the same address: the clump pointer alone does not show the change, and
        // the old hierarchy (freed) kept the proportions while the new one went unscaled. So the word found pointing at the
        // clump must still point at it, with the same hierarchy beside it.
        void resolveHierarchy(uint32_t ped, uint32_t &clump, uint32_t &hier, uint32_t &findAt, uint32_t &holder)
        {
            const uint32_t c = r32(ped + 0x18u);
            const bool same = c == clump && (!hier || (inRam(holder) && r32(holder) == c && r32(holder + 0x40u) == hier && isHierarchy(hier)));
            if (same && (hier || g_frame < findAt))
                return;
            clump = c;
            holder = 0;
            hier = inRam(c) ? findHierarchy(c, &holder) : 0;
            findAt = g_frame + 30;
        }

        PS2_GUEST_CC void hanimHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t h = GPR_U32(ctx, 4) & sa_guest::kKsegMask;
            const uint32_t ra = GPR_U32(ctx, 31);
            g_origHAnim(rdram, ctx, runtime);
            if (g_checkpointUnwind || ctx->pc != ra)
                return;
            std::lock_guard<std::mutex> lock(g_mu);
            for (Puppet &p : g_puppets)
                if (p.hier == h && !p.bones.empty())
                    applyBones(rdram, h, p.bones), ++p.scaled;
            if (h == g_selfHier && !g_selfBones.empty())
                applyBones(rdram, h, g_selfBones);
            for (Dressed &d : g_dressed) // [sa fork] upstream's ghosts in a player's look
                if (d.hier == h && !d.bones.empty())
                    applyBones(rdram, h, d.bones);
        }

        struct Preset
        {
            const char *name;
            Bones bones;
        };
        // HAnim node ids (SA): 2 spine, 3 spine1, 4 neck, 5 head, 21/31 clavicles, 22/32 upper arms, 23/33 forearms, 24/34
        // hands, 41/51 thighs, 42/52 calves, 43/53 feet. A node's length factor scales its offset from its parent (calf: thigh
        // length, foot: shin length, head: neck length).
        const std::vector<Preset> &presets()
        {
            static const std::vector<Preset> p = {
                {"normal", {}},
                {"buff", {{21, {1.1f, 1.0f}}, {31, {1.1f, 1.0f}}, {22, {1.0f, 1.25f}}, {32, {1.0f, 1.25f}}, {23, {1.0f, 1.15f}}, {33, {1.0f, 1.15f}}, {3, {1.0f, 1.1f}}}},
                {"weak", {{22, {1.0f, 0.8f}}, {32, {1.0f, 0.8f}}, {23, {1.0f, 0.8f}}, {33, {1.0f, 0.8f}}, {41, {1.0f, 0.85f}}, {51, {1.0f, 0.85f}}, {42, {1.0f, 0.85f}}, {52, {1.0f, 0.85f}}, {3, {1.0f, 0.9f}}}},
                {"shortneck", {{4, {0.7f, 1.0f}}, {5, {0.6f, 1.0f}}}},
                {"giraffe", {{4, {1.7f, 1.0f}}, {5, {1.7f, 1.0f}}}},
                {"elongated", {{3, {1.25f, 0.9f}}, {4, {1.25f, 0.9f}}, {42, {1.25f, 0.9f}}, {52, {1.25f, 0.9f}}, {43, {1.25f, 1.0f}}, {53, {1.25f, 1.0f}}, {23, {1.2f, 0.9f}}, {33, {1.2f, 0.9f}}}},
                {"stubby", {{42, {0.7f, 1.1f}}, {52, {0.7f, 1.1f}}, {43, {0.7f, 1.0f}}, {53, {0.7f, 1.0f}}, {23, {0.75f, 1.1f}}, {33, {0.75f, 1.1f}}, {24, {0.8f, 1.0f}}, {34, {0.8f, 1.0f}}}},
                {"bighead", {{5, {1.0f, 1.5f}}}},
                {"pinhead", {{5, {1.0f, 0.6f}}}},
                {"gorilla", {{23, {1.3f, 1.2f}}, {33, {1.3f, 1.2f}}, {24, {1.3f, 1.2f}}, {34, {1.3f, 1.2f}}, {22, {1.0f, 1.25f}}, {32, {1.0f, 1.25f}}, {42, {0.85f, 1.0f}}, {52, {0.85f, 1.0f}}}},
            };
            return p;
        }

        // back up after dying here: health, then the game's own reset of a player ped on respawn (state, collision, flags)
        void reviveHere(Puppet &p, uint32_t ped)
        {
            wf(ped + kPedHealth, p.th);
            gtasa::trainer::postGuest([ped](uint32_t, uint32_t, int stage) {
                gtasa::trainer::GuestStep gs;
                if (stage == 0 && inRam(ped))
                {
                    gs.done = false;
                    gs.addr = kFnPlayerSetInitialState;
                    gs.a[0] = ped;
                }
                return gs;
            });
        }

        // its player's health and armour (online co-op), after its update so the game's own damage here never shows: the owner's
        // game is the one that counts. Alive there and dead here (a hit, a fall): it gets up again. Dead there: the game's death
        // (KILL_CHAR), once, and it stays down until its player has health again.
        void followHealth(Puppet &p, uint32_t ped)
        {
            if (!p.hasHealth || !inRam(ped))
                return;
            const float cur = rf(ped + kPedHealth);
            const uint32_t state = r32(ped + kPedState);
            const bool down = cur <= 0.0f || state == kPedStateDie || state == kPedStateDead;
            if (p.th > 0.0f)
            {
                if (down)
                {
                    if (g_frame < p.reviveAt)
                        return;
                    p.reviveAt = g_frame + 30; // a second, then again if it did not take
                    ++p.revives;
                    p.clump = 0; // [sa] its proportions: the hierarchy looked up again
                    p.phoneOn = false; // [sa] dying dropped the phone
                    reviveHere(p, ped);
                }
                if (rf(ped + kPedMaxHealth) < p.th)
                    wf(ped + kPedMaxHealth, p.th);
                wf(ped + kPedHealth, p.th), wf(ped + kPedArmour, p.ta);
                p.killAt = 0;
                return;
            }
            wf(ped + kPedArmour, 0.0f);
            if (down || g_frame < p.killAt)
                return;
            p.killAt = g_frame + 60; // KILL_CHAR runs from the script queue: not again for two seconds
            ++p.kills;
            wf(ped + kPedHealth, 0.0f);
            if (const uint32_t h = pedHandle(ped))
            {
                // [sa] its weapons first (REMOVE_ALL_CHAR_WEAPONS): what it held is only a copy of its player's, never a pickup to
                // leave behind; it is given them again once it is back up (gearFrame)
                if (p.hasGear)
                    gtasa::script::call(0x048F, {gtasa::script::Arg::integer((int32_t)h)}, [](const gtasa::script::Result &) {});
                gtasa::script::call(0x0321, {gtasa::script::Arg::integer((int32_t)h)}, [](const gtasa::script::Result &) {}); // KILL_CHAR
            }
        }

        // CPlayerPed::ProcessControl: a puppet runs with its own CPlayerInfo in Players[1] and its own pad in Pads[1]
        PS2_GUEST_CC void processHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t ped = GPR_U32(ctx, 4) & sa_guest::kKsegMask;
            Puppet *p = nullptr;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                for (Puppet &q : g_puppets)
                    if (q.ped == ped)
                        p = &q;
            }
            if (!p && !g_checkpointUnwind && ped == r32(::gtasa::addr::kPlayersPed))
                rideAlong(rdram, ped);
            if (!p || g_checkpointUnwind)
                return g_origProcess(rdram, ctx, runtime);
            {
                rmWatch(rdram, ped, "before its ProcessControl");
                Swap swap(rdram, *p, true);
                // the whole update runs with the puppet's state swapped in: no EE checkpoint may cut it short (the scheduler
                // would resume the rest later, after the swap back) - core::hook::CheckpointDefer, as the foliage and LOS hooks do
                const uint32_t ra = GPR_U32(ctx, 31);
                core::hook::CheckpointDefer defer(&runtime->eeScheduler());
                g_origProcess(rdram, ctx, runtime);
                if (!g_checkpointUnwind && ctx->pc != ra)
                    core::hook::finishGuestCall(ra, rdram, ctx, runtime);
            }
            if (g_checkpointUnwind)
                g_unwound.fetch_add(1, std::memory_order_relaxed);
            rmWatch(rdram, ped, "after its ProcessControl");
            ++p->processed;
            hookVehicleClass(vehicleOf(ped));
            std::lock_guard<std::mutex> lock(g_mu);
            {
                const uint32_t v = vehicleOf(ped);
                const auto now = std::chrono::steady_clock::now();
                if ((v != 0) != p->wasInCar) // [sa] car radio: the game may have retuned or stopped this machine's radio for it
                    p->wasInCar = v != 0, g_lastCarChange.store(now.time_since_epoch().count(), std::memory_order_relaxed);
                if (p->proofVeh && v != p->proofVeh) // [sa] out of its copy: the copy's proofs back as they were
                    unprotect(*p);
                if (p->wantCar && !v && !p->carBusy && g_frame >= p->carRetryAt)
                    board((int)(p - g_puppets.data()));
                bool wrongCar = false;
                if (p->wantCar && v && !p->carBusy)
                {
                    if (p->car.driver)
                        wrongCar = (int16_t)(r32(v + 0x22u) & 0xFFFFu) != p->car.model || r32(v + kVehDriver) != ped;
                    else
                    {
                        const uint32_t dped = p->carIsMine ? r32(::gtasa::addr::kPlayersPed)
                                            : (p->carDriverPuppet >= 0 && p->carDriverPuppet < (int)g_puppets.size()
                                               ? g_puppets[(size_t)p->carDriverPuppet].ped : 0u);
                        const uint32_t dveh = vehicleOf(dped);
                        wrongCar = r32(v + kVehDriver) == ped || (dveh && v != dveh);
                    }
                }
                if (wrongCar)
                {
                    if (now >= p->warpRetryAt)
                        warpOut(*p, p->car.pos[0], p->car.pos[1], p->car.pos[2] + 1.0f);
                }
                else if (!p->wantCar && v)
                {
                    const uint32_t va = posAddr(v);
                    const float vx = rf(va), vy = rf(va + 4), vz = rf(va + 8);
                    const float tx = p->hasTarget ? p->tx : vx, ty = p->hasTarget ? p->ty : vy, tz = p->hasTarget ? p->tz : vz;
                    const float dx = tx - vx, dy = ty - vy, dz = tz - vz;
                    const bool farAway = p->hasTarget && (dx * dx + dy * dy + dz * dz > 64.0f);
                    if (!p->outWaiting)
                        p->outWaiting = true, p->outSince = now;
                    if ((isRcVehicle(v) || farAway || now - p->outSince > std::chrono::milliseconds(2000)) && now >= p->warpRetryAt)
                        warpOut(*p, tx, ty, tz + 0.5f);
                }
                else if (!v)
                    p->outWaiting = false;
            }
            if (!p->bones.empty())
                resolveHierarchy(ped, p->clump, p->hier, p->findAt, p->holder);
            // [sa] interiors: the puppet carries its player's area, so it shows only where this game is in the same interior (inside a
            // shop together, both see each other). A player in another interior stands at that interior's spot, often high above the
            // map or out at its edge, where this game has no floor: the puppet is held there, at rest, until its player comes out.
            const uint8_t here = (uint8_t)(r32(::gtasa::addr::kCurrArea) & 0xFFu);
            if (inRam(ped + kEntityArea))
                const_cast<uint8_t *>(ram())[ped + kEntityArea] = p->area;
            if (const uint32_t pv = vehicleOf(ped); pv && pv == p->carVeh && p->car.driver && inRam(pv + kEntityArea))
                const_cast<uint8_t *>(ram())[pv + kEntityArea] = p->area;
            if (p->hasTarget && !vehicleOf(ped) && p->area != here)
            {
                const uint32_t pa = posAddr(ped);
                wf(pa, p->tx), wf(pa + 4, p->ty), wf(pa + 8, p->tz), ++p->heldAway;
                wf(ped + kMoveSpeed, 0.0f), wf(ped + kMoveSpeed + 4, 0.0f), wf(ped + kMoveSpeed + 8, 0.0f);
                followHealth(*p, ped);
                return;
            }
            // on foot, pulled toward where its player is: far off (a teleport, a lost packet run) at once, else a tenth of the
            // way each frame so the walk animation the input drives stays in step
            // [sa] not while its player sits in a vehicle: the last place it was sent to is in the seat, and pulled there before it
            // was put in the car, the car's collision pushed it up onto the roof ("people on top of cars")
            const bool byPlace = p->wantCar && !p->car.driver && !p->carIsMine && p->carDriverPuppet < 0; // a story ride (applyRemotes)
            if (p->hasTarget && !vehicleOf(ped) && (!p->wantCar || (byPlace && !carNear(p->car.model, p->car.pos))))
            {
                const uint32_t pa = posAddr(ped);
                const float dx = p->tx - rf(pa), dy = p->ty - rf(pa + 4), dz = p->tz - rf(pa + 8);
                const float d2 = dx * dx + dy * dy + dz * dz;
                // where no world collision is loaded near the puppet (its player far off, or this machine in a cutscene) the
                // game lets it fall: it sinks under its target and its fall speed builds up to terminal. Carried into a snap or
                // onto ground that streams in later, that speed lands as a lethal fall (fn_001958B0, weapon 54) and the puppet
                // lies dead while its player is fine. Its height comes from its player: never let it sink under the target,
                // and a snap starts it at rest.
                if (d2 > 9.0f)
                {
                    wf(pa, p->tx), wf(pa + 4, p->ty), wf(pa + 8, p->tz), ++p->snaps;
                    wf(ped + kMoveSpeed, 0.0f), wf(ped + kMoveSpeed + 4, 0.0f), wf(ped + kMoveSpeed + 8, 0.0f);
                }
                else
                {
                    if (d2 > 0.04f)
                        wf(pa, rf(pa) + 0.1f * dx), wf(pa + 4, rf(pa + 4) + 0.1f * dy);
                    if (dz > 0.25f && rf(ped + kMoveSpeed + 8) < 0.0f) // under its player: it is not falling, whatever it stands on here
                        wf(ped + kMoveSpeed + 8, 0.0f);
                    if (dz > 1.0f)
                        wf(pa + 8, p->tz), ++p->sinks;
                }
            }
            followHealth(*p, ped);
        }
        uint32_t r32(uint32_t a) { return sa_guest::load<uint32_t>(ram(), a, sa_guest::inSpan(a, 4)); }
        float rf(uint32_t a) { return sa_guest::asFloat(r32(a)); }
        void wf(uint32_t a, float v)
        {
            if (!ram() || !sa_guest::inSpan(a, 4))
                return;
            std::memcpy(const_cast<uint8_t *>(ram()) + a, &v, 4);
        }
        bool inRam(uint32_t a) { return a >= ::gtasa::addr::kGuestRamLow && a < PS2_RAM_SIZE - 0x100u; }
        uint32_t vehicleOf(uint32_t ped)
        {
            if (!inRam(ped) || !(r32(ped + kPedFlags) & kPedInVehicle))
                return 0;
            const uint32_t v = r32(ped + kPedVehicle);
            return inRam(v) ? v : 0u;
        }

        // the entity's position: its matrix +0x30, else the CPlaceable's own +4
        uint32_t posAddr(uint32_t e)
        {
            const uint32_t m = r32(e + 0x14u);
            return inRam(m) ? m + 0x30u : e + 4u;
        }

        bool spawnImpl(float x, float y, float z, std::function<void(int, uint32_t)> done)
        {
            return gtasa::trainer::postGuest([=](uint32_t, uint32_t v0, int stage) {
                static uint32_t ped = 0;
                gtasa::trainer::GuestStep gs;
                switch (stage)
                {
                case 0:
                    gs.done = false;
                    gs.addr = kFnNew;
                    gs.a[0] = kPlayerPedSize;
                    return gs;
                case 1:
                    if (!inRam(v0))
                    {
                        done(-1, 0);
                        return gs;
                    }
                    ped = v0;
                    gs.done = false;
                    gs.addr = kFnPlayerPedCtor;
                    gs.a[0] = ped;
                    gs.a[1] = 1u;
                    return gs;
                case 2:
                    // GSC-14d: created by a script (2, as CREATE_CHAR's peds), not by the game (1): the game's own clean-ups of
                    // random peds (e.g. the nearby-peds sweep at 0x1A5CD0 while a player drives an RC car, CPopulation) flagged
                    // puppets bRemoveFromWorld and freed them while the puppet code still held them (pos 0,0,0, then 0x461d10)
                    gs.done = false;
                    gs.addr = kFnSetCharCreatedBy;
                    gs.a[0] = ped;
                    gs.a[1] = kCreatedByMission;
                    return gs;
                case 3:
                {
                    // m_nPedType = PLAYER2, as SetupPlayerPed does for index 1: the player tasks then read Pads[1]
                    // (CPed::GetPadFromPlayer), which the hook fills with the puppet's own pad
                    const uint32_t one = 1u;
                    std::memcpy(const_cast<uint8_t *>(ram()) + ped + kPedType, &one, 4);
                    const uint32_t p = posAddr(ped);
                    wf(p, x);
                    wf(p + 4, y);
                    wf(p + 8, z);
                    gs.done = false;
                    gs.addr = kFnWorldAdd;
                    gs.a[0] = ped;
                    return gs;
                }
                default:
                {
                    size_t n;
                    {
                        std::lock_guard<std::mutex> lock(g_mu);
                        Puppet q;
                        q.ped = ped;
                        std::memcpy(q.info, ram() + kPlayers1, kPlayerInfoSize); // Players[1] as the constructor left it
                        std::memset(q.info, 0, 4);
                        g_puppets.push_back(q);
                        n = g_puppets.size() - 1;
                    }
                    done((int)n, ped);
                    return gs;
                }
                }
            });
        }

        // FREEZEA (sa_lookgate.h): no CClothes::RebuildPlayer while a cutscene has CUTSCENE.NM loaded. Each look job asks when it would
        // call the game; one that may not run ends there, kept here (the latest per player) until drainLooks posts it again.
        std::mutex g_lookMu;
        sa_lookgate::Pending g_heldLooks;
        std::atomic<uint32_t> g_looksHeld{0};
        bool rebuildMayRunNow()
        {
            const bool menuUp = inRam(::gtasa::addr::kMenuActive) && g_ram[::gtasa::addr::kMenuActive] != 0;
            return sa_lookgate::rebuildMayRun(sa_overlays::sceneName(), menuUp);
        }
        // key: -1 the local CJ's look, -2 its character, else the puppet's ped; done runs when the look is finally applied (or with
        // false when a newer one for the same key replaces it)
        void holdLook(int64_t key, std::function<void()> again, std::function<void(bool)> done, const char *what)
        {
            std::function<void()> cancel;
            if (done)
                cancel = [done] { done(false); };
            std::function<void()> replaced;
            size_t waiting = 0;
            {
                std::lock_guard<std::mutex> lock(g_lookMu);
                replaced = g_heldLooks.put(key, std::move(again), std::move(cancel));
                waiting = g_heldLooks.size();
            }
            if (replaced)
                replaced();
            std::fprintf(stderr, "[puppet] %s held back while %s is loaded (%zu waiting, #%u)\n", what, sa_overlays::sceneName().c_str(), waiting,
                         g_looksHeld.fetch_add(1, std::memory_order_relaxed) + 1);
        }
        // a trainer frame callback (game thread, before the job queue): the held-back looks posted again once a rebuild may run
        void drainLooks()
        {
            std::vector<std::function<void()>> again;
            {
                std::lock_guard<std::mutex> lock(g_lookMu);
                if (g_heldLooks.empty() || !rebuildMayRunNow())
                    return;
                again = g_heldLooks.take();
            }
            std::fprintf(stderr, "[puppet] %zu held-back look(s) posted again\n", again.size());
            for (auto &f : again)
                f();
        }

        // [sa] the local CJ's look or character asked for while he is in a vehicle or not in the world yet (a session started
        // in a car, a loading screen): kept (the latest one) and posted again once he is on foot. Before, it was dropped, and the
        // co-op profile's next save wrote the old look over the saved one: the character was lost on the next join.
        std::function<void()> g_selfParked;
        std::function<void(bool)> g_selfParkedDone;
        uint32_t g_selfParkCheckAt = 0;
        void parkSelf(std::function<void()> again, std::function<void(bool)> done)
        {
            std::function<void(bool)> replaced;
            {
                std::lock_guard<std::mutex> lock(g_lookMu);
                replaced = std::move(g_selfParkedDone);
                g_selfParked = std::move(again), g_selfParkedDone = std::move(done);
            }
            if (replaced)
                replaced(false);
            std::fprintf(stderr, "[puppet] own look waits until CJ is on foot\n");
        }
        void retryParkedSelf() // trainer frame callback (game thread)
        {
            if (g_frame < g_selfParkCheckAt)
                return;
            g_selfParkCheckAt = g_frame + 15;
            const uint32_t cj = r32(::gtasa::addr::kPlayersPed);
            if (!inRam(cj) || vehicleOf(cj) || !inRam(r32(::gtasa::addr::kPlayersPed + kInfoClothesDesc)))
                return;
            std::function<void()> again;
            {
                std::lock_guard<std::mutex> lock(g_lookMu);
                again = std::move(g_selfParked);
                g_selfParked = nullptr, g_selfParkedDone = nullptr;
            }
            if (again)
                again();
        }

        // ---- [sa] what other players hold, their blips, the hospital step aside (online co-op) -------------------------------
        int weaponModelOf(int type) { return gtasa::trainer::weaponModel(type); }
        constexpr uint32_t kWeaponAmmo = 0xCu;  // CWeapon total ammo (sa_coopprofile.cpp)
        constexpr int32_t kPuppetAmmo = 9999;   // its player's game counts the shots; here it never runs dry
        constexpr uint16_t kOpUsePhone = 0x0729; // TASK_USE_MOBILE_PHONE (char, bool)
        constexpr uint16_t kOpAddBlipForChar = 0x0187, kOpRemoveBlip = 0x0164, kOpBlipColour = 0x0165, kOpBlipExists = 0x075C;
        constexpr int32_t kBlipGreen = 1;        // CHANGE_BLIP_COLOUR: 0 red, 1 green, 2 blue, 3 white, 4 yellow ...

        // the slot holding a weapon type (fists: slot 0); -1 when the ped does not have it (or a gun of it with no ammo left)
        int weaponSlotOf(uint32_t ped, int type)
        {
            for (int i = 0; i < kWeaponSlots; ++i)
            {
                const uint32_t w = ped + kPedWeapons + (uint32_t)i * kWeaponSize;
                const bool usesAmmo = type >= 16 && type <= 43; // thrown, guns, the spray can, the extinguisher, the camera
                if ((int)r32(w) == type && (!usesAmmo || (int32_t)r32(w + kWeaponAmmo) > 0))
                    return i;
            }
            return type == 0 ? 0 : -1;
        }

        // the weapon in the puppet's hand made its player's: given first if it does not have it (its model loaded), then held.
        // g_mu held; what it asks of the game goes into `later`, run once g_mu is let go (a call can answer at once).
        using Later = std::vector<std::function<void()>>;
        void followWeapon(Puppet &p, Later &later)
        {
            if (!p.hasGear || p.gearBusy || g_frame < p.gearRetryAt || !inRam(p.ped) || pedDown(p.ped) || vehicleOf(p.ped))
                return;
            const int want = p.wantWeapon;
            if (currentWeapon(p.ped) == want)
                return;
            const uint32_t ped = p.ped;
            const int slot = weaponSlotOf(ped, want);
            const int model = slot < 0 ? weaponModelOf(want) : 0;
            p.gearBusy = true;
            p.gearRetryAt = g_frame + 30; // a second before another try if this one did not take
            if (slot < 0)
                ++p.gives;
            else
                ++p.switches;
            auto job = [ped, want, slot, model](uint32_t, uint32_t, int stage) {
                gtasa::trainer::GuestStep gs;
                // stages: 0 request the model, 1 load it, 2 give the weapon (only when it does not have it), 3 hold it, 4 done
                int st = stage;
                if (slot >= 0)
                    st += 3;
                else if (!model)
                    st += 2;
                auto finish = [ped]() {
                    std::lock_guard<std::mutex> lock(g_mu);
                    for (Puppet &q : g_puppets)
                        if (q.ped == ped)
                        {
                            q.gearBusy = false;
                            // a player ped holds the slot its player data chose (as `puppet give`): its own player info
                            const int s = weaponSlotOf(ped, q.wantWeapon);
                            if (s >= 0)
                                q.info[kInfoChosenSlot] = (uint8_t)s;
                        }
                };
                if (!inRam(ped))
                {
                    finish();
                    return gs;
                }
                gs.done = false;
                switch (st)
                {
                case 0:
                    gs.addr = ::gtasa::addr::kFnRequestModel, gs.a[0] = (uint32_t)model, gs.a[1] = 8u;
                    return gs;
                case 1:
                    gs.addr = ::gtasa::addr::kFnLoadAllRequestedModels, gs.a[0] = 0;
                    return gs;
                case 2:
                    gs.addr = ::gtasa::addr::kFnGiveWeapon, gs.a[0] = ped, gs.a[1] = (uint32_t)want, gs.a[2] = (uint32_t)kPuppetAmmo, gs.a[3] = 0;
                    return gs;
                case 3:
                    if (want != 0 && weaponSlotOf(ped, want) < 0) // not given (the model did not load): try again later
                        break;
                    {
                        std::lock_guard<std::mutex> lock(g_mu);
                        const int s = weaponSlotOf(ped, want);
                        for (Puppet &q : g_puppets)
                            if (q.ped == ped && s >= 0)
                                q.info[kInfoChosenSlot] = (uint8_t)s;
                    }
                    gs.addr = ::gtasa::addr::kFnSetCurrentWeapon, gs.a[0] = ped, gs.a[1] = (uint32_t)want;
                    return gs;
                default:
                    break;
                }
                gs.done = true;
                finish();
                return gs;
            };
            later.push_back([job, ped] {
                if (!gtasa::trainer::postGuest(job))
                {
                    std::lock_guard<std::mutex> lock(g_mu);
                    for (Puppet &q : g_puppets)
                        if (q.ped == ped)
                            q.gearBusy = false;
                }
            });
        }

        // the phone: the game's own task, given and taken back as its player's script did (g_mu held)
        void followPhone(Puppet &p, Later &later)
        {
            if (!p.hasGear || p.phoneBusy || p.wantPhone == p.phoneOn || g_frame < p.phoneRetryAt || !inRam(p.ped))
                return;
            if (p.wantPhone && pedDown(p.ped))
                return;
            const uint32_t h = pedHandle(p.ped), ped = p.ped;
            if (!h)
                return;
            const bool want = p.wantPhone;
            p.phoneBusy = true;
            p.phoneRetryAt = g_frame + 60;
            auto answer = [ped, want](const gtasa::script::Result &r) {
                std::lock_guard<std::mutex> lock(g_mu);
                for (Puppet &q : g_puppets)
                    if (q.ped == ped)
                    {
                        q.phoneBusy = false;
                        if (r.ok)
                            q.phoneOn = want;
                    }
            };
            later.push_back([h, want, answer] {
                if (!gtasa::script::call(kOpUsePhone, {gtasa::script::Arg::integer((int32_t)h), gtasa::script::Arg::integer(want ? 1 : 0)}, answer))
                    answer(gtasa::script::Result{});
            });
        }

        // the blip: added while its player is in the game (green), removed when they leave; checked now and then, since the game
        // can drop a blip on its own (g_mu held)
        void followBlip(Puppet &p, Later &later)
        {
            if (p.blipBusy || g_frame < p.blipCheckAt)
                return;
            p.blipCheckAt = g_frame + 30;
            const uint32_t ped = p.ped;
            if (p.wantBlip && !p.blip)
            {
                const uint32_t h = inRam(ped) ? pedHandle(ped) : 0u;
                if (!h)
                    return;
                p.blipBusy = true;
                ++p.blips;
                auto added = [ped](const gtasa::script::Result &r) {
                    const int32_t b = r.ok && !r.out.empty() ? r.out[0].asInt() : 0;
                    bool keep = false;
                    {
                        std::lock_guard<std::mutex> lock(g_mu);
                        for (Puppet &q : g_puppets)
                            if (q.ped == ped)
                            {
                                q.blipBusy = false;
                                keep = q.wantBlip; // its player may have left while it was being added
                                q.blip = keep ? b : 0;
                            }
                    }
                    if (b && keep)
                        gtasa::script::call(kOpBlipColour, {gtasa::script::Arg::integer(b), gtasa::script::Arg::integer(kBlipGreen)}, [](const gtasa::script::Result &) {});
                    else if (b)
                        gtasa::script::call(kOpRemoveBlip, {gtasa::script::Arg::integer(b)}, [](const gtasa::script::Result &) {});
                };
                later.push_back([h, added] {
                    if (!gtasa::script::call(kOpAddBlipForChar, {gtasa::script::Arg::integer((int32_t)h), gtasa::script::Arg::out()}, added))
                        added(gtasa::script::Result{});
                });
            }
            else if (!p.wantBlip && p.blip)
            {
                const int32_t b = p.blip;
                p.blip = 0;
                later.push_back([b] { gtasa::script::call(kOpRemoveBlip, {gtasa::script::Arg::integer(b)}, [](const gtasa::script::Result &) {}); });
            }
            else if (p.blip && (g_frame / 30u) % 4u == 0u) // about every 4 s: still there?
            {
                p.blipBusy = true;
                const int32_t b = p.blip;
                auto checked = [ped, b](const gtasa::script::Result &r) {
                    std::lock_guard<std::mutex> lock(g_mu);
                    for (Puppet &q : g_puppets)
                        if (q.ped == ped)
                        {
                            q.blipBusy = false;
                            if (r.ok && r.cond == 0 && q.blip == b)
                                q.blip = 0; // gone: added again next time
                        }
                };
                later.push_back([b, checked] {
                    if (!gtasa::script::call(kOpBlipExists, {gtasa::script::Arg::integer(b)}, checked))
                        checked(gtasa::script::Result{});
                });
            }
        }

        // back from the hospital with another player's puppet on the same spot: a step aside, a different way for each seat (each
        // game moves only its own CJ, so two CJs who respawn together end up apart on every screen). Game thread.
        void respawnStepAside()
        {
            const int seat = g_respawnSlot.load();
            if (!g_respawnCheckAt || g_frame < g_respawnCheckAt)
                return;
            g_respawnCheckAt = 0;
            const uint32_t cj = r32(::gtasa::addr::kPlayersPed);
            if (seat < 0 || !inRam(cj) || vehicleOf(cj) || pedDown(cj))
                return;
            const uint32_t pa = posAddr(cj);
            const float x = rf(pa), y = rf(pa + 4), z = rf(pa + 8);
            bool crowded = false;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                for (const Puppet &q : g_puppets)
                {
                    if (!inRam(q.ped) || vehicleOf(q.ped) || !q.hasTarget)
                        continue;
                    const uint32_t qa = posAddr(q.ped);
                    const float dx = rf(qa) - x, dy = rf(qa + 4) - y, dz = rf(qa + 8) - z;
                    // the puppet where it stands here, or where its player says it is (it may not have been pulled there yet)
                    const float tx = q.tx - x, ty = q.ty - y, tz = q.tz - z;
                    if ((dx * dx + dy * dy < 9.0f && std::fabs(dz) < 2.5f) || (tx * tx + ty * ty < 9.0f && std::fabs(tz) < 2.5f))
                        crowded = true;
                }
            }
            if (!crowded)
                return;
            // seat 0..7 around a circle (the host one way, player 2 the opposite, ...): 1.6 m out, at least 1.2 m between any two
            static const float kAngle[8] = {0.0f, 180.0f, 90.0f, 270.0f, 45.0f, 225.0f, 135.0f, 315.0f};
            const float a = kAngle[seat & 7] * 3.14159265f / 180.0f, r = 1.6f;
            wf(pa, x + r * std::cos(a)), wf(pa + 4, y + r * std::sin(a));
            wf(cj + kMoveSpeed, 0.0f), wf(cj + kMoveSpeed + 4, 0.0f);
            g_respawnMoves.fetch_add(1);
            std::fprintf(stderr, "[puppet] back from the hospital next to another player: stepped aside (seat %d)\n", seat);
        }

        void gearFrame() // trainer frame callback (game thread)
        {
            retryParkedSelf();
            respawnStepAside();
            Later later;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                for (auto it = g_dressed.begin(); it != g_dressed.end();) // [sa fork] ghosts in a player's look: their hierarchy
                {
                    if (!inRam(it->ped) || r16(it->ped + 0x22u) != 0 || !pedHandle(it->ped))
                    {
                        it = g_dressed.erase(it);
                        continue;
                    }
                    resolveHierarchy(it->ped, it->clump, it->hier, it->findAt, it->holder);
                    ++it;
                }
                for (Puppet &p : g_puppets)
                {
                    followWeapon(p, later);
                    followPhone(p, later);
                    followBlip(p, later);
                }
            }
            for (auto &f : later)
                f();
        }

        bool rebuildPuppet(int idx, std::function<void(uint8_t *clothes)> edit, std::function<void(bool)> done);
        // a held-back puppet look, by ped (indices move when a puppet leaves); its clothes are already in Puppet::clothes
        void repostPuppet(uint32_t ped, std::function<void(bool)> done)
        {
            int idx = -1;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                for (size_t i = 0; i < g_puppets.size(); ++i)
                    if (g_puppets[i].ped == ped)
                        idx = (int)i;
            }
            if (idx < 0 || !rebuildPuppet(idx, nullptr, done))
                if (done)
                    done(false);
        }

        // CClothes::RebuildPlayer for a puppet: its clothes description (edited by `edit` on the game thread first) in the
        // Players[1] desc its player data points at, its info in that slot, the fat / muscle stats set to its own for the call
        bool rebuildPuppet(int idx, std::function<void(uint8_t *clothes)> edit, std::function<void(bool)> done)
        {
            return gtasa::trainer::postGuest([=](uint32_t, uint32_t, int stage) {
                gtasa::trainer::GuestStep gs;
                uint8_t *rd = g_ram;
                std::lock_guard<std::mutex> lock(g_mu);
                static uint8_t saveInfo[kPlayerInfoSize];
                static uint32_t saveStats[2];
                if (idx < 0 || idx >= (int)g_puppets.size())
                {
                    if (done)
                        done(false);
                    return gs;
                }
                Puppet &q = g_puppets[idx];
                uint32_t desc = 0;
                std::memcpy(&desc, q.info + kInfoClothesDesc, 4);
                if (stage == 0)
                {
                    if (!inRam(desc))
                    {
                        if (done)
                            done(false);
                        return gs;
                    }
                    if (!q.clothesSet)
                    {
                        uint32_t cj = 0;
                        std::memcpy(&cj, rd + ::gtasa::addr::kPlayersPed + kInfoClothesDesc, 4);
                        if (inRam(cj))
                            std::memcpy(q.clothes, rd + cj, kClothesDescSize);
                        q.clothesSet = true;
                    }
                    if (edit)
                        edit(q.clothes);
                    if (!rebuildMayRunNow())
                    {
                        const uint32_t ped = q.ped;
                        holdLook(ped, [ped, done] { repostPuppet(ped, done); }, done, "puppet look");
                        return gs;
                    }
                    std::memcpy(rd + desc, q.clothes, kClothesDescSize);
                    std::memcpy(saveStats, rd + kStatFat, 4);
                    std::memcpy(saveStats + 1, rd + kStatMuscle, 4);
                    std::memcpy(rd + kStatFat, rd + desc + 0x70u, 4);
                    std::memcpy(rd + kStatMuscle, rd + desc + 0x74u, 4);
                    std::memcpy(saveInfo, rd + kPlayers1, kPlayerInfoSize);
                    std::memcpy(rd + kPlayers1, q.info, kPlayerInfoSize);
                    std::memcpy(rd + kPlayers1, &q.ped, 4);
                    gs.done = false;
                    gs.addr = kFnRebuildPlayer;
                    gs.a[0] = q.ped, gs.a[1] = 0;
                    return gs;
                }
                std::memcpy(q.info, rd + kPlayers1, kPlayerInfoSize);
                std::memcpy(rd + kPlayers1, saveInfo, kPlayerInfoSize);
                std::memcpy(rd + kStatFat, saveStats, 4);
                std::memcpy(rd + kStatMuscle, saveStats + 1, 4);
                q.clump = 0; // a new clump: its hierarchy is looked up again
                if (done)
                    done(true);
                return gs;
            });
        }

        const Preset *findPreset(const char *name)
        {
            for (const Preset &pr : presets())
                if (name && !std::strcmp(pr.name, name))
                    return &pr;
            return nullptr;
        }

        std::mutex g_localMu;
        LocalState g_local;
        uint16_t g_pressed = 0; // buttons held in a frame sampled since the last takePressedButtons (g_localMu)
        std::atomic<int> g_selfCharacter{0};
        void sampleLocal(uint8_t *rd)
        {
            const uint32_t cj = r32(::gtasa::addr::kPlayersPed);
            if (!inRam(cj))
                return;
            LocalState st;
            st.valid = true;
            const uint32_t pa = posAddr(cj);
            st.x = rf(pa), st.y = rf(pa + 4), st.z = rf(pa + 8);
            st.area = (uint8_t)(r32(::gtasa::addr::kCurrArea) & 0xFFu);
            int16_t pad[24];
            std::memcpy(pad, rd + ::gtasa::addr::kPad0, sizeof pad);
            st.in.lx = pad[0], st.in.ly = pad[1], st.in.rx = pad[2], st.in.ry = pad[3];
            const struct { int word; uint16_t bit; } map[] = {{16, kCross}, {14, kSquare}, {17, kCircle}, {15, kTriangle},
                                                               {4, kL1}, {6, kR1}, {5, kL2}, {7, kR2}, {18, kL3}};
            for (auto &m : map)
                if (pad[m.word] > 0)
                    st.in.buttons |= m.bit;
            st.in.cam = std::atan2(rf(::gtasa::addr::kCameraMatrix + 0x14u), rf(::gtasa::addr::kCameraMatrix + 0x10u));
            const uint32_t veh = vehicleOf(cj);
            st.inVehicle = inRam(veh);
            if (st.inVehicle)
            {
                NetCar &c = st.car;
                c.model = (int16_t)(r32(veh + 0x22u) & 0xFFFFu);
                std::memcpy(c.colours, rd + veh + kVehColours, 4);
                const uint32_t m = r32(veh + 0x14u);
                if (inRam(m))
                    for (int k = 0; k < 9; ++k)
                        c.rot[k] = rf(m + 0x10u * (uint32_t)(k / 3) + 4u * (uint32_t)(k % 3));
                const uint32_t pa = posAddr(veh);
                for (int k = 0; k < 3; ++k)
                    c.pos[k] = rf(pa + 4u * (uint32_t)k), c.move[k] = rf(veh + 0x44u + 4u * (uint32_t)k), c.turn[k] = rf(veh + 0x50u + 4u * (uint32_t)k);
                c.health = rf(veh + kVehHealth);
                if (hasDamageManager(veh)) // [sa] its visible damage, for the others' copies
                {
                    c.hasDamage = true;
                    std::memcpy(c.wheels, rd + veh + kDmgWheels, 4);
                    std::memcpy(c.doors, rd + veh + kDmgDoors, 6);
                    std::memcpy(&c.lights, rd + veh + kDmgLights, 4);
                    std::memcpy(&c.panels, rd + veh + kDmgPanels, 4);
                }
                const uint32_t driver = r32(veh + kVehDriver);
                c.driver = driver == cj;
                if (!c.driver)
                {
                    std::lock_guard<std::mutex> lock(g_mu);
                    for (size_t i = 0; i < g_puppets.size(); ++i)
                        if (g_puppets[i].ped == driver)
                            c.driverPuppet = (int)i;
                }
            }
            st.health = rf(cj + kPedHealth), st.armour = rf(cj + kPedArmour);
            const uint32_t desc = r32(::gtasa::addr::kPlayersPed + kInfoClothesDesc);
            if (inRam(desc))
                std::memcpy(st.clothes, rd + desc, kClothesDescSize);
            std::memcpy(st.clothes + 0x70u, rd + kStatFat, 4); // the stats are what the next rebuild uses
            std::memcpy(st.clothes + 0x74u, rd + kStatMuscle, 4);
            st.character = g_selfCharacter.load();
            st.weapon = currentWeapon(cj);
            const bool down = pedDown(cj);
            if (const uint32_t since = g_phoneSince.load(); since && (down || g_frame - since > kPhoneMaxFrames))
                g_phoneSince.store(0);
            st.phone = g_phoneSince.load() != 0;
            // [sa] back from dying: his proportions are looked up again (the game may have rebuilt him), and a step aside is
            // checked for once he stands at the hospital
            if (g_selfDown && !down)
            {
                g_selfClump = 0;
                g_respawnCheckAt = g_frame + 20;
            }
            g_selfDown = down;
            st.at = st.car.at = std::chrono::steady_clock::now();
            {
                std::lock_guard<std::mutex> lock(g_localMu);
                g_local = st;
                g_pressed |= st.in.buttons;
            }
            std::lock_guard<std::mutex> lock(g_mu);
            if (!g_selfBones.empty())
                resolveHierarchy(cj, g_selfClump, g_selfHier, g_selfFindAt, g_selfHolder);
        }

    }

    const std::vector<Character> &characters()
    {
        // hair pairs from the disc's shopping.dat Haircuts (model, texture): a texture on a model it was not made for
        // freezes the clothes builder (highfade is a texture of model "head")
        static const std::vector<Character> c = {
            {"normal", "normal", nullptr, nullptr, -1.0f, -1.0f},
            {"buff", "buff", "flattop", "flattop", 50.0f, 900.0f},
            {"weak", "weak", "head", "bald", 0.0f, 0.0f},
            {"shortneck", "shortneck", "mohawk", "mohawk", 300.0f, 200.0f},
            {"giraffe", "giraffe", "highafro", "highafro", 100.0f, 100.0f},
            {"elongated", "elongated", "jheri", "jhericurl", 0.0f, 300.0f},
            {"stubby", "stubby", "cornrows", "cornrows", 500.0f, 200.0f},
            {"bighead", "bighead", "afro", "afro", 200.0f, 200.0f},
            {"pinhead", "pinhead", "groovecut", "groovecut", 100.0f, 400.0f},
            {"gorilla", "gorilla", "head", "baldbeard", 400.0f, 1000.0f},
        };
        return c;
    }
    int findCharacter(const std::string &name)
    {
        for (size_t i = 0; i < characters().size(); ++i)
            if (name == characters()[i].name)
                return (int)i;
        return -1;
    }

    bool localState(LocalState &out)
    {
        std::lock_guard<std::mutex> lock(g_localMu);
        out = g_local;
        return out.valid;
    }

    uint16_t takePressedButtons()
    {
        std::lock_guard<std::mutex> lock(g_localMu);
        const uint16_t b = g_pressed;
        g_pressed = 0;
        return b;
    }

    bool spawnAt(float x, float y, float z, std::function<void(int)> done)
    {
        return spawnImpl(x, y, z, [done](int n, uint32_t) { done(n); });
    }

    void setInput(int index, const NetInput &in)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (index < 0 || index >= (int)g_puppets.size())
            return;
        Input &i = g_puppets[index].in;
        i.lx = in.lx, i.ly = in.ly, i.rx = in.rx, i.ry = in.ry;
        i.cross = in.buttons & kCross, i.square = in.buttons & kSquare, i.circle = in.buttons & kCircle;
        i.triangle = in.buttons & kTriangle, i.l1 = in.buttons & kL1, i.r1 = in.buttons & kR1;
        i.l2 = in.buttons & kL2, i.r2 = in.buttons & kR2;
        i.l3 = in.buttons & kL3;
        i.cam = in.cam;
    }

    void setTarget(int index, float x, float y, float z)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (index < 0 || index >= (int)g_puppets.size())
            return;
        Puppet &p = g_puppets[index];
        p.tx = x, p.ty = y, p.tz = z, p.hasTarget = true;
    }

    void setArea(int index, uint8_t area)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (index >= 0 && index < (int)g_puppets.size())
            g_puppets[index].area = area;
    }

    void setHealth(int index, float health, float armour)
    {
        if (!std::isfinite(health) || !std::isfinite(armour))
            return;
        std::lock_guard<std::mutex> lock(g_mu);
        if (index < 0 || index >= (int)g_puppets.size())
            return;
        Puppet &p = g_puppets[index];
        p.th = std::clamp(health, 0.0f, 1000.0f), p.ta = std::clamp(armour, 0.0f, 1000.0f), p.hasHealth = true;
    }

    void setGear(int index, int weapon, bool phone)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (index < 0 || index >= (int)g_puppets.size())
            return;
        Puppet &p = g_puppets[(size_t)index];
        p.wantWeapon = weapon > 0 && weapon < 47 ? weapon : 0;
        p.wantPhone = phone;
        if (!p.hasGear)
            p.hasGear = true, p.gearRetryAt = p.phoneRetryAt = 0;
    }

    void setBlip(int index, bool on)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (index < 0 || index >= (int)g_puppets.size())
            return;
        Puppet &p = g_puppets[(size_t)index];
        if (p.wantBlip != on)
            p.wantBlip = on, p.blipCheckAt = 0;
    }

    void setRespawnSlot(int seat) { g_respawnSlot.store(seat); }

    void observeScript(uint32_t script)
    {
        // the command about to run: TASK_USE_MOBILE_PHONE (0729) given to CJ. Operands: the char (a global variable: $PLAYER_ACTOR
        // in the story scripts, or a local of a script that is not a mission: a mission's locals live elsewhere), then the flag
        constexpr uint32_t kOffIp = 0x14, kOffLocals = 0x3C, kOffIsMission = 0xDC;
        const uint8_t *rd = ram();
        if (!rd || !inRam(script))
            return;
        const uint32_t ip = r32(script + kOffIp);
        if (!inRam(ip) || (sa_guest::load<uint16_t>(rd, ip, sa_guest::inSpan(ip, 2)) & 0x7FFFu) != kOpUsePhone)
            return;
        uint32_t at = ip + 2;
        auto operand = [&](int32_t &v) {
            const uint8_t t = rd[at];
            const uint16_t u = sa_guest::load<uint16_t>(rd, at + 1, sa_guest::inSpan(at + 1, 2));
            switch (t)
            {
            case 1: v = (int32_t)sa_guest::load<uint32_t>(rd, at + 1, sa_guest::inSpan(at + 1, 4)), at += 5; return true; // int32
            case 2: v = (int32_t)r32(::gtasa::addr::kScriptSpace + u), at += 3; return true;                              // global
            case 3:                                                                                                           // local
                if (rd[script + kOffIsMission] || u >= 32)
                    return false;
                v = (int32_t)r32(script + kOffLocals + 4u * u), at += 3;
                return true;
            case 4: v = (int8_t)rd[at + 1], at += 2; return true;  // int8
            case 5: v = (int16_t)u, at += 3; return true;          // int16
            default: return false;
            }
        };
        int32_t who = 0, flag = 0;
        if (!operand(who) || !operand(flag))
            return;
        const uint32_t cj = r32(::gtasa::addr::kPlayersPed);
        if (!inRam(cj) || (uint32_t)who != pedHandle(cj))
            return;
        g_phoneSince.store(flag ? std::max<uint32_t>(g_frame, 1u) : 0u);
    }

    std::chrono::steady_clock::time_point lastCarChange()
    {
        return std::chrono::steady_clock::time_point(std::chrono::steady_clock::duration(g_lastCarChange.load(std::memory_order_relaxed)));
    }

#if SA_FORK_COOP // [sa fork] on upstream's multiplayer sa_coop_bridge.cpp answers these from its ghosts
    bool isPlayerEntity(uint32_t ent)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        for (const Puppet &p : g_puppets)
            if (p.ped == ent || p.carVeh == ent || (ent && vehicleOf(p.ped) == ent))
                return true;
        return false;
    }

    uint32_t scriptHandle(int index)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (index < 0 || index >= (int)g_puppets.size() || !inRam(g_puppets[(size_t)index].ped))
            return 0;
        return pedHandle(g_puppets[(size_t)index].ped);
    }
#endif

    void setCar(int index, const NetCar *car, bool driverIsMe, int driverPuppet)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (index < 0 || index >= (int)g_puppets.size())
            return;
        Puppet &p = g_puppets[(size_t)index];
        // an RC car is driven from where the player stands: the puppet stays on foot there (GSC-14d: boarding a copy left the
        // local player drifting with it and the game's RC code sweeping peds)
        p.wantCar = car != nullptr && !isRcModel(car->model);
        if (!p.wantCar)
            return;
        p.car = *car;
        // the moment the state is from (the sender's sample time, estimated): moved on from there by its speed. The sender
        // sends ~30 times a second whatever its frame rate, so below 30 fps the same sample comes twice; timed from its
        // arrival, the second copy would pull the car back by a packet's worth of travel.
        const auto now = std::chrono::steady_clock::now();
        p.carHeard = car->at.time_since_epoch().count() && car->at <= now ? car->at : now;
        p.carIsMine = driverIsMe;
        p.carDriverPuppet = driverPuppet;
    }

    bool setLook(int index, const uint8_t clothes[kClothesDescSize], int character)
    {
        std::vector<uint8_t> c(clothes, clothes + kClothesDescSize);
        {
            std::lock_guard<std::mutex> lock(g_mu);
            if (index < 0 || index >= (int)g_puppets.size())
                return false;
            Puppet &p = g_puppets[index];
            if (character >= 0 && character < (int)characters().size())
                if (const Preset *pr = findPreset(characters()[character].preset))
                    if (p.bones != pr->bones)
                        p.bones = pr->bones, p.clump = 0;
            if (p.clothesSet && !std::memcmp(p.clothes, clothes, kClothesDescSize))
                return true;
        }
        return rebuildPuppet(index, [c](uint8_t *dst) { std::memcpy(dst, c.data(), kClothesDescSize); }, nullptr);
    }

    // [sa fork] See sa_puppet.h dressPed. CClothes::RebuildPlayer reads ped->m_pPlayerData->m_pPedClothesDesc: for the call the ped's
    // player data points at Players[1] + 4 (as a puppet's does), whose desc pointer (+8) points at a buffer inside Players[1] itself
    // (+0x100, 0x78 bytes: the slot is unused while one player plays), and the slot is put back afterwards, as rebuildPuppet does.
    bool dressPed(int32_t handle, const uint8_t clothes[kClothesDescSize], int character, std::function<void(bool)> done)
    {
        std::vector<uint8_t> c(clothes, clothes + kClothesDescSize);
        Bones bones;
        if (character >= 0 && character < (int)characters().size())
            if (const Preset *pr = findPreset(characters()[character].preset))
                bones = pr->bones;
        return gtasa::trainer::postGuest([=](uint32_t, uint32_t, int stage) {
            gtasa::trainer::GuestStep gs;
            uint8_t *rd = g_ram;
            static uint8_t saveInfo[kPlayerInfoSize];
            static uint32_t saveStats[2], savePed = 0, saveData = 0;
            constexpr uint32_t kDescAt = kPlayers1 + 0x100u, kPedData = 0x4B8u;
            static_assert(0x100u + kClothesDescSize <= kPlayerInfoSize, "the desc must fit in the slot");
            const uint32_t ped = pedFromHandle(static_cast<uint32_t>(handle));
            if (stage == 0)
            {
                if (!inRam(ped) || r16(ped + 0x22u) != 0) // gone, or not CJ's model (a ghost with a skin)
                {
                    if (done)
                        done(false);
                    return gs;
                }
                if (!rebuildMayRunNow())
                {
                    holdLook(0x100000000ll | static_cast<uint32_t>(handle), [handle, c, character, done] { dressPed(handle, c.data(), character, done); }, done, "player look");
                    return gs;
                }
                std::memcpy(saveInfo, rd + kPlayers1, kPlayerInfoSize);
                std::memcpy(saveStats, rd + kStatFat, 4);
                std::memcpy(saveStats + 1, rd + kStatMuscle, 4);
                std::memcpy(rd + kDescAt, c.data(), kClothesDescSize);
                const uint32_t descAt = kDescAt;
                std::memcpy(rd + kPlayers1 + kInfoClothesDesc, &descAt, 4);
                std::memcpy(rd + kStatFat, c.data() + 0x70u, 4);
                std::memcpy(rd + kStatMuscle, c.data() + 0x74u, 4);
                savePed = ped, saveData = r32(ped + kPedData);
                const uint32_t data = kPlayers1 + 4u;
                std::memcpy(rd + ped + kPedData, &data, 4);
                gs.done = false;
                gs.addr = kFnRebuildPlayer;
                gs.a[0] = ped, gs.a[1] = 0;
                return gs;
            }
            if (inRam(savePed))
                std::memcpy(rd + savePed + kPedData, &saveData, 4);
            std::memcpy(rd + kPlayers1, saveInfo, kPlayerInfoSize);
            std::memcpy(rd + kStatFat, saveStats, 4);
            std::memcpy(rd + kStatMuscle, saveStats + 1, 4);
            {
                std::lock_guard<std::mutex> lock(g_mu);
                g_dressed.erase(std::remove_if(g_dressed.begin(), g_dressed.end(), [&](const Dressed &d) { return d.ped == savePed || !inRam(d.ped) || r16(d.ped + 0x22u) != 0; }), g_dressed.end());
                if (!bones.empty())
                    g_dressed.push_back({savePed, bones});
            }
            std::fprintf(stderr, "[puppet] player look on ped %08x (character %d)\n", savePed, character);
            savePed = 0;
            if (done)
                done(true);
            return gs;
        });
    }
    void undressPed(int32_t handle)
    {
        const uint32_t ped = pedFromHandle(static_cast<uint32_t>(handle));
        std::lock_guard<std::mutex> lock(g_mu);
        g_dressed.erase(std::remove_if(g_dressed.begin(), g_dressed.end(), [&](const Dressed &d) { return d.ped == ped; }), g_dressed.end());
    }
    bool localLook(uint8_t clothes[kClothesDescSize], int &character)
    {
        std::lock_guard<std::mutex> lock(g_localMu);
        if (!g_local.valid)
            return false;
        std::memcpy(clothes, g_local.clothes, kClothesDescSize);
        character = g_local.character;
        return true;
    }

    bool setSelfCharacter(int character, std::function<void(bool)> done)
    {
        if (character < 0 || character >= (int)characters().size())
            return false;
        const Character ch = characters()[character];
        return gtasa::trainer::postGuest([=](uint32_t, uint32_t, int stage) {
            gtasa::trainer::GuestStep gs;
            uint8_t *rd = g_ram;
            const uint32_t cj = r32(::gtasa::addr::kPlayersPed), desc = r32(::gtasa::addr::kPlayersPed + kInfoClothesDesc);
            if (stage == 0)
            {
                if (!inRam(cj) || !inRam(desc) || vehicleOf(cj))
                {
                    parkSelf([character, done] { setSelfCharacter(character, done); }, done);
                    return gs;
                }
                if (!rebuildMayRunNow())
                {
                    holdLook(-2, [character, done] { setSelfCharacter(character, done); }, done, "own character");
                    return gs;
                }
                // ordinary game state from here on: a barber, the gym and food change it as they would for CJ
                if (ch.hairModel && ch.hairTexture)
                {
                    const uint32_t mk = gtasa::keygen::uppercaseKey(ch.hairModel), tk = gtasa::keygen::uppercaseKey(ch.hairTexture);
                    std::memcpy(rd + desc + 4u, &mk, 4);
                    std::memcpy(rd + desc + 0x28u + 4u, &tk, 4);
                }
                if (ch.fat >= 0.0f)
                    std::memcpy(rd + kStatFat, &ch.fat, 4);
                if (ch.muscle >= 0.0f)
                    std::memcpy(rd + kStatMuscle, &ch.muscle, 4);
                gs.done = false;
                gs.addr = kFnRebuildPlayer;
                gs.a[0] = cj, gs.a[1] = 0;
                return gs;
            }
            {
                std::lock_guard<std::mutex> lock(g_mu);
                const Preset *pr = findPreset(ch.preset);
                g_selfBones = pr ? pr->bones : Bones{};
                g_selfClump = 0;
            }
            g_selfCharacter.store(character);
            if (done)
                done(true);
            return gs;
        });
    }

    bool setSelfLook(const uint8_t clothes[kClothesDescSize], int character, std::function<void(bool)> done)
    {
        if (character < 0 || character >= (int)characters().size())
            character = 0;
        std::vector<uint8_t> c(clothes, clothes + kClothesDescSize);
        const Character ch = characters()[character];
        return gtasa::trainer::postGuest([=](uint32_t, uint32_t, int stage) {
            gtasa::trainer::GuestStep gs;
            uint8_t *rd = g_ram;
            const uint32_t cj = r32(::gtasa::addr::kPlayersPed), desc = r32(::gtasa::addr::kPlayersPed + kInfoClothesDesc);
            if (stage == 0)
            {
                if (!inRam(cj) || !inRam(desc) || vehicleOf(cj))
                {
                    parkSelf([c, character, done] { setSelfLook(c.data(), character, done); }, done);
                    return gs;
                }
                if (!rebuildMayRunNow())
                {
                    holdLook(-1, [c, character, done] { setSelfLook(c.data(), character, done); }, done, "own look");
                    return gs;
                }
                std::memcpy(rd + desc, c.data(), kClothesDescSize);
                std::memcpy(rd + kStatFat, c.data() + 0x70, 4);
                std::memcpy(rd + kStatMuscle, c.data() + 0x74, 4);
                gs.done = false;
                gs.addr = kFnRebuildPlayer;
                gs.a[0] = cj, gs.a[1] = 0;
                return gs;
            }
            {
                std::lock_guard<std::mutex> lock(g_mu);
                const Preset *pr = findPreset(ch.preset);
                g_selfBones = pr ? pr->bones : Bones{};
                g_selfClump = 0;
            }
            g_selfCharacter.store(character);
            if (done)
                done(true);
            return gs;
        });
    }

    void install(PS2Runtime &runtime)
    {
        g_ram = runtime.memory().getRDRAM();
        g_runtime = &runtime;
        core::hook::replace(runtime, kFnPlayerProcessControl, processHook, g_origProcess, "puppet");
        core::hook::replace(runtime, kFnPlayerInfoProcess, infoHook, g_origInfo, "puppet");
        core::hook::replace(runtime, kFnHAnimUpdateMatrices, hanimHook, g_origHAnim, "puppet");
        core::hook::replace(runtime, kFnFlagToDestroy, flagToDestroyHook, g_origFlagToDestroy, "puppet");
        hookFlagWriters(runtime);
        gtasa::trainer::addFrameCallback(drainLooks); // FREEZEA: held-back looks
        gtasa::trainer::addFrameCallback(gearFrame);  // [sa] weapons, phones, blips, the hospital step aside
        // puppet spawn [x y z] | list
        ps2control::addCommand("puppet", [](const std::string &args, ps2control::Reply reply) {
            char verb[16] = {};
            float x = 0, y = 0, z = 0;
            const int n = std::sscanf(args.c_str(), "%15s %f %f %f", verb, &x, &y, &z);
            if (!std::strcmp(verb, "spawn"))
            {
                if (n < 4)
                {
                    // 2 m in front of CJ
                    const uint32_t cj = r32(::gtasa::addr::kPlayersPed);
                    if (!inRam(cj))
                        return reply("error no player");
                    const uint32_t m = r32(cj + 0x14u);
                    const uint32_t p = posAddr(cj);
                    x = rf(p), y = rf(p + 4), z = rf(p + 8);
                    if (inRam(m))
                        x += 2.0f * rf(m + 0x10u), y += 2.0f * rf(m + 0x14u);
                }
                if (!spawnImpl(x, y, z, [reply](int n, uint32_t ped) {
                        char out[96];
                        if (n < 0)
                            std::snprintf(out, sizeof out, "error the ped pool is full");
                        else
                            std::snprintf(out, sizeof out, "ok puppet %d ped=%08x", n, ped);
                        reply(out);
                    }))
                    reply("error the game is not ready");
                return;
            }
            if (!std::strcmp(verb, "list"))
            {
                std::lock_guard<std::mutex> lock(g_mu);
                std::string out = "ok " + std::to_string(g_puppets.size());
                for (size_t i = 0; i < g_puppets.size(); ++i)
                {
                    const uint32_t ped = g_puppets[i].ped, p = posAddr(ped);
                    char row[320];
                    std::snprintf(row, sizeof row, " | %zu ped=%08x pos=%.2f,%.2f,%.2f hp=%.0f veh=%08x processed=%u info=%u unwound=%u cut=%u vehswaps=%u sinks=%u", i, ped, rf(p),
                                  rf(p + 4), rf(p + 8), rf(ped + 0x580u), r32(ped + kPedVehicle), g_puppets[i].processed, g_puppets[i].infoRuns,
                                  g_unwound.load(), g_infoCut.load(), g_vehSwaps.load(), g_puppets[i].sinks);
                    out += row;
                    std::snprintf(row, sizeof row, " sync=%.0f/%.0f arm=%.0f state=%u kills=%u revives=%u", g_puppets[i].hasHealth ? g_puppets[i].th : -1.0f, g_puppets[i].ta,
                                  rf(ped + kPedArmour), r32(ped + kPedState), g_puppets[i].kills, g_puppets[i].revives);
                    out += row;
                    std::snprintf(row, sizeof row, " weapon=%d/%d gives=%u switches=%u phone=%d/%d blip=%d/%d blips=%u stepaside=%u", currentWeapon(ped), g_puppets[i].wantWeapon,
                                  g_puppets[i].gives, g_puppets[i].switches, g_puppets[i].phoneOn ? 1 : 0, g_puppets[i].wantPhone ? 1 : 0, g_puppets[i].blip,
                                  g_puppets[i].wantBlip ? 1 : 0, g_puppets[i].blips, g_respawnMoves.load());
                    out += row;
                    // where the position comes from: the matrix (+0x14) or, without one, the placement (+0x4); entity flags (+0x1C)
                    std::snprintf(row, sizeof row, " mat=%08x place=%.1f,%.1f,%.1f eflags=%08x by=%u", r32(ped + 0x14u), rf(ped + 4u), rf(ped + 8u), rf(ped + 12u), r32(ped + 0x1Cu), r32(ped + kCreatedBy) & 0xFFu);
                    out += row;
                    const Puppet &q = g_puppets[i];
                    const uint32_t v = vehicleOf(ped), vm = inRam(v) ? r32(v + 0x14u) : 0u;
                    std::snprintf(row, sizeof row, " rides=%u want=%d model=%d boards=%u snaps=%u out=%u carpos=%.1f,%.1f,%.1f driver=%d", g_rides.load(), q.wantCar ? 1 : 0, q.car.model, q.boards,
                                  q.carSnaps, q.warpsOut, inRam(vm) ? rf(vm + 0x30u) : 0.0f, inRam(vm) ? rf(vm + 0x34u) : 0.0f, inRam(vm) ? rf(vm + 0x38u) : 0.0f,
                                  inRam(v) && r32(v + kVehDriver) == ped ? 1 : 0);
                    out += row;
                    std::snprintf(row, sizeof row, " area=%u/%u here=%u heldAway=%u claims=%u blown=%u dmgcmds=%u proof=%08x", q.area, inRam(ped) ? (unsigned)ram()[ped + kEntityArea] : 0u,
                                  r32(::gtasa::addr::kCurrArea) & 0xFFu, q.heldAway,
                                  g_claims.load(), g_blown.load(), g_damageFixes.load(), q.proofVeh);
                    out += row;
                }
                return reply(out);
            }
            // puppet peek ADDR N: N 16-bit words of guest memory (hex), for finding layouts in hidden runs
            if (!std::strcmp(verb, "peek"))
            {
                unsigned a = 0, n = 0;
                std::sscanf(args.c_str(), "%*s %x %u", &a, &n);
                std::string out = "ok";
                for (unsigned i = 0; i < n && i < 128; ++i)
                {
                    char w[8];
                    std::snprintf(w, sizeof w, " %04x", sa_guest::load<uint16_t>(ram(), a + 2 * i, sa_guest::inSpan(a + 2 * i, 2)));
                    out += w;
                }
                return reply(out);
            }
            // puppet hscan: RpHAnimHierarchy candidates in guest RAM (flags, numNodes 16..64, matrix array, node info), and
            // any word pointing at each (who owns it) - discovery for the bone-scale layer
            if (!std::strcmp(verb, "hscan"))
            {
                std::string out = "ok";
                int found = 0;
                for (uint32_t a = 0x100000u; a + 0x20 < 0x2000000u && found < 40; a += 4)
                {
                    const uint32_t n = r32(a + 4), mats = r32(a + 8), info = r32(a + 0x10);
                    if (n < 16 || n > 64 || !inRam(mats) || (mats & 0xF) || !inRam(info) || r32(a) > 0xFFFF)
                        continue;
                    // the first matrix: unit right / up / at rows, w words 0 or 1
                    const float rx = rf(mats), ry = rf(mats + 4), rz = rf(mats + 8);
                    const float len = std::sqrt(rx * rx + ry * ry + rz * rz);
                    if (!(len > 0.95f && len < 1.05f))
                        continue;
                    // node info: n entries of 16 bytes (id, index, flags, frame); id of node 0 small
                    const uint32_t id0 = r32(info), idx0 = r32(info + 4);
                    if (id0 > 0x1000 || idx0 != 0)
                        continue;
                    char row[160];
                    std::snprintf(row, sizeof row, " | h=%08x flags=%x n=%u mats=%08x info=%08x pos0=%.2f,%.2f,%.2f", a, r32(a), n, mats, info,
                                  rf(mats + 0x30), rf(mats + 0x34), rf(mats + 0x38));
                    out += row;
                    ++found;
                }
                return reply(out);
            }
            // puppet refs VALUE: guest words equal to VALUE (who points at a structure)
            if (!std::strcmp(verb, "refs"))
            {
                unsigned v = 0;
                std::sscanf(args.c_str(), "%*s %x", &v);
                std::string out = "ok";
                int found = 0;
                for (uint32_t a = 0x100000u; a + 4 < 0x2000000u && found < 32; a += 4)
                    if (r32(a) == v)
                    {
                        char w[16];
                        std::snprintf(w, sizeof w, " %08x", a);
                        out += w;
                        ++found;
                    }
                return reply(out);
            }
            // puppet look N PRESET: body proportions (spike B); `puppet look N list` names the presets
            if (!std::strcmp(verb, "look"))
            {
                int idx = -1;
                char name[32] = {};
                std::sscanf(args.c_str(), "%*s %d %31s", &idx, name);
                std::string names;
                for (const Preset &pr : presets())
                    names += std::string(" ") + pr.name;
                const Preset *chosen = nullptr;
                for (const Preset &pr : presets())
                    if (!std::strcmp(pr.name, name))
                        chosen = &pr;
                if (!chosen)
                    return reply("ok presets:" + names);
                std::lock_guard<std::mutex> lock(g_mu);
                if (idx < 0 || idx >= (int)g_puppets.size())
                    return reply("error no such puppet");
                g_puppets[idx].bones = chosen->bones;
                g_puppets[idx].clump = 0; // the hierarchy is looked up on its next update
                return reply(std::string("ok look ") + chosen->name);
            }
            // puppet clothes N PART MODEL TEXTURE [FAT MUSCLE]: the puppet's own CPedClothesDesc (its player data +4, read live:
            // model keys [10], texture keys [18], fat, muscle; keys = CKeyGen::GetUppercaseKey), then CClothes::RebuildPlayer on
            // it with its player info in the player 2 slot. PART: 0 torso, 1 head / hair, 2 legs, 3 shoes ... '-' keeps a key.
            if (!std::strcmp(verb, "clothes"))
            {
                int idx = -1, part = -1;
                char model[32] = {}, tex[32] = {};
                float fat = -1.0f, muscle = -1.0f;
                std::sscanf(args.c_str(), "%*s %d %d %31s %31s %f %f", &idx, &part, model, tex, &fat, &muscle);
                const uint32_t mk = std::strcmp(model, "-") ? gtasa::keygen::uppercaseKey(model) : 0u;
                const uint32_t tk = std::strcmp(tex, "-") ? gtasa::keygen::uppercaseKey(tex) : 0u;
                const bool queued = rebuildPuppet(
                    idx,
                    [=](uint8_t *c) {
                        if (part >= 0 && part < 10 && mk)
                            std::memcpy(c + 4u * (uint32_t)part, &mk, 4);
                        if (part >= 0 && part < 18 && tk)
                            std::memcpy(c + 0x28u + 4u * (uint32_t)part, &tk, 4);
                        if (fat >= 0.0f)
                            std::memcpy(c + 0x70u, &fat, 4);
                        if (muscle >= 0.0f)
                            std::memcpy(c + 0x74u, &muscle, 4);
                    },
                    [reply](bool ok) { reply(ok ? "ok rebuilt" : "error no such puppet or no clothes description"); });
                if (!queued)
                    reply("error the game is not ready");
                return;
            }
            // puppet self CHARACTER: the local CJ's starting look (proportions, hair, body); `puppet self list` names them
            if (!std::strcmp(verb, "self"))
            {
                char name[32] = {};
                std::sscanf(args.c_str(), "%*s %31s", name);
                const int c = findCharacter(name);
                if (c < 0)
                {
                    std::string names;
                    for (const Character &ch : characters())
                        names += std::string(" ") + ch.name;
                    return reply("ok characters:" + names);
                }
                if (!setSelfCharacter(c, [reply](bool ok) { reply(ok ? "ok" : "error no player"); }))
                    reply("error the game is not ready");
                return;
            }
            // puppet give N WEAPON AMMO: CPed::GiveWeapon, then CPed::SetCurrentWeapon
            if (!std::strcmp(verb, "give"))
            {
                int idx = -1, weapon = 0, ammo = 0;
                std::sscanf(args.c_str(), "%*s %d %d %d", &idx, &weapon, &ammo);
                uint32_t ped = 0;
                {
                    std::lock_guard<std::mutex> lock(g_mu);
                    if (idx < 0 || idx >= (int)g_puppets.size())
                        return reply("error no such puppet");
                    ped = g_puppets[idx].ped;
                }
                const bool queued = gtasa::trainer::postGuest([=](uint32_t, uint32_t, int stage) {
                    gtasa::trainer::GuestStep gs;
                    if (stage == 0)
                    {
                        gs.done = false;
                        gs.addr = ::gtasa::addr::kFnGiveWeapon;
                        gs.a[0] = ped, gs.a[1] = (uint32_t)weapon, gs.a[2] = (uint32_t)ammo, gs.a[3] = 0;
                        return gs;
                    }
                    if (stage == 2)
                    {
                        reply("ok");
                        return gs;
                    }
                    // a player ped holds the slot its player data chose (CJ after GIVE_WEAPON_TO_CHAR: Players[0] +0x24 and
                    // the ped's current slot +0x758 both = the weapon's slot): the same for the puppet's own player info
                    int slot = -1;
                    for (int i = 0; i < kWeaponSlots; ++i)
                        if ((int)r32(ped + kPedWeapons + (uint32_t)i * kWeaponSize) == weapon)
                            slot = i;
                    if (slot < 0)
                    {
                        reply("error the weapon is not in any slot (model not loaded?)");
                        return gs;
                    }
                    std::lock_guard<std::mutex> lock(g_mu);
                    for (Puppet &q : g_puppets)
                        if (q.ped == ped)
                            q.info[kInfoChosenSlot] = (uint8_t)slot;
                    // then CPed::SetCurrentWeapon: the slot and the model in the hand
                    gs.done = false;
                    gs.addr = ::gtasa::addr::kFnSetCurrentWeapon;
                    gs.a[0] = ped, gs.a[1] = (uint32_t)weapon;
                    return gs;
                });
                if (!queued)
                    reply("error the game is not ready");
                return;
            }
            // puppet pad N LX LY RX RY [buttons: cross square circle triangle l1 r1 l2 r2]
            if (!std::strcmp(verb, "pad"))
            {
                int idx = -1, lx = 0, ly = 0, rx = 0, ry = 0, used = 0;
                char rest[96] = {};
                std::sscanf(args.c_str(), "%*s %d %d %d %d %d %n", &idx, &lx, &ly, &rx, &ry, &used);
                if (used > 0)
                    std::snprintf(rest, sizeof rest, "%s", args.c_str() + used);
                std::lock_guard<std::mutex> lock(g_mu);
                if (idx < 0 || idx >= (int)g_puppets.size())
                    return reply("error no such puppet");
                Input in;
                in.lx = (int16_t)lx, in.ly = (int16_t)ly, in.rx = (int16_t)rx, in.ry = (int16_t)ry;
                const std::string b = rest;
                in.cross = b.find("cross") != std::string::npos, in.square = b.find("square") != std::string::npos;
                in.circle = b.find("circle") != std::string::npos, in.triangle = b.find("triangle") != std::string::npos;
                in.l1 = b.find("l1") != std::string::npos, in.r1 = b.find("r1") != std::string::npos;
                in.l2 = b.find("l2") != std::string::npos, in.r2 = b.find("r2") != std::string::npos;
                const size_t cp = b.find("cam=");
                if (cp != std::string::npos)
                    in.cam = std::strtof(b.c_str() + cp + 4, nullptr) * 3.14159265f / 180.0f;
                g_puppets[idx].in = in;
                return reply("ok");
            }
            reply("error usage: puppet spawn [x y z] | list | pad N LX LY RX RY [cross square circle triangle l1 r1 l2 r2] [cam=DEGREES] | look N PRESET | clothes N PART MODEL TEXTURE [FAT MUSCLE] | self CHARACTER | give N WEAPON AMMO");
        });
    }
}

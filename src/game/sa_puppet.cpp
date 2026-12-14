// [sa] See sa_puppet.h. Addresses: SLUS_209.46 v1.03 (disassembly of CPlayerPed::SetupPlayerPed 0x1A06E0).
#include "game/sa_puppet.h"
#include "game/sa_addr.h"
#include "game/sa_guest.h"
#include "game/sa_hook.h"
#include "game/sa_trainer.h"

#include "ps2_runtime.h"
#include "runtime/ps2_control.h"
#include "runtime/ps2_memory.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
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
        constexpr uint32_t kFnWorldAdd = 0x0027DEA0u;      // CWorld::Add(entity)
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
        constexpr uint32_t kPedVehicle = 0x5CCu; // CPed::m_pVehicle (sa_trainer.cpp)
        constexpr uint32_t kPedType = 0x5D8u;
        // weapons: 13 CWeapon slots of 0x1C bytes from +0x5E0 (type first), the current slot byte +0x758 (the constructor clears
        // it); CPlayerInfo +0x24: the slot the player chose (read live: CJ given a pistol -> 2 in both)
        constexpr uint32_t kPedWeapons = 0x5E0u, kWeaponSize = 0x1Cu, kPedCurrentSlot = 0x758u, kInfoChosenSlot = 0x24u;
        constexpr int kWeaponSlots = 13; // CPed::m_nPedType (0 PLAYER1, 1 PLAYER2)

        // a puppet's controller this frame: CControllerState shorts (sticks -128..127, buttons 0 / 255)
        struct Input
        {
            int16_t lx = 0, ly = 0, rx = 0, ry = 0;
            bool cross = false, square = false, circle = false, triangle = false, l1 = false, r1 = false, l2 = false, r2 = false;
        };

        struct Puppet
        {
            uint32_t ped = 0;
            uint8_t info[kPlayerInfoSize] = {}; // its own CPlayerInfo, swapped into Players[1] while the game processes it
            uint8_t pad[kPadSize] = {};         // its own CPad, swapped into Pads[1] likewise
            Input in;
            uint32_t processed = 0, infoRuns = 0;
        };
        std::mutex g_mu;
        std::vector<Puppet> g_puppets;
        uint32_t r32(uint32_t a);
        bool inRam(uint32_t a);

        uint8_t *g_ram = nullptr;
        PS2Runtime::RecompiledFunction g_origProcess = nullptr, g_origInfo = nullptr;
        std::atomic<uint32_t> g_unwound{0};

        const uint8_t *ram() { return gtasa::trainer::guestRam(); }

        void fillPad(Puppet &p)
        {
            std::memcpy(p.pad + kPadStateSize, p.pad, kPadStateSize); // OldState = last NewState
            int16_t st[24] = {};
            st[0] = p.in.lx, st[1] = p.in.ly, st[2] = p.in.rx, st[3] = p.in.ry;
            st[4] = p.in.l1 ? 255 : 0, st[5] = p.in.l2 ? 255 : 0, st[6] = p.in.r1 ? 255 : 0, st[7] = p.in.r2 ? 255 : 0;
            st[14] = p.in.square ? 255 : 0, st[15] = p.in.triangle ? 255 : 0, st[16] = p.in.cross ? 255 : 0, st[17] = p.in.circle ? 255 : 0;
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

        // CPlayerInfo::Process: after player 1's, each puppet's with its own info and pad in the player 2 slots, on a copy of the
        // context below the stack pointer (as sa_population's line-of-sight test), checkpoints deferred
        std::atomic<uint32_t> g_infoCut{0};
        PS2_GUEST_CC void infoHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t info = GPR_U32(ctx, 4) & sa_guest::kKsegMask;
            const R5900Context entry = *ctx;
            g_origInfo(rdram, ctx, runtime);
            if (info != ::gtasa::addr::kPlayersPed || g_checkpointUnwind)
                return;
            std::lock_guard<std::mutex> lock(g_mu);
            for (Puppet &p : g_puppets)
            {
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
                    sa_hook::CheckpointDefer defer(&runtime->eeScheduler());
                    g_origInfo(rdram, &cc, runtime);
                    if (!g_checkpointUnwind && cc.pc != ::gtasa::addr::kTrainerReturnPad)
                        sa_hook::finishGuestCall(::gtasa::addr::kTrainerReturnPad, rdram, &cc, runtime);
                }
                if (g_checkpointUnwind || cc.pc != ::gtasa::addr::kTrainerReturnPad)
                    g_infoCut.fetch_add(1, std::memory_order_relaxed);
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
                    if (r32(q.ped + kPedVehicle) == veh)
                        p = &q;
            }
            if (!p || g_checkpointUnwind)
                return orig(rdram, ctx, runtime);
            Swap swap(rdram, *p, false);
            const uint32_t ra = GPR_U32(ctx, 31);
            sa_hook::CheckpointDefer defer(&runtime->eeScheduler());
            orig(rdram, ctx, runtime);
            if (!g_checkpointUnwind && ctx->pc != ra)
                sa_hook::finishGuestCall(ra, rdram, ctx, runtime);
            g_vehSwaps.fetch_add(1, std::memory_order_relaxed);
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
            if (sa_hook::replace(*g_runtime, fn, vehHook, orig, "puppet"))
            {
                g_vehOrig.push_back({fn, orig});
                std::fprintf(stderr, "[puppet] vehicle class ProcessControl 0x%x hooked (vtable 0x%x)\n", fn, vt);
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
            if (!p || g_checkpointUnwind)
                return g_origProcess(rdram, ctx, runtime);
            {
                Swap swap(rdram, *p, true);
                // the whole update runs with the puppet's state swapped in: no EE checkpoint may cut it short (the scheduler
                // would resume the rest later, after the swap back) - sa_hook::CheckpointDefer, as the foliage and LOS hooks do
                const uint32_t ra = GPR_U32(ctx, 31);
                sa_hook::CheckpointDefer defer(&runtime->eeScheduler());
                g_origProcess(rdram, ctx, runtime);
                if (!g_checkpointUnwind && ctx->pc != ra)
                    sa_hook::finishGuestCall(ra, rdram, ctx, runtime);
            }
            if (g_checkpointUnwind)
                g_unwound.fetch_add(1, std::memory_order_relaxed);
            ++p->processed;
            hookVehicleClass(r32(ped + kPedVehicle));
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

        // the entity's position: its matrix +0x30, else the CPlaceable's own +4
        uint32_t posAddr(uint32_t e)
        {
            const uint32_t m = r32(e + 0x14u);
            return inRam(m) ? m + 0x30u : e + 4u;
        }

        void spawn(float x, float y, float z, ps2control::Reply reply)
        {
            const bool queued = gtasa::trainer::postGuest([=](uint32_t, uint32_t v0, int stage) {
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
                        reply("error the ped pool is full");
                        return gs;
                    }
                    ped = v0;
                    gs.done = false;
                    gs.addr = kFnPlayerPedCtor;
                    gs.a[0] = ped;
                    gs.a[1] = 1u;
                    return gs;
                case 2:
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
                    char out[96];
                    std::snprintf(out, sizeof out, "ok puppet %zu ped=%08x", n, ped);
                    reply(out);
                    return gs;
                }
                }
            });
            if (!queued)
                reply("error the game is not ready");
        }
    }

    void install(PS2Runtime &runtime)
    {
        g_ram = runtime.memory().getRDRAM();
        g_runtime = &runtime;
        sa_hook::replace(runtime, kFnPlayerProcessControl, processHook, g_origProcess, "puppet");
        sa_hook::replace(runtime, kFnPlayerInfoProcess, infoHook, g_origInfo, "puppet");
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
                return spawn(x, y, z, reply);
            }
            if (!std::strcmp(verb, "list"))
            {
                std::lock_guard<std::mutex> lock(g_mu);
                std::string out = "ok " + std::to_string(g_puppets.size());
                for (size_t i = 0; i < g_puppets.size(); ++i)
                {
                    const uint32_t ped = g_puppets[i].ped, p = posAddr(ped);
                    char row[320];
                    std::snprintf(row, sizeof row, " | %zu ped=%08x pos=%.2f,%.2f,%.2f hp=%.0f veh=%08x processed=%u info=%u unwound=%u cut=%u vehswaps=%u", i, ped, rf(p),
                                  rf(p + 4), rf(p + 8), rf(ped + 0x580u), r32(ped + kPedVehicle), g_puppets[i].processed, g_puppets[i].infoRuns,
                                  g_unwound.load(), g_infoCut.load(), g_vehSwaps.load());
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
                g_puppets[idx].in = in;
                return reply("ok");
            }
            reply("error usage: puppet spawn [x y z] | list | pad N LX LY RX RY [cross square circle triangle l1 r1 l2 r2]");
        });
    }
}

// [sa] Online co-op: the shared world (see sa_networld.h).
#include "game/sa_networld.h"
#include "game/sa_addr.h"
#include "game/sa_coopstory.h"
#include "game/sa_guest.h"
#include "game/sa_population.h"
#include "game/sa_puppet.h"
#include "game/sa_script.h"
#include "game/sa_trainer.h"
#include "core/guest/hook.h"
#include "game/sa_net.h"
#include "util/env.h"

#include "ps2_runtime.h"
#include "runtime/ps2_control.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>

namespace gtasa::networld
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        using script::Arg;
        constexpr uint32_t kPedSize = 0x810u, kVehSize = 0xA80u; // pool element sizes
        constexpr uint32_t kPedFlags = 0x4A4u, kPedInVehicle = 0x100u, kPedVehicle = 0x5CCu, kPedType = 0x5D8u, kPedHealth = 0x580u;
        constexpr uint32_t kVehDriver = 0x468u, kVehColours = ::gtasa::addr::kVehColours, kVehHealth = 0x4C8u, kPedPlayerData = 0x4B8u;
        constexpr float kCopyRange = kShareRange + 50.0f; // a joiner shows the host's people and cars this near itself
        constexpr int kMaxCreating = 2;                    // copies being made at once (each loads its models)
        // [sa] another player's streets stand in for ours from kShareRange, and stop only past this: a player walking about at the
        // edge of the range flipped between the two many times a minute (our people cleared, the other's copied, then the other way)
        constexpr float kLeaveRange = kShareRange + 30.0f;
        // [sa] this game's own list is read at most this often, by the clock: every 3rd frame was ~100 ms at 30 fps but most of a
        // second on a slow machine, and the other games moved their copies on from positions that old
        constexpr int kCollectEveryMs = 50;
        // [sa] the people and cars sent last time count as this much nearer when the nearest kMaxRecs are chosen, so the ones at the
        // edge of the list do not drop out and come back in turn (each drop deleted the copies, each return made them again)
        constexpr float kKeepBias = 0.8f;

        const uint8_t *ram() { return gtasa::trainer::guestRam(); }
        uint8_t *wram() { return const_cast<uint8_t *>(ram()); }
        uint32_t r32(uint32_t a) { return sa_guest::load<uint32_t>(ram(), a, sa_guest::inSpan(a, 4)); }
        int16_t r16(uint32_t a)
        {
            int16_t v = 0;
            if (ram() && sa_guest::inSpan(a, 2))
                std::memcpy(&v, ram() + a, 2);
            return v;
        }
        float rf(uint32_t a) { return sa_guest::asFloat(r32(a)); }
        void wf(uint32_t a, float v)
        {
            if (ram() && sa_guest::inSpan(a, 4))
                std::memcpy(wram() + a, &v, 4);
        }
        bool inRam(uint32_t a) { return a >= ::gtasa::addr::kGuestRamLow && a < PS2_RAM_SIZE - 0x100u; }
        uint32_t vehicleOf(uint32_t ped)
        {
            if (!inRam(ped) || !(r32(ped + kPedFlags) & kPedInVehicle))
                return 0;
            const uint32_t v = r32(ped + kPedVehicle);
            return inRam(v) ? v : 0u;
        }
        uint32_t posAddr(uint32_t e)
        {
            const uint32_t m = r32(e + 0x14u);
            return inRam(m) ? m + 0x30u : e + 4u;
        }

        // a pool: its objects, flags and size; walk(fn(entity, handle))
        template <class Fn> void walk(uint32_t poolPtr, uint32_t size, Fn fn)
        {
            const uint32_t pool = r32(poolPtr), objs = r32(pool), flags = r32(pool + 4), n = r32(pool + 8);
            if (!inRam(pool) || !inRam(objs) || !inRam(flags) || n > 0x1000u)
                return;
            for (uint32_t s = 0; s < n; ++s)
            {
                const uint8_t f = ram()[flags + s];
                if (!(f & 0x80u))
                    fn(objs + s * size, s << 8 | f);
            }
        }
        uint32_t handle(uint32_t poolPtr, uint32_t size, uint32_t ent) // the script handle of an entity; 0: not in the pool
        {
            const uint32_t pool = r32(poolPtr), objs = r32(pool), flags = r32(pool + 4), n = r32(pool + 8);
            if (!inRam(pool) || !objs || ent < objs || (ent - objs) % size)
                return 0;
            const uint32_t s = (ent - objs) / size;
            return s < n && !(ram()[flags + s] & 0x80u) ? (s << 8 | ram()[flags + s]) : 0u;
        }
        uint32_t entityOf(uint32_t poolPtr, uint32_t size, uint32_t handle) // 0 when the handle no longer names a live one
        {
            const uint32_t pool = r32(poolPtr), objs = r32(pool), flags = r32(pool + 4), n = r32(pool + 8);
            const uint32_t s = handle >> 8;
            if (!inRam(pool) || !inRam(flags) || s >= n || ram()[flags + s] != (handle & 0xFFu))
                return 0;
            return objs + s * size;
        }
        bool isTrain(int model) { return model == 449 || model == 537 || model == 538 || model == 569 || model == 570 || model == 590; }

        // police, ambulance and fire crews and their vehicles: a game keeps (and shares) these even while another's streets
        // stand in for its own, when they are there for its player (wanted)
        bool emergencyPed(int m) { return m >= 274 && m <= 288; }
        bool emergencyCar(int m)
        {
            static const int k[] = {596, 597, 598, 599, 523, 427, 490, 528, 601, 432, 433, 470, 416, 407, 544, 497, 430};
            for (int x : k)
                if (x == m)
                    return true;
            return false;
        }
        bool emergency(const Rec &r) { return r.kind == 0 ? emergencyPed(r.model) : emergencyCar(r.model) || emergencyPed(r.driverModel); }
        // the story's special characters (SPECIAL01..10, model slots 290-299: Big Smoke, Sweet, Ryder ... in a mission): each game
        // loads its own into those slots (LOAD_SPECIAL_CHARACTER), so the same number is someone else, or nothing, on another game.
        // Asking for a slot with nothing in it stops the game on "Error reading the disc" (seen on joiners in Big Smoke, PR 33), so
        // they are not shared and a copy is never made of one.
        // [sa] coopstory: while the group plays the host's mission, the host shares them, and a joiner copies one once it has loaded
        // the host's character into that slot (sa_coopstory.h specialReady).
        bool specialPed(int m) { return m >= 290 && m <= 299; }
        bool specialShared(int m) { return !specialPed(m) || coopstory::shareSpecials(); }
        bool specialRec(const Rec &r)
        {
            const int m = r.kind == 0 ? r.model : r.driverModel;
            return specialPed(m) && !coopstory::specialReady(m);
        }

        std::mutex g_mu; // what the network thread and the game thread share
        bool g_online = false;
        int g_myId = -1;
        std::vector<Player> g_others;
        std::vector<Rec> g_snapshot;
        struct Heard
        {
            Rec rec;
            int owner;
            Clock::time_point at;
        };
        // a record's key: kind << 24 | owner << 16 | id. People and cars come from separate pools, so the same id can be both (live:
        // Big Smoke and a BMX were both 0xa05 on the host, and one hid the other on every friend's game)
        uint32_t recKey(int kind, int owner, uint16_t id) { return (uint32_t)(kind & 0xFF) << 24 | (uint32_t)(owner & 0xFF) << 16 | id; }
        std::map<uint32_t, Heard> g_heard; // recKey
        Rec g_clock{};
        bool g_clockNew = false;
        std::vector<Hit> g_hitsOut, g_hitsIn;
        std::set<uint32_t> g_lastSent; // [sa] kind << 16 | id of the records in the last list (game thread)
        Clock::time_point g_collectedAt{};

        // ---- game thread ---------------------------------------------------------------------------------------------
        uint32_t g_frame = 0;
        struct Copy
        {
            int owner = 0;
            uint16_t id = 0;
            uint8_t kind = 0;
            int16_t model = 0;
            int16_t driverModel = -1; // a car's: who drove it when the copy was made (-1: nobody)
            uint32_t handle = 0, driverHandle = 0; // 0 while being made
            bool making = false, released = false, failed = false;
            uint32_t taskAt = 0, headingAt = 0, hitAt = 0;
            float health = -1; // as last written / seen (a drop below it is a hit to report)
        };
        std::map<uint32_t, std::shared_ptr<Copy>> g_copies;
        std::set<uint32_t> g_ours;      // entities that are copies
        std::set<uint32_t> g_localCars; // cars this game's CJ drove (a player's car: the players' car sync shares them)
        std::set<uint32_t> g_spawnedCars; // script handles of cars the F5 trainer spawned here (the vehicle cheat makes them as random cars)
        int g_creating = 0;
        int g_authority = -1;           // whose streets these are: -1 our own, else that player's id
        uint32_t g_made = 0, g_removed = 0, g_cleared = 0, g_snaps = 0, g_hitsSent = 0, g_hitsApplied = 0, g_taken = 0;

        std::map<uint32_t, Clock::time_point> g_claimed; // [sa] car records (recKey) a puppet's car took over (claimCar): no new copy until then
        std::set<uint32_t> g_held; // [sa] emotes: copies (owner << 16 | id) the shared world leaves where they are (setHold)
        bool held(int owner, uint16_t id) { return !g_held.empty() && g_held.count((uint32_t)owner << 16 | id); }

        int16_t q(float v, float scale) { return (int16_t)std::clamp(std::lround(v * scale), -32767L, 32767L); }
        uint32_t pedOf(uint32_t h) { return entityOf(::gtasa::addr::kPedPoolPtr, kPedSize, h); }
        uint32_t carOf(uint32_t h) { return entityOf(::gtasa::addr::kVehPoolPtr, kVehSize, h); }
        uint32_t entOf(int kind, uint32_t h) { return kind == 1 ? carOf(h) : pedOf(h); }
        float healthOf(int kind, uint32_t e) { return rf(e + (kind == 1 ? kVehHealth : kPedHealth)); }
        // a car made on purpose rather than by the street population: CREATE_CAR (scripts, CLEO, Lua, the harness) makes mission
        // cars (CVehicle::m_nCreatedBy 2, the byte at +0x4AC on the PS2 build), some are permanent (4); the trainer's vehicle cheat
        // makes random ones (1), so those are remembered by handle when it spawns them
        constexpr uint32_t kVehCreatedBy = 0x4ACu;
        // a joiner marks a car it made on purpose (script, mod, trainer) with this bit of its record id; the pool flag byte uses 0x80
        // only for free slots, which are never shared, so the bit is otherwise always 0 and the record stays the same size (v7)
        constexpr uint16_t kKeptBit = 0x0080u;
        constexpr uint8_t kCopyCarProofs = 0x10u | 0x80u; // collision and explosion proof (sa_addr.h kPhysProofs)
        bool keptCar(uint32_t veh, uint32_t h)
        {
            if (!inRam(veh + kVehCreatedBy))
                return false;
            const uint8_t by = ram()[veh + kVehCreatedBy];
            return by == 2 || by == 4 || g_spawnedCars.count(h) != 0;
        }
        bool playerIn(uint32_t veh, uint32_t cj, uint32_t p2)
        {
            for (uint32_t i = 0; i < 4; ++i)
            {
                const uint32_t o = r32(veh + kVehDriver + 4u * i);
                if (o && (o == cj || o == p2 || puppet::isPlayerEntity(o)))
                    return true;
            }
            return false;
        }
        int wantedLevel(uint32_t cj)
        {
            const uint32_t pd = r32(cj + kPedPlayerData), w = inRam(pd) ? r32(pd) : 0u;
            return inRam(w) ? (int)r32(w + 0x2Cu) : 0;
        }

        // this game's own people and cars near its CJ
        void collectOwn(uint32_t cj, bool host)
        {
            const uint32_t cp = posAddr(cj), p2 = r32(::gtasa::addr::kPlayersPed + 0x1BCu);
            const float hx = rf(cp), hy = rf(cp + 4), hz = rf(cp + 8);
            std::vector<std::pair<float, Rec>> found;
            auto near = [&](uint32_t e, float &d2) {
                const uint32_t pa = posAddr(e);
                const float dx = rf(pa) - hx, dy = rf(pa + 4) - hy, dz = rf(pa + 8) - hz;
                d2 = dx * dx + dy * dy + dz * dz;
                return d2 < kShareRange * kShareRange;
            };
            auto fill = [&](Rec &r, uint32_t e) {
                const uint32_t m = r32(e + 0x14u), pa = posAddr(e);
                for (int k = 0; k < 3; ++k)
                {
                    r.pos[k] = rf(pa + 4u * (uint32_t)k);
                    r.move[k] = q(rf(e + 0x44u + 4u * (uint32_t)k), 16384.0f);
                    r.fwd[k] = inRam(m) ? q(rf(m + 0x10u + 4u * (uint32_t)k), 32767.0f) : 0;
                    r.up[k] = inRam(m) ? q(rf(m + 0x20u + 4u * (uint32_t)k), 32767.0f) : 0;
                }
            };
            walk(::gtasa::addr::kPedPoolPtr, kPedSize, [&](uint32_t ped, uint32_t h) {
                float d2;
                if (ped == cj || ped == p2 || g_ours.count(ped) || vehicleOf(ped) || !near(ped, d2) || puppet::isPlayerEntity(ped) ||
                    !specialShared(r16(ped + 0x22u)))
                    return;
                Rec r{};
                r.id = (uint16_t)h, r.kind = 0, r.pedType = (uint8_t)r32(ped + kPedType);
                r.model = r16(ped + 0x22u), r.driverModel = -1;
                r.health = (int16_t)std::clamp(rf(ped + kPedHealth), -1000.0f, 30000.0f);
                fill(r, ped);
                found.push_back({d2, r});
            });
            walk(::gtasa::addr::kVehPoolPtr, kVehSize, [&](uint32_t veh, uint32_t h) {
                float d2;
                const int model = r16(veh + 0x22u);
                if (isTrain(model) || g_ours.count(veh) || g_localCars.count(veh) || !near(veh, d2) || puppet::isPlayerEntity(veh) || playerIn(veh, cj, p2))
                    return;
                const uint32_t drv = r32(veh + kVehDriver);
                if (drv && g_ours.count(drv))
                    return;
                Rec r{};
                r.id = (uint16_t)h, r.kind = 1, r.model = (int16_t)model;
                r.driverModel = inRam(drv) ? r16(drv + 0x22u) : (int16_t)-1;
                r.pedType = inRam(drv) ? (uint8_t)r32(drv + kPedType) : 0;
                if (!specialShared(r.driverModel))
                    return; // a special character drives: not shared (specialPed)
                std::memcpy(r.colours, ram() + veh + kVehColours, 2);
                r.health = (int16_t)std::clamp(rf(veh + kVehHealth), -1000.0f, 30000.0f);
                fill(r, veh);
                if (!host && keptCar(veh, h))
                    r.id |= kKeptBit;
                found.push_back({d2, r});
            });
            if (found.size() > kMaxRecs)
                for (auto &f : found)
                    if (g_lastSent.count((uint32_t)f.second.kind << 16 | (f.second.id & (uint16_t)~kKeptBit)))
                        f.first *= kKeepBias * kKeepBias; // squared distances
            std::sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
            if (found.size() > kMaxRecs)
                found.resize(kMaxRecs);
            g_lastSent.clear();
            for (const auto &f : found)
                g_lastSent.insert((uint32_t)f.second.kind << 16 | (f.second.id & (uint16_t)~kKeptBit));
            std::lock_guard<std::mutex> lock(g_mu);
            g_snapshot.clear();
            if (host) // the time of day and the weather ride along as a record of their own
            {
                Rec clock{};
                clock.id = 0xFFFFu, clock.kind = 2;
                clock.model = (int16_t)(ram()[::gtasa::addr::kClockHours] * 60 + ram()[::gtasa::addr::kClockMinutes]);
                clock.driverModel = r16(::gtasa::addr::kOldWeather);
                clock.fwd[0] = r16(::gtasa::addr::kNewWeather);
                clock.fwd[1] = r16(::gtasa::addr::kForcedWeather);
                g_snapshot.push_back(clock);
            }
            for (auto &f : found)
                g_snapshot.push_back(f.second);
        }

        void deleteCopy(Copy &c)
        {
            if (c.released)
                return;
            if (c.driverHandle && pedOf(c.driverHandle))
                script::call(0x009B, {Arg::integer((int32_t)c.driverHandle)}, [](const script::Result &) {});
            if (c.handle && entOf(c.kind, c.handle))
                script::call(c.kind == 1 ? 0x00A6 : 0x009B, {Arg::integer((int32_t)c.handle)}, [](const script::Result &) {});
            ++g_removed;
        }

        void killPed(uint32_t handle) // health to nothing, and the game's own death
        {
            if (const uint32_t e = pedOf(handle))
                wf(e + kPedHealth, 0.0f);
            script::call(0x0321, {Arg::integer((int32_t)handle)}, [](const script::Result &) {}); // KILL_CHAR
        }

        void makeCopy(const Rec &r, std::shared_ptr<Copy> c)
        {
            c->making = true;
            ++g_creating;
            auto fail = [c](const script::Result &) {
                c->making = false, c->failed = true;
                --g_creating;
            };
            const float x = r.pos[0], y = r.pos[1], z = r.pos[2];
            const int model = r.model, dmodel = r.driverModel, ptype = r.pedType ? r.pedType : 4;
            const bool car = r.kind == 1;
            const uint8_t c1 = r.colours[0], c2 = r.colours[1];
            script::call(0x0247, {Arg::integer(model)}, [=](const script::Result &a) {
                if (!a.ok)
                    return fail(a);
                if (car && dmodel >= 0)
                    script::call(0x0247, {Arg::integer(dmodel)}, [](const script::Result &) {});
                script::call(0x038B, {}, [=](const script::Result &b) {
                    if (!b.ok)
                        return fail(b);
                    auto made = [=](const script::Result &m) {
                        if (!m.ok || m.out.empty() || !m.out[0].asInt())
                            return fail(m);
                        c->handle = (uint32_t)m.out[0].asInt();
                        if (const uint32_t ent = entOf(c->kind, c->handle))
                        {
                            g_ours.insert(ent);
                            // a car copy is steered to where its owner says; its own bumps against scenery (or a drop through a floor
                            // while collision streams in) are not real damage, and reporting them back blew up the owner's car
                            if (c->kind == 1 && inRam(ent + ::gtasa::addr::kPhysProofs))
                                wram()[ent + ::gtasa::addr::kPhysProofs] |= kCopyCarProofs;
                        }
                        ++g_made;
                        if (!car || dmodel < 0)
                        {
                            c->making = false;
                            --g_creating;
                            return;
                        }
                        script::call(0x0229, {Arg::integer((int32_t)c->handle), Arg::integer(c1), Arg::integer(c2)}, [](const script::Result &) {});
                        script::call(0x0129, {Arg::integer((int32_t)c->handle), Arg::integer(ptype), Arg::integer(dmodel), Arg::out()},
                                     [c](const script::Result &d) {
                                         if (d.ok && !d.out.empty())
                                             c->driverHandle = (uint32_t)d.out[0].asInt();
                                         if (const uint32_t de = c->driverHandle ? pedOf(c->driverHandle) : 0u)
                                             g_ours.insert(de);
                                         c->making = false;
                                         --g_creating;
                                     });
                    };
                    if (car)
                        script::call(0x00A5, {Arg::integer(model), Arg::real(x), Arg::real(y), Arg::real(z), Arg::out()}, made);
                    else
                        script::call(0x009A, {Arg::integer(ptype), Arg::integer(model), Arg::real(x), Arg::real(y), Arg::real(z), Arg::out()}, made);
                });
            });
        }

        void sendHit(const Copy &c, float health, bool take)
        {
            Hit h{};
            h.owner = (uint8_t)c.owner, h.kind = c.kind, h.id = c.id;
            h.health = (int16_t)std::clamp(health, -1000.0f, 30000.0f), h.take = take ? 1 : 0;
            std::lock_guard<std::mutex> lock(g_mu);
            if (g_hitsOut.size() < 256)
                g_hitsOut.push_back(h);
            ++g_hitsSent;
        }

        // health both ways: a drop here goes to the owner; the owner's lower health comes here (a kill: the game's death)
        void syncHealth(Copy &c, uint32_t e, const Rec &r)
        {
            const float cur = healthOf(c.kind, e);
            if (c.health >= 0 && cur < c.health - 0.5f && g_frame >= c.hitAt && cur < r.health)
            {
                c.hitAt = g_frame + 5;
                sendHit(c, cur, false);
            }
            if (r.health < cur - 0.5f)
            {
                if (c.kind == 0 && r.health <= 0 && cur > 0)
                    killPed(c.handle);
                else
                    wf(e + (c.kind == 1 ? kVehHealth : kPedHealth), (float)r.health);
            }
            c.health = healthOf(c.kind, e);
        }

        // a copy where the owner's one is now (its last position moved on by its speed)
        void steer(Copy &c, const Heard &h)
        {
            const uint32_t e = entOf(c.kind, c.handle);
            if (!e)
                return;
            const Rec &r = h.rec;
            syncHealth(c, e, r);
            if (c.kind == 0 && held(c.owner, c.id)) // [sa] emotes: a copy in a gang war fights here; health still goes both ways
                return;
            const float steps = std::min(0.5f, std::chrono::duration<float>(Clock::now() - h.at).count()) * 50.0f;
            float move[3], target[3], fwd[3], up[3];
            for (int k = 0; k < 3; ++k)
                move[k] = r.move[k] / 16384.0f, target[k] = r.pos[k] + move[k] * steps, fwd[k] = r.fwd[k] / 32767.0f, up[k] = r.up[k] / 32767.0f;
            const uint32_t m = r32(e + 0x14u), pa = posAddr(e);
            float err[3], d2 = 0;
            for (int k = 0; k < 3; ++k)
                err[k] = target[k] - rf(pa + 4u * (uint32_t)k), d2 += err[k] * err[k];
            if (c.kind == 1)
            {
                if (!inRam(m) || rf(e + kVehHealth) <= 0.0f) // a wreck stays where it blew up
                    return;
                const float right[3] = {fwd[1] * up[2] - fwd[2] * up[1], fwd[2] * up[0] - fwd[0] * up[2], fwd[0] * up[1] - fwd[1] * up[0]};
                for (int k = 0; k < 3; ++k)
                {
                    wf(m + 4u * (uint32_t)k, right[k]), wf(m + 0x10u + 4u * (uint32_t)k, fwd[k]), wf(m + 0x20u + 4u * (uint32_t)k, up[k]);
                    wf(e + 0x50u + 4u * (uint32_t)k, 0.0f);
                }
                if (d2 > 36.0f)
                {
                    for (int k = 0; k < 3; ++k)
                        wf(m + 0x30u + 4u * (uint32_t)k, target[k]), wf(e + 0x44u + 4u * (uint32_t)k, move[k]);
                    ++g_snaps;
                }
                else
                    for (int k = 0; k < 3; ++k)
                        wf(e + 0x44u + 4u * (uint32_t)k, move[k] + err[k] / 12.0f);
                return;
            }
            // a person: dead ones lie where they are; far off: put there; walking or running: told to go a little ahead
            if (rf(e + kPedHealth) <= 0.0f)
                return;
            if (d2 > 16.0f)
            {
                for (int k = 0; k < 3; ++k)
                    wf(pa + 4u * (uint32_t)k, target[k]);
                ++g_snaps;
                return;
            }
            const float speed = std::sqrt(move[0] * move[0] + move[1] * move[1]) * 50.0f; // m/s
            if (speed > 0.4f)
            {
                if (g_frame >= c.taskAt)
                {
                    c.taskAt = g_frame + 10;
                    const float ahead = 50.0f * 0.8f;
                    script::call(0x05D3, {Arg::integer((int32_t)c.handle), Arg::real(target[0] + move[0] * ahead), Arg::real(target[1] + move[1] * ahead),
                                          Arg::real(target[2]), Arg::integer(speed > 3.5f ? 6 : 4), Arg::integer(2000)},
                                 [](const script::Result &) {});
                }
            }
            else
            {
                if (d2 > 0.25f)
                    for (int k = 0; k < 2; ++k)
                        wf(pa + 4u * (uint32_t)k, rf(pa + 4u * (uint32_t)k) + 0.1f * err[k]);
                if (g_frame >= c.headingAt && (fwd[0] || fwd[1]))
                {
                    c.headingAt = g_frame + 30;
                    const float deg = std::atan2(-fwd[0], fwd[1]) * 57.29578f;
                    script::call(0x0173, {Arg::integer((int32_t)c.handle), Arg::real(deg < 0 ? deg + 360.0f : deg)}, [](const script::Result &) {});
                }
            }
        }

        // [sa] JOINFREEZE: a car within this of our CJ is never cleared. The delete is queued (a script call) and runs frames
        // later, so "nobody is in it" can be stale by then: CJ getting on a bike next to him (a mission's BMX, a car just
        // left by a mission that ended) lost it mid-way, and was left with no task at all; the game's follow camera then called
        // a virtual on that missing task and the game thread ended (Windows joiner, 0.4.1: "[guest-branch:missing-target]
        // source=0x209418" right after "[coopstory] mission 2 ended").
        constexpr float kKeepNearCj = 12.0f;
        // CPed::m_nCreatedBy (sa_puppet: the byte at +0x4BC), 2: made by a script (a mission's people)
        constexpr uint32_t kPedCreatedBy = 0x4BCu;
        constexpr uint8_t kCreatedByMission = 2u;

        // while another player's streets stand in for ours: our own people and cars go (a few each pass), except the
        // police and crews there for our player, the people and cars our own scripts made (a joiner's own mission), and
        // whatever is right next to our CJ
        void clearLocal(uint32_t cj)
        {
            int budget = 4;
            const uint32_t p2 = r32(::gtasa::addr::kPlayersPed + 0x1BCu);
            const bool wanted = wantedLevel(cj) > 0;
            const uint32_t cp = posAddr(cj), cjVeh = r32(cj + kPedVehicle); // the car CJ is in, getting in or last left
            const float me[3] = {rf(cp), rf(cp + 4), rf(cp + 8)};
            auto nearCj = [&](uint32_t e) {
                const uint32_t pa = posAddr(e);
                const float dx = rf(pa) - me[0], dy = rf(pa + 4) - me[1], dz = rf(pa + 8) - me[2];
                return dx * dx + dy * dy + dz * dz < kKeepNearCj * kKeepNearCj;
            };
            walk(::gtasa::addr::kVehPoolPtr, kVehSize, [&](uint32_t veh, uint32_t h) {
                const int model = r16(veh + 0x22u);
                if (budget <= 0 || g_ours.count(veh) || g_localCars.count(veh) || puppet::isPlayerEntity(veh) || isTrain(model) || playerIn(veh, cj, p2) ||
                    keptCar(veh, h) || veh == cjVeh || nearCj(veh))
                    return;
                const uint32_t drv = r32(veh + kVehDriver);
                if ((drv && g_ours.count(drv)) || (wanted && (emergencyCar(model) || (inRam(drv) && emergencyPed(r16(drv + 0x22u))))))
                    return;
                --budget, ++g_cleared;
                script::call(0x00A6, {Arg::integer((int32_t)h)}, [](const script::Result &) {});
            });
            walk(::gtasa::addr::kPedPoolPtr, kPedSize, [&](uint32_t ped, uint32_t h) {
                if (budget <= 0 || ped == cj || ped == p2 || g_ours.count(ped) || vehicleOf(ped) || puppet::isPlayerEntity(ped) ||
                    (wanted && emergencyPed(r16(ped + 0x22u))) || ram()[ped + kPedCreatedBy] == kCreatedByMission)
                    return;
                --budget, ++g_cleared;
                script::call(0x009B, {Arg::integer((int32_t)h)}, [](const script::Result &) {});
            });
        }

        // what other games did to ours
        void applyHits(const std::vector<Hit> &hits, uint32_t cj)
        {
            const uint32_t p2 = r32(::gtasa::addr::kPlayersPed + 0x1BCu);
            for (const Hit &in : hits)
            {
                Hit hh = in;
                if (hh.kind == 1)
                    hh.id &= (uint16_t)~kKeptBit; // a marked copy's hit comes back with the kept bit; the real car's handle has none
                const Hit &h = hh;
                const uint32_t e = entOf(h.kind, h.id);
                if (!e || g_ours.count(e))
                    continue;
                ++g_hitsApplied;
                if (h.take && h.kind == 1)
                {
                    if (playerIn(e, cj, p2))
                        continue;
                    ++g_taken;
                    for (uint32_t i = 0; i < 4; ++i) // its people go with it
                        if (const uint32_t o = r32(e + kVehDriver + 4u * i))
                            if (const uint32_t oh = handle(::gtasa::addr::kPedPoolPtr, kPedSize, o))
                                script::call(0x009B, {Arg::integer((int32_t)oh)}, [](const script::Result &) {});
                    script::call(0x00A6, {Arg::integer((int32_t)h.id)}, [](const script::Result &) {});
                    continue;
                }
                const float cur = healthOf(h.kind, e);
                if (h.health >= cur)
                    continue;
                if (h.kind == 0 && h.health <= 0)
                    killPed(h.id);
                else
                    wf(e + (h.kind == 1 ? kVehHealth : kPedHealth), (float)h.health);
            }
        }

        void dropAll()
        {
            for (auto &c : g_copies)
                if (!c.second->making)
                    deleteCopy(*c.second);
            g_copies.clear();
            g_ours.clear();
        }

        void frame()
        {
            ++g_frame;
            bool online;
            int myId;
            std::vector<Player> others;
            std::vector<Hit> hitsIn;
            std::map<uint32_t, Heard> heard;
            Rec clock{};
            {
                std::lock_guard<std::mutex> lock(g_mu);
                online = g_online, myId = g_myId, others = g_others;
                hitsIn.swap(g_hitsIn);
                const auto now = Clock::now();
                for (auto it = g_heard.begin(); it != g_heard.end();)
                    it = now - it->second.at > std::chrono::milliseconds(1500) ? g_heard.erase(it) : std::next(it);
                heard = g_heard;
                if (g_clockNew)
                    clock = g_clock, g_clockNew = false;
            }
            if (!online || myId < 0)
            {
                if (g_authority != -1 || !g_copies.empty()) // left the game: the world is this game's own again
                {
                    g_authority = -1;
                    population::setOnlineSuppressed(false);
                    dropAll();
                }
                return;
            }
            const uint32_t cj = r32(::gtasa::addr::kPlayersPed);
            if (!inRam(cj))
                return;
            const uint32_t cp = posAddr(cj);
            const float me[3] = {rf(cp), rf(cp + 4), rf(cp + 8)};
            if (const uint32_t v = vehicleOf(cj))
            {
                if (g_localCars.size() > 16)
                    g_localCars.clear();
                if (!g_ours.count(v))
                    g_localCars.insert(v);
            }
            // the host's time of day and weather: one sky for everyone
            if (clock.kind == 2 && myId != 0)
            {
                const int mine = ram()[::gtasa::addr::kClockHours] * 60 + ram()[::gtasa::addr::kClockMinutes];
                int d = std::abs(mine - clock.model);
                d = std::min(d, 1440 - d);
                if (d > 2)
                    wram()[::gtasa::addr::kClockHours] = (uint8_t)(clock.model / 60), wram()[::gtasa::addr::kClockMinutes] = (uint8_t)(clock.model % 60);
                const int16_t w[3] = {clock.driverModel, clock.fwd[0], clock.fwd[1]};
                const uint32_t at[3] = {::gtasa::addr::kOldWeather, ::gtasa::addr::kNewWeather, ::gtasa::addr::kForcedWeather};
                for (int i = 0; i < 3; ++i)
                    if (r16(at[i]) != w[i])
                        std::memcpy(wram() + at[i], &w[i], 2);
            }
            // whose streets: the lowest id near us, when lower than ours, and in the same interior as us (or outside, as we are). A
            // player in a shop or a restaurant has its own people there; the streets outside are someone else's business.
            const uint8_t here = (uint8_t)(r32(::gtasa::addr::kCurrArea) & 0xFFu);
            uint8_t areaOf[256] = {};
            int authority = -1;
            for (const Player &p : others)
            {
                if (p.id >= 0 && p.id < 256)
                    areaOf[p.id] = p.area;
                const float dx = p.x - me[0], dy = p.y - me[1];
                const float range = p.id == g_authority ? kLeaveRange : kShareRange; // the current one keeps it a little further
                if (p.id < myId && p.area == here && dx * dx + dy * dy < range * range && (authority < 0 || p.id < authority))
                    authority = p.id;
            }
            if (authority != g_authority)
            {
                g_authority = authority;
                population::setOnlineSuppressed(authority >= 0);
            }
            if (authority >= 0 && g_frame % 15 == 0)
                clearLocal(cj);
            applyHits(hitsIn, cj);
            if (const auto now = Clock::now(); now - g_collectedAt >= std::chrono::milliseconds(kCollectEveryMs))
                g_collectedAt = now, collectOwn(cj, myId == 0);
            // which of the others' to show: the streets' owner's all, everyone's police and crews
            auto wanted = [&](const Heard &h) {
                if (specialRec(h.rec)) // an older game may still send one
                    return false;
                const bool kept = h.rec.kind == 1 && (h.rec.id & kKeptBit);
                if (h.owner != authority && !emergency(h.rec) && !kept)
                    return false;
                if (h.owner >= 0 && h.owner < 256 && areaOf[h.owner] != here) // the owner is inside somewhere else (or outside while we are in)
                    return false;
                const float dx = h.rec.pos[0] - me[0], dy = h.rec.pos[1] - me[1];
                return dx * dx + dy * dy < kCopyRange * kCopyRange;
            };
            for (auto it = g_copies.begin(); it != g_copies.end();)
            {
                Copy &c = *it->second;
                if (c.making)
                {
                    ++it;
                    continue;
                }
                const auto h = heard.find(it->first);
                const bool drop = c.failed || h == heard.end() || h->second.rec.kind != c.kind || h->second.rec.model != c.model || !wanted(h->second) ||
                                  // a car someone got into or out of: made again with (or without) its driver, since only makeCopy
                                  // adds one (live: Big Smoke and Sweet vanished on friends' games as they got on their bikes)
                                  (c.kind == 1 && h->second.rec.driverModel != c.driverModel);
                const uint32_t e = c.handle ? entOf(c.kind, c.handle) : 0u;
                if (!c.released && c.kind == 1 && e && vehicleOf(cj) == e) // got in: ours from now on; the owner removes its own
                {
                    c.released = true;
                    g_ours.erase(e);
                    if (c.driverHandle)
                        if (const uint32_t de = pedOf(c.driverHandle))
                            g_ours.erase(de);
                    g_localCars.insert(e);
                    sendHit(c, 0, true);
                }
                if (c.released || drop || !e)
                {
                    if (e && !c.released)
                        g_ours.erase(e);
                    if (!c.released)
                        deleteCopy(c);
                    it = g_copies.erase(it);
                    continue;
                }
                steer(c, h->second);
                ++it;
            }
            // new copies, nearest first
            std::vector<std::pair<float, uint32_t>> todo;
            const auto nowc = Clock::now();
            for (auto it = g_claimed.begin(); it != g_claimed.end();)
                it = nowc >= it->second ? g_claimed.erase(it) : std::next(it);
            for (auto &h : heard)
                if (!g_copies.count(h.first) && !g_claimed.count(h.first) && wanted(h.second))
                {
                    const float dx = h.second.rec.pos[0] - me[0], dy = h.second.rec.pos[1] - me[1];
                    todo.push_back({dx * dx + dy * dy, h.first});
                }
            std::sort(todo.begin(), todo.end());
            for (auto &t : todo)
            {
                if (g_creating >= kMaxCreating)
                    break;
                const Heard &h = heard[t.second];
                auto c = std::make_shared<Copy>();
                c->owner = h.owner, c->id = h.rec.id, c->kind = h.rec.kind, c->model = h.rec.model, c->driverModel = h.rec.driverModel;
                g_copies[t.second] = c;
                makeCopy(h.rec, c);
            }
        }

        std::string describe()
        {
            size_t snap, heard;
            int myId;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                snap = g_snapshot.size(), heard = g_heard.size(), myId = g_myId;
            }
            int peds = 0, cars = 0, making = 0;
            for (auto &c : g_copies)
                (c.second->kind ? cars : peds) += c.second->handle ? 1 : 0, making += c.second->making;
            char buf[400];
            std::snprintf(buf, sizeof buf,
                          "ok me=%d streets=%d suppressed=%d shared=%zu heard=%zu copies peds=%d cars=%d making=%d made=%u removed=%u cleared=%u snaps=%u hits sent=%u applied=%u taken=%u",
                          myId, g_authority, population::onlineSuppressed() ? 1 : 0, snap, heard, peds, cars, making, g_made, g_removed, g_cleared, g_snaps, g_hitsSent,
                          g_hitsApplied, g_taken);
            return buf;
        }
    }

    uint32_t claimCar(int model, float x, float y, float z, const std::vector<uint32_t> &skip)
    {
        if (!ram())
            return 0;
        constexpr float kNear2 = 5.0f * 5.0f;
        auto near = [&](uint32_t e) {
            const uint32_t pa = posAddr(e);
            const float dx = rf(pa) - x, dy = rf(pa + 4) - y, dz = rf(pa + 8) - z;
            return dx * dx + dy * dy + dz * dz < kNear2;
        };
        auto empty = [&](uint32_t v) {
            for (uint32_t i = 0; i < 4; ++i)
                if (r32(v + kVehDriver + 4u * i))
                    return false;
            return true;
        };
        auto usable = [&](uint32_t v) {
            return v && r16(v + 0x22u) == model && rf(v + kVehHealth) > 0.0f && near(v) &&
                   std::find(skip.begin(), skip.end(), v) == skip.end();
        };
        const auto until = Clock::now() + std::chrono::seconds(4);
        uint32_t best = 0;
        // this game's copy of the owner's car: the owner stopped sharing it when its player got in
        for (auto &kv : g_copies)
        {
            Copy &c = *kv.second;
            if (c.kind != 1 || c.released || c.making || !c.handle)
                continue;
            const uint32_t e = carOf(c.handle);
            if (!usable(e))
                continue;
            const uint32_t de = c.driverHandle ? pedOf(c.driverHandle) : 0u;
            c.released = true; // the frame's pass drops the entry without deleting the car (deleteCopy does nothing now)
            g_ours.erase(e);
            g_claimed[kv.first] = until;
            if (!best && !de && empty(e))
            {
                best = e;
                continue;
            }
            // a copy with its driver (or a second one): it goes, the puppet's car is made in its place
            if (de)
                g_ours.erase(de), script::call(0x009B, {Arg::integer((int32_t)c.driverHandle)}, [](const script::Result &) {});
            script::call(0x00A6, {Arg::integer((int32_t)c.handle)}, [](const script::Result &) {});
            ++g_removed;
        }
        if (best)
            return best;
        // this game's own car (a remote player got into it on their screen): the one already there, not a second one
        const uint32_t cj = r32(::gtasa::addr::kPlayersPed);
        float bestD = kNear2;
        walk(::gtasa::addr::kVehPoolPtr, kVehSize, [&](uint32_t veh, uint32_t) {
            if (!usable(veh) || g_ours.count(veh) || !empty(veh) || vehicleOf(cj) == veh || isTrain(model))
                return;
            const uint32_t pa = posAddr(veh);
            const float dx = rf(pa) - x, dy = rf(pa + 4) - y, dz = rf(pa + 8) - z, d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < bestD)
                bestD = d2, best = veh;
        });
        return best;
    }

    void noteTrainerCar(uint32_t veh)
    {
        if (!ram())
            return;
        if (g_spawnedCars.size() > 64) // forget the ones that are gone
            for (auto it = g_spawnedCars.begin(); it != g_spawnedCars.end();)
                it = carOf(*it) ? std::next(it) : g_spawnedCars.erase(it);
        if (const uint32_t h = handle(::gtasa::addr::kVehPoolPtr, kVehSize, veh))
            g_spawnedCars.insert(h);
    }

    void setPlayers(bool online, int myId, const std::vector<Player> &others)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_online = online, g_myId = myId, g_others = others;
        if (!online)
            g_heard.clear(), g_snapshot.clear(), g_hitsOut.clear(), g_hitsIn.clear();
    }

    void snapshot(std::vector<Rec> &out)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        out = g_snapshot;
    }

    uint32_t copyHandle(int owner, uint16_t id)
    {
        const auto it = g_copies.find(recKey(0, owner, id));
        return it != g_copies.end() && it->second->kind == 0 && !it->second->released ? it->second->handle : 0u;
    }
    bool isCopy(uint32_t ent) { return g_ours.count(ent) != 0; }
    bool copyKey(uint32_t handle, int &owner, uint16_t &id)
    {
        for (const auto &c : g_copies)
            if (c.second->kind == 0 && !c.second->released && c.second->handle == handle)
            {
                owner = c.second->owner, id = c.second->id;
                return true;
            }
        return false;
    }
    void setHold(int owner, uint16_t id, bool on)
    {
        if (on)
            g_held.insert((uint32_t)owner << 16 | id);
        else
            g_held.erase((uint32_t)owner << 16 | id);
    }

    void received(int owner, const Rec *recs, size_t n)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        const auto now = Clock::now();
        for (size_t i = 0; i < n; ++i)
            if (recs[i].kind == 2)
            {
                if (owner == 0)
                    g_clock = recs[i], g_clockNew = true;
            }
            else
                g_heard[recKey(recs[i].kind, owner, recs[i].id)] = Heard{recs[i], owner, now};
    }

    void takeHits(std::vector<Hit> &out)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        out.swap(g_hitsOut);
        g_hitsOut.clear();
    }

    void hitReceived(const Hit &h)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_hitsIn.size() < 256)
            g_hitsIn.push_back(h);
    }

    void peopleNear(float x, float y, float z, float radius, std::vector<Person> &out)
    {
        out.clear();
        int myId;
        bool online;
        {
            std::lock_guard<std::mutex> lock(g_mu);
            online = g_online, myId = g_myId;
        }
        const uint32_t cj = r32(::gtasa::addr::kPlayersPed);
        if (!online || myId < 0 || !ram() || !inRam(cj))
            return;
        const uint32_t p2 = r32(::gtasa::addr::kPlayersPed + 0x1BCu);
        std::map<uint32_t, const Copy *> copyOf; // entity -> its copy
        for (const auto &c : g_copies)
            if (c.second->kind == 0 && c.second->handle && !c.second->released)
                if (const uint32_t e = pedOf(c.second->handle))
                    copyOf[e] = c.second.get();
        walk(::gtasa::addr::kPedPoolPtr, kPedSize, [&](uint32_t ped, uint32_t h) {
            if (ped == cj || ped == p2 || vehicleOf(ped) || rf(ped + kPedHealth) <= 0.0f || emergencyPed(r16(ped + 0x22u)) || puppet::isPlayerEntity(ped))
                return;
            const uint32_t pa = posAddr(ped);
            Person p{};
            p.x = rf(pa), p.y = rf(pa + 4), p.z = rf(pa + 8);
            const float dx = p.x - x, dy = p.y - y, dz = p.z - z;
            p.d2 = dx * dx + dy * dy + dz * dz;
            if (p.d2 > radius * radius)
                return;
            const float mx = rf(ped + 0x44u), my = rf(ped + 0x48u);
            p.standing = mx * mx + my * my < 0.0004f; // under 1 m/s
            p.handle = h;
            const auto c = copyOf.find(ped);
            if (c != copyOf.end())
                p.owner = c->second->owner, p.id = c->second->id, p.own = false;
            else if (g_ours.count(ped))
                return; // a copy's driver
            else
                p.owner = myId, p.id = (uint16_t)h, p.own = true;
            out.push_back(p);
        });
    }

    // ---- story intro while online ------------------------------------------------------------------------------------
    // The story script INT starts "Big Smoke" (mission INTRO1) when a fresh-game CJ stands on foot on the marker outside
    // his front door on Grove Street, and INTRO2 at its own marker once INTRO1 is done. Each game runs its own story, so in
    // a multiplayer session the host's story is the group's (sa_coopstory.h): on the host nothing is held back and this only
    // logs when it happens ([sa-intro], once per session per marker) for the harness (tools/mp/chaos.py frontdoor); a joiner's
    // own mission markers, this one included, are held back by sa_coopstory (missionTriggers).
    // SA_MP_INTRO_BLOCK=1 holds the two marker checks back while online (INT sees "not there"): only the running script's
    // condition byte changes, between two of its commands in one tick, so nothing of it can reach a save. Offline the
    // story runs as before either way.
    //
    // Timing: CRunningScript::ProcessOneCommand reads the opcode and moves the script's IP past it, then returns; the
    // caller runs the command's handler afterwards. So the marker check's result is only there when INT's next command
    // (004D GOTO_IF_FALSE) starts, and that is where it is read (and, with the block on, cleared).
    constexpr uint32_t kOffScriptName = 0x08, kOffScriptIp = 0x14, kOffScriptCond = 0xC5;
    constexpr uint16_t kOpLocateCharOnFoot3D = 0x00FF;
    constexpr uint16_t kIntro1MarkerX = 1836, kIntro2MarkerX = 1860; // INT's marker globals ($1836.. and $1860..)
    PS2Runtime::RecompiledFunction o_processOneCommand = nullptr;
    bool g_introBlock = false;
    uint32_t g_introPending = 0;  // INT script whose marker check just started (game thread)
    uint16_t g_introPendingX = 0; // its marker ($1836 INTRO1 / $1860 INTRO2)
    uint32_t g_introHeld = 0;     // game thread
    uint8_t g_introLogged = 0;    // markers logged this session: 1 INTRO1, 2 INTRO2 (game thread)
    bool g_introWasOnline = false;

    uint16_t r16u(uint32_t a)
    {
        uint16_t v = 0;
        if (ram() && sa_guest::inSpan(a, 2))
            std::memcpy(&v, ram() + a, 2);
        return v;
    }

    bool sessionOnline() { return net::status().running; }

    // [script] is about to run INT's LOCATE_CHAR_ON_FOOT_3D on one of the two intro markers
    // returns the marker global (kIntro1MarkerX / kIntro2MarkerX), 0 when it is not
    uint16_t introMarkerCheck(uint32_t script)
    {
        if (!inRam(script) || !ram())
            return 0;
        static const char kInt[4] = {'i', 'n', 't', '\0'}; // the game keeps script names in lower case
        if (std::memcmp(ram() + script + kOffScriptName, kInt, sizeof kInt) != 0)
            return 0;
        const uint32_t ip = r32(script + kOffScriptIp);
        if (!inRam(ip + 8) || (r16u(ip) & 0x7FFFu) != kOpLocateCharOnFoot3D)
            return 0;
        // operands: char ($12: type 2 + u16), then x (type 2 + u16 global offset)
        if (ram()[ip + 5] != 2)
            return 0;
        const uint16_t x = r16u(ip + 6);
        return x == kIntro1MarkerX || x == kIntro2MarkerX ? x : 0;
    }

    PS2_GUEST_CC void hProcessOneCommand(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (ctx->pc == ::gtasa::addr::kFnProcessOneCommand)
        {
            const uint32_t script = getRegU32(ctx, 4);
            if (g_introPending && script == g_introPending)
            {
                const uint16_t marker = g_introPendingX;
                g_introPending = 0;
                const bool online = sessionOnline();
                if (online != g_introWasOnline)
                    g_introWasOnline = online, g_introLogged = 0, g_introHeld = 0; // logs once per session
                if (online && inRam(script) && ram() && ram()[script + kOffScriptCond] != 0)
                {
                    const char *mission = marker == kIntro1MarkerX ? "INTRO1 (Big Smoke)" : "INTRO2 (Ryder)";
                    // a joiner's own story (this marker too) is held by sa_coopstory's mission triggers; here only the opt-in block
                    if (g_introBlock)
                    {
                        wram()[script + kOffScriptCond] = 0; // "not on the marker": INT waits and checks again
                        if (g_introHeld++ == 0)
                            std::fprintf(stderr, "[sa-intro] online: story intro at CJ's front door held back while in multiplayer (%s, SA_MP_INTRO_BLOCK=1)\n", mission);
                    }
                    else if (!coopstory::holdOwnStory() && !(g_introLogged & (marker == kIntro1MarkerX ? 1 : 2))) // a joiner's is held (coopstory)
                    {
                        g_introLogged |= marker == kIntro1MarkerX ? 1 : 2;
                        std::fprintf(stderr, "[sa-intro] online: story mission %s starts at CJ's front door\n", mission);
                    }
                }
            }
            if (const uint16_t marker = introMarkerCheck(script))
                g_introPending = script, g_introPendingX = marker;
            coopstory::observe(script); // missions and cutscenes starting (sa_coopstory.h)
            puppet::observeScript(script); // [sa] CJ taking his phone out or putting it away (sa_puppet.h)
        }
        o_processOneCommand(rdram, ctx, runtime);
    }

    void install(PS2Runtime &runtime)
    {
        trainer::addFrameCallback(frame);
        g_introBlock = sa_env::nonZero("SA_MP_INTRO_BLOCK"); // off by default: story missions play online
        core::hook::replace(runtime, ::gtasa::addr::kFnProcessOneCommand, &hProcessOneCommand, o_processOneCommand, "intro");
        ps2control::addCommand("networld", [](const std::string &, ps2control::Reply reply) {
            if (!trainer::postGuest([reply](uint32_t, uint32_t, int) { // on the game thread: the copies are its
                    reply(describe());
                    return trainer::GuestStep{};
                }))
                reply("error the game is not ready");
        });
    }
}

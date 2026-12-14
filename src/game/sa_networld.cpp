// [sa] Online co-op: the shared world (see sa_networld.h).
#include "game/sa_networld.h"
#include "game/sa_addr.h"
#include "game/sa_guest.h"
#include "game/sa_population.h"
#include "game/sa_puppet.h"
#include "game/sa_script.h"
#include "game/sa_trainer.h"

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
        constexpr uint32_t kVehDriver = 0x468u, kVehPassengers = 0x46Cu, kVehColours = ::gtasa::addr::kVehColours;
        constexpr float kCopyRange = kShareRange + 50.0f; // a joiner shows the host's people and cars this near itself
        constexpr int kMaxCreating = 2;                    // copies being made at once (each loads its models)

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
        uint32_t entityOf(uint32_t poolPtr, uint32_t size, uint32_t handle) // 0 when the handle no longer names a live one
        {
            const uint32_t pool = r32(poolPtr), objs = r32(pool), flags = r32(pool + 4), n = r32(pool + 8);
            const uint32_t s = handle >> 8;
            if (!inRam(pool) || !inRam(flags) || s >= n || ram()[flags + s] != (handle & 0xFFu))
                return 0;
            return objs + s * size;
        }
        bool isTrain(int model) { return model == 449 || model == 537 || model == 538 || model == 569 || model == 570 || model == 590; }

        std::mutex g_mu;
        std::atomic<bool> g_host{false}, g_joiner{false};

        // ---- host ----------------------------------------------------------------------------------------------------
        std::vector<Rec> g_snapshot;
        std::set<uint32_t> g_cjCars; // cars the host's CJ drove: the joiners have them as his car copies
        uint32_t g_frame = 0;

        int16_t q(float v, float scale) { return (int16_t)std::clamp(std::lround(v * scale), -32767L, 32767L); }

        void hostCollect()
        {
            const uint32_t cj = r32(::gtasa::addr::kPlayersPed);
            if (!inRam(cj))
                return;
            if (const uint32_t v = vehicleOf(cj))
            {
                if (g_cjCars.size() > 16)
                    g_cjCars.clear();
                g_cjCars.insert(v);
            }
            const uint32_t cp = posAddr(cj);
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
            const uint32_t p2 = r32(::gtasa::addr::kPlayersPed + 0x1BCu);
            walk(::gtasa::addr::kPedPoolPtr, kPedSize, [&](uint32_t ped, uint32_t h) {
                float d2;
                if (ped == cj || ped == p2 || vehicleOf(ped) || !near(ped, d2) || puppet::isPlayerEntity(ped))
                    return;
                Rec r{};
                r.id = (uint16_t)h, r.kind = 0, r.pedType = (uint8_t)r32(ped + kPedType);
                r.model = r16(ped + 0x22u), r.driverModel = -1;
                fill(r, ped);
                found.push_back({d2, r});
            });
            walk(::gtasa::addr::kVehPoolPtr, kVehSize, [&](uint32_t veh, uint32_t h) {
                float d2;
                const int model = r16(veh + 0x22u);
                if (isTrain(model) || g_cjCars.count(veh) || !near(veh, d2) || puppet::isPlayerEntity(veh))
                    return;
                const uint32_t drv = r32(veh + kVehDriver);
                for (uint32_t i = 0; i < 4; ++i) // a player in it: theirs, synced as their car
                {
                    const uint32_t o = r32(veh + kVehDriver + 4u * i);
                    if (o && (o == cj || o == p2 || puppet::isPlayerEntity(o)))
                        return;
                }
                Rec r{};
                r.id = (uint16_t)h, r.kind = 1, r.model = (int16_t)model;
                r.driverModel = inRam(drv) ? r16(drv + 0x22u) : (int16_t)-1;
                r.pedType = inRam(drv) ? (uint8_t)r32(drv + kPedType) : 0;
                std::memcpy(r.colours, ram() + veh + kVehColours, 2);
                fill(r, veh);
                found.push_back({d2, r});
            });
            std::sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
            if (found.size() > kMaxRecs)
                found.resize(kMaxRecs);
            std::lock_guard<std::mutex> lock(g_mu);
            g_snapshot.clear();
            Rec clock{}; // the time of day and the weather ride along as a record of their own
            clock.id = 0xFFFFu, clock.kind = 2;
            clock.model = (int16_t)(ram()[::gtasa::addr::kClockHours] * 60 + ram()[::gtasa::addr::kClockMinutes]);
            clock.driverModel = r16(::gtasa::addr::kOldWeather);
            clock.fwd[0] = r16(::gtasa::addr::kNewWeather);
            clock.fwd[1] = r16(::gtasa::addr::kForcedWeather);
            g_snapshot.push_back(clock);
            for (auto &f : found)
                g_snapshot.push_back(f.second);
        }

        // ---- joiner --------------------------------------------------------------------------------------------------
        struct Heard
        {
            Rec rec;
            Clock::time_point at;
        };
        std::map<uint16_t, Heard> g_heard; // (g_mu) the host's latest, per id
        Rec g_clock{};
        bool g_clockNew = false;
        float g_hostPos[3] = {};
        bool g_hostPosKnown = false;

        struct Copy
        {
            uint8_t kind = 0;
            int16_t model = 0;
            uint32_t handle = 0, driverHandle = 0; // 0 while being made
            bool making = false, released = false, failed = false;
            uint32_t taskAt = 0, headingAt = 0;
        };
        std::map<uint16_t, std::shared_ptr<Copy>> g_copies; // game thread
        std::set<uint32_t> g_ours;                          // entities that are copies (game thread)
        int g_creating = 0;
        bool g_sharing = false;
        uint32_t g_made = 0, g_removed = 0, g_cleared = 0, g_snaps = 0;
        std::set<uint32_t> g_localCars; // cars the joiner's CJ drove: kept when the world is cleared

        void deleteCopy(Copy &c)
        {
            if (c.released)
                return;
            if (c.driverHandle && entityOf(::gtasa::addr::kPedPoolPtr, kPedSize, c.driverHandle))
                script::call(0x009B, {Arg::integer((int32_t)c.driverHandle)}, [](const script::Result &) {});
            if (c.handle)
            {
                const bool car = c.kind == 1;
                if (entityOf(car ? ::gtasa::addr::kVehPoolPtr : ::gtasa::addr::kPedPoolPtr, car ? kVehSize : kPedSize, c.handle))
                    script::call(car ? 0x00A6 : 0x009B, {Arg::integer((int32_t)c.handle)}, [](const script::Result &) {});
            }
            ++g_removed;
        }

        void makeCopy(uint16_t id, const Rec &r, std::shared_ptr<Copy> c)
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
                        const uint32_t ent = entityOf(car ? ::gtasa::addr::kVehPoolPtr : ::gtasa::addr::kPedPoolPtr, car ? kVehSize : kPedSize, c->handle);
                        if (ent)
                            g_ours.insert(ent);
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
                                         if (const uint32_t de = c->driverHandle ? entityOf(::gtasa::addr::kPedPoolPtr, kPedSize, c->driverHandle) : 0u)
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

        // a copy where the host's one is now (its last position moved on by its speed)
        void steer(Copy &c, const Heard &h)
        {
            const bool car = c.kind == 1;
            const uint32_t e = entityOf(car ? ::gtasa::addr::kVehPoolPtr : ::gtasa::addr::kPedPoolPtr, car ? kVehSize : kPedSize, c.handle);
            if (!e)
                return;
            const Rec &r = h.rec;
            const float steps = std::min(0.5f, std::chrono::duration<float>(Clock::now() - h.at).count()) * 50.0f;
            float move[3], target[3], fwd[3], up[3];
            for (int k = 0; k < 3; ++k)
                move[k] = r.move[k] / 16384.0f, target[k] = r.pos[k] + move[k] * steps, fwd[k] = r.fwd[k] / 32767.0f, up[k] = r.up[k] / 32767.0f;
            const uint32_t m = r32(e + 0x14u), pa = posAddr(e);
            float err[3], d2 = 0;
            for (int k = 0; k < 3; ++k)
                err[k] = target[k] - rf(pa + 4u * (uint32_t)k), d2 += err[k] * err[k];
            if (car)
            {
                if (!inRam(m))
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

        // the joiner's own people and cars near it go (the host's stand in for them); a few each pass
        void clearLocal(uint32_t cj)
        {
            int budget = 4;
            const uint32_t p2 = r32(::gtasa::addr::kPlayersPed + 0x1BCu);
            walk(::gtasa::addr::kVehPoolPtr, kVehSize, [&](uint32_t veh, uint32_t h) {
                if (budget <= 0 || g_ours.count(veh) || g_localCars.count(veh) || puppet::isPlayerEntity(veh) || isTrain(r16(veh + 0x22u)))
                    return;
                for (uint32_t i = 0; i < 4; ++i)
                {
                    const uint32_t o = r32(veh + kVehDriver + 4u * i);
                    if (o && (o == cj || o == p2 || puppet::isPlayerEntity(o) || g_ours.count(o)))
                        return;
                }
                --budget, ++g_cleared;
                script::call(0x00A6, {Arg::integer((int32_t)h)}, [](const script::Result &) {});
            });
            walk(::gtasa::addr::kPedPoolPtr, kPedSize, [&](uint32_t ped, uint32_t h) {
                if (budget <= 0 || ped == cj || ped == p2 || g_ours.count(ped) || vehicleOf(ped) || puppet::isPlayerEntity(ped))
                    return;
                --budget, ++g_cleared;
                script::call(0x009B, {Arg::integer((int32_t)h)}, [](const script::Result &) {});
            });
        }

        void dropAll()
        {
            for (auto &c : g_copies)
                if (!c.second->making)
                    deleteCopy(*c.second);
            g_copies.clear();
            g_ours.clear();
        }

        void joinerFrame()
        {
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
            std::map<uint16_t, Heard> heard;
            bool near = false;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                const auto now = Clock::now();
                for (auto it = g_heard.begin(); it != g_heard.end();)
                    it = now - it->second.at > std::chrono::milliseconds(1500) ? g_heard.erase(it) : std::next(it);
                heard = g_heard;
                if (g_hostPosKnown)
                {
                    const float dx = g_hostPos[0] - me[0], dy = g_hostPos[1] - me[1];
                    near = dx * dx + dy * dy < kShareRange * kShareRange;
                }
            }
            // the host's time of day and weather (whether near or not: one sky for everyone)
            Rec clock{};
            {
                std::lock_guard<std::mutex> lock(g_mu);
                if (g_clockNew)
                    clock = g_clock, g_clockNew = false;
            }
            if (clock.kind == 2)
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
            if (near != g_sharing)
            {
                g_sharing = near;
                population::setOnlineSuppressed(near);
                if (!near)
                    dropAll();
            }
            if (!g_sharing)
                return;
            if (g_frame % 15 == 0)
                clearLocal(cj);
            // copies to let go or remove
            for (auto it = g_copies.begin(); it != g_copies.end();)
            {
                Copy &c = *it->second;
                const auto h = heard.find(it->first);
                bool drop = h == heard.end() || h->second.rec.kind != c.kind || h->second.rec.model != c.model || c.failed;
                if (!drop && h != heard.end())
                {
                    const float dx = h->second.rec.pos[0] - me[0], dy = h->second.rec.pos[1] - me[1];
                    drop = dx * dx + dy * dy > (kCopyRange + 30.0f) * (kCopyRange + 30.0f);
                }
                if (c.making)
                {
                    ++it;
                    continue;
                }
                const uint32_t e = c.handle ? entityOf(c.kind ? ::gtasa::addr::kVehPoolPtr : ::gtasa::addr::kPedPoolPtr, c.kind ? kVehSize : kPedSize, c.handle) : 0u;
                if (!c.released && c.kind == 1 && e && vehicleOf(cj) == e) // got in: the joiner's car from now on
                {
                    c.released = true;
                    g_ours.erase(e);
                    g_localCars.insert(e);
                }
                if (drop || (!e && !c.released))
                {
                    if (e)
                        g_ours.erase(e);
                    deleteCopy(c);
                    it = g_copies.erase(it);
                    continue;
                }
                if (!c.released)
                    steer(c, h->second);
                ++it;
            }
            // new copies, nearest first
            std::vector<std::pair<float, uint16_t>> todo;
            for (auto &h : heard)
                if (!g_copies.count(h.first))
                {
                    const float dx = h.second.rec.pos[0] - me[0], dy = h.second.rec.pos[1] - me[1];
                    if (dx * dx + dy * dy < kCopyRange * kCopyRange)
                        todo.push_back({dx * dx + dy * dy, h.first});
                }
            std::sort(todo.begin(), todo.end());
            for (auto &t : todo)
            {
                if (g_creating >= kMaxCreating)
                    break;
                auto c = std::make_shared<Copy>();
                const Rec &r = heard[t.second].rec;
                c->kind = r.kind, c->model = r.model;
                g_copies[t.second] = c;
                makeCopy(t.second, r, c);
            }
        }
    }

    namespace
    {
        std::string describe()
        {
            size_t snap, heard;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                snap = g_snapshot.size(), heard = g_heard.size();
            }
            int peds = 0, cars = 0, making = 0, released = 0;
            for (auto &c : g_copies)
                (c.second->kind ? cars : peds) += c.second->handle ? 1 : 0, making += c.second->making, released += c.second->released;
            char buf[320];
            std::snprintf(buf, sizeof buf, "ok host=%d joiner=%d sharing=%d suppressed=%d shared=%zu heard=%zu copies peds=%d cars=%d making=%d released=%d made=%u removed=%u cleared=%u snaps=%u",
                          g_host.load() ? 1 : 0, g_joiner.load() ? 1 : 0, g_sharing ? 1 : 0, population::onlineSuppressed() ? 1 : 0, snap, heard, peds, cars, making,
                          released, g_made, g_removed, g_cleared, g_snaps);
            return std::string(buf);
        }
    }

    void hostSnapshot(std::vector<Rec> &out)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        out = g_snapshot;
    }

    void joinerReceived(const Rec *recs, size_t n)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        const auto now = Clock::now();
        for (size_t i = 0; i < n; ++i)
            if (recs[i].kind == 2)
                g_clock = recs[i], g_clockNew = true;
            else
                g_heard[recs[i].id] = Heard{recs[i], now};
    }

    void setRole(bool host, bool joiner)
    {
        g_host.store(host);
        g_joiner.store(joiner);
        if (!joiner)
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_heard.clear();
            g_hostPosKnown = false;
        }
    }

    void setHostPosition(float x, float y, float z)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_hostPos[0] = x, g_hostPos[1] = y, g_hostPos[2] = z;
        g_hostPosKnown = true;
    }

    void install()
    {
        trainer::addFrameCallback([] {
            ++g_frame;
            if (g_host.load())
            {
                if (g_frame % 3 == 0)
                    hostCollect();
            }
            else if (g_joiner.load())
                joinerFrame();
            else if (g_sharing || !g_copies.empty()) // left the game: the world is this game's own again
            {
                g_sharing = false;
                population::setOnlineSuppressed(false);
                dropAll();
            }
        });
        ps2control::addCommand("networld", [](const std::string &, ps2control::Reply reply) {
            if (!trainer::postGuest([reply](uint32_t, uint32_t, int) { // on the game thread: the copies are its
                    reply(describe());
                    return trainer::GuestStep{};
                }))
                reply("error the game is not ready");
        });
    }
}

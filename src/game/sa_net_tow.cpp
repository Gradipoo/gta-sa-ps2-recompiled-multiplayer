// [sa fork] See sa_net_tow.h.
#include "game/sa_net_tow.h"

#include "game/sa_net_carlook.h"
#include "game/sa_net_crowd.h"
#include "game/sa_net_world.h"

#include "util/strfmt.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace gtasa::net::tow
{
    namespace
    {
        using namespace world;
        // CVehicle: what pulls it, what it pulls; read out of IS_TRAILER_ATTACHED_TO_CAB (0x4D5498)
        constexpr uint32_t kPulledBy = 0x4CCu, kPulls = 0x4D0u;
        constexpr uint32_t kHookFront = 0x8F4u; // how high the middle of its front stands over the road
        constexpr uint32_t kDriven = 0xFFFFu;   // instead of a number: the car the sender drives
        constexpr uint16_t kAttach = 0x0893;    // ATTACH_TRAILER_TO_CAB
        constexpr double kAgainMs = 1000.0, kForgetMs = 2600.0;
        constexpr float kFar = 30.0f;

        struct Link
        {
            uint32_t cab = 0;
            float bar[3] = {}, hook[3] = {}; // the joint as the trailer sees it, and as the cab does
            double heard = 0;
            int32_t trailerHere = 0, cabHere = 0; // the copies
        };
        std::map<std::pair<int, uint32_t>, Link> g_links; // by player and the trailer's number
        struct Told
        {
            uint32_t cab = 0;
            float hook[3] = {};
            double at = 0;
        };
        std::map<uint32_t, Told> g_told;
        double g_nextTell = 0;
        int32_t g_ghostCars[sa_net::kMaxPlayers] = {}; // what the other players drive here
        int g_held = 0, g_took = 0;
        float g_moved = 0;

        // where the towed one is held, in its own axes: the game's GetTowHitchPos (0x3D9F90 a trailer, 0x15A1E0 a car)
        void barOf(uint32_t veh, float out[3])
        {
            const uint32_t info = rd32(0x007A8780u + 4u * sa_guest::rd16(veh + a::kEntModelIndex)), box = sa_guest::inRam(info, 0x60) ? rd32(info + 0x14u) : 0;
            const float front = sa_guest::inRam(box, 0x20) ? rdf(box + 0x10u) : 2.0f, up = 0.5f - rdf(veh + kHookFront);
            const bool trailer = rd32(veh + 0x5D0u) == 11u;
            if (const uint32_t more = trailer && sa_guest::inRam(info, 0x60) ? rd32(info + 0x5Cu) : 0; sa_guest::inRam(more, 0x80))
            {
                readVec(more + 0x6Cu, out);
                if (out[0] != 0 || out[1] != 0 || out[2] != 0)
                    return;
            }
            out[0] = 0, out[1] = front + (trailer ? 1.0f : -0.5f), out[2] = up;
        }
        struct Pose
        {
            float r[3][3], pos[3];
        };
        Pose poseOf(uint32_t veh)
        {
            Pose p;
            const uint32_t m = rd32(veh + n::kEntMatrix);
            for (uint32_t k = 0; k < 3; ++k)
                readVec(m + 0x10u * k, p.r[k]);
            readVec(m + n::kMatrixPos, p.pos);
            return p;
        }
        void out(const Pose &p, const float in[3], float world[3])
        {
            for (int k = 0; k < 3; ++k)
                world[k] = p.pos[k] + in[0] * p.r[0][k] + in[1] * p.r[1][k] + in[2] * p.r[2][k];
        }
        void put16(Body &b, uint32_t v) { b.push_back(static_cast<uint8_t>(v)), b.push_back(static_cast<uint8_t>(v >> 8)); }
        void putVec(Body &b, const float v[3])
        {
            for (int k = 0; k < 3; ++k)
                put16(b, static_cast<uint16_t>(static_cast<int16_t>(std::lround(std::clamp(v[k], -kFar, kFar) * 1000.0f))));
        }
        uint32_t get16(const uint8_t *p) { return p[0] | static_cast<uint32_t>(p[1]) << 8; }
        void getVec(const uint8_t *p, float v[3])
        {
            for (int k = 0; k < 3; ++k)
                v[k] = static_cast<float>(static_cast<int16_t>(get16(p + 2 * k))) / 1000.0f;
        }
        bool alive(uint32_t veh) { return sa_guest::inRam(veh, a::kVehPoolStride) && sa_guest::inRam(rd32(veh + n::kEntMatrix), 0x40u); }
        // as carlook::ownRide, but not another player's vehicle that this one rides along in: what that pulls is its driver's to tell and to take
        uint32_t ownCab()
        {
            const uint32_t mine = carlook::ownRide();
            return mine && std::none_of(std::begin(g_ghostCars), std::end(g_ghostCars), [mine](int32_t h) { return h && carOf(h) == mine; }) ? mine : 0;
        }
        int32_t handleOf(uint32_t veh) { return veh ? scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, veh) : 0; }
    }

    // u8 3, u16 the trailer, u16 what pulls it (its own number: nothing any more), i16 bar[3], hook[3] in mm
    void tell(double now, std::vector<Body> &send)
    {
        if (now < g_nextTell && g_nextTell - now < 1000.0)
            return;
        g_nextTell = now + 100.0;
        const uint32_t mine = ownCab();
        std::map<uint32_t, uint32_t> numbers;
        std::vector<std::pair<uint32_t, uint32_t>> pulled; // the trailer, its number
        crowd::eachOwnCar([&](uint32_t car, uint32_t number) {
            numbers[car] = number;
            if (alive(rd32(car + kPulledBy)))
                pulled.push_back({car, number});
        });
        std::map<uint32_t, Told> still;
        for (const auto &[car, number] : pulled)
        {
            const uint32_t cab = rd32(car + kPulledBy);
            const auto at = numbers.find(cab);
            if (cab != mine && at == numbers.end())
                continue;
            Told t{cab == mine ? kDriven : at->second, {}, now};
            float bar[3], joint[3];
            barOf(car, bar);
            out(poseOf(car), bar, joint);
            const Pose p = poseOf(cab);
            for (int k = 0; k < 3; ++k)
                t.hook[k] = (joint[0] - p.pos[0]) * p.r[k][0] + (joint[1] - p.pos[1]) * p.r[k][1] + (joint[2] - p.pos[2]) * p.r[k][2];
            if (const auto was = g_told.find(number); was != g_told.end() && was->second.cab == t.cab && metresApart(was->second.hook, t.hook) < 0.08f && now - was->second.at < kAgainMs)
            {
                still[number] = was->second;
                continue;
            }
            Body b{kTow};
            put16(b, number), put16(b, t.cab), putVec(b, bar), putVec(b, t.hook);
            send.push_back(std::move(b));
            still[number] = t;
        }
        for (const auto &[number, t] : g_told)
            if (!still.count(number))
            {
                Body b{kTow};
                put16(b, number), put16(b, number);
                b.resize(17);
                send.push_back(std::move(b));
            }
        g_told = std::move(still);
    }
    void heard(int from, const Body &b, double now)
    {
        if (from < 0 || from >= sa_net::kMaxPlayers || b.size() != 17 || b[0] != kTow)
            return;
        const std::pair<int, uint32_t> key{from, get16(&b[1])};
        const uint32_t cab = get16(&b[3]);
        if (cab == key.second)
            return void(g_links.erase(key));
        if (g_links.size() >= 200 && !g_links.count(key))
            return;
        Link &l = g_links[key];
        l.cab = cab, l.heard = now;
        getVec(&b[5], l.bar), getVec(&b[11], l.hook);
    }
    void place(const int32_t (&cars)[sa_net::kMaxPlayers], double now)
    {
        std::copy(std::begin(cars), std::end(cars), std::begin(g_ghostCars));
        const uint32_t ride = ownCab();
        // hooked up a moment ago by the game itself: it is this game's from now on, else its owner would hold it where it was
        if (const uint32_t behind = ride ? rd32(ride + kPulls) : 0; alive(behind) && crowd::isCopyCar(behind))
            crowd::take(behind, now), ++g_took;
        std::erase_if(g_links, [&](const auto &l) { return now - l.second.heard > kForgetMs || now + 10000.0 < l.second.heard; });
        const auto shown = [&](Link &l, int from, uint32_t number) {
            const uint32_t which = static_cast<uint32_t>(from) << 16;
            const int32_t trailer = crowd::copyCar(which | number), cab = l.cab == kDriven ? cars[from] : crowd::copyCar(which | l.cab);
            // this player took the cab: what it pulls comes with it
            if (!cab && trailer && ride && l.cabHere == handleOf(ride) && l.trailerHere == trailer && !crowd::isCopyCar(ride))
            {
                l.cabHere = 0;
                crowd::take(carOf(trailer), now), ++g_took;
                run(kAttach, {i(trailer), i(handleOf(ride))});
                return false;
            }
            if (cab)
                l.cabHere = cab;
            l.trailerHere = trailer;
            return cab && trailer && carOf(cab) && carOf(trailer);
        };
        g_held = 0;
        // a train of them: from the front to the back
        std::vector<std::pair<uint32_t, Link *>> next;
        for (auto &[key, l] : g_links)
            if (shown(l, key.first, key.second))
                next.push_back({static_cast<uint32_t>(key.first) << 16 | key.second, &l});
        for (int round = 0; round < 6 && !next.empty(); ++round)
        {
            std::vector<std::pair<uint32_t, Link *>> later;
            for (const auto &e : next)
            {
                const uint32_t front = (e.first & 0xFFFF0000u) | e.second->cab;
                if (std::any_of(next.begin(), next.end(), [front](const auto &o) { return o.first == front; }))
                {
                    later.push_back(e);
                    continue;
                }
                const uint32_t cab = carOf(e.second->cabHere), trailer = carOf(e.second->trailerHere);
                Pose t = poseOf(trailer);
                float hook[3], bar[3], pos[3], vel[3];
                out(poseOf(cab), e.second->hook, hook), out(t, e.second->bar, bar);
                for (int k = 0; k < 3; ++k)
                    pos[k] = t.pos[k] + hook[k] - bar[k];
                if (metresApart(pos, t.pos) > kFar)
                    continue;
                readVec(cab + n::kMoveSpeed, vel);
                for (float &v : vel)
                    v *= kSpeedUnit;
                placeEntity(trailer, pos, vel);
                ++g_held, g_moved = metresApart(pos, t.pos);
            }
            next = std::move(later);
        }
    }
    std::string report() { return sa_str::fmt<96>(" tow=%zu,%zu,%d,%.2f took=%d", g_told.size(), g_links.size(), g_held, g_moved, g_took); }
    void forget(int player)
    {
        std::erase_if(g_links, [&](const auto &l) { return player < 0 || l.first.first == player; });
        if (player < 0)
            g_told.clear(), std::fill(std::begin(g_ghostCars), std::end(g_ghostCars), 0);
    }
}

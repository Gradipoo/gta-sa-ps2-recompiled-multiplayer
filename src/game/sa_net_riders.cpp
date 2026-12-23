// [sa fork] see sa_net_riders.h
#include "game/sa_net_riders.h"

#include "game/sa_net_crowd.h"
#include "game/sa_net_world.h"
#include "util/clock.h"

#include <algorithm>
#include <iterator>

namespace gtasa::net::riders
{
    using namespace world;
    namespace
    {
        constexpr int kSeats = 9; // 0: the wheel, then the passenger seats
        constexpr double kAgainMs = 5000.0;
        struct One
        {
            int model = 0, type = 0;
            bool operator==(const One &o) const { return model == o.model && type == o.type; }
        };
        struct Theirs
        {
            One is[kSeats];
            int32_t car = 0, ped[kSeats] = {};
            int model[kSeats] = {};
            bool busy = false;
            double next = 0;
        };
        Theirs g_theirs[sa_net::kMaxPlayers];
        One g_said[kSeats];
        double g_saidAt = 0;
        uint32_t g_world = 0;

        void empty(Theirs &t)
        {
            for (int32_t &h : t.ped)
            {
                if (pedOf(h))
                    run(kDeleteChar, {i(h)});
                h = 0;
            }
            t.car = 0;
        }
        void tell(const int32_t (&players)[sa_net::kMaxPlayers], double now, std::vector<Body> &out)
        {
            One is[kSeats];
            const uint32_t me = rd32(a::kPlayersPed), car = me && rd32(me + n::kPedFlags) & n::kPedInVehicle ? rd32(me + n::kPedVehicle) : 0;
            if (car && !crowd::isForeignCar(scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, car)))
                for (uint32_t s = 0; s < kSeats; ++s)
                {
                    const uint32_t who = s && s > static_cast<uint32_t>(sa_guest::rd8(car + n::kVehMaxPassengers)) ? 0 : rd32(car + n::kVehDriver + 4 * s);
                    const int32_t h = who && who != me ? scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, who) : 0;
                    if (!h || std::find(std::begin(players), std::end(players), h) != std::end(players) || !(rdf(who + n::kPedHealth) > 0.0f))
                        continue;
                    if (const int model = static_cast<int>(sa_guest::rd16(who + a::kEntModelIndex)); crowd::tellablePerson(model))
                        is[s] = {model, static_cast<int>(rd32(who + n::kPedType) & 31u)};
                }
            const bool same = std::equal(std::begin(is), std::end(is), std::begin(g_said)), none = std::all_of(std::begin(is), std::end(is), [](const One &o) { return !o.model; });
            if (same && (none || (now - g_saidAt < kAgainMs && now >= g_saidAt)))
                return;
            std::copy(std::begin(is), std::end(is), std::begin(g_said)), g_saidAt = now;
            Body b{1};
            for (int s = 0; s < kSeats; ++s)
                if (is[s].model)
                    for (const int v : {s, is[s].model & 0xFF, is[s].model >> 8, is[s].type})
                        b.push_back(static_cast<uint8_t>(v));
            out.push_back(std::move(b));
        }
        void show(int p, Theirs &t, int32_t handle, double now)
        {
            const uint32_t car = carOf(handle);
            if (t.busy)
                return;
            if (t.car != handle || !car)
                empty(t), t.car = car ? handle : 0;
            if (!car)
                return;
            for (int s = 0; s < kSeats; ++s)
            {
                const uint32_t in = rd32(car + n::kVehDriver + 4u * static_cast<uint32_t>(s)), who = pedOf(t.ped[s]);
                if (t.ped[s] && (!who || in != who || t.model[s] != t.is[s].model)) // gone, thrown out, or somebody else sits there now
                {
                    if (who)
                        run(kDeleteChar, {i(t.ped[s])});
                    t.ped[s] = 0;
                    continue;
                }
                const One one = t.is[s];
                if (!one.model || t.ped[s] || in || now < t.next || s > sa_guest::rd8(car + n::kVehMaxPassengers) || !crowd::showablePerson(one.model, static_cast<uint8_t>(p)) || !crowd::askForPerson(one.model))
                    continue;
                t.next = now + 100.0, t.busy = true;
                const uint32_t in_ = g_world;
                const bool asked = script::call(kModelLoaded, {i(one.model)}, [p, s, handle, one, in_](const script::Result &r) {
                    if (in_ != g_world)
                        return;
                    Theirs &t2 = g_theirs[p];
                    const uint32_t at = carOf(handle);
                    if (!r.ok || r.cond != 1 || !at || t2.car != handle || rd32(at + n::kVehDriver + 4u * static_cast<uint32_t>(s)))
                        return void(t2.busy = false);
                    std::vector<Arg> args{i(handle), i(crowd::typeOfCopy(one.type)), i(one.model)};
                    if (s)
                        args.push_back(i(s - 1));
                    args.push_back(Arg::out());
                    if (!script::call(s ? kCreatePassenger : kCreateCharInCar, std::move(args), [p, s, handle, one, in_](const script::Result &r2) {
                            if (in_ != g_world)
                                return;
                            Theirs &t3 = g_theirs[p];
                            t3.busy = false;
                            if (!r2.ok)
                                return void(t3.next = sa_clock::nowMsF() + 3000.0);
                            const int32_t h = r2.out[0].asInt();
                            if (t3.car != handle)
                                return void(run(kDeleteChar, {i(h)}));
                            t3.ped[s] = h, t3.model[s] = one.model;
                            run(kCharProofs, {i(h), i(1), i(1), i(1), i(1), i(1)});
                            run(kBehaviour, {i(h), i(kReactsToNothing)});
                            crowd::doneWithPerson(one.model);
                        }))
                        t2.busy = false;
                });
                if (!asked)
                    t.busy = false;
                return; // one at a time
            }
        }
    }

    void frame(int own, const int32_t (&players)[sa_net::kMaxPlayers], const int32_t (&cars)[sa_net::kMaxPlayers], double now, std::vector<Body> &out)
    {
        if (own < 0)
            return;
        tell(players, now, out);
        crowd::tellRiders(out);
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            if (p != own)
                show(p, g_theirs[p], cars[p], now);
    }
    void heard(int from, const Body &b)
    {
        if (from >= 0 && from < sa_net::kMaxPlayers && !b.empty() && b[0] == 2)
            return crowd::ridersHeard(from, b);
        if (from < 0 || from >= sa_net::kMaxPlayers || b.empty() || b[0] != 1 || (b.size() - 1) % 4 || b.size() > 1 + 4 * kSeats)
            return;
        One is[kSeats];
        for (size_t k = 1; k < b.size(); k += 4)
            if (b[k] < kSeats)
                is[b[k]] = {b[k + 1] | b[k + 2] << 8, b[k + 3]};
        std::copy(std::begin(is), std::end(is), std::begin(g_theirs[from].is));
    }
    void carGoes(int32_t car)
    {
        for (Theirs &t : g_theirs)
            if (car && t.car == car)
                empty(t);
    }
    void forget(int player)
    {
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            if (player < 0 || p == player)
            {
                empty(g_theirs[p]);
                std::fill(std::begin(g_theirs[p].is), std::end(g_theirs[p].is), One{});
            }
        if (player < 0)
            std::fill(std::begin(g_said), std::end(g_said), One{}), g_saidAt = 0;
    }
    void worldGone()
    {
        ++g_world;
        for (Theirs &t : g_theirs)
        {
            t.car = 0, t.busy = false;
            std::fill(std::begin(t.ped), std::end(t.ped), 0);
        }
    }
}

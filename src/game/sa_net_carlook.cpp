// [sa fork] See sa_net_carlook.h.
#include "game/sa_net_carlook.h"

#include "game/sa_net_crowd.h"
#include "game/sa_net_moves.h"
#include "game/sa_net_world.h"
#include "game/sa_tuning.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <unordered_map>

namespace gtasa::net::carlook
{
    namespace
    {
        using namespace world;
        constexpr uint32_t kVehType = 0x5D0u, kDmgWheels = 0x5E5u, kDmgDoors = 0x5E9u, kDmgLights = 0x5F0u, kDmgPanels = 0x5F4u;
        constexpr uint32_t kDriven = 0xFFFFFFFFu; // instead of a number: the car the sender drives
        constexpr size_t kMostParts = 15, kMostKnown = 400;
        constexpr double kLookEveryMs = 200.0, kAgainMs = 3500.0, kForgetMs = 12000.0;

        struct Look
        {
            int model = 0;
            uint8_t colour[4] = {};
            int8_t paint = -1;
            std::vector<int> parts;
            Damage damage;
            bool operator==(const Look &o) const { return model == o.model && std::equal(colour, colour + 4, o.colour) && paint == o.paint && parts == o.parts && damage == o.damage; }
        };
        struct Told
        {
            Look is;
            double at = 0;
            bool plain = true;
        };
        std::unordered_map<uint32_t, Told> g_told; // this game's cars, by number or kDriven
        struct Known
        {
            Look is;
            double heard = 0, next = 0;
            int32_t car = 0; // the copy `tries` is about
            std::map<int, int> tries;
            Matching damage;
        };
        std::map<std::pair<int, uint32_t>, Known> g_known; // the others' cars, by player and number
        std::unordered_map<uint32_t, uint8_t> g_shotTyres; // copies: the tyres this player's game has told of, a bit each
        std::vector<Body> g_answers;
        double g_next = 0, g_now = 0;
        int g_own = -1; // this player

        Look lookOf(uint32_t car, bool withDamage)
        {
            Look l;
            l.model = static_cast<int>(sa_guest::rd16(car + a::kEntModelIndex));
            for (uint32_t k = 0; k < 4; ++k)
                l.colour[k] = static_cast<uint8_t>(sa_guest::rd8(car + a::kVehColours + k));
            l.paint = static_cast<int8_t>(std::clamp(tuning::paintjob(car), -1, 100));
            l.parts = tuning::fittedAll(car);
            std::sort(l.parts.begin(), l.parts.end());
            l.parts.resize(std::min(l.parts.size(), kMostParts));
            if (withDamage && hasTyres(car))
                l.damage = damageOf(car);
            return l;
        }
        // the crowd tells of the first two colours by itself
        bool plain(const Look &l) { return l.paint < 0 && l.parts.empty() && !l.damage.any() && !l.colour[2] && !l.colour[3]; }
        void put32(Body &b, uint32_t v)
        {
            for (int k = 0; k < 4; ++k)
                b.push_back(static_cast<uint8_t>(v >> 8 * k));
        }
        uint32_t get32(const uint8_t *p) { return p[0] | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24; }
        // u8 1, u32 which, u16 model, u8 colours[4], i8 paint job, u8 parts, u16 each; then, with damage: wheels[4], doors[6], u32 lights, u32 panels
        Body write(uint32_t which, const Look &l)
        {
            Body b{kLook};
            put32(b, which);
            b.push_back(static_cast<uint8_t>(l.model)), b.push_back(static_cast<uint8_t>(l.model >> 8));
            b.insert(b.end(), l.colour, l.colour + 4);
            b.push_back(static_cast<uint8_t>(l.paint)), b.push_back(static_cast<uint8_t>(l.parts.size()));
            for (const int id : l.parts)
                b.push_back(static_cast<uint8_t>(id)), b.push_back(static_cast<uint8_t>(id >> 8));
            if (l.damage.known)
                b.insert(b.end(), l.damage.wheels, l.damage.wheels + 4), b.insert(b.end(), l.damage.doors, l.damage.doors + 6), put32(b, l.damage.lights), put32(b, l.damage.panels);
            return b;
        }
        bool read(const Body &b, uint32_t &which, Look &l)
        {
            constexpr size_t kHead = 13, kDamage = 18;
            if (b.size() < kHead || b[0] != kLook)
                return false;
            const size_t parts = b[12], end = kHead + 2 * parts;
            if (parts > kMostParts || (b.size() != end && b.size() != end + kDamage))
                return false;
            which = get32(&b[1]);
            l.model = b[5] | b[6] << 8;
            if (l.model < sa_net::kFirstVehicle || l.model > sa_net::kLastVehicle)
                return false;
            std::copy(&b[7], &b[7] + 4, l.colour);
            l.paint = static_cast<int8_t>(b[11]);
            for (size_t k = 0; k < parts; ++k)
                if (const int id = b[kHead + 2 * k] | b[kHead + 2 * k + 1] << 8; tuning::partSlot(id) >= 0)
                    l.parts.push_back(id);
                else
                    return false;
            if (b.size() > end)
            {
                const uint8_t *p = b.data() + end;
                l.damage.known = true;
                std::copy(p, p + 4, l.damage.wheels), std::copy(p + 4, p + 10, l.damage.doors);
                l.damage.lights = get32(p + 10), l.damage.panels = get32(p + 14);
            }
            return true;
        }
        void tell(uint32_t which, uint32_t car, bool driven, double now, std::vector<Body> &out)
        {
            Look l = lookOf(car, !driven); // the driver's damage has a message of its own
            if (l.model < sa_net::kFirstVehicle || l.model > sa_net::kLastVehicle)
                return;
            const bool isPlain = plain(l);
            Told &t = g_told[which];
            const bool changed = !(t.is == l);
            if (isPlain && (t.plain || t.is.model != l.model) && !driven)
            {
                t = {l, now, true};
                return;
            }
            if (!changed && now - t.at < kAgainMs)
                return;
            if (!driven && now - t.at < 500.0 && t.at > 0)
                return;
            out.push_back(write(which, l));
            t = {std::move(l), now, isPlain};
        }
        void show(Known &k, int32_t handle, double now)
        {
            const uint32_t car = carOf(handle);
            if (!car || now < k.next || static_cast<int>(sa_guest::rd16(car + a::kEntModelIndex)) != k.is.model)
                return;
            if (k.car != handle)
                k.car = handle, k.tries.clear();
            for (uint32_t c = 0; c < 4; ++c)
                sa_guest::wr8(car + a::kVehColours + c, k.is.colour[c]);
            if (k.is.damage.known)
                match(k.damage, handle, k.is.damage, now);
            const auto once = [&k](int what) { return ++k.tries[what] <= 2; }; // of a part that does not come at all; one that is lost later is fitted anew
            const std::vector<int> has = tuning::fittedAll(car);
            std::erase_if(k.tries, [&](const auto &t) {
                const auto in = [&t](const std::vector<int> &v) { return std::find(v.begin(), v.end(), std::abs(t.first)) != v.end(); };
                return std::abs(t.first) > 200 && in(has) == (t.first > 0); // (the small ones are paint jobs)
            });
            if (tuning::paintjob(car) != k.is.paint && once(1 + k.is.paint))
                return k.next = now + 500.0, tuning::paint(car, k.is.paint);
            for (const int id : has)
                if (std::find(k.is.parts.begin(), k.is.parts.end(), id) == k.is.parts.end() && once(-id))
                    return k.next = now + 300.0, tuning::strip(car, id);
            for (const int id : k.is.parts)
                if (std::find(has.begin(), has.end(), id) == has.end() && once(id))
                    return k.next = now + 300.0, tuning::fit(car, id);
        }
    }

    bool Damage::operator==(const Damage &o) const
    {
        return known == o.known && !std::memcmp(wheels, o.wheels, 4) && !std::memcmp(doors, o.doors, 6) && lights == o.lights && panels == o.panels;
    }
    bool Damage::any() const
    {
        return known && (lights || panels || std::any_of(wheels, wheels + 4, [](uint8_t w) { return w != 0; }) || std::any_of(doors, doors + 6, [](uint8_t d) { return d >= 2; }));
    }
    bool hasDamage(uint32_t veh)
    {
        const uint32_t t = sa_guest::rd8(veh + kVehType);
        return t <= 4u || t == 7u || t == 8u || t == 11u;
    }
    namespace
    {
        bool isBike(uint32_t veh)
        {
            const uint32_t t = sa_guest::rd8(veh + kVehType);
            return t == 9u || t == 10u;
        }
    }
    bool hasTyres(uint32_t veh) { return hasDamage(veh) || isBike(veh); }
    namespace
    {
        // where the state of its tyre w is kept (0: it holds air), 0: it has no such tyre. A bike's found by bursting them, 2026-12-23
        uint32_t tyreAt(uint32_t veh, uint32_t w)
        {
            constexpr uint32_t kBikeWheels = 0x698u;
            return moves::gearUp(veh) ? 0 : hasDamage(veh) ? veh + kDmgWheels + w : isBike(veh) && w < 2 ? veh + kBikeWheels + w : 0;
        }
        bool flat(uint32_t veh, uint32_t w)
        {
            const uint32_t at = tyreAt(veh, w);
            return at && sa_guest::rd8(at);
        }
    }
    Damage damageOf(uint32_t veh)
    {
        Damage d;
        d.known = true;
        if (isBike(veh))
        {
            for (uint32_t k = 0; k < 2; ++k)
                d.wheels[k] = flat(veh, k);
            return d;
        }
        for (uint32_t k = 0; k < 4 && !moves::gearUp(veh); ++k)
            d.wheels[k] = static_cast<uint8_t>(sa_guest::rd8(veh + kDmgWheels + k));
        for (uint32_t k = 0; k < 6; ++k) // 1 is a door that swings open: that comes and goes
            if (d.doors[k] = static_cast<uint8_t>(sa_guest::rd8(veh + kDmgDoors + k)); d.doors[k] == 1)
                d.doors[k] = 0;
        d.lights = rd32(veh + kDmgLights), d.panels = rd32(veh + kDmgPanels);
        return d;
    }
    void match(Matching &m, int32_t h, const Damage &want, double now)
    {
        const uint32_t veh = carOf(h);
        if (!veh || !hasTyres(veh) || now < m.next)
            return;
        m.next = now + 330.0;
        if (m.car != h)
            m.car = h, std::memset(m.want, 0xFF, sizeof m.want), std::memset(m.tries, 0, sizeof m.tries);
        const bool bike = isBike(veh);
        if (!bike)
            sa_guest::wr32(veh + kDmgLights, want.lights);
        using script::Arg;
        int budget = 4;
        const Arg car = Arg::integer(h);
        auto cmd = [&](uint16_t op, std::vector<Arg> args) { --budget, script::call(op, std::move(args), [](const script::Result &) {}); };
        auto tryOnce = [&](int k, uint8_t w) {
            if (m.want[k] != w)
                m.want[k] = w, m.tries[k] = 0;
            return m.tries[k] < 2 ? (++m.tries[k], true) : false;
        };
        const auto same = [&m](int k, bool is) { return is ? (m.tries[k] = 0, true) : false; }; // it fits: what happens to it later is tried anew
        for (int d = 0; d < 6 && budget > 0 && !bike; ++d)
        {
            const uint8_t w = want.doors[d], have = static_cast<uint8_t>(sa_guest::rd8(veh + kDmgDoors + static_cast<uint32_t>(d)));
            if (w == 3 && have == 2)
            {
                sa_guest::wr8(veh + kDmgDoors + static_cast<uint32_t>(d), 3); // dented and off its latch: from here the game swings it by itself
                continue;
            }
            if (same(d, w == have) || w > 4 || !tryOnce(d, w))
                continue;
            if (w == 4)
                cmd(0x0689, {car, Arg::integer(d), Arg::integer(1)}); // POP_CAR_DOOR
            else if (w >= 2 && have < 2)
                cmd(0x073C, {car, Arg::integer(d)}); // DAMAGE_CAR_DOOR
            else if ((w < 2 && have >= 2) || have == 4)
                cmd(0x068A, {car, Arg::integer(d)}); // FIX_CAR_DOOR
        }
        const uint32_t havePanels = bike ? 0 : rd32(veh + kDmgPanels);
        for (int p = 0; p < 7 && budget > 0 && !bike; ++p)
        {
            const uint32_t w = want.panels >> (4 * p) & 0xFu, have = havePanels >> (4 * p) & 0xFu;
            if (same(6 + p, w == have) || !tryOnce(6 + p, static_cast<uint8_t>(w)))
                continue;
            if (w == 0)
                cmd(0x0698, {car, Arg::integer(p)}); // FIX_CAR_PANEL
            else if (w >= 3 && have < 3)
                cmd(0x0697, {car, Arg::integer(p), Arg::integer(1)}); // POP_CAR_PANEL
            else if (have == 0)
                cmd(0x0730, {car, Arg::integer(p)}); // DAMAGE_CAR_PANEL
        }
        for (int w = 0; w < 4 && budget > 0; ++w)
        {
            const uint8_t ww = want.wheels[w];
            const uint32_t at = tyreAt(veh, static_cast<uint32_t>(w));
            if (!at || same(13 + w, (ww != 0) == flat(veh, static_cast<uint32_t>(w))) || !tryOnce(13 + w, ww))
                continue;
            if (bike && !ww)
            {
                sa_guest::wr8(at, 0); // FIX_CAR_TYRE writes where a car keeps it: into a bike's matrix
                continue;
            }
            cmd(ww ? 0x04FE : 0x0699, {car, Arg::integer(w)}); // BURST_CAR_TYRE / FIX_CAR_TYRE
        }
    }

    uint32_t ownRide()
    {
        const uint32_t mine = vehicleOf(rd32(a::kPlayersPed));
        return mine && sa_guest::inRam(rd32(mine + n::kVehDriver), n::kPedPoolStride) && !crowd::isCopyCar(mine) ? mine : 0;
    }
    void frame(int own, const Theirs (&theirs)[sa_net::kMaxPlayers], double now, std::vector<Body> &out)
    {
        g_now = now, g_own = own;
        out.insert(out.end(), g_answers.begin(), g_answers.end()), g_answers.clear();
        if (own < 0 || (now < g_next && g_next - now < 1000.0))
            return;
        g_next = now + kLookEveryMs;
        if (const uint32_t mine = ownRide())
            tell(kDriven, mine, true, now, out);
        else
            g_told.erase(kDriven);
        size_t room = 4; // of the streets, each time
        crowd::eachOwnCar([&](uint32_t car, uint32_t number) {
            if (room == 0)
                return;
            const size_t had = out.size();
            tell(number, car, false, now, out);
            room -= out.size() - had;
        });
        if (g_told.size() > kMostKnown)
            g_told.clear();
        std::erase_if(g_known, [&](const auto &k) { return now - k.second.heard > kForgetMs; });
        // a tyre of a copy that this player has shot: its owner's car has it too (before show() below mends what the owner has not told of)
        if (g_shotTyres.size() > kMostKnown)
            g_shotTyres.clear();
        crowd::eachCopyCar([&](uint32_t which, int32_t handle) {
            const uint32_t car = carOf(handle);
            if (!car || !hasTyres(car))
                return;
            const auto k = g_known.find({static_cast<int>(which >> 16), which & 0xFFFFu});
            for (uint32_t w = 0; w < 4; ++w)
            {
                const uint8_t bit = static_cast<uint8_t>(1u << w);
                if (!flat(car, w))
                {
                    if (const auto s = g_shotTyres.find(which); s != g_shotTyres.end())
                        s->second &= static_cast<uint8_t>(~bit);
                    continue;
                }
                const bool toldOf = g_shotTyres[which] & bit;
                g_shotTyres[which] |= bit; // also one its owner told of: repaired there, it is still flat here for a moment
                if (toldOf || (k != g_known.end() && k->second.is.damage.wheels[w]))
                    continue;
                Body b{kTyre};
                put32(b, which), b.push_back(static_cast<uint8_t>(w));
                out.push_back(std::move(b));
                if (k != g_known.end())
                    k->second.is.damage.wheels[w] = 1; // until its owner tells of it: not mended in between
            }
        });
        for (auto &[key, k] : g_known)
        {
            const auto [player, number] = key;
            show(k, number == kDriven ? theirs[player].car : crowd::copyCar(static_cast<uint32_t>(player) << 16 | number), now);
        }
    }
    void shotDriven(int player, int32_t handle, bool open, Damage &is, std::vector<Body> &out)
    {
        static struct { int32_t car; uint8_t flat; } last[sa_net::kMaxPlayers] = {};
        auto &l = last[player];
        const uint32_t car = carOf(handle);
        if (!car || !hasTyres(car))
            return void(l = {});
        uint8_t gone = 0;
        for (uint32_t w = 0; w < 4; ++w)
            gone = static_cast<uint8_t>(gone | (flat(car, w) ? 1u << w : 0u));
        for (uint32_t w = 0; w < 4 && open && l.car == handle && is.known; ++w) // not open: match() mends the copy
            if (gone >> w & 1 && !(l.flat >> w & 1) && !is.wheels[w])
            {
                Body b{kTyre};
                put32(b, static_cast<uint32_t>(player) << 16 | 0xFFFFu), b.push_back(static_cast<uint8_t>(w));
                out.push_back(std::move(b));
                is.wheels[w] = 1; // until the driver tells of it: not mended in between
            }
        l = {handle, gone};
    }
    void heard(int from, const Body &b, bool open)
    {
        if (from < 0 || from >= sa_net::kMaxPlayers || b.empty())
            return;
        if (b[0] == kTyre && b.size() == 6 && b[5] < 4)
        {
            const uint32_t which = get32(&b[1]); // everybody hears of it, and every game counts its cars from the same number
            if ((which & 0xFFFFu) == 0xFFFFu && !open)
                return;
            const uint32_t car = static_cast<int>(which >> 16) != g_own ? 0 : (which & 0xFFFFu) != 0xFFFFu ? crowd::ownCar(which) : ownRide();
            if (car && tyreAt(car, b[5]) && !flat(car, b[5]))
                if (const int32_t h = scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, car))
                    run(0x04FE, {i(h), i(b[5])});
            return;
        }
        uint32_t which = 0;
        Look l;
        if (!read(b, which, l) || (which != kDriven && which > 0xFFFFu) || (g_known.size() >= kMostKnown && !g_known.count({from, which})))
            return;
        Known &k = g_known[{from, which}];
        if (!(k.is == l))
            k.is = std::move(l), k.tries.clear();
        k.heard = g_now;
    }
    void forget(int player)
    {
        std::erase_if(g_known, [&](const auto &k) { return player < 0 || k.first.first == player; });
        if (player < 0)
            g_told.clear(), g_shotTyres.clear(), g_answers.clear();
    }
}

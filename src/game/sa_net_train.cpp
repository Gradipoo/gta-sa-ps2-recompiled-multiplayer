// [sa fork] See sa_net_train.h.
#include "game/sa_net_train.h"

#include "game/sa_net_world.h"
#include "game/sa_trainer.h"

#include "util/strfmt.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

namespace gtasa::net::train
{
    namespace
    {
        using namespace world;
        // CTrain (disassembly 2026-12-26 of ProcessControl 0x2B5100, CreateMissionTrain 0x2B86B0 and DoTrainGenerationAndRemoval 0x2B9170). The carriages
        // take their speed and place from the one in front, so the engine's are enough
        constexpr uint32_t kSpeed = 0x5E4u, kAlong = 0x5E8u; // metres in a 50th of a second (below 0: anticlockwise), metres along its track
        constexpr uint32_t kCruise = 0x3D8u; // metres a second it goes at without a player
        constexpr uint32_t kFlags = 0x5F8u, kFlags2 = 0x5F9u, kTrack = 0x600u, kInFront = 0x610u, kBehind = 0x614u;
        constexpr uint8_t kEngine = 0x08, kOfScript = 0x20, kClockwise = 0x40, kStops = 0x80, kDerailed = 0x01;
        constexpr uint32_t kTrackMetres = 0x007C3B40u, kTracks = 4u;
        constexpr uint32_t kNoneAtRandom = 0x0066BD00u; // a byte: 1, the game makes no trains by itself
        constexpr uint32_t kKinds = 0x005FEA70u, kKindCount = 16u, kKindBytes = 64u; // 16 models each, 0: no more
        constexpr uint16_t kCreate = 0x06D8, kDelete = 0x07BD, kSetPlace = 0x07C7;

        constexpr double kTellMs = 250.0, kSilentMs = 3000.0;
        constexpr float kShowWithin = 330.0f, kHideBeyond = 400.0f, kTellWithin = 450.0f; // the game's own are made up to 220 m away
        constexpr float kOneMakes = 300.0f; // of players nearer than this to each other one has trains made
        constexpr size_t kBytes = 28, kMost = 2;
        enum : uint8_t { Clockwise = 1, Derailed = 2, Aboard = 4 };

        struct Train
        {
            uint16_t id = 0;
            uint8_t kind = 0, track = 0, flags = 0;
            uint8_t from = 0xFF; // whose it was before this player drove it away, and its number there
            uint16_t was = 0;
            float along = 0, speed = 0, pos[3] = {};
        };
        struct Copy
        {
            Train is;
            double heard = 0, next = 0;
            int32_t car = 0; // the engine here
            bool busy = false, derailed = false;
        };
        std::map<uint32_t, Copy> g_copies; // by player << 16 | their number
        struct Taken
        {
            uint8_t from;
            uint16_t was;
        };
        std::map<int32_t, Taken> g_taken; // copies that this player drives or has driven: this game's now
        std::map<int32_t, double> g_gone; // this game's that somebody else has driven away: until when they are not told of
        double g_nextTell = 0;
        bool g_quiet = false; // the game makes none
        uint32_t g_world = 0; // counts on when every copy is forgotten
        int g_told = 0, g_putBack = 0;

        uint32_t inFront(uint32_t car, uint32_t field)
        {
            const uint32_t to = rd32(car + field);
            return sa_guest::inRam(to, a::kVehPoolStride) ? to : 0;
        }
        uint32_t engineOf(uint32_t car)
        {
            for (int k = 0; car && k < 20; ++k)
                if (const uint32_t next = inFront(car, kInFront))
                    car = next;
                else
                    return car;
            return 0;
        }
        bool isTrain(uint32_t car) { const uint32_t m = sa_guest::rd16(car + a::kEntModelIndex); return m == 449 || m == 537 || m == 538 || m == 569 || m == 570 || m == 590; }
        uint32_t modelIn(uint32_t kind, uint32_t place) { return place < 16 ? rd32(kKinds + kKindBytes * kind + 4u * place) : 0; }
        int kindOf(uint32_t engine)
        {
            uint32_t models[16] = {}, count = 0;
            for (uint32_t car = engine; car && count < 16; car = inFront(car, kBehind))
                models[count++] = sa_guest::rd16(car + a::kEntModelIndex);
            for (uint32_t kind = 0; kind < kKindCount; ++kind)
            {
                bool same = true;
                for (uint32_t k = 0; k < 16 && same; ++k)
                    same = modelIn(kind, k) == models[k];
                if (same)
                    return static_cast<int>(kind);
            }
            return -1;
        }
        float metresOf(uint32_t track) { return track < kTracks ? rdf(kTrackMetres + 4u * track) : 0.0f; }
        float distance(const float a_[3], const float b[3]) { return std::hypot(a_[0] - b[0], a_[1] - b[1], a_[2] - b[2]); }

        template <class T> void add(Body &b, T v)
        {
            uint8_t raw[sizeof v];
            std::memcpy(raw, &v, sizeof v);
            b.insert(b.end(), raw, raw + sizeof v);
        }
        template <class T> T take(const uint8_t *&p)
        {
            T v;
            std::memcpy(&v, p, sizeof v);
            return p += sizeof v, v;
        }

        // the engines of this game's own trains, the one this player sits in first
        void tell(int own, const Player (&players)[sa_net::kMaxPlayers], uint32_t myEngine, double now, std::vector<Body> &out)
        {
            std::vector<std::pair<float, Train>> near;
            eachOf(a::kVehPoolPtr, a::kVehPoolStride, [&](uint32_t car, int32_t h) {
                if (!isTrain(car) || inFront(car, kInFront) || !(sa_guest::rd8(car + kFlags) & kEngine) || g_gone.count(h))
                    return;
                for (const auto &[key, c] : g_copies)
                    if (c.car == h)
                        return;
                const int kind = kindOf(car);
                Train t;
                t.track = static_cast<uint8_t>(sa_guest::rd8(car + kTrack));
                if (kind < 0 || t.track >= kTracks)
                    return;
                entityPosition(car, t.pos);
                float best = 1e9f;
                for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                    if (p != own && players[p].here)
                        best = std::min(best, distance(players[p].pos, t.pos));
                if (best > kTellWithin)
                    return;
                t.id = static_cast<uint16_t>(h), t.kind = static_cast<uint8_t>(kind);
                t.flags = static_cast<uint8_t>((sa_guest::rd8(car + kFlags) & kClockwise ? Clockwise : 0) | (sa_guest::rd8(car + kFlags2) & kDerailed ? Derailed : 0) | (car == myEngine ? Aboard : 0));
                t.along = rdf(car + kAlong), t.speed = rdf(car + kSpeed);
                if (const auto it = g_taken.find(h); it != g_taken.end())
                    t.from = it->second.from, t.was = it->second.was;
                near.push_back({car == myEngine ? -1.0f : best, t});
            });
            std::sort(near.begin(), near.end(), [](const auto &x, const auto &y) { return x.first < y.first; });
            near.resize(std::min(near.size(), kMost));
            for (const auto &[order, t] : near)
            {
                Body b;
                add(b, t.id), add(b, t.kind), add(b, t.track), add(b, t.flags), add(b, t.from), add(b, t.was), add(b, t.along), add(b, t.speed);
                for (const float v : t.pos)
                    add(b, v);
                out.push_back(b), ++g_told;
            }
            std::erase_if(g_taken, [](const auto &x) { return !carOf(x.first); });
            std::erase_if(g_gone, [&](const auto &x) { return now > x.second || !carOf(x.first); });
        }

        // false: the queue is full, the next frame asks again
        bool remove(Copy &c)
        {
            if (carOf(c.car) && !tryRun(kDelete, {i(c.car)}))
                return false;
            return c.car = 0, true;
        }
        Copy *copyOf(uint32_t key, uint32_t world)
        {
            const auto it = world == g_world ? g_copies.find(key) : g_copies.end();
            return it == g_copies.end() ? nullptr : &it->second;
        }
        void notNow(uint32_t key, uint32_t world)
        {
            if (Copy *c = copyOf(key, world))
                c->busy = false;
        }
        // is the model of its carriage `k` there, and of all behind it: then the train is made
        void makeFrom(uint32_t k, const Train &t, uint32_t key, uint32_t world)
        {
            while (k && k < 16 && modelIn(t.kind, k) == modelIn(t.kind, k - 1))
                ++k;
            if (const int model = static_cast<int>(modelIn(t.kind, k)); model)
            {
                if (!script::call(kModelLoaded, {i(model)}, [k, t, key, world](const script::Result &r) { r.ok && r.cond == 1 ? makeFrom(k + 1, t, key, world) : notNow(key, world); }))
                    notNow(key, world);
                return;
            }
            const auto made = [t, key, world](const script::Result &r) {
                for (uint32_t m = 0; m < 16; ++m)
                    if (const uint32_t is = modelIn(t.kind, m); is && (!m || modelIn(t.kind, m - 1) != is))
                        modelUsed(static_cast<int>(is));
                const int32_t car = r.ok && !r.out.empty() ? r.out[0].asInt() : 0;
                if (Copy *c = copyOf(key, world))
                    c->busy = false, c->car = car;
                else if (carOf(car))
                    run(kDelete, {i(car)});
            };
            if (!script::call(kCreate, {i(t.kind), f(t.pos[0]), f(t.pos[1]), f(t.pos[2]), i(t.flags & Clockwise ? 1 : 0), Arg::out()}, made))
                notNow(key, world);
        }
        void make(uint32_t key, Copy &c, double now)
        {
            c.next = now + 150.0;
            bool asked = true;
            for (uint32_t k = 0; k < 16; ++k)
                if (const int model = static_cast<int>(modelIn(c.is.kind, k)); model)
                    asked = askForModel(model) && asked;
            if (asked)
                c.busy = true, makeFrom(0, Train(c.is), key, g_world);
        }
        // where its owner has it: the speed as told, and the place a little at a time
        void lead(Copy &c, uint32_t car, double now)
        {
            const bool off = c.is.flags & Derailed;
            if (off && !c.derailed)
            {
                for (uint32_t each = car, k = 0; each && k < 16; each = inFront(each, kBehind), ++k)
                    sa_guest::wr8(each + kFlags2, static_cast<uint8_t>(sa_guest::rd8(each + kFlags2) | kDerailed));
                c.derailed = true;
            }
            if (c.derailed)
                return; // it falls as it will
            const float metres = metresOf(c.is.track);
            if (!(metres > 100.0f))
                return;
            bool elsewhere = false;
            for (uint32_t each = car, k = 0; each && k < 16; each = inFront(each, kBehind), ++k)
                elsewhere = elsewhere || sa_guest::rd8(each + kTrack) != c.is.track;
            if (elsewhere) // it was made on the nearest track, and another one runs close by here
            {
                for (uint32_t each = car, k = 0; each && k < 16; each = inFront(each, kBehind), ++k)
                    sa_guest::wr8(each + kTrack, c.is.track);
                ++g_putBack;
                return run(kSetPlace, {i(c.car), f(c.is.pos[0]), f(c.is.pos[1]), f(c.is.pos[2])});
            }
            sa_guest::wr8(car + kFlags, static_cast<uint8_t>(sa_guest::rd8(car + kFlags) & ~kStops)); // it stands when its owner's does
            const float ahead = c.is.speed * 0.05f * static_cast<float>(std::min(now - c.heard, 1000.0));
            const float behind = std::remainder(c.is.along + ahead - rdf(car + kAlong), metres);
            wrf(car + kSpeed, c.is.speed);
            if (std::fabs(behind) < 0.02f)
                return;
            if (std::fabs(behind) > 25.0f)
            {
                if (now < c.next)
                    return;
                c.next = now + 500.0, ++g_putBack;
                return run(kSetPlace, {i(c.car), f(c.is.pos[0]), f(c.is.pos[1]), f(c.is.pos[2])});
            }
            float along = rdf(car + kAlong) + 0.08f * behind;
            along = along < 0 ? along + metres : along >= metres ? along - metres : along;
            wrf(car + kAlong, along);
        }
        // a script may switch them off as well: what it says counts again afterwards
        void quiet(bool on)
        {
            static uint8_t own = 0;
            const uint8_t is = static_cast<uint8_t>(sa_guest::rd8(kNoneAtRandom));
            if (on && (!g_quiet || !is))
                own = is, sa_guest::wr8(kNoneAtRandom, 1);
            else if (!on && g_quiet)
                sa_guest::wr8(kNoneAtRandom, own);
            g_quiet = on;
        }
    }

    void frame(int own, const Player (&players)[sa_net::kMaxPlayers], double now, std::vector<Body> &out)
    {
        if (own < 0 || own >= sa_net::kMaxPlayers || !trainer::playerReady())
            return;
        const uint32_t me = rd32(a::kPlayersPed), in = vehicleOf(me), myEngine = in && isTrain(in) ? engineOf(in) : 0;
        // this player's own place, also in a train, where the others do not hear it
        float at[3];
        entityPosition(myEngine ? in : me, at);
        bool other = false;
        for (int p = 0; p < own; ++p)
            other = other || (players[p].here && !players[p].still && !players[p].area && distance(players[p].pos, at) < kOneMakes);
        quiet(other);

        for (auto it = g_copies.begin(); it != g_copies.end();)
        {
            Copy &c = it->second;
            const uint32_t car = carOf(c.car);
            if (c.busy)
            {
                ++it;
                continue;
            }
            if (car && car == myEngine) // this player got in: it is theirs
            {
                g_taken[c.car] = {static_cast<uint8_t>(it->first >> 16), c.is.id};
                // one of the game's own from here on: left behind it goes on to the next station, and the game takes it away once nobody is near
                for (uint32_t each = car, k = 0; each && k < 16; each = inFront(each, kBehind), ++k)
                    sa_guest::wr8(each + kFlags, static_cast<uint8_t>(sa_guest::rd8(each + kFlags) & ~kOfScript));
                sa_guest::wr8(car + kFlags, static_cast<uint8_t>(sa_guest::rd8(car + kFlags) | kStops));
                if (!sa_guest::rd8(car + kCruise))
                    sa_guest::wr8(car + kCruise, 20);
                it = g_copies.erase(it);
                continue;
            }
            const float away = distance(c.is.pos, at);
            const bool old = now - c.heard > kSilentMs || now < c.heard - 1000.0;
            if (old || away > kHideBeyond)
            {
                it = remove(c) ? g_copies.erase(it) : std::next(it);
                continue;
            }
            if (car)
                lead(c, car, now);
            else if (away < kShowWithin && now >= c.next && !(c.is.flags & Derailed))
                c.car = 0, c.derailed = false, make(it->first, c, now);
            ++it;
        }
        if (now >= g_nextTell || g_nextTell - now > 5 * kTellMs)
            g_nextTell = now + kTellMs, tell(own, players, myEngine, now, out);
    }

    void heard(int from, const Body &b, double now)
    {
        if (b.size() != kBytes || from < 0 || from >= sa_net::kMaxPlayers)
            return;
        const uint8_t *p = b.data();
        Train t;
        t.id = take<uint16_t>(p), t.kind = take<uint8_t>(p), t.track = take<uint8_t>(p), t.flags = take<uint8_t>(p), t.from = take<uint8_t>(p), t.was = take<uint16_t>(p);
        t.along = take<float>(p), t.speed = take<float>(p);
        for (float &v : t.pos)
            v = take<float>(p);
        const float metres = metresOf(t.track);
        if (t.kind >= kKindCount || t.track >= kTracks || !(t.along >= -1.0f && t.along <= metres + 1.0f) || !(std::fabs(t.speed) < 5.0f) ||
            !(std::fabs(t.pos[0]) < 4000.0f && std::fabs(t.pos[1]) < 4000.0f && std::fabs(t.pos[2]) < 1000.0f))
            return;
        if (t.from < sa_net::kMaxPlayers) // they have driven away somebody's: that one goes, wherever it is
        {
            if (const auto it = g_copies.find(static_cast<uint32_t>(t.from) << 16 | t.was); it != g_copies.end() && !it->second.busy && remove(it->second))
                g_copies.erase(it);
            const uint32_t me = vehicleOf(rd32(a::kPlayersPed));
            eachOf(a::kVehPoolPtr, a::kVehPoolStride, [&](uint32_t car, int32_t h) {
                if (static_cast<uint16_t>(h) != t.was || !isTrain(car) || g_gone.count(h) || g_taken.count(h) || (me && isTrain(me) && engineOf(me) == car))
                    return;
                for (const auto &[key, c] : g_copies)
                    if (c.car == h)
                        return;
                float at[3];
                if (entityPosition(car, at); distance(at, t.pos) >= 150.0f)
                    return;
                for (uint32_t each = car, k = 0; each && k < 16; each = inFront(each, kBehind), ++k)
                    sa_guest::wr8(each + kFlags, static_cast<uint8_t>(sa_guest::rd8(each + kFlags) | kOfScript)); // the command takes only those
                if (tryRun(kDelete, {i(h)}))
                    g_gone[h] = now + 5000.0;
            });
        }
        Copy &c = g_copies[static_cast<uint32_t>(from) << 16 | t.id];
        if (c.car && (c.is.kind != t.kind || c.is.track != t.track || (c.is.flags ^ t.flags) & Clockwise) && !c.busy && !remove(c)) // another one under that number
            return;
        c.is = t, c.heard = now;
    }

    void forget(int player)
    {
        for (auto it = g_copies.begin(); it != g_copies.end();)
            if (player < 0 || static_cast<int>(it->first >> 16) == player)
                remove(it->second), it = g_copies.erase(it);
            else
                ++it;
        if (player < 0)
            ++g_world, quiet(false), g_taken.clear(), g_gone.clear();
    }

    std::string report()
    {
        size_t shown = 0;
        for (const auto &[key, c] : g_copies)
            shown += carOf(c.car) != 0;
        return sa_str::fmt<96>(" trains=%d,%zu,%zu,%d,%d", g_told, g_copies.size(), shown, g_putBack, g_quiet); // told, heard, shown, put back, none of its own
    }
}

// [sa fork] see sa_storyprops.h
#include "game/sa_storyprops.h"
#include "game/sa_coopstory_core.h"
#include "game/sa_net_shots.h"
#include "game/sa_net_world.h"
#include "game/sa_wideids.h"
#include "util/clock.h"
#include "util/strfmt.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

namespace gtasa::coopstory::props
{
    using namespace net::world;
    namespace
    {
        constexpr uint16_t kMakeObject = 0x0107, kMakeObjectExact = 0x029B, kDeleteObject = 0x0108, kPlaceObject = 0x01BC, kObjectArea = 0x0566;
        constexpr uint16_t kMakePickup = 0x0213, kMakePickupAmmo = 0x032B, kMakeCash = 0x02E1;
        constexpr uint32_t kPickups = ::gtasa::addr::byfile::coop::kPickups, kPickupSize = 0x20u, kPickupCount = 620u; // sa_coop.cpp
        constexpr uint32_t kPickPlace = 0x10u, kPickModel = 0x18u, kPickCount = 0x1Au, kPickType = 0x1Cu;
        constexpr uint32_t kPickupBit = 0x8000u;
        constexpr uint32_t kObjectKind = 0x138u;      // sa_addr.h: 2 a script's
        constexpr uint8_t kEntVisible = 0x80u;        // sa_net_watch.cpp
        constexpr double kAgainMs = 3000.0, kMovesMs = 200.0, kFailedMs = 5000.0;
        constexpr float kShownWithin = 250.0f, kGoneBeyond = 300.0f;

        uint32_t objectOf(int32_t h) { return entityOf(a::kObjPoolPtr, a::kObjectElementSize, h); }
        uint32_t pickup(uint32_t slot) { return kPickups + slot * kPickupSize; }
        bool pickupThere(uint32_t slot) { return sa_guest::rd8(pickup(slot) + kPickType) != 0; }
        uint32_t pickupName(uint32_t slot) { return kPickupBit | slot | static_cast<uint32_t>(sa_guest::rd16(pickup(slot) + kPickCount)) << 16; }

        // ---- the host's ----
        std::vector<int32_t> g_mine; // objects, by handle
        std::vector<uint32_t> g_minePickups;
        uint16_t g_making = 0;
        std::vector<int32_t> g_before;
        bool g_pickBefore[kPickupCount] = {};
        std::map<uint32_t, Prop> g_told;
        double g_wholeAt = -1e9, g_nextTell = 0;
        bool g_wasOn = false;
        int g_emptyLeft = 0; // "nothing there" is said a few times: one message can get lost
        constexpr int kEmptyTimes = 5;
        // ---- a joiner's ----
        std::map<uint32_t, Prop> g_theirs;
        struct Here
        {
            int32_t handle = 0;
            uint16_t model = 0;
            bool busy = false;
            uint8_t kind = 0;    // the object's own, while a save is written
            float at[3] = {}, last[4] = {};
            double next = 0;
            double hitAt = -1e9; // this player's last bullet into it
            bool drawn = false;  // it was shown a frame ago
            bool broke = false;  // it has gone to pieces here since
        };
        std::map<uint32_t, Here> g_shown;
        uint32_t g_round = 0, g_hitsTaken = 0;
        std::vector<HitMsg> g_hits; // to be told
        constexpr size_t kMostHits = 16;
        constexpr double kBrokeMs = 1500.0; // so long the host has to say that it broke there too

        bool makesObject(uint16_t op) { return op == kMakeObject || op == kMakeObjectExact; }
        bool makesPickup(uint16_t op) { return op == kMakePickup || op == kMakePickupAmmo || op == kMakeCash; }
        void dropGone()
        {
            std::erase_if(g_mine, [](int32_t h) { return !objectOf(h); });
            std::erase_if(g_minePickups, [](uint32_t w) { return !pickupThere(w & 0x3FFu) || pickupName(w & 0x3FFu) != w; });
        }
        // the one the last command made
        void settle()
        {
            if (g_mine.size() >= 100 || g_minePickups.size() >= 100) // nobody is told of them while this game is on its own
                dropGone();
            if (makesObject(g_making))
                eachOf(a::kObjPoolPtr, a::kObjectElementSize, [](uint32_t, int32_t h) {
                    if (g_mine.size() < 100 && !std::binary_search(g_before.begin(), g_before.end(), h))
                        g_mine.push_back(h);
                });
            else if (makesPickup(g_making))
                for (uint32_t s = 0; s < kPickupCount; ++s)
                    if (g_minePickups.size() < 100 && !g_pickBefore[s] && pickupThere(s))
                        g_minePickups.push_back(pickupName(s));
            g_making = 0;
        }
        bool sane(const Prop &p)
        {
            for (const float v : p.pos)
                if (!std::isfinite(v) || std::fabs(v) > 10000.0f)
                    return false;
            // a thing every game has: no person, no vehicle, no character of the story
            if (p.model < 321 || (p.model >= sa_net::kFirstVehicle && p.model <= sa_net::kLastVehicle) || p.model >= wideids::kModelSlots)
                return false;
            return sa_guest::inRam(rd32(wideids::kModelInfoPtrs + 4u * p.model), 0x20u);
        }
        bool propNow(int32_t h, Prop &p)
        {
            const uint32_t e = objectOf(h);
            if (!e)
                return false;
            p = {};
            float q[4];
            readPose(e, p.pos, q);
            const uint32_t flags = sa_guest::rd8(e + n::kEntFlags);
            p.which = static_cast<uint32_t>(h), p.model = static_cast<uint16_t>(sa_guest::rd16(e + a::kEntModelIndex)), p.area = static_cast<uint8_t>(rd32(a::kCurrArea));
            p.flags = static_cast<uint8_t>((flags & kEntVisible ? Visible : 0) | (flags & n::kEntCollides ? Solid : 0));
            for (float &v : p.pos)
                v = std::round(v * 100.0f) / 100.0f;
            for (int k = 0; k < 4; ++k)
                p.turn[k] = static_cast<int16_t>(std::lround(std::clamp(q[k], -1.0f, 1.0f) * 32767.0f));
            return sane(p);
        }
        bool pickupNow(uint32_t name, Prop &p)
        {
            const uint32_t s = name & 0x3FFu;
            if (!pickupThere(s) || pickupName(s) != name)
                return false;
            p = {};
            p.which = name, p.model = static_cast<uint16_t>(sa_guest::rd16(pickup(s) + kPickModel)), p.flags = Visible | Pickup, p.area = static_cast<uint8_t>(rd32(a::kCurrArea));
            for (uint32_t k = 0; k < 3; ++k)
                p.pos[k] = static_cast<float>(static_cast<int16_t>(sa_guest::rd16(pickup(s) + kPickPlace + 2 * k))) / 8.0f;
            p.turn[3] = 32767;
            return sane(p);
        }
        bool moved(const Prop &x, const Prop &y)
        {
            int turned = 0;
            for (int k = 0; k < 4; ++k)
                turned = std::max(turned, std::abs(x.turn[k] - y.turn[k]));
            return x.model != y.model || x.flags != y.flags || x.area != y.area || metresApart(x.pos, y.pos) > 0.03f || turned > 300;
        }
        std::vector<uint8_t> bodyOf(const std::vector<Prop> &props, bool whole)
        {
            const Head h{kSubProps, static_cast<uint8_t>(props.size()), static_cast<uint8_t>(whole), 0};
            std::vector<uint8_t> b(sizeof h + props.size() * sizeof(Prop));
            std::memcpy(b.data(), &h, sizeof h);
            if (!props.empty())
                std::memcpy(b.data() + sizeof h, props.data(), props.size() * sizeof(Prop));
            return b;
        }
    }

    bool watches(uint16_t op) { return g_making || makesObject(op) || makesPickup(op); }
    void observe(uint16_t op, bool mission)
    {
        settle();
        if (!mission)
            return;
        if (makesObject(op))
        {
            g_before.clear();
            eachOf(a::kObjPoolPtr, a::kObjectElementSize, [](uint32_t, int32_t h) { g_before.push_back(h); });
            std::sort(g_before.begin(), g_before.end());
            g_making = op;
        }
        else if (makesPickup(op))
        {
            for (uint32_t s = 0; s < kPickupCount; ++s)
                g_pickBefore[s] = pickupThere(s);
            g_making = op;
        }
    }
    void forgetMine() { g_mine.clear(), g_minePickups.clear(), g_making = 0; }

    void tell(double now, bool on, std::vector<std::vector<uint8_t>> &out)
    {
        if (now < g_nextTell && g_nextTell - now < 2 * kMovesMs)
            return;
        g_nextTell = now + kMovesMs;
        if (!on)
        {
            if (std::exchange(g_wasOn, false))
                g_told.clear(), g_emptyLeft = kEmptyTimes, g_wholeAt = now - kAgainMs - 1.0;
            if (g_emptyLeft > 0 && (now - g_wholeAt > kAgainMs || now < g_wholeAt))
                --g_emptyLeft, g_wholeAt = now, out.push_back(bodyOf({}, true));
            return;
        }
        dropGone();
        std::vector<Prop> all, news;
        Prop p;
        for (const uint32_t w : g_minePickups)
            if (all.size() < kMostProps && pickupNow(w, p))
                all.push_back(p);
        for (const int32_t h : g_mine)
            if (all.size() < kMostProps && propNow(h, p))
                all.push_back(p);
        bool whole = !g_wasOn || all.size() != g_told.size() || (now - g_wholeAt > kAgainMs && (!all.empty() || g_emptyLeft > 0)) || now < g_wholeAt;
        for (const Prop &x : all)
            if (const auto it = g_told.find(x.which); it == g_told.end())
                whole = true;
            else if (moved(x, it->second))
                news.push_back(x);
        if (!whole && news.empty())
            return;
        g_wasOn = true;
        if (whole)
            g_told.clear(), g_wholeAt = now, g_emptyLeft = !all.empty() ? kEmptyTimes : std::max(g_emptyLeft - 1, 0);
        for (const Prop &x : whole ? all : news)
            g_told[x.which] = x;
        out.push_back(bodyOf(whole ? all : news, whole));
    }

    void heard(const uint8_t *body, size_t n)
    {
        Head h;
        if (n < sizeof h)
            return;
        std::memcpy(&h, body, sizeof h);
        if (n != sizeof h + h.props * sizeof(Prop) || h.props > kMostProps)
            return;
        if (h.whole)
            g_theirs.clear();
        for (size_t k = 0; k < h.props; ++k)
        {
            Prop p;
            std::memcpy(&p, body + sizeof h + k * sizeof p, sizeof p);
            if (sane(p) && (h.whole || g_theirs.count(p.which)))
                g_theirs[p.which] = p;
        }
    }
    namespace
    {
        void make(const Prop &p, double now)
        {
            Here &h = g_shown[p.which];
            h.model = p.model;
            if (now < h.next)
                return;
            h.next = now + 500.0;
            if (!askForModel(p.model))
                return;
            h.busy = script::call(kModelLoaded, {i(p.model)}, [p, round = g_round](const script::Result &r) {
                const auto at = g_shown.find(p.which);
                if (round != g_round || at == g_shown.end())
                    return;
                at->second.busy = false;
                if (!r.ok || !r.cond)
                    return;
                at->second.busy = script::call(kMakeObjectExact, {i(p.model), f(p.pos[0]), f(p.pos[1]), f(p.pos[2]), Arg::out()}, [p, round](const script::Result &made) {
                    modelUsed(p.model);
                    const auto it = g_shown.find(p.which);
                    const bool ours = round == g_round && it != g_shown.end();
                    const int32_t obj = made.ok ? made.out[0].asInt() : 0;
                    if (!made.ok || obj <= 0) // no room for it: again in a while
                    {
                        if (ours)
                            it->second.busy = false, it->second.next = sa_clock::nowMsF() + kFailedMs;
                        return;
                    }
                    if (!ours)
                        return run(kDeleteObject, {i(obj)});
                    it->second.busy = false, it->second.handle = obj, it->second.next = 0;
                    std::copy(std::begin(p.pos), std::end(p.pos), it->second.at);
                    std::fill(std::begin(it->second.last), std::end(it->second.last), 9.0f);
                    if (p.area)
                        run(kObjectArea, {i(obj), i(p.area)});
                });
            });
        }
        // one frame of a copy
        void place(const Prop &p, Here &h, uint32_t e, double now)
        {
            const uint32_t m = rd32(e + n::kEntMatrix);
            float turn[4], r[3][3];
            for (int k = 0; k < 4; ++k)
                turn[k] = static_cast<float>(p.turn[k]) / 32767.0f;
            if (p.flags & Pickup) // they turn round, as the game's do
            {
                const float half = static_cast<float>(std::fmod(now, 2000.0) / 2000.0) * sa_net::kPi;
                turn[0] = turn[1] = 0, turn[2] = std::sin(half), turn[3] = std::cos(half);
            }
            const float apart = metresApart(p.pos, h.at);
            const bool still = apart < 0.01f, solid = still && p.flags & Solid;
            for (int k = 0; k < 3; ++k) // told five times a second
                h.at[k] = apart > 8.0f || apart < 0.03f ? p.pos[k] : h.at[k] + (p.pos[k] - h.at[k]) * 0.25f;
            uint8_t flags = static_cast<uint8_t>(sa_guest::rd8(e + n::kEntFlags));
            // shot to pieces by this player: it stays so until the host's answer can be here
            h.broke = now - h.hitAt < kBrokeMs && (h.broke || (h.drawn && !(flags & kEntVisible)));
            h.drawn = p.flags & Visible && !h.broke;
            flags &= static_cast<uint8_t>(~(n::kEntCollides | kEntVisible));
            flags |= static_cast<uint8_t>((solid && !h.broke ? n::kEntCollides : 0u) | (h.drawn ? kEntVisible : 0u));
            sa_guest::wr8(e + n::kEntFlags, flags);
            static const float kStill[3] = {};
            writeVec(e + n::kMoveSpeed, kStill), writeVec(e + n::kTurnSpeed, kStill);
            quatToMatrix(turn, r);
            for (uint32_t row = 0; row < 3; ++row)
                writeVec(m + 0x10u * row, r[row]);
            writeVec(m + n::kMatrixPos, h.at);
            if (still && std::equal(turn, turn + 4, h.last))
                return;
            if (tryRun(kPlaceObject, {i(h.handle), f(h.at[0]), f(h.at[1]), f(h.at[2])})) // its picture follows
                std::copy(turn, turn + 4, h.last);
        }
    }
    void frame(bool follow)
    {
        if (!follow && g_shown.empty())
            return;
        const double now = sa_clock::nowMsF();
        const uint32_t me = rd32(a::kPlayersPed);
        float at[3] = {};
        if (me)
            entityPosition(vehicleOf(me) ? vehicleOf(me) : me, at);
        const uint32_t area = rd32(a::kCurrArea);
        for (auto it = g_shown.begin(); it != g_shown.end();)
        {
            Here &h = it->second;
            const auto want = g_theirs.find(it->first);
            const uint32_t e = h.busy || !h.handle ? 0 : objectOf(h.handle);
            if (e && h.kind)
                sa_guest::wr8(e + kObjectKind, std::exchange(h.kind, uint8_t{0}));
            const bool keep = follow && want != g_theirs.end() && want->second.model == h.model && want->second.area == area && metresApart(want->second.pos, at) < kGoneBeyond;
            if (h.busy)
                ++it;
            else if (keep && (e || !h.handle))
            {
                if (e)
                    place(want->second, h, e, now);
                ++it;
            }
            else if (e && !tryRun(kDeleteObject, {i(h.handle)}))
                return;
            else
                it = g_shown.erase(it);
        }
        if (!follow || !me)
            return;
        int room = 2;
        for (const auto &[which, p] : g_theirs)
            if (const auto it = g_shown.find(which); p.area == area && metresApart(p.pos, at) < kShownWithin && (it == g_shown.end() || (!it->second.busy && !it->second.handle && now >= it->second.next)) && room-- > 0)
                make(p, now);
    }
    void shot(uint32_t object, uint32_t weapon, const float from[3], const float at[3])
    {
        for (auto &[which, h] : g_shown)
        {
            if (!object || h.busy || !h.handle || objectOf(h.handle) != object)
                continue;
            h.hitAt = sa_clock::nowMsF();
            for (HitMsg &x : g_hits)
                if (x.which == which && x.weapon == weapon)
                    return void(x.times = static_cast<uint8_t>(std::min<int>(x.times + 1, kMostTimes)));
            HitMsg x{};
            x.sub = kSubHit, x.weapon = static_cast<uint8_t>(weapon), x.times = 1, x.which = which;
            std::copy(from, from + 3, x.from), std::copy(at, at + 3, x.at);
            if (!(which & kPickupBit && g_theirs.count(which) && g_theirs[which].flags & Pickup) && g_hits.size() < kMostHits)
                g_hits.push_back(x);
            return;
        }
    }
    void tellHits(std::vector<std::vector<uint8_t>> &out)
    {
        for (const HitMsg &x : g_hits)
        {
            std::vector<uint8_t> b(sizeof x);
            std::memcpy(b.data(), &x, sizeof x);
            out.push_back(std::move(b));
        }
        g_hits.clear();
    }
    bool isMine(uint32_t object)
    {
        return object && std::any_of(g_mine.begin(), g_mine.end(), [object](int32_t h) { return objectOf(h) == object; });
    }
    void hitHeard(const uint8_t *body, size_t n)
    {
        constexpr float kFarthest = 30.0f; // from the thing's middle: a wall or a container is long
        HitMsg x;
        if (!readHit(body, n, x))
            return;
        const int32_t h = static_cast<int32_t>(x.which);
        const uint32_t e = std::find(g_mine.begin(), g_mine.end(), h) != g_mine.end() ? objectOf(h) : 0;
        float at[3];
        if (!e)
            return;
        entityPosition(e, at);
        if (metresApart(at, x.at) < kFarthest)
            net::shots::hitObject(h, x.weapon, x.times, x.from, x.at), ++g_hitsTaken;
    }
    void beforeSave()
    {
        for (auto &[which, h] : g_shown)
            if (const uint32_t e = h.handle ? objectOf(h.handle) : 0; e && !h.kind)
                h.kind = static_cast<uint8_t>(sa_guest::rd8(e + kObjectKind)), sa_guest::wr8(e + kObjectKind, 1); // the map's: those are not saved
    }
    void worldGone() { ++g_round, g_shown.clear(), g_hits.clear(), forgetMine(); }
    std::string list()
    {
        std::string s = "ok";
        Prop p;
        const auto add = [&s](const Prop &x) { s += sa_str::fmt<96>(" %x:%u:%.2f,%.2f,%.2f:%u:%d,%d,%d,%d", x.which, x.model, x.pos[0], x.pos[1], x.pos[2], x.flags, x.turn[0], x.turn[1], x.turn[2], x.turn[3]); };
        for (const uint32_t w : g_minePickups)
            if (pickupNow(w, p))
                add(p);
        for (const int32_t h : g_mine)
            if (propNow(h, p))
                add(p);
        for (const auto &[which, h] : g_shown)
            if (h.handle && propNow(h.handle, p))
                p.which = which, add(p);
        return s;
    }
    std::string report()
    {
        return sa_str::fmt<200>(" propsMine=%zu pickupsMine=%zu propsHeard=%zu propsShown=%d propHits=%u", g_mine.size(), g_minePickups.size(), g_theirs.size(),
                                static_cast<int>(std::count_if(g_shown.begin(), g_shown.end(), [](const auto &s) { return s.second.handle != 0; })), g_hitsTaken);
    }
}

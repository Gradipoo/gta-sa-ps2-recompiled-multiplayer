// [sa fork] see sa_storybuild.h
#include "game/sa_storybuild.h"
#include "game/sa_coopstory_core.h"
#include "game/sa_net_world.h"
#include "game/sa_storymarks.h"
#include "game/sa_wideids.h"
#include "util/clock.h"
#include "util/strfmt.h"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace gtasa::coopstory::build
{
    using namespace net::world;
    namespace
    {
        constexpr uint16_t kShowBuilding = 0x0363, kSwapBuilding = 0x03B6;
        constexpr uint8_t kEntVisible = 0x80u; // sa_net_watch.cpp
        constexpr double kAgainMs = 3000.0, kLookMs = 500.0;
        constexpr float kNear = 250.0f; // farther away the building may not be in memory
        constexpr int kEmptyTimes = 5;  // "nothing is changed" is said a few times: one message can get lost

        std::vector<Swap> g_mine; // the host's
        std::vector<uint8_t> g_told;
        double g_toldAt = 0;
        int g_emptyLeft = 0;

        std::vector<Swap> g_theirs; // a joiner's
        struct Here
        {
            Swap s{};
            bool known = false;   // what stood there before is known:
            uint16_t before = 0;  // the model, or 0 / 1
            uint16_t last = 0;    // the model it was given last
            double next = 0;
        };
        std::vector<Here> g_here;

        // the building of that model nearest to the place, 0: none in reach
        uint32_t find(uint16_t model, const Swap &s)
        {
            const uint32_t pool = rd32(a::kBldPoolPtr), first = rd32(pool), flags = rd32(pool + 4), size = std::min(rd32(pool + 8), 40000u);
            uint32_t best = 0;
            float away = s.radius;
            if (!model || !sa_guest::inRam(first, size * a::kBuildingElementSize) || !sa_guest::inRam(flags, size))
                return 0;
            for (uint32_t k = 0; k < size; ++k)
            {
                const uint32_t e = first + k * a::kBuildingElementSize;
                if (sa_guest::rd8(flags + k) & 0x80u || sa_guest::rd16(e + a::kEntModelIndex) != model)
                    continue;
                float at[3];
                entityPosition(e, at);
                if (const float d = metresApart(at, s.pos); d < away)
                    best = e, away = d;
            }
            return best;
        }
        int32_t modelNamed(int32_t m) // a negative one: main.scm's own list (sa_scriptguard.cpp)
        {
            if (m >= 0)
                return m;
            const uint32_t k = static_cast<uint32_t>(-m);
            return k < rd32(a::kNumberOfUsedObjects) ? static_cast<int32_t>(rd32(a::kUsedObjectArray + k * 28u + 24u)) : 0;
        }
        bool modelHere(uint16_t m) { return m < wideids::kModelSlots && sa_guest::inRam(rd32(wideids::kModelInfoPtrs + 4u * m), 0x20u); }

        // one look at a building; true: nothing is left to do for it
        bool look(Here &h, const Swap *want)
        {
            const Swap &s = h.s;
            const auto ask = [&s](uint16_t op, int32_t x, int32_t y) { return tryRun(op, {f(s.pos[0]), f(s.pos[1]), f(s.pos[2]), f(s.radius), i(x), i(y)}); };
            if (s.there != kOtherModel)
            {
                const uint32_t e = find(s.base, s);
                if (!e)
                    return !want && !h.known;
                const uint16_t is = sa_guest::rd8(e + n::kEntFlags) & kEntVisible ? 1 : 0;
                if (!h.known)
                    h.known = true, h.before = is;
                const uint16_t to = want ? want->there : h.before;
                if (is != to)
                    ask(kShowBuilding, s.base, to);
                return is == to && !want;
            }
            uint16_t is = 0;
            for (const uint16_t m : {want ? want->now : h.last, h.last, s.base})
                if (!is && find(m, s))
                    is = m;
            if (!is)
                return !want && !h.known;
            if (!h.known)
                h.known = true, h.before = is;
            const uint16_t to = want ? want->now : h.before;
            if (is != to && modelHere(to) && ask(kSwapBuilding, is, to))
                h.last = to;
            return is == to && !want;
        }
    }

    bool watches(uint16_t op) { return op == kShowBuilding || op == kSwapBuilding; }
    void observe(uint32_t script, uint32_t ip, uint16_t op, bool mission)
    {
        if (!mission || !watches(op) || !sa_guest::inRam(ip, 64))
            return;
        uint8_t p[56];
        for (uint32_t k = 0; k < sizeof p; ++k)
            p[k] = static_cast<uint8_t>(sa_guest::rd8(ip + 2 + k));
        const auto word = [script](bool global, uint32_t at) { return marks::wordOf(script, global, at); };
        float v[4];
        int32_t whole[2];
        size_t at = 0, len = 0;
        for (float &x : v)
        {
            if (!floatValue(p + at, sizeof p - at, word, x, len))
                return;
            at += len;
        }
        for (int32_t &x : whole)
        {
            int kind = 0;
            if (!numberOperand(p + at, sizeof p - at, x, len, kind))
                return;
            if (kind)
                x = static_cast<int32_t>(word(kind == 1, static_cast<uint32_t>(x)));
            at += len;
        }
        const int32_t one = modelNamed(whole[0]), two = op == kSwapBuilding ? modelNamed(whole[1]) : one;
        if (one <= 0 || two <= 0 || one >= static_cast<int32_t>(wideids::kModelSlots) || two >= static_cast<int32_t>(wideids::kModelSlots))
            return;
        Swap s{};
        std::copy(v, v + 3, s.pos), s.radius = v[3];
        s.base = static_cast<uint16_t>(one), s.now = static_cast<uint16_t>(two), s.there = op == kSwapBuilding ? kOtherModel : static_cast<uint8_t>(whole[1] != 0);
        if (find(s.base, s)) // not a thing the mission has made: sa_storyprops.h tells of those
            noteSwap(g_mine, s);
    }
    void forgetMine() { g_mine.clear(); }

    void tell(double now, bool on, std::vector<std::vector<uint8_t>> &out)
    {
        const std::vector<uint8_t> body = packSwaps(on ? g_mine : std::vector<Swap>{});
        const bool empty = body.size() == packSwaps({}).size(), news = body != g_told && !(empty && g_told.empty());
        if (news && empty)
            g_emptyLeft = kEmptyTimes;
        if (!news && ((empty && g_emptyLeft <= 0) || (now - g_toldAt < kAgainMs && now >= g_toldAt)))
            return;
        if (empty)
            --g_emptyLeft;
        g_told = body, g_toldAt = now;
        out.push_back(body);
    }

    void heard(const uint8_t *body, size_t n) { readSwaps(body, n, g_theirs); }
    void frame(bool follow)
    {
        if (!follow)
            g_theirs.clear();
        for (const Swap &s : g_theirs)
            if (std::none_of(g_here.begin(), g_here.end(), [&s](const Here &h) { return samePlace(h.s, s); }) && g_here.size() < 2 * kMostSwaps)
            {
                Here h;
                h.s = s;
                g_here.push_back(h);
            }
        const uint32_t me = g_here.empty() ? 0 : rd32(a::kPlayersPed);
        if (!me)
            return;
        float at[3];
        entityPosition(vehicleOf(me) ? vehicleOf(me) : me, at);
        const double now = sa_clock::nowMsF();
        for (auto it = g_here.begin(); it != g_here.end();)
        {
            const auto want = std::find_if(g_theirs.begin(), g_theirs.end(), [&](const Swap &s) { return samePlace(it->s, s); });
            const bool wanted = want != g_theirs.end();
            if (wanted && (want->there == kOtherModel) == (it->s.there == kOtherModel)) // what the report says
                it->s.now = want->now, it->s.there = want->there;
            bool done = !wanted && !it->known;
            if (!done && metresApart(at, it->s.pos) < kNear && (now >= it->next || it->next - now > 2 * kLookMs))
                it->next = now + kLookMs, done = look(*it, wanted ? &*want : nullptr);
            it = done ? g_here.erase(it) : it + 1;
        }
    }
    void worldGone() { g_here.clear(), forgetMine(); }
    std::string report()
    {
        std::string s = sa_str::fmt<64>(" buildMine=%zu buildHeard=%zu", g_mine.size(), g_theirs.size());
        for (const Here &h : g_here)
            s += sa_str::fmt<64>(" build=%u:%u:%u:%d:%u", h.s.base, h.s.now, h.s.there, h.known, h.before);
        return s;
    }
}

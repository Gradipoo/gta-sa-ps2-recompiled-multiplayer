// [sa fork] see sa_storyhud.h
#include "game/sa_storyhud.h"
#include "game/sa_coopstory_core.h"
#include "game/sa_net_crowd.h"
#include "game/sa_net_world.h"
#include "game/sa_storymarks.h"
#include "util/strfmt.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

namespace gtasa::coopstory::hud
{
    using namespace net::world;
    namespace
    {
        constexpr uint16_t kClock = 0x014E, kClockText = 0x03C3, kClockOff = 0x014F, kClockStands = 0x0396, kCounter = 0x0150, kCounterText = 0x03C4, kCounterLine = 0x04F7,
                           kCounterOff = 0x0151;
        constexpr uint16_t kBlips[] = {0x0186, 0x0187, 0x0188, 0x018A, 0x02A7, 0x02A8, 0x04CE, 0x0570, 0x03DC}; // for a car, a person, a thing, a place; with a picture ...
        constexpr uint16_t kBlipDoor = 0x08DC; // SET_BLIP_ENTRY_EXIT
        constexpr float kDoorStep = 0.25f;
        constexpr uint16_t kSpriteBlip = 0x02A8, kBlipForCar = 0x0186, kBlipForChar = 0x0187;
        constexpr uint32_t kBlipEntity = 0x4, kBlipSize = 0x1C, kBlipShow = 0x26;
        constexpr double kAgainMs = 2000.0, kMovesMs = 400.0;

        // ---- the host's ----
        Shown g_clock{}, g_counter[kMostCounters] = {};
        std::vector<uint32_t> g_mine; // the mission's blips, by handle
        struct Door
        {
            int16_t at[2] = {};
            uint8_t within = 0;
        };
        std::map<uint32_t, Door> g_doors; // and the entrances some of them are tied to
        bool g_making = false;
        bool g_before[n::kTraceCount] = {};
        std::vector<uint8_t> g_told;
        double g_toldAt = 0, g_nextTell = 0;
        // ---- a joiner's ----
        Head g_theirs{};
        std::vector<Blip> g_blips;
        bool g_news = false, g_follows = false;
        Shown g_here[1 + kMostCounters] = {}; // as shown here: the clock, then the counters
        // What this game's own scripts had in a variable that holds a clock or a counter of the host's: it comes back when that goes, and before a save
        struct Own
        {
            int32_t value = 0, shown = 0;
            bool busy = false, saving = false; // the command that ends the clock has not run yet; the own value is in for a save, `shown` comes back
        };
        std::map<uint16_t, Own> g_own;
        struct Here
        {
            int32_t handle = 0;
            bool busy = false, gone = false;
            uint8_t sprite = 0;
            int32_t on = 0; // the copy it goes with, 0: a place
            Door door{};    // told to the game
        };
        std::map<uint32_t, Here> g_shown; // by the host's handle
        uint32_t g_round = 0;

        uint32_t trace(uint32_t slot) { return a::kRadarTrace + slot * n::kTraceSize; }
        bool inUse(uint32_t slot) { return (sa_guest::rd8(trace(slot) + n::kTraceFlags) & n::kTraceInUse) != 0; }
        uint32_t handleOf(uint32_t slot) { return slot | static_cast<uint32_t>(sa_guest::rd16(trace(slot) + n::kTraceCounter)) << 16; }
        uint32_t traceOf(uint32_t handle)
        {
            const uint32_t slot = handle & 0xFFFFu;
            return slot < n::kTraceCount && inUse(slot) && handleOf(slot) == handle ? trace(slot) : 0;
        }
        // the scripts begin with a jump over their variables: where it goes to is their end
        bool goodVar(uint32_t var)
        {
            const uint32_t end = static_cast<uint32_t>(sa_guest::rd8(a::kScriptSpace + 3) | sa_guest::rd8(a::kScriptSpace + 4) << 8 | sa_guest::rd8(a::kScriptSpace + 5) << 16);
            return var >= 8 && var + 4 <= end && !(var & 3);
        }
        // [sa fork] a joiner's: the host names it, so not the one that says "on a mission"
        bool mayHold(uint32_t var) { return goodVar(var) && var != rd32(a::kOnMissionOfsVar); }
        int32_t value(uint16_t var) { return goodVar(var) ? static_cast<int32_t>(rd32(a::kScriptSpace + var)) : 0; }

        bool blipNow(uint32_t handle, Blip &b)
        {
            const uint32_t t = traceOf(handle);
            if (!t)
                return false;
            b = {};
            b.on = kNobody, b.which = handle, b.colour = rd32(t), b.size = static_cast<uint8_t>(sa_guest::rd8(t + kBlipSize)), b.sprite = static_cast<uint8_t>(sa_guest::rd8(t + n::kTraceSprite));
            b.flags = static_cast<uint8_t>(sa_guest::rd8(t + n::kTraceFlags)), b.show = static_cast<uint8_t>(sa_guest::rd8(t + kBlipShow) & 3);
            if (const auto it = g_doors.find(handle); it != g_doors.end())
                std::copy(it->second.at, it->second.at + 2, b.door), b.doorWithin = it->second.within;
            const int type = sa_guest::rd8(t + kBlipShow) >> 2 & 15;
            readVec(t + n::kTracePos, b.pos);
            if (type >= 1 && type <= 3) // it goes with a car, a person or a thing
            {
                const uint32_t pool = type == 1 ? a::kVehPoolPtr : type == 2 ? a::kPedPoolPtr : a::kObjPoolPtr, h = rd32(t + kBlipEntity);
                if (!script::liveHandle(pool, h))
                    return false;
                const uint32_t e = type == 1 ? carOf(static_cast<int32_t>(h)) : type == 2 ? pedOf(static_cast<int32_t>(h)) : rd32(rd32(pool)) + (h >> 8) * a::kObjectElementSize;
                if (!sa_guest::inRam(e, 0x40u))
                    return false;
                const uint32_t shown = type == 2 && vehicleOf(e) ? vehicleOf(e) : e;
                entityPosition(shown, b.pos);
                if (uint32_t name = 0; type != 3 && b.show & 1 && !b.sprite && net::crowd::sharedName(shown, 0, name)) // its arrow in the street is on
                    b.on = name;
            }
            return std::isfinite(b.pos[0]) && std::isfinite(b.pos[1]) && std::isfinite(b.pos[2]);
        }
        // the one the last command made: it took a free place
        void settle()
        {
            if (!g_making)
                return;
            g_making = false;
            if (g_mine.size() >= 200) // nobody is told of them while this game is on its own
                std::erase_if(g_mine, [](uint32_t w) { return !traceOf(w); });
            for (uint32_t s = 0; s < n::kTraceCount; ++s)
                if (inUse(s) && !g_before[s])
                {
                    if (g_mine.size() < 200)
                        g_mine.push_back(handleOf(s));
                    return;
                }
        }
    }

    bool watches(uint16_t op) { return g_making || op == kBlipDoor || (op >= kClock && op <= kCounterOff) || op == kClockText || op == kClockStands || op == kCounterText || op == kCounterLine || std::find(std::begin(kBlips), std::end(kBlips), op) != std::end(kBlips); }
    void observe(uint32_t script, uint32_t ip, uint16_t op, bool mission)
    {
        settle();
        if (!mission)
            return;
        if (std::find(std::begin(kBlips), std::end(kBlips), op) != std::end(kBlips))
        {
            g_making = true;
            for (uint32_t s = 0; s < n::kTraceCount; ++s)
                g_before[s] = inUse(s);
            return;
        }
        if (!sa_guest::inRam(ip, 40))
            return;
        uint8_t p[32];
        for (uint32_t k = 0; k < sizeof p; ++k)
            p[k] = static_cast<uint8_t>(sa_guest::rd8(ip + 2 + k));
        size_t at = 0, len = 0;
        int32_t var = 0, way = 0, line = 0;
        if (op == kBlipDoor)
        {
            const auto word = [script](bool global, uint32_t k) { return marks::wordOf(script, global, k); };
            int kind = 0;
            float v[3];
            if (!numberOperand(p, sizeof p, var, at, kind) || !kind)
                return;
            for (float &x : v)
            {
                if (!floatValue(p + at, sizeof p - at, word, x, len))
                    return;
                at += len;
            }
            if (std::fabs(v[0]) < 8000.0f && std::fabs(v[1]) < 8000.0f && v[2] >= 1.0f && g_doors.size() < 200)
                g_doors[word(kind == 1, static_cast<uint32_t>(var))] = {{static_cast<int16_t>(std::lround(v[0] / kDoorStep)), static_cast<int16_t>(std::lround(v[1] / kDoorStep))}, static_cast<uint8_t>(std::min(v[2], 200.0f))};
            return;
        }
        if (op == kClockStands)
            return void(intOperand(p, sizeof p, way, len) ? g_clock.line = way ? 1 : 0 : 0);
        if (p[0] != 2) // a script-wide variable, as every mission has it
            return;
        var = p[1] | p[2] << 8, at = 3;
        if (!goodVar(static_cast<uint32_t>(var)))
            return;
        if (op == kClockOff)
        {
            if (g_clock.var == var)
                g_clock = {};
            return;
        }
        if (op == kCounterOff)
        {
            for (Shown &c : g_counter)
                if (c.var == var)
                    c = {};
            return;
        }
        if (!intOperand(p + at, sizeof p - at, way, len))
            return;
        at += len;
        if (op == kCounterLine)
        {
            if (!intOperand(p + at, sizeof p - at, line, len))
                return;
            at += len;
        }
        Shown s{};
        s.var = static_cast<uint16_t>(var), s.way = way ? 1 : 0, s.line = static_cast<uint8_t>(std::clamp(line, 0, 4));
        char label[9] = {};
        if (op == kClockText || op == kCounterText || op == kCounterLine)
            if (labelOperand(p + at, sizeof p - at, label, len))
                std::memcpy(s.label, label, 8);
        if (op == kClock || op == kClockText)
            return void(g_clock = s);
        Shown *to = nullptr;
        for (Shown &c : g_counter)
            if (c.var == s.var || (c.var && std::max<int>(c.line, 1) == std::max<int>(s.line, 1)))
                to = &c;
        for (Shown &c : g_counter)
            if (!to && !c.var)
                to = &c;
        if (to)
            *to = s;
    }
    void forgetMine()
    {
        g_clock = {}, g_mine.clear(), g_doors.clear(), g_making = false;
        std::fill(std::begin(g_counter), std::end(g_counter), Shown{});
    }
    void tell(double now, bool on, std::vector<std::vector<uint8_t>> &out)
    {
        if (now < g_nextTell && g_nextTell - now < 2 * kMovesMs)
            return;
        g_nextTell = now + 100.0;
        if (!on)
        {
            if (!g_told.empty())
                g_told.clear(), out.push_back({kSubHud, 0, 0, 0}); // nothing any more
            return;
        }
        Head h{};
        h.sub = kSubHud, h.clock = g_clock;
        std::copy(std::begin(g_counter), std::end(g_counter), std::begin(h.counter));
        for (Shown &c : h.counter)
            c.value = c.var ? value(c.var) : 0;
        std::vector<Blip> blips;
        std::erase_if(g_mine, [](uint32_t w) { return !traceOf(w); });
        std::erase_if(g_doors, [](const auto &d) { return !traceOf(d.first); });
        for (const uint32_t w : g_mine)
            if (Blip b; blips.size() < kMostBlips && blipNow(w, b))
            {
                for (float &v : b.pos) // small steps of a car are nothing new
                    v = std::round(v * 2.0f) / 2.0f;
                blips.push_back(b);
            }
        h.blips = static_cast<uint8_t>(blips.size());
        std::vector<uint8_t> body(sizeof h + blips.size() * sizeof(Blip));
        std::memcpy(body.data(), &h, sizeof h);
        if (!blips.empty())
            std::memcpy(body.data() + sizeof h, blips.data(), blips.size() * sizeof(Blip));
        if (body == g_told && now - g_toldAt < kAgainMs && now >= g_toldAt) // the clock runs on by itself over there
            return;
        g_told = body, g_toldAt = now, g_nextTell = now + kMovesMs;
        if (h.clock.var)
        {
            h.clock.value = value(h.clock.var);
            std::memcpy(body.data(), &h, sizeof h);
        }
        out.push_back(std::move(body));
    }

    void heard(const uint8_t *body, size_t n)
    {
        g_theirs = {}, g_blips.clear(), g_news = true;
        if (n < sizeof(Head))
            return;
        std::memcpy(&g_theirs, body, sizeof g_theirs);
        const size_t many = std::min<size_t>(g_theirs.blips, (n - sizeof(Head)) / sizeof(Blip));
        for (size_t k = 0; k < many && k < kMostBlips; ++k)
        {
            Blip b;
            std::memcpy(&b, body + sizeof(Head) + k * sizeof b, sizeof b);
            if (std::isfinite(b.pos[0]) && std::isfinite(b.pos[1]) && std::isfinite(b.pos[2]) && std::fabs(b.pos[0]) < 10000.0f && std::fabs(b.pos[1]) < 10000.0f && b.sprite < 64)
                g_blips.push_back(b);
        }
    }
    namespace
    {
        void setValue(uint16_t var, int32_t v) { sa_guest::wr32(a::kScriptSpace + var, static_cast<uint32_t>(v)); }
        bool shownHere(uint16_t var) { return std::any_of(std::begin(g_here), std::end(g_here), [var](const Shown &s) { return s.var == var; }); }
        void giveBack()
        {
            for (auto it = g_own.begin(); it != g_own.end();)
                if (it->second.busy || shownHere(it->first))
                    ++it;
                else
                    setValue(it->first, it->second.value), it = g_own.erase(it);
        }
        void showValues(bool follow, bool still)
        {
            for (auto &[var, own] : g_own) // the save is written
                if (std::exchange(own.saving, false))
                    setValue(var, own.shown);
            giveBack();
            for (int k = 0; k <= kMostCounters; ++k)
            {
                Shown want = follow ? (k ? g_theirs.counter[k - 1] : g_theirs.clock) : Shown{};
                if (!mayHold(want.var))
                    want = {};
                if (still && !k && want.var)
                    want.line = 1;
                Shown &is = g_here[k];
                const bool same = is.var == want.var && is.way == want.way && (k == 0 || is.line == want.line) && !std::memcmp(is.label, want.label, 8);
                if (is.var && !same)
                {
                    if (!k && is.line) // the game's switch for it goes on for the next clock
                    {
                        if (!tryRun(kClockStands, {i(0)}))
                            return;
                        is.line = 0;
                    }
                    bool &busy = g_own[is.var].busy; // the clock runs on until the command has run
                    busy = true;
                    if (!script::call(k ? kCounterOff : kClockOff, {Arg::global(is.var)}, [var = is.var, round = g_round](const script::Result &) {
                            if (const auto at = g_own.find(var); round == g_round && at != g_own.end())
                                at->second.busy = false;
                        }))
                        return void(busy = false);
                    is = {};
                }
                if (!want.var)
                    continue;
                const auto [own, fresh] = g_own.try_emplace(want.var);
                if (fresh)
                    own->second.value = value(want.var);
                if ((g_news || fresh) && (k || !same || std::abs(static_cast<int64_t>(value(want.var)) - want.value) > 1000))
                    setValue(want.var, want.value);
                if (!same)
                {
                    char label[9] = {};
                    std::memcpy(label, want.label, 8);
                    std::vector<Arg> args{Arg::global(want.var), i(want.way)};
                    if (k && want.line)
                        args.push_back(i(want.line));
                    if (label[0])
                        args.push_back(Arg::text(label));
                    if (!tryRun(k == 0 ? label[0] ? kClockText : kClock : want.line && label[0] ? kCounterLine : label[0] ? kCounterText : kCounter, std::move(args)))
                        return;
                    is = want;
                    if (!k)
                        is.line = 0;
                }
                if (k == 0 && is.line != want.line && tryRun(kClockStands, {i(want.line)}))
                    is.line = want.line;
            }
        }
        // the copy here of what the host's marker goes with, 0: none (a car a player drives, or too far away)
        int32_t copyFor(const Blip &b, bool &car)
        {
            const uint32_t e = b.on == kNobody || b.sprite ? 0 : net::crowd::entityNamed(b.on, -1);
            const int32_t h = scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, e);
            return (car = h != 0) ? h : scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, e);
        }
        void showBlips(bool follow)
        {
            bool car = false;
            for (auto it = g_shown.begin(); it != g_shown.end();)
            {
                Here &h = it->second;
                const auto want = std::find_if(g_blips.begin(), g_blips.end(), [&](const Blip &b) { return b.which == it->first; });
                const bool keep = follow && want != g_blips.end() && want->sprite == h.sprite && copyFor(*want, car) == h.on;
                if (h.busy || (keep && traceOf(static_cast<uint32_t>(h.handle))))
                    ++it;
                else if (h.handle && traceOf(static_cast<uint32_t>(h.handle)) && !tryRun(kRemoveBlip, {i(h.handle)}))
                    return;
                else
                    it = g_shown.erase(it);
            }
            if (!follow)
                return;
            int room = 4; // commands at once
            for (const Blip &b : g_blips)
            {
                const auto it = g_shown.find(b.which);
                if (it == g_shown.end())
                {
                    if (--room < 0)
                        return;
                    const int32_t on = copyFor(b, car);
                    std::vector<Arg> args{f(b.pos[0]), f(b.pos[1]), f(b.pos[2])};
                    if (on)
                        args = {i(on)};
                    if (b.sprite)
                        args.push_back(i(b.sprite));
                    args.push_back(Arg::out());
                    if (!script::call(on ? (car ? kBlipForCar : kBlipForChar) : b.sprite ? kSpriteBlip : static_cast<uint16_t>(kBlipForCoord), std::move(args), [which = b.which, round = g_round](const script::Result &r) {
                            const auto at = g_shown.find(which);
                            if (round != g_round || at == g_shown.end())
                                return;
                            at->second.busy = false, at->second.handle = r.ok ? r.out[0].asInt() : 0;
                        }))
                        return;
                    g_shown[b.which] = {0, true, false, b.sprite, on, {}};
                    continue;
                }
                if (Door &d = it->second.door; b.doorWithin && !it->second.busy && traceOf(static_cast<uint32_t>(it->second.handle)) && (d.within != b.doorWithin || d.at[0] != b.door[0] || d.at[1] != b.door[1]) &&
                                               tryRun(kBlipDoor, {i(it->second.handle), f(b.door[0] * kDoorStep), f(b.door[1] * kDoorStep), f(b.doorWithin)}))
                    d = {{b.door[0], b.door[1]}, b.doorWithin};
                if (const uint32_t t = it->second.busy ? 0 : traceOf(static_cast<uint32_t>(it->second.handle)); t && g_news)
                {
                    if (!it->second.on) // else the game follows it
                        writeVec(t + n::kTracePos, b.pos);
                    sa_guest::wr32(t, b.colour);
                    sa_guest::wr8(t + kBlipSize, b.size);
                    sa_guest::wr8(t + n::kTraceFlags, static_cast<uint8_t>(b.flags | n::kTraceInUse));
                    sa_guest::wr8(t + kBlipShow, static_cast<uint8_t>((sa_guest::rd8(t + kBlipShow) & ~3) | (b.show & 3)));
                }
            }
        }
    }
    void frame(bool follow, bool still)
    {
        if (!follow && !g_follows && g_shown.empty() && g_own.empty())
            return;
        const bool dressing = std::any_of(g_shown.begin(), g_shown.end(), [](const auto &s) { return s.second.busy; });
        g_follows = follow;
        showValues(follow, still), showBlips(follow);
        g_follows = follow || std::any_of(std::begin(g_here), std::end(g_here), [](const Shown &s) { return s.var; });
        g_news = dressing || std::any_of(g_shown.begin(), g_shown.end(), [](const auto &s) { return s.second.busy; }); // a new one gets its colour once it is there
    }
    void beforeSave()
    {
        for (auto &[var, own] : g_own)
            if (!std::exchange(own.saving, true))
                own.shown = value(var), setValue(var, own.value);
    }
    void worldGone()
    {
        ++g_round, g_shown.clear(), g_own.clear(), g_mine.clear(), g_doors.clear(), g_making = false, g_news = true;
        std::fill(std::begin(g_here), std::end(g_here), Shown{});
    }
    std::string report()
    {
        return sa_str::fmt<256>(" hudMine=%zu clock=%u:%d hudShown=%zu clockHere=%u:%d counters=%d", g_mine.size(), g_clock.var, value(g_clock.var), g_shown.size(), g_here[0].var, value(g_here[0].var),
                                static_cast<int>(std::count_if(std::begin(g_here) + 1, std::end(g_here), [](const Shown &s) { return s.var; })));
    }
}

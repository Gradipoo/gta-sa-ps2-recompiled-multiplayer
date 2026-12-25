// [sa fork] see sa_storymarks.h
#include "game/sa_storymarks.h"
#include "game/sa_coopstory_core.h"
#include "game/sa_net_world.h"
#include "util/clock.h"
#include "util/strfmt.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

namespace gtasa::coopstory::marks
{
    using namespace net::world;
    namespace
    {
        constexpr uint16_t kAddSphere = 0x03BC, kRemoveSphere = 0x03BD, kMakeCheckpoint = 0x06D5, kDeleteCheckpoint = 0x06D6, kGroundZ = 0x02CE;
        constexpr double kDrawnMs = 500.0, kAgainMs = 3000.0, kMovesMs = 200.0;
        constexpr float kShownWithin = 250.0f, kGoneBeyond = 280.0f;
        constexpr uint32_t kCheckpointBit = 0x80000000u;

        uint32_t checkpoint(uint32_t slot) { return a::kCheckpoints + slot * a::kCheckpointSize; }
        bool checkpointThere(uint32_t slot) { return sa_guest::rd8(checkpoint(slot) + a::kCheckpointUsed) != 0; }

        // ---- the host's ----
        struct Mine
        {
            Mark m{};
            double drawn = 0;                                // a cylinder: the check ran for the last time
            bool ground = false, asked = false, high = true; // it lies on the ground; how high that is was asked for; is known
            double askedAt = 0;
        };
        std::map<uint32_t, Mine> g_mine; // a cylinder by its command's place in the script, as the game does; a checkpoint by its place in the table
        bool g_making = false, g_before[a::kCheckpointCount] = {};
        Mark g_made{};
        std::vector<uint8_t> g_told;
        double g_toldAt = 0, g_nextTell = 0, g_lastFrame = 0;
        // ---- a joiner's ----
        std::vector<Mark> g_theirs;
        struct Here
        {
            Mark m{};
            int32_t handle = 0;
            bool busy = false, made = false;
        };
        std::map<uint32_t, Here> g_shown;
        uint32_t g_round = 0;

        bool good(const Mark &m)
        {
            for (int k = 0; k < 3; ++k)
                if (!std::isfinite(m.pos[k]) || !std::isfinite(m.next[k]) || std::fabs(m.pos[k]) > 10000.0f || std::fabs(m.next[k]) > 10000.0f)
                    return false;
            return m.checkpoint < 2 && std::isfinite(m.radius) && m.radius > 0.0f && m.radius < 200.0f;
        }
        // the checkpoint the last command made
        void settle()
        {
            if (!g_making)
                return;
            g_making = false;
            for (uint32_t s = 0; s < a::kCheckpointCount; ++s)
                if (checkpointThere(s) && !g_before[s])
                {
                    g_made.which = kCheckpointBit | s;
                    g_mine[g_made.which] = Mine{g_made};
                    return;
                }
        }
        void askGround(Mine &x, double now)
        {
            if (x.asked || (x.askedAt > 0 && now - x.askedAt < kAgainMs && now >= x.askedAt))
                return;
            x.askedAt = now;
            x.asked = script::call(kGroundZ, {f(x.m.pos[0]), f(x.m.pos[1]), f(1000.0f), Arg::out()}, [which = x.m.which](const script::Result &r) {
                const auto it = g_mine.find(which);
                if (it == g_mine.end())
                    return;
                it->second.asked = false;
                if (const float z = r.ok ? r.out[0].asFloat() : 0.0f; z != 0.0f && std::isfinite(z)) // 0: the streets there are not loaded
                    it->second.m.pos[2] = z, it->second.high = true;
            });
        }
    }

    // a variable of `script`, as sa_coopstory.cpp reads them; ~0 (no number) when there is none
    uint32_t wordOf(uint32_t script, bool global, uint32_t at)
    {
        constexpr uint32_t kIsMission = 0xDC, kLocals = 0x3C;
        const bool mission = sa_guest::rd8(script + kIsMission) != 0;
        if (global ? at < 8 || at >= 0x20000 || at & 3 : at >= (mission ? 1024u : 32u))
            return ~0u;
        const uint32_t from = global ? a::kScriptSpace + at : (mission ? a::kMissionLocals : script + kLocals) + 4u * at;
        return sa_guest::inRam(from, 4) ? rd32(from) : ~0u;
    }
    bool watches(uint16_t op) { return g_making || op == kMakeCheckpoint || drawsSphere(op); }
    void observe(uint32_t script, uint32_t ip, uint16_t op, bool mission)
    {
        settle();
        if (!mission || !sa_guest::inRam(ip, 80))
            return;
        uint8_t p[72];
        for (uint32_t k = 0; k < sizeof p; ++k)
            p[k] = static_cast<uint8_t>(sa_guest::rd8(ip + 2 + k));
        const auto word = [script](bool global, uint32_t at) { return wordOf(script, global, at); };
        if (op == kMakeCheckpoint)
        {
            int32_t type = 0;
            size_t at = 0, len = 0;
            int kind = 0;
            if (!numberOperand(p, sizeof p, type, at, kind))
                return;
            if (kind)
                type = static_cast<int32_t>(word(kind == 1, static_cast<uint32_t>(type)));
            float v[7];
            for (int k = 0; k < 7; ++k, at += len)
                if (!floatValue(p + at, sizeof p - at, word, v[k], len))
                    return;
            g_made = {};
            g_made.checkpoint = 1, g_made.type = static_cast<uint8_t>(type), g_made.radius = v[6];
            std::copy(v, v + 3, g_made.pos), std::copy(v + 3, v + 6, g_made.next);
            if (type < 0 || type > 255 || !good(g_made))
                return;
            g_making = true;
            for (uint32_t s = 0; s < a::kCheckpointCount; ++s)
                g_before[s] = checkpointThere(s);
            return;
        }
        Sphere s;
        if (!locateSphere(op, p, sizeof p, word, s))
            return;
        const uint32_t which = ip & ~kCheckpointBit;
        auto it = g_mine.find(which);
        if (it == g_mine.end())
        {
            if (g_mine.size() >= 64) // nobody is told of them while this game is on its own: the old ones are still here
                std::erase_if(g_mine, [now = sa_clock::nowMsF()](const auto &x) { return !(x.first & kCheckpointBit) && now - x.second.drawn > kDrawnMs; });
            if (g_mine.size() >= 64)
                return;
            it = g_mine.emplace(which, Mine{}).first;
        }
        Mine &x = it->second;
        x.drawn = sa_clock::nowMsF();
        if (x.m.radius == s.radius && x.m.pos[0] == s.pos[0] && x.m.pos[1] == s.pos[1] && (s.ground ? x.ground : !x.ground && x.m.pos[2] == s.pos[2]))
            return;
        x.m = {}, x.m.which = which, x.m.radius = s.radius, x.ground = s.ground, x.high = !s.ground, x.askedAt = 0;
        std::copy(s.pos, s.pos + 3, x.m.pos);
    }
    void forgetMine() { g_mine.clear(), g_making = false; }

    void tell(double now, bool on, std::vector<std::vector<uint8_t>> &out)
    {
        if (const double still = now - std::exchange(g_lastFrame, now); still > 250.0) // this game stood still: no check could run
            for (auto &[which, x] : g_mine)
                x.drawn += still;
        if (now < g_nextTell && g_nextTell - now < 2 * kMovesMs)
            return;
        g_nextTell = now + kMovesMs;
        std::vector<Mark> all;
        if (on)
        {
            std::erase_if(g_mine, [now](const auto &x) {
                return x.first & kCheckpointBit ? !checkpointThere(x.first & ~kCheckpointBit) : now - x.second.drawn > kDrawnMs;
            });
            for (auto &[which, x] : g_mine)
            {
                if (which & kCheckpointBit) // it may be moved
                    readVec(checkpoint(which & ~kCheckpointBit) + a::kCheckpointPos, x.m.pos);
                if (x.ground)
                    askGround(x, now);
                if (x.high && good(x.m) && all.size() < kMostMarks)
                    all.push_back(x.m);
            }
        }
        if (all.empty() && g_told.empty())
            return;
        const Head h{kSubMarks, static_cast<uint8_t>(all.size()), {}};
        std::vector<uint8_t> body(sizeof h + all.size() * sizeof(Mark));
        std::memcpy(body.data(), &h, sizeof h);
        if (!all.empty())
            std::memcpy(body.data() + sizeof h, all.data(), all.size() * sizeof(Mark));
        if (body == g_told && now - g_toldAt < kAgainMs && now >= g_toldAt)
            return;
        g_told = all.empty() ? std::vector<uint8_t>{} : body, g_toldAt = now;
        out.push_back(std::move(body));
    }

    void heard(const uint8_t *body, size_t n)
    {
        Head h;
        if (n < sizeof h)
            return;
        std::memcpy(&h, body, sizeof h);
        if (h.marks > kMostMarks || n != sizeof h + h.marks * sizeof(Mark))
            return;
        g_theirs.clear();
        for (size_t k = 0; k < h.marks; ++k)
        {
            Mark m;
            std::memcpy(&m, body + sizeof h + k * sizeof m, sizeof m);
            if (good(m))
                g_theirs.push_back(m);
        }
    }
    namespace
    {
        // the game looks for a free place without a check that there is one
        bool room(bool checkpoints)
        {
            uint32_t used = 0;
            const uint32_t all = checkpoints ? a::kCheckpointCount : a::kScriptSphereCount;
            for (uint32_t s = 0; s < all; ++s)
                used += checkpoints ? checkpointThere(s) : sa_guest::rd8(a::kScriptSpheres + s * a::kScriptSphereSize) != 0;
            return used < all;
        }
        void make(const Mark &m)
        {
            std::vector<Arg> args;
            if (m.checkpoint)
                args = {i(m.type), f(m.pos[0]), f(m.pos[1]), f(m.pos[2]), f(m.next[0]), f(m.next[1]), f(m.next[2]), f(m.radius), Arg::out()};
            else
                args = {f(m.pos[0]), f(m.pos[1]), f(m.pos[2]), f(m.radius), Arg::out()};
            g_shown[m.which] = {m, 0, true, false};
            if (!script::call(m.checkpoint ? kMakeCheckpoint : kAddSphere, std::move(args), [which = m.which, round = g_round](const script::Result &r) {
                    const auto it = g_shown.find(which);
                    if (round != g_round || it == g_shown.end())
                        return;
                    it->second.busy = false, it->second.made = r.ok, it->second.handle = r.ok ? r.out[0].asInt() : 0;
                }))
                g_shown.erase(m.which);
        }
    }
    void frame(bool follow)
    {
        if (!follow && g_shown.empty())
            return;
        const uint32_t me = rd32(a::kPlayersPed);
        float at[3] = {};
        if (me)
            entityPosition(vehicleOf(me) ? vehicleOf(me) : me, at);
        bool waits = false; // one at a time: whether there is room is seen once the last one stands
        for (auto it = g_shown.begin(); it != g_shown.end();)
        {
            const Here &h = it->second;
            const bool keep = follow && metresApart(h.m.pos, at) < kGoneBeyond && std::find(g_theirs.begin(), g_theirs.end(), h.m) != g_theirs.end();
            waits |= h.busy;
            if (h.busy || (keep && h.made))
                ++it;
            else if (h.made && !tryRun(h.m.checkpoint ? kDeleteCheckpoint : kRemoveSphere, {i(h.handle)}))
                return;
            else
                it = g_shown.erase(it);
        }
        if (!follow || !me || waits)
            return;
        for (const Mark &m : g_theirs)
            if (metresApart(m.pos, at) < kShownWithin && !g_shown.count(m.which) && room(m.checkpoint))
                return make(m);
    }
    void worldGone() { ++g_round, g_shown.clear(), forgetMine(); }
    std::string report()
    {
        return sa_str::fmt<96>(" marksMine=%zu marksHeard=%zu marksShown=%d", g_mine.size(), g_theirs.size(),
                               static_cast<int>(std::count_if(g_shown.begin(), g_shown.end(), [](const auto &s) { return s.second.made; })));
    }
}

// [sa fork] See sa_storyscene.h.
#include "game/sa_storyscene.h"
#include "game/sa_camview.h"
#include "game/sa_coopstory_core.h"
#include "game/sa_net_world.h"
#include "util/clock.h"
#include "util/strfmt.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

namespace gtasa::coopstory::scene
{
    using namespace net::world;
    namespace
    {
        constexpr uint16_t kFixedCamera = 0x015F, kLookAtPoint = 0x0160, kLookAtCar = 0x0158, kLookAtChar = 0x0159, kRestore = 0x015A, kRestoreCut = 0x02EB;
        constexpr uint16_t kCameraMoves = 0x0936, kFade = 0x016A, kBars = 0x02A3, kControl = 0x01B4;
        constexpr uint16_t kSelectArea = 0x04BB, kCharArea = 0x0860, kNeedGround = 0x04E4, kLoadScene = 0x03CB, kPutChar = 0x00A1, kFreeze = 0x04D7, kGroundAt = 0x02CE;
        constexpr double kEveryMs = 66.0, kAgainMs = 1000.0, kSilentMs = 2500.0, kDarkMs = 8000.0;
        constexpr float kSeenWithin = 220.0f; // of this player: further away nothing is loaded here

        // ---- the host's ----
        bool g_scene = false, g_bars = false, g_dark = false;
        uint8_t g_fades = 0;
        uint16_t g_fadeMs = 0;
        double g_nextTell = 0;
        uint8_t g_lastFlags = 0, g_lastFades = 0, g_lastArea = 0;
        // ---- a joiner's ----
        Msg g_is{};
        bool g_have = false, g_first = true;
        double g_heardAt = -1e9;
        uint8_t g_fadesHere = 0;
        bool g_darkHere = false, g_barsHere = false, g_held = false;
        double g_darkAt = 0;
        std::mutex g_viewMu; // the camera's
        struct View
        {
            float pos[3], front[3], up[3], fov;
        };
        View g_from{}, g_to{};
        double g_toAt = 0;
        std::atomic<bool> g_showing{false};
        uint32_t g_scenes = 0;
        // the way into a room
        enum class Way { Out, Loading, In } g_way = Way::Out;
        uint8_t g_room = 0;
        float g_back[3] = {}, g_goal[3] = {};
        double g_hostOut = 0, g_wayAt = 0, g_outAt = -1e9, g_silentFrom = 0, g_roomSince = 0, g_nextLook = 0, g_notBefore = 0;
        std::atomic<int> g_ground{0};
        std::atomic<double> g_arrives{-1e9}; // until when
        int g_rooms = 0, g_refused = 0;

        int32_t me() { return scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, rd32(a::kPlayersPed)); }
        float across(const float x[3], const float y[3]) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; }
        void hold(bool on)
        {
            if (on != g_held)
                g_held = on, run(kControl, {i(0), i(on ? 0 : 1)});
        }
        // A scene may begin while a cutscene is still being cleared away, which gives the controls back and takes the bars off.
        void holdAgain(double now)
        {
            static double next = 0;
            if (now < next && next - now < 1000.0)
                return;
            next = now + 200.0;
            if (g_held && !sa_guest::rd16(a::kPad0DisableControls))
                run(kControl, {i(0), i(0)});
            if (g_barsHere && !sa_guest::rd8(a::kTheCamera + 0x3Du))
                run(kBars, {i(1)});
        }
        void stop()
        {
            g_showing = false;
            hold(false);
            if (g_barsHere)
                g_barsHere = false, run(kBars, {i(0)});
        }
        void lightAgain()
        {
            if (g_darkHere)
                g_darkHere = false, run(kFade, {i(500), i(1)});
        }
        void place(const float to[3], uint8_t area, bool frozen)
        {
            const int32_t h = me();
            run(kSelectArea, {i(area)}), run(kCharArea, {i(h), i(area)});
            run(kNeedGround, {f(to[0]), f(to[1])}), run(kLoadScene, {f(to[0]), f(to[1]), f(to[2])});
            run(kPutChar, {i(h), f(to[0]), f(to[1]), f(to[2] - 1.0f)}), run(kFreeze, {i(h), i(frozen)});
        }
        void backOut(double now, const char *why)
        {
            std::fprintf(stderr, "[coopstory] out of room %u again: %s\n", g_room, why);
            g_way = Way::Out, g_arrives = -1e9, g_outAt = now, g_notBefore = now + 60000.0, ++g_refused;
            place(g_back, 0, false);
        }
        // In the room, whose door may be shut for this player: out again with the host, also when the mission is over by then.
        bool inside(const float mine[3], const float at[3], uint8_t area, uint8_t here, double now)
        {
            if (area != 0 || here != g_room)
                g_hostOut = 0;
            else if (g_hostOut == 0)
                g_hostOut = now;
            // the host is told outside before its new place is: not yet to where it stood in here
            if (g_hostOut != 0 && now - g_hostOut < 5000.0 && metresApart(at, g_goal) < 100.0f)
                return false;
            if (area == 0 && here == g_room)
                return g_way = Way::Out, g_roomSince = g_hostOut = 0, true;
            if (here != g_room)
                g_way = Way::Out; // out by its own feet
            else if (mine[2] < g_goal[2] - 25.0f && area == g_room)
                backOut(now, "it fell");
            return false;
        }
        // Nobody to follow now. In a room without the host for good: back to where this player stood.
        bool alone(Host host, const float at[3], uint8_t area, double now)
        {
            constexpr double kSilentMost = 15000.0;
            if (host != Host::Silent)
                g_silentFrom = 0;
            else if (g_silentFrom == 0)
                g_silentFrom = now;
            if (g_way == Way::Loading)
                return backOut(now, "nobody to follow"), false;
            const uint32_t ped = rd32(a::kPlayersPed);
            if (g_way != Way::In || host == Host::Cutscene || !sa_guest::inRam(ped, n::kPedPoolStride) || !sa_guest::inRam(rd32(ped + n::kEntMatrix), 0x40u))
                return false;
            const uint8_t here = static_cast<uint8_t>(rd32(a::kCurrArea));
            if (host == Host::Idle)
            {
                float mine[3];
                entityPosition(ped, mine);
                return inside(mine, at, area, here, now);
            }
            if (here != g_room)
                g_way = Way::Out;
            else if (host == Host::Gone || now - g_silentFrom > kSilentMost)
                backOut(now, "the host is gone"), g_notBefore = now + 3000.0; // to them again as soon as they are back
            return false;
        }
        // The mission's script took the host into a room whose door may be shut for the others. Held in the air there until the floor is
        // loaded; no floor after a while: back to where this player stood. An entrance the host walked through is not followed (sa_coopstory).
        bool follow(const float at[3], uint8_t area, double now)
        {
            const uint8_t here = static_cast<uint8_t>(rd32(a::kCurrArea));
            const uint32_t ped = rd32(a::kPlayersPed);
            if (!sa_guest::inRam(ped, n::kPedPoolStride) || !sa_guest::inRam(rd32(ped + n::kEntMatrix), 0x40u))
                return false;
            float mine[3];
            entityPosition(ped, mine);
            if (g_way == Way::Loading)
            {
                if (area != g_room)
                    return backOut(now, "the host left it"), g_notBefore = now + 3000.0, false;
                if (g_ground >= 3)
                {
                    g_way = Way::In, ++g_rooms, g_arrives = now + 1000.0;
                    run(kFreeze, {i(me()), i(0)});
                    std::fprintf(stderr, "[coopstory] beside the host in room %u\n", g_room);
                }
                else if (now - g_wayAt > 8000.0)
                    backOut(now, "no floor there");
                else if (now >= g_nextLook)
                {
                    g_nextLook = now + 150.0;
                    const float z = g_goal[2];
                    script::call(kGroundAt, {f(g_goal[0]), f(g_goal[1]), f(z + 0.5f), Arg::out()}, [z](const script::Result &r) {
                        const float floor = r.ok && !r.out.empty() ? r.out[0].asFloat() : -1e9f;
                        g_ground = std::fabs(z - 1.0f - floor) < 0.8f ? g_ground + 1 : 0;
                    });
                }
                return false;
            }
            if (g_way == Way::In)
                return inside(mine, at, area, here, now);
            if (area == 0 || area == here || g_is.area != area || now < g_notBefore || vehicleOf(ped) || here != 0 || !(rdf(ped + n::kPedHealth) > 0.0f))
                return g_roomSince = 0, false;
            if (g_roomSince == 0)
                g_roomSince = now;
            if (now - g_roomSince < 1500.0)
                return false;
            g_roomSince = 0, g_way = Way::Loading, g_room = area, g_wayAt = now, g_ground = 0, g_nextLook = now + 500.0;
            std::copy(mine, mine + 3, g_back), std::copy(at, at + 3, g_goal);
            std::fprintf(stderr, "[coopstory] the mission took the host into room %u: following\n", area);
            g_arrives = now + 9000.0;
            place(g_goal, area, true);
            return false;
        }
    }

    bool watches(uint16_t op)
    {
        return op == kFixedCamera || op == kLookAtPoint || op == kLookAtCar || op == kLookAtChar || op == kRestore || op == kRestoreCut || op == kCameraMoves || op == kFade || op == kBars;
    }
    void observe(uint16_t op, const uint8_t *p, bool mission)
    {
        if (!mission)
            return;
        int32_t x = 0, y = 0;
        size_t len = 0, l2 = 0;
        if (op == kRestore || op == kRestoreCut)
            g_scene = false;
        else if (op == kBars)
        {
            if (intOperand(p, 20, x, len))
                g_bars = x != 0;
        }
        else if (op == kFade)
        {
            if (intOperand(p, 20, x, len) && intOperand(p + len, 20 - len, y, l2))
                g_dark = y == 0, g_fadeMs = static_cast<uint16_t>(std::clamp(x, 0, 5000)), ++g_fades;
        }
        else
            g_scene = true;
    }
    void forgetMine() { g_scene = g_bars = g_dark = false; }
    void tell(double now, bool on, bool inCutscene, uint8_t area, std::vector<std::vector<uint8_t>> &out)
    {
        if (!on)
            return;
        // a mission may also set the camera while its player goes on playing: only a scene holds the controls or has the black bars
        const bool shows = g_scene && !inCutscene && (g_bars || sa_guest::rd16(a::kPad0DisableControls));
        const uint8_t flags = static_cast<uint8_t>((shows ? Scene : 0) | (g_bars && !inCutscene ? Bars : 0) | (g_dark ? Dark : 0));
        const bool news = flags != g_lastFlags || g_fades != g_lastFades || area != g_lastArea;
        if (!news && now < g_nextTell && g_nextTell - now < 5000.0)
            return;
        g_nextTell = now + (shows ? kEveryMs : kAgainMs);
        g_lastFlags = flags, g_lastFades = g_fades, g_lastArea = area;
        Msg m{kSubScene, flags, area, g_fades, g_fadeMs, 0, {}, {}, {}, 70.0f};
        if (const camview::View v = camview::readView(); v.ok)
        {
            std::copy(v.pos, v.pos + 3, m.pos), std::copy(v.fwd, v.fwd + 3, m.front), std::copy(v.up, v.up + 3, m.up);
            m.fov = rdf(a::kTheCamera + 0x174u + 0x238u * static_cast<uint32_t>(std::min(2, static_cast<int>(sa_guest::rd8(a::kTheCamera + 0x59u)))) + 0xB4u);
        }
        std::vector<uint8_t> b(sizeof m);
        std::memcpy(b.data(), &m, sizeof m);
        out.push_back(std::move(b));
    }

    void heard(const uint8_t *body, size_t size)
    {
        Msg m;
        if (size < sizeof m)
            return;
        std::memcpy(&m, body, sizeof m);
        float v[10];
        std::memcpy(v, body + offsetof(Msg, pos), sizeof v);
        for (const float x : v)
            if (!std::isfinite(x) || std::fabs(x) > 20000.0f)
                return;
        const float len = across(m.front, m.front), upLen = across(m.up, m.up);
        if (len < 0.8f || len > 1.2f || upLen < 0.8f || upLen > 1.2f)
            return;
        m.fov = std::clamp(m.fov, 10.0f, 120.0f);
        g_is = m, g_have = true, g_heardAt = sa_clock::nowMsF();
        std::lock_guard<std::mutex> lock(g_viewMu);
        View next{};
        std::copy(m.pos, m.pos + 3, next.pos), std::copy(m.front, m.front + 3, next.front), std::copy(m.up, m.up + 3, next.up), next.fov = m.fov;
        g_from = !g_showing || metresApart(next.pos, g_to.pos) > 4.0f || across(next.front, g_to.front) < 0.8f ? next : g_to;
        g_to = next, g_toAt = g_heardAt;
    }
    bool arriving() { return g_arrives.load() > sa_clock::nowMsF(); }
    bool leaving() { return g_way == Way::Loading || sa_clock::nowMsF() - g_outAt < 2000.0; }
    bool frame(Host host, const float at[3], uint8_t area, bool watches)
    {
        const double now = sa_clock::nowMsF();
        const bool follows = host == Host::Mission;
        if (host == Host::Cutscene && watches)
            g_held = false; // held by the cutscene from now on, which gives the controls back
        if (!follows || !g_have || now - g_heardAt > kSilentMs)
        {
            stop(), lightAgain();
            if (!follows)
                g_first = true;
            return alone(follows ? Host::Silent : host, at, area, now);
        }
        g_silentFrom = 0;
        if (g_first)
            g_first = false, g_fadesHere = g_is.fades;
        if (!watches)
            g_fadesHere = g_is.fades, lightAgain();
        if (g_is.fades != g_fadesHere)
        {
            g_fadesHere = g_is.fades;
            if (const bool dark = g_is.flags & Dark; dark != g_darkHere)
                g_darkHere = dark, g_darkAt = now, run(kFade, {i(g_is.fadeMs), i(!dark)});
        }
        if (g_darkHere && now - g_darkAt > kDarkMs)
            lightAgain(); // it may last there: a player is not left in the dark
        float mine[3];
        entityPosition(rd32(a::kPlayersPed), mine);
        const bool shows = watches && g_is.flags & Scene && static_cast<uint8_t>(rd32(a::kCurrArea)) == area && metresApart(mine, g_is.pos) < kSeenWithin;
        if (shows != g_showing)
        {
            g_showing = shows, g_scenes += shows;
            std::fprintf(stderr, "[coopstory] the mission's camera scene %s here\n", shows ? "shows" : "ends");
        }
        hold(shows);
        if (const bool bars = shows && g_is.flags & Bars; bars != g_barsHere)
            g_barsHere = bars, run(kBars, {i(bars)});
        holdAgain(now);
        return follow(at, area, now);
    }
    bool camera(float src[3], float front[3], float up[3], float &fov)
    {
        if (!g_showing)
            return false;
        std::lock_guard<std::mutex> lock(g_viewMu);
        const float t = std::clamp(static_cast<float>((sa_clock::nowMsF() - g_toAt) / (kEveryMs * 1.3)), 0.0f, 1.0f);
        const auto between = [t](const float x[3], const float y[3], float o[3], bool unit) {
            for (int k = 0; k < 3; ++k)
                o[k] = x[k] + (y[k] - x[k]) * t;
            if (const float l = std::sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]); unit && l > 0.01f)
                o[0] /= l, o[1] /= l, o[2] /= l;
        };
        between(g_from.pos, g_to.pos, src, false), between(g_from.front, g_to.front, front, true), between(g_from.up, g_to.up, up, true);
        fov = g_from.fov + (g_to.fov - g_from.fov) * t;
        return true;
    }
    void worldGone()
    {
        g_showing = false, g_held = g_darkHere = g_barsHere = false, g_have = false, g_first = true, g_way = Way::Out, g_outAt = -1e9, g_arrives = -1e9, g_silentFrom = g_hostOut = 0;
    }
    std::string report()
    {
        return sa_str::fmt<160>(" scene=%d,%d,%d scenes=%u shows=%d dark=%d room=%d,%u rooms=%d refused=%d", g_scene, g_bars, g_dark, g_scenes, g_showing.load(), g_darkHere, static_cast<int>(g_way), g_room, g_rooms, g_refused);
    }
}

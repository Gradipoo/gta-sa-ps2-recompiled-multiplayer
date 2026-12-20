// [sa] CLEO+ commands about people, cars, objects, models and the script's own memory (sa_cleo_plus.h runExt). What a command means is taken
// from the public command lists named in docs/CLEO.md; what it reads are the console game's own fields (sa_addr.h cleoext).
// Commands whose effect this build leaves out are marked "left out" in sa_cleo_plus_opcodes.inc and answer something harmless.
#include "game/sa_cleo_plus.h"

#include "game/sa_addr.h"
#include "game/sa_keygen.h"
#include "game/sa_wideids.h"
#include "util/str.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <unordered_map>

namespace gtasa::cleo::plus
{
    namespace
    {
        namespace ax = ::gtasa::addr::byfile::cleoext;
        using memshim::Guest;


        constexpr uint32_t kAnyCarValue = 20000; // what a car costs: the handling's number is not read, a middle one

        // ---- the numbers a script keeps for a person or a car (0E14-0E19) ----
        using Vars = std::map<std::string, std::vector<uint32_t>>;
        std::map<std::pair<char, uint32_t>, Vars> g_vars;

        // ---- what a person is doing: the tasks, found by their number. A task's two functions are read, not run: "return this
        // number" and "return the task at this offset" are one instruction each in every task class of the game
        int32_t constantOf(const Guest &g, uint32_t fn, uint16_t op) // addiu v0, zero, N (0x2402) / lw v0, N(a0) (0x8C82)
        {
            for (uint32_t i = 0; i < 3; ++i)
            {
                const uint32_t w = g.get<uint32_t>(fn + 4 * i);
                if (w >> 16 == op)
                    return static_cast<int16_t>(w & 0xFFFF);
            }
            return -1;
        }
        int32_t taskType(const Guest &g, uint32_t task) { return constantOf(g, g.get<uint32_t>(g.get<uint32_t>(task) + ax::kTaskGetType), 0x2402); }
        uint32_t subTask(const Guest &g, uint32_t task)
        {
            const int32_t at = constantOf(g, g.get<uint32_t>(g.get<uint32_t>(task) + ax::kTaskGetSub), 0x8C82);
            return at > 0 ? g.get<uint32_t>(task + static_cast<uint32_t>(at)) : 0;
        }
        uint32_t taskSlot(const Guest &g, uint32_t ped, uint32_t slot)
        {
            const uint32_t brain = g.get<uint32_t>(ped + ax::kPedIntelligence);
            return brain ? g.get<uint32_t>(brain + ax::kTaskSlots + 4 * slot) : 0;
        }
        template <class F> uint32_t findTask(const Guest &g, uint32_t ped, uint32_t from, uint32_t to, F &&wanted)
        {
            for (uint32_t s = from; s < to; ++s)
            {
                uint32_t t = taskSlot(g, ped, s);
                for (int depth = 0; t && depth < 16; ++depth, t = subTask(g, t))
                    if (wanted(taskType(g, t)))
                        return t;
            }
            return 0;
        }
        constexpr uint32_t kAllTasks = ax::kTaskPrimary + ax::kTaskSecondary;
        bool scriptAnim(int32_t t) { return t >= 400 && t <= 420; }                       // TASK_SIMPLE_ANIM ... the named, the sliding ones
        bool enteringCar(int32_t t) { return (t >= 700 && t <= 704) || (t >= 800 && t <= 806); } // the two ENTER_CAR families
        bool fightTask(int32_t t) { return (t >= 1000 && t <= 1003) || (t >= 1016 && t <= 1022); } // kill on foot, fight, use a gun

        // ---- models ----

        // the kind of a vehicle by its model number (the 212 vehicles of the game; a car for everything else)
        uint32_t vehicleKind(uint32_t model)
        {
            static const std::unordered_map<uint32_t, uint32_t> kinds = [] {
                std::unordered_map<uint32_t, uint32_t> m;
                const auto put = [&m](uint32_t kind, std::initializer_list<uint32_t> ids) { for (uint32_t i : ids) m[i] = kind; };
                put(1, {406, 444, 556, 557, 573});                                                   // big wheels
                put(2, {471});                                                                       // four-wheeled bike
                put(3, {417, 425, 447, 469, 487, 488, 497, 548, 563});                               // helicopters
                put(4, {460, 476, 511, 512, 513, 519, 520, 553, 577, 592, 593});                     // planes
                put(5, {430, 446, 452, 453, 454, 472, 473, 484, 493, 595});                          // boats
                put(6, {449, 537, 538, 569, 570, 590});                                              // trains, the tram
                put(9, {448, 461, 462, 463, 468, 521, 522, 523, 581, 586});                          // motorbikes
                put(10, {481, 509, 510});                                                            // bicycles
                put(11, {435, 450, 584, 591, 606, 607, 608, 610, 611});                              // trailers
                return m;
            }();
            const auto it = kinds.find(model);
            return it == kinds.end() ? 0u : it->second;
        }

        // Robert Penner's easing curves, in the order of the command's list: 0 quadratic ... 9 bounce
        float easeIn(float k, uint32_t mode);
        float bounceOut(float k)
        {
            if (k < 1 / 2.75f)
                return 7.5625f * k * k;
            if (k < 2 / 2.75f)
                return k -= 1.5f / 2.75f, 7.5625f * k * k + 0.75f;
            if (k < 2.5f / 2.75f)
                return k -= 2.25f / 2.75f, 7.5625f * k * k + 0.9375f;
            return k -= 2.625f / 2.75f, 7.5625f * k * k + 0.984375f;
        }
        float easeIn(float k, uint32_t mode)
        {
            constexpr float kPi = 3.14159265f;
            switch (mode)
            {
            case 0: return k * k;
            case 1: return k * k * k;
            case 2: return k * k * k * k;
            case 3: return k * k * k * k * k;
            case 4: return 1 - std::cos(k * kPi / 2);
            case 5: return k <= 0 ? 0 : std::pow(1024.0f, k - 1);
            case 6: return 1 - std::sqrt(std::max(0.0f, 1 - k * k));
            case 7: return k <= 0 ? 0 : k >= 1 ? 1 : -std::pow(2.0f, 10 * (k - 1)) * std::sin((k - 1.1f) * 5 * kPi);
            case 8: return k * k * (2.70158f * k - 1.70158f);
            case 9: return 1 - bounceOut(1 - k);
            default: return k;
            }
        }
        float easing(float k, uint32_t mode, uint32_t way)
        {
            k = std::clamp(k, 0.0f, 1.0f);
            return way == 0 ? easeIn(k, mode) : way == 1 ? 1 - easeIn(1 - k, mode) : k < 0.5f ? easeIn(2 * k, mode) / 2 : 1 - easeIn(2 - 2 * k, mode) / 2;
        }

        uint32_t g_drawn = 0; // numbers for the things that are not drawn
    } // namespace

    void forgetAll() { g_vars.clear(); }

    void gangStrengths(const memshim::Guest &g, const float at[3], uint8_t *out)
    {
        namespace zn = ::gtasa::addr::worldrender::quicksave;
        uint32_t best = zn::kZones; // the whole map
        int size = 0x7FFFFFFF;
        for (uint32_t i = 1; i < g.get<uint16_t>(zn::kZoneCount); ++i)
        {
            const uint32_t z = zn::kZones + i * zn::kZoneSize;
            int16_t box[6];
            for (uint32_t k = 0; k < 6; ++k)
                box[k] = g.get<int16_t>(z + zn::kZoneBox + 2 * k);
            const int s = box[3] - box[0] + box[4] - box[1];
            if (s < size && at[0] >= box[0] && at[0] <= box[3] && at[1] >= box[1] && at[1] <= box[4] && at[2] >= box[2] && at[2] <= box[5])
                best = z, size = s;
        }
        const uint32_t info = ax::kZoneInfo + ax::kZoneInfoBytes * g.get<uint16_t>(best + ax::kZoneInfoIndex);
        for (uint32_t i = 0; i < ax::kZoneInfoBytes; ++i)
            out[i] = g.get<uint8_t>(info + i);
    }

    uint32_t modelByName(const Guest &g, const std::string &name)
    {
        const uint32_t key = keygen::uppercaseKey(name);
        for (uint32_t id = 0; id < wideids::kModelSlots; ++id)
            if (const uint32_t info = modelRecord(g, id); info && g.get<uint32_t>(info + 4) == key)
                return id;
        return ~0u;
    }

    Res runExt(Env &e, State &st, uint16_t id)
    {
        const Guest g = e.guest();
        uint32_t h = 0, x = 0, y = 0, z = 0, w = 0;
        const auto fail = [&](const char *m) { e.err = m; return Res::Fail; };
        const auto put = [&](size_t i, uint32_t v) { return e.store(i, v) ? Res::Ok : Res::Fail; };
        const auto putF = [&](size_t i, float v) { return put(i, fBits(v)); };
        const auto yes = [&](bool r) { e.cond(r); return Res::Ok; };
        // the person / car / object of operand 0: its place in the game's memory, 0 when it is gone
        const auto entity = [&](char kind) { return e.num(0, h) ? memshim::pointerOf(g, kind, h) : 0u; };
        const auto forward = [&](uint16_t cmd, std::vector<uint32_t> args, Env::Forward::Then then = Env::Forward::Nothing) {
            e.forward = {};
            e.forward.id = cmd, e.forward.args = std::move(args), e.forward.then = then;
            return Res::Call;
        };
        switch (id)
        {
        // ---- the script's own memory ----
        case 0x0D37: case 0x0D38:
            if (!e.num(0, x) || !e.num(1, y) || (id == 0x0D37 && !e.num(2, z)) || !e.memory(x, y * 4, 4, z, id == 0x0D37))
                return Res::Fail;
            return id == 0x0D37 ? Res::Ok : put(2, z);
        case 0x0D4E: case 0x0E28:
            if (!e.num(0, x) || !e.num(1, y) || !e.num(2, z) || (id == 0x0E28 && !e.num(3, w)) || !e.memory(x, y, z, w, id == 0x0E28))
                return Res::Fail;
            return id == 0x0E28 ? Res::Ok : put(3, w);
        case 0x0EE2: case 0x0EE3:
        {
            uint32_t count = 0;
            if (!e.num(0, x) || !e.num(1, y) || !e.num(2, count) || !e.num(3, z))
                return Res::Fail;
            if (count > 40 || e.count() < 4 + count)
                return fail("more values than variables");
            for (uint32_t i = 0; i < count; ++i)
                if (id == 0x0EE3 ? !(e.num(4 + i, w) && e.memory(x, y + i * z, z, w, true)) : !(e.memory(x, y + i * z, z, w, false) && e.store(4 + i, w)))
                    return Res::Fail;
            return Res::Ok;
        }

        // ---- numbers kept for a person or a car ----
        case 0x0E14: case 0x0E15: case 0x0E16: case 0x0E17: case 0x0E18: case 0x0E19:
        {
            const char kind = id <= 0x0E16 ? 'c' : 'v';
            const int what = (id - 0x0E14) % 3; // 0 make, 1 set, 2 get
            std::string name;
            if (!e.num(0, h) || !e.text(1, name) || !e.num(2, x) || (what == 1 && !e.num(3, y)))
                return Res::Fail;
            name = sa_util::lower(name);
            if (name == "auto")
                name += "#" + std::to_string(e.serial());
            if (what == 0)
            {
                if (!memshim::pointerOf(g, kind, h) || x > 256)
                    return yes(false);
                if (g_vars.size() >= 512) // people who are gone
                    for (auto it = g_vars.begin(); it != g_vars.end();)
                        it = memshim::pointerOf(g, it->first.first, it->first.second) ? std::next(it) : g_vars.erase(it);
                g_vars[{kind, h}][name].resize(x + 1);
                return yes(true);
            }
            const auto who = g_vars.find({kind, h});
            std::vector<uint32_t> *v = nullptr;
            if (who != g_vars.end())
                if (const auto it = who->second.find(name); it != who->second.end() && x < it->second.size())
                    v = &it->second;
            if (v && what == 1)
                (*v)[x] = y;
            if (what == 2 && !e.store(3, v ? (*v)[x] : 0))
                return Res::Fail;
            return yes(v != nullptr);
        }

        // ---- who owns it ----
        case 0x0E0A:
            return yes(g.get<uint8_t>(entity('c') + ax::kPedCreatedBy) == 2);
        case 0x0E08:
            return yes(g.get<uint8_t>(entity('v') + ax::kVehCreatedBy) == 2);
        case 0x0E09: case 0x0E0B:
        {
            const char kind = id == 0x0E0B ? 'c' : 'v';
            const uint32_t p = entity(kind);
            if (!p)
                return Res::Ok;
            forward(0, {p, 2}, Env::Forward::Needed);
            e.forward.fn = kind == 'c' ? ax::kFnPedCreatedBy : ax::kFnVehCreatedBy;
            e.forward.kind = kind, e.forward.handle = h;
            return Res::Call;
        }

        // ---- one by one through a pool ----
        case 0x0EA7: case 0x0EA8: case 0x0EA9:
        {
            uint32_t at = 0, ptr = 0;
            if (!e.num(0, at))
                return Res::Fail;
            const bool have = memshim::nextEntity(g, id == 0x0EA7 ? 'c' : id == 0x0EA8 ? 'v' : 'j', at, h, ptr);
            if (!e.store(1, have ? at : 0) || !e.store(2, have ? h : ~0u))
                return Res::Fail;
            return yes(have);
        }
        case 0x0E13:
        {
            uint32_t other = 0;
            if (!e.num(0, x))
                return Res::Fail;
            for (const char kind : {'c', 'v', 'j'})
                if (memshim::handleOf(g, kind, x, other))
                    return put(1, g.get<uint8_t>(x + ax::kEntityType) & 7u);
            return put(1, 0);
        }

        // ---- people ----
        case 0x0D39:
            return putF(1, g.get<float>(entity('c') + ax::kPedMaxHealth));
        case 0x0EA4:
        {
            const uint32_t p = entity('c');
            return yes(p && g.get<uint32_t>(p + ax::kPedFire));
        }
        case 0x0EAB: case 0x0ECB:
        {
            const uint32_t p = entity('c'), v = p ? g.get<uint32_t>(p + (id == 0x0EAB ? ax::kPedState : ax::kPedMove)) : 0;
            return put(1, v < 256 ? v : 0);
        }
        case 0x0EAC:
            for (size_t i = 1; i < 6; ++i)
                if (!e.store(i, 0))
                    return Res::Fail;
            return Res::Ok;
        case 0x0EB1: case 0x0EFA:
        {
            const uint32_t p = entity('c'), stats = p ? g.get<uint32_t>(p + ::gtasa::addr::net::kPedStats) : 0, all = g.get<uint32_t>(ax::kStatsPtr);
            const uint32_t n = stats >= all ? (stats - all) / ax::kStatsBytes : ~0u;
            return put(1, n >= ax::kStatsCount ? (id == 0x0EB1 ? ~0u : 0) : id == 0x0EB1 ? n : g.get<uint8_t>(stats + ax::kStatsFear));
        }
        case 0x0EB5: // the damage of this frame: scripts look once a frame
        {
            const uint32_t p = entity('c'), at = p ? g.get<uint32_t>(p + ax::kPedDamageTime) : 0, now = g.get<uint32_t>(::gtasa::addr::kTimerMs);
            const bool hit = at && now - at < 60;
            if (!e.store(1, hit ? g.get<uint32_t>(p + ax::kPedDamageBy) : 0) || !e.store(2, hit ? g.get<uint8_t>(p + ax::kPedDamageWeapon) : 0) ||
                !e.store(3, 3) || !e.store(4, fBits(hit ? 1.0f : 0.0f)))
                return Res::Fail;
            return yes(hit);
        }
        case 0x0E44:
            return e.store(1, ~0u) ? yes(false) : Res::Fail;
        case 0x0E42: case 0x0E43:
        {
            const uint32_t p = entity('c');
            if (!e.num(1, x))
                return Res::Fail;
            const uint32_t t = p ? findTask(g, p, 0, kAllTasks, [x](int32_t k) { return k == static_cast<int32_t>(x); }) : 0;
            if (id == 0x0E43 && !e.store(2, t))
                return Res::Fail;
            return yes(t != 0);
        }
        case 0x0E47: case 0x0E49: case 0x0E4B:
        {
            const uint32_t p = entity('c');
            return yes(p && findTask(g, p, 0, kAllTasks, id == 0x0E47 ? fightTask : id == 0x0E49 ? enteringCar : scriptAnim));
        }
        case 0x0E4C: // an answer to something that happened (slots 0-2), or what a script told the person to do (slot 3)
        {
            const uint32_t p = entity('c');
            if (!e.num(1, x))
                return Res::Fail;
            if (!p)
                return yes(false);
            const uint32_t own = taskSlot(g, p, 3);
            return yes(taskSlot(g, p, 0) || taskSlot(g, p, 1) || taskSlot(g, p, 2) || (own && (x || !findTask(g, p, 3, 4, scriptAnim))));
        }
        case 0x0E46:
        {
            const uint32_t p = entity('c'), slot = p ? g.get<uint8_t>(p + ::gtasa::addr::byfile::cleoext::kPedWeaponSlot) : 0;
            const uint32_t type = p && slot < 13 ? g.get<uint32_t>(p + ::gtasa::addr::byfile::cleoext::kPedWeapons + 0x1Cu * slot) : 0;
            return yes(type >= 22 && type <= 38);
        }
        case 0x0E32: case 0x0EB4:
            if (!e.num(0, h) || !e.num(1, x) || !e.num(2, y) || !e.num(3, z))
                return Res::Fail;
            if (!memshim::pointerOf(g, id == 0x0E32 ? 'c' : 'v', h))
                return Res::Ok;
            return forward(id == 0x0E32 ? 0x0972 : 0x00AB, {h, x, y, z}); // SET_CHAR_COORDINATES_NO_OFFSET / SET_CAR_COORDINATES
        case 0x0E24: case 0x0E97: case 0x0ED0: case 0x0ED5:
            return Res::Ok;
        case 0x0EC8: case 0x0EC9: // the same number for the same person as long as they live
            return e.num(0, h) ? put(1, (h * 40503u >> 4) & 0x7FFFu) : Res::Fail;

        // ---- cars and objects ----
        case 0x0ABE:
        {
            const uint32_t v = entity('v');
            return yes(v && (g.get<uint8_t>(v + ax::kVehEngineByte) & ax::kVehEngineBit));
        }
        case 0x0E12:
        {
            const uint32_t v = entity('v');
            return put(1, v ? vehicleKind(g.get<uint16_t>(v + 0x22)) : ~0u);
        }
        case 0x0E93:
            return yes(false);
        case 0x0EFC:
            return entity('v') ? put(1, kAnyCarValue) : put(1, 0);
        case 0x0E01: // CREATE_OBJECT (the position is the ground under it) or CREATE_OBJECT_NO_OFFSET
        {
            uint32_t offset = 0;
            if (!e.num(0, w) || !e.num(1, x) || !e.num(2, y) || !e.num(3, z) || !e.num(4, offset))
                return Res::Fail;
            if (!modelRecord(g, w)) // a PC model the disc does not have: no object, as when there is no room for one
                return e.store(6, ~0u) ? Res::Ok : Res::Fail;
            forward(offset ? 0x0107 : 0x029B, {w, x, y, z}, Env::Forward::Keep);
            e.forward.kind = 'j', e.forward.out = 6;
            return Res::Call;
        }
        case 0x0D3A: // IS_LINE_OF_SIGHT_CLEAR answers "nothing in the way"; where the line was cut is not known here: the end of it
        {
            std::vector<uint32_t> args(11);
            for (size_t i = 0; i < 10; ++i) // the points, then buildings / vehicles / people / objects
                if (!e.num(i, args[i]))
                    return Res::Fail;
            for (size_t i = 0; i < 3; ++i)
                if (!e.store(16 + i, args[3 + i]))
                    return Res::Fail;
            return forward(0x06BD, std::move(args), Env::Forward::Blocked);
        }

        // ---- models and weapons ----
        case 0x0EBA:
        {
            const uint32_t info = e.num(0, x) ? modelRecord(g, x) : 0;
            if (!e.store(1, info ? g.get<uint32_t>(info + ax::kModelPedType) : 4) || !e.store(2, info ? g.get<uint32_t>(info + ax::kModelStat) : 16))
                return Res::Fail;
            return yes(info != 0);
        }
        case 0x0E26:
            if (!e.num(0, x) || !e.num(1, y))
                return Res::Fail;
            return yes(x < 47 && g.get<uint32_t>(ax::kWeaponInfo + ax::kWeaponInfoBytes * x) == y);
        case 0x0E9C:
        {
            std::string name;
            if (!e.text(0, name))
                return Res::Fail;
            x = modelByName(g, name);
            return e.store(1, x) ? yes(x != ~0u) : Res::Fail;
        }
        case 0x0F17: // the key of the name is all the console game keeps: 0, and a script that wants the text gets an empty one
            return put(1, 0);

        // ---- not drawn ----
        case 0x0F00:
            return e.store(2, ++g_drawn) ? yes(true) : Res::Fail;
        case 0x0E2E: case 0x0F02: case 0x0F04:
            return put(e.count() - 1, ++g_drawn);
        case 0x0E2F: case 0x0E30: case 0x0E31: case 0x0E37: case 0x0F01:
            return Res::Ok;

        // ---- the world, numbers ----
        case 0x0D59: case 0x0E04:
            return put(0, g.get<uint16_t>(id == 0x0D59 ? ::gtasa::addr::kOldWeather : ::gtasa::addr::kNewWeather));
        case 0x0E06: case 0x0E6C:
            return put(0, g.get<uint32_t>(id == 0x0E06 ? ax::kRain : ax::kDayNight));
        case 0x0E21:
            return putF(0, 1.0f);
        case 0x0E2C:
            return put(0, 1);
        case 0x0E41:
            return put(0, g.get<uint8_t>(::gtasa::addr::kClockMinutes));
        case 0x0E45:
            return e.num(0, x) ? yes(x && (e.frame() + st.owner) % x == 0) : Res::Fail;
        case 0x0F0F:
            return e.store(0, fBits(1.0f)) ? putF(1, 1.0f) : Res::Fail;
        case 0x0E1F:
            return e.num(0, x) && e.num(1, y) && e.num(2, z) ? putF(3, easing(bitsF(x), y, z)) : Res::Fail;
        case 0x0EF3:
            return e.num(0, x) && e.num(1, y) && e.num(2, z) ? putF(3, bitsF(x) + (bitsF(y) - bitsF(x)) * bitsF(z)) : Res::Fail;
        case 0x0EF7:
        {
            if (!e.num(0, x) || !e.num(1, y) || !e.num(2, z))
                return Res::Fail;
            return put(3, static_cast<uint32_t>(std::max(static_cast<int32_t>(y), std::min(static_cast<int32_t>(z), static_cast<int32_t>(x)))));
        }
        case 0x0E27: // the heading from the first place to the second, degrees
        {
            if (!e.num(0, x) || !e.num(1, y) || !e.num(2, z) || !e.num(3, w))
                return Res::Fail;
            const float a = std::atan2(bitsF(x) - bitsF(z), bitsF(w) - bitsF(y)) * 57.29578f;
            return putF(4, a < 0 ? a + 360.0f : a);
        }
        default:
            return Res::NotMine;
        }
    }
}

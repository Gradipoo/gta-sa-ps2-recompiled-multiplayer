// [sa] See sa_net.h. Everything here but the control command runs on the game thread, once a game frame.
//
// A remote player is a "ghost": an ordinary person made with the game's own script commands. Its position, heading and (in a car) the
// car's matrix are written every frame from the interpolated State; the game's walk, run and jump tasks only give it its
// animation. Nothing that came over the network reaches the game unless sa_net::validState() passed it.
#include "game/sa_net.h"

#include "game/sa_achievements.h"
#include "game/sa_guest.h"
#include "game/sa_script.h"
#include "game/sa_trainer.h"
#include "net/session.h"
#include "runtime/ps2_control.h"
#include "util/clock.h"
#include "util/crc32.h"
#include "util/env.h"
#include "util/str.h"
#include "util/strfmt.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace gtasa::net
{
    namespace
    {
        namespace a = ::gtasa::addr;
        namespace n = ::gtasa::addr::net;
        using sa_guest::rd32;
        using sa_guest::rdf;
        using sa_guest::wrf;
        using sa_net::PlayerState;
        using script::Arg;
        using sa_str::fmt;

        constexpr float kShowWithin = 200.0f, kHideBeyond = 230.0f; // metres: further away this game has no ground loaded
        constexpr float kSpeedUnit = 50.0f;                         // the game's speeds are metres per 1/50 s
        constexpr int kBodies[sa_net::kMaxPlayers] = {0, 105, 102, 108}; // how player 0..3 looks to the others: CJ, green, purple, yellow
        constexpr int kPedTypeCivilian = 4;
        constexpr float kCarHealthFloor = 400.0f; // below 250 the game sets a car on fire; only its own driver's game may decide that

        // the script commands used here; opcode numbers as on PC, the operands checked in hidden runs
        enum : uint16_t
        {
            kCreateChar = 0x009A, kCreateCharInCar = 0x0129, kDeleteChar = 0x009B, kCharProofs = 0x02AB, kCharHealth = 0x0223,
            kGiveWeapon = 0x01B2, kSetWeapon = 0x01B9, kGoTo = 0x05D3, kStandStill = 0x05BA, kJump = 0x05BC,
            kCreateCar = 0x00A5, kDeleteCar = 0x00A6, kCarColour = 0x0229, kCarProofs = 0x02AC, kLockDoors = 0x020A,
            kRequestModel = 0x0247, kModelLoaded = 0x0248, kModelDone = 0x0249,
        };

        enum class Body { None, Foot, Car };
        struct Ghost
        {
            Body body = Body::None;
            bool busy = false; // being made: the game's answers are still to come
            int32_t ped = 0, car = 0;
            uint16_t model = 0;                  // the car's
            uint8_t colour[2] = {}, weapon = 0;
            int weaponWanted = -1;               // its model is being loaded
            int gait = 0;                        // the running walk task: 0 stands, 4 walk, 6 run, 7 sprint
            float taskAngle = 0;
            double taskUntil = 0, nextTry = 0;
            bool inAir = false, dead = false;
            float drawn[3] = {}; // where it stood when the last picture was made: after the game's own physics moved it
        };

        std::mutex g_mutex; // the session and the report below: the game thread and the control command
        std::atomic<bool> g_on{false};
        std::atomic<double> g_lastFrame{0.0}; // when the game last made a frame: none come in the pause menu and while it loads
        uint32_t g_gameVersion = 0;
        std::unique_ptr<sa_net::Session> g_session;
        sa_net::Phase g_lastPhase = sa_net::Phase::Off;
        uint8_t g_lastPlayers = 0;
        std::string g_report; // `net`'s answer: this player and the ghosts, made once a frame

        // game thread only
        Ghost g_ghosts[sa_net::kMaxPlayers];
        uint32_t g_world = 0; // +1 when a game ends or another is loaded: what is asked for before is not ours any more
        bool g_hadPlayer = false;

        void netLog(const std::string &text) { std::fprintf(stderr, "[net] %s\n", text.c_str()); }

        // ---- the game's memory ----
        // the address of a live person's / vehicle's data; 0 when the handle is gone
        uint32_t entityOf(uint32_t poolPtr, uint32_t stride, int32_t handle)
        {
            const uint32_t h = static_cast<uint32_t>(handle);
            if (!handle || !script::liveHandle(poolPtr, h))
                return 0;
            const uint32_t e = rd32(rd32(poolPtr)) + (h >> 8) * stride;
            return sa_guest::inRam(e, stride) && sa_guest::inRam(rd32(e + n::kEntMatrix), 0x40u) ? e : 0;
        }
        uint32_t pedOf(const Ghost &g) { return entityOf(a::kPedPoolPtr, n::kPedPoolStride, g.ped); }
        uint32_t carOf(const Ghost &g) { return entityOf(a::kVehPoolPtr, a::kVehPoolStride, g.car); }
        void readVec(uint32_t at, float out[3])
        {
            for (uint32_t i = 0; i < 3; ++i)
                out[i] = rdf(at + 4 * i);
        }
        void writeVec(uint32_t at, const float v[3], float scale = 1.0f)
        {
            for (uint32_t i = 0; i < 3; ++i)
                wrf(at + 4 * i, v[i] * scale);
        }
        void entityPosition(uint32_t entity, float out[3])
        {
            const uint32_t m = rd32(entity + n::kEntMatrix);
            readVec(m ? m + n::kMatrixPos : entity + n::kEntPos, out);
        }

        // a rotation <-> the matrix's right, forward and up rows
        void matrixToQuat(const float r[3][3], float q[4])
        {
            // r[row][axis]; the largest of the four is taken as the divisor, so it is never near 0
            const float t[4] = {r[0][0] - r[1][1] - r[2][2], r[1][1] - r[0][0] - r[2][2], r[2][2] - r[0][0] - r[1][1], r[0][0] + r[1][1] + r[2][2]};
            int k = 0;
            for (int i = 1; i < 4; ++i)
                if (t[i] > t[k])
                    k = i;
            const float big = std::sqrt(std::fmax(0.0f, t[k] + 1.0f)) * 0.5f, d = big > 0 ? 0.25f / big : 0.0f;
            const float s01 = r[0][1] + r[1][0], s02 = r[0][2] + r[2][0], s12 = r[1][2] + r[2][1];
            const float d12 = r[1][2] - r[2][1], d20 = r[2][0] - r[0][2], d01 = r[0][1] - r[1][0];
            const float all[4][4] = {{big, s01 * d, s02 * d, d12 * d}, {s01 * d, big, s12 * d, d20 * d}, {s02 * d, s12 * d, big, d01 * d}, {d12 * d, d20 * d, d01 * d, big}};
            for (int i = 0; i < 4; ++i)
                q[i] = all[k][i];
        }
        void quatToMatrix(const float q[4], float r[3][3])
        {
            const float x = q[0], y = q[1], z = q[2], w = q[3];
            const float m[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)},
                                   {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
                                   {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)}};
            for (int i = 0; i < 9; ++i)
                r[i / 3][i % 3] = m[i / 3][i % 3];
        }

        // a ghost car can be made of it: the trains run on their track's own logic and cannot be made alone
        bool plainVehicle(int model)
        {
            for (const int train : {449, 537, 538, 569, 570, 590})
                if (model == train)
                    return false;
            return model >= sa_net::kFirstVehicle && model <= sa_net::kLastVehicle;
        }

        // ---- this player ----
        bool localPlayer(PlayerState &s)
        {
            const uint32_t ped = trainer::playerReady() ? rd32(a::kPlayersPed) : 0;
            if (!sa_guest::inRam(ped, n::kPedPoolStride))
                return false;
            s = {};
            s.area = static_cast<uint8_t>(rd32(a::kCurrArea));
            const float health = rdf(ped + n::kPedHealth), armour = rdf(ped + n::kPedArmour);
            s.health = static_cast<uint8_t>(std::fmax(0.0f, std::fmin(255.0f, std::ceil(health))));
            s.armour = static_cast<uint8_t>(std::fmax(0.0f, std::fmin(255.0f, armour)));
            const uint32_t flags = rd32(ped + n::kPedFlags), slot = static_cast<uint32_t>(sa_guest::rd8(ped + n::kPedWeaponSlot));
            const uint32_t weapon = slot < n::kWeaponSlots ? rd32(ped + n::kPedWeapons + slot * n::kWeaponStride) : 0;
            s.weapon = weapon <= sa_net::kLastWeapon ? static_cast<uint8_t>(weapon) : 0;
            if (!(health > 0.0f))
                s.flags |= PlayerState::Dead;
            s.heading = sa_net::Interpolator::wrapAngle(rdf(ped + n::kPedHeading));
            uint32_t of = ped;
            const uint32_t car = flags & n::kPedInVehicle ? rd32(ped + n::kPedVehicle) : 0, m = rd32(car + n::kEntMatrix);
            if (sa_guest::inRam(car, a::kVehPoolStride) && sa_guest::inRam(m, 0x40u))
            {
                const int model = static_cast<int>(sa_guest::rd16(car + a::kEntModelIndex));
                if (!plainVehicle(model))
                    return false; // a train, a mod's new car: the others do not see this player meanwhile
                of = car;
                s.flags |= PlayerState::InVehicle;
                s.model = static_cast<uint16_t>(model);
                s.carHealth = static_cast<uint16_t>(std::fmax(0.0f, std::fmin(2000.0f, rdf(car + n::kVehHealth))));
                s.colour[0] = static_cast<uint8_t>(sa_guest::rd8(car + a::kVehColours));
                s.colour[1] = static_cast<uint8_t>(sa_guest::rd8(car + a::kVehColours + 1));
                float r[3][3];
                for (uint32_t i = 0; i < 3; ++i)
                    readVec(m + 0x10u * i, r[i]);
                matrixToQuat(r, s.quat);
            }
            else if (!(flags & n::kPedOnGround))
                s.flags |= PlayerState::InAir;
            entityPosition(of, s.pos);
            readVec(of + n::kMoveSpeed, s.vel);
            for (float &v : s.vel)
                v *= kSpeedUnit;
            return sa_net::validState(s);
        }

        // ---- the others ----
        Arg i(int32_t v) { return Arg::integer(v); }
        Arg f(float v) { return Arg::real(v); }
        // one script command whose answer nobody needs
        void run(uint16_t op, std::vector<Arg> args) { script::call(op, std::move(args), [](const script::Result &) {}); }
        // one step of making ghost `p`: `next` runs with the answer, unless the world was left meanwhile. An error ends the attempt.
        void makeStep(int p, uint16_t op, std::vector<Arg> args, std::function<void(Ghost &, const script::Result &)> next)
        {
            const uint32_t world = g_world;
            g_ghosts[p].busy = true; // before the call: a refused one answers at once
            const bool queued = script::call(op, std::move(args), [p, op, world, next](const script::Result &r) {
                if (world != g_world)
                    return;
                g_ghosts[p].busy = false;
                if (!r.ok)
                    return netLog(fmt<256>("player %d: command %04X: %s", p, op, r.error.c_str()));
                next(g_ghosts[p], r);
            });
            if (!queued)
                g_ghosts[p].busy = false;
        }

        // takes the ghost out of the world
        void removeGhost(Ghost &g)
        {
            if (pedOf(g))
                run(kDeleteChar, {i(g.ped)});
            if (carOf(g))
                run(kDeleteCar, {i(g.car)});
            g = {};
        }

        void made(int p, Ghost &g, int32_t ped, Body body)
        {
            g.ped = ped;
            g.body = body;
            // nothing here may hurt or move it: its health, its car and its ways are its own game's business
            run(kCharProofs, {i(ped), i(1), i(1), i(1), i(1), i(1)});
            run(kModelDone, {i(kBodies[p])});
        }
        void makeGhost(int p, Ghost &g, const PlayerState &s, double now)
        {
            const bool car = s.flags & PlayerState::InVehicle;
            if (g.busy || now < g.nextTry || s.flags & PlayerState::Dead || (car && !plainVehicle(s.model)))
                return;
            g.nextTry = now + 100.0;
            const int body = kBodies[p];
            run(kRequestModel, {i(body)});
            if (car)
                run(kRequestModel, {i(s.model)});
            // "is it loaded" is the command's condition; not yet: the next try asks again
            makeStep(p, kModelLoaded, {i(body)}, [p, s, car, body](Ghost &, const script::Result &r) {
                if (r.cond != 1)
                    return;
                if (!car)
                    return makeStep(p, kCreateChar, {i(kPedTypeCivilian), i(body), f(s.pos[0]), f(s.pos[1]), f(s.pos[2]), Arg::out()},
                                [p](Ghost &g2, const script::Result &r2) { made(p, g2, r2.out[0].asInt(), Body::Foot); });
                makeStep(p, kModelLoaded, {i(s.model)}, [p, s, body](Ghost &, const script::Result &r2) {
                    if (r2.cond != 1)
                        return;
                    makeStep(p, kCreateCar, {i(s.model), f(s.pos[0]), f(s.pos[1]), f(s.pos[2]), Arg::out()}, [p, s, body](Ghost &g3, const script::Result &r3) {
                        g3.car = r3.out[0].asInt();
                        g3.model = s.model;
                        g3.colour[0] = s.colour[0], g3.colour[1] = s.colour[1];
                        run(kCarProofs, {i(g3.car), i(1), i(1), i(1), i(1), i(1)});
                        run(kLockDoors, {i(g3.car), i(2)});
                        run(kCarColour, {i(g3.car), i(s.colour[0]), i(s.colour[1])});
                        run(kModelDone, {i(s.model)});
                        makeStep(p, kCreateCharInCar, {i(g3.car), i(kPedTypeCivilian), i(body), Arg::out()},
                             [p](Ghost &g4, const script::Result &r4) { made(p, g4, r4.out[0].asInt(), Body::Car); });
                    });
                });
            });
        }

        // the walk, run, sprint, stand or jump that fits how the player moves: only for the looks, the position is written anyway
        void animateGhost(Ghost &g, const PlayerState &s, double now)
        {
            const bool air = s.flags & PlayerState::InAir;
            if (air && !g.inAir && s.vel[2] > 1.0f)
            {
                run(kJump, {i(g.ped), i(1)});
                g.gait = -1; // whatever comes after the landing is a new task
                g.taskUntil = now + 500.0;
            }
            g.inAir = air;
            if (air || (g.gait < 0 && now < g.taskUntil))
                return;
            const float speed = std::hypot(s.vel[0], s.vel[1]);
            const int gait = speed < 0.5f ? 0 : speed < 3.0f ? 4 : speed < 7.5f ? 6 : 7;
            const float angle = std::atan2(s.vel[1], s.vel[0]);
            if (gait == g.gait && (gait == 0 || (now < g.taskUntil && std::fabs(sa_net::Interpolator::wrapAngle(angle - g.taskAngle)) < 0.35f)))
                return;
            g.gait = gait, g.taskAngle = angle, g.taskUntil = now + 2000.0;
            if (gait == 0)
                return run(kStandStill, {i(g.ped), i(-1)});
            const float ahead = 40.0f / speed; // a goal it does not reach before the next task
            run(kGoTo, {i(g.ped), f(s.pos[0] + s.vel[0] * ahead), f(s.pos[1] + s.vel[1] * ahead), f(s.pos[2]), i(gait), i(-1)});
        }

        void holdWeapon(int p, Ghost &g, const PlayerState &s)
        {
            const int model = trainer::modelOfWeapon(s.weapon); // 0: fist, and the few that are not held
            const uint8_t want = model ? s.weapon : 0;
            if (want == g.weapon || g.busy)
                return;
            if (!want)
            {
                g.weapon = 0;
                return run(kSetWeapon, {i(g.ped), i(0)});
            }
            if (g.weaponWanted != want)
                run(kRequestModel, {i(model)});
            g.weaponWanted = want;
            makeStep(p, kModelLoaded, {i(model)}, [want, model](Ghost &g2, const script::Result &r) {
                if (r.cond != 1)
                    return;
                g2.weapon = want;
                run(kGiveWeapon, {i(g2.ped), i(want), i(1000)});
                run(kSetWeapon, {i(g2.ped), i(want)});
                run(kModelDone, {i(model)});
            });
        }

        void placeGhost(uint32_t entity, const PlayerState &s)
        {
            writeVec(rd32(entity + n::kEntMatrix) + n::kMatrixPos, s.pos);
            writeVec(entity + n::kMoveSpeed, s.vel, 1.0f / kSpeedUnit);
        }

        // one remote player, one frame; `s` null: not here
        void update(int p, const PlayerState *s, const PlayerState &me, double now)
        {
            Ghost &g = g_ghosts[p];
            if (g.busy) // being made: it is looked at again when the game has answered
                return;
            const float away = s ? std::hypot(s->pos[0] - me.pos[0], s->pos[1] - me.pos[1], s->pos[2] - me.pos[2]) : 0.0f;
            const Body want = !s || s->area != me.area || away > (g.body == Body::None ? kShowWithin : kHideBeyond) ? Body::None
                              : s->flags & PlayerState::InVehicle                                                   ? Body::Car
                                                                                                                    : Body::Foot;
            const uint32_t ped = pedOf(g), car = carOf(g);
            const bool right = g.body == want && (want == Body::None || ped) && (want != Body::Car || (car && g.model == s->model));
            if (!right || (g.dead && s && !(s->flags & PlayerState::Dead)))
                removeGhost(g);
            if (want == Body::None)
                return;
            if (g.body == Body::None)
                return makeGhost(p, g, *s, now);
            if (s->flags & PlayerState::Dead)
            {
                if (!g.dead)
                    run(kCharHealth, {i(g.ped), i(0)});
                g.dead = true;
                return; // the game's own fall
            }
            entityPosition(want == Body::Car ? car : ped, g.drawn);
            wrf(ped + n::kPedHealth, std::fmax(1.0f, s->health));
            wrf(ped + n::kPedArmour, s->armour);
            if (want == Body::Car)
            {
                float r[3][3];
                quatToMatrix(s->quat, r);
                const uint32_t m = rd32(car + n::kEntMatrix);
                for (uint32_t k = 0; k < 3; ++k)
                    writeVec(m + 0x10u * k, r[k]);
                placeGhost(car, *s);
                const float still[3] = {};
                writeVec(car + n::kTurnSpeed, still);
                wrf(car + n::kVehHealth, std::fmax(kCarHealthFloor, s->carHealth));
                if (g.colour[0] != s->colour[0] || g.colour[1] != s->colour[1])
                {
                    g.colour[0] = s->colour[0], g.colour[1] = s->colour[1];
                    run(kCarColour, {i(g.car), i(s->colour[0]), i(s->colour[1])});
                }
                return;
            }
            wrf(ped + n::kPedHeading, s->heading);
            wrf(ped + n::kPedTargetHeading, s->heading);
            placeGhost(ped, *s);
            animateGhost(g, *s, now);
            holdWeapon(p, g, *s);
        }

        void forgetWorld()
        {
            ++g_world;
            for (Ghost &g : g_ghosts)
                g = {}; // they went with the world they stood in
        }

        // what `net` answers: the clock is the computer's, so two games on one computer can be compared
        std::string report(double now, const PlayerState *me, const bool seen[], const PlayerState others[])
        {
            std::string t = fmt<256>(" t=%.1f", now);
            if (me)
                t += fmt<256>(" me=%s,%.3f,%.3f,%.3f,%.3f,%.2f", me->flags & PlayerState::InVehicle ? "car" : "foot", me->pos[0], me->pos[1], me->pos[2], me->heading,
                              std::hypot(me->vel[0], me->vel[1], me->vel[2]));
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            {
                if (!seen[p])
                    continue;
                const Ghost &g = g_ghosts[p];
                const uint32_t e = g.body == Body::Car ? carOf(g) : pedOf(g);
                const float(&at)[3] = g.drawn;
                t += fmt<256>(" p%d=%s,%.3f,%.3f,%.3f,%d,%d,%d", p, !e ? "away" : g.body == Body::Car ? "car" : "foot", at[0], at[1], at[2], g.gait, others[p].weapon,
                              others[p].health);
            }
            return t;
        }

        void logChanges()
        {
            const sa_net::Phase phase = g_session->phase();
            if (phase != g_lastPhase)
            {
                if (phase == sa_net::Phase::Joined)
                    netLog(fmt<256>("joined as player %d", g_session->id()));
                else if (phase == sa_net::Phase::Ended)
                    netLog("ended: " + g_session->why());
                g_lastPhase = phase;
            }
            const uint8_t players = g_session->players();
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (p != g_session->id() && ((players ^ g_lastPlayers) >> p & 1))
                    netLog(fmt<256>("player %d %s", p, players >> p & 1 ? "is here" : "has left"));
            g_lastPlayers = players;
        }

        // game thread, once a frame
        void frame()
        {
            if (!g_on.load(std::memory_order_relaxed))
                return;
            const bool here = trainer::playerReady();
            if (!here && g_hadPlayer)
                forgetWorld();
            g_hadPlayer = here;

            const double now = sa_clock::nowMsF();
            g_lastFrame = now;
            PlayerState me, others[sa_net::kMaxPlayers];
            bool seen[sa_net::kMaxPlayers] = {}, busy = false;
            const bool sendable = localPlayer(me);
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                if (!g_session)
                    return;
                g_session->poll(now, sendable ? &me : nullptr);
                logChanges();
                for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                    seen[p] = g_session->remote(p, now, others[p]);
            }
            if (here)
            {
                if (!sendable) // in a train: the others are still shown around this player
                    entityPosition(rd32(a::kPlayersPed), me.pos), me.area = static_cast<uint8_t>(rd32(a::kCurrArea));
                for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                {
                    update(p, seen[p] ? &others[p] : nullptr, me, now);
                    busy = busy || g_ghosts[p].busy;
                }
            }
            std::lock_guard<std::mutex> lock(g_mutex);
            g_report = report(now, sendable ? &me : nullptr, seen, others);
            const sa_net::Phase phase = g_session->phase();
            if (!busy && (phase == sa_net::Phase::Off || phase == sa_net::Phase::Ended))
                g_on = false; // the ghosts are gone: back to one atomic read a frame
        }

        // "" or why not; any thread
        std::string startSession(bool host, const std::string &where, int players)
        {
            sa_net::Address at;
            if (!sa_net::parseAddress(where, host, at))
                return host ? "expected PORT or ADDRESS:PORT" : "expected ADDRESS:PORT (numbers, for example 192.168.1.20:7777)";
            if (!trainer::guestAvailable())
                return "the trainer hook is off (SA_TRAINER=0): multiplayer needs it";
            std::lock_guard<std::mutex> lock(g_mutex);
            if (!g_session)
                g_session = std::make_unique<sa_net::Session>(g_gameVersion);
            std::string why;
            if (!(host ? g_session->host(at, players, why) : g_session->join(at, why)))
                return why;
            // a game others take part in is not the one the achievements were made for
            achievements::cheatUsed("multiplayer");
            g_lastPhase = g_session->phase();
            g_lastPlayers = 0;
            g_on = true;
            netLog(host ? fmt<256>("hosting on UDP port %u for up to %d players", g_session->port(), g_session->maxPlayers()) : std::string("joining"));
            return {};
        }

        void command(const std::string &args, ps2control::Reply reply)
        {
            std::string verb, rest;
            sa_util::splitVerb(args, verb, rest);
            if (verb == "host" || verb == "join")
            {
                const std::string why = startSession(verb == "host", rest, sa_net::kMaxPlayers);
                return reply(why.empty() ? "ok" : "error " + why);
            }
            std::lock_guard<std::mutex> lock(g_mutex);
            if (verb == "leave")
            {
                if (g_session)
                    g_session->leave();
                return reply("ok");
            }
            if (verb == "link")
            {
                int delay = 0, jitter = 0, loss = 0;
                if (!g_session || std::sscanf(rest.c_str(), "%d %d %d", &delay, &jitter, &loss) != 3)
                    return reply("error usage: net link DELAY_MS JITTER_MS LOSS_PERCENT (in a session)");
                g_session->setTestLink(delay, jitter, loss);
                return reply("ok");
            }
            if (!verb.empty())
                return reply("error usage: net [host [ADDRESS:]PORT | join ADDRESS:PORT | leave | link DELAY_MS JITTER_MS LOSS_PERCENT]");
            if (!g_session || !g_on)
                return reply("ok off" + (g_session && !g_session->why().empty() ? " (" + g_session->why() + ")" : std::string()));
            static const char *const kPhase[] = {"off", "hosting", "joining", "joined", "ended"};
            const sa_net::Counters &c = g_session->counters();
            reply(fmt<512>("ok %s id=%d players=%u ping=%.0f sent=%llu received=%llu bad=%llu strange=%llu limited=%llu", kPhase[static_cast<int>(g_session->phase())],
                           g_session->id(), g_session->players(), g_session->pingMs(), static_cast<unsigned long long>(c.sent),
                           static_cast<unsigned long long>(c.received), static_cast<unsigned long long>(c.bad), static_cast<unsigned long long>(c.strange),
                           static_cast<unsigned long long>(c.limited)) +
                  g_report);
        }
    }

    void install(const std::string &version)
    {
        g_gameVersion = sa_util::crc32(reinterpret_cast<const uint8_t *>(version.data()), version.size());
        trainer::addFrameCallback(frame);
        ps2control::addCommand("net", command);
        const char *host = sa_env::nonEmpty("SA_NET_HOST"), *join = sa_env::nonEmpty("SA_NET_JOIN");
        if (!host && !join)
            return;
        const std::string why = host && join ? "SA_NET_HOST and SA_NET_JOIN are both set: only one can be"
                                             : startSession(host != nullptr, host ? host : join, sa_env::intClamped("SA_NET_PLAYERS", sa_net::kMaxPlayers, 2, sa_net::kMaxPlayers));
        if (!why.empty())
            netLog("multiplayer stays off: " + why);
    }

    void keepAlive()
    {
        constexpr double kIdleMs = 250.0;
        if (!g_on.load(std::memory_order_relaxed) || sa_clock::nowMsF() - g_lastFrame < kIdleMs)
            return;
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_session)
            return;
        g_session->poll(sa_clock::nowMsF(), nullptr); // answers and pings, without a state: this player does not move
        logChanges();
    }

    void shutdown()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_on = false;
        if (g_session)
            g_session->leave();
    }
}

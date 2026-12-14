// [sa] See sa_net.h. The game part runs on the game thread, once a game frame; the page's calls and the control command only touch the
// session, under g_mutex.
//
// A remote player is a "ghost": an ordinary person made with the game's own script commands. Its position, heading and (in a car) the
// car's matrix are written every frame from the interpolated State; the game's walk, run and jump tasks only give it its
// animation. Nothing that came over the network reaches the game unless sa_net::decodeMessage() passed it.
//
// What a save must never hold (a player's dot on the radar, the mission lock) is taken out of the game's memory before the game writes one
// (beforeSave), and put back with the next frame.
#include "game/sa_net.h"

#include "game/sa_achievements.h"
#include "game/sa_controls.h"
#include "game/sa_mapmods.h"
#include "game/sa_net_crowd.h"
#include "game/sa_net_world.h"
#include "game/sa_newids.h"
#include "game/sa_overlaysync.h"
#include "game/sa_trainer.h"
#include "net/finder.h"
#include "render/presenter.h"
#include "runtime/ps2_control.h"
#include "settings/settings.h"
#include "ui/gametext.h"
#include "ui/theme.h"
#include "util/clock.h"
#include "util/crc32.h"
#include "util/env.h"
#include "util/str.h"
#include "util/strfmt.h"

#include "imgui.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <random>

namespace gtasa::net
{
    namespace
    {
        using namespace world;
        using sa_net::PlayerState;
        using sa_str::fmt;

        constexpr float kShowWithin = 200.0f, kHideBeyond = 230.0f; // metres: further away this game has no ground loaded
        constexpr int kBodies[sa_net::kMaxPlayers] = {0, 105, 102, 108}; // how player 0..3 looks to the others: CJ, green, purple, yellow
        // each player's colour, red, green, blue: the name over the head and the mark on the map (the game's own list has a green that the map's
        // parks swallow and no purple; a number past the list is a colour itself)
        constexpr uint8_t kPlayerColours[sa_net::kMaxPlayers][3] = {{240, 240, 240}, {122, 206, 110}, {196, 140, 232}, {240, 214, 96}};
        constexpr uint32_t kFirstGun = 22, kLastGun = 32; // eWeaponType: pistols to the Tec-9
        constexpr float kAimAhead = 22.0f; // metres: the game drops a drive-by at something beyond the weapon's range
        constexpr float kRideWithin = 6.0f; // metres from the car's middle

        enum class Body { None, Foot, Car, Ride }; // Ride: a passenger, in this player's car or another ghost's
        struct Ghost
        {
            Body body = Body::None;
            bool busy = false; // being made: the game's answers are still to come
            int32_t ped = 0, car = 0; // Ride: the car it sits in, which is not its own
            uint16_t model = 0;                  // the car's
            uint8_t colour[2] = {}, weapon = 0;
            int weaponWanted = -1;               // its model is being loaded
            Gait gait;
            double nextTry = 0, nextShot = 0;
            float shotAt[2] = {};                // the aim of the last shooting task
            double firedAt = 0;
            bool leaning = false;
            float facing = 9.0f; // the way its picture shows (9: not known)
            double turnAgain = 0;
            bool inAir = false, dead = false, crouched = false;
            bool wreck = false; // its car has exploded
            // "players can hurt each other": what it loses here goes to its own game (hurtGhost)
            bool open = false;                   // it can be hurt
            float wrote[2] = {}, lost[2] = {};   // the person, the car
            bool asking[2] = {};
            double nextHit = 0, downAt = 0;
            float drawn[3] = {}; // where it stood when the last picture was made: after the game's own physics moved it
        };
        struct Blip
        {
            int32_t handle = -1;
            bool busy = false;
        };

        std::mutex g_mutex; // the session, the finder and the copies below: the game thread, the main thread and the control command
        std::atomic<bool> g_on{false};
        std::atomic<double> g_lastFrame{0.0}; // when the game last made a frame: none come in the pause menu and while it loads
        uint32_t g_gameVersion = 0;
        std::unique_ptr<sa_net::Session> g_session;
        std::unique_ptr<sa_net::Finder> g_finder;
        double g_lastLook = 0; // when the page last asked for the games
        std::string g_code;    // the host's
        sa_net::Address g_hostAt; // the host's: the one address it listens on, or ip 0 for every network
        sa_net::Phase g_lastPhase = sa_net::Phase::Off;
        uint8_t g_lastPlayers = 0;
        double g_welcome[sa_net::kMaxPlayers] = {}; // who just came: until when their name is waited for
        std::string g_report; // `net`'s answer: this player and the ghosts, made once a frame
        std::vector<News> g_news;
        struct Tag // a name over a head
        {
            bool on = false;
            uint32_t entity = 0; // the person, or the car it sits in
            float at[3] = {}, up = 0, away = 0;
            bool riding = false;
        };
        Tag g_tags[sa_net::kMaxPlayers];
        bool g_tagNames = true;

        // game thread only
        Ghost g_ghosts[sa_net::kMaxPlayers];
        Blip g_blips[sa_net::kMaxPlayers];
        PlayerView g_views[sa_net::kMaxPlayers];
        uint32_t g_world = 0; // +1 when a game ends or another is loaded: what is asked for before is not ours any more
        bool g_hadPlayer = false;
        PlayerState g_lastMe;                  // what the others were told last, for the time in the pause menu (under g_mutex)
        bool g_lastMeGood = false;
        bool g_triangle = false;
        int32_t g_rideCar = 0;                 // this player sits in this ghost's car
        int g_seatTries = 0;
        int g_letBe = 0; // the button's own way to another player's full car or bicycle: so often it is still called off
        double g_letBeAgain = 0;
        double g_seatAgain = 0, g_outAt = 0;
        double g_leanUntil = 0, g_leanAgain = 0; // it leans out of it with a gun
        uint8_t g_rules = 0;                     // what the host has chosen, as of this frame
        int g_hitBy = -1;                        // who hurt this player last
        double g_hitAt = 0;
        bool g_wasDead = false;
        std::atomic<bool> g_missionLock{false}; // ONMISSION is ours (read by startSession on other threads)

        void netLog(const std::string &text) { std::fprintf(stderr, "[net] %s\n", text.c_str()); }
        void addNews(News::Kind kind, int player, const sa_net::ModEvent &e = {})
        {
            if (g_news.size() < 512)
                g_news.push_back({kind, player, e});
        }

        // ---- this player ----
        uint32_t ownPed()
        {
            const uint32_t ped = trainer::playerReady() ? rd32(a::kPlayersPed) : 0;
            return sa_guest::inRam(ped, n::kPedPoolStride) ? ped : 0;
        }
        uint32_t vehicleOf(uint32_t ped)
        {
            const uint32_t car = rd32(ped + n::kPedFlags) & n::kPedInVehicle ? rd32(ped + n::kPedVehicle) : 0;
            return sa_guest::inRam(car, a::kVehPoolStride) && sa_guest::inRam(rd32(car + n::kEntMatrix), 0x40u) ? car : 0;
        }
        bool localPlayer(PlayerState &s)
        {
            const uint32_t ped = ownPed();
            if (!ped)
                return false;
            s = {};
            s.area = static_cast<uint8_t>(rd32(a::kCurrArea));
            const float health = rdf(ped + n::kPedHealth), armour = rdf(ped + n::kPedArmour);
            s.health = static_cast<uint8_t>(std::fmax(0.0f, std::fmin(255.0f, std::ceil(health))));
            s.armour = static_cast<uint8_t>(std::fmax(0.0f, std::fmin(255.0f, armour)));
            const uint32_t flags = rd32(ped + n::kPedFlags), slot = static_cast<uint32_t>(sa_guest::rd8(ped + n::kPedWeaponSlot));
            const uint32_t held = ped + n::kPedWeapons + slot * n::kWeaponStride;
            const uint32_t weapon = slot < n::kWeaponSlots ? rd32(held) : 0;
            s.weapon = weapon <= sa_net::kLastWeapon ? static_cast<uint8_t>(weapon) : 0;
            {
                static uint32_t lastAmmo = 0; // a shot: one less than the frame before; shown for a moment, so a State carries it
                static double until = 0;
                const uint32_t ammo = s.weapon ? rd32(held + n::kWeaponAmmo) : 0;
                const double now = sa_clock::nowMsF();
                if (s.weapon && (ammo + 1 == lastAmmo || rd32(held + n::kWeaponState) == n::kWeaponFiring))
                    until = now + 250.0;
                lastAmmo = ammo;
                if (s.weapon && now < until)
                    s.flags |= PlayerState::Firing;
                if (controls::driveByRunning())
                    s.flags |= PlayerState::Aiming;
            }
            if (flags & n::kPedCrouched)
                s.flags |= PlayerState::Crouched;
            if (!(health > 0.0f))
                s.flags |= PlayerState::Dead;
            s.heading = facingOf(ped);
            {
                // where it points a weapon: the way the camera looks
                const camview::View v = camview::readView();
                if (v.ok)
                {
                    s.aim[0] = std::atan2(-v.fwd[0], v.fwd[1]);
                    s.aim[1] = std::asin(std::fmax(-1.0f, std::fmin(1.0f, v.fwd[2])));
                }
            }
            uint32_t of = ped;
            if (const uint32_t car = vehicleOf(ped))
            {
                int model = static_cast<int>(sa_guest::rd16(car + a::kEntModelIndex));
                if (model > sa_net::kLastVehicle) // a mod's new car: the others may not have it, they see the disc's car it is made from
                    model = newids::vehicleDonor(model);
                if (!plainVehicle(model))
                    return false; // a train: the others do not see this player meanwhile
                of = car;
                s.flags |= PlayerState::InVehicle;
                s.model = static_cast<uint16_t>(model);
                s.carHealth = static_cast<uint16_t>(std::fmax(0.0f, std::fmin(2000.0f, rdf(car + n::kVehHealth))));
                s.colour[0] = static_cast<uint8_t>(sa_guest::rd8(car + a::kVehColours));
                s.colour[1] = static_cast<uint8_t>(sa_guest::rd8(car + a::kVehColours + 1));
                float pos[3];
                readPose(car, pos, s.quat);
                if (g_rideCar && carOf(g_rideCar) == car)
                    for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                        if (g_ghosts[p].body == Body::Car && g_ghosts[p].car == g_rideCar)
                        {
                            s.seat = 1, s.ride = static_cast<uint8_t>(p);
                            for (uint32_t k = 0; k < 8; ++k)
                                if (rd32(car + n::kVehPassengers + 4 * k) == ped)
                                    s.seat = static_cast<uint8_t>(k + 1);
                        }
            }
            else if (!(flags & n::kPedOnGround))
                s.flags |= PlayerState::InAir;
            entityPosition(of, s.pos);
            readVec(of + n::kMoveSpeed, s.vel);
            for (float &v : s.vel)
                v *= kSpeedUnit;
            return true;
        }

        // a passenger seat nobody sits in. The game's command takes a car without one as well (a tank, a bicycle), and crashes when the passenger gets out.
        bool seatFree(uint32_t car)
        {
            const uint32_t seats = car ? std::min(8, sa_guest::rd8(car + n::kVehMaxPassengers)) : 0;
            for (uint32_t k = 0; k < seats; ++k)
                if (!rd32(car + n::kVehPassengers + 4 * k))
                    return true;
            return false;
        }

        // ---- the others ----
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

        // this player out of the car it rides in, onto the street beside it
        void getOut()
        {
            const uint32_t ped = ownPed(), car = carOf(g_rideCar);
            if (ped && car && vehicleOf(ped) == car)
            {
                const uint32_t m = rd32(car + n::kEntMatrix);
                const int32_t me = scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped);
                run(kWarpOut, {i(me), f(rdf(m + 0x30u) + 2.2f * rdf(m)), f(rdf(m + 0x34u) + 2.2f * rdf(m + 4u)), f(rdf(m + 0x38u) + 0.3f)});
            }
            g_rideCar = 0;
        }

        // takes the ghost out of the world
        void removeGhost(Ghost &g)
        {
            if (g.body == Body::Car && g.car)
            {
                if (g.car == g_rideCar)
                    getOut();
                for (Ghost &o : g_ghosts) // whoever rides in it goes first
                    if (o.body == Body::Ride && o.car == g.car)
                        removeGhost(o);
            }
            if (pedOf(g.ped))
                run(kDeleteChar, {i(g.ped)});
            if (g.body != Body::Ride && carOf(g.car))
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
        void makeGhost(int p, Ghost &g, const PlayerState &s, int32_t rideIn, double now)
        {
            const bool car = s.flags & PlayerState::InVehicle;
            if (g.busy || now < g.nextTry || s.flags & PlayerState::Dead || (car && !plainVehicle(s.model)) || (rideIn && !seatFree(carOf(rideIn))))
                return;
            g.nextTry = now + 100.0;
            const int body = kBodies[p];
            run(kRequestModel, {i(body)});
            if (car && !rideIn)
                run(kRequestModel, {i(s.model)});
            // "is it loaded" is the command's condition; not yet: the next try asks again
            makeStep(p, kModelLoaded, {i(body)}, [p, s, car, body, rideIn](Ghost &, const script::Result &r) {
                if (r.cond != 1)
                    return;
                if (rideIn)
                    return makeStep(p, kCreatePassenger, {i(rideIn), i(kPedTypeCivilian), i(body), i(-1), Arg::out()}, [p, rideIn](Ghost &g2, const script::Result &r2) {
                        made(p, g2, r2.out[0].asInt(), Body::Ride);
                        g2.car = rideIn;
                    });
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
                g.gait.now = -1; // whatever comes after the landing is a new task
                g.gait.until = now + 500.0;
            }
            g.inAir = air;
            if (!air && (g.gait.now >= 0 || now >= g.gait.until))
                g.gait.fit(g.ped, s.pos, s.vel, now);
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
                run(kGiveWeapon, {i(g2.ped), i(want), i(30000)});
                run(kSetWeapon, {i(g2.ped), i(want)});
                run(kModelDone, {i(model)});
            });
        }

        // The shots are seen and heard here, whom they hit is for the shooter's own game to say: the copy aims a little over the heads.
        void shootGhost(Ghost &g, const PlayerState &s, Body body, double now)
        {
            const bool fires = s.flags & PlayerState::Firing && g.weapon >= kFirstGun && g.weapon <= kLastGun;
            if (fires)
                g.firedAt = now;
            if (body != Body::Foot && g.leaning && now - g.firedAt > 1200.0)
            {
                g.leaning = false;
                return run(kClearTasks, {i(g.ped)});
            }
            const bool turned = std::fabs(sa_net::Interpolator::wrapAngle(s.aim[0] - g.shotAt[0])) + std::fabs(s.aim[1] - g.shotAt[1]) > 0.3f;
            if (!fires || now < g.nextShot || (g.leaning && !turned)) // the task goes on shooting by itself
                return;
            g.nextShot = now + (body == Body::Foot ? 500.0 : 900.0);
            g.shotAt[0] = s.aim[0], g.shotAt[1] = s.aim[1];
            const float up = std::fmin(1.2f, s.aim[1] + 0.2f), flat = std::cos(up) * kAimAhead, *at = body == Body::Foot ? s.pos : g.drawn;
            const float x = at[0] - std::sin(s.aim[0]) * flat, y = at[1] + std::cos(s.aim[0]) * flat, z = at[2] + 0.6f + std::sin(up) * kAimAhead;
            if (body == Body::Foot)
            {
                run(kShootAt, {i(g.ped), f(x), f(y), f(z), i(700)});
                g.gait.now = -1, g.gait.until = now + 800.0;
                return;
            }
            g.leaning = true;
            run(kDriveBy, {i(g.ped), i(-1), i(-1), f(x), f(y), f(z), f(300.0f), i(8), i(body == Body::Ride), i(100)});
        }

        std::string playerName(int p);

        // ---- players who hurt each other ----
        // Who shoots, hits or runs over a friend's copy does it in this game: the copy stands open to it and gets back its health every frame;
        // what was missing is told to the friend's own game, which decides what it costs (takeHit). Only what this player did counts: the
        // game itself is asked who it was, so this world's traffic, police and falls hurt nobody else.
        constexpr float kOpenHealth = 1000.0f; // more than any one hit takes: the copy must not die before its player does
        void askWhoDidIt(int p, int part)
        {
            Ghost &g = g_ghosts[p];
            const int32_t me = scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ownPed()), it = part ? g.car : g.ped;
            if (g.asking[part] || !me)
                return;
            const uint32_t world = g_world, amount = static_cast<uint32_t>(std::lround(std::fmin(g.lost[part], static_cast<float>(crowd::kCarGone))));
            g.lost[part] = 0, g.asking[part] = true;
            if (!script::call(part ? kCarHurtBy : kCharHurtBy, {i(it), i(me)}, [p, part, it, amount, world](const script::Result &r) {
                    if (world != g_world)
                        return;
                    g_ghosts[p].asking[part] = false;
                    if (!r.ok)
                        return netLog(fmt<256>("who hurt player %d: %s", p, r.error.c_str()));
                    if (r.cond != 1)
                        return;
                    run(part ? kCarHurtForget : kCharHurtForget, {i(it)});
                    sa_net::ModEvent e;
                    e.to = static_cast<uint8_t>(p), e.id = crowd::kEventHit, e.count = 2, e.whole = 3;
                    e.value[part] = amount;
                    std::lock_guard<std::mutex> lock(g_mutex);
                    if (g_session)
                        g_session->sendEvent(e);
                }))
                g.asking[part] = false;
        }
        // before its health is written again; false: it lies dead here although its player lives, nothing is written meanwhile
        bool hurtGhost(int p, Ghost &g, Body body, uint32_t ped, uint32_t car, double now)
        {
            const bool open = g_rules & sa_net::PlayersHurt;
            if (g.open != open)
            {
                const int safe = open ? 0 : 1;
                g.open = open;
                g.wrote[0] = g.wrote[1] = g.lost[0] = g.lost[1] = 0;
                run(kCharProofs, {i(g.ped), i(safe), i(safe), i(safe), i(safe), i(safe)}); // bullets, fire, explosions, collisions, blows
                run(kHeadShots, {i(g.ped), i(safe)}); // off: a head shot would kill the copy at once
                if (body == Body::Car) // never collisions: its place is written every frame, so every touch looks like a crash
                    run(kCarProofs, {i(g.car), i(safe), i(safe), i(safe), i(1), i(safe)});
            }
            if (!open)
                return true;
            const uint32_t healthAt[2] = {ped + n::kPedHealth, body == Body::Car ? car + n::kVehHealth : 0};
            for (int part = 0; part < 2; ++part)
                if (healthAt[part] && g.wrote[part] > 0)
                {
                    const float health = std::fmax(0.0f, rdf(healthAt[part]));
                    if (health < g.wrote[part] - 0.5f)
                    {
                        g.lost[part] = part && health <= 0.0f ? static_cast<float>(crowd::kCarGone) : g.lost[part] + g.wrote[part] - health;
                        g.gait.now = -1, g.gait.until = now + 400.0; // the game's own flinch or fall, then a new walking task
                    }
                }
            if (now >= g.nextHit && (g.lost[0] >= 1.0f || g.lost[1] >= 1.0f))
            {
                g.nextHit = now + 100.0;
                for (int part = 0; part < 2; ++part)
                    if (g.lost[part] >= 1.0f)
                        askWhoDidIt(p, part);
            }
            if (healthAt[1] && g.wrote[1] > 0 && rdf(healthAt[1]) <= 0.0f)
                g.wreck = true; // it has blown up here: its player's game hears of it and says the same
            if (g.wrote[0] > 0 && rdf(healthAt[0]) <= 0.0f)
            {
                if (!g.downAt)
                    g.downAt = now;
                else if (now - g.downAt > 2000.0)
                    removeGhost(g); // its player lives: a new one
                return false;
            }
            g.downAt = 0;
            return !g.wreck;
        }
        // another player's game says it hit this player
        void takeHit(const sa_net::ModEvent &e, const PlayerState &me, const PlayerState &from, double now)
        {
            const uint32_t ped = ownPed();
            if (!(g_rules & sa_net::PlayersHurt) || !ped || e.count != 2 || e.whole != 3 || from.area != me.area || !(rdf(ped + n::kPedHealth) > 0.0f) ||
                std::hypot(from.pos[0] - me.pos[0], from.pos[1] - me.pos[1], from.pos[2] - me.pos[2]) > 300.0f)
                return;
            const uint32_t body = std::min(e.value[0], 1000u), metal = std::min(e.value[1], crowd::kCarGone);
            if ((sa_guest::rd8(ped + a::kPhysProofs) & a::kPhysProofsAll) == a::kPhysProofsAll) // god mode, or the game protects the player now
                return;
            g_hitBy = e.from, g_hitAt = now;
            if (body)
                run(kDamageChar, {i(scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped)), i(static_cast<int32_t>(body)), i(1)}); // 1: the armour first
            const uint32_t car = metal ? vehicleOf(ped) : 0;
            if (!car || me.seat) // a passenger's car is the driver's business
                return;
            if (metal >= crowd::kCarGone)
                run(kExplodeCar, {i(scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, car))});
            else // below 250 the game sets it on fire by itself
                wrf(car + n::kVehHealth, std::fmax(1.0f, rdf(car + n::kVehHealth) - static_cast<float>(metal)));
        }
        // tells everybody when a hit was the last one
        void tellDeath(bool dead, double now)
        {
            if (dead && !g_wasDead && g_hitBy >= 0 && now - g_hitAt < 8000.0)
            {
                sa_net::ModEvent e;
                e.id = crowd::kEventKilled, e.count = 1, e.whole = 1, e.value[0] = static_cast<uint32_t>(g_hitBy);
                std::lock_guard<std::mutex> lock(g_mutex);
                g_session->sendEvent(e);
                trainer::showToast(ui::gametext::trf("{0} got you", {playerName(g_hitBy)}));
            }
            if (dead)
                g_hitBy = -1;
            g_wasDead = dead;
        }

        // the car of player `p` as this game has it: this player's own, or a ghost's; 0: not (yet) here
        int32_t carOfPlayer(int p, int own)
        {
            if (p != own)
                return g_ghosts[p].body == Body::Car && carOf(g_ghosts[p].car) ? g_ghosts[p].car : 0;
            const uint32_t ped = ownPed(), car = ped && !g_rideCar ? vehicleOf(ped) : 0;
            return scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, car);
        }

        // one remote player, one frame; `s` null: not here
        void update(int p, const PlayerState *s, const PlayerState &me, int own, double now)
        {
            Ghost &g = g_ghosts[p];
            if (g.busy) // being made: it is looked at again when the game has answered
                return;
            const float away = s ? std::hypot(s->pos[0] - me.pos[0], s->pos[1] - me.pos[1], s->pos[2] - me.pos[2]) : 0.0f;
            const bool rides = s && s->flags & PlayerState::InVehicle && s->seat > 0;
            const int32_t rideIn = rides ? carOfPlayer(s->ride, own) : 0;
            const Body want = !s || s->area != me.area || away > (g.body == Body::None ? kShowWithin : kHideBeyond) || (rides && !rideIn) ? Body::None
                              : rides                                                                                                    ? Body::Ride
                              : s->flags & PlayerState::InVehicle                                                                        ? Body::Car
                                                                                                                                         : Body::Foot;
            const uint32_t ped = pedOf(g.ped), car = carOf(g.car);
            const bool burnt = want == Body::Car && s->carHealth == 0;
            if (g.wreck && !burnt && g.body == Body::Car && want == Body::Car && car && g.model == s->model)
            {
                // blown up by this player a moment ago: the driver's game has not said so yet
                if (!g.downAt)
                    g.downAt = now;
                if (now - g.downAt < 2000.0)
                    return;
            }
            if (g.wreck && burnt && car && g.model == s->model)
                return; // it lies where it blew up until its driver is somewhere else
            const bool right = g.body == want && (want == Body::None || ped) && (want != Body::Car || (car && g.model == s->model)) && (want != Body::Ride || g.car == rideIn);
            if (!right || g.wreck || (g.dead && s && !(s->flags & PlayerState::Dead)))
                removeGhost(g);
            if (want == Body::None)
                return;
            if (g.body == Body::None)
                return burnt ? void() : makeGhost(p, g, *s, rideIn, now);
            if (burnt && !g.wreck) // whoever rides along gets it as well
            {
                g.wreck = true;
                run(kCarProofs, {i(g.car), i(0), i(0), i(0), i(0), i(0)});
                return run(kExplodeCar, {i(g.car)});
            }
            if (s->flags & PlayerState::Dead)
            {
                if (!g.dead)
                    run(kCharHealth, {i(g.ped), i(0)});
                g.dead = true;
                return; // the game's own fall
            }
            entityPosition(want == Body::Foot ? ped : car, g.drawn);
            if (!hurtGhost(p, g, want, ped, car, now))
                return;
            g.wrote[0] = g.open ? kOpenHealth : std::fmax(1.0f, s->health);
            wrf(ped + n::kPedHealth, g.wrote[0]);
            wrf(ped + n::kPedArmour, g.open ? 0.0f : s->armour);
            holdWeapon(p, g, *s);
            shootGhost(g, *s, want, now);
            if (want == Body::Ride)
                return;
            if (want == Body::Car)
            {
                placeCar(car, s->pos, s->vel, s->quat);
                g.wrote[1] = std::fmax(kCarHealthFloor, s->carHealth);
                wrf(car + n::kVehHealth, g.wrote[1]);
                if (g.colour[0] != s->colour[0] || g.colour[1] != s->colour[1])
                {
                    g.colour[0] = s->colour[0], g.colour[1] = s->colour[1];
                    run(kCarColour, {i(g.car), i(s->colour[0]), i(s->colour[1])});
                }
                return;
            }
            turnPerson(ped, s->heading);
            placeEntity(ped, s->pos, s->vel);
            if (std::hypot(s->vel[0], s->vel[1]) > 0.5f)
                g.facing = s->heading;
            else if (std::fabs(sa_net::Interpolator::wrapAngle(s->heading - g.facing)) > 0.03f && now >= g.turnAgain)
            {
                g.facing = s->heading, g.turnAgain = now + 80.0;
                run(kSetHeading, {i(g.ped), f(s->heading * 180.0f / sa_net::kPi)});
            }
            if (const bool low = s->flags & PlayerState::Crouched; low != g.crouched)
                g.crouched = low, run(kCrouch, {i(g.ped), i(low)});
            animateGhost(g, *s, now);
        }

        // ---- riding along ----
        // into the nearest other player's car as a passenger; "" or why not
        std::string getIn()
        {
            const uint32_t ped = ownPed();
            if (!ped || vehicleOf(ped))
                return "not on foot";
            float at[3], best = kRideWithin;
            entityPosition(ped, at);
            int32_t to = 0;
            for (const Ghost &g : g_ghosts)
                if (const uint32_t car = g.body == Body::Car && !g.busy && !g.wreck ? carOf(g.car) : 0; seatFree(car))
                {
                    float c[3];
                    entityPosition(car, c);
                    const float d = std::hypot(c[0] - at[0], c[1] - at[1], c[2] - at[2]);
                    if (d < best)
                        best = d, to = g.car;
                }
            if (!to)
                return "no player's car with a free seat is near";
            g_rideCar = to;
            g_seatTries = 6, g_seatAgain = 0;
            return {};
        }
        // The button also starts the game's own way to a door, which can undo the seat: again until it holds
        void takeSeat(double now)
        {
            const uint32_t ped = ownPed();
            if (!g_seatTries || !g_rideCar || !ped || now < g_seatAgain || g_triangle) // still held, it would open the door again
                return;
            if (vehicleOf(ped))
            {
                g_seatTries = 0;
                return;
            }
            if (!seatFree(carOf(g_rideCar))) // somebody else was faster
            {
                g_rideCar = 0, g_seatTries = 0;
                return;
            }
            const int32_t me = scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped);
            g_seatAgain = now + 350.0;
            if (--g_seatTries == 0)
            {
                g_rideCar = 0;
                return;
            }
            run(kClearTasks, {i(me)});
            run(kWarpPassenger, {i(me), i(g_rideCar), i(-1)});
        }
        // The nearest vehicle is another player's and has no seat for a passenger (a bicycle, a tank, a full car). The game's own way
        // into it pulls that player's picture off and puts this player on a thing the other game steers; on a bicycle no lock stops it.
        bool nextToFullCar()
        {
            const uint32_t ped = ownPed();
            if (!ped || vehicleOf(ped))
                return false;
            float at[3], best = kRideWithin;
            entityPosition(ped, at);
            uint32_t nearest = 0;
            eachOf(a::kVehPoolPtr, a::kVehPoolStride, [&](uint32_t car, int32_t) {
                float c[3];
                entityPosition(car, c);
                if (const float d = std::hypot(c[0] - at[0], c[1] - at[1], c[2] - at[2]); d < best)
                    best = d, nearest = car;
            });
            for (const Ghost &g : g_ghosts)
                if (nearest && g.body == Body::Car && carOf(g.car) == nearest)
                    return !seatFree(nearest);
            return false;
        }
        void letBe(double now)
        {
            const uint32_t ped = ownPed();
            if (!g_letBe || g_triangle || now < g_letBeAgain) // still held, it would start again
                return;
            --g_letBe, g_letBeAgain = now + 300.0;
            if (ped && !vehicleOf(ped))
                run(kClearTasks, {i(scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped))});
        }
        // Fire or aim in the passenger seat: the task the missions give for it. From there the game does the rest: the sight, the aim, the shots.
        void leanOut(double now)
        {
            const uint32_t ped = ownPed();
            if (!g_rideCar || !ped || vehicleOf(ped) != carOf(g_rideCar))
            {
                g_leanUntil = 0;
                return;
            }
            const auto held = [](uint32_t button) { return sa_guest::rd16(a::kPad0 + button) != 0; };
            const uint32_t slot = static_cast<uint32_t>(sa_guest::rd8(ped + n::kPedWeaponSlot)), weapon = slot < n::kWeaponSlots ? rd32(ped + n::kPedWeapons + slot * n::kWeaponStride) : 0;
            const int32_t me = scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped);
            if (weapon >= kFirstGun && weapon <= kLastGun && (held(n::kPadCircle) || held(n::kPadL1) || held(n::kPadR1)))
            {
                if (!controls::driveByRunning() && now >= g_leanAgain)
                {
                    const camview::View v = camview::readView();
                    g_leanAgain = now + 600.0;
                    float at[3];
                    entityPosition(ped, at);
                    run(kDriveBy, {i(me), i(-1), i(-1), f(at[0] + v.fwd[0] * kAimAhead), f(at[1] + v.fwd[1] * kAimAhead), f(at[2] + 1.0f), f(300.0f), i(8), i(1), i(100)});
                }
                g_leanUntil = now + 4000.0;
            }
            else if (g_leanUntil > 0 && now > g_leanUntil)
            {
                g_leanUntil = 0;
                if (controls::driveByRunning())
                    run(kClearTasks, {i(me)});
            }
        }
        // the game's "enter a car" button: next to another player's car it takes a passenger seat, in one it gets out
        // the press that does neither is the streets' (sa_net_crowd.cpp: a copy of a car becomes this game's own)
        bool rideButton(double now)
        {
            const bool down = sa_guest::rd16(a::kPad0 + n::kPadTriangle) != 0;
            const bool pressed = down && !g_triangle;
            g_triangle = down;
            const uint32_t ped = ownPed();
            if (g_rideCar && ped && vehicleOf(ped) && vehicleOf(ped) != carOf(g_rideCar))
                g_rideCar = 0; // in a car of its own again
            if (g_outAt > 0 && (now > g_outAt || !ped || !vehicleOf(ped)))
            {
                if (g_rideCar && ped && vehicleOf(ped))
                    getOut();
                g_rideCar = 0, g_outAt = 0;
            }
            if (!pressed || !ped)
                return false;
            if (g_rideCar && vehicleOf(ped)) // the game's own way out; a car that does not stop for it is left all the same
                return g_outAt = now + 2500.0, false;
            if (vehicleOf(ped) || getIn().empty())
                return false;
            if (nextToFullCar())
                return g_letBe = 3, g_letBeAgain = 0, false;
            return true;
        }

        // ---- the radar and the map ----
        uint32_t traceOf(const Blip &b)
        {
            const uint32_t h = static_cast<uint32_t>(b.handle), slot = h & 0xFFFFu;
            const uint32_t t = a::kRadarTrace + slot * n::kTraceSize;
            return b.handle >= 0 && slot < n::kTraceCount && sa_guest::rd16(t + n::kTraceCounter) == h >> 16 ? t : 0;
        }
        void showBlip(uint32_t trace, bool on)
        {
            const uint32_t flags = sa_guest::rd8(trace + n::kTraceFlags);
            sa_guest::writeIn<uint8_t>(trainer::guestRam(), trace + n::kTraceFlags, static_cast<uint8_t>(on ? flags | n::kTraceInUse : flags & ~n::kTraceInUse));
        }
        void updateBlip(int p, const PlayerState *s, const PlayerState &me)
        {
            Blip &b = g_blips[p];
            if (b.busy)
                return;
            const uint32_t trace = traceOf(b);
            if (!s)
            {
                if (trace)
                {
                    showBlip(trace, true); // a hidden one cannot be removed
                    run(kRemoveBlip, {i(b.handle)});
                }
                b = {};
                return;
            }
            if (!trace)
            {
                b.busy = true;
                const uint32_t world = g_world;
                const bool queued = script::call(kBlipForCoord, {f(s->pos[0]), f(s->pos[1]), f(s->pos[2]), Arg::out()}, [p, world](const script::Result &r) {
                    if (world != g_world)
                        return;
                    g_blips[p].busy = false;
                    if (!r.ok)
                        return;
                    g_blips[p].handle = r.out[0].asInt();
                    const uint8_t *c = kPlayerColours[p];
                    run(kBlipColour, {i(g_blips[p].handle), i(static_cast<int32_t>(uint32_t{c[0]} << 24 | uint32_t{c[1]} << 16 | uint32_t{c[2]} << 8 | 0xFFu))});
                    run(kBlipDisplay, {i(g_blips[p].handle), i(2)}); // on the radar, no marker in the street
                });
                if (!queued)
                    b.busy = false;
                return;
            }
            writeVec(trace + n::kTracePos, s->pos);
            showBlip(trace, s->area == me.area);
        }

        // ---- no missions while connected ----
        // The game's own switch: while ONMISSION is set the main script starts none and takes its markers off the map.
        uint32_t onMissionVar()
        {
            const uint32_t ofs = rd32(a::kOnMissionOfsVar);
            return ofs >= 8u ? a::kScriptSpace + ofs : 0;
        }
        void lockMissions(bool on)
        {
            const uint32_t var = onMissionVar();
            if (!var)
                return;
            if (on && rd32(var) == 0)
                sa_guest::wr32(var, 1), g_missionLock = true;
            else if (!on && g_missionLock)
                sa_guest::wr32(var, 0), g_missionLock = false;
        }
        // ---- the host's time and weather ----
        void shareClock(bool host, double now)
        {
            static double next = 0;
            static sa_net::Clock c;
            if (now < next)
            {
                if (!host && c.set) // the game picks new weather by itself now and then
                    sa_guest::wr16(a::kOldWeather, c.weather), sa_guest::wr16(a::kNewWeather, c.nextWeather);
                return;
            }
            next = now + 500.0;
            c = {};
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                if (!g_session)
                    return;
                if (host)
                {
                    const int forced = sa_guest::rd16s(a::kForcedWeather);
                    c.set = 1;
                    c.hour = static_cast<uint8_t>(std::min(23, sa_guest::rd8(a::kClockHours)));
                    c.minute = static_cast<uint8_t>(std::min(59, sa_guest::rd8(a::kClockMinutes)));
                    c.weather = static_cast<uint8_t>(std::clamp(forced >= 0 ? forced : sa_guest::rd16s(a::kOldWeather), 0, int{sa_net::kLastWeather}));
                    c.nextWeather = static_cast<uint8_t>(std::clamp(forced >= 0 ? forced : sa_guest::rd16s(a::kNewWeather), 0, int{sa_net::kLastWeather}));
                    return g_session->setClock(c);
                }
                c = g_session->clock();
            }
            if (!c.set)
                return;
            const int here = sa_guest::rd8(a::kClockHours) * 60 + sa_guest::rd8(a::kClockMinutes), there = c.hour * 60 + c.minute;
            const int apart = std::abs(here - there);
            if (std::min(apart, 1440 - apart) > 1)
                run(kSetTime, {i(c.hour), i(c.minute)});
            sa_guest::wr16(a::kOldWeather, c.weather);
            sa_guest::wr16(a::kNewWeather, c.nextWeather);
        }

        void forgetWorld()
        {
            ++g_world;
            for (Ghost &g : g_ghosts)
                g = {}; // they went with the world they stood in
            for (Blip &b : g_blips)
                b = {};
            g_rideCar = 0;
            g_missionLock = false;
            crowd::worldGone();
        }

        // what `net` answers: the clock is the computer's, so two games on one computer can be compared
        std::string report(double now, const PlayerState *me, const bool seen[], const PlayerState others[])
        {
            std::string t = fmt<256>(" t=%.1f", now);
            if (me)
                t += fmt<256>(" me=%s,%.3f,%.3f,%.3f,%.3f,%.2f", me->seat ? "ride" : me->flags & PlayerState::InVehicle ? "car" : "foot", me->pos[0], me->pos[1], me->pos[2], me->heading,
                              std::hypot(me->vel[0], me->vel[1], me->vel[2]));
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            {
                if (!seen[p])
                    continue;
                const Ghost &g = g_ghosts[p];
                const uint32_t e = g.body == Body::Car ? carOf(g.car) : pedOf(g.ped);
                const float(&at)[3] = g.drawn;
                t += fmt<256>(" p%d=%s,%.3f,%.3f,%.3f,%d,%d,%d", p, !e ? "away" : g.body == Body::Car ? "car" : g.body == Body::Ride ? "ride" : "foot", at[0], at[1], at[2], g.gait.now,
                              others[p].weapon, others[p].health);
                t += fmt<128>(" g%d=%d,%d,%d,%d", p, g.ped, g.car, g.weapon, (others[p].flags & PlayerState::Firing ? 1 : 0) + (others[p].flags & PlayerState::Aiming ? 2 : 0));
            }
            t += fmt<64>(" rules=%d", g_rules);
            t += fmt<128>(" time=%02d:%02d weather=%d,%d locked=%d", sa_guest::rd8(a::kClockHours), sa_guest::rd8(a::kClockMinutes), sa_guest::rd16s(a::kOldWeather),
                          sa_guest::rd16s(a::kNewWeather), g_missionLock ? 1 : 0);
            return t + crowd::report();
        }

        std::string playerName(int p)
        {
            const std::string given = g_session ? g_session->name(p) : std::string();
            return given.empty() ? ui::gametext::trf("Player {0}", {std::to_string(p + 1)}) : given;
        }

        void logChanges()
        {
            const sa_net::Phase phase = g_session->phase();
            const bool in = phase == sa_net::Phase::Hosting || phase == sa_net::Phase::Joined;
            if (phase != g_lastPhase)
            {
                if (phase == sa_net::Phase::Joined)
                {
                    netLog(fmt<256>("joined as player %d", g_session->id()));
                    trainer::showToast(ui::gametext::trs("Multiplayer: you are in"));
                    addNews(News::Started, g_session->id());
                }
                else if (phase == sa_net::Phase::Ended)
                {
                    netLog("ended: " + g_session->why());
                    trainer::showToast(ui::gametext::trs("Multiplayer ended") + ": " + ui::gametext::trs(g_session->why()), 6.0f);
                    addNews(News::Ended, -1);
                }
                g_lastPhase = phase;
            }
            const uint8_t players = g_session->players();
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (in && p != g_session->id() && ((players ^ g_lastPlayers) >> p & 1))
                {
                    const bool came = players >> p & 1;
                    netLog(fmt<256>("player %d %s", p, came ? "is here" : "has left"));
                    g_welcome[p] = came ? sa_clock::nowMsF() + 3000.0 : 0.0;
                    if (!came)
                        trainer::showToast(ui::gametext::trf("{0} left", {g_views[p].name.empty() ? playerName(p) : g_views[p].name}));
                    addNews(came ? News::Joined : News::Left, p);
                    if (came)
                    {
                        sa_net::ModEvent map; // does it have the same streets and houses?
                        map.to = static_cast<uint8_t>(p), map.id = crowd::kEventMap, map.count = 1, map.whole = 1;
                        map.value[0] = mapmods::mapSum();
                        g_session->sendEvent(map);
                    }
                }
            g_lastPlayers = players;
            for (int p = 0; p < sa_net::kMaxPlayers; ++p) // the name comes with the first Ping
                if (g_welcome[p] && (!g_session->name(p).empty() || sa_clock::nowMsF() > g_welcome[p]))
                {
                    g_welcome[p] = 0.0;
                    if (in && players >> p & 1)
                        trainer::showToast(ui::gametext::trf("{0} joined", {playerName(p)}));
                }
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
            bool seen[sa_net::kMaxPlayers] = {}, busy = false, enter = false;
            const bool sendable = localPlayer(me);
            int own = -1;
            bool in = false;
            uint8_t players = 0;
            std::vector<sa_net::CrowdPart> parts;
            std::vector<sa_net::ModEvent> events, hits;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                if (!g_session)
                    return;
                g_session->poll(now, sendable ? &me : nullptr);
                g_lastMe = me, g_lastMeGood = sendable;
                logChanges();
                own = g_session->id();
                players = g_session->players();
                in = g_session->phase() == sa_net::Phase::Hosting || g_session->phase() == sa_net::Phase::Joined;
                g_rules = in ? g_session->rules() : uint8_t{0};
                for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                {
                    seen[p] = g_session->remote(p, now, others[p]);
                    PlayerView &v = g_views[p];
                    v.here = in && (players >> p & 1), v.self = p == own;
                    v.name = v.here ? playerName(p) : std::string();
                }
                for (sa_net::CrowdPart c; g_session->takeCrowd(c);)
                    parts.push_back(std::move(c));
                for (sa_net::ModEvent e; g_session->takeEvent(e);)
                    if (e.id == crowd::kEventMap)
                    {
                        if (e.count == 1 && e.value[0] != mapmods::mapSum())
                        {
                            netLog(fmt<256>("player %d has other map mods", e.from));
                            trainer::showToast(ui::gametext::trf("{0} has other map mods: houses and roads can differ", {playerName(e.from)}), 8.0f);
                        }
                    }
                    else if (e.id == crowd::kEventHit)
                        hits.push_back(e);
                    else if (e.id == crowd::kEventKilled)
                    {
                        if (e.count == 1 && e.value[0] < static_cast<uint32_t>(sa_net::kMaxPlayers))
                        {
                            const int by = static_cast<int>(e.value[0]);
                            trainer::showToast(by == own ? ui::gametext::trf("You got {0}", {playerName(e.from)})
                                                         : ui::gametext::trf("{0} got {1}", {playerName(by), playerName(e.from)}));
                        }
                    }
                    else if (e.id < crowd::kOwnEvents)
                        events.push_back(e);
                    else
                        addNews(News::Event, e.from, e);
            }
            trainer::setForbidden(g_rules & sa_net::NoTrainer);
            if (here)
            {
                for (const sa_net::ModEvent &e : hits)
                    if (sendable && seen[e.from])
                        takeHit(e, me, others[e.from], now);
                tellDeath(sendable && me.flags & PlayerState::Dead, now);
                if (!sendable) // in a train: the others are still shown around this player
                    entityPosition(rd32(a::kPlayersPed), me.pos), me.area = static_cast<uint8_t>(rd32(a::kCurrArea));
                if (in)
                    enter = rideButton(now), takeSeat(now), letBe(now), leanOut(now);
                for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                {
                    const PlayerState *s = seen[p] ? &others[p] : nullptr;
                    update(p, s, me, own, now);
                    updateBlip(p, s, me);
                    busy = busy || g_ghosts[p].busy || g_blips[p].busy;
                }
                lockMissions(in);
                if (in)
                    shareClock(own == 0, now);
            }
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            {
                PlayerView &v = g_views[p];
                v.known = v.self ? sendable : seen[p];
                v.state = v.self ? me : others[p];
                const Ghost &g = g_ghosts[p];
                v.ped = pedOf(g.ped) && !g.dead ? g.ped : 0;
                v.vehicle = carOf(g.car) ? g.car : 0;
                if (v.self)
                {
                    const uint32_t ped = ownPed();
                    v.ped = scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped);
                    v.vehicle = ped ? scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, vehicleOf(ped)) : 0;
                }
            }
            std::vector<sa_net::CrowdOne> mine;
            if (here)
            {
                int32_t taken[sa_net::kMaxPlayers * 2];
                for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                    taken[2 * p] = g_ghosts[p].ped, taken[2 * p + 1] = g_ghosts[p].body == Body::Car ? g_ghosts[p].car : 0; // a rider may sit in a car of ours
                crowd::Around around{own, in, me, seen, others, taken, sizeof taken / sizeof *taken, enter, now};
                events = crowd::update(around, parts, events, mine);
            }
            std::lock_guard<std::mutex> lock(g_mutex);
            if (!mine.empty())
                g_session->sendCrowd(mine, now);
            if (here)
                for (const sa_net::ModEvent &e : events)
                    g_session->sendEvent(e);
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            {
                Tag &t = g_tags[p];
                const Ghost &g = g_ghosts[p];
                t = {};
                if (!seen[p] || others[p].area != me.area)
                    continue;
                t.away = std::hypot(others[p].pos[0] - me.pos[0], others[p].pos[1] - me.pos[1], others[p].pos[2] - me.pos[2]);
                t.riding = g.body == Body::Ride ? g.car == carOfPlayer(own, own) : g_rideCar && g.car == g_rideCar;
                t.entity = g.body == Body::Foot ? pedOf(g.ped) : carOf(g.car);
                t.on = t.entity != 0 && !(g.body == Body::Ride && t.riding);
                t.up = g.body == Body::Foot ? 1.1f : g.body == Body::Ride ? 2.1f : 1.6f;
                for (int k = 0; k < 3; ++k)
                    t.at[k] = g.drawn[k];
            }
            g_report = report(now, sendable ? &me : nullptr, seen, others);
            const sa_net::Phase phase = g_session->phase();
            if (!busy && !crowd::copiesLeft() && (phase == sa_net::Phase::Off || phase == sa_net::Phase::Ended))
            {
                g_on = false; // the ghosts are gone: back to one atomic read a frame
                for (PlayerView &v : g_views)
                    v = {};
            }
        }

        // what this player chose for the games they host
        uint8_t savedRules()
        {
            return static_cast<uint8_t>((settings::state("net.trainer") == "0" ? sa_net::NoTrainer : 0) | (settings::state("net.hurt") == "1" ? sa_net::PlayersHurt : 0));
        }
        // "" or why not; any thread
        std::string startSession(bool host, const std::string &where, int players, const std::string &code)
        {
            sa_net::Address at;
            if (!sa_net::parseAddress(where, host, at) && (host || !sa_net::parseAddress(where + ":" + std::to_string(sa_net::kDefaultPort), false, at)))
                return "That is no address. It looks like 192.168.1.20";
            if (!trainer::guestAvailable())
                return "Multiplayer needs the trainer hook (SA_TRAINER=0 switches it off).";
            if (trainer::playerReady() && sa_guest::onMission() && !g_missionLock)
                return "Finish or leave your mission first.";
            std::lock_guard<std::mutex> lock(g_mutex);
            if (!g_session)
                g_session = std::make_unique<sa_net::Session>(g_gameVersion);
            std::string why;
            if (!(host ? g_session->host(at, players, code, why) : g_session->join(at, code, why)))
                return why;
            g_session->setName(ownName());
            g_code = host ? sa_net::cleanCode(code) : std::string();
            g_hostAt = {at.ip, host ? g_session->port() : uint16_t{0}};
            // a game others take part in is not the one the achievements were made for
            achievements::cheatUsed("multiplayer");
            if (host)
                g_session->setRules(savedRules());
            g_lastPhase = g_session->phase();
            g_lastPlayers = 0;
            std::fill(std::begin(g_welcome), std::end(g_welcome), 0.0);
            g_on = true;
            if (host)
                addNews(News::Started, 0);
            netLog(host ? fmt<256>("hosting on UDP port %u for up to %d players", g_session->port(), g_session->maxPlayers()) : std::string("joining"));
            return {};
        }
        void endSession()
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (!g_session)
                return;
            if (g_session->phase() == sa_net::Phase::Hosting || g_session->phase() == sa_net::Phase::Joined)
                addNews(News::Ended, -1);
            g_session->leave();
            g_lastPhase = sa_net::Phase::Off;
            g_lastPlayers = 0;
            std::fill(std::begin(g_welcome), std::end(g_welcome), 0.0);
        }

        void command(const std::string &args, ps2control::Reply reply)
        {
            std::string verb, rest;
            sa_util::splitVerb(args, verb, rest);
            if (verb == "host" || verb == "join")
            {
                std::string where, code;
                sa_util::splitVerb(rest, where, code);
                const std::string why = startSession(verb == "host", where, sa_net::kMaxPlayers, code.empty() ? sa_env::strOr("SA_NET_CODE") : code);
                return reply(why.empty() ? "ok" : "error " + why);
            }
            if (verb == "leave")
                return endSession(), reply("ok");
            if (verb == "rules") // tests, this run only: 1 no trainer, 2 players hurt each other
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                if (!g_session || g_session->phase() != sa_net::Phase::Hosting)
                    return reply("error only the host chooses");
                g_session->setRules(static_cast<uint8_t>(std::atoi(rest.c_str()) & sa_net::AllRules));
                return reply("ok");
            }
            if (verb == "ride" || verb == "out")
            {
                const bool in = verb == "ride";
                trainer::postGuest([in, reply](uint32_t, uint32_t, int) {
                    const trainer::GuestStep done;
                    if (!in)
                        return getOut(), reply("ok"), done;
                    const std::string why = getIn();
                    reply(why.empty() ? "ok" : "error " + why);
                    return done;
                });
                return;
            }
            std::lock_guard<std::mutex> lock(g_mutex);
            if (verb == "link")
            {
                int delay = 0, jitter = 0, loss = 0;
                if (!g_session || std::sscanf(rest.c_str(), "%d %d %d", &delay, &jitter, &loss) != 3)
                    return reply("error usage: net link DELAY_MS JITTER_MS LOSS_PERCENT (in a session)");
                g_session->setTestLink(delay, jitter, loss);
                return reply("ok");
            }
            if (!verb.empty())
                return reply("error usage: net [host [ADDRESS:]PORT | join ADDRESS:PORT | leave | ride | out | rules 0..3 | link DELAY_MS JITTER_MS LOSS_PERCENT]");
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
                                             : startSession(host != nullptr, host ? host : join, sa_env::intClamped("SA_NET_PLAYERS", sa_net::kMaxPlayers, 2, sa_net::kMaxPlayers),
                                                            sa_env::strOr("SA_NET_CODE"));
        if (!why.empty())
            netLog("multiplayer stays off: " + why);
    }

    void keepAlive()
    {
        constexpr double kIdleMs = 250.0;
        const double now = sa_clock::nowMsF();
        if (g_finder && now - g_lastLook > 2000.0) // the page was closed
            g_finder.reset();
        if (!g_on.load(std::memory_order_relaxed) || now - g_lastFrame < kIdleMs)
            return;
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_session)
            return;
        const bool here = trainer::playerReady();
        PlayerState still = g_lastMe; // the pause menu: the others go on seeing this player, and their car keeps the friends who ride along
        std::fill(std::begin(still.vel), std::end(still.vel), 0.0f);
        still.flags = static_cast<uint16_t>((still.flags & ~(PlayerState::Firing | PlayerState::Aiming)) | PlayerState::Paused);
        g_session->poll(now, here && g_lastMeGood ? &still : nullptr);
        if (here)
            for (int p = 0; p < sa_net::kMaxPlayers; ++p) // the dots on the pause menu's map go on
                if (PlayerState s; const uint32_t t = g_session->remote(p, now, s) ? traceOf(g_blips[p]) : 0)
                    writeVec(t + n::kTracePos, s.pos);
        logChanges();
    }

    void beforeSave()
    {
        if (!g_on.load(std::memory_order_relaxed))
            return;
        lockMissions(false);
        for (const Blip &b : g_blips)
            if (const uint32_t t = traceOf(b))
                showBlip(t, false);
    }

    void shutdown()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_on = false;
        g_finder.reset();
        if (g_session)
            g_session->leave();
    }

    // ---- the page ----
    namespace
    {
        // looked up again every two seconds: a hotspot or a VPN may be switched on while the game is open
        void ownAddresses(Status &s)
        {
            static double next = 0;
            static std::vector<sa_net::Network> networks;
            if (g_hostAt.ip)
                return s.addresses.push_back(sa_net::addressText(g_hostAt));
            if (const double now = sa_clock::nowMsF(); now >= next)
                networks = sa_net::ownNetworks(), next = now + 2000.0;
            for (const sa_net::Network &n : networks)
                if (std::vector<std::string> &to = n.vpn ? s.vpnAddresses : s.addresses; to.size() < 4)
                    to.push_back(sa_net::addressText({n.ip, g_hostAt.port}));
        }
    }
    Status status()
    {
        Status s;
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_session)
            return s;
        s.phase = g_session->phase();
        s.id = g_session->id(), s.maxPlayers = g_session->maxPlayers(), s.ping = g_session->pingMs();
        s.why = g_session->why(), s.code = g_code;
        s.rules = g_session->rules();
        if (s.phase == sa_net::Phase::Hosting)
            ownAddresses(s);
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            if (g_session->players() >> p & 1)
            {
                s.people[p].here = true, s.people[p].name = playerName(p);
                if (g_tags[p].away > 0.0f)
                    s.people[p].away = g_tags[p].away;
                s.people[p].riding = g_tags[p].riding;
            }
        return s;
    }
    std::string ownName()
    {
        std::string name = sa_net::playerNameFrom(settings::state("net.name"));
        if (name.empty()) // never typed one, or emptied it: a random one, kept from now on
            settings::setState({{"net.name", name = sa_net::randomName(std::random_device{}())}});
        return name;
    }
    void setOwnName(const std::string &typed)
    {
        settings::setState({{"net.name", sa_net::playerNameFrom(typed)}});
        const std::string name = ownName();
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_session)
            g_session->setName(name);
    }
    std::string hostGame(int players, const std::string &code)
    {
        std::string why;
        for (int p = 0; p < sa_net::kPorts; ++p) // another game on this computer may have the first
            if (why = startSession(true, std::to_string(sa_net::kDefaultPort + p), players, code); why.empty())
                return why;
        return why;
    }
    bool hostAllowsTrainer() { return !(savedRules() & sa_net::NoTrainer); }
    bool hostAllowsHurting() { return savedRules() & sa_net::PlayersHurt; }
    void chooseRules(bool trainerAllowed, bool hurting)
    {
        settings::setState({{"net.trainer", trainerAllowed ? "1" : "0"}, {"net.hurt", hurting ? "1" : "0"}});
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_session && g_session->phase() == sa_net::Phase::Hosting)
            g_session->setRules(savedRules());
    }
    std::string joinGame(const std::string &address, const std::string &code)
    {
        return startSession(false, address, 0, code);
    }
    void leaveGame() { endSession(); }
    std::vector<Found> foundGames()
    {
        const double now = sa_clock::nowMsF();
        g_lastLook = now;
        if (!g_finder)
        {
            g_finder = std::make_unique<sa_net::Finder>(g_gameVersion);
            g_finder->start();
        }
        g_finder->poll(now);
        std::vector<Found> out;
        for (const sa_net::FoundGame &g : g_finder->games())
            out.push_back({sa_net::addressText(g.at), g.name, g.players, g.maxPlayers, g.sameVersion, g.code});
        return out;
    }
    std::string newCode()
    {
        static const char kLetters[] = "23456789ABCDEFGHJKMNPQRSTUVWXYZ"; // no 0 O 1 I L
        std::random_device random;
        std::string c;
        std::uniform_int_distribution<size_t> pick(0, sizeof kLetters - 2);
        while (c.size() < 8)
            c += kLetters[pick(random)];
        return c;
    }
    std::string shownCode(const std::string &code) { return code.size() == 8 ? code.substr(0, 4) + "-" + code.substr(4) : code; }

    void drawNames()
    {
        if (!g_on.load(std::memory_order_relaxed) || sa_clock::nowMsF() - g_lastFrame > 250.0)
            return;
        Tag tags[sa_net::kMaxPlayers];
        std::string names[sa_net::kMaxPlayers];
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if ((tags[p] = g_tags[p]).on)
                    names[p] = playerName(p);
        }
        const camview::View view = overlaysync::shownView();
        const ImGuiViewport *vp = ImGui::GetMainViewport();
        float x0 = 0, y0 = 0, w = 0, h = 0;
        const float aspect = present::displayAspect(true);
        present::fitRect(aspect, aspect, vp->Size.x, vp->Size.y, x0, y0, w, h);
        if (!view.ok || w < 8.0f)
            return;
        const ui::theme::Metrics &m = ui::theme::metrics();
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
        {
            const Tag &t = tags[p];
            if (!t.on)
                continue;
            float at[3], sx = 0, sy = 0;
            if (!overlaysync::shownPosition(t.entity, at))
                std::copy(t.at, t.at + 3, at);
            at[2] += t.up;
            if (!camview::project(view, at, sx, sy) || sx < -0.1f || sx > 1.1f || sy < -0.1f || sy > 1.1f)
                continue;
            const uint8_t *c = kPlayerColours[p];
            const float fade = std::clamp((kShowWithin - t.away) / 60.0f, 0.35f, 1.0f);
            const float size = ui::theme::snap(m.small * 1.3f * std::clamp(1.15f - t.away / 200.0f, 0.8f, 1.1f));
            const std::string text = t.away > 15.0f ? names[p] + fmt<32>("  %.0f m", t.away) : names[p];
            const float tw = ui::theme::font()->CalcTextSizeA(size, 1e9f, 0.0f, text.c_str()).x;
            const ImVec2 to(ui::theme::snap(vp->Pos.x + x0 + sx * w - tw * 0.5f), ui::theme::snap(vp->Pos.y + y0 + sy * h - size));
            ImDrawList *dl = ImGui::GetBackgroundDrawList();
            dl->AddText(ui::theme::font(), size, ImVec2(to.x + m.px, to.y + m.px), ui::theme::withAlpha(IM_COL32(0, 0, 0, 220), fade), text.c_str());
            dl->AddText(ui::theme::font(), size, to, ui::theme::withAlpha(IM_COL32(c[0], c[1], c[2], 255), fade), text.c_str());
        }
    }

    // ---- mods ----
    const PlayerView &playerView(int player)
    {
        static const PlayerView none;
        return player >= 0 && player < sa_net::kMaxPlayers ? g_views[player] : none;
    }
    bool connected() { return ownId() >= 0; }
    int ownId()
    {
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            if (g_views[p].here && g_views[p].self)
                return p;
        return -1;
    }
    bool sendModEvent(const sa_net::ModEvent &e, std::string &why)
    {
        static double room = 60, at = 0; // 30 a second, 60 at once
        const double now = sa_clock::nowMsF();
        room = std::min(60.0, room + (now - at) * 0.03), at = now;
        if (!connected())
            return why = "not connected", false;
        if (room < 1.0)
            return why = "too many messages: 30 a second at most", false;
        room -= 1.0;
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_session || !g_session->sendEvent(e))
            return why = "that player is not here, or a number cannot be sent", false;
        return true;
    }
    std::vector<News> takeNews()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        return std::move(g_news);
    }
}

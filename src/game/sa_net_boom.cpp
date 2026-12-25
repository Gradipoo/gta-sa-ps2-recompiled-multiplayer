// [sa] See sa_net_boom.h.
#include "game/sa_net_boom.h"

#include "game/sa_addr.h"
#include "core/guest/hook.h"
#include "game/sa_net_crowd.h"
#include "game/sa_net_harm.h"
#include "game/sa_net_swing.h"
#include "game/sa_net_world.h"
#include "game/sa_trainer.h"
#include "util/clock.h"
#include "util/strfmt.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <utility>

namespace gtasa::net::boom
{
    using namespace world;
    using namespace sa_net::things;
    using sa_net::ModEvent;
    using sa_str::fmt;

    namespace
    {
        constexpr size_t kMostCopies = 8, kAllCopies = 24; // of one player at a time, and of all together: the game has room for 32, the rest is this player's own
        constexpr float kFromHand = 25.0f, kMostAway = 400.0f, kHearWithin = 300.0f;
        constexpr double kPathEveryMs = 100.0, kAgainMs = 5000.0, kWaitMs = 3000.0, kSilentMs = 17000.0;

        struct Slot // one of the game's 32
        {
            uint32_t thing = 0;  // its address; another one or none: what was known of this slot is over
            uint32_t number = 0; // the thrower's number for it
            int from = -1;       // -1: this player's own
            bool stuck = false;
            Thing on;            // a satchel: what it sticks to, as it was told
            uint32_t entity = 0, model = 0; // this player's own: the same in this game
            float place[3] = {}; // where that was last
            double next = 0;     // when it is told or tried again
            double heard = 0;    // a copy: when its thrower last spoke of it
            double freeAt = 0;   // when what it stuck to was gone
        };
        Slot g_slots[n::kProjectileCount];
        uint32_t g_own = 0, g_nextNumber = 1, g_launch = 0, g_picture = 0;
        uint32_t g_silent = 0; // [sa fork] silent()
        bool g_harmless = false; // the explosion being made is a picture
        harm::Blast g_hurts;     // [sa fork] the players it hurts although it is not one of them who made it, and whether it spares this one (harm::blastFor)
        double g_nextPath = 0;
        std::vector<ModEvent> g_out;
        Budget g_throws[sa_net::kMaxPlayers], g_booms[sa_net::kMaxPlayers];
        struct Late // news of a thing that is not here yet, or that comes again after its end
        {
            int from;
            Say say;
            Thing thing;
            double until;
        };
        std::vector<Late> g_late;
        std::vector<std::pair<float, float>> g_pictureBooms; // the same for the explosions: what they do after their first frame
        std::vector<std::pair<float, float>> g_pictureFires; // where; a real one never starts at exactly the same place
        // [sa fork] the fires on the ground: this game's own by address, and what the others told of theirs. Theirs are lit by a Molotov's explosion
        // that is neither seen nor heard, so they are pictures as any other fire of a thrown thing.
        struct Burning
        {
            Fire at{};
            double since = 0, seen = 0; // since: it has not moved
        };
        std::unordered_map<uint32_t, Burning> g_burning;
        struct Flame
        {
            uint32_t id = 0;
            int from = 0;
            Fire at{};
            double heard = 0, next = 0;
            int tries = 0;
            std::vector<std::pair<float, float>> fires; // as in g_pictureFires: what was lit for it
        };
        constexpr size_t kMostFlames = 24; // the game has room for 60 fires
        std::vector<Flame> g_flames;
        std::vector<std::pair<float, float>> g_putOut;
        uint32_t g_lighting = 0, g_nextFlame = 1; // for which one an explosion is being made
        double g_nextLight = 0, g_putOutAt = 0;
        bool heldAlight(const std::pair<float, float> &fire)
        {
            return std::any_of(g_flames.begin(), g_flames.end(), [&](const Flame &w) { return std::find(w.fires.begin(), w.fires.end(), fire) != w.fires.end(); });
        }
        void noteFire(uint32_t fire)
        {
            Fire at;
            readVec(fire + n::kFirePos, at.data());
            const double now = sa_clock::nowMsF();
            Burning &b = g_burning[fire];
            if (now - b.seen > 500.0 || metresApart(at.data(), b.at.data()) > 0.05f)
                b.since = now;
            b.at = at, b.seen = now;
        }
        PS2Runtime::RecompiledFunction g_add = nullptr, g_explode = nullptr, g_blast = nullptr, g_gas = nullptr, g_startFire = nullptr, g_fireFrame = nullptr, g_burnPeople = nullptr, g_burnCars = nullptr,
                                        g_burnThings = nullptr;

        uint32_t recordOf(uint32_t k) { return n::kProjectiles + k * n::kProjectileSize; }
        uint32_t thingIn(uint32_t k)
        {
            const uint32_t t = sa_guest::rd8(recordOf(k) + n::kProjInUse) ? rd32(n::kProjectileObjects + 4 * k) : 0;
            return sa_guest::inRam(t, 0x178u) ? t : 0;
        }
        bool stillThere(uint32_t k) { return g_slots[k].thing && g_slots[k].thing == thingIn(k); }
        bool isCopy(uint32_t k) { return k < n::kProjectileCount && g_slots[k].from >= 0 && stillThere(k); }
        uint32_t slotAt(uint32_t info) { return info >= n::kProjectiles && info < recordOf(n::kProjectileCount) ? (info - n::kProjectiles) / n::kProjectileSize : n::kProjectileCount; }
        void announce(Say say, const Thing &t)
        {
            ModEvent e = packThing(say, t);
            e.id = crowd::kEventThrown + static_cast<uint32_t>(say);
            g_out.push_back(e);
        }
        void speedOf(uint32_t thing, float out[3])
        {
            readVec(thing + n::kMoveSpeed, out);
            for (int k = 0; k < 3; ++k)
                out[k] *= kSpeedUnit;
        }
        Thing inFlight(uint32_t k, bool satchelToo = true)
        {
            Thing t;
            t.number = g_slots[k].number, t.what = satchelToo ? rd32(recordOf(k)) : 0;
            entityPosition(g_slots[k].thing, t.at), speedOf(g_slots[k].thing, t.speed);
            return t;
        }
        // this player's thing in slot `k`, told to the others the first time it is seen; 0: not this player's
        uint32_t ownNumber(uint32_t k)
        {
            const uint32_t thing = k < n::kProjectileCount ? thingIn(k) : 0;
            if (!thing || isCopy(k))
                return 0;
            if (!stillThere(k))
            {
                const uint32_t by = rd32(recordOf(k) + n::kProjOwner), ride = g_own ? vehicleOf(g_own) : 0; // [sa fork] or the aircraft this player flies
                if (!g_own || (by != g_own && !(by && by == ride && rd32(ride + n::kVehDriver) == g_own)) || !sa_net::things::isThrown(rd32(recordOf(k))))
                    return 0;
                g_slots[k] = {};
                g_slots[k].thing = thing, g_slots[k].number = g_nextNumber;
                g_nextNumber = g_nextNumber + 1 < 1u << 24 ? g_nextNumber + 1 : 1; // 24 bits on the line
                announce(Say::Thrown, inFlight(k));
            }
            return g_slots[k].number;
        }

        void leaveOut(R5900Context *ctx)
        {
            SET_GPR_U32(ctx, 2, 0);
            ctx->pc = getRegU32(ctx, 31);
        }
        PS2_GUEST_CC void addHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == n::kFnAddProjectile && g_launch && getRegU32(ctx, 6) == g_launch)
            {
                g_launch = 0; // a job of the trainer's queue can only give four arguments
                SET_GPR_U32(ctx, 8, 0);
                ctx->f[12] = 1.0f;
            }
            g_add(rdram, ctx, runtime);
        }
        PS2_GUEST_CC void explodeHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc != n::kFnAddExplosion) // it goes on after a pause
                return g_explode(rdram, ctx, runtime);
            if (const uint32_t car = getRegU32(ctx, 4); car && car == g_silent)
            {
                g_silent = 0;
                return leaveOut(ctx);
            }
            const uint32_t from = getRegU32(ctx, 31), at = getRegU32(ctx, 7);
            g_harmless = g_picture && at == g_picture;
            // [sa fork] another player's car, or one of its streets, blows up here because it does over there: what that costs is worked out over
            // there, for everybody. Not when this player did it here just now, or sits in it.
            if (const uint32_t car = getRegU32(ctx, 4), me = rd32(a::kPlayersPed), mine = vehicleOf(me); !g_harmless && car && car != mine && crowd::isCopyCar(car))
                if (const uint32_t who = getRegU32(ctx, 5); !who || (who != me && who != mine))
                {
                    g_harmless = true;
                    SET_GPR_U32(ctx, 5, 0);
                    g_pictureBooms.emplace_back(rdf(at), rdf(at + 4));
                    if (g_pictureBooms.size() > 2 * n::kExplosionCount)
                        g_pictureBooms.erase(g_pictureBooms.begin());
                    return g_explode(rdram, ctx, runtime);
                }
            if (g_harmless)
            {
                g_picture = 0;
                g_pictureBooms.emplace_back(rdf(at), rdf(at + 4));
                if (g_pictureBooms.size() > 2 * n::kExplosionCount)
                    g_pictureBooms.erase(g_pictureBooms.begin());
                SET_GPR_U32(ctx, 8, 0);
                SET_GPR_U32(ctx, 9, g_lighting ? 0 : 1);
                SET_GPR_U32(ctx, 10, g_lighting ? 1 : 0);
                ctx->f[12] = -1.0f;
            }
            else if (from > n::kFnBlowSatchels && from < n::kFnProjectiles) // a thrown thing blows up: which one its caller keeps in a register
            {
                const uint32_t k = from < n::kFnEndProjectile ? slotAt(getRegU32(ctx, 16)) : from < n::kFnNoProjectile ? slotAt(getRegU32(ctx, 17)) : n::kProjectileCount;
                if (isCopy(k))
                    return leaveOut(ctx); // its thrower says when and where
                if (const uint32_t who = getRegU32(ctx, 5); (k < n::kProjectileCount && stillThere(k)) || (who && who == g_own)) // a dead thrower is no longer named
                {
                    Thing t;
                    readVec(at, t.at);
                    t.number = ownNumber(k), t.what = getRegU32(ctx, 6);
                    announce(Say::Boom, t);
                    if (t.number)
                        g_slots[k].number = 0; // said
                }
            }
            else if (const uint32_t who = getRegU32(ctx, 5), ride = g_own ? vehicleOf(g_own) : 0; getRegU32(ctx, 6) == kShell && who && (who == g_own || (who == ride && rd32(ride + n::kVehDriver) == g_own)))
            { // [sa fork] of the tank this player drives
                Thing t;
                readVec(at, t.at), t.what = kShell;
                announce(Say::Boom, t);
            }
            const harm::Blast was = g_hurts; // [sa fork] it may set off another one before it is done
            float place[3];
            readVec(at, place);
            g_hurts = g_harmless ? harm::Blast{} : harm::blastFor(getRegU32(ctx, 4), getRegU32(ctx, 5), place);
            g_explode(rdram, ctx, runtime);
            g_hurts = was;
        }
        PS2_GUEST_CC void blastHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t from = getRegU32(ctx, 31);
            if (ctx->pc == n::kFnBlast && g_harmless && from > n::kFnAddExplosion && from < n::kFnExplosions)
                return leaveOut(ctx);
            if (ctx->pc == n::kFnBlast && (g_hurts.whom || g_hurts.spare) && from > n::kFnAddExplosion && from < n::kFnExplosions) // [sa fork]
            {
                float at[3];
                readVec(getRegU32(ctx, 4), at);
                return harm::blast(g_hurts, at, [&] { g_blast(rdram, ctx, runtime); });
            }
            g_blast(rdram, ctx, runtime);
        }
        PS2_GUEST_CC void gasHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (const uint32_t from = getRegU32(ctx, 31); ctx->pc == n::kFnTearGas && from > n::kFnProjectiles && from < n::kFnProjectiles + 0x1290u && isCopy(slotAt(getRegU32(ctx, 18))))
                return leaveOut(ctx);
            g_gas(rdram, ctx, runtime);
        }
        // is this call made by the frame of an explosion that is a picture?
        bool byPicture(const R5900Context *ctx)
        {
            const uint32_t from = getRegU32(ctx, 31), e = getRegU32(ctx, 19);
            if (from <= n::kFnExplosions || from >= n::kFnExplosions + 0x700u || e < n::kExplosions || e >= n::kExplosions + n::kExplosionCount * n::kExplosionSize || rd32(e + n::kExpOwner))
                return false;
            const std::pair<float, float> at{rdf(e + n::kExpPos), rdf(e + n::kExpPos + 4)};
            return std::find(g_pictureBooms.begin(), g_pictureBooms.end(), at) != g_pictureBooms.end();
        }
        template <uint32_t Fn, PS2Runtime::RecompiledFunction *Original>
        PS2_GUEST_CC void burnHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == Fn && byPicture(ctx))
                return leaveOut(ctx);
            (*Original)(rdram, ctx, runtime);
        }
        PS2_GUEST_CC void startFireHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t from = getRegU32(ctx, 31);
            if (ctx->pc == n::kFnStartFire && g_harmless && from > n::kFnAddExplosion && from < n::kFnExplosions)
            {
                float at[3];
                readVec(getRegU32(ctx, 5), at);
                SET_GPR_U32(ctx, 9, 0); // it does not spread
                g_pictureFires.emplace_back(at[0], at[1]);
                for (Flame &w : g_flames)
                    if (w.id == g_lighting)
                        w.fires.push_back(g_pictureFires.back());
                if (g_pictureFires.size() > 120) // the game has room for 60 fires
                    if (const auto old = std::find_if(g_pictureFires.begin(), g_pictureFires.end(), [](const auto &x) { return !heldAlight(x); }); old != g_pictureFires.end())
                        g_pictureFires.erase(old);
            }
            g_startFire(rdram, ctx, runtime);
        }
        PS2_GUEST_CC void fireFrameHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == n::kFnFireFrame && !g_pictureFires.empty())
            {
                const uint32_t fire = getRegU32(ctx, 4);
                const std::pair<float, float> at{rdf(fire + n::kFirePos), rdf(fire + n::kFirePos + 4)};
                if (const auto it = std::find(g_pictureFires.begin(), g_pictureFires.end(), at); it != g_pictureFires.end())
                {
                    const auto out = std::find(g_putOut.begin(), g_putOut.end(), at); // [sa fork] it is out where it was real
                    if (out == g_putOut.end() ? heldAlight(at) || rd32(a::kTimerMs) < rd32(fire + n::kFireUntil) : false)
                        return leaveOut(ctx); // it burns, and burns nobody
                    if (out != g_putOut.end())
                        g_putOut.erase(out), sa_guest::wr32(fire + n::kFireUntil, 1);
                    g_pictureFires.erase(it);
                    wrf(fire + n::kFirePos + 8, -900.0f); // the game puts it out in this frame
                    return g_fireFrame(rdram, ctx, runtime);
                }
            }
            if (ctx->pc == n::kFnFireFrame)
                noteFire(getRegU32(ctx, 4));
            g_fireFrame(rdram, ctx, runtime);
        }

        uint32_t copyOf(int from, uint32_t number)
        {
            uint32_t k = 0;
            while (k < n::kProjectileCount && !(isCopy(k) && g_slots[k].from == from && g_slots[k].number == number))
                ++k;
            return k;
        }
        void end(uint32_t k)
        {
            if (isCopy(k))
                sa_guest::wr32(recordOf(k) + n::kProjUntil, 1); // its time is over: the game takes it away, and explodeHook keeps it quiet
        }
        // nose forward, the right side level
        void lead(uint32_t thing, const float at[3], const float speed[3])
        {
            const uint32_t m = rd32(thing + n::kEntMatrix);
            const float fast = std::hypot(speed[0], speed[1], speed[2]), flat = std::hypot(speed[0], speed[1]);
            if (!m || fast < 0.5f || flat < 0.01f)
                return;
            const float f[3] = {speed[0] / fast, speed[1] / fast, speed[2] / fast}, r[3] = {speed[1] / flat, -speed[0] / flat, 0};
            const float u[3] = {r[1] * f[2], -r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
            writeVec(m, r), writeVec(m + 0x10u, f), writeVec(m + 0x20u, u), writeVec(m + n::kMatrixPos, at);
            writeVec(thing + n::kMoveSpeed, speed, 1.0f / kSpeedUnit);
        }
        bool over(int from, uint32_t number)
        {
            return std::any_of(g_late.begin(), g_late.end(), [&](const Late &l) { return l.from == from && l.thing.number == number && (l.say == Say::Boom || l.say == Say::Gone); });
        }
        void launch(int from, int32_t handle, const Thing &t, double now)
        {
            trainer::postGuest([=](uint32_t scratch, uint32_t, int stage) {
                trainer::GuestStep s;
                const uint32_t ped = pedOf(handle), place = (scratch + 0x1Fu) & ~0xFu;
                if (stage == 0 && ped && !over(from, t.number) && copyOf(from, t.number) == n::kProjectileCount)
                {
                    const float fast = std::hypot(t.speed[0], t.speed[1], t.speed[2]);
                    const float way[3] = {fast > 0.1f ? t.speed[0] / fast : 0.0f, fast > 0.1f ? t.speed[1] / fast : 1.0f, fast > 0.1f ? t.speed[2] / fast : 0.0f};
                    writeVec(place, t.at), writeVec(place + 0x10u, way);
                    g_launch = place;
                    s.done = false, s.addr = n::kFnAddProjectile, s.a[0] = ped, s.a[1] = t.what, s.a[2] = place, s.a[3] = place + 0x10u;
                }
                else if (stage == 1)
                    for (uint32_t k = 0; k < n::kProjectileCount; ++k)
                        if (const uint32_t thing = thingIn(k); ped && thing && !stillThere(k) && rd32(recordOf(k) + n::kProjOwner) == ped)
                        {
                            g_slots[k] = {};
                            g_slots[k].thing = thing, g_slots[k].number = t.number, g_slots[k].from = from, g_slots[k].heard = now;
                            if (t.what == kRocket || t.what == kSeeker)
                                lead(thing, t.at, t.speed);
                            else
                                writeVec(thing + n::kMoveSpeed, t.speed, 1.0f / kSpeedUnit);
                            if (t.what == kGrenade || t.what == kSatchel)
                                sa_guest::wr32(recordOf(k) + n::kProjUntil, 0); // until its thrower says so
                            if (t.what == kSatchel)
                                sa_guest::wr32(recordOf(k), kGrenade); // this player's detonator blows up every satchel there is, and they stick by themselves: this one is none
                            break;
                        }
                return s;
            });
        }
        // the game's own "this sticks to that"
        void attach(uint32_t k, uint32_t entity, const Thing &on)
        {
            trainer::postGuest([k, entity, on, thing = g_slots[k].thing](uint32_t scratch, uint32_t, int stage) {
                trainer::GuestStep s;
                const uint32_t place = (scratch + 0x1Fu) & ~0xFu, type = sa_guest::rd8(entity + n::kEntType) & n::kEntTypeMask;
                const bool lives = type == n::kEntVehicle ? scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, entity) : scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, entity);
                if (stage || thingIn(k) != thing || rd32(thing + n::kAttachedTo) || !lives || !rd32(entity + n::kEntMatrix))
                    return s;
                writeVec(place, on.at), writeVec(place + 0x10u, on.turn), wrf(place + 0x1Cu, on.turn[3]);
                sa_guest::wr8(thing + n::kEntFlags, static_cast<uint8_t>(sa_guest::rd8(thing + n::kEntFlags) & ~n::kEntCollides));
                s.done = false, s.addr = n::kFnAttach, s.a[0] = thing, s.a[1] = entity, s.a[2] = place, s.a[3] = place + 0x10u;
                return s;
            });
        }
        // one frame of a copy that sticks to something
        void holdCopy(uint32_t k, const Names &names, double now)
        {
            Slot &c = g_slots[k];
            const uint32_t entity = c.on.what == static_cast<uint32_t>(Stuck::World) ? 0 : names.find(c.on), has = rd32(c.thing + n::kAttachedTo);
            if (has && (has == entity || !entity) && c.on.what != static_cast<uint32_t>(Stuck::World))
                return;
            if (has)
                return end(k); // it sits on something else by now: its thrower tells of it again soon
            static const float kStill[3] = {};
            writeVec(c.thing + n::kMoveSpeed, kStill), writeVec(c.thing + n::kTurnSpeed, kStill);
            if (entity && now >= c.next)
                c.next = now + 300.0, attach(k, entity, c.on);
            else if (const uint32_t m = rd32(c.thing + n::kEntMatrix); m && c.on.what == static_cast<uint32_t>(Stuck::World))
            {
                float r[3][3];
                quatToMatrix(c.on.turn, r);
                for (uint32_t row = 0; row < 3; ++row)
                    writeVec(m + 0x10u * row, r[row]);
                writeVec(m + n::kMatrixPos, c.on.at);
                sa_guest::wr8(c.thing + n::kEntFlags, static_cast<uint8_t>(sa_guest::rd8(c.thing + n::kEntFlags) & ~n::kEntCollides));
            }
        }
        // somebody may not know it yet
        void tellAgain(uint32_t k)
        {
            Thing t = inFlight(k);
            std::fill(std::begin(t.speed), std::end(t.speed), 0.0f);
            announce(Say::Thrown, t);
        }
        // one frame of this player's own satchel: what it sticks to is told at once, and again now and then for who comes later
        void watchSatchel(uint32_t k, const Names &names, double now)
        {
            Slot &c = g_slots[k];
            const uint32_t entity = rd32(c.thing + n::kAttachedTo);
            if (!entity)
            {
                if (!c.entity && now >= c.next)
                {
                    if (c.next > 0) // the first time it was told a moment ago
                        tellAgain(k);
                    c.next = now + kAgainMs;
                }
                // A player got into the car or out of it: that car was exchanged for another one here, and the satchel lost its hold.
                if (!c.entity)
                    return;
                if (!c.freeAt)
                    c.freeAt = c.next = now;
                if (now - c.freeAt > kWaitMs)
                    return void(c.entity = 0);
                uint32_t other = 0;
                eachOf(a::kVehPoolPtr, a::kVehPoolStride, [&](uint32_t car, int32_t) {
                    float at[3];
                    if (static_cast<uint32_t>(sa_guest::rd16(car + a::kEntModelIndex)) != c.model || !rd32(car + n::kEntMatrix))
                        return;
                    entityPosition(car, at);
                    if (std::hypot(at[0] - c.place[0], at[1] - c.place[1], at[2] - c.place[2]) < 4.0f)
                        other = car;
                });
                if (other && now >= c.next)
                    c.next = now + 300.0, attach(k, other, c.on);
                return;
            }
            Thing on;
            const uint32_t type = sa_guest::rd8(entity + n::kEntType) & n::kEntTypeMask;
            const bool named = (type == n::kEntVehicle || type == n::kEntPed) && names.of(entity, on);
            c.freeAt = 0;
            if (type == n::kEntVehicle)
            {
                c.entity = entity, c.model = static_cast<uint32_t>(sa_guest::rd16(entity + a::kEntModelIndex));
                entityPosition(entity, c.place);
            }
            if (c.stuck && now < c.next && (!named || (on.what == c.on.what && on.which == c.on.which)))
                return;
            on.number = c.number;
            if (named)
            {
                readVec(c.thing + n::kAttachedAt, on.at), readVec(c.thing + n::kAttachedTurn, on.turn);
                on.turn[3] = rdf(c.thing + n::kAttachedTurn + 12);
            }
            else if (rd32(c.thing + n::kEntMatrix))
                on.what = static_cast<uint32_t>(Stuck::World), on.which = 0, readPose(c.thing, on.at, on.turn);
            else
                return;
            if (c.stuck)
                tellAgain(k);
            c.stuck = true, c.on = on, c.next = now + kAgainMs;
            announce(Say::Stuck, on);
        }
        void showBoom(uint32_t kind, const float at[3], uint32_t flame = 0) // flame: [sa fork] only its fire, for that one
        {
            const float place[3] = {at[0], at[1], at[2]};
            trainer::postGuest([kind, flame, x = place[0], y = place[1], z = place[2]](uint32_t scratch, uint32_t, int stage) {
                trainer::GuestStep s;
                if (stage && flame)
                {
                    g_lighting = 0;
                    for (uint32_t k = 0; k < n::kExplosionCount; ++k) // there are 16 at a time: this one has done all it is for
                        if (const uint32_t e = n::kExplosions + k * n::kExplosionSize; sa_guest::rd8(e + n::kExpInUse) && rd32(e) == kind && !rd32(e + n::kExpOwner) && rdf(e + n::kExpPos) == x && rdf(e + n::kExpPos + 4) == y)
                            sa_guest::wr8(e + n::kExpInUse, 0);
                }
                if (stage)
                    return s;
                g_lighting = flame;
                const float p[3] = {x, y, z};
                g_picture = (scratch + 0x1Fu) & ~0xFu;
                writeVec(g_picture, p);
                s.done = false, s.addr = n::kFnAddExplosion, s.a[0] = s.a[1] = 0, s.a[2] = kind, s.a[3] = g_picture;
                return s;
            });
        }
    }

    // [sa fork] ---- the fires on the ground ----
    namespace
    {
        constexpr double kFiresAgainMs = 2000.0, kFiresForgetMs = 5000.0;
        // nobody's flames: not a burning person's, who carries their own, nor a car's that burns before it blows up
        bool onGround(uint32_t fire, const Fire &at)
        {
            bool is = true;
            eachOf(a::kPedPoolPtr, n::kPedPoolStride, [&](uint32_t ped, int32_t) { is = is && !(rd32(ped + a::byfile::cleoext::kPedFire) == fire && rdf(ped + n::kPedHealth) > 0.0f); });
            eachOf(a::kVehPoolPtr, a::kVehPoolStride, [&](uint32_t car, int32_t) {
                const float health = rdf(car + n::kVehHealth);
                float pos[3];
                if (is && health > 0.0f && health < 250.0f)
                    entityPosition(car, pos), is = metresApart(pos, at.data()) > 4.0f;
            });
            return is;
        }
        void putOut(const Flame &w)
        {
            if (g_putOut.size() < 200)
                g_putOut.insert(g_putOut.end(), w.fires.begin(), w.fires.end()), g_putOutAt = sa_clock::nowMsF();
        }
        void showFlames(const Thrower from[sa_net::kMaxPlayers], const float me[3], double now)
        {
            constexpr float kLightWithin = 120.0f, kSame = 1.5f;
            constexpr double kLightEveryMs = 100.0, kStillMs = 1000.0;
            if (now - g_putOutAt > 1000.0) // somebody had put it out here before
                g_putOut.clear();
            std::erase_if(g_flames, [&](const Flame &w) {
                const bool over = !from[w.from].here || now - w.heard > kFiresForgetMs || metresApart(w.at.data(), me) > kHearWithin;
                if (over)
                    putOut(w);
                return over;
            });
            for (Flame &w : g_flames)
            {
                if (now < g_nextLight && g_nextLight - now < 1000.0)
                    return;
                if (!w.fires.empty() || w.tries >= 3 || now < w.next || metresApart(w.at.data(), me) > kLightWithin)
                    continue;
                w.next = now + kStillMs;
                if (std::any_of(g_pictureFires.begin(), g_pictureFires.end(), [&](const auto &x) { return std::hypot(x.first - w.at[0], x.second - w.at[1]) < kSame; }))
                    continue; // the fire of an explosion that was shown burns there still
                ++w.tries, g_nextLight = now + kLightEveryMs;
                showBoom(1, w.at.data(), w.id); // 1: a Molotov's
            }
        }
    }
    std::vector<uint8_t> tellFires(const std::vector<Fire> &others, double now)
    {
        constexpr double kFastestMs = 300.0, kLiesMs = 150.0;
        constexpr float kTellWithin = 200.0f;
        static std::vector<uint8_t> last{0};
        static double at = 0;
        std::erase_if(g_burning, [now](const auto &x) { return now - x.second.seen > 300.0 || now < x.second.seen - 1000.0; });
        if (now - at < kFastestMs && now >= at)
            return {};
        std::vector<std::pair<float, Fire>> all;
        for (const auto &[fire, b] : g_burning)
        {
            float away = kTellWithin;
            for (const Fire &o : others)
                away = std::min(away, metresApart(o.data(), b.at.data()));
            if (now - b.since > kLiesMs && away < kTellWithin && onGround(fire, b.at))
                all.emplace_back(away, b.at);
        }
        std::vector<Fire> told;
        unpackFires(last, told);
        std::vector<uint8_t> b = packFires(orderFires(std::move(all), told)); // the same ones in the same order: nothing new to say
        if (b == last && (b.size() == 1 || now - at < kFiresAgainMs))
            return {};
        last = b, at = now;
        return b;
    }
    void firesHeard(int from, const std::vector<uint8_t> &body, double now)
    {
        std::vector<Fire> all;
        if (!unpackFires(body, all))
            return;
        for (const Fire &at : all)
            if (const auto it = std::find_if(g_flames.begin(), g_flames.end(), [&](const Flame &w) { return w.from == from && metresApart(w.at.data(), at.data()) < 0.3f; }); it != g_flames.end())
                it->heard = now;
            else if (g_flames.size() < kMostFlames)
                g_flames.push_back({g_nextFlame++, from, at, now, 0, 0, {}});
        std::erase_if(g_flames, [&](const Flame &w) {
            const bool over = w.from == from && w.heard != now;
            if (over)
                putOut(w);
            return over;
        });
    }

    void install(PS2Runtime &runtime)
    {
        core::hook::replace(runtime, n::kFnAddProjectile, &addHook, g_add, "net");
        core::hook::replace(runtime, n::kFnAddExplosion, &explodeHook, g_explode, "net");
        core::hook::replace(runtime, n::kFnBlast, &blastHook, g_blast, "net");
        core::hook::replace(runtime, n::kFnTearGas, &gasHook, g_gas, "net");
        core::hook::replace(runtime, n::kFnStartFire, &startFireHook, g_startFire, "net");
        core::hook::replace(runtime, n::kFnFireFrame, &fireFrameHook, g_fireFrame, "net");
        core::hook::replace(runtime, n::kFnBurnPeople, &burnHook<n::kFnBurnPeople, &g_burnPeople>, g_burnPeople, "net");
        core::hook::replace(runtime, n::kFnBurnCars, &burnHook<n::kFnBurnCars, &g_burnCars>, g_burnCars, "net");
        core::hook::replace(runtime, n::kFnBurnThings, &burnHook<n::kFnBurnThings, &g_burnThings>, g_burnThings, "net");
    }

    std::vector<ModEvent> newsOfOwn(uint32_t ped, const Names &names, double now)
    {
        g_own = ped;
        const bool path = now >= g_nextPath;
        if (path)
            g_nextPath = now + kPathEveryMs;
        for (uint32_t k = 0; k < n::kProjectileCount; ++k)
        {
            if (g_slots[k].thing && !stillThere(k))
            {
                if (g_slots[k].from < 0 && g_slots[k].number)
                {
                    Thing t;
                    t.number = g_slots[k].number;
                    announce(Say::Gone, t);
                }
                g_slots[k] = {};
            }
            if (!ownNumber(k))
                continue;
            const uint32_t type = rd32(recordOf(k));
            if (path && type == kSeeker)
                announce(Say::Path, inFlight(k, false));
            else if (type == kSatchel)
                watchSatchel(k, names, now);
        }
        return std::exchange(g_out, {});
    }

    void showTheirs(const Thrower from[sa_net::kMaxPlayers], const std::vector<ModEvent> &events, const Names &names, const float me[3], double now)
    {
        for (uint32_t k = 0; k < n::kProjectileCount; ++k) // nobody is left to blow it up, or they loaded another game and it is gone there
            if (isCopy(k) && (!from[g_slots[k].from].here || now - g_slots[k].heard > kSilentMs))
                end(k);
        const size_t throwers = static_cast<size_t>(std::count_if(from, from + sa_net::kMaxPlayers, [](const Thrower &t) { return t.here; }));
        const size_t most = std::min(kMostCopies, kAllCopies / std::max<size_t>(throwers, 1)); // three for each of seven
        for (const ModEvent &e : events)
        {
            const Say say = static_cast<Say>(e.id - crowd::kEventThrown);
            Thing t;
            if (e.from >= sa_net::kMaxPlayers || !unpackThing(say, e, t))
                continue;
            const Thrower &who = from[e.from];
            const float away = who.here ? metresApart(t.at, who.pos) : 1e9f, near = metresApart(t.at, me);
            if (say == Say::Thrown)
            {
                if (const uint32_t k = copyOf(e.from, t.number); k < n::kProjectileCount)
                {
                    g_slots[k].heard = now;
                    continue;
                }
                size_t has = 0;
                for (uint32_t k = 0; k < n::kProjectileCount; ++k)
                    has += isCopy(k) && g_slots[k].from == e.from;
                if (who.ped && away < (t.what == kSatchel ? kMostAway : kFromHand) && near < kHearWithin && !over(e.from, t.number) &&
                    has < most && g_throws[e.from].take(now, 8, 4))
                {
                    launch(e.from, who.ped, t, now);
                    if (t.what != kRocket && t.what != kSeeker && t.what != kFlare && std::hypot(t.speed[0], t.speed[1], t.speed[2]) > 0.5f) // [sa fork] not one that lies there already, told of again
                        swing::g_heard[e.from] = {swing::kThrow, now};
                }
                continue;
            }
            if (say == Say::Boom && away < kMostAway && near < kHearWithin && g_booms[e.from].take(now, 16, 6))
                showBoom(t.what, t.at);
            if (t.number && g_late.size() < 256)
                g_late.push_back({e.from, say, t, now + (say == Say::Path ? 300.0 : kWaitMs)});
        }
        for (const Late &l : g_late)
        {
            const uint32_t k = copyOf(l.from, l.thing.number);
            if (k == n::kProjectileCount)
                continue;
            if (l.say == Say::Boom || l.say == Say::Gone)
                end(k);
            else if (l.say == Say::Stuck)
                g_slots[k].stuck = true, g_slots[k].on = l.thing;
            else
                lead(g_slots[k].thing, l.thing.at, l.thing.speed);
        }
        showFlames(from, me, now); // [sa fork]
        // the end of a thing is remembered: what was said of it before may come after it
        std::erase_if(g_late, [&](const Late &l) { return now > l.until || ((l.say == Say::Stuck || l.say == Say::Path) && copyOf(l.from, l.thing.number) != n::kProjectileCount); });
        for (uint32_t k = 0; k < n::kProjectileCount; ++k)
            if (isCopy(k) && g_slots[k].stuck)
                holdCopy(k, names, now);
    }

    void silent(uint32_t car) { g_silent = car; }
    bool anyCopies()
    {
        for (uint32_t k = 0; k < n::kProjectileCount; ++k)
            if (isCopy(k))
                return true;
        return !g_flames.empty() || !g_putOut.empty(); // [sa fork]
    }
    void forgetThings()
    {
        std::fill(std::begin(g_slots), std::end(g_slots), Slot{});
        g_burning.clear(), g_flames.clear(), g_putOut.clear(), g_lighting = 0;
        g_out.clear(), g_late.clear(), g_pictureFires.clear(), g_pictureBooms.clear();
        g_own = g_launch = g_picture = g_silent = 0, g_harmless = false;
    }

    std::string report()
    {
        std::string t;
        for (uint32_t k = 0; k < n::kProjectileCount; ++k)
        {
            const uint32_t info = n::kProjectiles + k * n::kProjectileSize, thing = rd32(n::kProjectileObjects + 4 * k);
            if (!sa_guest::rd8(info + n::kProjInUse) || !sa_guest::inRam(thing, 0x100u))
                continue;
            float at[3], vel[3];
            entityPosition(thing, at), readVec(thing + n::kMoveSpeed, vel);
            t += fmt<192>(" proj%u=%u,%u,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%u", k, rd32(info), rd32(info + n::kProjOwner), at[0], at[1], at[2], vel[0] * kSpeedUnit, vel[1] * kSpeedUnit,
                          vel[2] * kSpeedUnit, thing);
        }
        for (uint32_t k = 0; k < n::kExplosionCount; ++k)
        {
            const uint32_t e = n::kExplosions + k * n::kExplosionSize;
            if (!sa_guest::rd8(e + n::kExpInUse))
                continue;
            float at[3];
            readVec(e + n::kExpPos, at);
            t += fmt<128>(" boom%u=%u,%.2f,%.2f,%.2f,%u", k, rd32(e), at[0], at[1], at[2], rd32(e + n::kExpOwner));
        }
        return t;
    }
}

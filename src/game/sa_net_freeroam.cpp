// [sa] See sa_net_freeroam.h. Everything but freeroamChosen() and cardPrefix() runs on the game thread.
#include "game/sa_net_freeroam.h"

#include "game/sa_coopstory_core.h"
#include "game/sa_achievements.h"
#include "game/sa_addr.h"
#include "core/guest/hook.h"
#include "game/sa_loading.h" // secondsSinceStart
#include "game/sa_net.h"
#include "game/sa_net_world.h"
#include "game/sa_trainer.h"
#include "runtime/ps2_control.h"
#include "ui/gametext.h"
#include "util/clock.h"
#include "util/env.h"
#include "util/strfmt.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>

namespace gtasa::net::freeroam
{
    namespace
    {
        using namespace world;
        using sa_str::fmt;

        // ---- the main script ----
        // Its start-up ends with   $tutorial = 0 / start mission 2 (the opening) / $x = 1   and then goes round its loop for ever. The
        // bytes are looked for, not their place, so a mod's main.scm works when it still has them.
        constexpr uint32_t kMainSize = 200000u; // what the game reads of main.scm into the script space
        constexpr uint32_t kTutorialAt = 3, kLaunchAt = 7, kPatternSize = 18;
        struct Place
        {
            uint32_t launch = 0;   // the command that starts the opening mission
            uint32_t tutorial = 0; // the variable set to 0 before it. The opening mission sets it to 1 at its end and nothing else does
        };
        Place findPlace()
        {
            uint8_t b[kPatternSize];
            for (uint32_t at = a::kScriptSpace; at + kPatternSize <= a::kScriptSpace + kMainSize; ++at)
            {
                if (sa_guest::rd8(at + kLaunchAt + 2) != 0x04 || sa_guest::rd8(at) != 0x04)
                    continue;
                for (uint32_t k = 0; k < kPatternSize; ++k)
                    b[k] = static_cast<uint8_t>(sa_guest::rd8(at + k));
                const bool zero = b[1] == 0x00 && b[2] == 0x02 && b[5] == 0x04 && b[6] == 0x00;                        // SET_VAR_INT $ 0
                const bool launch = b[7] == 0x17 && b[8] == 0x04 && b[10] == 0x02, waits = b[7] == 0x01 && b[8] == 0x00 && b[10] == 0x00;
                const bool one = b[11] == 0x04 && b[12] == 0x00 && b[13] == 0x02 && b[16] == 0x04 && b[17] == 0x01;    // SET_VAR_INT $ 1
                if (zero && (launch || waits) && one)
                    return {at + kLaunchAt, a::kScriptSpace + (b[kTutorialAt] | uint32_t{b[kTutorialAt + 1]} << 8)};
            }
            return {};
        }

        // ---- state ----
        enum class Step { None, Waiting, Ready }; // Waiting: a new world, the player is not in it yet
        Step g_step = Step::None;
        bool g_patched = false; // the main script that runs was found and changed (or a save of it was loaded)
        Place g_place;
        double g_readyAt = 0; // seconds since the program started
        double g_quietUntil = 0;
        bool g_toHost = false; // a guest still has to go to the host
        double g_toHostUntil = 0, g_toHostAgain = 0;
        std::string g_went = "no";

        void freeroamLog(const std::string &text) { std::fprintf(stderr, "[freeroam] %s\n", text.c_str()); }

        PS2Runtime::RecompiledFunction g_startMain = nullptr;
        // CTheScripts::StartTestScript: main.scm has been read, its first thread starts. Only for a new game: a save brings its own threads.
        PS2_GUEST_CC void startMain(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == a::freeroam::kFnStartMainScript)
            {
                g_place = findPlace();
                g_patched = g_place.launch != 0;
                g_step = g_patched ? Step::Waiting : Step::None;
                if (g_patched)
                {
                    static constexpr uint8_t kWait0[4] = {0x01, 0x00, 0x04, 0x00};
                    for (uint32_t k = 0; k < sizeof kWait0; ++k)
                        sa_guest::writeIn(rdram, g_place.launch + k, kWait0[k]);
                    freeroamLog("new game: without the opening mission");
                }
                else
                    freeroamLog("this main.scm has another start: the game begins with its own opening");
            }
            g_startMain(rdram, ctx, runtime);
        }

        // ---- the first moments in a new world ----
        void giveGun(int type, int ammo)
        {
            const int model = trainer::modelOfWeapon(type);
            if (!model)
                return;
            run(kRequestModel, {i(model)});
            run(0x038B, {}); // LOAD_ALL_MODELS_NOW
            script::call(0x01F5, {i(0), Arg::out()}, [type, ammo, model](const script::Result &r) { // GET_PLAYER_CHAR
                if (r.ok)
                    run(kGiveWeapon, {i(r.out[0].asInt()), i(type), i(ammo)});
                run(kModelDone, {i(model)});
            });
        }
        void settleIn()
        {
            constexpr int kStatCities = 181, kPistol = 22, kMicroSmg = 28, kMoney = 5000, kGrove = 1;
            run(0x0629, {i(kStatCities), i(3)}); // SET_INT_STAT: every city is open, and the script opens the save houses and shops of all three
            run(0x076C, {Arg::text("GAN1"), i(kGrove), i(10)}); // SET_ZONE_GANG_STRENGTH: Grove Street's own people, as the opening mission does
            run(0x076C, {Arg::text("GAN2"), i(kGrove), i(10)});
            run(0x09BA, {i(1)});                 // DISPLAY_ZONE_NAMES
            run(0x0109, {i(0), i(kMoney)});      // ADD_SCORE
            giveGun(kPistol, 170);
            giveGun(kMicroSmg, 300);
            run(0x02A3, {i(0)});                 // SWITCH_WIDESCREEN off
            run(0x01B4, {i(0), i(1)});           // SET_PLAYER_CONTROL on
            run(0x0373, {});                     // SET_CAMERA_BEHIND_PLAYER
            run(0x016A, {i(800), i(1)});         // DO_FADE in: the opening mission would have
            g_quietUntil = sa_clock::nowMsF() + 2500.0;
        }

        // ---- a guest goes to the host ----
        // Once, when it has just come in: not while the host is indoors, in the air or at sea (no path near), and not when the guest has
        // gone somewhere by itself.
        void goToHost(double now)
        {
            constexpr double kTryMs = 30000.0;
            constexpr float kNear = 60.0f;
            if (!connected() || ownId() <= 0 || now < g_toHostAgain)
                return;
            if (!g_toHostUntil)
                g_toHostUntil = now + kTryMs;
            if (now > g_toHostUntil)
            {
                g_toHost = false, g_went = "gave up";
                if (const PlayerView &host = playerView(0); host.known) // [sa fork]
                    trainer::showToast(fmt<256>("%s is where you cannot be put now (in a building, perhaps). Later: press their name in the player list", host.name.empty() ? "The host" : host.name.c_str()), 10.0f);
                return;
            }
            const PlayerView &host = playerView(0), &me = playerView(ownId());
            if (!host.known || !me.known || !me.ped)
                return;
            g_toHostAgain = now + 1000.0;
            if (me.state.area || me.state.flags & sa_net::PlayerState::InVehicle || host.state.area)
                return;
            const float *h = host.state.pos;
            if (std::hypot(h[0] - me.state.pos[0], h[1] - me.state.pos[1]) < kNear)
            {
                g_toHost = false, g_went = "near already";
                // everybody begins on the same spot in Grove Street: not inside each other, but side by side (they face along x there)
                for (int32_t o = 0; o < sa_net::kMaxPlayers; ++o)
                    if (const PlayerView &v = playerView(o); o != ownId() && v.known && std::hypot(v.state.pos[0] - me.state.pos[0], v.state.pos[1] - me.state.pos[1]) < 1.0f)
                    {
                        constexpr float kAside[] = {0.0f, 1.6f, -1.6f, 3.2f}; // the fifth and later: a second row
                        run(a::freeroam::kOpSetCharCoordinates, {i(me.ped), f(me.state.pos[0] + (ownId() > 3 ? 1.8f : 0.0f)), f(me.state.pos[1] + kAside[ownId() & 3]), f(me.state.pos[2] - 1.0f)});
                        break;
                    }
                return;
            }
            g_toHostAgain = now + 5000.0;
            placeBeside(me.ped, host.state, [](const std::string &why) {
                if (!why.empty())
                    return freeroamLog(why);
                g_toHost = false, g_went = "yes";
                freeroamLog("the guest goes to the host");
            });
        }

        void frame()
        {
            if (!trainer::playerReady())
                return;
            const double now = sa_clock::nowMsF();
            if (g_step == Step::Waiting)
            {
                // the script sets this variable to 1 in the command after the one that was changed
                const uint32_t passed = a::kScriptSpace + (sa_guest::rd8(g_place.launch + 7) | static_cast<uint32_t>(sa_guest::rd8(g_place.launch + 8)) << 8);
                if (rd32(passed) == 0)
                    return;
                g_step = Step::Ready;
                g_readyAt = loading::secondsSinceStart();
                freeroamLog(fmt<128>("in the world after %.1f s", g_readyAt));
                settleIn();
                trainer::showToast(ui::gametext::trs("Free roam has its own saves. Save in a house, such as CJ's in Grove Street, and go on from there next time."), 12.0f);
            }
            if (now < g_quietUntil)
                run(0x03E6, {}); // CLEAR_HELP: the game's hint about respect, set off by the numbers a new game begins with
            if (g_toHost)
                goToHost(now);
        }
    }

    // [sa fork] The way there: to the next path when the game knows one close by, else right beside `who`. The game only knows the paths around
    // this player and the few areas it was in last, so for somebody far away the next one is often at the other end of the map. The ground there
    // is not loaded either: this player is held still until it is, and is put back where they came from if it never comes.
    namespace
    {
        constexpr uint16_t kFreezeChar = 0x04D7, kNeedGround = 0x04E4, kLoadScene = 0x03CB, kGroundZ = 0x02CE, kCameraBehind = 0x0373;
        struct Going
        {
            int32_t ped = 0; // 0: nobody is on the way
            bool there = false, swims = false, rides = false, busy = false;
            float to[3] = {}, from[3] = {}; // the middle of the body
            float ground = 0;               // the last answer, 0: none
            int frames = 0;
            double since = 0;
            uint32_t number = 0; // an answer for an earlier one counts for nothing
            std::function<void(const std::string &)> done;
        } g_going;

        // lets go; `z`: the feet
        void arrive(const float at[2], float z, const std::string &why)
        {
            run(a::freeroam::kOpSetCharCoordinates, {i(g_going.ped), f(at[0]), f(at[1]), f(z)});
            run(kFreezeChar, {i(g_going.ped), i(0)});
            run(kCameraBehind, {});
            const auto done = std::move(g_going.done);
            g_going = {.number = g_going.number + 1, .done = {}};
            done(why);
        }
    }
    void placeBeside(int32_t ped, const sa_net::PlayerState &who, std::function<void(const std::string &)> done)
    {
        if (g_going.ped)
            return; // asked for twice
        const uint32_t body = pedOf(ped);
        if (!body)
            return done("no player here");
        constexpr float kPathAway = 30.0f, kLevelAway = 10.0f, kAside = 1.5f; // kAside: of the two metres of besideHost()
        const float x = who.pos[0], y = who.pos[1], z = who.pos[2];
        g_going = {.ped = ped, .swims = who.pose() == sa_net::PlayerState::Swimming || who.pose() == sa_net::PlayerState::Diving,
                   .rides = (who.flags & sa_net::PlayerState::InVehicle) != 0, .since = sa_clock::nowMsF(), .number = g_going.number + 1, .done = std::move(done)};
        entityPosition(body, g_going.from);
        run(kNeedGround, {f(x), f(y)});
        run(kLoadScene, {f(x), f(y), f(z)});
        script::call(0x02C0, {f(x + 3.0f), f(y + 3.0f), f(z), Arg::out(), Arg::out(), Arg::out()}, [=, number = g_going.number](const script::Result &r) { // GET_CLOSEST_CHAR_NODE
            Going &g = g_going;
            if (!g.ped || g.number != number)
                return;
            float own[2]; // [sa fork] several may come to the same place
            coopstory::besideHost(ownId(), 0.0f, 0.0f, own[0], own[1]);
            g.to[0] = x + kAside * own[0], g.to[1] = y + kAside * own[1], g.to[2] = z;
            if (r.ok && r.out.size() >= 3 && !g.swims)
                if (const float n[3] = {r.out[0].asFloat(), r.out[1].asFloat(), r.out[2].asFloat()}; std::hypot(n[0] - x, n[1] - y) < kPathAway && std::fabs(n[2] - z) < kLevelAway)
                    g.to[0] = n[0] + 0.5f * own[0], g.to[1] = n[1] + 0.5f * own[1], g.to[2] = n[2] + 1.0f;
            run(kFreezeChar, {i(g.ped), i(1)});
            run(a::freeroam::kOpSetCharCoordinates, {i(g.ped), f(g.to[0]), f(g.to[1]), f(g.to[2] - 1.0f)});
            run(kCameraBehind, {});
            g.there = true, g.since = sa_clock::nowMsF();
        });
    }
    void onTheWay()
    {
        constexpr double kWaitMs = 6000.0;
        constexpr float kSeabed = -1.0f, kSame = 0.6f;
        Going &g = g_going;
        if (!g.ped)
            return;
        const uint32_t body = pedOf(g.ped);
        if (!body) // a save was loaded
            return void(g = {.number = g.number + 1, .done = {}});
        const bool late = sa_clock::nowMsF() - g.since > kWaitMs;
        if (!g.there)
        {
            if (late) // nothing has been moved yet
            {
                const auto done = std::move(g.done);
                g = {.number = g.number + 1, .done = {}};
                done("the game did not answer");
            }
            return;
        }
        ++g.frames;
        if (float at[3]; g.frames > 10)
            if (entityPosition(body, at); std::hypot(at[0] - g.to[0], at[1] - g.to[1]) > 30.0f) // a mission or a scene has put them somewhere else
                return arrive(at, at[2] - 1.0f, "");
        if (g.swims && g.frames > 10)
            return arrive(g.to, g.to[2] - 1.0f, "");
        if (late && g.rides && g.to[2] < 10.0f && !g.ground) // a boat far out: no ground below the sea
            return arrive(g.to, -1.0f, "");
        if (late)
        {
            run(kLoadScene, {f(g.from[0]), f(g.from[1]), f(g.from[2])});
            return arrive(g.from, g.from[2] - 1.0f, "no ground there");
        }
        if (g.busy || g.frames % 5)
            return;
        run(kNeedGround, {f(g.to[0]), f(g.to[1])});
        g.busy = script::call(kGroundZ, {f(g.to[0]), f(g.to[1]), f(g.to[2] + 1.5f), Arg::out()}, [number = g.number](const script::Result &r) {
            Going &g = g_going;
            if (!g.ped || g.number != number)
                return;
            g.busy = false;
            const float z = r.ok && !r.out.empty() ? r.out[0].asFloat() : 0.0f, before = std::exchange(g.ground, std::isfinite(z) && z > -99.0f ? z : 0.0f);
            if (g.ground == 0.0f || before == 0.0f || std::fabs(g.ground - before) > kSame) // twice the same: a place half loaded gives a lower floor first
                return;
            const bool sea = g.ground < kSeabed && g.to[2] - g.ground > 3.0f; // the answer is its bed, the water is at 0
            arrive(g.to, sea ? -1.0f : g.ground, "");
        });
    }

    bool freeroamChosen()
    {
        static const bool on = sa_env::is1("SA_NET_FREEROAM");
        return on;
    }
    const char *cardPrefix() { return freeroamChosen() ? "mc0_freeroam" : "mc0"; }

    void install(PS2Runtime &runtime)
    {
        if (!freeroamChosen())
            return;
        if (!trainer::guestAvailable() || !core::hook::replace(runtime, a::freeroam::kFnStartMainScript, &startMain, g_startMain, "freeroam"))
            return freeroamLog("off: the game starts as always, with the free roam saves");
        g_toHost = true;
        trainer::addFrameCallback(frame);
        achievements::cheatUsed("multiplayer"); // also while nobody has joined yet: this is not the game they were made for
        ps2control::addCommand("freeroam", [](const std::string &, ps2control::Reply reply) {
            static const char *const kStep[] = {"none", "waiting", "ready"};
            reply(fmt<256>("ok step=%s patched=%d seconds=%.1f nostory=%d tohost=%s", kStep[static_cast<int>(g_step)], g_patched ? 1 : 0, g_readyAt, noStory() ? 1 : 0, g_went.c_str()));
        });
    }

    void saveLoaded()
    {
        if (!freeroamChosen())
            return;
        g_place = findPlace();
        g_patched = g_place.launch != 0;
        g_step = Step::None;
        freeroamLog(noStory() ? "a free roam save goes on" : "this save has the story in it: missions are held back while connected");
    }

    bool noStory() { return freeroamChosen() && g_patched && rd32(g_place.tutorial) == 0; }
}

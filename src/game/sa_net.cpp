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
#include "game/sa_coop.h" // [sa fork] playerTwoActive
#include "game/sa_controls.h"
#include "game/sa_mapmods.h"
#include "game/sa_mods.h"
#include "core/guest/hook.h"
#include "game/sa_emotes.h" // [sa fork]
#include "game/sa_net_acts.h"
#include "game/sa_net_calm.h"
#include "game/sa_net_boom.h"
#include "game/sa_net_crowd.h"
#include "game/sa_net_riders.h"
#include "game/sa_net_swing.h"
#include "game/sa_net_flinch.h"
#include "game/sa_net_walk.h"
#include "game/sa_coopstory.h"
#include "game/sa_storyhud.h"
#include "game/sa_storybuild.h"
#include "game/sa_storymarks.h"
#include "game/sa_storyprops.h"
#include "game/sa_storyscene.h"
#include "game/sa_net_lying.h"
#include "game/sa_net_pose.h"
#include "game/sa_net_upon.h"
#include "game/sa_net_legs.h"
#include "game/sa_net_map.h"
#include "game/sa_openmap.h" // [sa fork] the Open map mod
#include "game/sa_net_marks.h"
#include "game/sa_net_modnames.h"
#include "game/sa_net_fight.h"
#include "game/sa_net_freeroam.h"
#include "game/sa_net_cinema.h"
#include "game/sa_net_radio.h"
#include "game/sa_net_harm.h"
#include "game/sa_net_shots.h"
#include "game/sa_net_spray.h"
#include "game/sa_net_moves.h"
#include "game/sa_net_tow.h"
#include "game/sa_net_train.h"
#include "game/sa_net_voice.h"
#include "game/sa_net_watch.h"
#include "game/sa_net_wheels.h"
#include "game/sa_net_world.h"
#include "platform/platform.h"
#include "platform/share.h"
#include "game/sa_newids.h"
#include "game/sa_overlaysync.h"
#include "game/sa_coop_bridge.h" // [sa fork] our co-op mods' bodies over mod events
#include "game/sa_portmap.h" // [sa fork] the router opens the host's port (UPnP, NAT-PMP, PCP)
#include "game/sa_radar.h"
#include "game/sa_trainer.h"
#include "game/sa_wideids.h"
#include "net/finder.h"
#include "net/invite.h"
#include "game/sa_ask_card.h"
#include "net/meet_address.h"
#include "render/presenter.h"
#include "runtime/gs/gs_hw.h"
#include "runtime/ps2_control.h"
#include "settings/settings.h"
#include "ui/gametext.h"
#include "game/sa_multiplayer_page.h"
#include "ui/theme.h"
#include "util/clock.h"
#include "util/crc32.h"
#include "util/env.h"
#include "util/file_io.h"
#include "util/str.h"
#include "util/strfmt.h"

#include "imgui.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <ctime>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <random>
#include <thread>
#include <utility>

namespace gtasa::net
{
    namespace
    {
        using namespace world;
        using sa_net::PlayerState;
        using sa_str::fmt;

        constexpr float kOverHead = 0.42f; // metres from the head's joint to the name
        constexpr float kShowWithin = 200.0f, kHideBeyond = 230.0f; // metres: further away this game has no ground loaded
        // each player's colour, red, green, blue: the name over the head and the mark on the map (the game's own list has a green that the map's
        // parks swallow and no purple; a number past the list is a colour itself). White, green, purple, yellow, light blue, orange, red, blue: no two
        // are closer than 41 in CIE Lab
        constexpr uint8_t kPlayerColours[][3] = {{240, 240, 240}, {122, 206, 110}, {196, 140, 232}, {240, 214, 96}, {70, 215, 240}, {255, 145, 30}, {235, 60, 70}, {60, 110, 255}};
        static_assert(std::size(kPlayerColours) == sa_net::kMaxPlayers, "a colour for everybody");
        std::atomic<int32_t> g_teamColour[sa_net::kMaxPlayers]{}; // setNameColour: 0xRRGGBB + 1, 0: the player's own
        std::array<uint8_t, 3> colourOf(int p)
        {
            const size_t k = static_cast<size_t>(p) % std::size(kPlayerColours);
            if (const int32_t t = g_teamColour[k].load(std::memory_order_relaxed))
                return {static_cast<uint8_t>((t - 1) >> 16), static_cast<uint8_t>((t - 1) >> 8), static_cast<uint8_t>(t - 1)};
            return {kPlayerColours[k][0], kPlayerColours[k][1], kPlayerColours[k][2]};
        }
        using shots::kFirstGun, shots::kLastGun;
        constexpr float kAimAhead = 22.0f; // metres: the game drops a drive-by at something beyond the weapon's range
        constexpr float kRideWithin = 6.0f; // metres from the car's middle

        enum class Body { None, Foot, Car, Ride }; // Ride: a passenger, in this player's car or another ghost's
        struct Ghost
        {
            Body body = Body::None;
            bool busy = false; // being made: the game's answers are still to come
            int32_t ped = 0, car = 0; // Ride: the car it sits in, which is not its own
            uint16_t model = 0;                  // the car's
            uint8_t seat = 0;                    // Car: where the player sits in it, 0: at the wheel
            int skin = 0;                        // the person's model
            uint8_t colour[2] = {}, extra[2] = {}, weapon = 0;
            int weaponWanted = -1;               // its model is being loaded
            Gait gait;
            double nextTry = 0, nextShot = 0, armAgain = 0, aimNext = 0, aimAgain = 0;
            bool aims = false; // it holds the gun up, or leans out with it
            float shotAt[2] = {};                // the aim of the last shooting task
            legs::Stride stride;                 // its steps with the gun up
            double firedAt = 0;
            bool leaning = false;
            float facing = 9.0f; // the way its picture shows (9: not known)
            double turnAgain = 0;
            bool inAir = false, dead = false, crouched = false;
            bool lies = false, burns = false; // [sa fork] PlayerState::How
            flinch::Lying lying;
            double fellAt = 0; // [sa fork] calm::standUp
            int32_t flames = 0; // the effect, 0: none
            double burnAgain = 0, layAgain = 0;
            pose::Shown posed; // [sa fork]
            acts::Shown act;
            walk::Shown walks;
            spray::Stream stream;
            bool two = false; // it was told to carry two guns
            bool unseen = false; // [sa fork] the host's, while an actor plays CJ in their cutscene here
            bool thin = false; // nothing touches it: the own player stands inside it
            bool wreck = false; // its car has exploded
            bool through = true; // nothing between it and this player touches or hurts: one of them has finished a race, or they were in one another when that ended (or it was made)
            // "players can hurt each other": what it loses here goes to its own game (hurtGhost)
            bool open = false;                   // it can be hurt
            float wrote[2] = {}, lost[2] = {};   // the person, the car
            bool asking[2] = {};
            double nextHit = 0, downAt = 0;
            double satAt = 0; // Ride: when it was put into its seat
            touch::Soft soft;
            touch::Passing passing;
            float drawn[3] = {}; // where it stood when the last picture was made: after the game's own physics moved it
        };
        struct Blip
        {
            int32_t handle = -1;
            bool busy = false;
            uint32_t colour = 0; // as the game has it
            float door[3] = {};  // [sa fork] where they were last outside: their dot stays there while they are in a building
            bool doorKnown = false;
        };

        std::mutex g_mutex; // the session, the finder and the copies below: the game thread, the main thread and the control command
        std::atomic<bool> g_on{false};
        sa_net::Standing g_standing; // [sa fork] what came in the pause menu (under g_mutex)
        std::atomic<double> g_lastLoop{0.0};      // when one of the game's two loops last served the session
        std::atomic<double> g_awayUntil{0.0};     // tests (`net away`): until then both loops stand, as on a phone with another app in front
        std::atomic<bool> g_keeping{false};
        std::atomic<double> g_lastFrame{0.0}; // when the game last made a frame: none come in the pause menu and while it loads
        uint32_t g_gameVersion = 0;
        std::string g_version;
        uint32_t g_modSum = 0; // modSum() as this session began (under g_mutex)
        struct Planned // SA_NET_WAIT: what startWhenReady() starts; main thread
        {
            bool host = false;
            std::string where, code;
            int players = 0;
        };
        Planned g_planned;
        std::atomic<bool> g_waiting{false};
        std::atomic<double> g_lastGameFrame{0.0}; // while it waits
        std::unique_ptr<sa_net::Session> g_session;
        sa_net::Meet g_meet;           // g_mutex
        bool g_meetAsked = false;      // g_mutex: started from outside (SA_NET_JOIN=meet): the page opens when the game is found
        sa_net::Meeting g_meetEnd = sa_net::Meeting::Off; // g_mutex: NoWay when a guest's search ended like that
        std::atomic<bool> g_meetOn{false};
        std::string g_lookedUp; // g_mutex: the code of the guest's search
        void serveMeeting(double now);
        void tellVotes();
        void serveCode(double now);
        void tellAsking();
        void tellWaiting();
        struct Condition // how another player really is: the health of their copy here is not theirs (hurtGhost)
        {
            uint32_t ped = 0; // the copy, 0: none
            float health = 0, full = 0, armour = 0;
        };
        std::mutex g_conditionMutex; // held for a moment only: the overlays ask for every person they look at
        Condition g_conditions[sa_net::kMaxPlayers];
        const char *g_voteNote = ""; // with g_mutex
        double g_voteNoteUntil = 0;
        std::unique_ptr<sa_net::Finder> g_finder;
        sa_net::ReachCheck g_reach; // main thread, as the three below: the page's check, or the one for a guest who finds nobody
        sa_net::ReachResult g_noWay;
        double g_reachAt = 0;
        // [sa fork] Joining from a mission: it ends once the host has let this player in, not before, so a host who does not answer costs nothing.
        std::atomic<bool> g_leaveMission{false}; // this join may end it; not when the line was lost and a mission was begun meanwhile
        std::atomic<bool> g_missionHolds{false}; // a mission runs and the host is not asked now
        std::atomic<int> g_joins{0}; // counts the sessions a guest has begun
        double g_lastLook = 0; // when the page last asked for the games
        std::string g_code;    // the host's
        std::string g_hostName;     // a guest: whose game, "": not known
        sa_net::Address g_hostAt; // the host's: the one address it listens on, or ip 0 for every network
        // [sa fork] what the router opened for the host (game/sa_portmap.h): its internet address, "" / ip 0 until it answered; the line for
        // the page; a number that tells an answer for an earlier game apart (under g_mutex)
        sa_net::Address g_publicAt;
        std::string g_routerNote;
        unsigned g_mapGen = 0;
        bool g_mapped = false, g_routerAsked = false; // asked: its answer is still to come
        // [sa fork] asks the router for the port in the background (a few seconds at most); g_mutex held. SA_NET_NO_PORTMAP=1: tests on one computer
        void openRouterPort(uint16_t port)
        {
            const unsigned gen = ++g_mapGen;
            g_publicAt = {}, g_routerNote.clear(), g_routerAsked = false;
            if (sa_env::is1("SA_NET_NO_PORTMAP"))
            {
                g_routerNote = "The router was not asked (SA_NET_NO_PORTMAP=1).";
                return;
            }
            g_mapped = g_routerAsked = true;
            g_routerNote = "Asking your router to open the port...";
            std::thread([port, gen] {
                gtasa::portmap::Mapping m;
                char err[160] = {};
                const bool ok = gtasa::portmap::openUdp(port, &m, err, sizeof err);
                sa_net::Address pub;
                const bool parsed = ok && sa_net::parseAddress(std::string(m.publicIp) + ":" + std::to_string(m.publicPort), false, pub);
                std::lock_guard<std::mutex> lock(g_mutex);
                if (gen != g_mapGen)
                    return;
                g_routerAsked = false;
                if (parsed)
                    g_publicAt = pub, g_routerNote = std::string("Your router opened the port (") + m.method + "): friends in other homes can join with your join code.";
                else
                    g_routerNote = std::string(ok ? "The router gave an address that is not one." : err) + " Friends on your network can still join; over the internet, turn on UPnP in the router or use a VPN such as Tailscale.";
                std::fprintf(stderr, "[sa-net] router: %s\n", g_routerNote.c_str());
            }).detach();
        }
        // g_mutex held
        void closeRouterPort()
        {
            ++g_mapGen;
            g_publicAt = {}, g_routerNote.clear(), g_routerAsked = false;
            if (g_mapped)
                std::thread([] { // the router's answer can take a moment
                    std::fprintf(stderr, "[sa-net] router: closing the port\n");
                    gtasa::portmap::closeUdp();
                    std::fprintf(stderr, "[sa-net] router: port closed (or it closes itself within the hour)\n");
                }).detach();
            g_mapped = false;
        }
        sa_net::Phase g_lastPhase = sa_net::Phase::Off;
        uint8_t g_lastPlayers = 0;
        double g_welcome[sa_net::kMaxPlayers] = {}; // who just came: until when their name is waited for
        FILE *g_trace = nullptr; // tests (`net trace FILE`): every frame's g_report (under g_mutex)
        std::string g_report; // `net`'s answer: this player and the ghosts, made once a frame
        std::vector<News> g_news;
        struct Tag // a name over a head
        {
            bool on = false;
            uint32_t entity = 0; // the person, or the car it sits in
            float at[3] = {}, up = 0, away = 0;
            bool riding = false, foot = false;
            float health = 1; // [sa fork] of all they can have
            const char *is = ""; // [sa fork] in English: dead, paused, wanted
        };
        Tag g_tags[sa_net::kMaxPlayers];
        bool g_tagNames = true;

        // game thread only
        std::vector<sa_net::ModEvent> g_pushes; // to send this frame
        double g_answerMs[sa_net::kMaxPlayers] = {}, g_lateMs[sa_net::kMaxPlayers] = {}; // there and back; how far in the past they are shown
        Ghost g_ghosts[sa_net::kMaxPlayers];
        sa_net::things::Budget g_shotsOf[sa_net::kMaxPlayers], g_noticesOf[sa_net::kMaxPlayers], g_harmOf[sa_net::kMaxPlayers]; // a changed game sends any number of them
        Blip g_blips[sa_net::kMaxPlayers];
        Blip g_flags[sa_net::kMaxPlayers]; // [sa fork] the others' markers on the map (sa_net_marks.h)
        PlayerView g_views[sa_net::kMaxPlayers];
        uint32_t g_world = 0; // +1 when a game ends or another is loaded: what is asked for before is not ours any more
        std::atomic<bool> g_hadPlayer{false};
        PlayerState g_lastMe;                  // what the others were told last, for the time in the pause menu (under g_mutex)
        bool g_lastMeGood = false;
        bool g_triangle = false;
        int32_t g_myLast = 0;                  // the car this player drove last
        int32_t g_left[sa_net::kMaxPlayers] = {}; // the car that player got out of while somebody rides along (leaveCar)
        int32_t g_rideCar = 0;                 // this player sits in this ghost's car
        int g_seatTries = 0, g_seatWanted = -1; // -1: any
        double g_seatAgain = 0, g_outAt = 0, g_letBeAgain = 0;
        double g_outStill = 0; // [sa fork] on the way out: when a step of it was last seen
        double g_outSince = -1e9; // [sa fork] out of a car this player rode in
        bool justOut(double now) { return now - g_outSince < 1000.0; }
        unsigned g_calledOff = 0;               // how often letBe has called off the game's own way into another player's car (`net`)
        double g_overfullSince = 0;             // more people say they sit in this car than it has seats
        PlayerState g_told[sa_net::kMaxPlayers]; // the others, as of this frame
        bool g_toldGood[sa_net::kMaxPlayers] = {};
        // Somebody is being put into a seat: the game has been asked and has not done it yet. One at a time for each car. By player, the last one: this player
        struct Seating
        {
            int32_t car = 0;
            double until = 0;
        };
        Seating g_seating[sa_net::kMaxPlayers + 1];
        constexpr int kMe = sa_net::kMaxPlayers;
        double g_leanUntil = 0, g_leanAgain = 0; // it leans out of it with a gun
        bool g_leanAimed = false;                // with the aim button
        bool g_mapOpen = false;                  // the host's "Whole map open"
        bool g_modInRules = false;               // [sa fork] hostRules() last had the Open map mod on (g_mutex)
        uint8_t hostRules();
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
        // which seats of this player's own car the game's people have (a friend from the street, a pedestrian): bit n = passenger seat n + 1
        uint8_t takenSeats(uint32_t car)
        {
            uint8_t taken = 0;
            for (uint32_t k = 0; k < std::min(8u, static_cast<uint32_t>(sa_guest::rd8(car + n::kVehMaxPassengers))); ++k)
                if (const uint32_t who = rd32(car + n::kVehPassengers + 4 * k); who && std::none_of(std::begin(g_ghosts), std::end(g_ghosts), [who](const Ghost &g) { return pedOf(g.ped) == who; }))
                    taken = static_cast<uint8_t>(taken | 1u << k);
            return taken;
        }
        bool localPlayer(PlayerState &s)
        {
            const uint32_t ped = ownPed();
            if (!ped)
                return false;
            s = {};
            s.id = static_cast<uint8_t>(std::max(0, g_session->id()));
            s.area = static_cast<uint8_t>(rd32(a::kCurrArea)), s.follows = crowd::follows();
            const float health = rdf(ped + n::kPedHealth), armour = rdf(ped + n::kPedArmour);
            if (const int skin = static_cast<int>(sa_guest::rd16(ped + a::kEntModelIndex)); knownPerson(skin))
                s.skin = static_cast<uint16_t>(skin); // a mod's new person: the others may not have it, they see CJ
            s.health = static_cast<uint8_t>(std::fmax(0.0f, std::fmin(255.0f, std::ceil(health))));
            s.armour = static_cast<uint8_t>(std::fmax(0.0f, std::fmin(255.0f, armour)));
            s.fullHealth = static_cast<uint8_t>(std::fmax(0.0f, std::fmin(255.0f, rdf(ped + n::kPedMaxHealth))));
            const uint32_t flags = rd32(ped + n::kPedFlags), slot = static_cast<uint32_t>(sa_guest::rd8(ped + n::kPedWeaponSlot));
            const uint32_t held = ped + n::kPedWeapons + slot * n::kWeaponStride;
            const uint32_t weapon = slot < n::kWeaponSlots ? rd32(held) : 0;
            s.weapon = weapon <= sa_net::kLastWeapon ? static_cast<uint8_t>(weapon) : 0;
            if (spray::ownTwo(s.weapon)) // [sa fork]
                s.how |= PlayerState::TwoGuns;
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
                if (controls::driveByRunning() || (!vehicleOf(ped) && shots::canAim(s.weapon) && (taskOf(ped, a::kUseGunVtbl) || (s.weapon > kLastGun && sa_guest::rd16(a::kPad0 + n::kPadR1))))) // [sa fork] through a scope the game runs no such task
                    s.flags |= PlayerState::Aiming;
            }
            // the way up takes a moment, and the game says "crouched" until it is done: the others' copy of this player begins with the button
            static double upUntil = 0;
            static bool stick = false;
            const bool stickNow = sa_guest::rd16(a::kPad0 + n::kPadL3) != 0;
            if (stickNow && !stick && flags & n::kPedCrouched)
                upUntil = sa_clock::nowMsF() + 600.0;
            stick = stickNow;
            if (flags & n::kPedCrouched && sa_clock::nowMsF() > upUntil)
                s.flags |= PlayerState::Crouched;
            if (!(health > 0.0f))
                s.flags |= PlayerState::Dead;
            { // [sa fork] shared police: a wanted player's game makes the streets near them, so its police reach everyone as copies
                namespace pop = ::gtasa::addr::worldrender::population;
                const uint32_t data = sa_guest::rd32(ped + pop::kPedPlayerData), wanted = data ? sa_guest::rd32(data) : 0u;
                if (wanted && sa_guest::inSpan(wanted + pop::kWantedStars, 4) && sa_guest::rd32(wanted + pop::kWantedStars) > 0)
                    s.flags |= PlayerState::Wanted;
            }
            if (freeroam::noStory() && sa_guest::onMission()) // [sa fork]
                s.how |= PlayerState::Job;
            if (coopstory::inScene()) // [sa fork] a cutscene makes no traffic: the friends who walk around meanwhile have their own
                s.flags |= PlayerState::NoStreets;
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
            const bool beside = acts::steppedOut(ped); // [sa fork] on the way out, beside the door: the others see that from here on
            if (const uint32_t car = beside ? 0 : vehicleOf(ped))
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
                extrasOf(car, s.extra);
                if (rd32(car + n::kVehDriver) == ped)
                {
                    s.radio = radio::station(), s.taken = takenSeats(car);
                    g_myLast = scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, car);
                    s.steer(rdf(car + n::kVehSteer));
                    if (rdf(car + n::kVehBrake) > kBrakes)
                        s.flags |= PlayerState::Braking;
                }
                cinema::tell(rd32(car + n::kVehDriver) == ped && std::any_of(std::begin(g_ghosts), std::end(g_ghosts), [car](const Ghost &g) { return g.body == Body::Ride && carOf(g.car) == car; }) ? car : 0, s); // [sa fork]
                float pos[3];
                readPose(car, pos, s.quat);
                if (g_rideCar && carOf(g_rideCar) == car)
                    for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                        if ((g_ghosts[p].body == Body::Car && g_ghosts[p].car == g_rideCar) || g_left[p] == g_rideCar)
                            s.seat = 1, s.ride = static_cast<uint8_t>(p);
                if (!s.seat && rd32(car + n::kVehDriver) != ped) // beside somebody of this game's, or nobody drives any more
                    s.seat = 1, s.ride = s.id, s.taken = takenSeats(car);
                for (uint32_t k = 0; k < 8 && s.seat; ++k)
                    if (rd32(car + n::kVehPassengers + 4 * k) == ped)
                        s.seat = static_cast<uint8_t>(k + 1);
            }
            else
            {
                cinema::tell(0, s); // [sa fork]
                bool way = beside, out;
                if (!(flags & n::kPedOnGround) && (way || (acts::rideStep(ped, way, out), !way)))
                    s.flags |= PlayerState::InAir;
                if (const uint32_t fall = taskOf(ped, a::kFallAndGetUpVtbl), part = fall ? rd32(fall + a::kTaskChild) : 0; sa_guest::inRam(part, 4) && rd32(part) == a::kFallVtbl)
                    s.how |= PlayerState::Lying, s.flags &= ~PlayerState::InAir;
                if (const uint8_t is = s.health ? pose::own(ped) : 0)
                    s.how = static_cast<uint8_t>((s.how & ~PlayerState::Lying) | is << 2), s.flags &= ~PlayerState::InAir;
                if (rd32(ped + a::byfile::cleoext::kPedFire) && s.health)
                    s.how |= PlayerState::OnFire;
            }
            entityPosition(of, s.pos);
            readVec(of + n::kMoveSpeed, s.vel);
            for (float &v : s.vel)
                v *= kSpeedUnit;
            if (of == ped && !(s.flags & PlayerState::Dead))
                upon::tell(ped, s, sa_clock::nowMsF(), [](uint32_t under) {
                    for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                        if (const int32_t car = g_ghosts[p].body == Body::Car ? g_ghosts[p].car : g_left[p]; car && carOf(car) == under)
                            return p;
                    return -1;
                });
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
        // The seats of player `driver`'s car that are taken, as everybody's own game tells it, this player left out. `count`: how many sit there, two can name the same seat for a moment.
        uint8_t saidTaken(int driver, int &count)
        {
            uint8_t taken = g_told[driver].taken;
            count = 0;
            for (int k = 0; k < 8; ++k)
                count += taken >> k & 1;
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (const PlayerState &s = g_told[p]; g_toldGood[p] && p != driver && s.flags & PlayerState::InVehicle && s.seat && s.ride == driver)
                    taken = static_cast<uint8_t>(taken | 1u << (s.seat - 1)), ++count;
            return taken;
        }
        // [sa fork] In the host's mission the seat beside the driver is left to the mission's people as long as another one is free.
        // the free seat of player `driver`'s car to sit down in (0..7), -1: full. The copies can be a moment behind what the others say: both must agree.
        int freeSeat(int driver, int wanted = -1)
        {
            const uint32_t car = g_ghosts[driver].body == Body::Car ? carOf(g_ghosts[driver].car) : 0;
            const int seats = car ? std::min(8, sa_guest::rd8(car + n::kVehMaxPassengers)) : 0;
            int count = 0, empty = -1;
            const uint8_t taken = saidTaken(driver, count);
            if (count >= seats)
                return -1;
            for (int k = seats - 1; k >= 0; --k)
                if (k == 0 && wanted != 0 && empty > 0 && !(taken >> empty & 1) && coopstory::followsMission())
                    break;
                else if (!rd32(car + n::kVehPassengers + 4u * static_cast<uint32_t>(k)))
                    if (empty < 0 || k == wanted || (empty != wanted && !(taken >> k & 1)))
                        empty = k;
            return empty;
        }
        bool seatingAnother(int who, int32_t car)
        {
            for (int p = 0; p <= kMe; ++p)
                if (p != who && g_seating[p].car == car && sa_clock::nowMsF() < g_seating[p].until)
                    return true;
            return false;
        }
        void tellFull()
        {
            netLog("the car is full");
            trainer::showToast(ui::gametext::trs("This car is full"));
        }
        int placeIn(uint32_t car, int seat) // the command's number of the player's own place (1..8) when it is free, else -1: any
        {
            return seat >= 1 && seat <= sa_guest::rd8(car + n::kVehMaxPassengers) && !rd32(car + n::kVehPassengers + 4u * static_cast<uint32_t>(seat - 1)) ? seat - 1 : -1;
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

        // this player onto the street beside the car
        void putOut(uint32_t ped, uint32_t car)
        {
            const uint32_t m = rd32(car + n::kEntMatrix);
            const int32_t me = scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped);
            run(kWarpOut, {i(me), f(rdf(m + 0x30u) + 2.2f * rdf(m)), f(rdf(m + 0x34u) + 2.2f * rdf(m + 4u)), f(rdf(m + 0x38u) + 0.3f)});
        }
        // this player out of the car it rides in
        void getOut()
        {
            const uint32_t ped = ownPed(), car = carOf(g_rideCar);
            if (ped && car && vehicleOf(ped) == car)
                putOut(ped, car);
            g_rideCar = 0;
        }

        // takes the ghost out of the world
        void removeGhost(Ghost &g)
        {
            if (g.body == Body::Car && g.car)
            {
                riders::carGoes(g.car);
                if (const uint32_t ped = ownPed(), in = ped ? vehicleOf(ped) : 0; g.car == g_rideCar || (in && in == carOf(g.car)))
                    g_rideCar = g.car, getOut();
                for (Ghost &o : g_ghosts) // whoever rides in it goes first
                    if (o.body == Body::Ride && o.car == g.car)
                        removeGhost(o);
            }
            lying::g_peds[&g - g_ghosts] = calm::g_players[&g - g_ghosts] = 0;
            pose::drop(g.posed), spray::stop(g.stream);
            if (g.flames)
                run(kKillFx, {i(g.flames)});
            if (pedOf(g.ped))
                run(kDeleteChar, {i(g.ped)});
            if (g.body != Body::Ride && carOf(g.car))
                run(kDeleteCar, {i(g.car)});
            g = {};
        }

        int skinOf(const PlayerState &s) { return knownPerson(s.skin) ? s.skin : 0; }
        void made(Ghost &g, int32_t ped, Body body, int skin)
        {
            g.ped = ped;
            g.body = body;
            g.skin = skin;
            calm::g_players[&g - g_ghosts] = pedOf(ped);
            // nothing here may hurt or move it: its health, its car and its ways are its own game's business
            run(kCharProofs, {i(ped), i(1), i(1), i(1), i(1), i(1)});
            run(pose::kDrowns, {i(ped), i(0)}); // [sa fork] a player swims
            run(kBehaviour, {i(ped), i(kReactsToNothing)}); // else it runs on the spot, away from shots and fire
            run(kAccuracy, {i(ped), i(100)}); // its bullets end where the player's did
            // What a hit costs is measured on this copy (hurtGhost), so every skin has CJ's line of pedstats.dat: with its own one a bullet cost 2.5
            // times as much (a gang member) and up to 7.5 times (an old woman)
            if (const uint32_t at = trainer::skinKeepsStats() ? pedOf(ped) : 0, stats = rd32(n::kStatsPtr); at && stats)
                sa_guest::wr32(at + n::kPedStats, stats), wrf(at + n::kPedTurnRate, rdf(stats + n::kStatsTurnRate));
            modelUsed(skin);
        }
        void makeGhost(int p, Ghost &g, const PlayerState &s, int32_t rideIn, double now)
        {
            const bool car = s.flags & PlayerState::InVehicle;
            if (g.busy || now < g.nextTry || s.flags & PlayerState::Dead || (car && !plainVehicle(s.model)) || (rideIn && !seatFree(carOf(rideIn))))
                return;
            g.nextTry = now + 100.0;
            const int body = skinOf(s);
            if (!askForModel(body) || (car && !rideIn && !askForModel(s.model)))
                return;
            // "is it loaded" is the command's condition; not yet: the next try asks again
            makeStep(p, kModelLoaded, {i(body)}, [p, s, car, body, rideIn](Ghost &, const script::Result &r) {
                if (r.cond != 1)
                    return;
                if (rideIn)
                {
                    const uint32_t to = carOf(rideIn);
                    if (!seatFree(to) || seatingAnother(p, rideIn)) // since the frame that began this; the next try looks again
                        return;
                    g_seating[p] = {rideIn, sa_clock::nowMsF() + 700.0};
                    return makeStep(p, kCreatePassenger, {i(rideIn), i(kPedTypeCivilian), i(body), i(placeIn(to, s.seat)), Arg::out()}, [p, body, rideIn](Ghost &g2, const script::Result &r2) {
                        g_seating[p] = {};
                        made(g2, r2.out[0].asInt(), Body::Ride, body);
                        g2.car = rideIn, g2.satAt = sa_clock::nowMsF();
                    });
                }
                if (!car)
                    return makeStep(p, kCreateChar, {i(kPedTypeCivilian), i(body), f(s.pos[0]), f(s.pos[1]), f(s.pos[2] - 1.0f), Arg::out()}, // [sa fork] the command wants the ground, and puts the person's middle 1 m above it
                                    [body](Ghost &g2, const script::Result &r2) { made(g2, r2.out[0].asInt(), Body::Foot, body); });
                makeStep(p, kModelLoaded, {i(s.model)}, [p, s, body](Ghost &g1, const script::Result &r2) {
                    if (r2.cond != 1)
                        return;
                    const auto fill = [p, s, body](Ghost &g3, int32_t made_) {
                        g3.car = made_;
                        g3.model = s.model;
                        g3.colour[0] = s.colour[0], g3.colour[1] = s.colour[1];
                        g3.extra[0] = s.extra[0], g3.extra[1] = s.extra[1];
                        run(kCarProofs, {i(g3.car), i(1), i(1), i(1), i(1), i(1)});
                        run(kLockDoors, {i(g3.car), i(2)});
                        run(kCarColour, {i(g3.car), i(s.colour[0]), i(s.colour[1])});
                        modelUsed(s.model);
                        const auto done = [body, s](Ghost &g4, const script::Result &r4) { made(g4, r4.out[0].asInt(), Body::Car, body), g4.seat = s.seat; };
                        const uint32_t to = carOf(g3.car);
                        if (s.seat && to && s.seat <= sa_guest::rd8(to + n::kVehMaxPassengers)) // [sa fork] somebody of that player's game drives (sa_net_riders.h)
                            return makeStep(p, kCreatePassenger, {i(g3.car), i(kPedTypeCivilian), i(body), i(s.seat - 1), Arg::out()}, done);
                        makeStep(p, kCreateCharInCar, {i(g3.car), i(kPedTypeCivilian), i(body), Arg::out()}, done);
                    };
                    if (const int32_t kept = s.seat ? 0 : crowd::takeBack(p, s.model, s.pos, sa_clock::nowMsF())) // [sa fork] the car they left with somebody in it
                        return fill(g1, kept);
                    nextExtras(s.model, s.extra);
                    makeStep(p, kCreateCar, {i(s.model), f(s.pos[0]), f(s.pos[1]), f(s.pos[2]), Arg::out()}, [fill](Ghost &g3, const script::Result &r3) { fill(g3, r3.out[0].asInt()); });
                });
            });
        }

        // the walk, run, sprint, stand or jump that fits how the player moves: only for the looks, the position is written anyway
        // [sa fork] the player's own game threw it off its feet: down, and up again when it gets up there
        bool layDown(Ghost &g, const PlayerState &s, double now)
        {
            const auto play = [&g](const char *name, bool stay) {
                run(kPlayAnim, {i(g.ped), Arg::text(name), Arg::text("PED"), f(8.0f), i(0), i(0), i(0), i(stay), i(-1)});
            };
            if (g.lying.told(flinch::lyingOf(static_cast<int>(&g - g_ghosts), now), g.ped, g.lies && s.how & PlayerState::Lying, now)) // [sa fork]
                g.layAgain = now + 250.0;
            lying::g_peds[&g - g_ghosts] = s.how & (PlayerState::Lying | PlayerState::Posed) ? pedOf(g.ped) : 0;
            if (const bool lies = s.how & PlayerState::Lying; lies != g.lies)
            {
                g.lies = lies;
                g.gait.now = -1, g.gait.until = now + 1100.0; // whatever comes after it is a new task
                g.layAgain = now + 250.0;
                lies ? g.lying.begins(g.ped, now) : play(g.lying.getsUp(), false);
            }
            if (const uint32_t ped = pedOf(g.ped); g.lies && ped)
            {
                // it flies there with the player (sa_net_lying.h)
                sa_guest::wr32(ped + n::kPedFlags, (rd32(ped + n::kPedFlags) | n::kPedOnGround) & ~0x600u);
                if (now >= g.layAgain && !taskOf(ped, a::kNamedAnimVtbl))
                    g.layAgain = now + 250.0, play("KO_skid_front", true);
            }
            return g.lies;
        }
        // It burns: the flames alone, on the picture. A fire would spread and hurt here; what it does to the player is its own game's business
        void burnGhost(int p, Ghost &g, bool burns, double now)
        {
            if (burns == g.burns || g.busy || now < g.burnAgain)
                return;
            g.burns = burns, g.burnAgain = now + 300.0;
            if (!burns)
            {
                if (g.flames)
                    run(kKillFx, {i(g.flames)});
                g.flames = 0;
                return;
            }
            makeStep(p, kFxOnChar, {Arg::text("fire"), i(g.ped), f(0.0f), f(0.0f), f(0.1f), i(1), Arg::out()}, [](Ghost &g2, const script::Result &r) {
                g2.flames = r.out[0].asInt();
                run(kPlayFx, {i(g2.flames)});
            });
        }
        void animateGhost(int p, Ghost &g, const PlayerState &s, double now)
        {
            if (layDown(g, s, now))
                return;
            const uint8_t was = g.posed.is;
            const int32_t ped = g.ped;
            const uint32_t world = g_world;
            if (pose::show(g.posed, ped, s.pose(), s.vel, g.aims, now, [p, ped, world]() -> pose::Shown * { return world == g_world && g_ghosts[p].ped == ped ? &g_ghosts[p].posed : nullptr; }))
                return;
            if (was)
                g.gait.now = -1, g.gait.until = 0, g.inAir = false;
            walk::show(g.walks, p, ped, now, [p, ped, world]() -> walk::Shown * { return world == g_world && g_ghosts[p].ped == ped ? &g_ghosts[p].walks : nullptr; }); // [sa fork]
            if (const swing::Move m = g.aims ? swing::Move{} : swing::take(p, now); m.name) // [sa fork]
            {
                run(kPlayAnim, {i(g.ped), Arg::text(m.name), Arg::text(m.block), f(8.0f), i(0), i(0), i(0), i(0), i(-1)});
                g.gait.now = -1, g.gait.until = now + (std::strcmp(m.name, "KILL_Knife_Player") ? 700.0 : 2500.0);
            }
            if (!g.aims && acts::show(g.act, acts::g_heard[p], ped, now, [p, ped, world]() -> acts::Shown * { return world == g_world && g_ghosts[p].ped == ped ? &g_ghosts[p].act : nullptr; })) // [sa fork]
                return void((g.gait.now = -1, g.gait.until = now));
            if (!g.aims && !(s.flags & PlayerState::InAir) && emotes::holdsCopy(p, gaitFor(std::hypot(s.vel[0], s.vel[1])) != 0)) // [sa fork] a walk or a stand given now would end it
                return void((g.gait.now = -1, g.gait.until = now));
            const bool air = s.flags & PlayerState::InAir;
            if (flinch::show(p, ped, air || g.aims || std::hypot(s.vel[0], s.vel[1]) >= kWalksFrom, now)) // [sa fork]
                g.gait.now = -1, g.gait.until = now + 500.0;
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

        void holdWeapon(int p, Ghost &g, const PlayerState &s, double now)
        {
            const int model = trainer::modelOfWeapon(s.weapon); // 0: fist, and the few that are not held
            const uint8_t want = model ? s.weapon : 0;
            if (g.busy)
                return;
            if (const bool two = s.how & PlayerState::TwoGuns; two != g.two) // [sa fork] the second gun comes and goes as it takes the weapon in its hand
            {
                g.two = two, g.weapon = 0;
                run(spray::kWeaponSkill, {i(g.ped), i(two ? 2 : 1)});
                return run(kSetWeapon, {i(g.ped), i(0)});
            }
            if (want == g.weapon)
            {
                // back in its seat the game can leave it with empty hands: its next shots would be nobody's
                const uint32_t ped = pedOf(g.ped), slot = static_cast<uint32_t>(sa_guest::rd8(ped + n::kPedWeaponSlot));
                const uint32_t has = slot < n::kWeaponSlots ? rd32(ped + n::kPedWeapons + slot * n::kWeaponStride) : 0;
                if (want && has != want && now >= g.armAgain)
                    g.armAgain = now + 250.0, run(kSetWeapon, {i(g.ped), i(want)});
                return;
            }
            if (!want)
            {
                g.weapon = 0;
                return run(kSetWeapon, {i(g.ped), i(0)});
            }
            if (!(g.weaponWanted == want && g_modelsWanted.has(model) ? g_modelsWanted.want(model) : askForModel(model)))
                return;
            g.weaponWanted = want;
            makeStep(p, kModelLoaded, {i(model)}, [want, model](Ghost &g2, const script::Result &r) {
                if (r.cond != 1)
                    return;
                g2.weapon = want;
                run(kGiveWeapon, {i(g2.ped), i(want), i(30000)});
                run(kSetWeapon, {i(g2.ped), i(want)});
                modelUsed(model);
            });
        }

        // A door, a hospital and a save put every player at the same spot. Inside each other neither could move: this picture is thin until they are apart.
        void letOut(Ghost &g, const PlayerState &s)
        {
            const uint32_t me = ownPed();
            if (!me)
                return;
            float at[3];
            entityPosition(me, at);
            const float apart = std::fabs(s.pos[2] - at[2]) < 1.5f ? std::hypot(s.pos[0] - at[0], s.pos[1] - at[1]) : kBodiesApart;
            bool toCar, out; // [sa fork] on the way into a car: a friend who has just got out stands at that door, and nobody would come past
            acts::rideStep(me, toCar, out);
            if (const bool thin = g.through || (toCar && !out) || coopstory::scene::arriving() || coopstory::inScene() || apart < (g.thin ? kBodiesApart : kBodiesMeet); thin != g.thin)
                g.thin = thin, run(kCharCollision, {i(g.ped), i(!thin)});
            if (const uint32_t ped = g.thin ? pedOf(g.ped) : 0) // [sa fork] now: one frame inside each other throws somebody through a wall
                sa_guest::wr8(ped + n::kEntFlags, static_cast<uint8_t>(sa_guest::rd8(ped + n::kEntFlags) & ~n::kEntCollides));
        }

        // where a person aims, a little way off
        void aimPoint(uint32_t ped, const PlayerState &s, float point[3])
        {
            float at[3];
            entityPosition(ped, at);
            const float flat = std::cos(s.aim[1]) * kAimAhead;
            point[0] = at[0] - std::sin(s.aim[0]) * flat, point[1] = at[1] + std::cos(s.aim[0]) * flat, point[2] = at[2] + 0.6f + std::sin(s.aim[1]) * kAimAhead;
        }
        // The shots are seen and heard here, whom they hit is for the shooter's own game to say (sa_net_shots.h).
        void shootGhost(Ghost &g, const PlayerState &s, Body body, double now)
        {
            const bool gun = body == Body::Foot ? shots::canAim(g.weapon) && (!s.pose() || s.pose() == PlayerState::Jetpack) : g.weapon >= kFirstGun && g.weapon <= kLastGun, fires = gun && shots::isGun(g.weapon) && s.flags & PlayerState::Firing; // [sa fork] a rocket or a flame is never made by a copy
            const uint32_t ped = pedOf(g.ped);
            float point[3];
            aimPoint(ped, s, point);
            if (body == Body::Foot)
            {
                const bool turned = std::fabs(sa_net::Interpolator::wrapAngle(s.aim[0] - g.shotAt[0])) + std::fabs(s.aim[1] - g.shotAt[1]) > 0.3f;
                if (!fires && g.aims && !(gun && s.flags & PlayerState::Aiming))
                {
                    g.aims = false, g.gait.now = -1, g.gait.until = 0;
                    return run(kClearTasks, {i(g.ped)});
                }
                if (!fires && gun && s.flags & PlayerState::Aiming && now >= g.aimNext && (turned || !g.aims || now >= g.aimAgain))
                {
                    g.aims = true, g.aimAgain = now + 1000.0, g.aimNext = now + 100.0;
                    g.shotAt[0] = s.aim[0], g.shotAt[1] = s.aim[1];
                    run(kAimAt, {i(g.ped), f(point[0]), f(point[1]), f(point[2]), i(1500)});
                    g.gait.now = -1, g.gait.until = now + 1200.0;
                }
                if (!fires || now < g.nextShot || (g.leaning && !turned)) // the task goes on shooting by itself
                    return;
                g.aims = true;
                g.nextShot = now + 500.0;
                g.shotAt[0] = s.aim[0], g.shotAt[1] = s.aim[1];
                run(kShootAt, {i(g.ped), f(point[0]), f(point[1]), f(point[2]), i(700)});
                g.gait.now = -1, g.gait.until = now + 800.0;
                return;
            }
            // out of a car: one task for as long as the player leans out, its aim follows every frame
            const bool out = s.flags & PlayerState::Aiming;
            if (gun && (out || (fires && !g.aims)))
                g.firedAt = now, g.aims = g.aims || out;
            else if (g.leaning && now - g.firedAt > (g.aims ? 50.0 : 300.0)) // "leans out" ends with the player's own; shots alone have gaps
            {
                g.leaning = g.aims = false;
                return run(kClearTasks, {i(g.ped)});
            }
            else if (!g.leaning)
                return;
            if (const uint32_t task = taskOf(ped, a::kDriveByVtbl))
            {
                writeVec(task + n::kDriveByPoint, point);
                if (!fires) // aims only
                    sa_guest::wr16(task + n::kDriveByPause, 400), sa_guest::wr8(task + n::kDriveByBurst, 0);
                else if (sa_guest::rd16s(task + n::kDriveByPause) > 250) // longer than the game's own between two bursts
                    sa_guest::wr16(task + n::kDriveByPause, 0);
            }
            else if (now >= g.nextShot)
            {
                g.nextShot = now + 900.0; // it begins with the game's next frames
                g.leaning = true;
                run(kDriveBy, {i(g.ped), i(-1), i(-1), f(point[0]), f(point[1]), f(point[2]), f(300.0f), i(8), i(body == Body::Ride), i(100)});
            }
        }

        std::string playerName(int p);

        // for playerCondition(), once a frame
        void noteConditions(const bool (&seen)[sa_net::kMaxPlayers], const PlayerState (&others)[sa_net::kMaxPlayers])
        {
            std::lock_guard<std::mutex> lock(g_conditionMutex);
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            {
                const PlayerState &s = others[p];
                g_conditions[p] = {seen[p] ? pedOf(g_ghosts[p].ped) : 0, s.flags & PlayerState::Dead ? 0.0f : static_cast<float>(s.health),
                                   s.fullHealth ? static_cast<float>(s.fullHealth) : fight::kFullHealth, static_cast<float>(s.armour)};
            }
        }

        // the marker over a locked target: green to red by its health, which for another player is not their copy's
        PS2Runtime::RecompiledFunction g_markTarget = nullptr;
        PS2_GUEST_CC void markTargetHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            float health = 0, full = 0, armour = 0;
            if (const uint32_t by = GPR_U32(ctx, 17); GPR_U32(ctx, 31) == n::kMarkedByPlayer && sa_guest::inRam(by, n::kPedPoolStride) && playerCondition(rd32(by + n::kPedLockTarget), health, full, armour))
            {
                const float left = std::clamp(health / full, 0.0f, 1.0f);
                SET_GPR_U32(ctx, 6, health > 0.0f ? static_cast<uint32_t>(255.0f * (1.0f - left)) : 0u); // black: dead, as the game has it
                SET_GPR_U32(ctx, 7, static_cast<uint32_t>(255.0f * left));
            }
            g_markTarget(rdram, ctx, runtime);
        }

        // [sa fork] Somebody whom this layer puts down (a friend who has just got out: a new body beside the car) must not cost a car its life: the
        // game's commands delete any car of the street that the person would touch, and that went for the car the friend came out of, in every game.
        PS2Runtime::RecompiledFunction g_clearSpace = nullptr;
        PS2_GUEST_CC void clearSpaceHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (const uint32_t who = GPR_U32(ctx, 5); ctx->pc == n::kFnClearSpace && script::running() && connected() && sa_guest::inRam(who, n::kPedPoolStride) && (sa_guest::rd8(who + n::kEntType) & n::kEntTypeMask) == n::kEntPed)
            {
                ctx->pc = GPR_U32(ctx, 31);
                return;
            }
            g_clearSpace(rdram, ctx, runtime);
        }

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
                    fight::attacked(); // also with fists
                    sa_net::ModEvent e;
                    e.to = static_cast<uint8_t>(p), e.id = crowd::kEventHit, e.count = 2, e.whole = 3;
                    e.value[part] = amount;
                    std::lock_guard<std::mutex> lock(g_mutex);
                    if (g_session)
                        g_session->sendEvent(e);
                }))
                g.asking[part] = false;
        }
        // whether what this player does hurts player p
        bool mayHurt(int p) { return (fight::fighting() ? fight::against(p) && !fight::shielded(p) : (g_rules & sa_net::PlayersHurt) != 0) && !g_ghosts[p].through; }
        // before its health is written again; false: it lies dead here although its player lives, nothing is written meanwhile
        bool hurtGhost(int p, Ghost &g, Body body, uint32_t ped, uint32_t car, double now)
        {
            const bool open = mayHurt(p);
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
            const bool fights = fight::fighting(); // then only with those who fight too, and whatever the host's rule says
            if (!(fights ? fight::against(e.from) : (g_rules & sa_net::PlayersHurt) != 0) || g_ghosts[e.from].through || !ped || e.count != 2 || e.whole != 3 || from.area != me.area || !(rdf(ped + n::kPedHealth) > 0.0f) ||
                std::hypot(from.pos[0] - me.pos[0], from.pos[1] - me.pos[1], from.pos[2] - me.pos[2]) > 300.0f)
                return;
            const uint32_t body = std::min(e.value[0], 1000u), metal = std::min(e.value[1], crowd::kCarGone);
            if (fights && !fight::countHit(e.from, metal >= crowd::kCarGone ? 1000u : body, now) && !metal) // the fight keeps the health itself
                return;
            if (!fights && (sa_guest::rd8(ped + a::kPhysProofs) & a::kPhysProofsAll) == a::kPhysProofsAll) // god mode, or the game protects the player now
                return;
            g_hitBy = e.from, g_hitAt = now;
            if (body && !fights)
                run(kDamageChar, {i(scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped)), i(static_cast<int32_t>(body)), i(1)}), flinch::feel(ped, me, from, now); // 1: the armour first
            const uint32_t car = metal ? vehicleOf(ped) : 0;
            if (!car || me.rides()) // a passenger's car is the driver's business
                return;
            if (metal >= crowd::kCarGone)
                run(kExplodeCar, {i(scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, car))});
            else // below 250 the game sets it on fire by itself
                wrf(car + n::kVehHealth, std::fmax(1.0f, rdf(car + n::kVehHealth) - static_cast<float>(metal)));
        }
        // [sa fork] people of another player's game (its police, a gang) hit this player's copy there: it is this player who is hurt
        void takeHarm(const sa_net::ModEvent &e, const PlayerState &me, const PlayerState &from, double now)
        {
            const uint32_t ped = ownPed();
            if (fight::fighting() || !ped || !((e.count == 1 && e.whole == 1) || (e.count == 2 && e.whole == 3)) || from.area != me.area || !(rdf(ped + n::kPedHealth) > 0.0f) || !g_harmOf[e.from].take(now, 10, 12) ||
                std::hypot(from.pos[0] - me.pos[0], from.pos[1] - me.pos[1], from.pos[2] - me.pos[2]) > 300.0f || (sa_guest::rd8(ped + a::kPhysProofs) & a::kPhysProofsAll) == a::kPhysProofsAll)
                return;
            if (e.value[0])
                run(kDamageChar, {i(scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped)), i(static_cast<int32_t>(std::min(e.value[0], harm::kMostAtOnce))), i(1)}), flinch::feel(ped, me, from, now); // 1: the armour first
            const uint32_t car = e.count == 2 && e.value[1] && !me.rides() ? vehicleOf(ped) : 0; // a passenger's car is the driver's business
            if (const float had = car ? rdf(car + n::kVehHealth) : 0.0f; had > 0.0f && !(sa_guest::rd8(car + a::kPhysProofs) & 0x04)) // bulletproof
                wrf(car + n::kVehHealth, std::fmax(1.0f, had - static_cast<float>(std::min(e.value[1], harm::kMostOfCar)))); // as in takeHit
        }
        // another player drove into this one's car
        void takePush(const sa_net::ModEvent &e, const PlayerState &me, double now)
        {
            const uint32_t ped = ownPed(), car = ped && !me.rides() ? vehicleOf(ped) : 0;
            Ghost &g = g_ghosts[e.from];
            touch::Push push;
            if (car && g.body != Body::None && !g.through && std::hypot(g.drawn[0] - me.pos[0], g.drawn[1] - me.pos[1]) < 60.0f && touch::readPush(e, push) && touch::give(car, push, true, now))
                g.passing.until = now + crowd::kPassMs;
        }
        // [sa fork] ---- a friend dies or is arrested ----
        double g_diedAt[sa_net::kMaxPlayers] = {}; // to be said a moment later, unless their game says who it was; 0: nothing to say
        double g_killSaid[sa_net::kMaxPlayers] = {}; // when their game said who it was
        bool g_deadThen[sa_net::kMaxPlayers] = {};
        void noticeDeaths(const bool seen[], const PlayerState others[], double now)
        {
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            {
                const bool dead = seen[p] && others[p].flags & PlayerState::Dead;
                if (dead && !g_deadThen[p] && !(g_killSaid[p] && now - g_killSaid[p] < 3000.0)) // either may come first
                    g_diedAt[p] = now;
                g_deadThen[p] = dead;
                if (!g_diedAt[p] || now - g_diedAt[p] < 1000.0)
                    continue;
                g_diedAt[p] = 0;
                if (!fight::fighting()) // that counts its kills by itself
                    trainer::showToast(ui::gametext::trf("{0} died", {playerName(p)}));
            }
        }
        bool arrested()
        {
            const uint32_t ped = ownPed();
            return ped && rd32(ped + a::byfile::cleoext::kPedState) == 63; // ePedState
        }
        void tellArrest()
        {
            static bool was = false;
            const bool is = arrested();
            if (is && !was)
            {
                sa_net::ModEvent e;
                e.id = crowd::kEventBusted, e.count = 1, e.whole = 1;
                g_pushes.push_back(e);
            }
            was = is;
        }

        // [sa fork] ---- "Go to this player" ----
        std::atomic<int> g_goTo{-1}; // asked for on the page, done in the game's next frame
        void visit(int p, bool free, const PlayerState &me, const PlayerState *s)
        {
            constexpr float kThere = 15.0f;
            const std::string who = playerName(p);
            if (!s)
                return;
            if (me.flags & PlayerState::InVehicle)
                return trainer::showToast(ui::gametext::trs("Get out of the vehicle first."));
            if (!free || fight::fighting() || s->flags & (PlayerState::Dead | PlayerState::Through | PlayerState::NoStreets))
                return trainer::showToast(ui::gametext::trf("You can't go to {0} right now", {who}));
            if (s->area)
                return trainer::showToast(ui::gametext::trf("{0} is in a building", {who}));
            if (std::hypot(s->pos[0] - me.pos[0], s->pos[1] - me.pos[1], s->pos[2] - me.pos[2]) < kThere)
                return trainer::showToast(ui::gametext::trf("{0} is right here", {who}));
            freeroam::placeBeside(scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ownPed()), *s, [who](const std::string &why) {
                if (!why.empty())
                    trainer::showToast(ui::gametext::trf("There is no ground to stand on near {0}", {who})), netLog("go to " + who + ": " + why);
            });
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
                return g_ghosts[p].body == Body::Car && carOf(g_ghosts[p].car) ? g_ghosts[p].car : carOf(g_left[p]) ? g_left[p] : 0;
            const uint32_t ped = ownPed(), car = ped && !g_rideCar ? vehicleOf(ped) : 0;
            return car ? scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, car) : carOf(g_myLast) ? g_myLast : 0; // out of it: whoever rode along still sits in it
        }

        // what a satchel sticks to: a player's car or body, or a car or person of the streets
        const boom::Names &stuckNames()
        {
            using sa_net::things::Stuck;
            using sa_net::things::Thing;
            static const auto body = [](int p) { return p == g_session->id() ? ownPed() : pedOf(g_ghosts[p].ped); };
            static const auto car = [](int p) {
                if (p != g_session->id())
                    return g_ghosts[p].body == Body::Car ? carOf(g_ghosts[p].car) : 0u;
                const uint32_t ped = ownPed();
                return ped && !g_rideCar ? vehicleOf(ped) : 0u;
            };
            static const boom::Names names{
                [](uint32_t entity, Thing &t) {
                    if (!g_session || g_session->id() < 0)
                        return false;
                    for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                        for (const Stuck on : {Stuck::PlayersCar, Stuck::Player})
                            if (entity == (on == Stuck::Player ? body(p) : car(p)))
                                return t.what = static_cast<uint32_t>(on), t.which = static_cast<uint32_t>(p) << 16, true;
                    t.what = static_cast<uint32_t>(Stuck::Crowd);
                    return crowd::sharedName(entity, g_session->id(), t.which);
                },
                [](const Thing &t) {
                    const int p = static_cast<int>(t.which >> 16);
                    if (!g_session || g_session->id() < 0 || p >= sa_net::kMaxPlayers)
                        return 0u;
                    return t.what == static_cast<uint32_t>(Stuck::Player) ? body(p) : t.what == static_cast<uint32_t>(Stuck::PlayersCar) ? car(p) : crowd::entityNamed(t.which, g_session->id());
                }};
            return names;
        }

        // The driver gets out and somebody rides along: the car stays, with them (sa_net_crowd.h leaveBehind). The driver's game is gone: it is the
        // first passenger's from now on, the others look for a seat in it again. False: nobody sits in it
        double g_seatSoon = 0, g_seatNext = 0;
        int32_t g_claimed = 0; // the car whose driver (or this player's line) went, this game's own since; the last one
        bool g_seenThen[sa_net::kMaxPlayers] = {}; // the frame before
        int g_seatWith = -1; // [sa fork] only into that player's car, -1: any
        std::string getIn(int seat, int only = -1);
        // [sa fork] This player went for the same car as player `p`, who has it: into the seat beside them as soon as they sit in it
        void boardSoon(int p, double now) { g_seatWith = p, g_seatSoon = now + 8000.0, g_seatNext = now + 300.0; }
        bool ownIt(int driver, int32_t car, double now)
        {
            if (g_session->phase() == sa_net::Phase::Off) // this player has left the game, not the driver: the car is still theirs over there
                return getOut(), false;
            bool mine = true;
            float at[3] = {};
            if (const uint32_t entity = carOf(car))
                entityPosition(entity, at);
            for (int q = 0; q < g_session->id(); ++q)
                if (const PlayerState &s = g_told[q]; q != driver && g_toldGood[q] && s.flags & PlayerState::InVehicle && s.seat)
                    mine = mine && s.ride != driver && (s.rides() || metresApart(s.pos, at) > 8.0f); // or they heard of it first, and it is theirs already
            if (mine)
                return g_rideCar = 0, g_claimed = g_toldGood[driver] ? 0 : car, crowd::claim(car, now), true;
            return getOut(), g_seatWith = -1, g_seatSoon = now + 6000.0, g_seatNext = now + 1500.0, false;
        }
        bool isToy(uint32_t m) // [sa fork]
        {
            return m == 441 || m == 464 || m == 465 || m == 501 || m == 564 || m == 594;
        }
        bool leaveCar(int p, Ghost &g, const PlayerState *s, bool near, double now)
        {
            const uint32_t ped = ownPed();
            if (g.body != Body::Car || g.wreck || !carOf(g.car) || (s && s->flags & PlayerState::InVehicle))
                return false;
            const bool me = ped && g_rideCar == g.car && vehicleOf(ped) == carOf(g.car);
            const bool empty = !me && std::none_of(std::begin(g_ghosts), std::end(g_ghosts), [&](const Ghost &o) { return o.body == Body::Ride && o.car == g.car; });
            if (empty && (!s || !near || isToy(static_cast<uint32_t>(g.model))))
                return false;
            const int32_t car = g.car;
            riders::carGoes(car);
            if (pedOf(g.ped))
                run(kDeleteChar, {i(g.ped)});
            if (s)
                crowd::leaveBehind(p, car, now, empty), g_left[p] = car;
            else
            {
                for (Ghost &o : g_ghosts)
                    if (o.body == Body::Ride && o.car == car)
                        removeGhost(o);
                if (!ownIt(p, car, now)) // somebody else's
                    run(kDeleteCar, {i(car)});
            }
            g = {};
            return true;
        }
        // The driver is back (perhaps by another number), and their game has had the car all the time: where both still stand at one place it is one car
        // again. Whoever sits in it stays.
        void giveBackClaimed(const bool seen[], double now)
        {
            const uint32_t ped = ownPed();
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            {
                if (std::exchange(g_seenThen[p], seen[p]) || !seen[p] || !g_claimed) // only as they come: later it may be another one
                    continue;
                const int32_t car = g_claimed;
                const uint32_t entity = carOf(car);
                const PlayerState &s = g_told[p];
                if (!entity || !(s.flags & PlayerState::InVehicle) || s.seat || sa_guest::rd16(entity + a::kEntModelIndex) != s.model || rd32(entity + n::kVehDriver))
                    continue;
                float at[3];
                entityPosition(entity, at);
                const bool me = ped && vehicleOf(ped) == entity;
                bool empty = true;
                for (uint32_t k = 0; k < std::min(8u, static_cast<uint32_t>(sa_guest::rd8(entity + n::kVehMaxPassengers))); ++k)
                    empty = empty && !rd32(entity + n::kVehPassengers + 4 * k);
                if (metresApart(at, s.pos) >= 4.0f || (!me && !empty))
                    continue;
                g_claimed = 0;
                crowd::leaveBehind(p, car, now); // the driver's picture gets in there (takeBack)
                if (me)
                    g_rideCar = g_left[p] = car;
                else
                    run(kDeleteCar, {i(car)});
            }
        }
        // the cars left behind: until their driver is back in, drives another one or is gone
        void watchLeft(const bool seen[], double now)
        {
            const uint32_t ped = ownPed();
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            {
                int32_t &left = g_left[p];
                if (!left || g_ghosts[p].busy)
                    continue;
                const bool me = ped && g_rideCar == left && vehicleOf(ped) && vehicleOf(ped) == carOf(left);
                if (!carOf(left) || (g_ghosts[p].body == Body::Car && g_ghosts[p].car == left))
                    left = 0;
                else if (!crowd::keeps(left)) // this game's own by now
                    g_rideCar = me ? 0 : g_rideCar, left = 0;
                else if (!seen[p] || g_ghosts[p].body == Body::Car || g_ghosts[p].body == Body::Ride)
                {
                    if (me)
                        ownIt(p, left, now);
                    left = 0;
                }
            }
            if (g_seatSoon && now > g_seatNext)
            {
                g_seatNext = now + 700.0;
                if (now > g_seatSoon || !ped || vehicleOf(ped) || taskOf(ped, n::kEnterAsDriverVtbl) || getIn(-1, g_seatWith).empty()) // or on the way into another one
                    g_seatSoon = 0;
            }
        }
        // its own seat was not free when it was put into this car, and is now
        bool wrongSeat(uint32_t car, uint32_t ped, int seat)
        {
            return car && placeIn(car, seat) >= 0 && rd32(car + n::kVehPassengers + 4u * static_cast<uint32_t>(seat - 1)) != ped;
        }

        // [sa fork] A mission's person is on the way into a car of this game: the pictures of the players who ride in it make room, or one of them sits
        // where the script wants that person. They come back a moment later, into what seat is left; there is none: their own game puts them out (leaveOverfull)
        std::map<uint32_t, double> g_boarded; // by the car's address, until when
        void watchBoarding(double now)
        {
            std::erase_if(g_boarded, [now](const auto &b) { return now > b.second || b.second - now > 5000.0; });
            if (!coopstory::shareSpecials())
                return;
            eachOf(a::kPedPoolPtr, n::kPedPoolStride, [now](uint32_t ped, int32_t) {
                if (sa_guest::rd8(ped + a::kPedMadeBy) != 2 || vehicleOf(ped) || !(rdf(ped + n::kPedHealth) > 0.0f))
                    return;
                const uint32_t intel = rd32(ped + a::kPedIntelligence);
                for (uint32_t k = 0; intel && k < n::kIntelTaskCount; ++k)
                {
                    uint32_t task = rd32(intel + n::kIntelTasks + 4 * k);
                    for (int deep = 0; deep < 6 && sa_guest::inRam(task, 0x44u); ++deep) // it may be a part of another one (who follows somebody, a sequence)
                    {
                        if (rd32(task) == n::kEnterAsPassengerVtbl)
                            return void(g_boarded[rd32(task + n::kEnterVehicle)] = now + 1500.0);
                        task = rd32(task + a::kTaskChild);
                    }
                }
            });
        }
        // one remote player, one frame; `s` null: not here
        void update(int p, const PlayerState *s, const PlayerState &me, int own, double now)
        {
            Ghost &g = g_ghosts[p];
            if (g.busy) // being made: it is looked at again when the game has answered
                return;
            const float away = s ? std::hypot(s->pos[0] - me.pos[0], s->pos[1] - me.pos[1], s->pos[2] - me.pos[2]) : 0.0f;
            const bool rides = s && s->flags & PlayerState::InVehicle && s->rides();
            const int32_t rideIn = rides ? carOfPlayer(s->ride, own) : 0;
            // [sa fork] the car this player rides in is never too far away: a mission has put it somewhere else, and them with it
            const Body want = !s || s->flags & PlayerState::Through || s->area != me.area || (away > (g.body == Body::None ? kShowWithin : kHideBeyond) && !(g_rideCar && g.car == g_rideCar)) || (rides && (!rideIn || g_boarded.count(carOf(rideIn)))) ? Body::None
                              : rides                                                                                                    ? Body::Ride
                              : s->flags & PlayerState::InVehicle                                                                        ? Body::Car
                                                                                                                                         : Body::Foot;
            const uint32_t ped = pedOf(g.ped), car = carOf(g.car);
            calm::g_players[p] = ped;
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
            const bool right = g.body == want && (want == Body::None || ped) && (want != Body::Car || (car && g.model == s->model && g.extra[0] == s->extra[0] && g.extra[1] == s->extra[1] && g.seat == s->seat)) && (want != Body::Ride || g.car == rideIn) && (want == Body::None || g.skin == skinOf(*s)) &&
                               (want != Body::Ride || now - g.satAt < 2000.0 || !wrongSeat(car, ped, s->seat));
            if (!right || g.wreck || (g.dead && s && !(s->flags & PlayerState::Dead)))
                if (!leaveCar(p, g, s, s && s->area == me.area && away <= kHideBeyond, now))
                    removeGhost(g);
            if (want == Body::None)
                return;
            if (g.body == Body::None)
                return burnt ? void() : makeGhost(p, g, *s, rideIn, now);
            const bool person = want != Body::Car;
            if (watch::ghosting())
                g.through = true;
            else if (g.through && (want == Body::Ride || !touch::inMe(person ? ped : car, person)))
                g.through = false;
            if (burnt && g.through) // an explosion would hurt this player, a ghost
                return removeGhost(g);
            if (burnt && !g.wreck) // whoever rides along gets it as well
            {
                g.wreck = true;
                run(kCarProofs, {i(g.car), i(0), i(0), i(0), i(0), i(0)});
                return run(kExplodeCar, {i(g.car)});
            }
            if (s->flags & PlayerState::Dead)
            {
                if (!g.dead)
                    killPerson(g.ped);
                g.dead = true;
                spray::stop(g.stream); // [sa fork]
                return; // the game's own fall
            }
            entityPosition(want == Body::Foot ? ped : car, g.drawn);
            if (!hurtGhost(p, g, want, ped, car, now))
                return;
            g.wrote[0] = g.open ? kOpenHealth : std::fmax(1.0f, s->health);
            wrf(ped + n::kPedHealth, g.wrote[0]);
            wrf(ped + n::kPedArmour, g.open ? 0.0f : s->armour);
            holdWeapon(p, g, *s, now);
            if (const char *moves = swing::blockFor(s->weapon)) // [sa fork]
                swing::ready(moves, now);
            shootGhost(g, *s, want, now);
            if (want == Body::Ride)
                return;
            if (want == Body::Car)
            {
                PlayerState to = *s;
                touch::Push push;
                bool told = false;
                touch::noteGhost(car, now);
                if (!touch::guide(g.soft, car, to, now, g_answerMs[p] + g_lateMs[p] + sa_net::Session::kStateEveryMs + 50.0, false, push, told))
                    placeCar(car, to.pos, to.vel, to.quat), touch::wasPlaced(g.soft, car);
                if (told && !g.through)
                    g_pushes.push_back(touch::message(static_cast<uint8_t>(p), crowd::kPlayersCar, push));
                touch::pass(g.passing, car, now, g.through);
                if (isToy(s->model)) // [sa fork] steered from afar: its driver's own game does not draw them either (sa_trainer_rc.inc)
                    sa_guest::wr8(ped + 0x4ACu, static_cast<uint8_t>(sa_guest::rd8(ped + 0x4ACu) | 2u));
                g.wrote[1] = wheels::healthFor(car, s->carHealth);
                wrf(car + n::kVehHealth, g.wrote[1]);
                wheels::show(car, s->steered(), s->flags & PlayerState::Braking);
                if (g.colour[0] != s->colour[0] || g.colour[1] != s->colour[1])
                {
                    g.colour[0] = s->colour[0], g.colour[1] = s->colour[1];
                    run(kCarColour, {i(g.car), i(s->colour[0]), i(s->colour[1])});
                }
                return;
            }
            PlayerState to = *s;
            touch::Push push;
            bool told = false;
            if (const uint32_t under = s->how & PlayerState::Upon ? carOf(carOfPlayer(s->ride, own)) : 0) // [sa fork]
                upon::place(under, *s, to.pos, to.vel);
            else if (touch::guide(g.soft, ped, to, now, 0.0, true, push, told)) // run over here: the game's own fall first
                return;
            const bool fell = !g.lies && taskOf(ped, a::kFallAndGetUpVtbl);
            calm::free(g.ped, ped, g.lies || fell, now);
            if (calm::standUp(g.ped, fell, g.fellAt, now))
                g.gait.now = -1, g.gait.until = 0;
            turnPerson(ped, s->heading);
            placeEntity(ped, to.pos, to.vel), touch::wasPlaced(g.soft, ped);
            letOut(g, *s);
            if (const bool unseen = p == 0 && coopstory::hostIsActor(); unseen || g.unseen) // [sa fork]
            {
                const uint8_t is = static_cast<uint8_t>(sa_guest::rd8(ped + n::kEntFlags)), bit = a::cutscene::kEntVisible;
                g.unseen = unseen, sa_guest::wr8(ped + n::kEntFlags, static_cast<uint8_t>(unseen ? is & ~bit : is | bit));
            }
            if (std::hypot(s->vel[0], s->vel[1]) > 0.5f)
                g.facing = s->heading;
            else if ((std::fabs(sa_net::Interpolator::wrapAngle(s->heading - g.facing)) > 0.03f || (sa_net::acts::rides(acts::g_heard[p].is.is) && now >= g.turnAgain + 100.0)) && now >= g.turnAgain) // again and again at a car's door: turned wrong they get in beside it
            {
                g.facing = s->heading, g.turnAgain = now + 80.0;
                run(kSetHeading, {i(g.ped), f(s->heading * 180.0f / sa_net::kPi)});
            }
            burnGhost(p, g, s->how & PlayerState::OnFire, now);
            if (!g.busy) // [sa fork]
                spray::show(g.stream, g.ped, g.weapon, s->weapon == g.weapon && s->flags & PlayerState::Firing, s->aim[1], now, [p, ped = g.ped, was = g_world]() -> spray::Stream * { return was == g_world && g_ghosts[p].ped == ped ? &g_ghosts[p].stream : nullptr; });
            if (g.busy)
                return;
            if (const bool low = s->flags & PlayerState::Crouched; low != g.crouched)
                g.crouched = low, run(kCrouch, {i(g.ped), i(low)});
            std::copy(s->vel, s->vel + 3, to.vel); // against what it stands on
            animateGhost(p, g, to, now);
            if (g.aims && !s->pose() && !(s->flags & (PlayerState::Crouched | PlayerState::InAir)))
            {
                float point[3];
                aimPoint(ped, *s, point);
                legs::stepWithGun(p, ped, s->vel, s->heading, point, g.stride);
            }
            else
                legs::gunDown(ped, g.stride);
        }

        // ---- riding along ----
        // whose car it is; -1: nobody's any more
        int driverOf(int32_t car)
        {
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (car && g_ghosts[p].body == Body::Car && g_ghosts[p].car == car)
                    return p;
            return -1;
        }
        // into the nearest other player's car as a passenger; "" or why not
        std::string getIn(int seat, int only)
        {
            const uint32_t ped = ownPed();
            if (!ped || vehicleOf(ped))
                return "not on foot";
            float at[3], best = kRideWithin;
            entityPosition(ped, at);
            int32_t to = 0;
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (const Ghost &g = g_ghosts[p]; (only < 0 || p == only) && g.body == Body::Car && !g.busy && !g.wreck && !g.through && freeSeat(p) >= 0)
                {
                    const uint32_t car = carOf(g.car);
                    float c[3];
                    entityPosition(car, c);
                    const float d = std::hypot(c[0] - at[0], c[1] - at[1], c[2] - at[2]);
                    if (d < best)
                        best = d, to = g.car;
                }
            if (!to)
                return "no player's car with a free seat is near";
            g_rideCar = to;
            g_seatTries = 6, g_seatAgain = 0, g_seatWanted = seat;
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
                g_seatTries = 0, g_seating[kMe] = {};
                return;
            }
            if (seatingAnother(kMe, g_rideCar))
                return;
            const int driver = driverOf(g_rideCar), seat = driver < 0 ? -1 : freeSeat(driver, g_seatWanted);
            if (seat < 0) // somebody else was faster, or the car is gone
            {
                g_rideCar = 0, g_seatTries = 0;
                return driver < 0 ? void() : tellFull();
            }
            const int32_t me = scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped);
            g_seatAgain = now + 350.0;
            if (--g_seatTries == 0)
            {
                g_rideCar = 0;
                return;
            }
            run(kClearTasks, {i(me)});
            g_seating[kMe] = {g_rideCar, now + 700.0};
            run(kWarpPassenger, {i(me), i(g_rideCar), i(seat)});
        }
        // Two players can take the last seat before either hears of the other, or one of the driver's own people was faster. Everybody's game comes to
        // the same answer: the highest number gets out.
        void leaveOverfull(double now)
        {
            const uint32_t ped = ownPed(), car = g_rideCar ? carOf(g_rideCar) : 0;
            const int driver = driverOf(g_rideCar);
            int others = 0;
            if (driver >= 0)
                saidTaken(driver, others);
            bool me = ped && car && driver >= 0 && vehicleOf(ped) == car && others >= std::min(8, sa_guest::rd8(car + n::kVehMaxPassengers));
            for (int p = g_session->id() + 1; me && p < sa_net::kMaxPlayers; ++p)
                me = !(p != driver && g_toldGood[p] && g_told[p].flags & PlayerState::InVehicle && g_told[p].seat && g_told[p].ride == driver);
            if (!me)
                g_overfullSince = 0;
            else if (!g_overfullSince)
                g_overfullSince = now;
            else if (now - g_overfullSince > 400.0)
                g_overfullSince = 0, getOut(), tellFull();
        }
        // The nearest vehicle is another player's and has no seat for a passenger (a bicycle, a tank, a full car).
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
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (nearest && g_ghosts[p].body == Body::Car && carOf(g_ghosts[p].car) == nearest && freeSeat(p) < 0)
                {
                    if (sa_guest::rd8(nearest + n::kVehMaxPassengers))
                        tellFull();
                    return true;
                }
            return false;
        }
        // The game's own way into another player's car pulls that player's picture off and puts this player on a thing the other game steers; on
        // a bicycle no lock stops it. The game takes the car it likes within ten metres, not always the nearest: whenever it goes to one, it is called off.
        void letBe(double now)
        {
            const uint32_t ped = ownPed();
            if (const uint32_t in = ped ? vehicleOf(ped) : 0)
            {
                // On it all the same: the first time, the game still loads the movement and is not called off. Off again, and the picture made anew
                if (rd32(in + n::kVehDriver) == ped)
                    for (Ghost &g : g_ghosts)
                        if (g.body == Body::Car && !g.busy && carOf(g.car) == in)
                            return removeGhost(g);
                return;
            }
            // [sa] not while takeSeat's own command is on its way: clearing the tasks after it would undo the seat
            if (!ped || now < g_letBeAgain || now < g_seating[kMe].until)
                return;
            uint32_t task = taskOf(ped, n::kEnterAsDriverVtbl);
            if (!task)
                task = taskOf(ped, n::kEnterAsPassengerVtbl);
            const uint32_t to = task ? rd32(task + n::kEnterVehicle) : 0;
            if (!to || std::none_of(std::begin(g_ghosts), std::end(g_ghosts), [to](const Ghost &g) { return g.body == Body::Car && carOf(g.car) == to; }))
                return;
            g_letBeAgain = now + 100.0, ++g_calledOff;
            run(kClearTasks, {i(scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped))});
            if (const int p = driverOf(scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, to)); !g_seatTries && !g_seatSoon && !justOut(now) && p >= 0 && freeSeat(p) >= 0) // [sa fork] they were at its door first
                boardSoon(p, now);
        }
        // [sa fork] The last resort against a car that is there twice, whatever has led to it: this player and another one each sit at the wheel of the same
        // model on the same spot, just after getting in. Every game comes to the same answer: the lowest number keeps it, the other one sits
        // down beside them. The owner's answer (kEventRefused) comes first, so there is time for it.
        constexpr bool twoWheels(int model)
        {
            for (const int bike : {448, 461, 462, 463, 468, 481, 509, 510, 521, 522, 523, 581, 586})
                if (model == bike)
                    return true;
            return false;
        }
        struct Twice
        {
            int32_t car = 0;
            double satAt = 0, since[sa_net::kMaxPlayers] = {};
        } g_twice;
        void oneCar(const PlayerState &me, int own, double now)
        {
            constexpr double kJustIn = 6000.0, kAnswer = 1200.0;
            const uint32_t ped = ownPed(), in = ped ? vehicleOf(ped) : 0;
            const int32_t car = in && rd32(in + n::kVehDriver) == ped ? scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, in) : 0;
            if (car != g_twice.car)
                g_twice = {car, now, {}};
            if (!car || !(me.flags & PlayerState::InVehicle) || me.seat || me.flags & PlayerState::Through || watch::ghosting() || crowd::emptied()) // a race puts everybody into the same model
                return;
            const bool narrow = twoWheels(me.model); // two of them can stand very close
            for (int p = 0; p < own; ++p) // of a higher number: they give way
            {
                const PlayerState &s = g_told[p];
                double &since = g_twice.since[p];
                if (!g_toldGood[p] || !(s.flags & PlayerState::InVehicle) || s.seat || s.model != me.model || s.area != me.area || s.flags & (PlayerState::Through | PlayerState::Dead))
                    since = 0;
                else if (!(since > 0))
                    since = now - g_twice.satAt < kJustIn && metresApart(s.pos, me.pos) < (narrow ? 0.4f : 1.2f) ? now : 0;
                else if (now - since > kAnswer)
                {
                    netLog(fmt<96>("player %d sits in the same car: it is theirs", p));
                    g_twice = {};
                    return crowd::letGo(car), boardSoon(p, now);
                }
            }
        }
        // Fire or aim in the passenger seat: the task the missions give for it. From there the game does the rest: the sight, the aim, the shots.
        void leanOut(double now)
        {
            const uint32_t ped = ownPed();
            if (!g_rideCar || !ped || vehicleOf(ped) != carOf(g_rideCar))
            {
                g_leanUntil = 0, g_leanAimed = false;
                return;
            }
            const auto held = [](uint32_t button) { return sa_guest::rd16(a::kPad0 + button) != 0; };
            const uint32_t slot = static_cast<uint32_t>(sa_guest::rd8(ped + n::kPedWeaponSlot)), weapon = slot < n::kWeaponSlots ? rd32(ped + n::kPedWeapons + slot * n::kWeaponStride) : 0;
            const int32_t me = scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped);
            const bool aims = controls::driveByHeld() || held(n::kPadL1) || held(n::kPadR1);
            if (weapon >= kFirstGun && weapon <= kLastGun && (aims || held(n::kPadCircle)))
            {
                if (!controls::driveByRunning() && now >= g_leanAgain)
                {
                    g_leanAgain = now + 600.0;
                    // no point in the world: then, and only then, the game sends the player's bullets where the camera looks
                    run(kDriveBy, {i(me), i(-1), i(-1), f(0.0f), f(0.0f), f(0.0f), f(300.0f), i(8), i(1), i(100)});
                }
                // the aim button let go: back into the seat and behind the car at once; single shots without it keep the arm out
                g_leanAimed = g_leanAimed || aims;
                g_leanUntil = now + (g_leanAimed ? 150.0 : 1500.0);
            }
            else if (g_leanUntil > 0 && now > g_leanUntil)
            {
                g_leanUntil = 0, g_leanAimed = false;
                if (controls::driveByRunning())
                    run(kClearTasks, {i(me)});
            }
        }
        // [sa fork] Riding along when the driver goes through a mod garage's door (or any other one with the car): this game goes to the same room, so
        // the car and everybody in it stay. Who gets out in there has no way out of the shop, only its driver does: back to the street before the door.
        struct Along
        {
            uint8_t room = 0;    // 0: none that this player rode into
            float door[3] = {}, last[3] = {}; // where it was before; the last place on the street
            double alone = 0;    // since when it is in there without a ride
            double until = 0;    // when its driver was last heard
        } g_along;
        void rideThrough(const PlayerState others[], const bool seen[], PlayerState &me, double now);
        void rodeOffline(double now) // the game with the others is over, perhaps while this player was in there
        {
            static const PlayerState nobody[sa_net::kMaxPlayers] = {};
            static const bool none[sa_net::kMaxPlayers] = {};
            if (!g_along.room)
                return;
            if (rd32(a::kCurrArea) != g_along.room && now - g_along.until > 3000.0)
                return void(g_along.room = 0); // later it may go in there by itself
            PlayerState me;
            rideThrough(nobody, none, me, now);
        }
        void rideThrough(const PlayerState others[], const bool seen[], PlayerState &me, double now)
        {
            const uint32_t ped = ownPed(), in = ped ? vehicleOf(ped) : 0;
            const uint8_t here = static_cast<uint8_t>(rd32(a::kCurrArea));
            const int driver = g_rideCar && in && in == carOf(g_rideCar) ? driverOf(g_rideCar) : -1;
            const auto goTo = [&](const float at[3], uint8_t area) {
                run(0x04BB, {i(area)}), run(0x0860, {i(scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped)), i(area)}); // SELECT_INTERIOR, SET_CHAR_AREA_VISIBLE
                run(0x04E4, {f(at[0]), f(at[1])}), run(0x03CB, {f(at[0]), f(at[1]), f(at[2])});                      // REQUEST_COLLISION, LOAD_SCENE
            };
            if (here == 0)
            {
                entityPosition(ped, g_along.last);
                if (g_along.room && !(driver >= 0 && seen[driver] && others[driver].area))
                    g_along.room = 0;
            }
            if (driver >= 0 && seen[driver] && others[driver].flags & PlayerState::InVehicle && !others[driver].rides() && !(others[driver].flags & PlayerState::Through))
            {
                const PlayerState &d = others[driver];
                g_along.alone = 0, g_along.until = now;
                if (d.area != here || std::hypot(d.pos[0] - me.pos[0], d.pos[1] - me.pos[1], d.pos[2] - me.pos[2]) > 60.0f)
                {
                    if (here == 0 && d.area)
                        std::copy(g_along.last, g_along.last + 3, g_along.door);
                    if (d.area != here)
                    {
                        std::fprintf(stderr, "[net] riding along from room %u to %u\n", here, d.area);
                        goTo(d.pos, d.area);
                        run(0x0840, {i(g_rideCar), i(d.area)}); // SET_VEHICLE_AREA_VISIBLE
                        for (const Ghost &g : g_ghosts)
                            if (pedOf(g.ped) && g.car == g_rideCar)
                                run(0x0860, {i(g.ped), i(d.area)});
                    }
                    g_along.room = d.area;
                    std::copy(d.pos, d.pos + 3, me.pos), me.area = d.area; // the car is put there in this frame, this player with it
                }
                return;
            }
            if (!g_along.room || here != g_along.room)
                return void(g_along.alone = 0);
            if (g_along.alone == 0)
                g_along.alone = now;
            if (now - g_along.alone < (in ? 5000.0 : 1500.0) || g_seatTries) // sitting: its driver has left the game, or was not heard for a moment
                return;
            std::fprintf(stderr, "[net] no longer with the driver: out of room %u\n", here);
            goTo(g_along.door, 0);
            if (in)
                run(0x0840, {i(scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, in)), i(0)});
            run(0x00A1, {i(scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped)), f(g_along.door[0]), f(g_along.door[1]), f(g_along.door[2] - 0.5f)});
            g_along = {};
        }
        // the game's "enter a car" button: next to another player's car it takes a passenger seat, in one it gets out
        // the press that does neither is the streets' (sa_net_crowd.cpp: a copy of a car becomes this game's own)
        bool rideButton(double now)
        {
            const bool down = sa_guest::rd16(a::kPad0 + n::kPadTriangle) != 0;
            const bool pressed = down && !g_triangle;
            g_triangle = down;
            const uint32_t ped = ownPed(), in = ped ? vehicleOf(ped) : 0;
            if (g_rideCar && ped && (in ? in != carOf(g_rideCar) : !g_seatTries))
                g_rideCar = 0; // in a car of its own again, or no longer in any: thrown off, dead
            const bool aside = in && rd32(in + n::kVehDriver) != ped;
            // [sa fork] However this player came to sit there: beside another player it rides along. Not known, the others were told of a car of this
            // player's own (a second one, there), and the button did nothing.
            for (int p = 0; aside && !g_rideCar && p < sa_net::kMaxPlayers; ++p)
                if (g_ghosts[p].body == Body::Car && carOf(g_ghosts[p].car) == in)
                    g_rideCar = g_ghosts[p].car;
                else if (g_left[p] && carOf(g_left[p]) == in)
                    g_rideCar = g_left[p];
            if (g_outAt > 0 && !in)
                g_rideCar = 0, g_outAt = 0, g_outSince = now;
            else if (g_outAt > 0)
            {
                // the game's own way out does nothing yet: the car drives on, or that vehicle has no way out for a passenger
                bool way = false, out = false;
                if (acts::rideStep(ped, way, out) || out || g_outStill > now)
                    g_outStill = now;
                const bool stuck = now - g_outStill > 900.0;
                if (!aside)
                    g_outAt = 0;
                else if (now > g_outAt || stuck)
                    putOut(ped, in), g_outAt = now + 700.0, g_outStill = now; // again until it holds: the command can get lost
            }
            if (!pressed || !ped)
                return false;
            // the game's own way out; a car that does not stop for it is left all the same. [sa fork] Also one whose driver has gone and that is this
            // game's own by now. Counted from the first press: who pressed again and again never got out
            if (aside && (g_rideCar || (!rd32(in + n::kVehDriver) && (g_missionLock || !sa_guest::onMission()))))
            {
                if (!(g_outAt > 0))
                    g_outAt = now + 2500.0, g_outStill = now;
                return false;
            }
            g_seatSoon = 0; // [sa fork] this press is what counts now
            if (justOut(now)) // the last of several presses: not in again at once
                return false;
            if (in || getIn(-1).empty())
                return false;
            return !nextToFullCar();
        }

        // ---- the radar and the map ----
        uint32_t traceOf(const Blip &b) { return radar::traceByHandle(b.handle); } // game/sa_radar.h
        void showBlip(uint32_t trace, bool on) { radar::showTrace(trace, on); }
        void updateBlip(int p, const PlayerState *s, const PlayerState &me)
        {
            Blip &b = g_blips[p];
            if (s && s->area == 0)
                std::copy(s->pos, s->pos + 3, b.door), b.doorKnown = true;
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
                    g_blips[p].colour = playerColour(p);
                    run(kBlipColour, {i(g_blips[p].handle), i(static_cast<int32_t>(g_blips[p].colour << 8 | 0xFFu))});
                    run(kBlipDisplay, {i(g_blips[p].handle), i(2)}); // on the radar, no marker in the street
                });
                if (!queued)
                    b.busy = false;
                return;
            }
            if (b.colour != playerColour(p))
                b.colour = playerColour(p), run(kBlipColour, {i(b.handle), i(static_cast<int32_t>(b.colour << 8 | 0xFFu))});
            const bool inside = s->area != 0 && me.area == 0 && b.doorKnown;
            writeVec(trace + n::kTracePos, inside ? b.door : s->pos);
            showBlip(trace, inside || s->area == me.area);
        }

        // [sa fork] the marker player p has set on the map: a larger dot in their colour
        void updateFlag(int p)
        {
            Blip &b = g_flags[p];
            if (b.busy)
                return;
            const marks::Place &m = marks::g_theirs[p];
            const uint32_t trace = traceOf(b);
            if (!m.on)
            {
                if (trace)
                    showBlip(trace, true), run(kRemoveBlip, {i(b.handle)});
                b = {};
                return;
            }
            if (!trace)
            {
                const uint32_t world = g_world;
                b.busy = script::call(kBlipForCoord, {f(m.x), f(m.y), f(0.0f), Arg::out()}, [p, world](const script::Result &r) {
                    if (world != g_world)
                        return;
                    Blip &made = g_flags[p];
                    made.busy = false;
                    if (!r.ok)
                        return;
                    made.handle = r.out[0].asInt(), made.colour = playerColour(p);
                    run(kBlipColour, {i(made.handle), i(static_cast<int32_t>(made.colour << 8 | 0xFFu))});
                    run(kBlipDisplay, {i(made.handle), i(2)});
                    run(kBlipScale, {i(made.handle), i(4)});
                });
                return;
            }
            if (b.colour != playerColour(p))
                b.colour = playerColour(p), run(kBlipColour, {i(b.handle), i(static_cast<int32_t>(b.colour << 8 | 0xFFu))});
            wrf(trace + n::kTracePos, m.x), wrf(trace + n::kTracePos + 4, m.y);
            showBlip(trace, true);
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
        int g_stoodMinutes = 0;    // the host: how far the others' clock went on while this game stood in the pause menu
        double g_stoodFrom = 0;    // since when it stands, 0: it does not
        // g_mutex is held. Told the same minute all the time, the guests' games would jump back to it again and again.
        void clockGoesOn(double now)
        {
            sa_net::Clock c = g_session->clock();
            if (g_session->phase() != sa_net::Phase::Hosting || !c.set || (sa_guest::onMission() && !g_missionLock)) // a mission may hold the time
                return;
            if (!(g_stoodFrom > 0))
                g_stoodFrom = now;
            const int minutes = static_cast<int>((now - g_stoodFrom) / 1000.0) - g_stoodMinutes; // the game's minute is a second
            if (minutes < 1)
                return;
            g_stoodMinutes += minutes;
            const int then = (c.hour * 60 + c.minute + minutes) % 1440;
            c.hour = static_cast<uint8_t>(then / 60), c.minute = static_cast<uint8_t>(then % 60);
            g_session->setClock(c);
        }
        void shareClock(bool host, double now)
        {
            static double next = 0;
            static sa_net::Clock c;
            if (!host && c.set)
                trainer::hostsWorld();
            if (host && g_stoodMinutes > 0) // [sa fork] back from the pause menu: the others' time went on meanwhile (clockGoesOn)
            {
                const int at = sa_guest::rd8(a::kClockHours) * 60 + sa_guest::rd8(a::kClockMinutes), then = (at + g_stoodMinutes) % 1440;
                g_stoodMinutes = 0, next = now + 500.0;
                return run(kSetTime, {i(then / 60), i(then % 60)});
            }
            if (now < next)
            {
                if (!host && c.set) // the game picks new weather by itself now and then
                    sa_guest::wr16(a::kOldWeather, c.weather), sa_guest::wr16(a::kNewWeather, c.nextWeather);
                return;
            }
            next = now + 500.0;
            double age = 0; // [sa fork] of what the host said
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
                c = g_session->clock(), age = g_session->clockAgeMs();
            }
            if (!c.set)
                return;
            const int here = sa_guest::rd8(a::kClockHours) * 60 + sa_guest::rd8(a::kClockMinutes);
            if (const int goal = sa_net::Session::clockGoal(c, age, here); goal >= 0)
                run(kSetTime, {i(goal / 60), i(goal % 60)});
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
            for (Blip &b : g_flags)
                b = {};
            g_rideCar = g_myLast = 0, g_seatSoon = 0, g_outAt = 0, g_twice = {};
            std::fill(std::begin(lying::g_peds), std::end(lying::g_peds), 0u);
            std::fill(std::begin(calm::g_players), std::end(calm::g_players), 0u);
            std::fill(std::begin(g_left), std::end(g_left), 0), g_claimed = 0, riders::worldGone(), coopstory::hud::worldGone(), coopstory::props::worldGone(), coopstory::marks::worldGone(), coopstory::build::worldGone(), coopstory::scene::worldGone();
            std::fill(std::begin(g_seating), std::end(g_seating), Seating{}), g_boarded.clear();
            g_missionLock = false;
            crowd::worldGone(), boom::forgetThings(), swing::worldGone();
        }

        // what a person or car really does in this game: crouches 1, off the ground 2, leans out of a car with a gun 4, holds one up on foot 8; the weapon in the hand,
        // the way the body (the car) points, metres a second
        std::string doing(int p, uint32_t ped, uint32_t car)
        {
            if (!ped)
                return {};
            const uint32_t flags = rd32(ped + n::kPedFlags), slot = static_cast<uint32_t>(sa_guest::rd8(ped + n::kPedWeaponSlot));
            float vel[3], fwd[3], at[3];
            readVec((car ? car : ped) + n::kMoveSpeed, vel);
            readVec(rd32((car ? car : ped) + n::kEntMatrix) + 0x10u, fwd);
            entityPosition(car ? car : ped, at);
            return fmt<192>(" is%d=%d,%d,%.4f,%.3f,%.3f,%.3f,%.3f", p, (flags & n::kPedCrouched ? 1 : 0) + (flags & n::kPedOnGround ? 0 : 2) + (taskOf(ped, a::kDriveByVtbl) ? 4 : 0) + (taskOf(ped, a::kUseGunVtbl) ? 8 : 0),
                            slot < n::kWeaponSlots ? static_cast<int>(rd32(ped + n::kPedWeapons + slot * n::kWeaponStride)) : 0, std::atan2(-fwd[0], fwd[1]),
                            std::hypot(vel[0], vel[1], vel[2]) * kSpeedUnit, at[0], at[1], at[2]);
        }

        // what `net` answers: the clock is the computer's, so two games on one computer can be compared
        std::string report(double now, const PlayerState *me, const bool seen[], const PlayerState others[])
        {
            std::string t = fmt<256>(" t=%.1f", now);
            if (me)
                t += fmt<256>(" me=%s,%.3f,%.3f,%.3f,%.3f,%.2f seat=%d", me->rides() ? "ride" : me->flags & PlayerState::InVehicle ? "car" : "foot", me->pos[0], me->pos[1], me->pos[2], me->heading,
                              std::hypot(me->vel[0], me->vel[1], me->vel[2]), me->seat);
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
                t += fmt<64>(" a%d=%d", p, g.aims ? 1 : 0); // [sa fork] the copy holds its weapon up
                // how the copy is led: being made, let go after a touch, gliding back; where the owner's news have it
                t += fmt<128>(" s%d=%d,%d,%d,%.3f,%.3f,%.3f,%.4f", p, g.busy ? 1 : 0, g.soft.loose ? 1 : 0, g.soft.blendFor > 0 ? 1 : 0, others[p].pos[0], others[p].pos[1], others[p].pos[2], others[p].heading);
            }
            const uint32_t ped = ownPed();
            if (g_session && g_session->id() >= 0)
                t += doing(g_session->id(), ped, ped ? vehicleOf(ped) : 0);
            if (g_trace) // everybody's animations, as this game has them
                for (int p = 0; g_session && p < sa_net::kMaxPlayers; ++p)
                    if (const uint32_t who = p == g_session->id() ? ped : pedOf(g_ghosts[p].ped))
                        t += " anims" + std::to_string(p) + "=" + legs::animations(who);
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (seen[p])
                    t += doing(p, pedOf(g_ghosts[p].ped), g_ghosts[p].body == Body::Foot ? 0 : carOf(g_ghosts[p].car));
            for (int p = 0; p < sa_net::kMaxPlayers; ++p) // the last bullet of everybody as this game has it
                if (const shots::Shot &b = shots::last(p); b.count)
                    t += fmt<224>(" shot%d=%u,%.1f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%u,%u", p, b.count, b.at, b.from[0], b.from[1], b.from[2], b.to[0], b.to[1], b.to[2],
                                  b.victim ? sa_guest::rd8(b.victim + n::kEntType) & n::kEntTypeMask : 0u, b.victim);
            if (static int turn = 0; g_trace && ped && g_session && !(++turn & 3)) // tests: the people of the streets, by the name every game has for them
                eachOf(a::kPedPoolPtr, n::kPedPoolStride, [&](uint32_t e, int32_t) {
                    uint32_t which = 0;
                    if (e == ped || !sa_guest::inRam(rd32(e + n::kEntMatrix), 0x40u) || std::any_of(std::begin(g_ghosts), std::end(g_ghosts), [e](const Ghost &g) { return pedOf(g.ped) == e; }) || !crowd::sharedName(e, g_session->id(), which))
                        return;
                    float at[3];
                    entityPosition(e, at);
                    const uint32_t slot = sa_guest::rd8(e + n::kPedWeaponSlot), intel = rd32(e + a::kPedIntelligence), reacts = intel ? rd32(intel + n::kIntelTasks + 8u) : 0;
                    t += fmt<192>(" c%x=%d,%.2f,%.2f,%.2f,%.0f,%u,%x,%d,", which, crowd::isCopy(e) ? 1 : 0, at[0], at[1], at[2], rdf(e + n::kPedHealth), slot < n::kWeaponSlots ? rd32(e + n::kPedWeapons + slot * n::kWeaponStride) : 0u,
                                  sa_guest::inRam(reacts, 4u) ? rd32(reacts) : 0u, vehicleOf(e) ? 1 : 0) + legs::animations(e);
                });
            if (g_trace)
                t += boom::report();
            if (g_trace && ped) // tests: the car and the person next to this player that are no player's, whoever looks after them
            {
                float mine[3];
                entityPosition(vehicleOf(ped) ? vehicleOf(ped) : ped, mine);
                const auto nearest = [&](const char *name, uint32_t pool, uint32_t stride, uint32_t health, auto &&counts) {
                    uint32_t best = 0;
                    float within = 60.0f;
                    eachOf(pool, stride, [&](uint32_t e, int32_t) {
                        float at[3];
                        if (!counts(e) || !sa_guest::inRam(rd32(e + n::kEntMatrix), 0x40u))
                            return;
                        entityPosition(e, at);
                        if (const float d = std::hypot(at[0] - mine[0], at[1] - mine[1], at[2] - mine[2]); d < within)
                            within = d, best = e;
                    });
                    if (!best)
                        return;
                    float at[3], vel[3];
                    entityPosition(best, at), readVec(best + n::kMoveSpeed, vel);
                    t += fmt<192>(" %s=%u,%.3f,%.3f,%.3f,%.2f,%.2f,%.2f,%.0f", name, best, at[0], at[1], at[2], vel[0] * kSpeedUnit, vel[1] * kSpeedUnit, vel[2] * kSpeedUnit, rdf(best + health));
                };
                nearest("car", a::kVehPoolPtr, a::kVehPoolStride, n::kVehHealth, [&](uint32_t e) {
                    return e != vehicleOf(ped) && std::none_of(std::begin(g_ghosts), std::end(g_ghosts), [&](const Ghost &g) { return g.body == Body::Car && carOf(g.car) == e; });
                });
                nearest("man", a::kPedPoolPtr, n::kPedPoolStride, n::kPedHealth, [&](uint32_t e) {
                    return e != ped && !vehicleOf(e) && std::none_of(std::begin(g_ghosts), std::end(g_ghosts), [&](const Ghost &g) { return pedOf(g.ped) == e; });
                });
            }
            if (const camview::View v = camview::readView(); v.ok)
                t += fmt<192>(" cam=%d,%.3f,%.3f,%.3f,%.4f,%.4f,%.4f", v.mode, v.pos[0], v.pos[1], v.pos[2], v.fwd[0], v.fwd[1], v.fwd[2]);
            {
                float eye[3];
                readVec(a::kCameraMatrix + n::kMatrixPos, eye);
                t += fmt<96>(" eye=%.3f,%.3f,%.3f", eye[0], eye[1], eye[2]);
            }
            t += fmt<64>(" rules=%d radio=%d", g_rules, ped && vehicleOf(ped) ? radio::station() : 0) + radio::report() + trainer::jobReport();
            t += fmt<128>(" time=%02d:%02d weather=%d,%d locked=%d", sa_guest::rd8(a::kClockHours), sa_guest::rd8(a::kClockMinutes), sa_guest::rd16s(a::kOldWeather),
                          sa_guest::rd16s(a::kNewWeather), g_missionLock ? 1 : 0);
            {
                // the game's own way into a car: 0 none, 1 as the driver, 2 as a passenger; how often it was called off; the car's model, and is it another player's
                const uint32_t driver = taskOf(ped, n::kEnterAsDriverVtbl), task = driver ? driver : taskOf(ped, n::kEnterAsPassengerVtbl), to = task ? rd32(task + n::kEnterVehicle) : 0;
                const bool theirs = to && std::any_of(std::begin(g_ghosts), std::end(g_ghosts), [to](const Ghost &g) { return g.body == Body::Car && carOf(g.car) == to; });
                t += fmt<64>(" enter=%d,%u,%d,%d", driver ? 1 : task ? 2 : 0, g_calledOff, to ? sa_guest::rd16(to + a::kEntModelIndex) : 0, theirs ? 1 : 0);
            }
            t += watch::report();
            t += cinema::report(); // [sa fork]
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (seen[p])
                    t += fmt<32>(" w%d=%d,%d", p, (others[p].flags & PlayerState::Through ? 1 : 0) + (others[p].flags & PlayerState::Watching ? 2 : 0), g_ghosts[p].through ? 1 : 0);
            int32_t cars[sa_net::kMaxPlayers] = {};
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                cars[p] = g_ghosts[p].body == Body::Car ? g_ghosts[p].car : 0;
            return t + crowd::report() + moves::report(cars) + tow::report() + train::report() + voice::report();
        }

        std::string playerName(int p)
        {
            const std::string given = g_session ? g_session->name(p) : std::string();
            return given.empty() ? ui::gametext::trf("Player {0}", {std::to_string(p + 1)}) : given;
        }

        // A number for the enabled mods that change the game, the same for the same ones in any order; 0: none. The scripts (Lua, CLEO) and
        // the game's own data files as the mods left them. Looks do not count (models, textures, sounds, colours, text), the map has its
        // own (mapmods::mapSum), and a mod's settings are not looked at.
        uint32_t modSum()
        {
            static constexpr const char *kData[] = {"DATA/HANDLING.CFG", "DATA/VEHICLES.IDE", "DATA/WEAPON.DAT", "DATA/MELEE.DAT", "DATA/PED.DAT", "DATA/PEDSTATS.DAT", "DATA/PEDS.IDE",
                                                    "DATA/CARGRP.DAT", "DATA/PEDGRP.DAT", "DATA/POPCYCLE.DAT", "DATA/SURFACE.DAT", "DATA/WATER.DAT", "DATA/SCRIPT/MAIN.SCM"};
            const mods::ModDisc *m = mods::current();
            if (!m)
                return 0;
            uint32_t sum = 0;
            const auto add = [&sum](const std::string &s) { sum += sa_util::crc32(reinterpret_cast<const uint8_t *>(s.data()), s.size()); };
            for (const char *file : kData)
                if (const std::string f = m->looseFingerprint(file); !f.empty())
                    add(file + f);
            for (const mods::ModDisc::ModReport &r : m->reports())
                for (const mods::ModDisc::FileReport &f : r.entries)
                    if (r.enabled && f.status == mods::ModDisc::FileStatus::Script)
                        if (const std::vector<uint8_t> b = sa_util::readBytes(r.dir / sa_util::pathOf(f.rel)); !b.empty())
                            sum += sa_util::crc32(b.data(), b.size());
            return sum;
        }
        // [sa fork] the mods the sums above are about, by name (sa_net_modnames.h)
        std::vector<modnames::Mod> namedMods()
        {
            std::vector<modnames::Mod> all;
            const mods::ModDisc *m = mods::current();
            for (const mods::ModDisc::ModReport &r : m ? m->reports() : std::vector<mods::ModDisc::ModReport>{})
            {
                modnames::Mod mod{modnames::shortened(r.title.empty() ? r.name : r.title), 0};
                bool counts = false;
                for (const mods::ModDisc::FileReport &f : r.entries)
                {
                    using Status = mods::ModDisc::FileStatus;
                    if (!r.enabled || (f.status != Status::Script && f.status != Status::Loaded && f.status != Status::Merged) || (f.status != Status::Script && f.ext != ".dat" && f.ext != ".ide" && f.ext != ".ipl" && f.ext != ".cfg" && f.ext != ".scm"))
                        continue;
                    counts = true;
                    if (const std::vector<uint8_t> b = sa_util::readBytes(r.dir / sa_util::pathOf(f.rel)); !b.empty())
                        mod.sum += sa_util::crc32(b.data(), b.size());
                }
                if (counts)
                    all.push_back(std::move(mod));
            }
            return all;
        }
        struct OtherMods
        {
            bool map = false, rest = false;
            double until = 0; // the names are on their way; 0: nothing to say
        };
        OtherMods g_otherMods[sa_net::kMaxPlayers];
        void sayOtherMods(int p, double now)
        {
            OtherMods &o = g_otherMods[p];
            if (!(o.until > 0) || (!modnames::g_theirs[p].known && now < o.until))
                return;
            const std::string who = playerName(p);
            const modnames::Difference d = modnames::g_theirs[p].known ? modnames::compare(modnames::g_mine, modnames::g_theirs[p].mods) : modnames::Difference{};
            std::string say;
            const auto add = [&say](const std::string &s) { say += (say.empty() ? "" : "\n") + s; };
            if (!d.there.empty())
                add(ui::gametext::trf("Only {0} has: {1}", {who, d.there}));
            if (!d.here.empty())
                add(ui::gametext::trf("{0} does not have: {1}", {who, d.here}));
            if (!d.other.empty())
                add(ui::gametext::trf("{0} has another version of: {1}", {who, d.other}));
            const bool named = !say.empty();
            if (!named)
                say = o.map && o.rest ? ui::gametext::trf("{0} has other mods: houses, roads, cars and scripts can differ", {who})
                      : o.map         ? ui::gametext::trf("{0} has other map mods: houses and roads can differ", {who})
                                      : ui::gametext::trf("{0} has other script or car mods: things can differ", {who});
            netLog(fmt<512>("player %d: only there: %s; only here: %s; another version: %s", p, d.there.c_str(), d.here.c_str(), d.other.c_str()));
            trainer::showToast(say, named ? 12.0f : 8.0f);
            o = {};
        }
        // who came has other mods: one notice
        void compareMods(const sa_net::ModEvent &e)
        {
            if (e.count != 2 || e.whole != 3)
                return;
            const bool map = e.value[0] != mapmods::mapSum(), rest = e.value[1] != g_modSum;
            if (!map && !rest)
                return;
            netLog(fmt<256>("player %d has other mods:%s%s", e.from, map ? " map" : "", rest ? " scripts or data" : ""));
            g_otherMods[e.from] = {map, rest, sa_clock::nowMsF() + 4000.0}; // [sa fork] said with their names, sayOtherMods()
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
                else if (phase == sa_net::Phase::Joining && g_session->lost())
                {
                    netLog("connection lost, looking for the host");
                    trainer::showToast(ui::gametext::trs("Connection lost, looking for the host..."), 8.0f);
                    addNews(News::Ended, -1);
                }
                else if (phase == sa_net::Phase::Ended)
                {
                    netLog("ended: " + g_session->why());
                    const bool wasIn = g_lastPhase == sa_net::Phase::Joined;
                    trainer::showToast(ui::gametext::trs(wasIn ? "Multiplayer ended" : "No multiplayer") + ": " + ui::gametext::trs(g_session->why()) +
                                           (wasIn ? "" : " " + ui::gametext::trs("Try again: Settings > Multiplayer")),
                                       wasIn ? 6.0f : 10.0f);
                    if (wasIn)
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
                        if (!ui::mppage::multiplayerShown()) // (its list says so, and a notice would cover values)
                            trainer::showToast(ui::gametext::trf("{0} left", {g_views[p].name.empty() ? playerName(p) : g_views[p].name}));
                    addNews(came ? News::Joined : News::Left, p);
                    if (came)
                    {
                        sa_net::ModEvent map; // does it have the same streets and houses?
                        map.to = static_cast<uint8_t>(p), map.id = crowd::kEventMap, map.count = 2, map.whole = 3;
                        map.value[0] = mapmods::mapSum(), map.value[1] = g_modSum;
                        g_session->sendEvent(map);
                        for (const sa_net::ModEvent &named : coop::modNamesFor(static_cast<uint8_t>(p))) // [sa fork]
                            g_session->sendEvent(named);
                    }
                }
            g_lastPlayers = players;
            for (int p = 0; p < sa_net::kMaxPlayers; ++p) // [sa fork]
                in && players >> p & 1 ? sayOtherMods(p, sa_clock::nowMsF()) : void(g_otherMods[p] = {});
            for (int p = 0; p < sa_net::kMaxPlayers; ++p) // the name comes with the first Ping
                if (g_welcome[p] && (!g_session->name(p).empty() || sa_clock::nowMsF() > g_welcome[p]))
                {
                    g_welcome[p] = 0.0;
                    if (in && players >> p & 1 && !ui::mppage::multiplayerShown())
                        trainer::showToast(ui::gametext::trf("{0} joined", {playerName(p)}));
                }
        }

        // how high a vehicle is above its middle; the people on a bike, in an open car or behind a low roof count as well
        float roofOf(uint32_t car)
        {
            const uint32_t model = car ? sa_guest::rd16(car + a::kEntModelIndex) : 0, info = model < wideids::kModelSlots ? rd32(wideids::kModelInfoPtrs + 4u * model) : 0;
            const uint32_t box = sa_guest::inRam(info, 0x20) ? rd32(info + 0x14u) : 0; // its collision model: the box's corners at 0 and +0xC
            const float top = sa_guest::inRam(box, 0x18) ? rdf(box + 0x14u) : 0.0f;
            return std::isfinite(top) ? std::clamp(top, 1.15f, 6.0f) : 1.15f;
        }

        // [sa fork] The player's own mission may end now
        bool canLeaveMission() { return coopstory::ownMissionFree(false) && trainer::canFailMission(); }

        // game thread, once a frame
        void frame()
        {
            if (sa_clock::nowMsF() < g_awayUntil)
                return;
            if (g_waiting.load(std::memory_order_relaxed))
                g_lastGameFrame = sa_clock::nowMsF();
            const bool here = trainer::playerReady();
            freeroam::onTheWay(); // [sa fork]
            if (!g_on.load(std::memory_order_relaxed))
            {
                { // [sa fork] our co-op's offline tidy-up (the normal card back, held hints): also once the network is off
                    static const coop::Seat none[sa_net::kMaxPlayers] = {};
                    std::vector<sa_net::ModEvent> out;
                    coop::frame(false, -1, none, {}, out);
                }
                if (here)
                    rodeOffline(sa_clock::nowMsF());
                return radio::hearDriver(0, sa_clock::nowMsF()), cinema::follow(nullptr, 0, 0), wholemap::frame(openmap::mapOpen({.mod = openmap::on()}), here, sa_clock::nowMsF());
            }
            if (!here && g_hadPlayer)
                forgetWorld();
            g_hadPlayer = here;
            fight::frame(ownPed(), g_world);

            const double now = sa_clock::nowMsF();
            g_lastFrame = g_lastLoop = now, g_stoodFrom = 0;
            PlayerState me, others[sa_net::kMaxPlayers];
            bool seen[sa_net::kMaxPlayers] = {}, busy = false, enter = false;
            const bool sendable = localPlayer(me);
            watch::markOwn(me);
            fight::markFallen(me);
            int own = -1;
            bool in = false, guest = false;
            uint8_t players = 0;
            double stateAge[sa_net::kMaxPlayers] = {}, theirNow[sa_net::kMaxPlayers] = {}; // [sa fork]
            std::string names[sa_net::kMaxPlayers];
            std::vector<sa_net::CrowdPart> parts;
            std::vector<sa_net::ModEvent> events, hits, shown, thrown, coopIn, coopOut; // coop: [sa fork] sa_coop_bridge.h
            const bool ownMission = here && sa_guest::onMission() && !g_missionLock && !freeroam::noStory(); // [sa fork]
            g_missionHolds = ownMission && !(g_leaveMission && canLeaveMission());
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                if (!g_session)
                    return here ? rodeOffline(now) : void();
                g_session->hold(g_missionHolds); // nobody gets in during a mission of their own, except when this join ends it
                if (g_session->lost())
                    g_leaveMission = false;
                for (shots::Fired b; shots::takeOwn(b);) // before poll(): it leaves at once
                {
                    sa_net::ModEvent e;
                    e.id = crowd::kEventShot, e.count = 4, e.whole = 1, e.value[0] = b.weapon;
                    std::memcpy(&e.value[1], b.to, sizeof b.to);
                    g_session->sendEvent(e);
                    fight::attacked();
                }
                for (const sa_net::ModEvent &e : boom::newsOfOwn(ownPed(), stuckNames(), now))
                {
                    g_session->sendEvent(e);
                    if (e.id == crowd::kEventThrown)
                        fight::attacked();
                }
                g_session->poll(now, sendable ? &me : nullptr);
                serveMeeting(now);
                tellVotes(), serveCode(now), tellAsking(), tellWaiting();
                g_lastMe = me, g_lastMeGood = sendable;
                logChanges();
                own = g_session->id();
                players = g_session->players();
                in = g_session->phase() == sa_net::Phase::Hosting || g_session->phase() == sa_net::Phase::Joined;
                guest = own > 0 && (in || g_session->lost());
                if (g_session->phase() == sa_net::Phase::Hosting && openmap::on() != g_modInRules)
                    g_session->setRules(hostRules()); // [sa fork] the Open map mod switched on or off while hosting
                g_rules = in ? g_session->rules() : uint8_t{0};
                if (!g_session->lost()) // a lost line changes nothing about the map while the game looks for the host
                    g_mapOpen = g_rules & sa_net::WholeMap;
                for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                {
                    seen[p] = g_session->remote(p, now, others[p]);
                    stateAge[p] = g_session->stateAgeMs(p), theirNow[p] = g_session->clockOf(p, now);
                    g_answerMs[p] = g_session->answerMs(p), g_lateMs[p] = g_session->shownLateMs(p);
                    PlayerView &v = g_views[p];
                    v.here = in && (players >> p & 1), v.self = p == own;
                    v.name = v.here ? playerName(p) : std::string();
                    if (v.here)
                        names[p] = g_session->name(p);
                }
                for (sa_net::CrowdPart c; g_session->takeCrowd(c);)
                    parts.push_back(std::move(c));
                if (!in)
                    g_standing.clear(), g_stoodMinutes = 0;
                for (sa_net::ModEvent e; g_standing.take(e) || g_session->takeEvent(e);) // first what came while this game stood still
                    if (coop::isCoopEvent(e.id))
                        coopIn.push_back(e);
                    else if (e.id == crowd::kEventMap)
                    {
                        if (g_noticesOf[e.from].take(now, 4, 0.5))
                            compareMods(e);
                    }
                    else if (e.id == crowd::kEventHit || e.id == crowd::kEventHarm)
                        hits.push_back(e);
                    else if (e.id == crowd::kEventShot)
                        shown.push_back(e);
                    else if (e.id >= crowd::kEventThrown && e.id <= crowd::kEventGone)
                        thrown.push_back(e);
                    else if (e.id == crowd::kEventKilled)
                    {
                        g_diedAt[e.from] = 0, g_killSaid[e.from] = now;
                        if (e.count == 1 && e.value[0] < static_cast<uint32_t>(sa_net::kMaxPlayers) && g_noticesOf[e.from].take(now, 4, 0.5))
                        {
                            const int by = static_cast<int>(e.value[0]);
                            trainer::showToast(by == own ? ui::gametext::trf("You got {0}", {playerName(e.from)})
                                                         : ui::gametext::trf("{0} got {1}", {playerName(by), playerName(e.from)}));
                        }
                    }
                    else if (e.id == crowd::kEventBusted)
                    {
                        if (g_noticesOf[e.from].take(now, 4, 0.5))
                            trainer::showToast(ui::gametext::trf("{0} was arrested", {playerName(e.from)}));
                    }
                    else if (e.id == crowd::kEventPush && e.value[0] == crowd::kPlayersCar)
                        hits.push_back(e);
                    else if (e.id < crowd::kOwnEvents)
                        events.push_back(e);
                    else
                        addNews(News::Event, e.from, e);
            }
            trainer::setForbidden(g_rules & sa_net::NoTrainer || fight::fighting());
            // looking for the host, a mission may run: it wants its own map
            wholemap::frame(openmap::mapOpen({.guest = guest, .rule = g_mapOpen, .ownMission = sa_guest::onMission() && !g_missionLock, .mod = openmap::on()}), here, now);
            if (here)
            {
                touch::lookAtPlayer(now);
                for (const sa_net::ModEvent &e : hits)
                    if (coopstory::inScene()) // [sa fork] nobody is hurt or pushed in a cutscene
                        continue;
                    else if (e.id == crowd::kEventPush)
                        takePush(e, me, now);
                    else if (sendable && seen[e.from])
                        e.id == crowd::kEventHarm ? takeHarm(e, me, others[e.from], now) : takeHit(e, me, others[e.from], now);
                tellDeath(sendable && me.flags & PlayerState::Dead, now);
                if (!sendable) // in a train: the others are still shown around this player
                    entityPosition(rd32(a::kPlayersPed), me.pos), me.area = static_cast<uint8_t>(rd32(a::kCurrArea));
                std::copy(std::begin(others), std::end(others), g_told);
                std::copy(std::begin(seen), std::end(seen), g_toldGood);
                if (in)
                    enter = rideButton(now), takeSeat(now), letBe(now), leaveOverfull(now), leanOut(now);
                const int driver = g_rideCar && in && me.seat ? driverOf(g_rideCar) : -1;
                radio::hearDriver(driver >= 0 && g_toldGood[driver] ? g_told[driver].radio : uint8_t{0}, now, driver, driver >= 0 ? theirNow[driver] : -1.0);
                cinema::follow(driver >= 0 && g_toldGood[driver] ? &g_told[driver] : nullptr, g_rideCar, now); // [sa fork]
                watchBoarding(now); // [sa fork]
                rideThrough(others, seen, me, now); // [sa fork]
                for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                {
                    const PlayerState *s = seen[p] ? &others[p] : nullptr;
                    pose::afterSave(g_ghosts[p].posed); // [sa fork]
                    update(p, s, me, own, now);
                    acts::doorFrame(p, g_ghosts[p].body == Body::Foot && !g_ghosts[p].busy ? pedOf(g_ghosts[p].ped) : 0, acts::g_heard[p].is.is, now); // [sa fork]
                    updateBlip(p, s && !(s->flags & PlayerState::Through) ? s : nullptr, me); // who has finished a race is not there for the others
                    busy = busy || g_ghosts[p].busy || g_blips[p].busy;
                    if (std::exchange(marks::g_news[p], false) && !ui::mppage::multiplayerShown()) // [sa fork]
                        trainer::showToast(ui::gametext::trf("{0} has set a marker on the map", {g_views[p].name.empty() ? std::to_string(p + 1) : g_views[p].name}));
                    updateFlag(p);
                }
                for (int p = 0; p < sa_net::kMaxPlayers; ++p) // [sa fork] now that every vehicle is where it belongs
                    if (const Ghost &g = g_ghosts[p]; seen[p] && others[p].how & PlayerState::Upon && g.body == Body::Foot && !g.busy && !g.dead)
                        if (const uint32_t ped = pedOf(g.ped), under = carOf(carOfPlayer(others[p].ride, own)); ped && under)
                        {
                            float pos[3], vel[3];
                            upon::place(under, others[p], pos, vel), placeEntity(ped, pos, vel);
                        }
                if (const int p = crowd::lostTo(); p >= 0 && in) // [sa fork]
                    boardSoon(p, now);
                if (in && own >= 0)
                    oneCar(me, own, now); // [sa fork]
                watchLeft(seen, now), giveBackClaimed(seen, now);
                for (const sa_net::ModEvent &e : shown)
                {
                    const Ghost &g = g_ghosts[e.from];
                    const shots::Fired b{static_cast<uint8_t>(std::min(e.value[0], 255u)), {e.real(1), e.real(2), e.real(3)}};
                    if (e.count == 4 && e.whole == 1 && shots::isGun(e.value[0]) && g_shotsOf[e.from].take(now, 30, 40) && g.ped && !g.busy && !g.dead && g.body != Body::None && std::hypot(b.to[0] - g.drawn[0], b.to[1] - g.drawn[1], b.to[2] - g.drawn[2]) < 500.0f)
                        shots::fireCopy(g.ped, b, g.body != Body::Foot);
                }
                {
                    uint32_t peds[sa_net::kMaxPlayers], cars[sa_net::kMaxPlayers] = {};
                    for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                        if (const Ghost &g = g_ghosts[p]; p != own && g.body == Body::Car && !g.busy && !g.wreck && !g.through)
                            cars[p] = carOf(g.car);
                    for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                        peds[p] = p == own ? ownPed() : pedOf(g_ghosts[p].ped);
                    shots::watch(peds, own);
                    bool fair[sa_net::kMaxPlayers] = {}; // [sa fork]
                    for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                        fair[p] = seen[p] && ((others[p].flags & PlayerState::Wanted) || crowd::provoked(p, now));
                    harm::watch(peds, cars, own, fair, (g_rules & sa_net::PlayersHurt) != 0);
                    for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                        if (uint32_t body = 0, car = 0; p != own && seen[p] && harm::take(p, now, body, car))
                        {
                            sa_net::ModEvent e;
                            e.to = static_cast<uint8_t>(p), e.id = crowd::kEventHarm, e.count = car ? 2 : 1, e.whole = car ? 3 : 1, e.value[0] = body, e.value[1] = car;
                            g_pushes.push_back(e);
                        }
                    boom::Thrower from[sa_net::kMaxPlayers];
                    for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                        if (p != own && seen[p] && !(others[p].flags & PlayerState::Through) && others[p].area == me.area)
                            from[p] = {true, peds[p] && !g_ghosts[p].busy && !g_ghosts[p].dead ? g_ghosts[p].ped : 0, {others[p].pos[0], others[p].pos[1], others[p].pos[2]}};
                    boom::showTheirs(from, thrown, stuckNames(), me.pos, now);
                }
                {
                    if (watch::wants() && g_rideCar)
                        getOut();
                    uint32_t shown[sa_net::kMaxPlayers] = {};
                    for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                        if (const Ghost &g = g_ghosts[p]; g.body != Body::None && !g.busy)
                            shown[p] = g.body == Body::Foot ? pedOf(g.ped) : carOf(g.car);
                    const bool free = sendable && me.area == 0 && me.health > 0 && !g_rideCar && (g_missionLock || !sa_guest::onMission() || freeroam::noStory());
                    watch::frame({in, free, seen, others, shown, g_world, now});
                    if (const int p = g_goTo.exchange(-1); in && p >= 0 && p != own)
                        visit(p, free, me, seen[p] ? &others[p] : nullptr);
                    noticeDeaths(seen, others, now), tellArrest();
                }
                if (in && g_leaveMission) // [sa fork] the host has let this player in
                {
                    if (!ownMission || own == 0)
                        g_leaveMission = false;
                    else if (canLeaveMission() && trainer::failMission())
                    {
                        g_leaveMission = false;
                        netLog("the own mission ends: this player has joined");
                        trainer::showToast(ui::gametext::trs("Your own mission has ended, so that you can join. You can start it again later."), 8.0f);
                    }
                }
                lockMissions(in && (!freeroam::noStory() || fight::fighting()) && !coop::storyTogether()); // [sa fork] Story together: the host's stay open; without it the one it was on when it opened the game goes on, and none after it // a fight: the save disks of free roam are away as well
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
            noteConditions(seen, others);
            std::vector<sa_net::CrowdOne> mine;
            if (here)
            {
                int32_t taken[sa_net::kMaxPlayers * 2];
                for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                    taken[2 * p] = g_ghosts[p].ped, taken[2 * p + 1] = g_ghosts[p].body == Body::Car ? g_ghosts[p].car : 0; // a rider may sit in a car of ours
                touch::Passing passing[sa_net::kMaxPlayers];
                for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                    passing[p] = g_ghosts[p].passing;
                crowd::Around around{own, in, me, seen, others, taken, sizeof taken / sizeof *taken, passing, g_answerMs, stateAge, enter, now, names};
                events = crowd::update(around, parts, events, mine);
                {
                    int32_t cars[sa_net::kMaxPlayers] = {};
                    for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                        cars[p] = p != own && g_ghosts[p].body == Body::Car && !g_ghosts[p].wreck && !g_ghosts[p].seat ? g_ghosts[p].car : 0;
                    tow::place(cars, now), moves::show(cars, now);
                }
                g_modelsWanted.frame([](int model) { return tryRun(kModelDone, {i(model)}); });
                for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                    g_ghosts[p].passing = passing[p];
                events.insert(events.end(), g_pushes.begin(), g_pushes.end());
                g_pushes.clear();
            }
            { // [sa fork] Trash Talk, Emotes, Wingman and the host's mod switches (sa_coop_bridge.h)
                coop::Seat seats[sa_net::kMaxPlayers];
                for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                {
                    const PlayerState &s = p == own ? me : others[p];
                    seats[p].member = players >> p & 1;
                    if (!(p == own ? sendable : seen[p]) || !(players >> p & 1))
                        continue;
                    const Ghost &g = g_ghosts[p];
                    seats[p] = {true, (s.flags & PlayerState::InVehicle) != 0, s.pos[0], s.pos[1], s.pos[2], static_cast<float>(s.health), (s.flags & PlayerState::Firing) != 0,
                                p != own && !g.busy && !g.dead && (g.body == Body::Foot || g.body == Body::Ride) && pedOf(g.ped) ? g.ped : 0,
                                p != own && !g.busy && g.body == Body::Car && carOf(g.car) ? g.car : 0, s.area,
                                p != own && (s.flags & PlayerState::Paused || stateAge[p] > 1500.0), (s.flags & PlayerState::Dead) != 0 || (p == own && arrested()), p != own && mayHurt(p),
                                p != own && !g.busy && !g.dead && pedOf(g.ped) ? g.ped : 0, true};
                }
                coop::frame(in && here, own, seats, coopIn, coopOut);
            }
            std::lock_guard<std::mutex> lock(g_mutex);
            for (const sa_net::ModEvent &e : coopOut) // [sa fork]
                g_session->sendEvent(e);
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
                const int from = watch::watched(); // a watcher counts from the one watched
                const PlayerState &here = from >= 0 && seen[from] ? others[from] : me;
                t.away = std::hypot(others[p].pos[0] - here.pos[0], others[p].pos[1] - here.pos[1], others[p].pos[2] - here.pos[2]);
                t.riding = g.body == Body::Ride ? g.car == carOfPlayer(own, own) : g_rideCar && g.car == g_rideCar;
                t.entity = g.body == Body::Foot ? pedOf(g.ped) : carOf(g.car);
                t.on = t.entity != 0 && !(g.body == Body::Ride && t.riding) && !g.unseen;
                t.foot = g.body == Body::Foot;
                t.health = std::clamp(static_cast<float>(others[p].health) / static_cast<float>(others[p].fullHealth ? others[p].fullHealth : 100), 0.0f, 1.0f);
                t.is = others[p].flags & PlayerState::Dead ? TR_NOOP("Dead") : others[p].flags & PlayerState::Paused ? TR_NOOP("Paused") : others[p].flags & PlayerState::Wanted ? TR_NOOP("Wanted") : "";
                t.up = t.foot ? 1.1f : roofOf(t.entity) + (g.body == Body::Ride ? 0.95f : 0.45f);
                for (int k = 0; k < 3; ++k)
                    t.at[k] = g.drawn[k];
            }
            g_report = report(now, sendable ? &me : nullptr, seen, others);
            if (g_trace)
                std::fprintf(g_trace, "%s\n", g_report.c_str());
            const sa_net::Phase phase = g_session->phase();
            if (!busy && !watch::away() && !fight::fighting() && !crowd::copiesLeft() && !g_modelsWanted.size() && !boom::anyCopies() && (phase == sa_net::Phase::Off || phase == sa_net::Phase::Ended))
            {
                boom::forgetThings(), wheels::forget();
                g_on = false; // the ghosts are gone: back to one atomic read a frame
                for (PlayerView &v : g_views)
                    v = {};
            }
        }

        // what this player chose for the games they host
        // Hidden test runs play with each other without anybody at the page: the trainer is allowed and nobody is asked, as long as nothing else is saved
        bool openForTests() { return ps2control::hiddenMode() && sa_env::is1("SA_NET_OPEN"); }
        bool hostChose(const char *key, bool usual)
        {
            const std::string v = settings::state(key);
            return v.empty() ? usual : v == "1";
        }
        uint8_t savedRules()
        {
            return static_cast<uint8_t>((hostChose("net.trainer", openForTests()) ? 0 : sa_net::NoTrainer) | (settings::state("net.hurt") == "1" ? sa_net::PlayersHurt : 0) |
                                        (settings::state("net.map") == "0" ? 0 : sa_net::WholeMap));
        }
        // [sa fork] what a host sends: the saved choices, with the map open when the Open map mod is on. g_mutex is held.
        uint8_t hostRules()
        {
            g_modInRules = openmap::on();
            return static_cast<uint8_t>(savedRules() | (g_modInRules ? sa_net::WholeMap : 0));
        }
        // A phone with another app in front: both loops of the game stand, but the system lets the program run on for a while. This
        // thread only answers the others meanwhile, so the host's game stays up as long as that lasts. It ends with the session.
        void pollStanding(double now, bool here);
        void serveInBackground()
        {
            constexpr double kStandsMs = 1000.0;
            if (g_keeping.exchange(true))
                return;
            std::thread([] {
                while (g_on.load())
                {
                    const bool stands = sa_clock::nowMsF() - g_lastLoop > kStandsMs;
                    if (std::unique_lock<std::mutex> lock(g_mutex); stands && g_session)
                        pollStanding(sa_clock::nowMsF(), g_hadPlayer);
                    std::this_thread::sleep_for(std::chrono::milliseconds(stands ? 30 : 250));
                }
                g_keeping = false;
            }).detach();
        }

        // ---- the host's door ----
        sa_net::Key installSecret() // made once, never leaves this device
        {
            std::string hex = settings::state("net.key");
            if (hex.size() != 64)
            {
                std::random_device random;
                hex.clear();
                for (int i = 0; i < 8; ++i)
                    hex += fmt<16>("%08x", static_cast<unsigned>(random()));
                settings::setState({{"net.key", hex}});
            }
            sa_util::Sha256 s;
            s.update(reinterpret_cast<const uint8_t *>(hex.data()), hex.size());
            return sa_net::seal::digest(s);
        }
        // "9f02...:CJ,17aa...:Ryder": who it is and the name at that time (a name has no , or :)
        std::vector<sa_net::Session::Visitor> savedBlocked()
        {
            std::vector<sa_net::Session::Visitor> all;
            for (const std::string &one : sa_util::split(settings::state("net.blocked"), ','))
                if (const size_t eq = one.find(':'); eq == 16)
                    all.push_back({std::strtoull(one.substr(0, 16).c_str(), nullptr, 16), sa_net::playerNameFrom(one.substr(17))});
            return all;
        }
        void saveBlocked(const std::vector<sa_net::Session::Visitor> &all)
        {
            constexpr size_t kMost = 100; // the oldest go
            std::string t;
            for (size_t i = all.size() > kMost ? all.size() - kMost : 0; i < all.size(); ++i)
                t += (t.empty() ? "" : ",") + fmt<32>("%016llx:", static_cast<unsigned long long>(all[i].who)) + all[i].name;
            settings::setState({{"net.blocked", t}});
        }
        void applyBlocked() // g_mutex is held
        {
            std::vector<uint64_t> who;
            for (const auto &v : savedBlocked())
                who.push_back(v.who);
            g_session->setBlocked(who);
        }

        // ---- the meeting point ----
        sa_net::Meet::Setup meetSetup()
        {
            sa_net::Meet::Setup s;
            s.url = sa_net::meetAddress();
            s.loopback = s.url.rfind("http://", 0) == 0; // a test's server, on this computer
            for (const std::string &t : sa_util::split(s.loopback ? sa_env::strOr("SA_NET_STUN") : std::string(), ','))
                if (sa_net::Address a; sa_net::parseAddress(t, false, a))
                    s.stun.push_back(a);
            return s;
        }
        // g_mutex is held. A host whose friends may come over the internet opens its room; anybody else has none.
        void openRoom()
        {
            const bool online = friendsOnline();
            g_session->setNearOnly(meetKnown() && !online);
            g_meetOn = online && g_meet.start(true, g_code, g_gameVersion, meetSetup());
            if (!g_meetOn)
                g_meet.stop();
        }
        // g_mutex is held, a host
        void useCode(const std::string &code)
        {
            g_session->changeCode(code);
            g_code = sa_net::cleanCode(code);
            openRoom();
        }
        // g_mutex is held. A code for the internet runs out after an hour (net/invite.h): a host makes the next one. Who is in stays, everybody else
        // needs the new one.
        void serveCode(double now)
        {
            static double next = 0, since = 0; // since: it has run out, but somebody is just coming in
            if (now < next || g_session->phase() != sa_net::Phase::Hosting)
                return;
            next = now + 1000.0;
            if (ownCodeLeft() != 0 || sa_net::cleanCode(settings::state("net.code")) != g_code)
                return void(since = 0);
            constexpr double kWaitMs = 600000.0; // not for ever: somebody could knock all the time
            if (!since)
                since = now;
            if ((g_meet.busy() || g_session->somebodyComes()) && now - since < kWaitMs)
                return;
            since = 0;
            useCode(makeOwnCode());
            trainer::showToast(ui::gametext::trf("New join code: {0}. The old one has run out.", {shownCode(g_code)}), 10.0f);
        }
        // g_mutex is held. A host: somebody wants in. The card only leads to the question, so no press by accident lets a stranger in
        void tellAsking()
        {
            static std::vector<uint64_t> shown;
            static bool up = false;
            std::vector<uint64_t> who;
            std::string name;
            if (g_session->phase() == sa_net::Phase::Hosting)
                for (const sa_net::Session::Visitor &v : g_session->asking())
                    who.push_back(v.who), name = v.name;
            const bool seen = ui::mppage::multiplayerShown(); // the page has the question on top
            const bool same = who == shown;
            const bool more = std::any_of(who.begin(), who.end(), [](uint64_t w) { return std::find(shown.begin(), shown.end(), w) == shown.end(); });
            shown = who;
            if (seen || who.empty())
            {
                if (std::exchange(up, false))
                    ui::askcard::hideCard();
                return;
            }
            if (up && !more && same && ui::askcard::cardUp()) // it is there already. Gone, and still unanswered: it comes back
                return;
            ui::askcard::Ask ask;
            ask.title = who.size() == 1 ? ui::gametext::trf("{0} wants to join your game", {name}) : ui::gametext::trf("{0} players want to join your game", {std::to_string(who.size())});
            ask.text = TR_NOOP("Press {0} to answer"), ask.textPad = TR_NOOP("Hold {0} to answer"), ask.textTouch = TR_NOOP("Tap here to answer");
            ask.key = platform::KEY_Y, ask.leads = ask.stays = true, ask.seconds = 3600.0;
            ask.onYes = [] { ui::mppage::showMultiplayer(false); };
            ui::askcard::showCard(std::move(ask));
            up = true;
            if (more)
                trainer::playFrontendSound(1); // the trainer's "on"
        }
        // g_mutex is held. A guest whom the host has to let in
        void tellWaiting()
        {
            static bool up = false;
            const bool waits = g_session->waitsForYes() && !ui::mppage::multiplayerShown(); // the page says it too
            if (waits == up)
                return;
            up = waits;
            if (!waits)
                return ui::askcard::hideCard();
            ui::askcard::Ask ask; // it stays until the host has answered: the question often comes while this game still loads
            ask.title = waitingLine(g_hostName);
            ask.text = TR_NOOP("Press {0} to give up"), ask.textPad = TR_NOOP("Hold {0} to give up"), ask.textTouch = TR_NOOP("Tap here to give up");
            ask.key = platform::KEY_Y, ask.leads = ask.stays = true, ask.seconds = 3600.0;
            ask.onYes = [] { ui::mppage::showMultiplayer(false); };
            ui::askcard::showCard(std::move(ask));
        }
        // g_mutex is held; after the session's own poll
        void serveMeeting(double now)
        {
            if (!g_meetOn.load(std::memory_order_relaxed))
                return;
            sa_net::MeetCard own;
            own.name = g_session->name(0), own.maxPlayers = g_session->maxPlayers(), own.locked = g_session->locked();
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                own.players += g_session->players() >> p & 1;
            g_meet.poll(*g_session, now, own);
            if (g_meet.accepted() && g_session->phase() == sa_net::Phase::Ended)
                g_meetEnd = g_meet.state() == sa_net::Meeting::NoWay ? sa_net::Meeting::NoWay : sa_net::Meeting::Off, g_meet.stop(), g_meetOn = false;
        }

        // [sa fork] "" or why this game cannot host or join from the mission it is on
        const char *missionInTheWay(bool host)
        {
            if (!trainer::playerReady() || !sa_guest::onMission() || g_missionLock || freeroam::noStory()) // in free roam side jobs go on while connected
                return "";
            const bool shares = !trainer::missionReplay() && !::gtasa::coop::playerTwoActive(); // neither is a mission of the story as it is
            return (host ? shares && coopstory::ownMissionFree(true) : canLeaveMission()) ? "" : "Not at this moment of the mission. Try again when you can move, or after it.";
        }

        // "" or why not; any thread. A guest's `where`: one address or several (an invite's), or "meet": the game lookUpCode() has found; `forMs`: how long it asks them, 0: for ever
        std::string startSession(bool host, const std::string &where, int players, const std::string &typedCode, double forMs = 0.0)
        {
            sa_net::Address at;
            sa_net::Invite in;
            const bool meet = !host && where == "meet";
            if (host ? !sa_net::parseAddress(where, true, at) : !meet && !sa_net::parseInvite(where, in))
                return "That is no address. It looks like 192.168.1.20";
            const std::string code = host ? typedCode : typedCode.empty() || in.fromJoinCode ? in.code : sa_net::secretOf(typedCode); // [sa fork] a join code brings its own
            if (!trainer::guestAvailable())
                return "Multiplayer needs the trainer hook (SA_TRAINER=0 switches it off).";
            if (const char *no = missionInTheWay(host); *no) // [sa fork]
                return no;
            const uint32_t mods = modSum();
            std::vector<modnames::Mod> named = namedMods(); // [sa fork]
            std::lock_guard<std::mutex> lock(g_mutex);
            g_waiting = false, g_modSum = mods;
            modnames::g_mine = std::move(named); // [sa fork]
            if (!g_session)
                g_session = std::make_unique<sa_net::Session>(g_gameVersion);
            std::string why;
            g_session->setSecret(installSecret());
            if (!meet)
                g_meet.stop(), g_meetOn = false;
            g_meetEnd = sa_net::Meeting::Off;
            if (!(host ? g_session->host(at, players, code, why) : meet ? g_session->joinOpen(code, why, forMs) : g_session->join(in.at, code, why, forMs)))
                return why;
            g_hostName = meet ? g_meet.card().name : std::string();
            if (meet)
                g_meet.accept();
            else if (g_finder && !host)
                for (const sa_net::FoundGame &f : g_finder->games())
                    if (in.at.size() == 1 && f.at == in.at[0])
                        g_hostName = f.name;
            g_session->setName(ownName());
            g_code = host ? sa_net::cleanCode(code) : std::string();
            g_hostAt = {at.ip, host ? g_session->port() : uint16_t{0}};
            // a game others take part in is not the one the achievements were made for
            achievements::cheatUsed("multiplayer");
            if (host)
                g_session->setRules(hostRules()), g_session->setGuard(false, askFirst()), applyBlocked(), openRoom();
            g_lastPhase = g_session->phase();
            g_lastPlayers = 0;
            std::fill(std::begin(g_welcome), std::end(g_welcome), 0.0);
            g_on = true, g_lastLoop = sa_clock::nowMsF();
            if (platform::shareIsSheet()) // a phone or a tablet
                serveInBackground();
            if (host)
            {
                openRouterPort(g_session->port()); // [sa fork] our join code: the router's address
                addNews(News::Started, 0);
                (void)sa_net::localNetworkRefused(); // an Apple device asks the player now, not when the first friend knocks
            }
            else
                ++g_joins;
            g_leaveMission = !host; // [sa fork]
            netLog(host ? fmt<256>("hosting on UDP port %u for up to %d players", g_session->port(), g_session->maxPlayers()) : std::string("joining"));
            return {};
        }
        // the port of `where`, or the next free one: another game on this computer may have it
        std::string hostOnFreePort(const sa_net::Address &first, int players, const std::string &code)
        {
            std::string why;
            for (int p = 0; p < sa_net::kPorts; ++p)
            {
                const sa_net::Address at{first.ip, static_cast<uint16_t>(first.port + p)};
                if (why = startSession(true, at.ip ? sa_net::addressText(at) : std::to_string(at.port), players, code); why.empty())
                    break;
            }
            return why;
        }

        // The launcher's "join with the code": joins when the game is found (SA_NET_AUTOJOIN=0: the Multiplayer page asks first)
        void lookUpPlanned(const std::string &code)
        {
            const std::string why = lookUpCode(code);
            if (!why.empty())
                return trainer::showToast(ui::gametext::trs("No multiplayer") + ": " + ui::gametext::trs(why) + " " + ui::gametext::trs("Try again: Settings > Multiplayer"), 10.0f);
            trainer::showToast(ui::gametext::trs("Multiplayer: looking for your friend's game..."), 6.0f);
            std::lock_guard<std::mutex> lock(g_mutex);
            g_meetAsked = true;
        }

        // SA_NET_WAIT: hosts or joins once, when the player has stood in the world for a moment; until then a notice says what it waits for
        void startWhenReady(double now)
        {
            static double since = 0, mission = 0;
            static bool told = false, toldMission = false;
            constexpr double kSettleMs = 2000.0;
            const bool menu = sa_guest::rd8(a::kMenuActive) != 0;
            if (!trainer::playerReady() || menu || sa_guest::rd8(a::kFadeValue) > 0 || now - g_lastGameFrame > 500.0)
            {
                since = mission = 0;
                if (!told) // the game loads the last save by itself, or begins a new one
                    told = true, trainer::showToast(ui::gametext::trs("Multiplayer starts by itself when you are in the game."), 8.0f);
                return;
            }
            if (*missionInTheWay(g_planned.host)) // [sa fork]
            {
                since = 0;
                if (!mission)
                    mission = now;
                if (!toldMission && now - mission > kSettleMs)
                    toldMission = true, trainer::showToast(ui::gametext::trs("Finish your mission: multiplayer starts after it"), 10.0f);
                return;
            }
            mission = 0;
            if (!since)
                since = now;
            if (now - since < kSettleMs)
                return;
            g_waiting = false;
            const Planned p = std::move(g_planned);
            if (!p.host && p.where == "meet")
                return lookUpPlanned(p.code);
            sa_net::Address asked;
            std::string why;
            if (p.host)
                why = sa_net::parseAddress(p.where, true, asked) ? hostOnFreePort(asked, p.players, p.code) : startSession(true, p.where, p.players, p.code);
            else
                why = startSession(false, p.where, 0, p.code, sa_net::Session::kLookMs);
            if (!why.empty())
            {
                netLog("multiplayer did not start: " + why);
                return trainer::showToast(ui::gametext::trs("No multiplayer") + ": " + ui::gametext::trs(why) + " " + ui::gametext::trs("Try again: Settings > Multiplayer"), 10.0f);
            }
            if (!p.host)
                return trainer::showToast(ui::gametext::trs("Multiplayer: looking for your friend's game..."), 6.0f);
            std::lock_guard<std::mutex> lock(g_mutex);
            trainer::showToast(g_hostAt.port == asked.port ? ui::gametext::trs("Multiplayer: your game is open")
                                                           : ui::gametext::trs("Your game is open, but its address is another one now. Send a new invite: Settings > Multiplayer"),
                               g_hostAt.port == asked.port ? 5.0f : 12.0f);
        }

        // A guest who finds nobody: after ten seconds the player reads why, as far as this device can tell. The session goes on asking
        // meanwhile; this only looks beside it, at all addresses at once. Main thread, every picture.
        void watchJoining(double now)
        {
            constexpr double kFirstMs = 10000.0 - sa_net::kReachMs, kAgainMs = 10000.0;
            static int of = 0; // the join (and whether its host was lost) the answer belongs to; 0: none
            static bool told = false;
            std::vector<sa_net::Address> to;
            bool code = false, lost = false;
            if (g_on.load(std::memory_order_relaxed))
                if (std::lock_guard<std::mutex> lock(g_mutex); g_session && g_session->phase() == sa_net::Phase::Joining && !g_session->open())
                    to = g_session->asks(), code = g_session->hasCode(), lost = g_session->lost();
            const int now_of = to.empty() ? 0 : g_joins * 2 + lost;
            if (now_of != of)
            {
                of = now_of, told = false;
                g_noWay = {}, g_reachAt = now + kFirstMs;
                g_reach.stop();
            }
            if (!of || (trainer::playerReady() && g_missionHolds)) // in a mission nobody is asked
                return;
            if (g_reach.done())
            {
                g_noWay = g_reach.result();
                g_reach.stop();
                g_reachAt = now + kAgainMs;
                if (g_noWay.good()) // it will be in any moment
                    g_noWay = {};
                else
                {
                    if (!told)
                        netLog(std::string("nobody yet: ") + sa_net::reachLine(g_noWay.what));
                    if (!told && !lost)
                        trainer::showToast(ui::gametext::trs(sa_net::reachLine(g_noWay.what)) + " " + ui::gametext::trs("What to check: Settings > Multiplayer"), 12.0f);
                    told = true;
                }
            }
            else if (!g_reach.running() && now >= g_reachAt)
                g_reach.start(to, g_gameVersion, code);
        }

        void endSession()
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (!g_session)
                return;
            if (g_session->phase() == sa_net::Phase::Hosting || g_session->phase() == sa_net::Phase::Joined)
                addNews(News::Ended, -1);
            g_session->leave();
            closeRouterPort(); // [sa fork]
            g_meet.stop(), g_meetOn = false, g_meetEnd = sa_net::Meeting::Off;
            g_lastPhase = sa_net::Phase::Off;
            g_lastPlayers = 0;
            std::fill(std::begin(g_welcome), std::end(g_welcome), 0.0);
        }

        int chosenPlayers() { return sa_env::intClamped("SA_NET_PLAYERS", sa_net::kUsualPlayers, 2, sa_net::kMaxPlayers); }

        void command(const std::string &args, ps2control::Reply reply)
        {
            std::string verb, rest;
            sa_util::splitVerb(args, verb, rest);
            if (verb == "host" || verb == "join")
            {
                std::string where, code; // several addresses: with commas, no spaces
                sa_util::splitVerb(rest, where, code);
                const std::string why = startSession(verb == "host", where, chosenPlayers(), code.empty() ? sa_env::strOr("SA_NET_CODE") : code);
                return reply(why.empty() ? "ok" : "error " + why);
            }
            if (verb == "leave")
                return endSession(), reply("ok");
            if (verb == "look")
            {
                const std::string why = lookUpCode(rest);
                return reply(why.empty() ? "ok" : "error " + why);
            }
            if (verb == "yes")
            {
                const std::string why = joinFound();
                return reply(why.empty() ? "ok" : "error " + why);
            }
            if (verb == "who")
                return chooseFriendsOnline(rest == "code"), reply("ok");
            if (verb == "guard" || verb == "kick" || verb == "let")
            {
                std::string one, two;
                sa_util::splitVerb(rest, one, two);
                if (verb == "guard")
                    lockGame(one == "1"), setAskFirst(two == "1");
                else if (verb == "let")
                    answerVisitor(std::strtoull(one.c_str(), nullptr, 16), two == "1");
                else
                    kickPlayer(std::atoi(one.c_str()), 0, two == "block");
                return reply("ok");
            }
            if (verb == "rules") // tests, this run only: 1 no trainer, 2 players hurt each other, 4 whole map open
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                if (!g_session || g_session->phase() != sa_net::Phase::Hosting)
                    return reply("error only the host chooses");
                g_session->setRules(static_cast<uint8_t>(std::atoi(rest.c_str()) & sa_net::AllRules));
                return reply("ok");
            }
            if (verb == "codeage") // tests: the saved code is so many seconds old
                return settings::setState({{"net.codetime", std::to_string(std::time(nullptr) - std::atoi(rest.c_str()))}}), reply("ok");
            if (verb == "map")
                return reply(wholemap::report());
            if (verb == "away") // tests: what a phone does when another app comes to the front
                return g_awayUntil = sa_clock::nowMsF() + 1000.0 * std::atof(rest.c_str()), serveInBackground(), reply("ok");
            if (verb == "goto") // [sa fork] as "Go to this player" on the page
                return g_goTo = std::atoi(rest.c_str()), reply("ok");
            if (verb == "ride" || verb == "out")
            {
                const bool in = verb == "ride";
                const int seat = rest.empty() ? -1 : std::atoi(rest.c_str()); // tests: 0 the front one, 1 and 2 the back ones
                trainer::postGuest([in, seat, reply](uint32_t, uint32_t, int) {
                    const trainer::GuestStep done;
                    if (!in)
                        return getOut(), reply("ok"), done;
                    const std::string why = getIn(seat);
                    reply(why.empty() ? "ok" : "error " + why);
                    return done;
                });
                return;
            }
            std::lock_guard<std::mutex> lock(g_mutex);
            if (verb == "trace") // tests: a line for every frame into a file; without a name: no more
            {
                if (g_trace)
                    std::fclose(g_trace);
                g_trace = rest.empty() ? nullptr : std::fopen(rest.c_str(), "w");
                return reply(rest.empty() || g_trace ? "ok" : "error cannot write there");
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
                return reply("error usage: net [host [ADDRESS:]PORT | join ADDRESS:PORT | leave | look CODE | yes | who near|code | guard LOCKED ASK | kick N [block] | let WHO 0|1 | ride [SEAT] | out | rules 0..7 | map | away SECONDS | link DELAY_MS JITTER_MS LOSS_PERCENT | trace FILE]");
            static const char *const kMeeting[] = {"off", "asking", "open", "silent", "nogame", "found", "waiting", "trying", "noway", "otherversion"};
            std::string meeting = fmt<96>(" meet=%s requests=%d card=%d/%d", kMeeting[static_cast<int>(g_meetOn ? g_meet.state() : g_meetEnd)], g_meet.requests(), g_meet.card().players, g_meet.card().maxPlayers);
            if (g_session)
                for (const auto &v : g_session->asking())
                    meeting += fmt<96>(" asks=%016llx:%s", static_cast<unsigned long long>(v.who), v.name.c_str());
            if (!g_session || !g_on)
                return reply("ok off" + meeting + (g_session && !g_session->why().empty() ? " (" + g_session->why() + ")" : std::string()));
            static const char *const kPhase[] = {"off", "hosting", "joining", "joined", "ended"};
            const char *const phase = g_session->lost() ? "looking" : kPhase[static_cast<int>(g_session->phase())];
            const sa_net::Counters &c = g_session->counters();
            reply(fmt<512>("ok %s id=%d players=%u ping=%.0f sent=%llu received=%llu bad=%llu strange=%llu limited=%llu sentkb=%llu version=%u", phase,
                           g_session->id(), g_session->players(), g_session->pingMs(), static_cast<unsigned long long>(c.sent),
                           static_cast<unsigned long long>(c.received), static_cast<unsigned long long>(c.bad), static_cast<unsigned long long>(c.strange),
                           static_cast<unsigned long long>(c.limited), static_cast<unsigned long long>(c.sentBytes / 1000), g_gameVersion) +
                  meeting + g_report);
        }
    }

    void install(PS2Runtime &runtime, const std::string &version)
    {
        wholemap::install(runtime);
        shots::install(runtime), harm::install(runtime);
        boom::install(runtime);
        wheels::install(runtime), moves::install(runtime);
        radio::install(runtime);
        legs::install(runtime);
        core::hook::replace(runtime, n::kFnMarkTarget, &markTargetHook, g_markTarget, "net");
        core::hook::replace(runtime, n::kFnClearSpace, &clearSpaceHook, g_clearSpace, "net");
        g_version = version;
        g_gameVersion = sa_util::crc32(reinterpret_cast<const uint8_t *>(version.data()), version.size());
        trainer::addFrameCallback(frame);
        ps2control::addCommand("net", command);
        const char *host = sa_env::nonEmpty("SA_NET_HOST"), *join = sa_env::nonEmpty("SA_NET_JOIN");
        if (!host && !join)
            return;
        const int players = chosenPlayers();
        if (!(host && join) && (sa_env::is1("SA_NET_WAIT") || (join && std::string(join) == "meet")))
        {
            g_planned = {host != nullptr, host ? host : join, sa_env::strOr("SA_NET_CODE"), players};
            g_waiting = true;
            return netLog("multiplayer waits for the player to be in the world");
        }
        const std::string why = host && join ? "SA_NET_HOST and SA_NET_JOIN are both set: only one can be"
                                             : startSession(host != nullptr, host ? host : join, players, sa_env::strOr("SA_NET_CODE"));
        if (!why.empty())
            netLog("multiplayer stays off: " + why);
    }

    namespace
    {
        // g_mutex is held. A vote to kick: a short message in the game, the answer is on the page (no key could be hit by accident)
        void tellVotes()
        {
            sa_net::Session::VoteNews n;
            while (g_session->takeVoteNews(n))
            {
                using News = sa_net::Session::VoteNews;
                const int own = g_session->id();
                if (n.what == News::Refused)
                {
                    static const char *const kWhy[] = {"", TR_NOOP("Another vote runs now."), TR_NOOP("A vote needs at least three players."), TR_NOOP("This player cannot be voted on."),
                                                       TR_NOOP("You can start a vote every two minutes."), TR_NOOP("There was a vote about this player. Wait five minutes.")};
                    static_assert(std::size(kWhy) == static_cast<size_t>(sa_net::Ballot::Answer::Count), "one line per answer");
                    g_voteNote = kWhy[static_cast<size_t>(n.why)], g_voteNoteUntil = sa_clock::nowMsF() + 10000.0;
                }
                else if (n.what == News::Kicked)
                    trainer::showToast(ui::gametext::trf("The players voted to kick {0}", {n.vote.targetName}));
                else if (n.what == News::Stays)
                    trainer::showToast(n.vote.target == own ? ui::gametext::trs("The vote is over: you stay") : ui::gametext::trf("The vote is over: {0} stays", {n.vote.targetName}));
                else if (n.vote.by != own && !ui::mppage::multiplayerShown())
                    trainer::showToast(n.vote.target == own ? ui::gametext::trs("The others vote whether to kick you")
                                                            : ui::gametext::trf("{0} wants to kick {1}.", {n.vote.byName, n.vote.targetName}) + " " + ui::gametext::trs("Answer: Settings > Multiplayer"),
                                       8.0f);
            }
        }
        // g_mutex is held. The pause menu: the others go on seeing this player, and their car keeps the friends who ride along.
        void pollStanding(double now, bool here)
        {
            PlayerState still = g_lastMe;
            std::fill(std::begin(still.vel), std::end(still.vel), 0.0f);
            still.flags = static_cast<uint16_t>((still.flags & ~(PlayerState::Firing | PlayerState::Aiming)) | PlayerState::Paused);
            if (here)
                clockGoesOn(now);
            g_session->poll(now, here && g_lastMeGood ? &still : nullptr);
            if (here)
                if (const std::vector<sa_net::CrowdOne> crowd = crowd::stillCrowd(now); !crowd.empty()) // [sa fork]
                    g_session->sendCrowd(crowd, now);
            for (sa_net::ModEvent e; g_session->takeEvent(e);) // [sa fork] net/standing.h
            {
                bool first = true;
                uint16_t sub = 0;
                if (e.id == crowd::kEventBoom && e.value[0] >> 8) // the bang is old, but the thing is gone
                    e.id = crowd::kEventGone, e.count = 1;
                const bool stale = e.id == crowd::kEventBoom || e.id == crowd::kEventPath || e.id == crowd::kEventShot || e.id == crowd::kEventHit || e.id == crowd::kEventHarm || e.id == crowd::kEventPush;
                const auto kind = coop::isCoopEvent(e.id) ? coop::waits(e, first, sub) : stale ? sa_net::Standing::Kind::Stale : sa_net::Standing::Kind::Keep;
                g_standing.add(e, kind, first, sub);
            }
            serveMeeting(now);
            tellVotes(), serveCode(now), tellAsking(), tellWaiting();
        }
    }

    void keepAlive()
    {
        constexpr double kIdleMs = 250.0;
        const double now = sa_clock::nowMsF();
        if (now < g_awayUntil)
            return;
        if (g_finder && now - g_lastLook > 2000.0) // the page was closed
            g_finder.reset();
        if (g_waiting.load(std::memory_order_relaxed))
            startWhenReady(now);
        watchJoining(now);
        if (g_meetOn.load(std::memory_order_relaxed))
        {
            std::unique_lock<std::mutex> lock(g_mutex);
            if (!g_on.load(std::memory_order_relaxed))
                serveMeeting(now); // a guest who only looks whose game it is
            if (g_meetAsked && (g_meet.state() == sa_net::Meeting::Found || g_meet.state() == sa_net::Meeting::NoGame || g_meet.state() == sa_net::Meeting::Silent || g_meet.state() == sa_net::Meeting::OtherVersion))
            {
                g_meetAsked = false;
                // "Start and join" in the launcher was the yes; only a locked game or a fault is shown on the page
                const bool go = g_meet.state() == sa_net::Meeting::Found && !g_meet.card().locked && sa_env::defaultOn("SA_NET_AUTOJOIN");
                const std::string name = go ? g_meet.card().name : std::string();
                lock.unlock();
                if (go && joinFound().empty())
                    trainer::showToast(ui::gametext::trf("Multiplayer: joining the game of {0}...", {name}), 6.0f);
                else
                    ui::mppage::showMultiplayer(false);
            }
        }
        if (!g_on.load(std::memory_order_relaxed) || now - g_lastFrame < kIdleMs)
            return;
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_session)
            return;
        const bool here = trainer::playerReady();
        g_lastLoop = now;
        pollStanding(now, here);
        if (here)
            for (int p = 0; p < sa_net::kMaxPlayers; ++p) // the dots on the pause menu's map go on
                if (PlayerState s; const uint32_t t = g_session->remote(p, now, s) ? traceOf(g_blips[p]) : 0)
                    writeVec(t + n::kTracePos, s.area != 0 && g_lastMe.area == 0 && g_blips[p].doorKnown ? g_blips[p].door : s.pos);
        logChanges();
    }

    bool sessionOn() { return g_on.load(std::memory_order_relaxed) || g_waiting.load(std::memory_order_relaxed); }

    void beforeSave()
    {
        if (!g_on.load(std::memory_order_relaxed))
            return;
        lockMissions(false);
        coopstory::props::beforeSave(), coopstory::hud::beforeSave(); // [sa fork]
        for (Ghost &g : g_ghosts)
            pose::beforeSave(g.posed); // [sa fork]
        for (const Blip *all : {g_blips, g_flags})
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (const uint32_t t = traceOf(all[p]))
                    showBlip(t, false);
    }

    void shutdown()
    {
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_on = g_meetOn = false;
            g_finder.reset();
            g_reach.stop();
            if (g_session)
                g_session->leave();
            closeRouterPort(); // [sa fork]
            g_meet.stop();
        }
        g_meet.waitGone(1500.0); // the room at the meeting point goes too; if not, it runs out by itself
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
        s.planned = g_waiting;
        s.reach = g_noWay;
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_session)
            return s;
        s.phase = g_session->phase(), s.lost = g_session->lost();
        s.id = g_session->id(), s.maxPlayers = g_session->maxPlayers(), s.ping = g_session->pingMs();
        s.why = g_session->why(), s.code = g_code, s.hostName = g_hostName;
        s.meeting = g_meetOn ? g_meet.state() : g_meetEnd, s.card = g_meet.card();
        s.locked = g_session->locked(), s.keptOut = g_session->keptOut(), s.waitsForYes = g_session->waitsForYes();
        if (s.phase == sa_net::Phase::Hosting)
            s.asking = g_session->asking();
        s.rules = g_session->rules();
        if (const double now = sa_clock::nowMsF(); g_session->vote().id)
            s.vote = g_session->vote(), s.voteLeft = static_cast<int>(std::max(0.0, s.vote.until - now) / 1000.0 + 0.5);
        else if (now < g_voteNoteUntil)
            s.voteNote = g_voteNote;
        if (s.phase == sa_net::Phase::Hosting)
        {
            ownAddresses(s);
            // [sa fork] the router's address: last of the home ones (a friend at home finds the game by itself), and our join code
            s.routerNote = g_routerNote;
            const std::string nearest = !s.vpnAddresses.empty() ? s.vpnAddresses[0] : !s.addresses.empty() ? s.addresses[0] : std::string();
            if (g_publicAt.ip)
            {
                if (s.addresses.size() >= 4)
                    s.addresses.pop_back();
                s.addresses.push_back(sa_net::addressText(g_publicAt));
                s.joinCode = sa_net::joinCodeText(g_publicAt, g_code), s.codeForInternet = true;
            }
            else if (sa_net::Address a; !g_routerAsked && sa_net::parseAddress(nearest, false, a)) // a friend in the VPN or at home can still use it
                s.joinCode = sa_net::joinCodeText(a, g_code);
            static double next = 0;
            static bool refused = false;
            static sa_net::Online online = sa_net::Online::Yes;
            if (const double now = sa_clock::nowMsF(); now >= next)
                refused = sa_net::localNetworkRefused(), online = sa_net::ownOnline(), next = now + 3000.0;
            s.online = online, s.firewall = sa_net::firewallNow("", g_hostAt.port);
            s.notAllowed = refused || g_session->cannotAnswer(), s.asked = g_session->asked();
            if (g_publicAt.port && (s.firewall == sa_net::Firewall::Blocked || s.firewall == sa_net::Firewall::Partly)) // [sa fork]
                s.routerNote = "Your router opened the port, but Windows' firewall still keeps friends out (see below).";
        }
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            if (g_session->players() >> p & 1)
            {
                s.people[p].here = true, s.people[p].name = playerName(p);
                if (g_tags[p].away > 0.0f)
                    s.people[p].away = g_tags[p].away;
                s.people[p].riding = g_tags[p].riding;
                s.people[p].who = g_session->visitor(p).who;
                if (const double quiet = g_session->quietMs(p); p != s.id && quiet >= 0)
                {
                    if (p == 0 && s.ping >= 0)
                        s.people[p].ping = static_cast<int>(s.ping + 0.5);
                    s.people[p].line = quiet > 3000.0 ? Person::Silent : quiet > 1000.0 || s.people[p].ping > 150 ? Person::Slow : Person::Good;
                }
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
        return hostOnFreePort({0, sa_net::kDefaultPort}, players, code);
    }
    bool hostAllowsTrainer() { return !(savedRules() & sa_net::NoTrainer); }
    bool hostAllowsHurting() { return savedRules() & sa_net::PlayersHurt; }
    bool hostOpensMap() { return savedRules() & sa_net::WholeMap; }
    void chooseRules(bool trainerAllowed, bool hurting, bool mapOpen)
    {
        settings::setState({{"net.trainer", trainerAllowed ? "1" : "0"}, {"net.hurt", hurting ? "1" : "0"}, {"net.map", mapOpen ? "1" : "0"}});
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_session && g_session->phase() == sa_net::Phase::Hosting)
            g_session->setRules(hostRules());
    }
    std::string joinGame(const std::string &address, const std::string &code)
    {
        return startSession(false, address, 0, code, sa_net::Session::kLookMs);
    }
    std::string checkConnection(const std::string &address, const std::string &code)
    {
        sa_net::Invite in;
        if (!sa_net::parseInvite(address, in))
            return "That is no address. It looks like 192.168.1.20";
        g_reach.start(in.at, g_gameVersion, !code.empty() || !in.code.empty());
        return {};
    }
    void forgetCheck() { g_reach.stop(); }
    bool checkRuns() { return g_reach.running(); }
    sa_net::ReachResult checkResult() { return g_reach.result(); }
    std::string inviteForFriends()
    {
        const Status s = status();
        sa_net::Invite i;
        i.code = s.code, i.version = g_version;
        // the home network's first; a VPN's one always has a place
        const size_t home = std::min(s.addresses.size(), sa_net::kInviteAddresses - (s.vpnAddresses.empty() ? 0u : 1u));
        std::vector<std::string> all(s.addresses.begin(), s.addresses.begin() + static_cast<std::ptrdiff_t>(home));
        all.insert(all.end(), s.vpnAddresses.begin(), s.vpnAddresses.end());
        for (const std::string &t : all)
            if (sa_net::Address a; i.at.size() < sa_net::kInviteAddresses && sa_net::parseAddress(t, false, a))
                i.at.push_back(a);
        return i.at.empty() ? std::string() : sa_net::inviteText(i);
    }
    const std::string &thisVersion() { return g_version; }
    void leaveGame() { endSession(); }

    bool meetKnown()
    {
        static const bool known = !sa_net::meetAddress().empty();
        return known;
    }
    bool friendsOnline() { return meetKnown() && settings::state("net.who") == "code"; }
    void chooseFriendsOnline(bool on)
    {
        settings::setState({{"net.who", on ? "code" : "near"}});
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_session && g_session->phase() == sa_net::Phase::Hosting)
            openRoom();
    }
    bool onlineExplained() { return settings::state("net.online") == "1"; }
    void rememberExplained() { settings::setState({{"net.online", "1"}}); }
    std::string lookUpCode(const std::string &code)
    {
        sa_net::Address at;
        std::string secret;
        if (sa_net::parseJoinCode(code, at, secret)) // [sa fork] our join code holds the host's address: nothing to look up
            return joinGame(sa_net::addressText(at), secret);
        if (!sa_net::Meet::fits(code))
            return "That code is too short. A code for the internet has twelve letters.";
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_on)
            return "Leave the game you are in first.";
        if (!g_session)
            g_session = std::make_unique<sa_net::Session>(g_gameVersion);
        g_lookedUp = sa_net::cleanCode(code), g_meetEnd = sa_net::Meeting::Off;
        g_meetOn = g_meet.start(false, code, g_gameVersion, meetSetup());
        return g_meetOn ? "" : "There is no meeting point in this version.";
    }
    std::string joinFound()
    {
        std::string code;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (!g_meetOn || g_meet.state() != sa_net::Meeting::Found)
                return "It ended.";
            code = g_lookedUp;
        }
        return startSession(false, "meet", 0, code, sa_net::Session::kLookMs);
    }
    void forgetLookUp()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_on)
            g_meet.stop(), g_meetOn = false, g_meetEnd = sa_net::Meeting::Off;
    }

    bool askFirst() { return hostChose("net.ask", !openForTests()); }
    void setAskFirst(bool on)
    {
        settings::setState({{"net.ask", on ? "1" : "0"}});
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_session)
            g_session->setGuard(g_session->locked(), on);
    }
    void lockGame(bool on)
    {
        const bool ask = askFirst();
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_session)
            g_session->setGuard(on, ask);
    }
    void answerVisitor(uint64_t who, bool yes)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_session)
            g_session->decide(who, yes);
    }
    void goToPlayer(int player, const std::string &name)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_session && player >= 0 && player < sa_net::kMaxPlayers && g_session->players() >> player & 1 && playerName(player) == name)
            g_goTo = player;
    }
    void startVote(int player, const std::string &name)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_session && g_session->players() >> player & 1 && playerName(player) == name)
            g_voteNoteUntil = 0, g_session->startVote(player);
    }
    void sayVote(uint32_t vote, bool yes)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_session && g_session->vote().id == vote)
            g_session->sayVote(yes);
    }
    void kickPlayer(int player, uint64_t who, bool block)
    {
        sa_net::Session::Visitor v;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (!g_session || !(v = g_session->visitor(player)).who || (who && v.who != who))
                return;
            g_session->kick(player, block);
        }
        if (!block)
            return;
        std::vector<sa_net::Session::Visitor> all = savedBlocked();
        all.push_back(v);
        saveBlocked(all);
    }
    std::string newCode(const std::string &code)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_session || g_session->phase() != sa_net::Phase::Hosting)
            return "It ended.";
        useCode(code);
        return {};
    }
    std::string makeOwnCode()
    {
        const std::string c = sa_net::freshCode(friendsOnline() ? sa_net::kOpenCodeLetters : 8);
        settings::setState({{"net.code", c}, {"net.codetime", std::to_string(std::time(nullptr))}});
        return c;
    }
    int ownCodeLeft()
    {
        if (!friendsOnline() || sa_net::cleanCode(settings::state("net.code")).size() < sa_net::kOpenCodeLetters)
            return -1;
        return static_cast<int>(sa_net::codeSecondsLeft(std::strtoll(settings::state("net.codetime").c_str(), nullptr, 10), std::time(nullptr)));
    }
    std::string waitingLine(const std::string &host)
    {
        return host.empty() ? ui::gametext::trs("Waiting for the host to let you in.") : ui::gametext::trf("Waiting for {0} to let you in.", {host});
    }
    std::vector<sa_net::Session::Visitor> blockedPlayers() { return savedBlocked(); }
    void unblock(uint64_t who)
    {
        std::vector<sa_net::Session::Visitor> all = savedBlocked();
        all.erase(std::remove_if(all.begin(), all.end(), [who](const auto &v) { return v.who == who; }), all.end());
        saveBlocked(all);
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_session)
            applyBlocked();
    }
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
    std::string shownCode(const std::string &code)
    {
        return sa_net::codeText(code);
    }

    namespace
    {
        // The pause menu's zoomed map: every player's name at their mark, and a line above the map with everybody, for those outside
        // the part it shows. The game makes no frames in the menu, so the marks stand where keepAlive() put them last.
        void drawMapNames()
        {
            namespace mm = ::gtasa::addr::byfile::mapmenu;
            if (!sa_guest::rd8(a::kMenuActive) || rd32(mm::kMapActive) != 1u)
                return;
            struct Mark
            {
                std::string name;
                float at[2];
                int player;
                bool onMap;
            };
            std::vector<Mark> marks;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                if (!g_session || !g_lastMeGood)
                    return;
                const bool outside = g_lastMe.area == 0; // the place of a room has nothing to do with the map
                for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                    if (p == g_session->id())
                        marks.push_back({g_session->name(p), {g_lastMe.pos[0], g_lastMe.pos[1]}, p, outside});
                    else if (const uint32_t t = g_session->players() >> p & 1 ? traceOf(g_blips[p]) : 0)
                        marks.push_back({playerName(p), {rdf(t + n::kTracePos), rdf(t + n::kTracePos + 4)}, p,
                                         outside && (sa_guest::rd8(t + n::kTraceFlags) & n::kTraceInUse) != 0});
            }
            const ImGuiViewport *vp = ImGui::GetMainViewport();
            float x0 = 0, y0 = 0, w = 0, h = 0;
            present::fitRect(present::displayAspect(false), present::displayAspect(true), vp->Size.x, vp->Size.y, x0, y0, w, h);
            if (w < 8.0f || marks.size() < 2)
                return;
            constexpr float kFrame[4] = {58.0f, 61.0f, 584.0f, 389.0f}; // the map's frame in the game's 640 x 448 picture
            const ui::theme::Metrics &m = ui::theme::metrics();
            ImFont *font = ui::theme::font();
            ImDrawList *dl = ImGui::GetBackgroundDrawList();
            const float px = w / 640.0f, py = h / 448.0f, size = ui::theme::snap(m.small * 1.8f), scale = rdf(mm::kMapZoom) / 3000.0f;
            const auto wide = [&](const std::string &s) { return font->CalcTextSizeA(size, 1e9f, 0.0f, s.c_str()).x; };
            const auto write = [&](float x, float y, const Mark &k, float size) {
                const auto c = colourOf(k.player);
                const ImVec2 to(ui::theme::snap(vp->Pos.x + x), ui::theme::snap(vp->Pos.y + y));
                for (const ImVec2 d : {ImVec2(-1, 0), ImVec2(1, 0), ImVec2(0, -1), ImVec2(0, 1), ImVec2(1, 1)})
                    dl->AddText(font, size, ImVec2(to.x + d.x * 1.5f * m.px, to.y + d.y * 1.5f * m.px), IM_COL32(0, 0, 0, 235), k.name.c_str());
                dl->AddText(font, size, to, IM_COL32(c[0], c[1], c[2], 255), k.name.c_str());
            };
            const float dot = std::fmax(3.0f, size * 0.27f);
            const auto point = [&](float x, float y, const Mark &k) {
                const auto c = colourOf(k.player);
                const ImVec2 at(vp->Pos.x + x, vp->Pos.y + y);
                dl->AddCircleFilled(at, dot + 2.0f * m.px, IM_COL32(0, 0, 0, 255), 24);
                dl->AddCircleFilled(at, dot, IM_COL32(c[0], c[1], c[2], 255), 24);
            };
            // everybody above the map: one line, or two when the names are long or many, and smaller when two do not hold them
            std::vector<float> widths;
            for (const Mark &k : marks)
                widths.push_back(wide(k.name) + 2.0f * size);
            const float all = std::accumulate(widths.begin(), widths.end(), 0.0f), room = w * 0.96f;
            const size_t lines = all > room ? 2 : 1, inLine = (marks.size() + lines - 1) / lines;
            float widest = 0;
            for (size_t first = 0; first < marks.size(); first += inLine)
                widest = std::max(widest, std::accumulate(widths.begin() + static_cast<std::ptrdiff_t>(first), widths.begin() + static_cast<std::ptrdiff_t>(std::min(marks.size(), first + inLine)), 0.0f));
            const float fit = std::min(1.0f, room / widest), above = size * fit;
            for (size_t k = 0; k < marks.size(); ++k)
            {
                const size_t first = k / inLine * inLine, last = std::min(marks.size(), first + inLine);
                const auto sum = [&](size_t from, size_t to) { return fit * std::accumulate(widths.begin() + static_cast<std::ptrdiff_t>(from), widths.begin() + static_cast<std::ptrdiff_t>(to), 0.0f); };
                const float x = x0 + (w - sum(first, last) + above) * 0.5f + sum(first, k);
                const float y = y0 + kFrame[1] * py - size * 0.5f - above * (1.0f + 1.25f * static_cast<float>(lines - 1 - k / inLine));
                point(x + above * 0.5f, y + above * 0.55f, marks[k]);
                write(x + above, y, marks[k], above);
            }
            // the game's own marks and its crosshair stand a little right of and below origin + world * zoom / 3000 (measured)
            constexpr float kMarkX = 2.0f, kMarkY = 3.0f;
            std::vector<ImVec4> used; // left, top, right, bottom: the dots first, then the names
            std::vector<std::pair<const Mark *, ImVec2>> shown;
            for (const Mark &k : marks)
            {
                const float gx = rdf(mm::kMapOriginX) + k.at[0] * scale + kMarkX, gy = rdf(mm::kMapOriginY) - k.at[1] * scale + kMarkY;
                if (!k.onMap || !(gx > kFrame[0] && gx < kFrame[2] && gy > kFrame[1] && gy < kFrame[3]))
                    continue;
                const ImVec2 at(x0 + gx * px, y0 + gy * py);
                point(at.x, at.y, k);
                used.push_back(ImVec4(at.x - dot, at.y - dot, at.x + dot, at.y + dot));
                shown.push_back({&k, at});
            }
            for (const auto &[k, at] : shown)
            {
                const float beside = dot + size * 0.4f, width = wide(k->name);
                float x = at.x + beside, y = at.y - size * 0.5f;
                if (x + width > x0 + kFrame[2] * px)
                    x = at.x - beside - width;
                for (size_t again = 0; again < used.size(); ++again) // who stands together: one name under the other
                    for (const ImVec4 &u : used)
                        if (x < u.z && x + width > u.x && y < u.w && y + size > u.y)
                            y = u.w + 1.0f;
                used.push_back(ImVec4(x, y, x + width, y + size));
                write(x, y, *k, size);
            }
        }
    }

    namespace
    {
        // Frame generation shows a picture between two real ones, with the people halfway: the names go there as well
        struct NamePlace
        {
            int64_t shown = 0; // the picture's game time
            ImVec2 now, before;
        };
        struct NameLetters
        {
            int first, last; // of the background list's corners
            ImVec2 back;
        };
        NamePlace g_namePlaces[sa_net::kMaxPlayers]; // main thread
        std::vector<NameLetters> g_nameLetters;
        ImDrawList *g_nameList = nullptr; // where they are: after the frame's end ImGui has no current list to ask for
        int g_nameFrame = -1;
        void namesBetween(bool between)
        {
            ImDrawList *dl = g_nameList;
            if (g_nameLetters.empty() || !dl || g_nameFrame != ImGui::GetFrameCount())
                return;
            for (const NameLetters &n : g_nameLetters)
                for (int v = n.first; v < std::min(n.last, dl->VtxBuffer.Size); ++v)
                {
                    ImVec2 &at = dl->VtxBuffer[v].pos;
                    at = between ? ImVec2(at.x + n.back.x, at.y + n.back.y) : ImVec2(at.x - n.back.x, at.y - n.back.y);
                }
        }
    }

    void drawNames()
    {
        constexpr float kBarWithin = 60.0f; // metres
        g_nameLetters.clear();
        if (!g_on.load(std::memory_order_relaxed))
            return;
        present::setUiBetweenPictures(namesBetween);
        drawMapNames();
        if (sa_clock::nowMsF() - g_lastFrame > 250.0)
            return;
        Tag tags[sa_net::kMaxPlayers];
        std::string names[sa_net::kMaxPlayers];
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if ((tags[p] = g_tags[p]).on)
                    names[p] = *tags[p].is ? playerName(p) + " (" + ui::gametext::trs(tags[p].is) + ")" : playerName(p);
        }
        const camview::View view = overlaysync::shownView();
        const ImGuiViewport *vp = ImGui::GetMainViewport();
        float x0 = 0, y0 = 0, w = 0, h = 0;
        const float aspect = present::displayAspect(true);
        present::fitRect(aspect, aspect, vp->Size.x, vp->Size.y, x0, y0, w, h);
        if (!view.ok || w < 8.0f)
            return;
        const ui::theme::Metrics &m = ui::theme::metrics();
        ImFont *font = ui::theme::font();
        ImDrawList *dl = ImGui::GetBackgroundDrawList();
        g_nameList = dl, g_nameFrame = ImGui::GetFrameCount();
        const float written = ui::theme::snap(m.small * 1.43f); // one size for all, scaled below: no new letters and no steps while somebody comes closer
        const ImVec2 corner(vp->Pos.x + 8.0f, vp->Pos.y + 8.0f);
        std::vector<ImVec4> used; // left, top, right, bottom of the names written so far
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
        {
            const Tag &t = tags[p];
            if (!t.on)
                continue;
            float at[3], sx = 0, sy = 0;
            if (t.foot && overlaysync::shownHead(t.entity, at))
                at[2] += kOverHead;
            else if (overlaysync::shownPosition(t.entity, at))
                at[2] += t.up;
            else
                std::copy(t.at, t.at + 3, at), at[2] += t.up;
            if (!camview::project(view, at, sx, sy) || sx < -0.1f || sx > 1.1f || sy < -0.1f || sy > 1.1f)
                continue;
            const auto c = colourOf(p);
            const bool guarded = fight::shielded(p); // grey, blinking, with a shield
            const float fade = std::clamp((kShowWithin - t.away) / 60.0f, 0.35f, 1.0f) * (guarded && std::fmod(sa_clock::nowMsF(), 400.0) > 250.0 ? 0.45f : 1.0f);
            const float scale = m.small * 1.3f * std::clamp(1.15f - t.away / 200.0f, 0.8f, 1.1f) / written, size = written * scale;
            const auto wide = [&](const std::string &text) { return font->CalcTextSizeA(written, 1e9f, 0.0f, text.c_str()).x * scale; };
            // the distance comes slowly from 15 m on, and takes the same room whatever its digits are: the name does not hop
            const std::string far = fmt<32>("  %.0f m", t.away);
            std::string room = far;
            std::replace_if(room.begin(), room.end(), [](char d) { return d >= '0' && d <= '9'; }, '0');
            const float shows = std::clamp((t.away - 15.0f) / 3.0f, 0.0f, 1.0f), nameWide = wide(names[p]), tw = nameWide + shows * wide(room);
            ImVec2 to(vp->Pos.x + x0 + sx * w - tw * 0.5f, vp->Pos.y + y0 + sy * h - size);
            for (size_t again = 0; again < used.size(); ++again) // who stands together or rides in one car: one name above the other, the lowest number at the bottom
                for (const ImVec4 &u : used)
                    if (to.x < u.z && to.x + tw > u.x && to.y < u.w - size * 0.2f && to.y + size * 0.8f > u.y)
                        to.y = u.y - size;
            used.push_back(ImVec4(to.x, to.y, to.x + tw, to.y + size));
            NamePlace &place = g_namePlaces[p];
            if (const int64_t shown = gsHwShownStampNs(); shown != place.shown)
            {
                const bool next = shown > place.shown && shown - place.shown < 250000000ll && std::hypot(to.x - place.now.x, to.y - place.now.y) < 0.2f * w;
                place = {shown, to, next ? place.now : to};
            }
            const int letters = dl->VtxBuffer.Size;
            // Text is put on whole pixels: a name that moves would shake. Written in the corner, then its letters are moved to the exact place.
            const auto write = [&](const std::string &text, float x, float alpha) {
                const int first = dl->VtxBuffer.Size;
                for (const ImVec2 d : {ImVec2(-1, 0), ImVec2(1, 0), ImVec2(0, -1), ImVec2(0, 1), ImVec2(1.4f, 1.4f), ImVec2(0, 0)})
                {
                    const bool own = d.x == 0.0f && d.y == 0.0f;
                    const int copy = dl->VtxBuffer.Size;
                    dl->AddText(font, written, corner, ui::theme::withAlpha(own ? guarded ? IM_COL32(200, 200, 205, 255) : IM_COL32(c[0], c[1], c[2], 255) : IM_COL32(0, 0, 0, 150), alpha), text.c_str());
                    for (int v = copy; v < dl->VtxBuffer.Size; ++v)
                        dl->VtxBuffer[v].pos.x += d.x * m.px, dl->VtxBuffer[v].pos.y += d.y * m.px;
                }
                for (int v = first; v < dl->VtxBuffer.Size; ++v)
                {
                    ImVec2 &at = dl->VtxBuffer[v].pos;
                    at = ImVec2(x + (at.x - corner.x) * scale, to.y + (at.y - corner.y) * scale);
                }
            };
            write(names[p], to.x, fade);
            if (guarded)
            {
                const ImVec2 s(to.x - size * 0.95f, to.y + size * 0.1f);
                const float wide2 = size * 0.7f, high = size * 0.85f;
                for (const bool back : {true, false})
                {
                    const float o = back ? 1.5f * m.px : 0.0f;
                    const ImVec2 edge[] = {{s.x - o, s.y + high * 0.12f - o}, {s.x + wide2 * 0.5f, s.y - o}, {s.x + wide2 + o, s.y + high * 0.12f - o}, {s.x + wide2 + o, s.y + high * 0.55f}, {s.x + wide2 * 0.5f, s.y + high + o}, {s.x - o, s.y + high * 0.55f}};
                    dl->AddConvexPolyFilled(edge, static_cast<int>(std::size(edge)), ui::theme::withAlpha(back ? IM_COL32(0, 0, 0, 170) : IM_COL32(235, 235, 240, 255), fade));
                }
            }
            if (t.health < 0.99f && t.health > 0.0f && t.away < kBarWithin) // [sa fork] under the name, when something is missing
            {
                const float high = std::max(2.0f * m.px, size * 0.13f), full = std::max(nameWide, size * 2.0f), y = to.y + size * 1.02f, edge = m.px;
                dl->AddRectFilled(ImVec2(to.x - edge, y - edge), ImVec2(to.x + full + edge, y + high + edge), ui::theme::withAlpha(IM_COL32(0, 0, 0, 170), fade));
                dl->AddRectFilled(ImVec2(to.x, y), ImVec2(to.x + full * t.health, y + high), ui::theme::withAlpha(t.health < 0.3f ? IM_COL32(225, 60, 50, 255) : IM_COL32(110, 200, 90, 255), fade));
            }
            if (shows > 0.0f)
                write(far, to.x + nameWide, fade * shows);
            g_nameLetters.push_back({letters, dl->VtxBuffer.Size, ImVec2((place.before.x - to.x) * 0.5f, (place.before.y - to.y) * 0.5f)});
        }
    }

    bool playerCondition(uint32_t ped, float &health, float &full, float &armour)
    {
        if (!ped || !g_on.load(std::memory_order_relaxed))
            return false;
        std::lock_guard<std::mutex> lock(g_conditionMutex);
        for (const Condition &c : g_conditions)
            if (c.ped == ped)
                return health = c.health, full = c.full, armour = c.armour, true;
        return false;
    }
    // ---- mods ----
    const PlayerView &playerView(int player)
    {
        static const PlayerView none;
        return player >= 0 && player < sa_net::kMaxPlayers ? g_views[player] : none;
    }
    uint32_t playerColour(int player)
    {
        const auto c = colourOf(player);
        return static_cast<uint32_t>(c[0]) << 16 | static_cast<uint32_t>(c[1]) << 8 | c[2];
    }
    void setNameColour(int player, int32_t rgb)
    {
        if (player >= 0 && player < sa_net::kMaxPlayers)
            g_teamColour[player] = rgb < 0 ? 0 : (rgb & ((1 << 24) - 1)) + 1;
    }
    bool connected() { return ownId() >= 0; }
    bool withOthers()
    {
        if (connected())
            return true;
        if (!g_on.load(std::memory_order_relaxed))
            return false;
        std::lock_guard<std::mutex> lock(g_mutex);
        return g_session && g_session->phase() == sa_net::Phase::Joining && g_session->lost();
    }
    bool missionsHeld() { return g_missionLock; }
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

// [sa] See sa_net_crowd.h.
#include "game/sa_net_crowd.h"
#include "game/sa_net_acts.h"

#include "game/sa_coopstory.h"
#include "game/sa_net_boom.h"
#include "game/sa_net_calm.h"
#include "game/sa_net_freeroam.h"
#include "game/sa_net_flinch.h"
#include "game/sa_net_garage.h"
#include "game/sa_net_harm.h"
#include "game/sa_net_lying.h"
#include "game/sa_net_shots.h"
#include "game/sa_net_swing.h"
#include "game/sa_net_wheels.h"
#include "game/sa_net_world.h"
#include "util/clock.h"
#include "util/env.h"
#include "game/sa_newids.h"
#include "game/sa_trainer.h"
#include "net/interp.h"
#include "net/streets.h"
#include "util/strfmt.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <functional>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace gtasa::net::crowd
{
    namespace
    {
        using namespace world;
        using sa_net::CrowdOne;
        using sa_net::ModEvent;
        using sa_net::PlayerState;
        using sa_str::fmt;

                constexpr float kTellWithin = 170.0f, kShowWithin = 180.0f; // of a car or person from another player / from this one
        constexpr size_t kTellMost = 2 * sa_net::kCrowdMax;
        constexpr float kStays = 25.0f; // metres: this much nearer must another one be to take the place of one that is told of
        constexpr double kTellEveryMs = 66.0, kForgetMs = 1000.0;
        constexpr int kMakingMost = 3; // at once
        constexpr size_t kModelsMost = 48;
        constexpr size_t kKnownMost = 300; // of one player: a game tells of kTellMost at a time, a changed one of 65536
        // A pool that is full ends the game, and several players who are near but each have a traffic of their own fill it. Copies leave some
        // slots free for the other players and what this player makes, a few less than the game's generators do (sa_population.cpp), so they get in
        // beside a full street of this game's own. With less than kAmple left above that only the nearer ones are made.
        constexpr int kFreePeople = 12, kFreeCars = 9, kAmple = 30;
        constexpr float kShowLeast = 60.0f;
        // With five players or more there is also a limit on all people and cars of this game together: in the first seconds after joining up to
        // eight crowds stand in one street. The nearest copies have the room; up to four players never need this.
        constexpr int kManyPlayers = 5, kMostPeople = 100, kMostCars = 90;
        constexpr float kNearerBy = 25.0f; // metres a waiting one has to be nearer than the farthest copy to take its place
        int g_roomPeople = 0, g_roomCars = 0; // as of this frame, less what was begun since

        // [sa fork] the passengers of the streets' cars: seats 1 to 8 (0 is the wheel, see Copy::ped)
        constexpr uint32_t kRiderSeats = 8;
        constexpr double kRidersAgainMs = 5000.0;
        constexpr int kRidersLeaveFree = 10; // slots for people: those on the street and at the wheel come first
        using Riders = std::array<int32_t, kRiderSeats>;
        struct RiderIs
        {
            uint16_t model = 0; // 0: nobody
            uint8_t type = 0;
            bool dead = false, safe = false;
            uint8_t gun = 0; // what it would lean out with, 0: none
            bool operator==(const RiderIs &) const = default;
        };
        struct RidersSaid
        {
            std::array<RiderIs, kRiderSeats> is;
            double at = 0;
            bool driverSafe = false;
            uint8_t driverGun = 0; // only while it leans out
        };
        constexpr uint8_t kDriver = 0xFF; // in place of a seat: the one at the wheel. Then 1: it cannot be hurt, and its gun
        // [sa fork] the gun this person can shoot out of a car with, 0: none
        uint8_t gunOf(uint32_t ped)
        {
            const uint32_t slot = static_cast<uint32_t>(sa_guest::rd8(ped + n::kPedWeaponSlot)), weapon = slot < n::kWeaponSlots ? rd32(ped + n::kPedWeapons + slot * n::kWeaponStride) : 0;
            return weapon >= shots::kFirstGun && weapon <= shots::kLastGun ? static_cast<uint8_t>(weapon) : 0;
        }
        // [sa fork] it sits in a car and shoots out of it
        bool leansOut(uint32_t ped, double now)
        {
            const shots::Shot *last = shots::lastOf(ped);
            return rdf(ped + n::kPedHealth) > 0.0f && (taskOf(ped, a::kDriveByVtbl) || (last && now >= last->at && now - last->at < 700.0));
        }
        // the mission protects them (SET_CHAR_PROOFS, SET_CAR_PROOFS): no bullet of this player's hurts them, so none of a friend's
        bool safe(uint32_t entity) { return sa_guest::rd8(entity + a::kPhysProofs) & 0x04; }
        void protect(uint32_t ped, bool on)
        {
            const uint8_t is = static_cast<uint8_t>(sa_guest::rd8(ped + a::kPhysProofs));
            if (const uint8_t want = static_cast<uint8_t>(on ? is | a::kPhysProofsAll : is & ~a::kPhysProofsAll); is != want)
                sa_guest::wr8(ped + a::kPhysProofs, want);
        }
        std::unordered_map<uint16_t, RidersSaid> g_ridersSaid;  // of this game's cars, by number
        std::unordered_map<uint32_t, RidersSaid> g_ridersHeard; // of the others', as g_copies
        std::vector<uint8_t> g_riderNews;                       // to tell
        std::vector<int32_t> g_staying; // passengers inherited: let go now they would get out of the driving car, so once they are out of it or far away

        // a car or person of another game
        struct Copy
        {
            sa_net::Interpolator way;
            CrowdOne is; // the newest
            uint8_t area = 0; // [sa fork] where this player was when it was last told of: the owner tells only of what is there
            double heard = 0, nextTry = 0, nextHurt = 0, deadAt = 0;
            uint32_t seq = 0, time = 0; // [sa fork] time: of `is`, on its owner's clock
            int32_t ped = 0, car = 0; // the person, or the one at the wheel
            bool busy = false, made = false, dead = false, locked = false;
            double nextSiren = 0;
            int32_t twin = 0; // [sa fork] this game's own person who is the same one (ownTwin), 0: none
            double waits = 0; // [sa fork] since when its place has been taken by another car like it (placeTaken)
            float drivers = 0, owedDriver = 0; // [sa fork] as written and owed, of who sits at the wheel
            double nextDriver = 0, driverDead = 0;
            uint8_t weapon = 0, shots = 0; // [sa fork] in its hand here; how many of its owner's shots were seen here
            bool aims = false, counted = false;
            double emptyUntil = 0; // [sa fork] somebody is being pulled out of it: nobody new is put into it (pullOut)
            int taker = -1;     // [sa fork] the player who has taken it from its owner, and when that was heard
            double takenAt = 0;
            bool wreck = false; // [sa fork] a car that had blown up before this game had a copy of it
            bool buried = false; // [sa fork] a body: this game has taken it away already
            double nextArm = 0, aimAgain = 0;
            swing::Heard hit; // [sa fork] as a player's ghost in sa_net.cpp: its swings, off its feet, burning
            uint8_t swings = 0;
            bool lies = false, burns = false, crouched = false, cowers = false;
            flinch::Lying lying;
            uint16_t wheel = 0; // [sa fork] who was put at the wheel here
            bool plain = false; // [sa fork] made as a civilian: a police officer is given the looks of this game's city, whatever model is asked for
            double cowerAgain = 0;
            int32_t flames = 0; // the effect, 0: none
            double layAgain = 0, burnAgain = 0;
            uint8_t leans = 0; // [sa fork] a car's: which seats lean out here (CrowdOne::shooters)
            double nextLean = 0;
            Riders rider{}; // [sa fork] who sits in its other seats here, and as above for each
            struct
            {
                uint16_t model = 0;
                float written = 0, owed = 0;
                double next = 0, dead = 0;
            } riders[kRiderSeats];
            float written = 0, owed = 0; // the health given to it, and what it lost here since the last event
            sa_net::streets::Unsaid unsaid; // [sa fork] a person's
            Gait gait;
            touch::Soft soft;
        };
        std::unordered_map<uint32_t, Copy> g_copies;     // by owner << 16 | the owner's number
        std::unordered_map<uint32_t, double> g_gone;     // taken over here: until when the owner's old news of it are ignored
        struct Adopted
        {
            int32_t ped, car;
            double until;
            Riders rider{};
        };
        // [sa fork] Two players at one car: its owner's game answers, the first one has it. Taken from here lately, by number (who has it); taken by
        // this player, by owner << 16 | number (the car here, until when an answer may still come); the car of its own this player is getting into.
        struct Handed
        {
            uint8_t to;
            double until;
        };
        std::unordered_map<uint32_t, Handed> g_handed;
        struct Took
        {
            int32_t ped, car;
            double until;
            Riders rider{};
        };
        std::unordered_map<uint32_t, Took> g_took;
        std::vector<ModEvent> g_answers; // to send this frame
        // [sa fork] SA_NET_TAKELOG=1: every step of a car or person that changes hands
        void takeLog(const char *what, uint32_t key, int32_t car, int other = -1)
        {
            static const bool on = sa_env::is1("SA_NET_TAKELOG");
            if (on)
                std::fprintf(stderr, "[take] %.0f %s key=%u:%u car=%d (%08x) player=%d\n", sa_clock::nowMsF(), what, key >> 16, key & 0xFFFFu, car, carOf(car), other);
        }
        double g_nextWreck = 0;
        int g_myNumber = -1; // [sa fork] this player's, as of this frame
        int32_t g_reachFor = 0;
        double g_reachUntil = 0;
        int g_lostTo = -1; // lostTo()
        // [sa fork] Somebody whom another player pulls out of a car (pullOut): out of the copy of it, beside its door, until their own game tells of
        // them on foot; then that copy is this very person. By the person's script handle
        struct Pulled
        {
            int from = 0;
            uint16_t model = 0;
            float at[3] = {}, heading = 0;
            double since = 0;
            acts::Heard does;
            acts::Shown shown;
        };
        std::unordered_map<int32_t, Pulled> g_pulled;
        constexpr double kPulledMs = 4000.0; // nobody tells of them: gone
        struct Pulls // by player: the last pull seen, and until when its car is looked for
        {
            uint8_t count = 0;
            bool known = false;
            uint8_t act = 0;
            double until = 0;
        };
        Pulls g_pulls[sa_net::kMaxPlayers];
        std::vector<Adopted> g_adopted; // ours now: the game's own care of them begins a little later
        struct Mine
        {
            uint16_t id;
            uint32_t round;
        };
        std::unordered_map<uint32_t, Mine> g_mine; // this game's, by script handle (a car's with the top bit)
        constexpr uint32_t kCarBit = 0x80000000u;
        constexpr float kTurns = 0.3f; // radians: how far a street car's front wheels turn on its copies
        // Cars and people here that stand for another game's. A deleted one stays in the game for a moment after its copy or ghost is
        // forgotten; told to the others as this game's own in that moment, each of them would copy the copy, and so on.
        std::unordered_set<int32_t> g_foreignPeds, g_foreignCars;
        uint32_t g_world = 0, g_round = 0;
        std::set<uint32_t> g_held; // [sa fork] copies (owner << 16 | number) the shared streets do not move (hold)
        uint16_t g_nextId = 0x80; // [sa fork] cars: numbers with bit 7 set (numberFor)
        int g_making = 0;
        size_t g_told = 0;
        double g_nextTell = 0;
        std::atomic<bool> g_makesOwn{true}, g_empty{false};
        std::vector<std::array<float, 3>> g_friends; // [sa fork] where the other players of this area are
        std::array<int32_t, 8> g_drove{}; // the cars this player drove last: theirs, also when they got out

        // [sa fork] The leader opens the pause menu: its game tells of the same people a little longer, standing. Then the next one leads, and what
        // it shows of them becomes its own: the street does not empty (inherit). Back from the menu the real ones are told of again, and these go.
        // The same when its player goes into a building, loads a save (their game says nothing then) or leaves.
        constexpr double kFrozenMs = 4000.0, kSilentMs = 1500.0;
        constexpr float kInheritWithin = 110.0f;
        double g_pausedAt[sa_net::kMaxPlayers] = {}; // 0: does not pause
        bool longPaused(int p, double now) { return g_pausedAt[p] > 0 && now - g_pausedAt[p] > kFrozenMs; }
        bool silent(const Around &at, int p) { return !at.seen[p] || at.stateAge[p] < 0 || at.stateAge[p] > kSilentMs; }
        // the owner does not look after what is here any more
        bool ownerGone(const Around &at, int p, uint8_t area)
        {
            return longPaused(p, at.now) || silent(at, p) || (at.me.area == area && at.others[p].area != area);
        }
        std::vector<CrowdOne> g_lastSent;
        // by the number they had, owner << 16 | the owner's number: told of under it again, the one here goes. A car a player has driven since stays:
        // its first owner hears that it is taken.
        struct Inherited
        {
            int32_t ped, car;
            uint16_t model; // as it was told: another one under that number is another car or person
            std::string who; // whose: they may be away for a while, and somebody else may get their number
            Riders rider{};
            bool driven = false; // by a player while its owner was away: to be said when they are back
        };
        std::unordered_map<uint32_t, Inherited> g_inherited;
        std::string g_whose[sa_net::kMaxPlayers]; // who has that number, or had it last
        struct Behind
        {
            int32_t car = 0;
            double until = 0;
            bool empty = false; // [sa fork] nobody sits in it: unclaimed, it goes
        };
        Behind g_behind[sa_net::kMaxPlayers]; // left behind with somebody in it, by who drove it
        // whose traffic each player shares (net/streets.h), and who makes one of their own, as of this frame
        int g_with[sa_net::kMaxPlayers] = {-1, -1, -1, -1, -1, -1, -1, -1};
        bool g_leads[sa_net::kMaxPlayers] = {};
        uint8_t g_follows = 0;
        struct HurtBy
        {
            int player;
            double until;
        };
        std::unordered_map<int32_t, HurtBy> g_hurtBy; // [sa fork] this game's cars, by handle
        double g_provoked[sa_net::kMaxPlayers] = {}; // when that player last hurt somebody of this game's
        std::atomic<int> g_policeCopies{0};
        // the type a copy is made with: the police and the gangs are what they are, so that the game (a crime, the radio) and the mods know them.
        // Not a player's (0 to 3), nor a mission's own kinds (23 and up)
        int typeFor(uint8_t type) { return type >= 4 && type <= 22 ? type : kPedTypeCivilian; }

        // ---- who fills the streets ----
        void chooseOwner(const Around &at)
        {
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (!at.connected || !at.seen[p] || !(at.others[p].flags & PlayerState::Paused))
                    g_pausedAt[p] = 0;
                else if (g_pausedAt[p] == 0 || g_pausedAt[p] > at.now)
                    g_pausedAt[p] = at.now;
            for (auto &[key, said] : g_ridersHeard) // who sits in the cars of a game that stands still goes on sitting there
                if (g_pausedAt[(key >> 16) % sa_net::kMaxPlayers] > 0 && at.now - said.at < 2 * kRidersAgainMs)
                    said.at = std::max(said.at, at.now - kRidersAgainMs);
            sa_net::streets::Seat seats[sa_net::kMaxPlayers];
            for (int p = 0; at.connected && p < sa_net::kMaxPlayers; ++p)
                if (p == at.own || at.seen[p])
                {
                    const PlayerState &s = p == at.own ? at.me : at.others[p];
                    // a game that stands still makes nobody, nor does one in a race. [sa fork] For a moment it still tells of its people (stillCrowd)
                    seats[p] = {true, (s.flags & PlayerState::Wanted) != 0, p != at.own && ((s.flags & PlayerState::NoStreets) != 0 || longPaused(p, at.now) || silent(at, p)), s.area, {s.pos[0], s.pos[1], s.pos[2]}, (s.how & PlayerState::Job) != 0};
                }
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (p != at.own)
                    g_with[p] = seats[p].here ? at.others[p].follows - 1 : -1;
            sa_net::streets::choose(seats, g_with);
            g_follows = at.connected && at.own >= 0 && at.own < sa_net::kMaxPlayers ? static_cast<uint8_t>(g_with[at.own] + 1) : uint8_t{0};
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                g_leads[p] = seats[p].here && !seats[p].still && g_with[p] < 0;
            g_makesOwn = (at.own < 0 || at.own >= sa_net::kMaxPlayers || g_with[at.own] < 0) && !g_empty;
        }
        // of the players who lead where this one is, the nearest to that place; of two about as near the lowest number: each game knows the
        // others' places a little late
        bool nearestLeader(const Around &at, const float pos[3])
        {
            constexpr float kAsNear = 2.0f;
            int best = -1;
            float near = 0;
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (const PlayerState &s = p == at.own ? at.me : at.others[p]; g_leads[p] && s.area == at.me.area)
                    if (const float d = metresApart(pos, s.pos); best < 0 || d < near - kAsNear)
                        best = p, near = d;
            return best == at.own;
        }
        // a race: what the game made for the streets goes. Not what a script or a mission made, no player's car, nothing of another game
        void sweep(double now)
        {
            const uint32_t me = rd32(a::kPlayersPed), mine = vehicleOf(me);
            if (mine && rd32(mine + n::kVehDriver) == me)
                if (const int32_t h = scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, mine); g_drove[0] != h)
                {
                    const auto at = std::find(g_drove.begin(), g_drove.end() - 1, h);
                    std::rotate(g_drove.begin(), at, at + 1);
                    g_drove[0] = h;
                }
            if (const uint32_t hit = mine && g_myNumber >= 0 ? rd32(mine + n::kPhysTouched) : 0; hit) // [sa fork] rammed
                hurtBy(hit, g_myNumber, true);
            static double next = 0;
            if (!g_empty || (now < next && next < now + 1000.0))
                return;
            next = now + 100.0;
            int room = 12; // commands at once
            eachOf(a::kVehPoolPtr, a::kVehPoolStride, [&](uint32_t car, int32_t h) {
                if (room <= 0 || car == mine || std::find(g_drove.begin(), g_drove.end(), h) != g_drove.end() || g_foreignCars.count(h) || !plainVehicle(static_cast<int>(sa_guest::rd16(car + a::kEntModelIndex))))
                    return;
                if (const uint8_t by = sa_guest::rd8(car + a::kVehMadeBy); (by != 1 && by != 3) || garage::keeps(car)) // [sa fork] garage: it would be gone from there
                    return;
                int32_t inside[9] = {};
                for (uint32_t s = 0; s < 9; ++s)
                    if (const uint32_t who = rd32(car + n::kVehDriver + 4 * s); sa_guest::inRam(who, n::kPedPoolStride))
                        if (inside[s] = scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, who); who == me || g_foreignPeds.count(inside[s]) || sa_guest::rd8(who + a::kPedMadeBy) != 1)
                            return;
                for (const int32_t who : inside)
                    if (who && !tryRun(kDeleteChar, {i(who)}))
                        return void(room = 0);
                room -= tryRun(kDeleteCar, {i(h)}) ? 2 : room;
            });
            eachOf(a::kPedPoolPtr, n::kPedPoolStride, [&](uint32_t ped, int32_t h) {
                if (room > 0 && ped != me && !vehicleOf(ped) && !g_foreignPeds.count(h) && sa_guest::rd8(ped + a::kPedMadeBy) == 1)
                    room -= tryRun(kDeleteChar, {i(h)}) ? 1 : room;
            });
        }

        // ---- [sa fork] the story's special characters (Smoke, Sweet, Ryder ...: models 290-299, whoever the mission loaded into that slot) ----
        // The host tells of them while the group plays its mission; a joiner makes a copy only once its own slot holds the same character
        // (sa_coopstory loads it by name). They are the mission's: never asked for or given back here.
        constexpr uint8_t kMadeByMission = 2, kMadeByParking = 3;
        // [sa fork] nobody else gets in: the mission's, or locked with nobody in it
        constexpr uint32_t kVehDoorLock = 0x500u; // 020A's: 1 open, 2 locked
        bool isLocked(uint32_t car) { return rd32(car + kVehDoorLock) == 2u; }
        bool shut(const CrowdOne &c) { return c.flags & CrowdOne::Mission || (!c.driver && c.flags & CrowdOne::Locked); }
        constexpr uint32_t kVehConsidered = 0x436; // [sa] CVehicle's flags, the byte after the siren's (sirenOn): bConsideredByPlayer
        constexpr uint8_t kConsidered = 0x20;
        // this player is on a mission or a side job (not the lock that only keeps missions away): the cars it made are not for the others
        bool onJob() { return coopstory::shareSpecials() || (freeroam::noStory() && sa_guest::onMission()); }
        // made by it, or somebody it made sits in it: vigilante puts its criminals into a car of the streets
        bool carOfJob(uint32_t car)
        {
            if (sa_guest::rd8(car + a::kVehMadeBy) == kMadeByMission)
                return true;
            for (uint32_t s = 0; s < 9; ++s)
                if (const uint32_t who = rd32(car + n::kVehDriver + 4 * s); sa_guest::inRam(who, n::kPedPoolStride) && who != rd32(a::kPlayersPed) && sa_guest::rd8(who + a::kPedMadeBy) == kMadeByMission)
                    return true;
            return false;
        }
        // a car of the disc the others can show: of a mod's added car the one it is made from (as for the car a player drives); -1: none
        int shownCar(uint32_t car)
        {
            const int model = static_cast<int>(sa_guest::rd16(car + a::kEntModelIndex)), of = model > sa_net::kLastVehicle ? newids::vehicleDonor(model) : model;
            return plainVehicle(of) ? of : -1;
        }
        bool special(int model) { return model >= 290 && model <= 299; }
        // [sa fork] Whom the others show for this person, 0: nobody. A mod's added person and a story character outside the shared story have one
        // of the ten special models, which the others have not or have somebody else in: somebody of the disc stands in
        // (a police officer, a member of the same gang, a woman or a man). Left out, a driver's car went on empty and shots came from nobody.
        int shownPerson(uint32_t ped)
        {
            const int model = static_cast<int>(sa_guest::rd16(ped + a::kEntModelIndex));
            if (knownPerson(model) || (special(model) && coopstory::shareSpecials()))
                return model;
            if (model <= 0 || (model >= sa_net::kFirstVehicle && model <= sa_net::kLastVehicle))
                return 0;
            constexpr uint16_t kGang[] = {102, 105, 108, 173, 121, 111, 117, 114}; // ePedType 7 to 14: Ballas, Grove, Vagos, Rifa, Da Nang, Mafia, Triads, Aztecas
            const uint32_t type = rd32(ped + n::kPedType);
            const int as = type == 6 ? 280 : type >= 7 && type < 7 + std::size(kGang) ? kGang[type - 7] : type == 5 || type == 22 ? 12 : 7;
            return knownPerson(as) ? as : 0;
        }
        bool showable(int model, uint8_t from) { return knownPerson(model) || (special(model) && from == 0 && coopstory::specialReady(model)); }
        bool askFor(int model) { return special(model) || askForModel(model); }
        void doneWith(int model)
        {
            if (!special(model))
                modelUsed(model);
        }

        // ---- telling the others ----
        // [sa fork] A person's number is its script handle (slot << 8 | the pool's flag byte, whose bit 7 is always clear for a live
        // one): our co-op mods (Emotes, Wingman, Trash Talk) name this game's people by handle in their messages, and the others find
        // the copy by that name. A car's number always has bit 7 set, so the two never meet.
        uint16_t numberFor(uint32_t key)
        {
            const bool car = key & kCarBit;
            auto [it, fresh] = g_mine.try_emplace(key, Mine{car ? g_nextId : static_cast<uint16_t>(key), g_round});
            if (fresh && car)
            {
                do
                    ++g_nextId;
                while (!(g_nextId & 0x80u));
                takeLog("new number", it->second.id, static_cast<int32_t>(key & ~kCarBit));
            }
            it->second.round = g_round;
            return it->second.id;
        }
        void describeState(CrowdOne &e, uint32_t entity, float health)
        {
            // a car without health burns for some seconds before it blows up: the copies wait for that
            const uint8_t kind = sa_guest::rd8(entity + n::kEntType);
            const bool isCar = (kind & n::kEntTypeMask) == n::kEntVehicle, dead = isCar ? (kind & n::kEntStateMask) == n::kEntWrecked : !(health > 0.0f);
            e.health = static_cast<uint16_t>(std::clamp(health, isCar && !dead ? 1.0f : 0.0f, 2000.0f));
            if (dead)
                e.flags |= CrowdOne::Dead;
            readVec(entity + n::kMoveSpeed, e.vel);
            for (float &v : e.vel)
                v = std::clamp(v * kSpeedUnit, -100.0f, 100.0f);
        }
        // [sa fork] what a person holds, whom it aims at, what it has fired
        void describeArms(CrowdOne &e, uint32_t ped, const Around &at)
        {
            const uint32_t slot = static_cast<uint32_t>(sa_guest::rd8(ped + n::kPedWeaponSlot)), weapon = slot < n::kWeaponSlots ? rd32(ped + n::kPedWeapons + slot * n::kWeaponStride) : 0;
            e.type = static_cast<uint8_t>(rd32(ped + n::kPedType) & 31u);
            e.weapon = weapon <= sa_net::kLastWeapon ? static_cast<uint8_t>(weapon) : 0;
            e.shots = shots::shotsOf(ped);
            if (const uint32_t task = shots::isGun(weapon) ? taskOf(ped, a::kUseGunVtbl) : 0)
            {
                const uint32_t whom = rd32(task + n::kGunTarget);
                e.target = CrowdOne::kAhead;
                if (whom && whom == rd32(a::kPlayersPed))
                    e.target = static_cast<uint8_t>(at.own + 1);
                else
                    for (size_t k = 0; whom && k < at.ghostCount; k += 2)
                        if (pedOf(at.ghosts[k]) == whom)
                            e.target = static_cast<uint8_t>(k / 2 + 1);
            }
        }
        // [sa fork] police and gangs who shoot out of their car. At whom: the player their last bullet went nearest to
        void describeShooters(CrowdOne &e, uint32_t car, const Around &at)
        {
            constexpr float kNearTo = 4.0f;
            const uint32_t me = rd32(a::kPlayersPed), most = static_cast<uint32_t>(sa_guest::rd8(car + n::kVehMaxPassengers));
            const shots::Shot *last = nullptr;
            uint32_t shotsAll = 0;
            for (uint32_t s = 0; s < 4 && s <= most; ++s)
                if (const uint32_t who = rd32(car + n::kVehDriver + 4 * s); sa_guest::inRam(who, n::kPedPoolStride) && who != me)
                {
                    shotsAll += shots::shotsOf(who);
                    if (!leansOut(who, at.now))
                        continue;
                    e.shooters |= static_cast<uint8_t>(1u << s);
                    if (const shots::Shot *l = shots::lastOf(who); l && (!last || l->at > last->at))
                        last = l;
                }
            e.shots = shotsAll & 3;
            if (!e.shooters)
                return;
            e.target = CrowdOne::kAhead;
            if (!last || at.now - last->at > 5000.0)
                return;
            const float way[3] = {last->to[0] - last->from[0], last->to[1] - last->from[1], last->to[2] - last->from[2]}, length = std::hypot(way[0], way[1], way[2]);
            float best = kNearTo;
            for (int p = 0; p < sa_net::kMaxPlayers && length > 0.1f; ++p)
                if (p == at.own || (at.seen[p] && at.others[p].area == at.me.area))
                {
                    const float *pos = p == at.own ? at.me.pos : at.others[p].pos;
                    float along = 0, off[3];
                    for (int k = 0; k < 3; ++k)
                        along += (pos[k] - last->from[k]) * way[k] / length;
                    for (int k = 0; k < 3; ++k)
                        off[k] = pos[k] - last->from[k] - way[k] / length * along;
                    if (const float d = std::hypot(off[0], off[1], off[2]); along > 0.0f && d < best)
                        best = d, e.target = static_cast<uint8_t>(p + 1);
                }
        }
        // [sa fork] is it thrown off its feet? The task of a person of the streets may be a part of another one
        bool offFeet(uint32_t ped)
        {
            const uint32_t intel = rd32(ped + a::kPedIntelligence);
            for (uint32_t k = 0; intel && k < n::kIntelTaskCount; ++k)
            {
                uint32_t t = rd32(intel + n::kIntelTasks + 4 * k);
                for (int deep = 0; deep < 5 && sa_guest::inRam(t, 0x44u) && rd32(t) >= 0x650000u && rd32(t) < 0x680000u; ++deep, t = rd32(t + a::kTaskChild))
                    if (rd32(t) == a::kFallAndGetUpVtbl)
                        if (const uint32_t part = rd32(t + a::kTaskChild); sa_guest::inRam(part, 4) && rd32(part) == a::kFallVtbl)
                            return true;
            }
            return false;
        }
        // [sa fork] off its feet, burning, hitting
        void describeActs(CrowdOne &e, uint32_t ped)
        {
            struct Hits
            {
                swing::Watched w;
                flinch::Watched f{};
                uint8_t combo = 0, move = 0, count = 0;
            };
            static std::unordered_map<uint32_t, Hits> hits; // who has hit somebody or is about to
            if (e.flags & CrowdOne::Dead)
                return;
            e.acts = static_cast<uint8_t>((offFeet(ped) ? CrowdOne::Down : 0) | (rd32(ped + a::byfile::cleoext::kPedFire) ? CrowdOne::Burning : 0) | (rd32(ped + n::kPedFlags) & n::kPedCrouched ? CrowdOne::Crouched : 0) | (flinch::runs(ped, flinch::kCower) ? CrowdOne::Cowers : 0));
            if (hits.size() > 300)
                hits.clear();
            Hits &h = hits[ped];
            if (swing::began(h.w, ped))
                h.combo = static_cast<uint8_t>(h.w.combo), h.move = static_cast<uint8_t>(h.w.shown), ++h.count;
            else if (const int k = flinch::began(h.f, ped); k >= 0 && k < flinch::kOfPed)
                h.combo = static_cast<uint8_t>(k / 8), h.move = static_cast<uint8_t>(k % 8), ++h.count;
            e.combo = h.combo, e.move = h.move, e.swings = h.count & 15;
        }
        void markForeign(const Around &at)
        {
            for (size_t k = 0; k < at.ghostCount; ++k)
                (k % 2 ? g_foreignCars : g_foreignPeds).insert(at.ghosts[k]);
            for (const auto &[key, c] : g_copies)
                g_foreignPeds.insert(c.ped), g_foreignPeds.insert(c.rider.begin(), c.rider.end()), g_foreignCars.insert(c.car);
            for (const Behind &b : g_behind)
                g_foreignCars.insert(b.car);
            for (const auto &[ped, w] : g_pulled)
                g_foreignPeds.insert(ped);
            std::erase_if(g_foreignPeds, [](int32_t h) { return !pedOf(h); });
            std::erase_if(g_foreignCars, [](int32_t h) { return !carOf(h); });
        }
        void noteRiders(uint32_t car, uint16_t number, double now)
        {
            std::array<RiderIs, kRiderSeats> is;
            const uint32_t seats = static_cast<uint32_t>(sa_guest::rd8(car + n::kVehMaxPassengers));
            for (uint32_t s = 0; s < std::min(kRiderSeats, seats); ++s)
                if (const uint32_t who = rd32(car + n::kVehDriver + 4 * (s + 1)); sa_guest::inRam(who, n::kPedPoolStride) && who != rd32(a::kPlayersPed))
                    if (const int model = shownPerson(who); model && !g_foreignPeds.count(scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, who)))
                        is[s] = {static_cast<uint16_t>(model), static_cast<uint8_t>(rd32(who + n::kPedType) & 31u), !(rdf(who + n::kPedHealth) > 0.0f), safe(who), gunOf(who)};
            const uint32_t driver = rd32(car + n::kVehDriver) == rd32(a::kPlayersPed) ? 0 : rd32(car + n::kVehDriver);
            const bool driverSafe = sa_guest::inRam(driver, n::kPedPoolStride) && safe(driver);
            const uint8_t driverGun = sa_guest::inRam(driver, n::kPedPoolStride) && driver != rd32(a::kPlayersPed) && leansOut(driver, now) ? gunOf(driver) : uint8_t{0};
            const bool none = !driverSafe && !driverGun && std::none_of(is.begin(), is.end(), [](const RiderIs &r) { return r.model; });
            const auto it = g_ridersSaid.find(number);
            if (it == g_ridersSaid.end() ? none : it->second.is == is && it->second.driverSafe == driverSafe && it->second.driverGun == driverGun && now - it->second.at < kRidersAgainMs)
                return;
            if (g_riderNews.size() > 1000) // the rest with the next round
                return;
            if (none)
                g_ridersSaid.erase(it);
            else
                g_ridersSaid[number] = {is, now, driverSafe, driverGun};
            for (const int v : {number & 0xFF, number >> 8, static_cast<int>(std::count_if(is.begin(), is.end(), [](const RiderIs &r) { return r.model; })) + (driverSafe || driverGun)})
                g_riderNews.push_back(static_cast<uint8_t>(v));
            if (driverSafe || driverGun)
                g_riderNews.insert(g_riderNews.end(), {kDriver, driverSafe, driverGun, 0});
            for (uint32_t s = 0; s < kRiderSeats; ++s)
                if (is[s].model)
                    for (const int v : {static_cast<int>(s), is[s].model & 0xFF, is[s].model >> 8 | is[s].gun << 1, is[s].type | (is[s].dead ? 0x80 : 0) | (is[s].safe ? 0x40 : 0)})
                        g_riderNews.push_back(static_cast<uint8_t>(v));
        }
        void tellOthers(const Around &at, std::vector<CrowdOne> &send)
        {
            g_nextTell = at.now + kTellEveryMs;
            ++g_round;
            const uint32_t me = rd32(a::kPlayersPed), myCar = rd32(me + n::kPedFlags) & n::kPedInVehicle && !acts::steppedOut(me) ? rd32(me + n::kPedVehicle) : 0; // stands beside it: parked for the others
            struct Near
            {
                float order;
                uint32_t entity;
                int32_t handle;
                bool car;
            };
            std::vector<Near> near;
            const bool job = onJob();
            const auto consider = [&](uint32_t entity, int32_t handle, bool car) {
                if (!sa_guest::inRam(rd32(entity + n::kEntMatrix), 0x40u))
                    return;
                // [sa fork] who was told of a moment ago stays, unless somebody else is clearly nearer: at the limit they would come and go
                const auto known = g_mine.find(static_cast<uint32_t>(handle) | (car ? kCarBit : 0));
                const float stays = known != g_mine.end() && known->second.round + 1 == g_round ? kStays : 0.0f, within = kTellWithin + std::min(stays, 8.0f);
                float pos[3], best = within;
                entityPosition(entity, pos);
                for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                    if (p != at.own && at.seen[p] && at.others[p].area == at.me.area)
                        best = std::min(best, metresApart(pos, at.others[p].pos));
                if (best < within)
                    near.push_back({best - stays, entity, handle, car});
            };
            eachOf(a::kPedPoolPtr, n::kPedPoolStride, [&](uint32_t ped, int32_t h) {
                if (ped != me && !(rd32(ped + n::kPedFlags) & n::kPedInVehicle) && shownPerson(ped) && !g_foreignPeds.count(h))
                    consider(ped, h, false);
            });
            eachOf(a::kVehPoolPtr, a::kVehPoolStride, [&](uint32_t car, int32_t h) {
                if (car == myCar || shownCar(car) < 0 || g_foreignCars.count(h))
                    return;
                static std::unordered_set<int32_t> kept;
                if (!garage::keeps(car))
                    return void(kept.erase(h)), consider(car, h, true);
                if (kept.insert(h).second) // [sa fork] this player's own, in a garage: nobody can take what nobody hears of
                    takeLog(fmt<64>("kept in its garage (made by %u)", sa_guest::rd8(car + a::kVehMadeBy)).c_str(), 0, h);
            });
            const size_t count = std::min(near.size(), kTellMost);
            std::partial_sort(near.begin(), near.begin() + static_cast<std::ptrdiff_t>(count), near.end(), [](const Near &x, const Near &y) { return x.order < y.order; });
            near.resize(count);
            for (const Near &w : near)
            {
                CrowdOne e;
                e.id = numberFor(static_cast<uint32_t>(w.handle) | (w.car ? kCarBit : 0));
                e.model = static_cast<uint16_t>(w.car ? shownCar(w.entity) : shownPerson(w.entity));
                if (w.car)
                {
                    e.flags = CrowdOne::Car;
                    readPose(w.entity, e.pos, e.quat);
                    e.colour[0] = static_cast<uint8_t>(sa_guest::rd8(w.entity + a::kVehColours)), e.colour[1] = static_cast<uint8_t>(sa_guest::rd8(w.entity + a::kVehColours + 1));
                    extrasOf(w.entity, e.extra);
                    if (const uint32_t d = rd32(w.entity + n::kVehDriver); d != me && sa_guest::inRam(d, n::kPedPoolStride))
                    {
                        if (!(rdf(d + n::kPedHealth) > 0.0f))
                            e.flags |= CrowdOne::DriverDead;
                        else if (const int m = shownPerson(d))
                            e.driver = static_cast<uint16_t>(m), e.type = static_cast<uint8_t>(rd32(d + n::kPedType) & 31u);
                    }
                    describeState(e, w.entity, rdf(w.entity + n::kVehHealth));
                    if (sirenOn(w.entity))
                        e.flags |= CrowdOne::Siren;
                    if (e.driver) // [sa fork]
                    {
                        const float steer = rdf(w.entity + n::kVehSteer);
                        e.flags |= static_cast<uint8_t>((rdf(w.entity + n::kVehBrake) > kBrakes ? CrowdOne::Braking : 0) | (steer > kTurns / 2 ? CrowdOne::Left : steer < -kTurns / 2 ? CrowdOne::Right : 0));
                    }
                    else if (!sa_guest::inRam(rd32(w.entity + n::kVehDriver), 4) && isLocked(w.entity))
                        e.flags |= CrowdOne::Locked;
                    if (job && carOfJob(w.entity))
                        e.flags |= CrowdOne::Mission;
                    noteRiders(w.entity, e.id, at.now), describeShooters(e, w.entity, at);
                }
                else
                {
                    const float half = facingOf(w.entity) * 0.5f;
                    entityPosition(w.entity, e.pos);
                    e.quat[2] = std::sin(half), e.quat[3] = std::cos(half);
                    describeState(e, w.entity, rdf(w.entity + n::kPedHealth));
                    describeArms(e, w.entity, at), describeActs(e, w.entity);
                    if (safe(w.entity))
                        e.flags |= CrowdOne::Mission;
                    if (job && sa_guest::rd8(w.entity + a::kPedMadeBy) == kMadeByMission)
                        e.flags |= CrowdOne::OfScript; // can be hurt, but nobody else's (recruited, or inherited in a long pause)
                }
                send.push_back(e);
            }
            g_told = send.size();
            for (auto it = g_mine.begin(); it != g_mine.end();) // the far ones keep their number for a while
                it = g_round - it->second.round > 300 && !(it->first & kCarBit && carOf(static_cast<int32_t>(it->first & ~kCarBit))) ? g_mine.erase(it) : std::next(it); // [sa fork] a car as long as it is there: another player may look after it under that number
            std::erase_if(g_ridersSaid, [&](const auto &r) { return at.now - r.second.at > 2 * kRidersAgainMs; });
        }

        // ---- what the others did to this game's ----
        // false: dead of it
        bool hurtPerson(int32_t handle, uint32_t ped, float lost)
        {
            if (safe(ped))
                return true;
            const float left = rdf(ped + n::kPedHealth) - lost;
            if (left >= 1.0f)
                return run(kCharHealth, {i(handle), i(static_cast<int32_t>(left))}), true;
            if (left + lost > 0.0f)
                killPerson(handle);
            return false;
        }
        // [sa fork] Hurt by another player: here only the health went down, nobody would look up. The police and the gangs go for that player's
        // copy, anybody else runs from it. A mission's people keep the task their script gave them: they feel the hit as one from that copy, and their
        // script's own rules for that say what they do about it. Not who walks with this player.
        void askRecruit(int32_t handle, std::function<void(bool)> then);
        void minds(int32_t handle, uint32_t ped, const Around &at, int player)
        {
            static std::unordered_map<int32_t, double> next;
            std::erase_if(next, [&](const auto &e) { return at.now > e.second || at.now + 10000.0 < e.second; });
            g_provoked[player] = at.now;
            const size_t k = 2 * static_cast<size_t>(player);
            const int32_t ghost = k < at.ghostCount ? at.ghosts[k] : 0;
            if (!pedOf(ghost) || next.count(handle))
                return;
            if (sa_guest::rd8(ped + a::kPedMadeBy) != 1)
            {
                if (sa_guest::rd8(ped + a::kPedMadeBy) == kMadeByMission && onJob() && !safe(ped))
                    next[handle] = at.now + 1000.0, askRecruit(handle, [handle, ghost, weapon = static_cast<uint32_t>(at.others[player].weapon)](bool mine) {
                        if (!mine)
                            harm::feel(handle, ghost, weapon);
                    });
                return;
            }
            next[handle] = at.now + 3000.0;
            constexpr uint32_t kCop = 6, kLastGang = 16; // ePedType: the gangs are 7 to 16
            const uint32_t type = rd32(ped + n::kPedType);
            const float *from = at.others[player].pos;
            if (type >= kCop && type <= kLastGang)
                run(kAttack, {i(handle), i(ghost)});
            else
                run(kFleePoint, {i(handle), f(from[0]), f(from[1]), f(from[2]), f(40.0f), i(10000)});
        }
        // [sa fork] A third player has two of it for a moment: the one its owner has not taken away yet and the one that player tells of now. True: that
        // one is known here, so this one goes
        bool toldByTaker(const Copy &c, const Around &at)
        {
            constexpr float kAsNear = 10.0f;
            if (c.taker < 0 || c.taker == at.own || c.busy || at.now - c.takenAt > 5000.0)
                return false;
            const auto same = [&](uint16_t model, const float pos[3]) { return model == c.is.model && metresApart(pos, c.is.pos) < kAsNear; };
            if (const PlayerState &s = at.others[c.taker]; at.seen[c.taker] && c.is.flags & CrowdOne::Car && s.flags & PlayerState::InVehicle && !s.rides() && same(s.model, s.pos))
                return true;
            return std::any_of(g_copies.begin(), g_copies.end(), [&](const auto &o) {
                return static_cast<int>(o.first >> 16) == c.taker && !((o.second.is.flags ^ c.is.flags) & CrowdOne::Car) && o.second.heard >= c.takenAt && same(o.second.is.model, o.second.is.pos);
            });
        }
        // who has taken that car, as long as they have none of it here yet; -1: it is not needed any more
        int heirOf(const Copy &c, const Around &at)
        {
            if (!(c.is.flags & CrowdOne::Car) || c.taker < 0)
                return -1;
            const size_t k = 2 * static_cast<size_t>(c.taker) + 1;
            const uint32_t theirs = k < at.ghostCount ? carOf(at.ghosts[k]) : 0;
            const bool has = (theirs && sa_guest::rd16(theirs + a::kEntModelIndex) == c.is.model) || std::any_of(g_copies.begin(), g_copies.end(), [&](const auto &o) {
                return static_cast<int>(o.first >> 16) == c.taker && o.second.made && o.second.is.model == c.is.model && metresApart(o.second.is.pos, c.is.pos) < 10.0f;
            });
            return has ? -1 : c.taker;
        }
        // that player has taken this car, and the one of its last owner is still here: that one becomes it in a moment
        bool comesByHand(uint32_t key, const Copy &c)
        {
            return std::any_of(g_copies.begin(), g_copies.end(), [&](const auto &o) {
                return o.first != key && o.second.taker == static_cast<int>(key >> 16) && o.second.made && c.heard - o.second.takenAt < 5000.0 && o.second.is.model == c.is.model && metresApart(o.second.is.pos, c.is.pos) < 10.0f;
            });
        }
        constexpr double kAnswerMs = 60000.0, kReachMs = 3000.0;
        constexpr double kGiveUpMs = 10000.0; // a no that comes later (its owner stood in the pause menu) throws nobody out of a car they drive
        void sayTaken(uint32_t key, double now)
        {
            ModEvent e;
            e.to = static_cast<uint8_t>(key >> 16), e.id = kEventTaken, e.count = 1, e.whole = 1;
            e.value[0] = key & 0xFFFFu;
            g_answers.push_back(e);
            g_gone[key] = now + 5000.0;
        }
        void refuse(const ModEvent &e, int has = -1) // has: whose it is, -1: this player's
        {
            ModEvent r;
            r.to = e.from, r.id = kEventRefused, r.count = 2, r.whole = 3;
            r.value[0] = e.value[0], r.value[1] = static_cast<uint32_t>(has < 0 ? g_myNumber : has);
            g_answers.push_back(r);
            takeLog("said no", e.value[0], 0, e.from);
        }
        // the car this player took is another's: out of it, and it goes. What its driver tells of it, or its owner, brings the copy.
        void giveUp(uint32_t key)
        {
            const auto it = g_took.find(key);
            if (it == g_took.end())
                return;
            const Took t = it->second;
            takeLog("given up", key, t.car);
            g_took.erase(it), g_gone.erase(key);
            std::erase_if(g_adopted, [&](const Adopted &w) { return w.car == t.car; });
            const uint32_t car = carOf(t.car), me = rd32(a::kPlayersPed);
            if (const int32_t h = car ? scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, me) : 0)
            {
                float pos[3];
                entityPosition(me, pos);
                if (vehicleOf(me) == car)
                    run(kWarpOut, {i(h), f(pos[0]), f(pos[1]), f(pos[2] + 1.0f)});
                else if (float at[3]; entityPosition(car, at), metresApart(pos, at) < 10.0f)
                    run(kClearTasks, {i(h)}); // on the way to its door
            }
            if (pedOf(t.ped) && pedOf(t.ped) != me)
                run(kDeleteChar, {i(t.ped)});
            for (const int32_t r : t.rider)
                if (pedOf(r))
                    run(kDeleteChar, {i(r)});
            if (car)
                run(kDeleteCar, {i(t.car)}), g_foreignCars.insert(t.car); // not told of as this game's own while it goes
            std::fprintf(stderr, "[net] another player had that car first (%u of player %u)\n", key & 0xFFFFu, key >> 16);
        }
        // "enter a car" beside one of this game's own: for a moment nobody else gets it
        void reachFor(const Around &at)
        {
            const uint32_t me = rd32(a::kPlayersPed);
            if (!at.enterPressed || rd32(me + n::kPedFlags) & n::kPedInVehicle)
                return;
            float near = 7.0f;
            for (const auto &[key, m] : g_mine)
                if (const int32_t h = static_cast<int32_t>(key & ~kCarBit); const uint32_t car = key & kCarBit ? carOf(h) : 0)
                {
                    float pos[3];
                    entityPosition(car, pos);
                    if (const float d = metresApart(pos, at.me.pos); d < near)
                        near = d, g_reachFor = h, g_reachUntil = at.now + kReachMs;
                }
        }
        // [sa fork] is that person one of this player's recruits? `then` hears it a moment later
        void askRecruit(int32_t handle, std::function<void(bool)> then)
        {
            constexpr uint16_t kPlayerGroup = 0x07AF, kInGroup = 0x06EE; // GET_PLAYER_GROUP, IS_GROUP_MEMBER
            const uint32_t world = g_world;
            script::call(kPlayerGroup, {i(0), Arg::out()}, [handle, world, then](const script::Result &r) {
                if (world != g_world || !r.ok || !pedOf(handle))
                    return;
                script::call(kInGroup, {i(handle), i(r.out[0].asInt())}, [world, then](const script::Result &r2) {
                    if (world == g_world && r2.ok)
                        then(r2.cond == 1);
                });
            });
        }

        void handOn(int p, int32_t car, double now);
        void obey(const ModEvent &e, const Around &at)
        {
            if (e.count < 1 || e.from >= sa_net::kMaxPlayers || !at.seen[e.from])
                return;
            if (e.id == kEventRefused)
            {
                const uint32_t key = static_cast<uint32_t>(e.from) << 16 | (e.value[0] & 0xFFFFu);
                if (const auto t = g_took.find(key); t != g_took.end() && t->second.car && e.count == 2 && e.value[1] < static_cast<uint32_t>(sa_net::kMaxPlayers) && static_cast<int>(e.value[1]) != at.own)
                    g_lostTo = static_cast<int>(e.value[1]); // [sa fork] beside them, then
                return giveUp(key);
            }
            if (e.id == kEventTaken && e.count == 2) // [sa fork] from somebody else than this player
            {
                if (const auto c = g_copies.find((e.value[1] & 0xFFFFu) << 16 | (e.value[0] & 0xFFFFu)); c != g_copies.end() && e.value[1] != e.from)
                    c->second.taker = e.from, c->second.takenAt = at.now;
                return;
            }
            const auto it = std::find_if(g_mine.begin(), g_mine.end(), [&](const auto &m) { return m.second.id == e.value[0]; });
            if (it == g_mine.end())
            {
                if (const auto h = g_handed.find(e.value[0]); e.id == kEventTaken && h != g_handed.end() && h->second.to != e.from)
                    refuse(e, h->second.to);
                return;
            }
            const bool isCar = it->first & kCarBit;
            const int32_t handle = static_cast<int32_t>(it->first & ~kCarBit);
            const uint32_t entity = isCar ? carOf(handle) : pedOf(handle), me = rd32(a::kPlayersPed);
            float pos[3];
            entityPosition(entity, pos);
            if (!entity || entity == me || (e.id != kEventTaken && metresApart(pos, at.others[e.from].pos) > 2 * kTellWithin)) // a car that was taken may be anywhere by now
                return;
            if (isCar && garage::keeps(entity)) // [sa fork] put there a moment ago, that player still had a copy of it
                return void(e.id == kEventTaken ? refuse(e) : void());
            if (touch::Push push; e.id == kEventPush)
            {
                if (isCar && touch::readPush(e, push) && touch::give(entity, push, false, at.now))
                    hurtBy(entity, e.from, true), at.passing[e.from].until = at.now + kPassMs;
            }
            else if (e.id == kEventHurt && e.count == 3 && e.value[2] >= 1 && e.value[2] <= 1 + kRiderSeats && isCar && e.value[1] <= kCarGone)
            {
                const uint32_t seat = e.value[2] - 1; // [sa fork] shot at the wheel of the copy (0), or in another seat
                const uint32_t who = seat > static_cast<uint32_t>(sa_guest::rd8(entity + n::kVehMaxPassengers)) ? 0 : rd32(entity + n::kVehDriver + 4 * seat);
                if (const int32_t h = who && who != me ? scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, who) : 0; h && !g_foreignPeds.count(h))
                    hurtPerson(h, who, static_cast<float>(e.value[1]));
            }
            else if (e.id == kEventHurt && e.count == 2 && e.value[1] <= kCarGone)
            {
                const float lost = static_cast<float>(e.value[1]);
                const float had = rdf(entity + (isCar ? n::kVehHealth : n::kPedHealth));
                if (!(had > 0.0f) || (sa_guest::rd8(entity + a::kPhysProofs) & (isCar && e.value[1] >= kCarGone ? 0x80 : 0x04)))
                    return;
                if (isCar && e.value[1] < kCarGone) // [sa fork]
                    hurtBy(entity, e.from);
                else if (isCar) // it blew up over there, and whom that hurt has been told: not once more
                    hurtNear(pos, e.from), hurtBy(entity, kTold);
                if (isCar && e.value[1] >= kCarGone)
                    run(kExplodeCar, {i(handle)});
                else if (isCar) // not to 0, which says "blown up": it burns first, and the copies blow up when it does
                    wrf(entity + n::kVehHealth, std::fmax(1.0f, had - lost));
                else if (hurtPerson(handle, entity, lost))
                    minds(handle, entity, at, e.from);
            }
            else if (e.id == kEventTaken && !isCar && !vehicleOf(entity)) // recruited over there, unless this player was first
            {
                if (onJob() && sa_guest::rd8(entity + a::kPedMadeBy) == kMadeByMission)
                    return refuse(e); // [sa fork] the script would take them for dead
                askRecruit(handle, [e, handle, key = it->first](bool mine) {
                    if (mine)
                        return refuse(e);
                    run(kDeleteChar, {i(handle)});
                    g_handed[e.value[0]] = {e.from, sa_clock::nowMsF() + kAnswerMs};
                    g_mine.erase(key);
                });
            }
            else if (e.id == kEventTaken && isCar)
            {
                if (vehicleOf(me) == entity || (g_reachFor == handle && at.now < g_reachUntil))
                    return refuse(e); // [sa fork] this player sits in it, or was at its door first
                if (isLocked(entity) && !sa_guest::inRam(rd32(entity + n::kVehDriver), 4))
                    return refuse(e);
                if (onJob() && carOfJob(entity))
                    return refuse(e); // [sa fork] the mission needs it, and whoever sits in it (the others' copies are locked: only pressed just before)
                // the other player sits in it now: theirs. Whoever sat in it here goes with it.
                for (uint32_t s = 0; s < 9; ++s)
                    if (const int32_t who = scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, rd32(entity + n::kVehDriver + 4 * s)))
                        run(kDeleteChar, {i(who)});
                std::replace(g_drove.begin(), g_drove.end(), handle, 0);
                handOn(e.from, handle, at.now); // [sa fork] their copy from now on
                g_foreignCars.insert(handle); // it is here for a moment yet: told of again, by a new number, everybody would copy a car that goes
                g_handed[e.value[0]] = {e.from, at.now + kAnswerMs};
                takeLog("handed over", e.value[0], handle, e.from);
                g_mine.erase(it);
                for (auto w = g_inherited.begin(); w != g_inherited.end(); ++w) // it was another's before: they have to know as well
                    if (w->second.car == handle)
                    {
                        if (at.seen[w->first >> 16] && at.names[w->first >> 16] == w->second.who)
                            sayTaken(w->first, at.now), g_inherited.erase(w);
                        else
                            w->second.driven = true; // [sa fork]
                        break;
                    }
            }
        }

        // ---- the copies ----
        // [sa fork] a car goes from one player's hands into another's: the same one stays here until the news of it takes it up (showCopy, takeBack)
        void handOn(int p, int32_t car, double now)
        {
            // one of this game's own streets would be cleared away as soon as nobody looks: a script's from now on, as every copy, and counted as one
            if (const uint32_t veh = carOf(car), by = veh ? sa_guest::rd8(veh + a::kVehMadeBy) : 0; by == 1 || by == kMadeByParking)
            {
                sa_guest::wr8(veh + a::kVehMadeBy, kMadeByMission);
                const uint32_t was = by == 1 ? a::kCarsOfStreets : a::kCarsParked;
                sa_guest::wr32(was, std::max(rd32(was), 1u) - 1u), sa_guest::wr32(a::kCarsOfScripts, rd32(a::kCarsOfScripts) + 1u);
            }
            if (const int32_t old = g_behind[p].car; old && old != car && g_behind[p].empty && carOf(old))
                run(kDeleteCar, {i(old)});
            g_behind[p] = {car, now + 2500.0, true};
            g_foreignCars.insert(car);
            run(kCarProofs, {i(car), i(0), i(0), i(0), i(0), i(0)}), run(kLockDoors, {i(car), i(1)});
        }
        // [sa fork] false: as takeOut
        bool douse(Copy &c)
        {
            if (c.flames && !tryRun(kKillFx, {i(c.flames)}))
                return false;
            return c.flames = 0, c.burns = false, true;
        }
        // false: the game's command list is full (many go at once when a session ends), ask again next frame
        // [sa fork] `heir`: the player whose game tells of that car from now on, or who drives it: the car stays, it only changes hands
        bool takeOut(Copy &c, int heir = -1)
        {
            if (!douse(c))
                return false;
            c.lies = false;
            if (const uint32_t me = rd32(a::kPlayersPed), car = carOf(c.car); car && vehicleOf(me) == car) // left behind with this player in it (leaveBehind)
            {
                heir = -1;
                float pos[3];
                entityPosition(car, pos);
                if (!tryRun(kWarpOut, {i(scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, me)), f(pos[0] + 2.2f), f(pos[1]), f(pos[2] + 0.5f)}))
                    return false;
            }
            if (pedOf(c.ped) && !tryRun(kDeleteChar, {i(c.ped)}))
                return false;
            c.ped = 0;
            for (int32_t &r : c.rider)
            {
                if (pedOf(r) && !tryRun(kDeleteChar, {i(r)}))
                    return false;
                r = 0;
            }
            if (carOf(c.car) && heir >= 0 && !c.dead)
                handOn(heir, c.car, sa_clock::nowMsF());
            else if (carOf(c.car) && !tryRun(kDeleteCar, {i(c.car)}))
                return false;
            c.car = 0, c.made = false;
            return true;
        }
        void copyStep(uint32_t key, uint16_t op, std::vector<Arg> args, std::function<void(Copy &, const script::Result &)> next)
        {
            const uint32_t world = g_world;
            ++g_making;
            g_copies[key].busy = true;
            const bool queued = script::call(op, std::move(args), [key, op, world, next](const script::Result &r) {
                if (world != g_world)
                    return;
                --g_making;
                const auto it = g_copies.find(key); // a busy one is never erased
                if (it == g_copies.end())
                    return;
                it->second.busy = false;
                if (!r.ok)
                {
                    it->second.nextTry += 3000.0;
                    std::fprintf(stderr, "[net] a copy's command %04X: %s\n", op, r.error.c_str());
                    return;
                }
                next(it->second, r);
            });
            if (!queued)
                --g_making, g_copies[key].busy = false;
        }
        // how many more copies may be made; below 0: too many are there
        int roomIn(uint32_t poolPtr, int keepFree, int most, bool many)
        {
            const uint32_t pool = rd32(poolPtr), flags = rd32(pool + 4), size = std::min(rd32(pool + 8), 2000u);
            int n = 0;
            for (uint32_t s = 0; s < size; ++s)
                n += sa_guest::rd8(flags + s) >> 7 & 1;
            return many ? std::min(n - keepFree, most - (static_cast<int>(size) - n)) : n - keepFree;
        }
        // many players and no room: the farthest copy goes when there are too many, or for one that waits much nearer
        void giveWay(const Around &at, bool cars)
        {
            Copy *far = nullptr;
            float farthest = 0, nearest = kShowWithin;
            for (auto &[key, c] : g_copies)
            {
                const bool isCar = c.is.flags & CrowdOne::Car;
                const float away = metresApart(c.is.pos, at.me.pos);
                if (c.made && !c.busy && !c.dead && isCar == cars && away > farthest)
                    far = &c, farthest = away;
                else if (!c.made && (isCar || !(c.is.flags & CrowdOne::Dead)) && (isCar == cars || (isCar && c.is.driver)))
                    nearest = std::min(nearest, away);
            }
            if (far && ((cars ? g_roomCars : g_roomPeople) < 0 || nearest + kNearerBy < farthest) && takeOut(*far))
                far->nextTry = at.now + 1000.0;
        }
        // how near a car or person has to be for a new copy of it; 0: none is made
        float reachFor(const CrowdOne &e)
        {
            const int room = e.flags & CrowdOne::Car ? (e.driver ? std::min(g_roomCars, g_roomPeople) : g_roomCars) : g_roomPeople;
            return room <= 0 ? 0.0f : room >= kAmple ? kShowWithin : kShowLeast + (kShowWithin - kShowLeast) * static_cast<float>(room) / kAmple;
        }
        // every model in use stays in memory: of so many kinds copies are made, and no more
        bool roomForModel(int model)
        {
            std::set<int> used;
            for (const auto &[key, c] : g_copies)
                if (c.made)
                {
                    used.insert(c.is.model);
                    if (c.is.driver && c.is.flags & CrowdOne::Car)
                        used.insert(c.is.driver);
                }
            return used.count(model) || used.size() < kModelsMost;
        }
        // A car changes hands: its new owner tells of it while the old one, or the copy of it, still stands here for a moment. A second car made
        // inside it threw out who was just getting in, or both players sat in one each. Not for ever: two like it may lie on each other.
        bool placeTaken(Copy &c, const float pos[3], double now)
        {
            constexpr float kInside = 1.5f;
            constexpr double kWaitMost = 4000.0;
            bool taken = false;
            eachOf(a::kVehPoolPtr, a::kVehPoolStride, [&](uint32_t car, int32_t) {
                if (taken || sa_guest::rd16(car + a::kEntModelIndex) != c.is.model || !sa_guest::inRam(rd32(car + n::kEntMatrix), 0x40u))
                    return;
                float there[3];
                entityPosition(car, there);
                taken = metresApart(pos, there) < kInside;
            });
            if (taken && !c.waits)
                c.waits = now;
            if (!taken)
                c.waits = 0;
            return taken && now - c.waits < kWaitMost;
        }
        // [sa fork] A shop's clerk, a club's dancers: the building's script makes them in the game of everybody who is in there, on the same spot. (Not
        // left out by the teller: a friend's companion is made by a script as well, and only in the friend's game.) A companion of this player's
        // is nobody's twin: both may have the same one. `wait`: that is not known yet.
        struct Walks
        {
            double asked = 0;
            int with = -1; // this player: 1 yes, 0 no, -1 not known
        };
        std::unordered_map<int32_t, Walks> g_walks; // the people of this game's scripts, by handle
        int32_t ownTwin(const Copy &c, uint8_t area, double now, bool &wait)
        {
            constexpr float kLeaves = 8.0f; // metres: a clerk walks about behind the counter, somebody's companion goes away with them
            if (!area || c.is.flags & CrowdOne::Car || onJob())
                return 0;
            float pos[3];
            if (const uint32_t was = pedOf(c.twin))
                if (entityPosition(was, pos); metresApart(pos, c.is.pos) < kLeaves)
                    return c.twin;
            int32_t is = 0;
            eachOf(a::kPedPoolPtr, n::kPedPoolStride, [&](uint32_t ped, int32_t h) {
                if (is || static_cast<int>(sa_guest::rd16(ped + a::kEntModelIndex)) != c.is.model || sa_guest::rd8(ped + a::kPedMadeBy) != kMadeByMission || g_foreignPeds.count(h) || ped == rd32(a::kPlayersPed))
                    return;
                if (entityPosition(ped, pos); metresApart(pos, c.is.pos) >= 1.5f)
                    return;
                if (g_walks.size() > 100)
                    g_walks.clear();
                Walks &w = g_walks[h];
                if (!w.asked || now - w.asked > 2000.0 || w.asked > now)
                    w.asked = now, askRecruit(h, [h](bool mine) { g_walks[h].with = mine; });
                if (w.with < 0)
                    wait = true;
                else if (!w.with)
                    is = h;
            });
            return is;
        }
        // [sa fork] the one just made does not look like who was asked for: it goes, and the next one is made as a civilian
        bool otherLook(Copy &c, int32_t &ped, int model)
        {
            const uint32_t who = pedOf(ped);
            if (c.plain || !who || static_cast<int>(sa_guest::rd16(who + a::kEntModelIndex)) == model)
                return false;
            takeLog(fmt<96>("model %u instead of %d", sa_guest::rd16(who + a::kEntModelIndex), model).c_str(), 0, 0);
            return run(kDeleteChar, {i(ped)}), ped = 0, c.plain = true;
        }
        void makeCopy(uint32_t key, Copy &c, const PlayerState &s, double now)
        {
            // [sa fork] who comes later finds the bodies too, while there is room for people
            if (now < c.nextTry || g_making >= kMakingMost || (c.is.flags & CrowdOne::Dead && !(c.is.flags & CrowdOne::Car) && (c.buried || g_roomPeople <= kRidersLeaveFree)))
                return;
            c.nextTry = now + 150.0;
            const CrowdOne e = c.is;
            if (e.flags & CrowdOne::Car && placeTaken(c, s.pos, now))
                return void(c.nextTry = 0);
            --(e.flags & CrowdOne::Car ? g_roomCars : g_roomPeople);
            if (!roomForModel(e.model) || !askFor(e.model))
                return;
            copyStep(key, kModelLoaded, {i(e.model)}, [key, e, s, plain = c.plain](Copy &, const script::Result &r) {
                if (r.cond != 1)
                    return;
                if (!(e.flags & CrowdOne::Car))
                    return copyStep(key, kCreateChar, {i(plain ? kPedTypeCivilian : typeFor(e.type)), i(e.model), f(s.pos[0]), f(s.pos[1]), f(s.pos[2]), Arg::out()}, [e](Copy &c2, const script::Result &r2) {
                        c2.ped = r2.out[0].asInt();
                        if (otherLook(c2, c2.ped, e.model)) // [sa fork]
                            return doneWith(e.model);
                        c2.made = true, c2.written = 0, c2.gait = {}, c2.crouched = c2.cowers = false;
                        calm::g_people.insert(pedOf(c2.ped));
                        c2.weapon = 0, c2.aims = c2.counted = false, c2.swings = e.swings;
                        doneWith(e.model);
                    });
                nextExtras(e.model, e.extra);
                copyStep(key, kCreateCar, {i(e.model), f(s.pos[0]), f(s.pos[1]), f(s.pos[2]), Arg::out()}, [key, e](Copy &c2, const script::Result &r2) {
                    takeLog("copy made", key, r2.out[0].asInt());
                    c2.car = r2.out[0].asInt(), c2.made = true, c2.locked = false, c2.written = 0, c2.wreck = e.flags & CrowdOne::Dead;
                    run(kCarColour, {i(c2.car), i(e.colour[0]), i(e.colour[1])});
                    modelUsed(e.model);
                });
            });
        }
        // somebody at the wheel, once the model is there
        void seatDriver(uint32_t key, Copy &c, double now)
        {
            if (!c.is.driver || pedOf(c.ped) || now < c.nextTry || g_making >= kMakingMost || g_roomPeople <= 0)
                return;
            c.nextTry = now + 150.0;
            --g_roomPeople;
            const int model = c.is.driver, type = c.plain ? kPedTypeCivilian : typeFor(c.is.type);
            if (!roomForModel(model) || !askFor(model))
                return;
            copyStep(key, kModelLoaded, {i(model)}, [key, model, type](Copy &c2, const script::Result &r) {
                if (r.cond == 1 && carOf(c2.car))
                    copyStep(key, kCreateCharInCar, {i(c2.car), i(type), i(model), Arg::out()}, [model](Copy &c3, const script::Result &r2) {
                        c3.ped = r2.out[0].asInt(), c3.wheel = static_cast<uint16_t>(model);
                        otherLook(c3, c3.ped, model); // [sa fork]
                        doneWith(model);
                    });
            });
        }
        // its owner sits in it: the car that player is shown in is this one
        bool drivenByOwner(uint32_t key, Copy &c, const Around &at)
        {
            PlayerState s;
            const size_t k = 2 * (key >> 16) + 1;
            const uint32_t theirs = c.is.flags & CrowdOne::Car && k < at.ghostCount ? carOf(at.ghosts[k]) : 0;
            if (!theirs || sa_guest::rd16(theirs + a::kEntModelIndex) != c.is.model || !c.way.sample(at.now, s))
                return false;
            float pos[3];
            entityPosition(theirs, pos);
            return metresApart(pos, s.pos) < 2.0f; // two cars never stand that close
        }
        // [sa fork] shot at the wheel here: its owner's game decides, as for the car. Dead in this game but not in that one after a while: a new one
        void watchDriver(uint32_t key, Copy &c, uint32_t who, double now, std::vector<ModEvent> &out)
        {
            constexpr float kFull = 100.0f;
            const float health = std::fmax(0.0f, rdf(who + n::kPedHealth));
            if (c.drivers > 0 && health < c.drivers - 0.5f)
                c.owedDriver += health > 0.0f ? c.drivers - health : static_cast<float>(kCarGone);
            c.drivers = 0;
            if (c.owedDriver >= 1.0f && now >= c.nextDriver)
            {
                c.nextDriver = now + 200.0;
                ModEvent e;
                e.to = static_cast<uint8_t>(key >> 16), e.id = kEventHurt, e.count = 3, e.whole = 7;
                e.value[0] = key & 0xFFFFu, e.value[1] = static_cast<uint32_t>(std::fmin(static_cast<float>(kCarGone), c.owedDriver)), e.value[2] = 1;
                out.push_back(e);
                c.owedDriver = 0;
            }
            if (!(health > 0.0f))
            {
                if (!c.driverDead)
                    c.driverDead = now;
                else if (c.is.driver && now - c.driverDead > 3000.0 && tryRun(kDeleteChar, {i(c.ped)}))
                    c.ped = 0, c.driverDead = 0;
                return;
            }
            c.driverDead = 0;
            if (c.is.flags & CrowdOne::DriverDead)
                return protect(who, false), killPerson(c.ped);
            if (!c.is.driver || (c.wheel && c.wheel != c.is.driver)) // it got out over there: it walks about as a copy of its own. [sa fork] Or somebody else took the wheel
            {
                if (tryRun(kDeleteChar, {i(c.ped)}))
                    c.ped = 0;
                return;
            }
            const auto heard = g_ridersHeard.find(key);
            protect(who, heard != g_ridersHeard.end() && heard->second.driverSafe && now - heard->second.at < 3 * kRidersAgainMs);
            wrf(who + n::kPedHealth, kFull), c.drivers = kFull;
        }
        // [sa fork] the others in the car: as the driver, one at a time and only while there is room for people
        void seatRiders(uint32_t key, Copy &c, uint32_t car, double now, std::vector<ModEvent> &out)
        {
            const auto heard = g_ridersHeard.find(key);
            const uint32_t seats = std::min(kRiderSeats, static_cast<uint32_t>(sa_guest::rd8(car + n::kVehMaxPassengers)));
            for (uint32_t s = 0; s < kRiderSeats; ++s)
            {
                const RiderIs want = heard != g_ridersHeard.end() && s < seats && now - heard->second.at < 3 * kRidersAgainMs ? heard->second.is[s] : RiderIs{};
                const uint32_t in = s < seats ? rd32(car + n::kVehDriver + 4 * (s + 1)) : 0, who = pedOf(c.rider[s]);
                auto &r = c.riders[s];
                if (who)
                {
                    const float health = std::fmax(0.0f, rdf(who + n::kPedHealth));
                    if (r.written > 0 && health < r.written - 0.5f)
                        r.owed += health > 0.0f ? r.written - health : static_cast<float>(kCarGone);
                    r.written = 0;
                    if (r.owed >= 1.0f && now >= r.next)
                    {
                        r.next = now + 200.0;
                        ModEvent e;
                        e.to = static_cast<uint8_t>(key >> 16), e.id = kEventHurt, e.count = 3, e.whole = 7;
                        e.value[0] = key & 0xFFFFu, e.value[1] = static_cast<uint32_t>(std::fmin(static_cast<float>(kCarGone), r.owed)), e.value[2] = 2 + s;
                        out.push_back(e);
                        r.owed = 0;
                    }
                    const bool other = want.model != r.model || in != who || (special(r.model) && !coopstory::specialReady(r.model));
                    if (!(health > 0.0f))
                    {
                        if (!r.dead)
                            r.dead = now;
                        else if (now - r.dead > 3000.0 && !want.dead && want.model && tryRun(kDeleteChar, {i(c.rider[s])})) // alive in its own game
                            c.rider[s] = 0;
                    }
                    else if (other)
                    {
                        if (tryRun(kDeleteChar, {i(c.rider[s])}))
                            c.rider[s] = 0;
                    }
                    else if (r.dead = 0; want.dead)
                        protect(who, false), killPerson(c.rider[s]);
                    else
                        protect(who, want.safe), wrf(who + n::kPedHealth, 100.0f), r.written = 100.0f;
                    continue;
                }
                c.rider[s] = 0;
                if (!want.model || want.dead || in || c.busy || now < c.nextTry || g_making >= kMakingMost || g_roomPeople <= kRidersLeaveFree || !showable(want.model, static_cast<uint8_t>(key >> 16)))
                    continue;
                c.nextTry = now + 100.0;
                if (!roomForModel(want.model) || !askFor(want.model))
                    continue;
                --g_roomPeople;
                copyStep(key, kModelLoaded, {i(want.model)}, [key, s, want](Copy &c2, const script::Result &r2) {
                    const uint32_t at = r2.cond == 1 ? carOf(c2.car) : 0;
                    if (at && !rd32(at + n::kVehDriver + 4 * (s + 1)))
                        copyStep(key, kCreatePassenger, {i(c2.car), i(c2.plain ? kPedTypeCivilian : typeFor(want.type)), i(want.model), i(static_cast<int32_t>(s)), Arg::out()}, [s, want](Copy &c3, const script::Result &r3) {
                            c3.rider[s] = r3.out[0].asInt();
                            c3.riders[s] = {want.model};
                            otherLook(c3, c3.rider[s], want.model); // [sa fork]
                            doneWith(want.model);
                        });
                });
            }
        }
        // [sa fork] the weapon in its hand, the arms up, the shots seen and heard: all for the looks (sa_net_shots.h)
        void armCopy(uint32_t key, Copy &c, const PlayerState &s, float heading, const Around &at)
        {
            const int model = trainer::modelOfWeapon(c.is.weapon); // 0: fist, and the few that are not held
            const uint8_t want = model ? c.is.weapon : 0;
            const uint8_t fired = c.counted ? (c.is.shots - c.shots) & 15 : 0;
            c.shots = c.is.shots, c.counted = true;
            if (want != c.weapon)
            {
                if (at.now < c.nextArm)
                    return;
                c.nextArm = at.now + 300.0;
                if (!want)
                    return c.weapon = 0, run(kSetWeapon, {i(c.ped), i(0)});
                if (askForModel(model))
                    copyStep(key, kModelLoaded, {i(model)}, [want, model](Copy &c2, const script::Result &r) {
                        if (r.cond != 1 || !pedOf(c2.ped))
                            return;
                        c2.weapon = want;
                        run(kGiveWeapon, {i(c2.ped), i(want), i(30000)}), run(kSetWeapon, {i(c2.ped), i(want)});
                        modelUsed(model);
                    });
                return;
            }
            if (!shots::isGun(c.weapon) || !(c.is.target || fired))
            {
                if (c.aims)
                    c.aims = false, c.gait = {}, run(kClearTasks, {i(c.ped)});
                return;
            }
            const int whom = c.is.target - 1;
            const float *to = whom == at.own ? at.me.pos : whom >= 0 && whom < sa_net::kMaxPlayers && at.seen[whom] ? at.others[whom].pos : nullptr;
            const float point[3] = {to ? to[0] : s.pos[0] - std::sin(heading) * 20.0f, to ? to[1] : s.pos[1] + std::cos(heading) * 20.0f, (to ? to[2] : s.pos[2]) + 0.3f};
            if (at.now >= c.aimAgain || !c.aims)
            {
                c.aims = true, c.aimAgain = at.now + 1000.0;
                run(kAimAt, {i(c.ped), f(point[0]), f(point[1]), f(point[2]), i(1500)});
                c.gait.now = -1, c.gait.until = at.now + 1200.0;
            }
            if (fired)
                shots::fireCopy(c.ped, {c.weapon, {point[0], point[1], point[2]}}, false);
        }
        // [sa fork] who shoots out of a car: the same task and the same picture of a shot as for another player who leans out (shootGhost in sa_net.cpp)
        void leanCopies(uint32_t key, Copy &c, uint32_t car, const Around &at)
        {
            const uint8_t fired = c.counted ? (c.is.shots - c.shots) & 3 : 0;
            c.shots = c.is.shots, c.counted = true;
            if (!c.is.shooters && !c.leans)
                return;
            const auto heard = g_ridersHeard.find(key);
            const int whom = c.is.target - 1;
            const float *to = whom == at.own ? at.me.pos : whom >= 0 && whom < sa_net::kMaxPlayers && at.seen[whom] ? at.others[whom].pos : nullptr;
            float point[3], ahead[3];
            entityPosition(car, point), readVec(rd32(car + n::kEntMatrix) + 0x10u, ahead);
            for (int k = 0; k < 3; ++k)
                point[k] = to ? to[k] + (k == 2 ? 0.3f : 0.0f) : point[k] + ahead[k] * 20.0f;
            std::vector<std::pair<int32_t, uint8_t>> ready; // who has its gun in the hand, and which
            for (uint32_t s = 0; s < 4; ++s)
            {
                const int32_t who = s ? c.rider[s - 1] : c.ped;
                const uint32_t ped = pedOf(who);
                const uint8_t bit = static_cast<uint8_t>(1u << s);
                if (!ped || !(rdf(ped + n::kPedHealth) > 0.0f) || vehicleOf(ped) != car)
                {
                    c.leans &= static_cast<uint8_t>(~bit);
                    continue;
                }
                if (!(c.is.shooters & bit))
                {
                    if (c.leans & bit && tryRun(kClearTasks, {i(who)}))
                        c.leans &= static_cast<uint8_t>(~bit);
                    continue;
                }
                const uint8_t said = heard == g_ridersHeard.end() ? uint8_t{0} : s ? heard->second.is[s - 1].gun : heard->second.driverGun;
                const uint8_t gun = said >= shots::kFirstGun && said <= shots::kLastGun ? said : static_cast<uint8_t>(shots::kFirstGun);
                if (gunOf(ped) != gun)
                {
                    if (const int model = trainer::modelOfWeapon(gun); !c.busy && at.now >= c.nextArm && model && askForModel(model))
                        c.nextArm = at.now + 300.0, copyStep(key, kModelLoaded, {i(model)}, [who, gun, model](Copy &, const script::Result &r) {
                            if (r.cond != 1 || !pedOf(who))
                                return;
                            run(kGiveWeapon, {i(who), i(gun), i(30000)}), run(kSetWeapon, {i(who), i(gun)});
                            modelUsed(model);
                        });
                    continue;
                }
                ready.emplace_back(who, gun);
                if (const uint32_t task = taskOf(ped, a::kDriveByVtbl)) // it aims, and shoots when the real one did
                    writeVec(task + n::kDriveByPoint, point), sa_guest::wr16(task + n::kDriveByPause, 400), sa_guest::wr8(task + n::kDriveByBurst, 0);
                else if (at.now >= c.nextLean)
                {
                    c.nextLean = at.now + 300.0, c.leans |= bit;
                    run(kDriveBy, {i(who), i(-1), i(-1), f(point[0]), f(point[1]), f(point[2]), f(300.0f), i(8), i(s & 1), i(100)});
                }
            }
            for (uint8_t k = 0; k < fired && !ready.empty(); ++k)
            {
                const auto &[who, gun] = ready[(c.is.shots + k) % ready.size()];
                shots::fireCopy(who, {gun, {point[0], point[1], point[2]}}, true);
            }
        }
        // [sa fork] the flames alone, as on a player's ghost (sa_net.cpp burnGhost). Set alight here it has the game's own
        void burnCopy(uint32_t key, Copy &c, uint32_t ped, double now)
        {
            const bool burns = c.is.acts & CrowdOne::Burning && !rd32(ped + a::byfile::cleoext::kPedFire);
            if (burns == c.burns || c.busy || now < c.burnAgain)
                return;
            c.burnAgain = now + 300.0;
            if (!burns)
                return void(douse(c));
            copyStep(key, kFxOnChar, {Arg::text("fire"), i(c.ped), f(0.0f), f(0.0f), f(0.1f), i(1), Arg::out()}, [](Copy &c2, const script::Result &r) {
                c2.flames = r.out[0].asInt();
                run(kPlayFx, {i(c2.flames)});
            });
            c.burns = c.busy; // else it was not asked for
        }
        // [sa fork] thrown off its feet in its own game: down, and up again when it gets up there (layDown in sa_net.cpp). True: it lies
        bool lieCopy(Copy &c, uint32_t ped, double now)
        {
            const bool lies = c.is.acts & CrowdOne::Down, falls = offFeet(ped); // falls: this game threw it over as well
            const auto play = [&c](const char *name, bool stay) {
                run(kPlayAnim, {i(c.ped), Arg::text(name), Arg::text("PED"), f(8.0f), i(0), i(0), i(0), i(stay), i(-1)});
            };
            if (const int told = c.is.swings != c.swings ? flinch::whichOf(c.is.combo, c.is.move) : -1; told >= 0 && flinch::ofLying(told)) // hit on the ground
            {
                c.swings = c.is.swings;
                if (c.lying.told(told, c.ped, lies && c.lies && !falls, now))
                    c.layAgain = now + 250.0;
            }
            if (lies != c.lies)
            {
                c.lies = lies, c.aims = false;
                c.gait.now = -1, c.gait.until = now + 1100.0; // whatever comes after it is a new task
                c.layAgain = now + 250.0;
                if (!falls)
                    lies ? c.lying.begins(c.ped, now) : play(c.lying.getsUp(), false);
            }
            if (!c.lies)
                return false;
            sa_guest::wr32(ped + n::kPedFlags, (rd32(ped + n::kPedFlags) | n::kPedOnGround) & ~0x600u);
            if (now >= c.layAgain && !falls && !taskOf(ped, a::kNamedAnimVtbl))
                c.layAgain = now + 250.0, play("KO_skid_front", true);
            return true;
        }
        // [sa fork] ducks behind something or in fear. True: it cowers, nothing else moves it
        bool duckCopy(Copy &c, uint32_t ped, double now)
        {
            const bool low = c.is.acts & CrowdOne::Crouched, cowers = c.is.acts & CrowdOne::Cowers && std::hypot(c.is.vel[0], c.is.vel[1]) < kWalksFrom;
            if (low != c.crouched && tryRun(kCrouch, {i(c.ped), i(low)}))
                c.crouched = low;
            if (cowers != c.cowers)
                c.cowers = cowers, c.cowerAgain = 0, c.gait.now = -1, c.gait.until = 0; // the next step or stand ends it
            if (cowers && now >= c.cowerAgain && !flinch::runs(ped, flinch::kCower))
                c.cowerAgain = now + 400.0, run(kPlayAnim, {i(c.ped), Arg::text("DUCK_cower"), Arg::text("PED"), f(8.0f), i(1), i(0), i(0), i(0), i(-1)});
            return cowers;
        }
        // [sa fork] a blow, for the looks: what it costs is worked out over there (sa_net_harm.h)
        void swingCopy(Copy &c, double now)
        {
            if (const int k = c.is.swings != c.swings ? flinch::whichOf(c.is.combo, c.is.move) : -1; k >= 0)
            {
                c.swings = c.is.swings;
                if (flinch::play(k, c.ped, c.aims || c.gait.now > 0))
                    c.gait.now = -1, c.gait.until = now + 500.0;
            }
            if (c.is.swings != c.swings)
                c.swings = c.is.swings, c.hit = {swing::moveOf(c.is.combo, c.is.move), now};
            if (const char *moves = swing::blockFor(c.is.weapon)) // before the first blow
                swing::ready(moves, now);
            const swing::Move m = c.aims ? swing::Move{} : swing::take(c.hit, now);
            if (!m.name)
                return;
            run(kPlayAnim, {i(c.ped), Arg::text(m.name), Arg::text(m.block), f(8.0f), i(0), i(0), i(0), i(0), i(-1)});
            c.gait.now = -1, c.gait.until = now + 700.0;
        }
        // [sa fork] Another player's picture pulls somebody out of the copy of a car: they come out by the same door. Their own game tells only that
        // the seat is empty, and later of somebody on foot: they were gone at once, and stood in the street a moment later.
        void pullOut(const Around &at)
        {
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            {
                Pulls &u = g_pulls[p];
                const acts::Heard &h = acts::g_heard[p];
                if (p == at.own || !at.seen[p])
                {
                    u = {};
                    continue;
                }
                if (std::exchange(u.known, true) ? u.count != h.is.count : false)
                    u.act = h.is.is, u.until = at.now - h.at < 1000.0 ? at.now + 500.0 : 0.0;
                u.count = h.is.count;
                bool right = false;
                const uint8_t does = at.now < u.until ? sa_net::acts::pulledBy(u.act, right) : uint8_t{0};
                const uint32_t who = does && 2 * static_cast<size_t>(p) < at.ghostCount ? pedOf(at.ghosts[2 * p]) : 0;
                if (!who || vehicleOf(who))
                    continue;
                float stands[3], near = 5.0f;
                entityPosition(who, stands);
                Copy *from = nullptr;
                for (auto &[key, c] : g_copies)
                    if (const uint32_t car = c.is.flags & CrowdOne::Car && !c.busy && !c.dead ? carOf(c.car) : 0)
                    {
                        float pos[3];
                        entityPosition(car, pos);
                        if (const float d = metresApart(pos, stands); d < near)
                            near = d, from = &c;
                    }
                if (!from)
                    continue;
                const uint32_t car = carOf(from->car);
                int32_t &seat = right && pedOf(from->rider[0]) ? from->rider[0] : from->ped; // a bike has no doors
                const uint32_t out = pedOf(seat);
                if (!out || vehicleOf(out) != car || !(rdf(out + n::kPedHealth) > 0.0f))
                    continue;
                if (!tryRun(kWarpOut, {i(seat), f(stands[0]), f(stands[1]), f(stands[2])}))
                    continue; // the command list is full
                run(kCharCollision, {i(seat), i(0)}); // it stands in the one who pulls
                Pulled w;
                w.from = p, w.model = sa_guest::rd16(out + a::kEntModelIndex), w.since = at.now;
                std::copy(stands, stands + 3, w.at), w.heading = facingOf(car);
                w.does.is = {does, 1}, w.does.at = at.now, w.does.known = true;
                g_pulled[seat] = w;
                takeLog("pulled out", 0, seat, p);
                seat = 0, from->emptyUntil = at.now + 3000.0, u.until = 0;
            }
        }
        void showPulled(double now)
        {
            for (auto it = g_pulled.begin(); it != g_pulled.end();)
            {
                Pulled &w = it->second;
                const int32_t ped = it->first;
                const uint32_t who = pedOf(ped);
                if (!who || ((now - w.since > kPulledMs || now < w.since) && tryRun(kDeleteChar, {i(ped)})))
                {
                    it = g_pulled.erase(it);
                    continue;
                }
                ++it;
                if (vehicleOf(who)) // the command that takes them out is on its way
                    continue;
                const float still[3] = {};
                turnPerson(who, w.heading), placeEntity(who, w.at, still);
                acts::show(w.shown, w.does, ped, now, [ped, world = g_world]() -> acts::Shown * {
                    const auto p = world == g_world ? g_pulled.find(ped) : g_pulled.end();
                    return p == g_pulled.end() ? nullptr : &p->second.shown;
                });
            }
        }
        // their own game tells of them on foot now
        bool takePulled(uint32_t key, Copy &c, const PlayerState &s, double now)
        {
            for (auto it = g_pulled.begin(); it != g_pulled.end(); ++it)
                if (Pulled &w = it->second; w.from == static_cast<int>(key >> 16) && w.model == c.is.model && metresApart(w.at, s.pos) < 6.0f && pedOf(it->first) && !vehicleOf(pedOf(it->first)))
                {
                    c.ped = it->first, c.made = true, c.written = 0, c.crouched = c.cowers = false;
                    c.weapon = 0, c.aims = c.counted = false, c.swings = c.is.swings;
                    c.gait = {}, c.gait.now = -1, c.gait.until = std::max(now, w.since + 1200.0); // the last of it plays on
                    run(kCharCollision, {i(c.ped), i(1)});
                    takeLog("on foot", key, c.ped);
                    g_pulled.erase(it);
                    return true;
                }
            return false;
        }
        void showCopy(uint32_t key, Copy &c, const Around &at, std::vector<ModEvent> &out)
        {
            PlayerState s;
            if (c.busy || !c.way.sample(at.now, s))
                return;
            const bool isCar = c.is.flags & CrowdOne::Car, dead = c.is.flags & CrowdOne::Dead;
            const bool near = metresApart(s.pos, at.me.pos) < kShowWithin;
            const uint32_t entity = isCar ? carOf(c.car) : pedOf(c.ped);
            c.buried = !isCar && dead && (c.buried || (c.made && c.dead && !entity)); // [sa fork]
            if (c.made && (!near || !entity) && !takeOut(c))
                return;
            if (!c.made)
            {
                c.dead = false;
                if (Behind &b = g_behind[(key >> 16) % sa_net::kMaxPlayers]; isCar && !dead && (!c.is.driver || b.empty) && b.car)
                    if (const uint32_t car = carOf(b.car); car && sa_guest::rd16(car + a::kEntModelIndex) == c.is.model)
                    {
                        float pos[3];
                        entityPosition(car, pos);
                        if (metresApart(pos, s.pos) < 8.0f)
                        {
                            c.car = b.car, c.made = true, c.written = 0, c.locked = false, c.wreck = false;
                            b = {};
                            return;
                        }
                    }
                if (!isCar && !dead && takePulled(key, c, s, at.now)) // [sa fork]
                    return;
                if (near && metresApart(s.pos, at.me.pos) < reachFor(c.is) && !(isCar && comesByHand(key, c)))
                    makeCopy(key, c, s, at.now);
                return;
            }
            const uint32_t healthAt = entity + (isCar ? n::kVehHealth : n::kPedHealth);
            const float health = rdf(healthAt);
            if (c.written > 0 && !c.dead && health < c.written - 0.5f) // hurt here: the owner decides what comes of it
                c.owed += isCar && !(health > 0.0f) ? static_cast<float>(kCarGone) : c.written - std::fmax(0.0f, health); // blown up here at once
            if (c.written > 0 && !c.dead && !isCar && health < c.written - 0.5f) // [sa fork] an event waits up to 200 ms, its owner tells every 66
                c.unsaid.hurt(c.written - std::fmax(0.0f, health), at.now, at.answerMs[(key >> 16) % sa_net::kMaxPlayers] + 700.0);
            if (c.owed >= 1.0f && at.now >= c.nextHurt)
            {
                c.nextHurt = at.now + 200.0;
                ModEvent e;
                e.to = static_cast<uint8_t>(key >> 16), e.id = kEventHurt, e.count = 2, e.whole = 3;
                e.value[0] = key & 0xFFFFu, e.value[1] = static_cast<uint32_t>(std::fmin(static_cast<float>(kCarGone), c.owed));
                out.push_back(e);
                c.owed = 0;
            }
            if (dead || (!isCar && !(health > 0.0f)))
            {
                if (c.flames || c.burns)
                    douse(c);
                if (!c.dead)
                {
                    if (isCar && c.wreck) // one car a frame: a moment of its own for each explosion that is left out
                    {
                        if (at.now < g_nextWreck)
                            return placeCar(entity, s.pos, s.vel, s.quat);
                        g_nextWreck = at.now + 300.0;
                        placeCar(entity, s.pos, s.vel, s.quat), boom::silent(entity);
                    }
                    c.dead = true, c.deadAt = at.now;
                    if (isCar)
                    {
                        if ((sa_guest::rd8(entity + n::kEntType) & n::kEntStateMask) != n::kEntWrecked) // [sa fork] it may have burnt out here a moment earlier: not a second time
                            run(kExplodeCar, {i(c.car)});
                    }
                    else if (health > 0.0f)
                        protect(entity, false), killPerson(c.ped);
                }
                else if (!dead && at.now - c.deadAt > 3000.0)
                    takeOut(c); // its owner says it lives
                return;         // the game's own fall
            }
            c.written = isCar ? wheels::healthFor(entity, c.is.health) : std::fmax(1.0f, c.unsaid.left(c.is.health, at.now));
            wrf(healthAt, c.written);
            touch::Push push;
            bool told = false;
            const uint8_t owner = static_cast<uint8_t>(key >> 16);
            const bool loose = touch::guide(c.soft, entity, s, at.now, at.answerMs[owner] + c.way.delay() + kTellEveryMs + 50.0, !isCar, push, told);
            if (told && isCar)
                out.push_back(touch::message(owner, key & 0xFFFFu, push));
            if (isCar)
            {
                if (!loose)
                    placeCar(entity, s.pos, s.vel, s.quat), touch::wasPlaced(c.soft, entity);
                if (c.is.driver)
                    wheels::show(entity, c.is.flags & CrowdOne::Left ? kTurns : c.is.flags & CrowdOne::Right ? -kTurns : 0.0f, c.is.flags & CrowdOne::Braking);
                if (const bool lock = shut(c.is); lock != c.locked && tryRun(kLockDoors, {i(c.car), i(lock ? 2 : 1)}))
                    c.locked = lock;
                if (c.locked == ((sa_guest::rd8(entity + kVehConsidered) & kConsidered) != 0)) // a bike has no doors to lock: "enter" does not see it
                    sa_guest::wr8(entity + kVehConsidered, static_cast<uint8_t>(sa_guest::rd8(entity + kVehConsidered) ^ kConsidered));
                if (const bool siren = c.is.flags & CrowdOne::Siren; siren != sirenOn(entity) && at.now >= c.nextSiren)
                    c.nextSiren = at.now + 1000.0, run(kSiren, {i(c.car), i(siren)});
                if (!c.is.driver || at.now > c.emptyUntil || at.now + 3000.0 < c.emptyUntil)
                    c.emptyUntil = 0;
                if (c.emptyUntil) // [sa fork]
                    return;
                if (!c.is.driver || pedOf(c.ped))
                    seatRiders(key, c, entity, at.now, out);
                if (!c.busy)
                    leanCopies(key, c, entity, at); // [sa fork]
                if (c.busy)
                    return;
                if (const uint32_t who = pedOf(c.ped))
                    return watchDriver(key, c, who, at.now, out);
                c.drivers = c.owedDriver = 0, c.driverDead = 0;
                return seatDriver(key, c, at.now);
            }
            protect(entity, c.is.flags & CrowdOne::Mission); // [sa fork]
            burnCopy(key, c, entity, at.now);
            if (loose || g_held.count(key)) // [sa fork] held: a co-op mod has it fight here (its health still goes both ways)
                return;
            calm::free(c.ped, entity, c.lies || offFeet(entity), at.now);
            const float heading = 2.0f * std::atan2(s.quat[2], s.quat[3]);
            turnPerson(entity, sa_net::Interpolator::wrapAngle(heading));
            placeEntity(entity, s.pos, s.vel), touch::wasPlaced(c.soft, entity);
            if (c.busy || lieCopy(c, entity, at.now) || duckCopy(c, entity, at.now)) // [sa fork]
                return;
            swingCopy(c, at.now);
            if (c.gait.now >= 0 || at.now >= c.gait.until)
                c.gait.fit(c.ped, s.pos, s.vel, at.now);
            armCopy(key, c, s, heading, at);
        }

        // [sa fork] As below, and the other player already sits in theirs: this game's own of the same parking place stood there on, for anybody to get
        // into. Also while this player is on the way to its door: they lose it to the other one.
        void clearDriven(const Around &at)
        {
            constexpr float kInside = 1.2f;
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            {
                const size_t k = 2 * static_cast<size_t>(p) + 1;
                const uint32_t theirs = p != at.own && at.seen[p] && !(at.others[p].flags & PlayerState::Through) && k < at.ghostCount ? carOf(at.ghosts[k]) : 0;
                if (!theirs)
                    continue;
                float pos[3];
                entityPosition(theirs, pos);
                const uint32_t me = rd32(a::kPlayersPed);
                eachOf(a::kVehPoolPtr, a::kVehPoolStride, [&](uint32_t car, int32_t h) {
                    if (car == theirs || g_foreignCars.count(h) || sa_guest::rd8(car + a::kVehMadeBy) != kMadeByParking || garage::keeps(car) || std::find(g_drove.begin(), g_drove.end(), h) != g_drove.end() || shownCar(car) != static_cast<int>(sa_guest::rd16(theirs + a::kEntModelIndex)))
                        return;
                    float at_[3];
                    entityPosition(car, at_);
                    if (metresApart(pos, at_) >= kInside)
                        return;
                    for (uint32_t s = 0; s < 9; ++s)
                        if (rd32(car + n::kVehDriver + 4 * s))
                            return;
                    if (const uint32_t task = taskOf(me, n::kEnterAsDriverVtbl); task && rd32(task + n::kEnterVehicle) == car)
                        run(kClearTasks, {i(scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, me))}), g_lostTo = p;
                    if (tryRun(kDeleteCar, {i(h)}))
                        takeLog("a double of a driven car", 0, h, p), g_foreignCars.insert(h);
                });
            }
        }

        // Two players come near each other: the same parking places are full in both games. The one who follows clears their own car away where a copy
        // of the leader's stands: empty, that no player has driven. [sa fork] Only one that a parking place made, and only the same model: what else
        // stands there may be a player's own, out of a garage, and would be gone for good.
        void clearDoubles(const Around &at)
        {
            constexpr float kSamePlace = 2.5f, kInEachOther = 1.8f; // another model: only when they stand in each other
            static double next = 0;
            if (at.now < next && next < at.now + 1000.0)
                return;
            next = at.now + 300.0;
            clearDriven(at);
            if (makesOwn() || g_copies.empty())
                return;
            const int leader = g_with[at.own];
            const uint32_t mine = vehicleOf(rd32(a::kPlayersPed));
            eachOf(a::kVehPoolPtr, a::kVehPoolStride, [&](uint32_t car, int32_t h) {
                if (car == mine || g_foreignCars.count(h) || (g_reachFor == h && at.now < g_reachUntil) || std::find(g_drove.begin(), g_drove.end(), h) != g_drove.end())
                    return;
                if (const uint8_t by = sa_guest::rd8(car + a::kVehMadeBy); by != kMadeByParking || garage::keeps(car) || std::any_of(g_adopted.begin(), g_adopted.end(), [h](const Adopted &w) { return w.car == h; }))
                    return;
                for (uint32_t s = 0; s < 9; ++s)
                    if (rd32(car + n::kVehDriver + 4 * s))
                        return;
                float pos[3];
                entityPosition(car, pos);
                const int model = shownCar(car);
                for (const auto &[key, c] : g_copies)
                    if (static_cast<int>(key >> 16) == leader && c.is.flags & CrowdOne::Car && !c.is.driver && !(c.is.flags & CrowdOne::Dead) && metresApart(pos, c.is.pos) < (c.is.model == model ? kSamePlace : kInEachOther))
                        return void(tryRun(kDeleteCar, {i(h)}));
            });
        }

        // [sa fork] the copy is this game's from now on; its owner hears so and may say no (giveUp)
        void takeCopy(std::unordered_map<uint32_t, Copy>::iterator it, double now)
        {
            const uint32_t key = it->first;
            const Copy &c = it->second;
            g_foreignPeds.erase(c.ped), g_foreignCars.erase(c.car);
            for (const int32_t r : c.rider)
                g_foreignPeds.erase(r);
            g_adopted.push_back({c.ped, c.car, now + 15000.0, c.rider});
            g_took[key] = {c.ped, c.car, now + kGiveUpMs, c.rider};
            takeLog("taken here", key, c.car);
            g_reachFor = c.car, g_reachUntil = now + kReachMs; // told of as this game's own from now on: nobody else gets it while this player climbs in
            g_copies.erase(it);
            sayTaken(key, now);
        }
        // "Enter a car" next to a copy: it is this game's from now on, so the game's own way into it - and the driver's out of it - works
        void takeOver(const Around &at)
        {
            const uint32_t me = rd32(a::kPlayersPed);
            if (!at.enterPressed || rd32(me + n::kPedFlags) & n::kPedInVehicle)
                return;
            auto best = g_copies.end();
            float near = 7.0f;
            for (auto it = g_copies.begin(); it != g_copies.end(); ++it)
                if (const uint32_t car = it->second.busy || it->second.dead || shut(it->second.is) ? 0 : carOf(it->second.car))
                {
                    float pos[3];
                    entityPosition(car, pos);
                    if (const float d = metresApart(pos, at.me.pos); d < near)
                        near = d, best = it;
                }
            if (best == g_copies.end())
                return;
            takeCopy(best, at.now);
        }
        // [sa fork] The button only tells that this player wants a car, and the game picks which one, within ten metres and not always the nearest. The
        // one it really goes to, or sits in at the wheel, is what counts: another game's becomes this game's own, and nobody else gets this
        // game's own while its player is on the way, however long that takes.
        void holdEntered(const Around &at)
        {
            const uint32_t me = rd32(a::kPlayersPed), in = vehicleOf(me), task = in ? 0 : taskOf(me, n::kEnterAsDriverVtbl);
            const uint32_t to = in ? (rd32(in + n::kVehDriver) == me ? in : 0) : task ? rd32(task + n::kEnterVehicle) : 0;
            const int32_t h = to ? scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, to) : 0;
            if (!h)
                return;
            if (!g_foreignCars.count(h))
            {
                if (!in)
                    g_reachUntil = g_reachFor == h ? std::max(g_reachUntil, at.now + 500.0) : at.now + 500.0, g_reachFor = h;
                return;
            }
            for (auto it = g_copies.begin(); it != g_copies.end(); ++it)
                if (const Copy &c = it->second; c.car == h)
                    return c.busy || c.dead || shut(c.is) ? void() : takeCopy(it, at.now);
        }
        // [sa fork] Whom this player has pulled out of a car. The game now and then lets them come back and pull the player out in turn: with a friend who
        // is getting into the same car, one of the two then stood outside. With a friend near they run away instead. Not the police, the gangs or
        // anybody during this player's own mission.
        struct Robbed
        {
            int32_t ped = 0, car = 0;
            double until = 0, outAt = 0;
            bool sent = false;
        };
        std::vector<Robbed> g_robbed;
        void sendRobbedOff(const Around &at)
        {
            constexpr double kComesBack = 15000.0, kStandsUp = 1500.0;
            const uint32_t me = rd32(a::kPlayersPed), in = vehicleOf(me), task = in ? 0 : taskOf(me, n::kEnterAsDriverVtbl), to = task ? rd32(task + n::kEnterVehicle) : 0;
            const uint32_t driver = to ? rd32(to + n::kVehDriver) : 0;
            if (const int32_t h = sa_guest::inRam(driver, n::kPedPoolStride) && driver != me ? scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, driver) : 0; h && !g_foreignPeds.count(h) && !onJob())
                if (const uint32_t type = rd32(driver + n::kPedType); (type < 6 || type > 16) && std::any_of(g_friends.begin(), g_friends.end(), [&](const auto &f) { return metresApart(f.data(), at.me.pos) < 40.0f; }))
                {
                    const int32_t car = scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, to);
                    const auto known = std::find_if(g_robbed.begin(), g_robbed.end(), [h](const Robbed &r) { return r.ped == h; });
                    if (known == g_robbed.end())
                        g_robbed.push_back({h, car, at.now + kComesBack});
                    else if (!known->outAt)
                        known->car = car, known->until = at.now + kComesBack;
                }
            std::erase_if(g_robbed, [&](Robbed &r) {
                const uint32_t who = pedOf(r.ped), car = who ? vehicleOf(who) : 0;
                if (!who || !(rdf(who + n::kPedHealth) > 0.0f) || at.now > r.until || r.until - at.now > kComesBack + 1000.0 || onJob())
                    return true;
                if (car)
                    return car != carOf(r.car); // still at the wheel: the player may have thought better of it
                if (!r.outAt)
                    r.outAt = at.now;
                calm::g_people.insert(who); // nothing else crosses its mind (sa_net_calm.h)
                float pos[3];
                entityPosition(who, pos);
                if (!r.sent && at.now - r.outAt > kStandsUp && !offFeet(who) && tryRun(kClearTasks, {i(r.ped)}))
                    r.sent = true, takeLog("runs from the car", 0, r.ped), run(kFleePoint, {i(r.ped), f(at.me.pos[0]), f(at.me.pos[1]), f(at.me.pos[2]), f(60.0f), i(15000)});
                return false;
            });
        }
        // [sa fork] into this player's group; `then` (may be null) hears whether they are in it
        void joinGroup(int32_t ped, std::function<void(bool)> then)
        {
            constexpr uint16_t kPlayerGroup = 0x07AF, kJoinGroup = 0x0631; // GET_PLAYER_GROUP, SET_GROUP_MEMBER
            const uint32_t world = g_world;
            script::call(kPlayerGroup, {i(0), Arg::out()}, [ped, world, then](const script::Result &r) {
                if (world != g_world || !r.ok || !pedOf(ped))
                    return;
                run(kJoinGroup, {i(r.out[0].asInt()), i(ped)});
                if (then)
                    askRecruit(ped, then);
            });
        }
        // [sa fork] The copy of a person walks with this player from now on: it is this game's, its owner hears so and may say no (giveUp)
        void takePerson(std::unordered_map<uint32_t, Copy>::iterator it, double now, std::function<void(bool)> then = nullptr)
        {
            const uint32_t key = it->first;
            const int32_t ped = it->second.ped;
            douse(it->second);
            // one a script made does not follow, and leaves the group when the script is done with it: first that, then back in
            run(kClearTasks, {i(ped)}), run(kPedDone, {i(ped)});
            joinGroup(ped, std::move(then));
            g_foreignPeds.erase(ped);
            g_took[key] = {ped, 0, now + kGiveUpMs};
            g_copies.erase(it);
            sayTaken(key, now);
        }
        // [sa fork] A copy this player recruits (aims at it and says so) walks with them from then on: it is this game's, as a car that is taken
        void takeRecruit(const Around &at)
        {
            constexpr uint32_t kPedAimsAt = 0x75Cu; // CPed: whom the lock-on points at
            static uint32_t aimed = 0, recruited = 0;
            static double until = 0, next = 0;
            if (const uint32_t whom = rd32(rd32(a::kPlayersPed) + kPedAimsAt))
                for (const auto &[key, c] : g_copies)
                    if (const uint32_t type = pedOf(c.ped) == whom && !(c.is.flags & (CrowdOne::Car | CrowdOne::Dead | CrowdOne::Mission | CrowdOne::OfScript)) ? rd32(whom + n::kPedType) : 0; type >= 7 && type <= 16) // the gangs
                        aimed = key, until = at.now + 2500.0;
            const auto it = g_copies.find(recruited ? recruited : aimed);
            if (it == g_copies.end() || !pedOf(it->second.ped) || at.now > until || until - at.now > 3000.0)
                return void(aimed = recruited = 0);
            if (!recruited)
            {
                if (at.now >= next || next - at.now > 1000.0)
                    next = at.now + 200.0, askRecruit(it->second.ped, [key = it->first](bool mine) { recruited = mine ? key : 0; });
                return;
            }
            aimed = recruited = 0;
            takePerson(it, at.now);
        }
        // [sa fork] its owner stands in the pause menu (or see ownerGone) and this game leads now: the copy is let go into this game's own streets. True: done
        bool inherit(uint32_t key, Copy &c, const Around &at)
        {
            const int from = static_cast<int>(key >> 16);
            const uint32_t ped = pedOf(c.ped), car = carOf(c.car);
            const bool dead = c.is.flags & CrowdOne::Dead, alive = ped && rdf(ped + n::kPedHealth) > 0.0f; // a wreck or a body as well, once it is one here too
            if (from >= sa_net::kMaxPlayers || !ownerGone(at, from, c.area) || !makesOwn() || !c.made || c.busy || c.dead != dead || (dead && at.now - c.deadAt < 500.0) || c.is.flags & CrowdOne::Mission || (car && !c.is.driver && garage::holds(c.is.pos)) || (!car && c.is.flags & CrowdOne::OfScript) || g_held.count(key) || !(ped || car) ||
                metresApart(c.is.pos, at.me.pos) > kInheritWithin || !nearestLeader(at, c.is.pos) || special(c.is.driver) || (!car && special(c.is.model)) || (ped && !alive && !(c.is.flags & (CrowdOne::Dead | CrowdOne::DriverDead))))
                return false;
            douse(c);
            if (ped && (!alive || dead))
                run(kPedDone, {i(c.ped)});
            else if (ped)
                run(kClearTasks, {i(c.ped)}), car ? run(kDriveOn, {i(c.ped), i(c.car), f(13.0f), i(0)}) : run(kWalkOn, {i(c.ped)}), run(kPedDone, {i(c.ped)});
            for (const int32_t r : c.rider)
                if (pedOf(r))
                    g_staying.push_back(r), g_foreignPeds.erase(r);
            if (car)
                run(kCarDone, {i(c.car)});
            g_foreignPeds.erase(c.ped), g_foreignCars.erase(c.car);
            g_inherited[key] = {ped ? c.ped : 0, car ? c.car : 0, c.is.model, g_whose[from], c.rider};
            g_gone[key] = at.now + 1500.0;
            return true;
        }
        // the owner is back and tells of the real one. False: the command list is full, ask again
        bool giveBack(uint32_t key, uint16_t model, const Around &at)
        {
            const auto it = g_inherited.find(key);
            if (it == g_inherited.end())
                return true;
            const std::string &who = at.names[key >> 16];
            if (who.empty() && !it->second.who.empty())
                return false; // the name comes with the next Ping
            if (who != it->second.who)
                return true; // somebody else's
            if (model != it->second.model)
                return g_inherited.erase(it), true; // they have begun anew, and so have their numbers
            if (it->second.driven)
                return sayTaken(key, at.now), g_inherited.erase(it), false;
            if (pedOf(it->second.ped) && !tryRun(kDeleteChar, {i(it->second.ped)}))
                return false;
            it->second.ped = 0;
            for (int32_t &r : it->second.rider)
            {
                if (pedOf(r) && vehicleOf(pedOf(r)) == carOf(it->second.car) && !tryRun(kDeleteChar, {i(r)}))
                    return false;
                r = 0;
            }
            if (carOf(it->second.car) && !tryRun(kDeleteCar, {i(it->second.car)}))
                return false;
            g_inherited.erase(it);
            return true;
        }
        // the ones this player has driven are theirs, whoever comes back
        void keepDriven(const Around &at)
        {
            const uint32_t mine = vehicleOf(rd32(a::kPlayersPed));
            std::vector<decltype(g_inherited)::node_type> moved;
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (!at.names[p].empty())
                    g_whose[p] = at.names[p];
            for (auto w = g_inherited.begin(); w != g_inherited.end();) // back after a lost line, with another number than before
            {
                const auto next = std::next(w);
                if (const std::string &who = w->second.who; !who.empty() && at.names[w->first >> 16] != who)
                    if (const auto p = std::find(at.names, at.names + sa_net::kMaxPlayers, who) - at.names; p < sa_net::kMaxPlayers)
                        moved.push_back(g_inherited.extract(w)), moved.back().key() = static_cast<uint32_t>(p) << 16 | (moved.back().key() & 0xFFFFu);
                w = next;
            }
            for (auto &w : moved)
                g_inherited.insert_or_assign(w.key(), std::move(w.mapped()));
            // [sa fork] kept as long as it is there, also while its owner is away: they may come back, and then have the real one
            std::erase_if(g_inherited, [&](auto &w) {
                const uint32_t car = carOf(w.second.car);
                if (car && (car == mine || std::find(g_drove.begin(), g_drove.end(), w.second.car) != g_drove.end()))
                {
                    if (!w.second.driven && at.seen[w.first >> 16] && at.names[w.first >> 16] == w.second.who)
                        return sayTaken(w.first, at.now), true;
                    w.second.driven = true;
                }
                return !w.second.driven && !car && !pedOf(w.second.ped);
            });
        }
        void releaseAdopted(double now)
        {
            const uint32_t me = rd32(a::kPlayersPed);
            std::erase_if(g_staying, [&](int32_t h) {
                const uint32_t ped = pedOf(h);
                if (!ped)
                    return true;
                float at[3], mine[3];
                entityPosition(ped, at), entityPosition(me, mine);
                return (!vehicleOf(ped) || metresApart(at, mine) > 120.0f) && tryRun(kPedDone, {i(h)});
            });
            for (auto it = g_adopted.begin(); it != g_adopted.end();)
            {
                if (now > it->until - 12000.0) // the driver is gone, they do not stay either
                    for (int32_t &r : it->rider)
                        if (r && (!pedOf(r) || tryRun(kPedDone, {i(r)})))
                            r = 0;
                if (now < it->until || (pedOf(it->ped) && !tryRun(kPedDone, {i(it->ped)})))
                {
                    ++it;
                    continue;
                }
                it->ped = 0;
                if (carOf(it->car) && !tryRun(kCarDone, {i(it->car)}))
                    ++it;
                else
                    it = g_adopted.erase(it);
            }
        }
    }

    std::vector<ModEvent> update(const Around &at, const std::vector<sa_net::CrowdPart> &parts, const std::vector<ModEvent> &events, std::vector<CrowdOne> &send)
    {
        std::vector<ModEvent> out;
        g_friends.clear();
        for (int p = 0; at.connected && p < sa_net::kMaxPlayers; ++p)
            if (p != at.own && at.seen[p] && at.others[p].area == at.me.area)
                g_friends.push_back({at.others[p].pos[0], at.others[p].pos[1], at.others[p].pos[2]});
        chooseOwner(at);
        g_myNumber = at.connected ? at.own : -1;
        markForeign(at); // before anything below forgets one
        sweep(at.now);
        reachFor(at);
        std::erase_if(g_handed, [&](const auto &h) { return at.now > h.second.until; });
        std::erase_if(g_took, [&](const auto &t) { return at.now > t.second.until; });
        for (const ModEvent &e : events)
            obey(e, at);
        keepDriven(at);
        for (Behind &b : g_behind)
            if (const uint32_t car = b.car && at.now > b.until ? carOf(b.car) : 0; car && garage::keeps(car, true)) // [sa fork] its driver has put it away: not this player's as well
                tryRun(kDeleteCar, {i(b.car)}) ? void(b = {}) : void();
            else if (b.car && (!carOf(b.car) || at.now > b.until))
                carOf(b.car) && (!b.empty || rd32(carOf(b.car) + n::kVehDriver) == rd32(a::kPlayersPed)) ? claim(b.car, at.now) : (carOf(b.car) && vehicleOf(rd32(a::kPlayersPed)) != carOf(b.car) ? run(kDeleteCar, {i(b.car)}) : void(), void(b = {}));
        out.insert(out.end(), g_answers.begin(), g_answers.end()), g_answers.clear();
        for (auto it = g_gone.begin(); it != g_gone.end();)
            it = at.now > it->second ? g_gone.erase(it) : std::next(it);
        size_t known[sa_net::kMaxPlayers] = {};
        if (!parts.empty())
            for (const auto &[key, c] : g_copies)
                ++known[(key >> 16) % sa_net::kMaxPlayers];
        for (const sa_net::CrowdPart &part : parts)
            for (CrowdOne e : part.all)
            {
                if (special(e.driver) && !showable(e.driver, part.from))
                    e.driver = 0; // [sa fork] the car alone, until this game has that character too
                const uint32_t key = static_cast<uint32_t>(part.from) << 16 | e.id;
                if (g_empty || g_gone.count(key) || !at.connected || part.from == at.own || !(e.flags & CrowdOne::Car ? plainVehicle(e.model) : showable(e.model, part.from)) ||
                    (e.driver && !showable(e.driver, part.from)))
                    continue;
                if (!g_inherited.empty() && !giveBack(key, e.model, at))
                    continue;
                if (!g_copies.count(key) && ++known[part.from % sa_net::kMaxPlayers] > kKnownMost)
                    continue;
                Copy &c = g_copies[key];
                if (c.seq && sa_net::streets::overtaken(part.time, c.time)) // [sa fork] older than what is shown
                    continue;
                if (c.made && (c.is.model != e.model || (c.is.flags ^ e.flags) & CrowdOne::Car))
                {
                    if (c.busy || !takeOut(c))
                        continue;
                    c.way.reset();
                }
                PlayerState s;
                s.seq = ++c.seq, s.time = c.time = part.time;
                std::copy(e.pos, e.pos + 3, s.pos), std::copy(e.vel, e.vel + 3, s.vel), std::copy(e.quat, e.quat + 4, s.quat);
                c.way.push(s, at.now);
                c.unsaid.told(c.is.health, e.health); // [sa fork]
                c.is = e, c.heard = at.now, c.area = at.me.area;
            }
        if (at.connected)
            takeOver(at), holdEntered(at), takeRecruit(at), clearDoubles(at), pullOut(at);
        showPulled(at.connected ? at.now : 1e300);
        lying::g_people.clear(); // [sa fork] they fly there with the real ones
        for (const auto &[key, c] : g_copies)
            if (const uint32_t ped = c.lies || c.is.acts & CrowdOne::Down ? pedOf(c.ped) : 0)
                lying::g_people.push_back(ped);
        calm::g_people.clear(); // [sa fork] not those a co-op mod has react here
        for (const auto &[key, c] : g_copies)
            if (!g_held.count(key))
            {
                calm::g_people.insert(pedOf(c.ped));
                for (const int32_t r : c.rider)
                    calm::g_people.insert(pedOf(r));
            }
        for (const auto &[ped, w] : g_pulled)
            calm::g_people.insert(pedOf(ped));
        if (at.connected)
            sendRobbedOff(at);
        else
            g_robbed.clear();
        if (!g_copies.empty())
        {
            const bool many = 1 + std::count(at.seen, at.seen + sa_net::kMaxPlayers, true) >= kManyPlayers;
            g_roomPeople = roomIn(a::kPedPoolPtr, kFreePeople, kMostPeople, many), g_roomCars = roomIn(a::kVehPoolPtr, kFreeCars, kMostCars, many);
            static double nextWay = 0;
            if (many && at.connected && (at.now >= nextWay || at.now + 1000.0 < nextWay)) // one of each at a time: the game deletes it in a later frame
            {
                nextWay = at.now + 150.0;
                for (const bool cars : {false, true})
                    if ((cars ? g_roomCars : g_roomPeople) <= 0)
                        giveWay(at, cars);
            }
        }
        for (auto it = g_copies.begin(); it != g_copies.end();)
        {
            Copy &c = it->second;
            if (at.connected && inherit(it->first, c, at))
            {
                it = g_copies.erase(it);
                continue;
            }
            if (!c.busy && (g_empty || !at.connected || at.now - c.heard > (at.stateAge[(it->first >> 16) % sa_net::kMaxPlayers] > 300.0 ? kSilentMs + kForgetMs : kForgetMs))) // a silent owner: until somebody else has taken it over
            {
                it = takeOut(c) ? g_copies.erase(it) : std::next(it);
                continue;
            }
            // [sa fork] a special character whose slot is given to another, or the mission is over: its copy goes before the model does
            if (const uint32_t ped = c.busy ? 0 : pedOf(c.ped))
                if (const int model = static_cast<int>(sa_guest::rd16(ped + a::kEntModelIndex)); special(model) && !coopstory::specialReady(model))
                {
                    if (!(c.is.flags & CrowdOne::Car))
                    {
                        it = takeOut(c) ? g_copies.erase(it) : std::next(it);
                        continue;
                    }
                    if (tryRun(kDeleteChar, {i(c.ped)}))
                        c.ped = 0;
                }
            if (toldByTaker(c, at)) // [sa fork]
            {
                const uint32_t key = it->first;
                if (takeOut(c, heirOf(c, at)))
                    it = g_copies.erase(it), g_gone[key] = at.now + 1500.0; // its owner says no: then it is told of again
                else
                    ++it;
                continue;
            }
            if (!c.busy) // [sa fork]
            {
                bool wait = false;
                c.twin = ownTwin(c, at.me.area, at.now, wait);
                if (c.twin && c.made)
                    takeOut(c); // the command list is full: the next frame asks again
                if (c.twin || (wait && !c.made))
                {
                    ++it;
                    continue;
                }
            }
            if (!c.busy && drivenByOwner(it->first, c, at))
            {
                if (c.made) // the owner got in: what is still said of it on the street is old. Not made: the owner is getting out.
                {
                    const bool removed = takeOut(c);
                    g_gone[it->first] = at.now + 500.0;
                    it = removed ? g_copies.erase(it) : std::next(it);
                    continue;
                }
            }
            else
                showCopy(it->first, c, at, out);
            ++it;
        }
        releaseAdopted(at.connected ? at.now : 1e300);
        if (at.connected && at.now >= g_nextTell)
            tellOthers(at, send), g_lastSent = send;
        int police = 0;
        for (const auto &[key, c] : g_copies)
            if (const uint32_t ped = pedOf(c.ped))
                police += rd32(ped + n::kPedType) == 6;
        g_policeCopies = police;
        for (size_t k = 0, many = out.size(); k < many; ++k) // [sa fork] the others have a copy of it as well
            if (const ModEvent e = out[k]; e.id == kEventTaken && e.count == 1)
                for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                    if (p != at.own && p != e.to && at.seen[p])
                    {
                        ModEvent t = e;
                        t.to = static_cast<uint8_t>(p), t.count = 2, t.whole = 3, t.value[1] = e.to;
                        out.push_back(t);
                    }
        return out;
    }

    int shownModel(uint32_t ped) { return shownPerson(ped); }
    bool showablePerson(int model, uint8_t from) { return showable(model, from); }
    bool askForPerson(int model) { return askFor(model); }
    void doneWithPerson(int model) { doneWith(model); }
    int typeOfCopy(int type) { return typeFor(static_cast<uint8_t>(type)); }
    bool isForeignCar(int32_t handle) { return g_foreignCars.count(handle) != 0; }
    void leaveBehind(int p, int32_t car, double now, bool empty)
    {
        touch::solid(carOf(car));
        if (empty)
            return handOn(p, car, now);
        g_behind[p] = {car, now + 3000.0};
        std::erase_if(g_adopted, [car](const Adopted &w) { return w.car == car; }); // it was this game's own meanwhile
        g_foreignCars.insert(car);
        run(kCarProofs, {i(car), i(0), i(0), i(0), i(0), i(0)}), run(kLockDoors, {i(car), i(1)}); // as a copy of the street's
    }
    int32_t takeBack(int p, int model, const float pos[3], double now)
    {
        const auto fits = [&](int32_t handle) {
            const uint32_t car = carOf(handle);
            float at[3];
            if (!car || sa_guest::rd16(car + a::kEntModelIndex) != model || rd32(car + n::kVehDriver))
                return false;
            entityPosition(car, at);
            if (const auto c = std::find_if(g_copies.begin(), g_copies.end(), [handle](const auto &x) { return x.second.car == handle; }); c != g_copies.end())
                for (const int32_t r : c->second.rider)
                    if (pedOf(r))
                        return false; // its passengers are of the street
            return metresApart(at, pos) < 8.0f;
        };
        if (const int32_t car = g_behind[p].car; fits(car))
            return g_behind[p] = {}, car;
        for (auto it = g_copies.begin(); it != g_copies.end(); ++it)
            if (const Copy &c = it->second; (static_cast<int>(it->first >> 16) == p || (c.taker == p && now - c.takenAt < 15000.0)) && c.made && !c.busy && !c.dead && !pedOf(c.ped) && fits(c.car))
            {
                const int32_t car = c.car;
                g_gone[it->first] = now + 500.0;
                g_copies.erase(it);
                return car;
            }
        return 0;
    }
    int lostTo() { return std::exchange(g_lostTo, -1); }
    void letGo(int32_t car)
    {
        const uint32_t entity = carOf(car), me = rd32(a::kPlayersPed);
        if (!entity)
            return;
        takeLog("another player's too: given up", 0, car);
        if (vehicleOf(me) == entity)
        {
            float pos[3];
            entityPosition(me, pos);
            run(kWarpOut, {i(scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, me)), f(pos[0]), f(pos[1]), f(pos[2] + 1.0f)});
        }
        for (Behind &b : g_behind)
            if (b.car == car)
                b = {};
        std::erase_if(g_adopted, [car](const Adopted &w) { return w.car == car; });
        std::erase_if(g_took, [car](const auto &t) { return t.second.car == car; });
        std::replace(g_drove.begin(), g_drove.end(), car, 0);
        run(kDeleteCar, {i(car)}), g_foreignCars.insert(car); // not told of while it goes
    }
    bool keeps(int32_t car)
    {
        return std::any_of(std::begin(g_behind), std::end(g_behind), [car](const Behind &b) { return b.car == car; }) ||
               std::any_of(g_copies.begin(), g_copies.end(), [car](const auto &c) { return c.second.car == car; });
    }
    void claim(int32_t car, double now)
    {
        touch::solid(carOf(car));
        for (Behind &b : g_behind)
            if (b.car == car)
                b = {};
        Riders rider{};
        for (auto it = g_copies.begin(); it != g_copies.end(); ++it)
            if (it->second.car == car)
            {
                sayTaken(it->first, now);
                rider = it->second.rider;
                g_copies.erase(it);
                break;
            }
        for (const int32_t r : rider)
            g_foreignPeds.erase(r);
        g_foreignCars.erase(car);
        if (g_myNumber >= 0) // [sa fork] a player drove it
            hurtBy(carOf(car), g_myNumber);
        g_adopted.push_back({0, car, now + 15000.0, rider});
        run(kCarProofs, {i(car), i(0), i(0), i(0), i(0), i(0)}), run(kLockDoors, {i(car), i(1)});
    }

    std::vector<CrowdOne> stillCrowd(double now)
    {
        static double since = 0, last = 0, next = 0;
        if (now - last > 1000.0 || last > now)
            since = now;
        last = now;
        const bool longer = now - since > kFrozenMs;
        if (now < next && next - now < 1000.0)
            return {};
        next = now + (longer ? 300.0 : 150.0);
        std::vector<CrowdOne> all = g_lastSent;
        if (longer) // the street is the next player's by now; a mission's people and cars nobody takes over: they stand there as long as this game does
            std::erase_if(all, [](const CrowdOne &e) { return !(e.flags & (e.flags & CrowdOne::Car ? CrowdOne::Mission : CrowdOne::Mission | CrowdOne::OfScript)); });
        for (CrowdOne &e : all)
            std::fill(std::begin(e.vel), std::end(e.vel), 0.0f), e.target = 0;
        return all;
    }
    bool provoked(int player, double now) { return g_provoked[player] > 0 && now >= g_provoked[player] && now - g_provoked[player] < 60000.0; }
    int policeCopies() { return g_policeCopies.load(std::memory_order_relaxed); }
    bool besideFriend(uint32_t car)
    {
        constexpr float kFriendNear = 90.0f;
        if (sa_guest::inRam(rd32(car + n::kVehDriver), 4) || !(rdf(car + n::kVehHealth) > 0.0f))
            return false;
        const int32_t h = scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, car);
        if (std::find(g_drove.begin(), g_drove.end(), h) == g_drove.end())
            return false;
        float pos[3];
        entityPosition(car, pos);
        return std::any_of(g_friends.begin(), g_friends.end(), [&](const std::array<float, 3> &p) { return metresApart(pos, p.data()) < kFriendNear; });
    }
    void eachOwnCar(const std::function<void(uint32_t, uint32_t)> &fn)
    {
        for (const auto &[key, m] : g_mine)
            if (key & kCarBit && g_round - m.round <= 2)
                if (const uint32_t car = carOf(static_cast<int32_t>(key & ~kCarBit)))
                    fn(car, m.id);
    }
    void tellRiders(std::vector<std::vector<uint8_t>> &out)
    {
        if (g_riderNews.empty())
            return;
        std::vector<uint8_t> b{2};
        b.insert(b.end(), g_riderNews.begin(), g_riderNews.end());
        g_riderNews.clear();
        out.push_back(std::move(b));
    }
    void ridersHeard(int from, const std::vector<uint8_t> &b)
    {
        const double now = sa_clock::nowMsF();
        std::erase_if(g_ridersHeard, [&](const auto &r) { return now - r.second.at > 4 * kRidersAgainMs; });
        for (size_t k = 1; k + 3 <= b.size();)
        {
            const uint32_t key = static_cast<uint32_t>(from) << 16 | b[k] | b[k + 1] << 8;
            const size_t many = b[k + 2];
            k += 3;
            if (many > kRiderSeats + 1 || k + 4 * many > b.size())
                return;
            RidersSaid said;
            said.at = now;
            for (size_t end = k + 4 * many; k < end; k += 4)
                if (b[k] == kDriver)
                    said.driverSafe = b[k + 1] & 1, said.driverGun = b[k + 2];
                else if (b[k] < kRiderSeats)
                    said.is[b[k]] = {static_cast<uint16_t>(b[k + 1] | (b[k + 2] & 1) << 8), static_cast<uint8_t>(b[k + 3] & 31u), (b[k + 3] & 0x80u) != 0, (b[k + 3] & 0x40u) != 0, static_cast<uint8_t>(b[k + 2] >> 1)};
            if (!many)
                g_ridersHeard.erase(key);
            else if (g_ridersHeard.size() < 1000 || g_ridersHeard.count(key))
                g_ridersHeard[key] = said;
        }
    }
    int32_t copyCar(uint32_t which)
    {
        const auto it = g_copies.find(which);
        return it != g_copies.end() && it->second.made && !it->second.busy && !it->second.dead && it->second.is.flags & CrowdOne::Car ? it->second.car : 0;
    }
    void eachCopyCar(const std::function<void(uint32_t, int32_t)> &fn)
    {
        for (const auto &[key, c] : g_copies)
            if (const int32_t car = copyCar(key))
                fn(key, car);
    }
    uint32_t ownCar(uint32_t which)
    {
        for (const auto &[key, m] : g_mine)
            if (key & kCarBit && m.id == (which & 0xFFFFu))
                return carOf(static_cast<int32_t>(key & ~kCarBit));
        return 0;
    }
    bool mayTake(uint32_t car)
    {
        const int32_t h = scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, car);
        if (!h || !g_foreignCars.count(h))
            return true; // this game's own
        for (const auto &[key, c] : g_copies)
            if (c.car == h)
                return c.made && !c.busy && !c.dead && !shut(c.is);
        return false; // a player's
    }
    void take(uint32_t car, double now)
    {
        const int32_t h = scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, car);
        for (auto it = g_copies.begin(); h && it != g_copies.end(); ++it)
            if (it->second.car == h)
                return takeCopy(it, now);
    }
    bool mayRecruit(int32_t ped)
    {
        const uint32_t who = pedOf(ped);
        if (!who || who == rd32(a::kPlayersPed) || vehicleOf(who) || !(rdf(who + n::kPedHealth) > 0.0f))
            return false;
        for (const auto &[key, c] : g_copies)
            if (c.ped == ped)
                return c.made && !c.busy && !c.dead && !c.lies && !special(c.is.model) && !g_held.count(key) &&
                       !(c.is.flags & (CrowdOne::Car | CrowdOne::Dead | CrowdOne::Mission | CrowdOne::OfScript));
        return !g_foreignPeds.count(ped) && sa_guest::rd8(who + a::kPedMadeBy) == 1; // this game's own, and no script's
    }
    bool recruit(int32_t ped, double now, std::function<void(bool)> then)
    {
        if (!mayRecruit(ped))
            return false;
        for (auto it = g_copies.begin(); it != g_copies.end(); ++it)
            if (it->second.ped == ped)
                return takePerson(it, now, std::move(then)), true;
        run(kClearTasks, {i(ped)});
        joinGroup(ped, std::move(then));
        return true;
    }
    void isRecruit(int32_t ped, std::function<void(bool)> then) { askRecruit(ped, std::move(then)); }
    void sendOff(int32_t ped)
    {
        constexpr uint16_t kLeaveGroup = 0x06C9; // REMOVE_CHAR_FROM_GROUP
        const uint32_t who = pedOf(ped);
        if (!who || who == rd32(a::kPlayersPed))
            return;
        run(kLeaveGroup, {i(ped)});
        if (!vehicleOf(who))
            run(kClearTasks, {i(ped)}), run(kWalkOn, {i(ped)});
    }
    bool isCopyCar(uint32_t car) { return g_foreignCars.count(scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, car)) != 0; }
    void hurtBy(uint32_t car, int player, bool nudge)
    {
        const double now = sa_clock::nowMsF();
        if (g_hurtBy.size() > 100)
            std::erase_if(g_hurtBy, [&](const auto &h) { return now > h.second.until; });
        if (const int32_t h = scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, car); h && !g_foreignCars.count(h))
        {
            const auto was = g_hurtBy.find(h);
            if (was == g_hurtBy.end() || now > was->second.until || (!nudge && was->second.player != kTold)) // a touch does not hide who shot at it
                g_hurtBy[h] = {player, now + (nudge ? 10000.0 : 60000.0)};
        }
    }
    void hurtNear(const float at[3], int player)
    {
        eachOf(a::kVehPoolPtr, a::kVehPoolStride, [&](uint32_t car, int32_t) {
            float pos[3];
            if (!rd32(car + n::kEntMatrix))
                return;
            if (entityPosition(car, pos); metresApart(pos, at) < 15.0f)
                hurtBy(car, player);
        });
    }
    int whoHurt(uint32_t car, int own)
    {
        const int32_t h = scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, car);
        if (!h || g_foreignCars.count(h))
            return kNotOurs;
        const auto it = g_hurtBy.find(h);
        const int by = it == g_hurtBy.end() || sa_clock::nowMsF() > it->second.until ? kNobody : it->second.player;
        if (car == vehicleOf(rd32(a::kPlayersPed)) || (by == kNobody && !isStreetCar(car)))
            return own; // what this player drives, or has driven and nobody shot at since
        return by;
    }
    bool isStreetCar(uint32_t car)
    {
        const int32_t h = scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, car);
        return h && !g_foreignCars.count(h) && car != vehicleOf(rd32(a::kPlayersPed)) && std::find(g_drove.begin(), g_drove.end(), h) == g_drove.end();
    }
    void emptyStreets(bool on) { g_empty = on; }
    bool emptied() { return g_empty; }
    uint8_t follows() { return g_follows; }
    bool makesOwn() { return g_makesOwn.load(std::memory_order_relaxed); }
    void hold(uint32_t which, bool on)
    {
        if (on)
            g_held.insert(which);
        else
            g_held.erase(which);
    }
    bool copiesLeft() { return !g_copies.empty() || !g_adopted.empty(); }
    bool sharedName(uint32_t entity, int own, uint32_t &which)
    {
        for (const auto &[key, c] : g_copies)
            if (c.made && entity == (c.is.flags & CrowdOne::Car ? carOf(c.car) : pedOf(c.ped)))
                return which = key, true;
        const int32_t car = scriptHandleOf(a::kVehPoolPtr, a::kVehPoolStride, entity), ped = car ? 0 : scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, entity);
        if ((!car && !ped) || g_foreignCars.count(car) || g_foreignPeds.count(ped))
            return false;
        which = static_cast<uint32_t>(own) << 16 | numberFor(static_cast<uint32_t>(car ? car : ped) | (car ? kCarBit : 0));
        return true;
    }
    bool isPicture(uint32_t ped)
    {
        const int32_t h = scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped);
        return h && g_foreignPeds.count(h) && std::none_of(g_held.begin(), g_held.end(), [h](uint32_t which) { const auto it = g_copies.find(which); return it != g_copies.end() && it->second.ped == h; });
    }
    void eachFarCopy(bool cars, float beyond, const std::function<void(uint32_t)> &fn)
    {
        const uint32_t me = rd32(a::kPlayersPed);
        if (!sa_guest::inRam(me, n::kPedPoolStride) || !rd32(me + n::kEntMatrix))
            return;
        float mine[3], at[3];
        entityPosition(me, mine);
        for (const int32_t h : cars ? g_foreignCars : g_foreignPeds)
            if (const uint32_t e = cars ? carOf(h) : pedOf(h); e && rd32(e + n::kEntMatrix))
                if (entityPosition(e, at); std::hypot(at[0] - mine[0], at[1] - mine[1]) > beyond)
                    fn(e);
    }
    bool isCopy(uint32_t ped) { return g_foreignPeds.count(scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ped)) != 0; }
    uint32_t entityNamed(uint32_t which, int own)
    {
        if (static_cast<int>(which >> 16) != own)
        {
            const auto it = g_copies.find(which);
            return it == g_copies.end() || !it->second.made ? 0 : it->second.is.flags & CrowdOne::Car ? carOf(it->second.car) : pedOf(it->second.ped);
        }
        for (const auto &[key, m] : g_mine)
            if (m.id == (which & 0xFFFFu))
                return key & kCarBit ? carOf(static_cast<int32_t>(key & ~kCarBit)) : pedOf(static_cast<int32_t>(key));
        return 0;
    }
    void worldGone()
    {
        ++g_world;
        std::fill(std::begin(g_behind), std::end(g_behind), Behind{});
        g_copies.clear(), g_gone.clear(), g_adopted.clear(), g_handed.clear(), g_took.clear(), g_answers.clear(), g_reachFor = 0, g_mine.clear(), g_foreignPeds.clear(), g_foreignCars.clear(), g_held.clear(), g_inherited.clear(), g_lastSent.clear();
        g_ridersSaid.clear(), g_ridersHeard.clear(), g_riderNews.clear(), g_staying.clear(), g_hurtBy.clear(), g_walks.clear(), g_pulled.clear(), g_robbed.clear(), g_lostTo = -1;
        std::fill(std::begin(g_pulls), std::end(g_pulls), Pulls{});
        g_making = 0, g_told = 0, lying::g_people.clear(), calm::g_people.clear();
        g_makesOwn = true;
    }
    std::string report()
    {
        size_t cars = 0, people = 0;
        for (const auto &[key, c] : g_copies)
            c.made ? (c.is.flags & CrowdOne::Car ? ++cars : ++people) : 0;
        return fmt<192>(" streets=%s told=%zu copycars=%zu copypeople=%zu roomcars=%d roompeople=%d", makesOwn() ? "own" : "shared", g_told, cars, people, g_roomCars, g_roomPeople);
    }
}

// [sa] The multiplayer protocol (docs/MULTIPLAYER.md): THE one place that says what is on the wire. Header-only standard C++, no
// sockets, no game: tests/net/net_test.cpp includes it alone.
//
// UDP, one datagram = one message. All numbers are little endian, floats are IEEE 754 single, sizes are fixed (but for 7, 11 and 13): a datagram whose
// length is not exactly the length of its type is dropped. Every field is checked in decodeMessage(); a message is used whole or not at all.
//
//   header (12 bytes)   u32 magic "SAnt" | u16 kProtocol | u8 type | u8 0 | u32 token (0 until the host gave one)
//
//   type          from    bytes after the header
//   1 Hello       guest   u32 nonce, u32 gameVersion, u64 cookie (0 in the first one), proof[16], who[32] (the player's key and name, encrypted), zeros up to kHelloBytes
//   2 Challenge   host    u32 nonce, u64 cookie, salt[16], u64 hostId (encrypted)
//   3 Welcome     host    u32 nonce, u32 token, u8 playerId, u8 maxPlayers, u16 0, u64 hostNonce, proof[16]
//   4 Refuse      host    u32 nonce, u8 reason, 3 x u8 0
//   5 Ping        both    u32 time (ms, the sender's clock), u8 players (host: bit n = player n is here), 3 x u8 0, 8 x name[16]
//                         (the host sends everybody's, a guest only its own, in its own place), Clock (the host's), u8 rules (the host's, Rules), 2 x u8 0,
//                         [sa fork] 8 x u8 way (the host's: how long there and back to each player, in kWayStep ms; 0: not known)
//   6 Pong        both    u32 time (copied from the Ping), [sa fork] u8 how many of a hundred datagrams from there got lost lately, 3 x u8 0
//   7 State       both    PlayerState, see encodeState(); the host passes every guest's on to the other guests. [sa fork] kViewBytes longer while
//                         a driver shows the passengers a cinematic camera
//   8 Leave       both    u8 reason, 3 x u8 0
//   9 Look        anyone  u32 nonce, zeros up to kHelloBytes: "is there a game?", sent to the whole home network while the page is open
//  10 Here        host    u32 nonce, u32 gameVersion, u8 players (how many), u8 maxPlayers, u8 1 when it asks for a code, u8 0, name[16] (the host's)
//  11 Event       both    ModEvent: numbers from one mod to the same mod on the other side, see encodeEvent(). [sa fork] As long as its values need
//  12 EventAck    both    u32 the Event number this side waits for next, 4 x u8 0
//  13 Crowd       both    cars and people around a player, see encodeCrowd(); its length varies too
//
// A name is 16 bytes: letters A-Z a-z, digits, space and . _ - ; the rest zeros. Anything else and the datagram is dropped.
//
// Events are the one thing that always arrives, and in order: every link (host and one guest) numbers them, and they are sent again
// until the EventAck came. They carry numbers only. The id is a checksum of the mod's and the event's name, made on each side; the
// receiver acts only on ids its own mods asked for.
//
// Joining: Hello -> Challenge -> Hello with the cookie -> Welcome. The host keeps nothing about an address before the cookie came
// back, so a forged sender address costs it one small answer (smaller than the Hello). From the Welcome on, every datagram in both
// directions carries the guest's token and must come from the same address.
//
// Secrets (seal.h): both sides make the game's key from the join code and the salt. The second Hello and the Welcome prove that the sender
// has it. From then on everything (types 5 to 8 and 11 to 13) is encrypted with a key of its own for each guest and direction:
//   header | u64 counter | the encrypted bytes after the header | tag[16]
// A changed, forged or repeated datagram is dropped. Without a code the key is made from an empty one: still encrypted, but anyone can join.
//
// Who is it: the host knows a player again by a key, not by the name, which anybody can type (blocking, "ask me first"). Every install has a
// secret of its own; the key is made from it and the host's id, so two hosts cannot compare their guests, and only the host can read it.
//
// Changing anything here: raise kProtocol. Two different protocol numbers never play together.
#pragma once

#include "net/seal.h"
#include "net/carview.h"
#include "util/bytes.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace sa_net
{
    constexpr uint32_t kMagic = 0x746E4153u; // "SAnt"
    constexpr uint16_t kProtocol = 114; // [sa fork] ours count from 110 (upstream's is 9): the two never play together. 110: CrowdOne::Mission; 111: CrowdOne::DriverDead, type, weapon, target, shots; 112: CrowdOne::Crouched, Cowers, flinches, PlayerState::view; 113: story markers with their entrance; 114: falls and hits on the ground among the flinches
    constexpr int kMaxPlayers = 8;   // player 0 is the host. A Ping has one bit for each in a byte; more need a wider mask
    constexpr int kUsualPlayers = 4; // when the host has not chosen: each one more costs the host's line and everybody's device (docs/MULTIPLAYER.md)
    constexpr size_t kHeaderBytes = 12, kHelloBytes = 80, kOldHelloBytes = 64, kStateBytes = kHeaderBytes + 70;
    constexpr size_t kViewBytes = 22; // [sa fork] more of a State that has a `view`
    constexpr size_t kNameBytes = 16;
    constexpr double kWayStep = 4.0; // [sa fork] Ping's `way`
    constexpr int kMaxEventValues = 16;
    constexpr uint32_t kEventVote = 255; // a vote to kick (net/vote.h): the session's own, the game never sees it
    constexpr uint32_t kAnyOrderBelow = 256; // events with a lower number are the game's own: they do not wait for a lost one before them
    constexpr uint8_t kToAll = 255;
    constexpr uint16_t kDefaultPort = 7777; // the host takes the first free one of kPorts from here; a Look asks all of them
    constexpr int kPorts = 4;
    constexpr size_t kMaxBytes = 1200; // the receive buffer: more than any message, far below any network's packet limit

    enum class Type : uint8_t { Hello = 1, Challenge, Welcome, Refuse, Ping, Pong, State, Leave, Look, Here, Event, EventAck, Crowd };
    inline bool sealed(Type t) { return (t >= Type::Ping && t <= Type::Leave) || (t >= Type::Event && t <= Type::Crowd); }
    enum class Reason : uint8_t { None = 0, Full, OtherProtocol, OtherGame, Bye, Timeout, WrongCode, Kicked, Blocked, Locked, Declined, Asking, VotedOut, CodeOver, Count }; // Asking: not a no, the host is being asked; CodeOver: only to who proves that it has a code of this game from before

    // what a player does; all of it is the sender's own business: nobody else simulates this player
    // [sa fork] A vehicle's model with its two extra pieces (a soft top, a roof rack, other seats ...; the game picks them when it makes one) in the
    // bits a model number leaves free: 0 none, else the piece's number + 1
    constexpr uint8_t kLastExtra = 7;
    inline uint16_t packModel(uint16_t model, const uint8_t extra[2]) { return static_cast<uint16_t>((model & 0x3FF) | (extra[0] & 7) << 10 | (extra[1] & 7) << 13); }
    inline uint16_t unpackModel(uint16_t v, uint8_t extra[2])
    {
        extra[0] = static_cast<uint8_t>(v >> 10 & 7), extra[1] = static_cast<uint8_t>(v >> 13);
        return v & 0x3FF;
    }

    struct PlayerState
    {
        enum : uint16_t { Dead = 1, InAir = 2, InVehicle = 4, Aiming = 8, Firing = 16, Crouched = 32, Paused = 64, Through = 128, Watching = 256, NoStreets = 512, Wanted = 1024, Braking = 2048, AllFlags = 65535 }; // Paused: their game stands still; [sa fork] Wanted: the police are after them (their game leads the streets near them);
        // Through: nothing between this player and the others touches or hurts (they have finished a race), and the others do not see them;
        // NoStreets: this game makes no traffic and no people now (a race); Watching, only with Through: they are not there, `pos` is what they look at
        // [sa fork] of who drives: Braking, and in the four highest bits how far the front wheels are turned (-7..7, left is above 0)
        enum How : uint8_t { Lying = 1, OnFire = 2, Posed = 28, Upon = 32, TwoGuns = 64, Job = 128, AllHow = 255 }; // Job: on a side job (their game makes the streets near them); knocked off the feet; burning; the three bits of a Pose; Upon: see `on`; TwoGuns: one in each hand
        enum Pose : uint8_t { NoPose, Swimming, Diving, Climbing, Skydiving, Parachute, Jetpack, LastPose = Jetpack }; // game/sa_net_pose.h
        uint8_t pose() const { return static_cast<uint8_t>((how & Posed) >> 2); }
        static constexpr int kSteerSteps = 7;
        static constexpr float kSteerStep = 0.1f; // radians
        void steer(float angle)
        {
            const int k = static_cast<int>(std::lround(std::fmax(-1.0f * kSteerSteps, std::fmin(1.0f * kSteerSteps, angle / kSteerStep))));
            flags = static_cast<uint16_t>((flags & 0x0FFF) | (k & 15) << 12);
        }
        float steered() const
        {
            const int k = flags >> 12;
            return static_cast<float>(k > kSteerSteps ? k - 16 : k) * kSteerStep;
        }
        uint8_t id = 0;         // which player
        uint32_t seq = 0;       // goes on with every State of this player, [sa fork] by the sixtieths of a second that passed; an older one than the last is dropped
        uint32_t time = 0;      // ms on the sender's clock: only differences mean something
        uint16_t flags = 0;
        uint8_t area = 0;       // the interior (0: outside); two players see each other only in the same one
        uint8_t weapon = 0;     // the game's weapon type, 0..46 (0: fist)
        uint8_t health = 0, armour = 0, fullHealth = 0; // fullHealth: what `health` is when nothing is missing, 0: not known
        uint16_t skin = 0;      // who the player plays: a person's model of the disc (0: CJ)
        float pos[3] = {};      // metres
        float vel[3] = {};      // metres per second
        float heading = 0;      // radians, -pi..pi, 0 = north
        // the vehicle (zeros unless InVehicle); pos / vel are the vehicle's then
        uint16_t model = 0;     // 400..611, the disc's ids
        uint16_t carHealth = 0; // 0..1000 and a little more
        uint8_t colour[2] = {};
        uint8_t extra[2] = {}; // [sa fork] see packModel
        uint8_t seat = 0;       // 0 = driver, 1..8: a passenger in the car of player `ride`; pos, model ... are that car's then
        uint8_t ride = 0;       // meaningful with seat > 0 only; [sa fork] their own number: beside somebody of their game's (or nobody) at the wheel, `model` ... are told as a driver's
        bool rides() const { return seat && ride != id; } // in another player's car
        uint8_t radio = 0;      // a driver's: the station, 1 to 11, kRadioOff; 0: nothing to share
        uint8_t taken = 0;      // a driver's: bit n = the game's own people sit in passenger seat n + 1
        uint8_t follows = 0;    // [sa fork] whose streets this player shares, that player + 1; 0: their own game makes them (net/streets.h)
        uint8_t how = 0;        // [sa fork] see How
        // [sa fork] Upon, on foot only: they stand on the vehicle of player `ride`, here from its middle (right, forward, up; metres), and `vel` is
        // against it. It travels in place of model, extra and carHealth: 11, 11 and 10 bits of 2 cm
        float on[3] = {};
        static constexpr float kOnStep = 0.02f;
        static constexpr int kOnMost[3] = {1023, 1023, 511};
        static bool fits(const float v[3]) { return std::fabs(v[0]) < 20.4f && std::fabs(v[1]) < 20.4f && std::fabs(v[2]) < 10.2f; }
        uint32_t packOn() const
        {
            uint32_t v = 0;
            for (int k = 0, at = 0; k < 3; at += 11, ++k)
                v |= static_cast<uint32_t>(std::lround(std::fmax(-1.0f * kOnMost[k], std::fmin(1.0f * kOnMost[k], on[k] / kOnStep))) + kOnMost[k]) << at;
            return v;
        }
        void unpackOn(uint32_t v)
        {
            for (int k = 0, at = 0; k < 3; at += 11, ++k)
                on[k] = static_cast<float>(static_cast<int>(v >> at & (k < 2 ? 0x7FFu : 0x3FFu)) - kOnMost[k]) * kOnStep;
        }
        bool shows = false;     // [sa fork] a driver's, with friends in the car: `view` is their cinematic camera. Bit 128 of the radio's byte
        CarView view;
        float aim[2] = {};      // where it points a weapon: radians, 0 = north, and up
        float quat[4] = {0, 0, 0, 1}; // x, y, z, w; length 1
    };

    // a message from a mod to the same mod on other computers: `count` numbers, value i is a whole number when bit i of `whole` is
    // set, else a float
    struct ModEvent
    {
        uint8_t from = 0, to = kToAll, count = 0;
        uint32_t id = 0;
        uint16_t whole = 0;
        uint32_t value[kMaxEventValues] = {}; // the bits
        float real(int i) const
        {
            float f;
            std::memcpy(&f, &value[i], 4);
            return f;
        }
    };

    // the host's time of day and weather, once a second
    struct Clock
    {
        uint8_t set = 0, hour = 0, minute = 0, weather = 0, nextWeather = 0; // set 0: the host is not in the game yet
    };
    constexpr uint8_t kLastWeather = 22;
    // what the host has chosen for everybody
    enum Rules : uint8_t { NoTrainer = 1, PlayersHurt = 2, WholeMap = 4, AllRules = 7 };

    // A car or person of the game's own around the player who looks after it (src/game/sa_net_crowd.h)
    struct CrowdOne
    {
        enum : uint8_t { Car = 1, Dead = 2, Siren = 4, OfScript = 4, Mission = 8, DriverDead = 16, Braking = 32, Locked = 32, Left = 64, Right = 128, AllFlags = 255 }; // [sa fork] DriverDead: a car's; Mission: a car of the story mission the group plays, nobody else takes it, or a person whom it protects; OfScript: a person whom that mission made (a car: its Siren); Locked: a car's with nobody at the wheel (else that bit is Braking)
        uint16_t id = 0;    // the sender's number for it
        uint8_t flags = 0;
        uint16_t model = 0; // a person's, or a car's 400..611
        uint16_t driver = 0; // a car's: the model of who drives it, 0: nobody
        uint8_t colour[2] = {};
        uint8_t extra[2] = {}; // [sa fork] a car's: see packModel
        uint8_t type = 0; // [sa fork] ePedType of the person, or of who drives the car
        uint8_t weapon = 0, target = 0, shots = 0; // [sa fork] a person's: what it holds; whom it aims at (a player's number + 1, kAhead: something else, 0: nobody); shots fired, modulo 16
        static constexpr uint8_t kAhead = 15;
        // [sa fork] a car's: who leans out of it with a gun, a bit for each of the first four seats from the wheel on. `target` and `shots` (here modulo
        // 4) are theirs together. They travel in the bits that the type and the driver's model leave free
        uint8_t shooters = 0;
        // [sa fork] a person's: knocked off the feet; burning; crouched; cowering; the last swing of a fist or a held weapon (game/sa_net_swing.h): its combo, which move
        // of it, how many there were, modulo 16. Combos 0 to 3 and 15, which no blow has: the last flinch (sa_net_flinch.h)
        enum : uint8_t { Down = 1, Burning = 2, Crouched = 4, Cowers = 8, AllActs = 15 };
        uint8_t acts = 0, combo = 0, move = 0, swings = 0;
        uint16_t packActs() const { return static_cast<uint16_t>((acts & 3) | (combo & 15) << 2 | (move & 7) << 6 | (swings & 15) << 9 | (acts >> 2 & 3) << 13); }
        // false: a bit that means nothing
        bool unpackActs(uint16_t v)
        {
            acts = static_cast<uint8_t>((v & 3) | (v >> 13 & 3) << 2), combo = v >> 2 & 15, move = v >> 6 & 7, swings = v >> 9 & 15;
            return v >> 15 == 0;
        }
        uint16_t health = 0;
        float pos[3] = {}, vel[3] = {}, quat[4] = {0, 0, 0, 1}; // a person's turn is a rotation too
    };
    constexpr size_t kCrowdOneBytes = 38, kCrowdMax = 28;
    struct CrowdPart
    {
        uint8_t from = 0;
        uint32_t time = 0; // ms on the sender's clock
        std::vector<CrowdOne> all;
    };

    struct Message
    {
        Type type = Type::Ping;
        uint32_t token = 0;
        uint32_t nonce = 0, gameVersion = 0; // Hello / Challenge / Welcome / Refuse
        uint64_t cookie = 0;                 // Hello / Challenge
        uint32_t newToken = 0;               // Welcome
        uint8_t playerId = 0, maxPlayers = 0; // Welcome
        Reason reason = Reason::None;        // Refuse / Leave
        uint32_t time = 0;                   // Ping / Pong
        uint8_t players = 0;                 // Ping: a bit each; Here: how many
        char names[kMaxPlayers][kNameBytes] = {}; // Ping; Here: the first
        uint32_t seq = 0;                    // Event / EventAck
        ModEvent event;                      // Event
        uint8_t salt[16] = {};               // Challenge
        uint8_t proof[16] = {};              // Hello / Welcome
        uint8_t who[32] = {};                // Hello
        uint64_t hostId = 0;                 // Challenge
        uint64_t hostNonce = 0;              // Welcome
        bool code = false;                   // Here
        Clock clock;                         // Ping
        uint8_t rules = 0;                   // Ping: Rules
        uint8_t way[kMaxPlayers] = {};       // Ping: see above
        uint8_t lost = 0;                    // Pong: 0..100
        CrowdPart crowd;                     // Crowd
        PlayerState state;                   // State
    };

    // the limits a State must keep to (the map is 6000 m wide; planes may leave it)
    constexpr float kMaxXY = 20000.0f, kMinZ = -1000.0f, kMaxZ = 5000.0f, kMaxSpeed = 400.0f, kPi = 3.14159265f;
    constexpr uint16_t kFirstVehicle = 400, kLastVehicle = 611;
    constexpr uint8_t kLastWeapon = 46;
    constexpr uint8_t kRadioOff = 12, kShows = 128;

    // the datagram length of a type; 0: no such type
    inline size_t messageBytes(Type t)
    {
        switch (t)
        {
        case Type::Hello: return kHelloBytes;
        case Type::Challenge: return kHeaderBytes + 36;
        case Type::Welcome: return kHeaderBytes + 36;
        case Type::Refuse: return kHeaderBytes + 8;
        case Type::Ping: return kHeaderBytes + 8 + kMaxPlayers * kNameBytes + 8 + kMaxPlayers;
        case Type::Pong: return kHeaderBytes + 8;
        case Type::State: return kStateBytes; // [sa fork] and kViewBytes when it `shows`
        case Type::Leave: return kHeaderBytes + 4;
        case Type::Look: return kHelloBytes;
        case Type::Here: return kHeaderBytes + 12 + kNameBytes;
        case Type::Event: return kHeaderBytes + 16; // [sa fork] and 4 for each value
        case Type::EventAck: return kHeaderBytes + 8;
        case Type::Crowd: return kHeaderBytes + 8; // and kCrowdOneBytes for each
        }
        return 0;
    }

    static_assert(kMaxPlayers <= 8, "Ping's players, Session::players(): a bit for each player in one byte");
    static_assert(kHeaderBytes + 8 + kMaxPlayers * kNameBytes + 8 + kMaxPlayers + 24 <= kMaxBytes && kHeaderBytes + 8 + kCrowdMax * kCrowdOneBytes + 24 <= kMaxBytes,
                  "a Ping and a full Crowd, sealed, fit into one datagram");

    inline bool nameLetter(char c)
    {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '.' || c == '_' || c == '-';
    }
    // what a player typed, as a name that may be sent: other letters left out, no blanks at the ends, 15 letters at most; "" is none
    inline std::string playerNameFrom(const std::string &typed)
    {
        std::string n;
        for (char c : typed)
            if (nameLetter(c) && (c != ' ' || (!n.empty() && n.back() != ' ')) && n.size() + 1 < kNameBytes)
                n += c;
        while (!n.empty() && n.back() == ' ')
            n.pop_back();
        return n;
    }
    // a name for somebody who has not typed one; `pick`: any number
    inline std::string randomName(uint32_t pick)
    {
        static const std::string kWords = "pickle tofu biscuit moose waffle gravel noodle badger turnip rocket pebble mango walrus socks pepper falafel "
                                          "goose marble donut cactus otter radish toast panda hammer kebab lizard muffin pigeon sprout teapot wombat ";
        const uint32_t n = static_cast<uint32_t>(std::count(kWords.begin(), kWords.end(), ' '));
        size_t at = 0;
        for (uint32_t skip = pick % n; skip; --skip)
            at = kWords.find(' ', at) + 1;
        return kWords.substr(at, kWords.find(' ', at) - at) + std::to_string(10 + pick / n % 90);
    }
    inline void writeName(char (&to)[kNameBytes], const std::string &name)
    {
        std::memset(to, 0, kNameBytes);
        const std::string n = playerNameFrom(name);
        std::memcpy(to, n.data(), n.size());
    }
    // a name field as it arrived: allowed letters, then zeros to the end (the last byte always is one)
    inline bool validName(const char (&n)[kNameBytes])
    {
        size_t len = 0;
        while (len < kNameBytes && n[len])
            if (!nameLetter(n[len++]))
                return false;
        if (len == kNameBytes)
            return false;
        for (size_t i = len; i < kNameBytes; ++i)
            if (n[i])
                return false;
        return playerNameFrom(n) == n;
    }

    // a finite number in lo..hi (NaN and infinity are neither)
    inline bool inRange(float v, float lo, float hi) { return v >= lo && v <= hi; }

    // every field of a State that the game may act on is in its range
    inline bool validState(const PlayerState &s)
    {
        if (s.id >= kMaxPlayers || (s.flags & ~PlayerState::AllFlags) || s.weapon > kLastWeapon || s.radio > kRadioOff || s.skin >= kFirstVehicle || !inRange(s.heading, -3.2f, 3.2f))
            return false;
        if (!inRange(s.pos[0], -kMaxXY, kMaxXY) || !inRange(s.pos[1], -kMaxXY, kMaxXY) || !inRange(s.pos[2], kMinZ, kMaxZ))
            return false;
        for (float v : s.vel)
            if (!inRange(v, -kMaxSpeed, kMaxSpeed))
                return false;
        // [sa fork] only who drives steers and brakes, and there is no step -8
        if (s.flags >> 12 == 8 || (s.flags & (0xF000 | PlayerState::Braking) && (!(s.flags & PlayerState::InVehicle) || s.seat)))
            return false;
        if (s.flags & PlayerState::Watching && (!(s.flags & PlayerState::Through) || s.flags & (PlayerState::InVehicle | PlayerState::Firing | PlayerState::Aiming)))
            return false;
        if (!inRange(s.aim[0], -3.2f, 3.2f) || !inRange(s.aim[1], -1.6f, 1.6f))
            return false;
        if (s.follows > kMaxPlayers || s.follows == s.id + 1 || s.how & ~PlayerState::AllHow || s.pose() > PlayerState::LastPose)
            return false;
        if (s.how & PlayerState::Upon && (s.flags & PlayerState::InVehicle || s.ride >= kMaxPlayers || s.ride == s.id))
            return false;
        if (s.shows && (!(s.flags & PlayerState::InVehicle) || s.seat || !s.view.valid()))
            return false;
        if (!(s.flags & PlayerState::InVehicle))
            return true;
        if (s.seat && s.ride >= kMaxPlayers)
            return false;
        float len = 0;
        for (float q : s.quat)
        {
            if (!inRange(q, -1.01f, 1.01f))
                return false;
            len += q * q;
        }
        return s.model >= kFirstVehicle && s.model <= kLastVehicle && s.carHealth <= 2000 && s.seat <= 8 && inRange(len, 0.9f, 1.1f);
    }
    // players that exist, and every float is a finite number
    inline bool validEvent(const ModEvent &e)
    {
        if (e.from >= kMaxPlayers || (e.to >= kMaxPlayers && e.to != kToAll) || e.to == e.from || e.count > kMaxEventValues || (e.whole >> e.count))
            return false;
        for (int i = 0; i < kMaxEventValues; ++i)
            if (i >= e.count ? e.value[i] != 0 : !(e.whole >> i & 1) && !std::isfinite(e.real(i)))
                return false;
        return true;
    }

    namespace detail
    {
        inline float leF32(const uint8_t *p)
        {
            const uint32_t bits = sa_util::le32(p);
            float v;
            std::memcpy(&v, &bits, 4);
            return v;
        }
        inline void putQuat(std::vector<uint8_t> &o, const float q[4])
        {
            for (int i = 0; i < 4; ++i)
                sa_util::putLe16(o, static_cast<uint16_t>(static_cast<int16_t>(std::lround(std::fmax(-1.0f, std::fmin(1.0f, q[i])) * 32767.0f))));
        }
        inline void getQuat(const uint8_t *p, float q[4])
        {
            for (int i = 0; i < 4; ++i)
                q[i] = static_cast<float>(static_cast<int16_t>(sa_util::le16(p + 2 * i))) / 32767.0f;
        }
        // [sa fork] the camera of a driver, after everything else of the State: u8 shot, u8 0, i16 off[3] (cm), i16 front[3], i16 up[3] (32000 = 1), u16 fov (hundredths of a degree)
        inline void encodeView(std::vector<uint8_t> &o, const CarView &v)
        {
            const auto put = [&o](float x, float step) { sa_util::putLe16(o, static_cast<uint16_t>(static_cast<int16_t>(std::lround(std::fmax(-32767.0f, std::fmin(32767.0f, x / step)))))); };
            o.push_back(v.shot), o.push_back(0);
            for (float x : v.off)
                put(x, CarView::kOffStep);
            for (float x : v.front)
                put(x, CarView::kUnitStep);
            for (float x : v.up)
                put(x, CarView::kUnitStep);
            put(v.fov, CarView::kFovStep);
        }
        inline void decodeView(const uint8_t *p, CarView &v)
        {
            const auto get = [p](int at, float step) { return static_cast<float>(static_cast<int16_t>(sa_util::le16(p + at))) * step; };
            v.shot = p[0];
            for (int k = 0; k < 3; ++k)
                v.off[k] = get(2 + 2 * k, CarView::kOffStep), v.front[k] = get(8 + 2 * k, CarView::kUnitStep), v.up[k] = get(14 + 2 * k, CarView::kUnitStep);
            v.fov = get(20, CarView::kFovStep);
        }
        // the 70 bytes of a State after the header, and its view
        inline void encodeState(std::vector<uint8_t> &o, const PlayerState &s)
        {
            o.push_back(s.id), o.push_back(s.area), o.push_back(s.weapon), o.push_back(s.seat);
            sa_util::putLe32(o, s.seq);
            sa_util::putLe32(o, s.time);
            sa_util::putLe16(o, s.flags);
            o.push_back(s.health), o.push_back(s.armour);
            for (float v : s.pos)
                sa_util::putLeF32(o, v);
            for (float v : s.vel)
                sa_util::putLeF32(o, v);
            sa_util::putLeF32(o, s.heading);
            if (s.how & PlayerState::Upon)
                sa_util::putLe32(o, s.packOn());
            else
                sa_util::putLe16(o, packModel(s.model, s.extra)), sa_util::putLe16(o, s.carHealth);
            o.push_back(s.colour[0]), o.push_back(s.colour[1]);
            o.push_back(s.ride), o.push_back(static_cast<uint8_t>(s.radio | (s.shows ? kShows : 0)));
            putQuat(o, s.quat); // 16 bits each: 32767 = 1.0
            for (float a : s.aim) // 10000 = 1 radian
                sa_util::putLe16(o, static_cast<uint16_t>(static_cast<int16_t>(std::lround(std::fmax(-3.2f, std::fmin(3.2f, a)) * 10000.0f))));
            sa_util::putLe16(o, s.skin);
            o.push_back(s.taken), o.push_back(s.fullHealth);
            o.push_back(s.follows), o.push_back(s.how);
            if (s.shows)
                encodeView(o, s.view);
        }
        inline void decodeState(const uint8_t *p, PlayerState &s)
        {
            s.id = p[0], s.area = p[1], s.weapon = p[2], s.seat = p[3];
            s.seq = sa_util::le32(p + 4), s.time = sa_util::le32(p + 8), s.flags = sa_util::le16(p + 12);
            s.health = p[14], s.armour = p[15];
            for (int i = 0; i < 3; ++i)
                s.pos[i] = leF32(p + 16 + 4 * i), s.vel[i] = leF32(p + 28 + 4 * i);
            s.heading = leF32(p + 40);
            if (p[69] & PlayerState::Upon)
                s.unpackOn(sa_util::le32(p + 44));
            else
                s.model = unpackModel(sa_util::le16(p + 44), s.extra), s.carHealth = sa_util::le16(p + 46);
            s.colour[0] = p[48], s.colour[1] = p[49], s.ride = p[50], s.radio = p[51] & (kShows - 1), s.shows = (p[51] & kShows) != 0;
            for (int i = 0; i < 2; ++i)
                s.aim[i] = static_cast<float>(static_cast<int16_t>(sa_util::le16(p + 60 + 2 * i))) / 10000.0f;
            getQuat(p + 52, s.quat);
            s.skin = sa_util::le16(p + 64), s.taken = p[66], s.fullHealth = p[67], s.follows = p[68], s.how = p[69];
            if (s.shows)
                decodeView(p + 70, s.view);
        }
        // a Crowd after the header: u8 from, u8 count, u16 0, u32 time, then for each: u16 id, u8 flags, u8 type, u16 model, u16 driver,
        // u8 colours[2] (a person: weapon, target | shots << 4), u16 health, f32 pos[3], i16 vel[3] (50 = 1 m/s), i16 quat[4].
        // [sa fork] In place of the driver a person has packActs(). A car: type | shots << 5 | target's bit 3 << 7, and driver | shooters << 9 | target << 13
        inline void encodeCrowd(std::vector<uint8_t> &o, const CrowdPart &c)
        {
            const size_t n = c.all.size() < kCrowdMax ? c.all.size() : kCrowdMax;
            o.push_back(c.from), o.push_back(static_cast<uint8_t>(n));
            sa_util::putLe16(o, 0);
            sa_util::putLe32(o, c.time);
            for (size_t k = 0; k < n; ++k)
            {
                const CrowdOne &e = c.all[k];
                sa_util::putLe16(o, e.id);
                const bool car = e.flags & CrowdOne::Car;
                o.push_back(e.flags), o.push_back(car ? static_cast<uint8_t>((e.type & 31) | (e.shots & 3) << 5 | (e.target & 8) << 4) : e.type);
                sa_util::putLe16(o, car ? packModel(e.model, e.extra) : e.model), sa_util::putLe16(o, car ? static_cast<uint16_t>((e.driver & 511) | (e.shooters & 15) << 9 | (e.target & 7) << 13) : e.packActs());
                o.push_back(car ? e.colour[0] : e.weapon), o.push_back(car ? e.colour[1] : static_cast<uint8_t>((e.target & 15) | e.shots << 4));
                sa_util::putLe16(o, e.health);
                for (float v : e.pos)
                    sa_util::putLeF32(o, v);
                for (float v : e.vel)
                    sa_util::putLe16(o, static_cast<uint16_t>(static_cast<int16_t>(std::lround(std::fmax(-400.0f, std::fmin(400.0f, v)) * 50.0f))));
                putQuat(o, e.quat);
            }
        }
        // false: something in it is outside its range
        inline bool decodeCrowd(const uint8_t *p, size_t n, CrowdPart &c)
        {
            c.from = p[0];
            const size_t count = p[1];
            if (c.from >= kMaxPlayers || count > kCrowdMax || n != 8 + count * kCrowdOneBytes)
                return false;
            c.time = sa_util::le32(p + 4);
            for (const uint8_t *q = p + 8; q < p + n; q += kCrowdOneBytes)
            {
                CrowdOne e;
                e.id = sa_util::le16(q), e.flags = q[2], e.model = sa_util::le16(q + 4), e.driver = sa_util::le16(q + 6);
                e.type = q[3];
                if (e.flags & CrowdOne::Car)
                {
                    e.colour[0] = q[8], e.colour[1] = q[9], e.model = unpackModel(e.model, e.extra);
                    e.target = static_cast<uint8_t>(e.driver >> 13 | (e.type & 128) >> 4), e.shooters = e.driver >> 9 & 15, e.shots = e.type >> 5 & 3;
                    e.driver &= 511, e.type &= 31;
                }
                else
                {
                    e.weapon = q[8], e.target = q[9] & 15, e.shots = q[9] >> 4;
                    if (!e.unpackActs(std::exchange(e.driver, uint16_t{0})))
                        return false;
                }
                e.health = sa_util::le16(q + 10);
                for (int i = 0; i < 3; ++i)
                    e.pos[i] = leF32(q + 12 + 4 * i), e.vel[i] = static_cast<float>(static_cast<int16_t>(sa_util::le16(q + 24 + 2 * i))) / 50.0f;
                getQuat(q + 30, e.quat);
                const bool car = e.flags & CrowdOne::Car;
                float len = 0;
                for (float v : e.quat)
                    len += v * v;
                constexpr uint8_t kBothWays = CrowdOne::Left | CrowdOne::Right, kDriven = kBothWays | CrowdOne::Braking; // [sa fork]
                if ((e.flags & kBothWays) == kBothWays || (!car && e.flags & kDriven) || !inRange(e.pos[0], -kMaxXY, kMaxXY) || !inRange(e.pos[1], -kMaxXY, kMaxXY) ||
                    !inRange(e.pos[2], kMinZ, kMaxZ) || !inRange(len, 0.9f, 1.1f) || e.health > 2000 || e.driver >= kFirstVehicle || e.type > 31 || e.weapon > kLastWeapon || (e.target > kMaxPlayers && e.target != CrowdOne::kAhead) ||
                    (car ? e.model < kFirstVehicle || e.model > kLastVehicle : e.model == 0 || e.model >= kFirstVehicle))
                    return false;
                for (float v : e.vel)
                    if (!inRange(v, -kMaxSpeed, kMaxSpeed))
                        return false;
                c.all.push_back(e);
            }
            return true;
        }
        // the bytes of an Event after its number
        inline void encodeEvent(std::vector<uint8_t> &o, const ModEvent &e)
        {
            o.push_back(e.from), o.push_back(e.to), o.push_back(e.count), o.push_back(0);
            sa_util::putLe32(o, e.id);
            sa_util::putLe16(o, e.whole);
            sa_util::putLe16(o, 0);
            for (int i = 0; i < std::min<int>(e.count, kMaxEventValues); ++i) // [sa fork] the used ones only
                sa_util::putLe32(o, e.value[i]);
        }
        // false: more values than there can be, or not exactly the bytes they need
        inline bool decodeEvent(const uint8_t *p, size_t n, ModEvent &e)
        {
            e.from = p[0], e.to = p[1], e.count = p[2];
            if (e.count > kMaxEventValues || n != 12 + size_t{4} * e.count)
                return false;
            e.id = sa_util::le32(p + 4), e.whole = sa_util::le16(p + 8);
            for (int i = 0; i < e.count; ++i)
                e.value[i] = sa_util::le32(p + 12 + 4 * i);
            return true;
        }
    }

    // the datagram of `m`
    inline std::vector<uint8_t> encodeMessage(const Message &m)
    {
        std::vector<uint8_t> o;
        o.reserve(kMaxBytes);
        sa_util::putLe32(o, kMagic);
        sa_util::putLe16(o, kProtocol);
        o.push_back(static_cast<uint8_t>(m.type)), o.push_back(0);
        sa_util::putLe32(o, m.token);
        switch (m.type)
        {
        case Type::Hello:
            sa_util::putLe32(o, m.nonce), sa_util::putLe32(o, m.gameVersion), sa_util::putLe64(o, m.cookie);
            o.insert(o.end(), m.proof, m.proof + 16), o.insert(o.end(), m.who, m.who + 32);
            break;
        case Type::Challenge: sa_util::putLe32(o, m.nonce), sa_util::putLe64(o, m.cookie), o.insert(o.end(), m.salt, m.salt + 16), sa_util::putLe64(o, m.hostId); break;
        case Type::Welcome:
            sa_util::putLe32(o, m.nonce), sa_util::putLe32(o, m.newToken);
            o.push_back(m.playerId), o.push_back(m.maxPlayers), o.push_back(0), o.push_back(0);
            sa_util::putLe64(o, m.hostNonce), o.insert(o.end(), m.proof, m.proof + 16);
            break;
        case Type::Refuse:
            sa_util::putLe32(o, m.nonce);
            o.push_back(static_cast<uint8_t>(m.reason));
            break;
        case Type::Ping:
            sa_util::putLe32(o, m.time);
            o.push_back(m.players), o.push_back(0), o.push_back(0), o.push_back(0);
            for (const char(&n)[kNameBytes] : m.names)
                o.insert(o.end(), n, n + kNameBytes);
            for (uint8_t v : {m.clock.set, m.clock.hour, m.clock.minute, m.clock.weather, m.clock.nextWeather, m.rules, uint8_t{0}, uint8_t{0}})
                o.push_back(v);
            o.insert(o.end(), m.way, m.way + kMaxPlayers);
            break;
        case Type::Pong: sa_util::putLe32(o, m.time), o.push_back(m.lost); break;
        case Type::State: detail::encodeState(o, m.state); return o; // [sa fork] with its view
        case Type::Leave: o.push_back(static_cast<uint8_t>(m.reason)); break;
        case Type::Look: sa_util::putLe32(o, m.nonce); break;
        case Type::Here:
            sa_util::putLe32(o, m.nonce), sa_util::putLe32(o, m.gameVersion);
            o.push_back(m.players), o.push_back(m.maxPlayers), o.push_back(m.code ? 1 : 0), o.push_back(0);
            o.insert(o.end(), m.names[0], m.names[0] + kNameBytes);
            break;
        case Type::Event: sa_util::putLe32(o, m.seq), detail::encodeEvent(o, m.event); return o;
        case Type::EventAck: sa_util::putLe32(o, m.seq); break;
        case Type::Crowd: detail::encodeCrowd(o, m.crowd); return o;
        }
        o.resize(messageBytes(m.type), 0);
        return o;
    }

    enum class Decoded { Ok, Bad, OtherProtocol }; // OtherProtocol: a Hello of another kProtocol (the host answers with a Refuse)

    // the message in `n` bytes at `p`; `out` is only complete when the answer is Ok (OtherProtocol: type and nonce)
    inline Decoded decodeMessage(const uint8_t *p, size_t n, Message &out)
    {
        out = Message{};
        if (!p || n < kHeaderBytes || n > kMaxBytes || sa_util::le32(p) != kMagic)
            return Decoded::Bad;
        out.type = static_cast<Type>(p[6]);
        out.token = sa_util::le32(p + 8);
        const uint8_t *b = p + kHeaderBytes;
        if (sa_util::le16(p + 4) != kProtocol)
        {
            // every version's Hello and Refuse start the same way, so the two sides can say why they do not fit
            if ((out.type != Type::Hello && out.type != Type::Refuse) || n < kHeaderBytes + 4)
                return Decoded::Bad;
            out.nonce = sa_util::le32(b);
            return Decoded::OtherProtocol;
        }
        if (messageBytes(out.type) == 0 || (out.type == Type::Crowd || out.type == Type::Event || out.type == Type::State ? n < messageBytes(out.type) : n != messageBytes(out.type)))
            return Decoded::Bad;
        auto reason = [&](uint8_t v) {
            out.reason = static_cast<Reason>(v);
            return v < static_cast<uint8_t>(Reason::Count) ? Decoded::Ok : Decoded::Bad;
        };
        switch (out.type)
        {
        case Type::Hello: out.nonce = sa_util::le32(b), out.gameVersion = sa_util::le32(b + 4), out.cookie = sa_util::le64(b + 8), std::memcpy(out.proof, b + 16, 16), std::memcpy(out.who, b + 32, 32); break;
        case Type::Challenge: out.nonce = sa_util::le32(b), out.cookie = sa_util::le64(b + 4), std::memcpy(out.salt, b + 12, 16), out.hostId = sa_util::le64(b + 28); break;
        case Type::Welcome:
            out.nonce = sa_util::le32(b), out.newToken = sa_util::le32(b + 4), out.playerId = b[8], out.maxPlayers = b[9];
            out.hostNonce = sa_util::le64(b + 12), std::memcpy(out.proof, b + 20, 16);
            if (!out.newToken || out.playerId == 0 || out.playerId >= kMaxPlayers || out.maxPlayers > kMaxPlayers)
                return Decoded::Bad;
            break;
        case Type::Refuse: out.nonce = sa_util::le32(b); return reason(b[4]);
        case Type::Ping:
            out.time = sa_util::le32(b), out.players = b[4];
            for (int i = 0; i < kMaxPlayers; ++i)
            {
                std::memcpy(out.names[i], b + 8 + kNameBytes * static_cast<size_t>(i), kNameBytes);
                if (!validName(out.names[i]))
                    return Decoded::Bad;
            }
            {
                const uint8_t *c = b + 8 + kMaxPlayers * kNameBytes;
                out.clock = {c[0], c[1], c[2], c[3], c[4]};
                out.rules = c[5];
                std::memcpy(out.way, c + 8, kMaxPlayers);
                if (c[5] & ~AllRules || c[0] > 1 || c[1] > 23 || c[2] > 59 || c[3] > kLastWeather || c[4] > kLastWeather)
                    return Decoded::Bad;
            }
            break;
        case Type::Pong:
            out.time = sa_util::le32(b), out.lost = b[4];
            if (out.lost > 100)
                return Decoded::Bad;
            break;
        case Type::State:
            if (n != kStateBytes + (b[51] & kShows ? kViewBytes : 0))
                return Decoded::Bad;
            detail::decodeState(b, out.state);
            return validState(out.state) ? Decoded::Ok : Decoded::Bad;
        case Type::Leave: return reason(b[0]);
        case Type::Look: out.nonce = sa_util::le32(b); break;
        case Type::Here:
            out.nonce = sa_util::le32(b), out.gameVersion = sa_util::le32(b + 4), out.players = b[8], out.maxPlayers = b[9];
            out.code = b[10] != 0;
            std::memcpy(out.names[0], b + 12, kNameBytes);
            if (out.players > kMaxPlayers || out.maxPlayers > kMaxPlayers || !validName(out.names[0]))
                return Decoded::Bad;
            break;
        case Type::Event:
            out.seq = sa_util::le32(b);
            return detail::decodeEvent(b + 4, n - kHeaderBytes - 4, out.event) && validEvent(out.event) ? Decoded::Ok : Decoded::Bad;
        case Type::EventAck: out.seq = sa_util::le32(b); break;
        case Type::Crowd: return detail::decodeCrowd(b, n - kHeaderBytes, out.crowd) ? Decoded::Ok : Decoded::Bad;
        }
        return Decoded::Ok;
    }
}

// [sa] Online co-op over UDP: see sa_net.h.
#include "game/sa_net.h"
#include "game/sa_addr.h"
#include "game/sa_coopmods.h"
#include "game/sa_coopstory.h"
#include "game/sa_coopprofile.h"
#include "game/sa_emotes.h"
#include "game/sa_networld.h"
#include "game/sa_portmap.h"
#include "game/sa_puppet.h"
#include "game/sa_trainer.h"
#include "game/sa_trashtalk.h"
#include "game/sa_wingman.h"

#include "runtime/ps2_control.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using socket_t = SOCKET;
static void closeSocket(socket_t s) { closesocket(s); }
static bool setNonBlocking(socket_t s)
{
    u_long on = 1;
    return ioctlsocket(s, FIONBIO, &on) == 0;
}
static const socket_t kNoSocket = INVALID_SOCKET;
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using socket_t = int;
static void closeSocket(socket_t s) { close(s); }
static bool setNonBlocking(socket_t s) { return fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK) == 0; }
static const socket_t kNoSocket = -1;
#endif

namespace gtasa::net
{
    namespace
    {
        using puppet::kClothesDescSize;
        using Clock = std::chrono::steady_clock;

        constexpr uint32_t kMagic = 0x4F435341u; // "ASCO"
        constexpr uint32_t kRadioSettingsSize = 0x38; // the game radio's settings (see "car radio")
        std::atomic<int> g_radioLead{250};             // ms added to the play time asked for: the radio starts it about this late (net radiolead)
        // 2: cars, 3: the shared world, 4: everyone's world, hits, 5: car radio, 6: 8 seats (was 10), 7: the car's sample age, ping
        constexpr uint8_t kVersion = 7;
        constexpr int kMaxPlayers = 8;           // the host is player 0 (was 10 before protocol v6)
        constexpr uint16_t kDefaultPort = 7780;
        constexpr int kTickMs = 33;
        constexpr int kLookEveryMs = 1000, kHelloEveryMs = 1000, kTimeoutMs = 10000;

        enum Type : uint8_t
        {
            kHello = 1,   // client -> host: wants a seat
            kWelcome = 2, // host -> client: its player id
            kState = 3,   // a player's state (relayed by the host)
            kLook = 4,    // a player's look (relayed by the host)
            kBye = 5,     // leaving (client -> host) or the host closing (host -> clients)
            kFull = 6,    // host -> client: no seat left
            kDiscover = 7, // client -> the local network (broadcast): is a game hosted here?
            kHere = 8,     // host -> client: yes; the body is the host's join code (12 bytes, may be empty)
            kCar = 9,      // a player's vehicle while in one (relayed by the host)
            kWorld = 10,   // a game's own people and cars near it (u8 count, then networld::Rec each; relayed by the host)
            kHit = 11,     // what a game did to a copy, for the owner (networld::Hit; the host forwards it to the owner)
            // [sa] CJ Trash Talk (sa_trashtalk.h): a joiner's taunt for the host, the host's taunts and status for everyone. New in
            // 0.4 without a version change: a game that does not know it drops it (the host does not relay unknown types), and the
            // host sends it only while its Trash Talk mod is on.
            kTalk = 12,
            // [sa] what a player holds: the weapon in their hand and their phone (GearMsg, relayed by the host). New without a
            // version change: a game that does not know it drops it (an older host does not relay it), and its puppets hold
            // nothing, as before.
            kGear = 19,
        };

#pragma pack(push, 1)
        struct Header
        {
            uint32_t magic;
            uint8_t version, type, id, reserved;
        };
        struct StateMsg
        {
            Header h; // [sa] h.reserved: the sender's interior (CGame::currArea, 0: outside); older games send 0
            uint32_t seq;
            float x, y, z, cam, health; // health: the player's own (CPed +0x580); its puppets show it
            int16_t lx, ly, rx, ry;
            uint16_t buttons;
            uint8_t inVehicle;
            uint8_t armour; // the player's armour (CPed +0x588, 0..255); was a reserved 0 before health sync: same size since v5
            uint32_t lookVersion;
        };
        static_assert(sizeof(StateMsg) == 48, "StateMsg is on the wire: its size is part of the protocol (v5 and v6)");
        struct CarMsg
        {
            Header h;
            uint32_t seq;
            int16_t model;
            uint8_t colours[4];
            uint8_t driver;   // 1: driving; 0: a passenger of driverId's car
            int8_t driverId;  // passenger: the player driving (-1: someone not playing)
            uint8_t radioValid; // driver: radio holds the radio's active settings
            uint8_t reserved;
            float rot[9], pos[3], move[3], turn[3], health;
            uint8_t radio[kRadioSettingsSize]; // the driver's radio: what plays and where (see "car radio")
            // [v7] ms between the sender's game sampling this state and the send, plus (a joiner) half its round trip to the
            // host: with the receiver's own half (a joiner) it dates the state on the receiver's clock. The network sends
            // every 33 ms whatever the frame rate, so the same sample can go out twice, older the second time.
            uint16_t ageMs;
            uint16_t reserved2;
        };
        struct GearMsg
        {
            Header h;
            uint32_t seq;
            uint8_t weapon; // the weapon type in their hand (0: fists)
            uint8_t flags;  // kGearPhone: their phone is out
            uint16_t reserved;
        };
        static_assert(sizeof(GearMsg) == 16, "GearMsg is on the wire");
        constexpr uint8_t kGearPhone = 1;
        constexpr int kGearEveryMs = 500; // sent when it changes, and this often anyway (UDP drops some)
        // [sa] a driver's visible car damage (puppet::NetCar: tyres, doors, lights, panels), type kCarDamage five times a second while
        // it drives a car that has any (automobiles). New without a version change: an older game drops it, and its copies of the
        // others' cars stay undamaged as before.
        struct DamageMsg
        {
            Header h;
            uint32_t seq;      // the state's seq it went with (diagnostics)
            int16_t model;     // the car it is for
            uint8_t wheels[4], doors[6];
            uint32_t lights, panels;
        };
        static_assert(sizeof(DamageMsg) == 32, "DamageMsg is on the wire");
        struct LookMsg
        {
            Header h;
            uint32_t lookVersion;
            uint8_t character, reserved[3];
            uint8_t clothes[kClothesDescSize];
        };
#pragma pack(pop)

        // a player seen over the network (not this machine's)
        struct Remote
        {
            bool active = false;
            Clock::time_point heard;
            StateMsg state{};
            bool hasState = false;
            LookMsg look{};
            bool hasLook = false;
            CarMsg car{};
            bool hasCar = false;
            GearMsg gear{};
            bool hasGear = false;
            Clock::time_point carHeard;
            DamageMsg damage{};       // [sa] its car's damage (hasDamage: heard in the last 2 s)
            bool hasDamage = false;
            Clock::time_point damageHeard;
            Clock::time_point carAt;  // when the car state was the sender's, on this machine's clock (ageMs and the delay)
            uint32_t lookApplied = 0;
            int puppet = -1;          // puppet index once spawned
            bool spawning = false;
            sockaddr_in addr{};       // host only: the client's address
            uint32_t states = 0, looks = 0;
        };

        std::mutex g_mu;
        std::atomic<bool> g_run{false};
        std::thread g_thread;
        socket_t g_sock = kNoSocket;
        bool g_host = false;
        int g_myId = -1;             // client: -1 until welcomed
        sockaddr_in g_hostAddr{};
        uint16_t g_port = 0;
        Remote g_remotes[kMaxPlayers];
        uint32_t g_sent = 0, g_received = 0, g_relayed = 0, g_bad = 0;
        std::string g_status = "off";
        std::string g_code;          // host: the join code once the router opened the port
        std::string g_note;          // one sentence for the player about the connection
        std::string g_wantCode;      // client: the code being joined ("" with g_lan: any game on the local network)
        bool g_lan = false, g_hostKnown = false;
        std::atomic<uint32_t> g_mapGen{0};
        // [v7] a joiner's round trip to the host (ping / pong every kPingEveryMs), smoothed; -1 before the first answer.
        // Half of it is the delay a joiner adds to a sample's age (see CarMsg::ageMs). The host's own is 0.
        constexpr int kPingEveryMs = 500;
        int g_rttMs = -1;
        int halfRttMs() { return g_host || g_rttMs < 0 ? 0 : g_rttMs / 2; }

        // join codes: the host's public IPv4 address and port, 48 bits, as 10 letters of an alphabet without 0 O 1 I,
        // shown as XXXXX-XXXXX. Nothing to look up anywhere: the code is the address.
        const char kAlphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
        std::string encodeCode(uint32_t ipHostOrder, uint16_t port)
        {
            uint64_t v = ((uint64_t)ipHostOrder << 16) | port;
            std::string out(10, 'A');
            for (int i = 9; i >= 0; --i)
                out[(size_t)i] = kAlphabet[v & 31u], v >>= 5;
            return out.substr(0, 5) + "-" + out.substr(5);
        }
        // tolerant of case, spaces and dashes, and of 0 / O and 1 / I / L mix-ups
        bool decodeCode(const std::string &in, uint32_t &ip, uint16_t &port, std::string *norm = nullptr)
        {
            uint64_t v = 0;
            int n = 0;
            std::string clean;
            for (char c : in)
            {
                if (c == '-' || c == ' ' || c == '\t')
                    continue;
                if (c >= 'a' && c <= 'z')
                    c = (char)(c - 32);
                if (c == '0' || c == 'O')
                    c = 'Q';
                if (c == '1' || c == 'I')
                    c = 'L';
                const char *at = std::strchr(kAlphabet, c);
                if (!at || !c)
                    return false;
                v = (v << 5) | (uint64_t)(at - kAlphabet);
                clean += c;
                ++n;
            }
            if (n != 10)
                return false;
            ip = (uint32_t)(v >> 16), port = (uint16_t)(v & 0xFFFF);
            if (norm)
                *norm = clean.substr(0, 5) + "-" + clean.substr(5);
            return ip != 0 && port != 0;
        }

        uint32_t fnv(const uint8_t *p, size_t n, uint32_t h = 2166136261u)
        {
            for (size_t i = 0; i < n; ++i)
                h = (h ^ p[i]) * 16777619u;
            return h;
        }
        Header header(Type t, int id) { return Header{kMagic, kVersion, t, (uint8_t)id, 0}; }
        bool sameAddr(const sockaddr_in &a, const sockaddr_in &b) { return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port; }
        void sendTo(const void *data, size_t n, const sockaddr_in &to)
        {
            if (sendto(g_sock, (const char *)data, (int)n, 0, (const sockaddr *)&to, sizeof to) == (int)n)
                ++g_sent;
        }

        // the local look, versioned by its content; fat / muscle counted in steps of 25 so slow stat drift does not rebuild
        // the others' puppets every second
        uint32_t lookVersion(const puppet::LocalState &s)
        {
            uint8_t c[kClothesDescSize];
            std::memcpy(c, s.clothes, kClothesDescSize);
            float fm[2];
            std::memcpy(fm, c + 0x70, 8);
            const int32_t q[2] = {(int32_t)(fm[0] / 25.0f), (int32_t)(fm[1] / 25.0f)};
            std::memcpy(c + 0x70, q, 8);
            return fnv(c, kClothesDescSize, fnv((const uint8_t *)&s.character, sizeof s.character)) | 1u;
        }

        // [coop] car radio: every passenger hears what the driver hears: the same station, the same song, at the same point.
        // The game's radio (CAERadioTrackManager, 0x881940) keeps the settings it plays (active, +0xBC) and the ones a tune
        // asks for (requested, +0x84), 0x38 bytes each: the queue of 5 track ids, the current and previous track, the play
        // time in the current track (ms), its length, flags, the station, the bass setting and the track types. A tune
        // (StartRadio 0x564FC0: this, station, bass, 0) fills the requested settings with a queue it picks and a random
        // start point; the radio then starts them. The driver's game sends its active settings with the car; a passenger's
        // game whose station, track or play time (more than 1.5 s off) differs runs StartRadio itself and then replaces
        // the requested settings with the driver's, the play time moved on by the time since they were read. The queue
        // comes along, so the next songs match too. StartRadio ignores a tune to the station already playing, so the
        // active station is cleared for that call. Guest RAM is read and written on the game thread (a frame callback
        // and a guest call).
        constexpr uint32_t kRadio = 0x881940;           // CAERadioTrackManager (the one instance)
        constexpr uint32_t kFnStartRadio = 0x564FC0;    // (this, int8 station, int8 bass, 0)
        constexpr uint32_t kRadioRequested = 0x84, kRadioActive = 0xBC;
        constexpr uint32_t kSetCurrent = 0x14, kSetPlayTime = 0x1C, kSetStation = 0x25, kSetBass = 0x26;
        constexpr int kRadioSlackMs = 1000;             // closer than this: left alone (a restart is a hiccup)
        constexpr int kRadioTriesPerTrack = 4;          // restarts for one song of the driver's; then it is left as it is
        constexpr int kRadioRetryMs = 3000;             // after a restart: the radio needs this long to start the track

        // [sa] The game takes a puppet for a player (it is a CPlayerPed), so a puppet getting into or out of a car runs the game's
        // "the player got in / out" radio code: this machine's one radio started for a car its CJ is not in, or retuned or stopped
        // while CJ drove. Online, three rules keep the radio to the car CJ sits in: on foot (more than 1.5 s, no menu) the radio is
        // stopped; driving, a change right after a puppet got in or out (puppet::lastCarChange) is put back the way a passenger
        // follows the driver; a passenger in another player's car follows the driver and cannot change the station (padFilter).
        constexpr uint32_t kAudioEngine = 0x889C80;     // AudioEngine (CAudioEngine), the first argument of the calls below
        constexpr uint32_t kFnRadioIsOn = 0x580F80;     // (AudioEngine) -> bool: the radio plays (0x5943D0 asks it before a tune)
        constexpr uint32_t kFnRadioStop = 0x580EF0;     // (AudioEngine, settings 0, during pause 0): stop the radio
        constexpr int kOnFootStopMs = 1500, kOwnGuardMs = 2500;
        std::atomic<bool> g_radioOnline{false};          // network thread: online with at least one other player
        std::atomic<bool> g_radioLocked{false};          // network thread: CJ is a passenger in another player's car (padFilter)
        std::atomic<int> g_radioStops{0}, g_radioRestores{0}; // diagnostics
        Clock::time_point g_onFootSince{}, g_radioCheckAt{}; // game thread
        uint8_t g_radioOwn[kRadioSettingsSize] = {};     // game thread: CJ's own radio while he drives, read before any puppet got in / out
        Clock::time_point g_radioOwnRead{};
        bool g_radioOwnValid = false;
        int32_t g_radioLastTime = 0;                     // game thread: the play time last frame (it moves on while a song plays)
        Clock::time_point g_radioMoved{};

        struct RadioFollow
        {
            bool on = false;
            uint8_t set[kRadioSettingsSize] = {};
            Clock::time_point read;                     // when the driver's game read them, on this machine's clock (Remote::carAt)
        };
        std::mutex g_radioMu;
        RadioFollow g_radioFollow;                      // a passenger: the driver's settings (g_radioMu)
        uint8_t g_radioMine[kRadioSettingsSize] = {};   // this game's active settings, read each frame (g_radioMu)
        bool g_radioMineValid = false;
        std::atomic<bool> g_radioBusy{false};
        Clock::time_point g_radioRestart{};             // game thread
        std::atomic<int> g_radioSets{0};                // diagnostics: restarts to follow the driver
        std::atomic<int> g_radioOff{0};                 // diagnostics: last difference in ms when checked
        bool g_radioLearn = false;                      // game thread: the first check after a restart corrects the lead
        int64_t g_radioTriesFor = -1;                   // game thread: the driver's station and song the tries are for
        int g_radioTries = 0;

        int32_t setI32(const uint8_t *set, uint32_t off) { int32_t v; std::memcpy(&v, set + off, 4); return v; }

        void radioFrame()
        {
            uint8_t *rd = trainer::guestRam();
            if (!rd)
                return;
            uint8_t mine[kRadioSettingsSize];
            std::memcpy(mine, rd + kRadio + kRadioActive, kRadioSettingsSize);
            RadioFollow f;
            {
                std::lock_guard<std::mutex> lock(g_radioMu);
                std::memcpy(g_radioMine, mine, kRadioSettingsSize), g_radioMineValid = true;
                f = g_radioFollow;
            }
            const Clock::time_point now = Clock::now();
            if (setI32(mine, kSetPlayTime) != g_radioLastTime)
                g_radioLastTime = setI32(mine, kSetPlayTime), g_radioMoved = now;
            const bool playing = now - g_radioMoved < std::chrono::milliseconds(600);
            // [sa] the radio belongs to the car CJ is in (see kAudioEngine above); offline, or alone, the game's own way
            puppet::LocalState me;
            const bool online = g_radioOnline.load() && puppet::localState(me) && me.valid;
            const bool menu = rd[::gtasa::addr::kMenuActive] != 0;
            if (online && !me.inVehicle && !menu)
            {
                if (g_onFootSince == Clock::time_point{})
                    g_onFootSince = now;
                if (now - g_onFootSince > std::chrono::milliseconds(kOnFootStopMs) && now >= g_radioCheckAt && !g_radioBusy.load())
                {
                    g_radioCheckAt = now + std::chrono::milliseconds(1000);
                    trainer::postGuest([](uint32_t, uint32_t v0, int stage) {
                        trainer::GuestStep gs;
                        if (stage == 0)
                        {
                            gs.done = false, gs.addr = kFnRadioIsOn, gs.a[0] = kAudioEngine;
                            return gs;
                        }
                        if (stage == 1 && (v0 & 0xFFu))
                        {
                            g_radioStops.fetch_add(1);
                            gs.done = false, gs.addr = kFnRadioStop, gs.a[0] = kAudioEngine, gs.a[1] = 0, gs.a[2] = 0;
                            return gs;
                        }
                        return gs;
                    });
                }
            }
            else
                g_onFootSince = {};
            if (online && me.inVehicle && me.car.driver && !f.on)
            {
                // driving: CJ's own radio, read while no puppet got in or out; put back when one did and it changed since
                const bool guard = now - puppet::lastCarChange() < std::chrono::milliseconds(kOwnGuardMs);
                if (!guard)
                {
                    std::memcpy(g_radioOwn, mine, kRadioSettingsSize), g_radioOwnRead = now;
                    g_radioOwnValid = playing && mine[kSetStation] != 0xFF;
                }
                else if (g_radioOwnValid && (mine[kSetStation] != g_radioOwn[kSetStation] || !playing))
                {
                    f.on = true, f.read = g_radioOwnRead;
                    std::memcpy(f.set, g_radioOwn, kRadioSettingsSize);
                    if (!g_radioBusy.load() && now - g_radioRestart >= std::chrono::milliseconds(kRadioRetryMs))
                        g_radioRestores.fetch_add(1);
                }
            }
            else
                g_radioOwnValid = false;
            if (!f.on || g_radioBusy.load() || now - g_radioRestart < std::chrono::milliseconds(kRadioRetryMs))
                return;
            const int32_t age = (int32_t)std::chrono::duration_cast<std::chrono::milliseconds>(now - f.read).count();
            const int32_t want = setI32(f.set, kSetPlayTime) + age, have = setI32(mine, kSetPlayTime);
            const bool sameTrack = mine[kSetStation] == f.set[kSetStation] && setI32(mine, kSetCurrent) == setI32(f.set, kSetCurrent);
            g_radioOff.store(sameTrack ? have - want : 999999);
            if (sameTrack && have < 0)
                return; // the track has not started yet
            // The radio starts a track some time after it is asked to (the stream is read from the disc: 0.2 to 1.5 s seen);
            // the first check after a restart says how late it was, and the next restart asks further on by
            // (half of it, and not from a reading over 3 s off: the stream may still have been settling)
            if (sameTrack && g_radioLearn && std::abs(have - want) < 3000)
                g_radioLead.store(std::clamp(g_radioLead.load() - (have - want) / 2, 0, 4000));
            g_radioLearn = false;
            if (sameTrack && std::abs(have - want) <= kRadioSlackMs)
                return;
            const int64_t song = ((int64_t)f.set[kSetStation] << 32) | (uint32_t)setI32(f.set, kSetCurrent);
            if (song != g_radioTriesFor)
                g_radioTriesFor = song, g_radioTries = 0;
            if (sameTrack && g_radioTries >= kRadioTriesPerTrack)
                return; // the same song, a little off: better than another hiccup
            ++g_radioTries;
            g_radioRestart = now, g_radioLearn = true;
            g_radioBusy.store(true);
            const bool queued = trainer::postGuest([f](uint32_t, uint32_t, int stage) {
                trainer::GuestStep gs;
                uint8_t *rd = trainer::guestRam();
                if (stage == 0)
                {
                    const int8_t station = (int8_t)f.set[kSetStation], bass = (int8_t)rd[kRadio + kRadioActive + kSetBass];
                    rd[kRadio + kRadioActive + kSetStation] = 0xFF; // else a tune to the station playing is ignored
                    gs.done = false, gs.addr = kFnStartRadio;
                    gs.a[0] = kRadio, gs.a[1] = (uint32_t)(int32_t)station, gs.a[2] = (uint32_t)(int32_t)bass, gs.a[3] = 0;
                    return gs;
                }
                uint8_t set[kRadioSettingsSize];
                std::memcpy(set, f.set, kRadioSettingsSize);
                const int32_t age = (int32_t)std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - f.read).count();
                const int32_t t = setI32(f.set, kSetPlayTime) + age + g_radioLead.load();
                std::memcpy(set + kSetPlayTime, &t, 4);
                std::memcpy(rd + kRadio + kRadioRequested, set, kRadioSettingsSize);
                g_radioSets.fetch_add(1);
                g_radioBusy.store(false);
                return gs;
            });
            if (!queued)
                g_radioBusy.store(false);
        }

        // network thread: me a passenger of a car a puppet drives: follow that player's radio
        void followRadio(const puppet::LocalState &me, Clock::time_point now)
        {
            RadioFollow f;
            if (me.inVehicle && !me.car.driver && me.car.driverPuppet >= 0)
                for (int id = 0; id < kMaxPlayers; ++id)
                {
                    const Remote &r = g_remotes[id];
                    if (id != g_myId && r.active && r.puppet == me.car.driverPuppet && r.hasCar && r.car.driver && r.car.radioValid
                        && now - r.carHeard < std::chrono::seconds(2))
                    {
                        f.on = true, f.read = r.carAt; // when the driver's game read them, not when they got here
                        std::memcpy(f.set, r.car.radio, kRadioSettingsSize);
                        break;
                    }
                }
            // [sa] only the driver changes the station: a passenger of another player's car (not a story ride) has its radio buttons held
            g_radioLocked.store(me.inVehicle && !me.car.driver && me.car.driverPuppet >= 0);
            bool others = false;
            for (int id = 0; id < kMaxPlayers; ++id)
                others |= id != g_myId && g_remotes[id].active;
            g_radioOnline.store(others);
            std::lock_guard<std::mutex> lock(g_radioMu);
            g_radioFollow = f;
        }

        // network thread: the driver's own settings for the car message (false: not read yet)
        bool myRadio(uint8_t out[kRadioSettingsSize])
        {
            std::lock_guard<std::mutex> lock(g_radioMu);
            if (g_radioMineValid)
                std::memcpy(out, g_radioMine, kRadioSettingsSize);
            return g_radioMineValid;
        }

        // apply what is known about each remote player to its puppet (called from the network thread; the puppet functions
        // queue game-thread work themselves)
        void applyRemotes()
        {
            puppet::setRespawnSlot(g_myId); // [sa] the step aside at the hospital (sa_puppet.h)
            for (int id = 0; id < kMaxPlayers; ++id)
            {
                Remote &r = g_remotes[id];
                // [sa] the green blip: while its player is in the game
                if (r.puppet >= 0)
                {
                    const bool here = r.active && r.hasState && id != g_myId;
                    puppet::setBlip(r.puppet, here);
                    if (!here && !r.active)
                        puppet::setGear(r.puppet, 0, false); // left: it stands there empty-handed
                }
                if (!r.active || !r.hasState || id == g_myId)
                    continue;
                const bool stale = Clock::now() - r.heard > std::chrono::milliseconds(1000);
                if (r.puppet < 0)
                {
                    if (!r.spawning)
                    {
                        r.spawning = true;
                        const int pid = id;
                        puppet::spawnAt(r.state.x, r.state.y, r.state.z + 0.5f, [pid](int index) {
                            std::lock_guard<std::mutex> lock(g_mu);
                            g_remotes[pid].spawning = false;
                            g_remotes[pid].puppet = index;
                        });
                    }
                    continue;
                }
                puppet::NetInput in;
                if (!stale)
                {
                    in.lx = r.state.lx, in.ly = r.state.ly, in.rx = r.state.rx, in.ry = r.state.ry;
                    in.buttons = r.state.buttons;
                }
                in.cam = r.state.cam;
                puppet::setInput(r.puppet, in);
                // a passenger whose driver is no player (a story mission's ride, an AI ped's car): seated in that car when this game
                // has one there (the shared world's copy, the mission's own), else its puppet follows on foot instead of standing
                // where it got in (GSC-14e)
                const bool aiRide = r.state.inVehicle && r.hasCar && r.car.driver == 0 &&
                                    !(r.car.driverId == g_myId || (r.car.driverId >= 0 && r.car.driverId < kMaxPlayers && g_remotes[r.car.driverId].active && g_remotes[r.car.driverId].puppet >= 0));
                puppet::setArea(r.puppet, r.state.h.reserved); // [sa] the interior it is in (StateMsg's header byte; 0 from older games)
                if (!r.state.inVehicle || aiRide)
                    puppet::setTarget(r.puppet, r.state.x, r.state.y, r.state.z);
                puppet::setHealth(r.puppet, r.state.health, (float)r.state.armour);
                if (r.state.inVehicle && r.hasCar && (int32_t)(r.state.seq - r.car.seq) <= 5)
                {
                    puppet::NetCar c;
                    c.model = r.car.model;
                    std::memcpy(c.colours, r.car.colours, 4);
                    c.driver = r.car.driver != 0;
                    std::memcpy(c.rot, r.car.rot, sizeof c.rot);
                    std::memcpy(c.pos, r.car.pos, sizeof c.pos);
                    std::memcpy(c.move, r.car.move, sizeof c.move);
                    std::memcpy(c.turn, r.car.turn, sizeof c.turn);
                    c.health = r.car.health;
                    c.at = r.carAt;
                    if (r.hasDamage && r.damage.model == r.car.model && Clock::now() - r.damageHeard < std::chrono::seconds(2))
                    {
                        c.hasDamage = true;
                        std::memcpy(c.wheels, r.damage.wheels, 4);
                        std::memcpy(c.doors, r.damage.doors, 6);
                        c.lights = r.damage.lights, c.panels = r.damage.panels;
                    }
                    const int d = r.car.driverId;
                    const bool mine = !c.driver && d == g_myId;
                    const int dp = !c.driver && d >= 0 && d < kMaxPlayers && d != g_myId ? g_remotes[d].puppet : -1;
                    // [sa] a story ride (aiRide) too: seated in that car where this game has it, else on foot (puppet.cpp board)
                    if (c.driver || mine || dp >= 0 || aiRide)
                        puppet::setCar(r.puppet, &c, mine, dp);
                }
                else if (!r.state.inVehicle || aiRide)
                    puppet::setCar(r.puppet, nullptr);
                if (r.hasLook && r.look.lookVersion != r.lookApplied && !r.state.inVehicle)
                    if (puppet::setLook(r.puppet, r.look.clothes, r.look.character))
                        r.lookApplied = r.look.lookVersion;
                if (r.hasGear) // [sa] an older game sends none: its puppet holds nothing, as before
                    puppet::setGear(r.puppet, r.gear.weapon, (r.gear.flags & kGearPhone) != 0 && r.state.health > 0.0f);
            }
        }

        // [sa] Emotes NPCs react to (sa_emotes.h): co-op message type 13, new without a version change (a game that does not know it
        // drops it; the host relays it only while its own mod is on). g_mu held.
        constexpr uint8_t kEmoteType = 13;
        // [sa] the bodies of a mod's message type from this game: a joiner sends them to the host, the host to every joiner (g_mu held)
        void sendBodies(uint8_t type, const std::vector<std::vector<uint8_t>> &bodies)
        {
            uint8_t pkt[512];
            const Header eh = header((Type)type, g_myId < 0 ? 0 : g_myId);
            std::memcpy(pkt, &eh, sizeof eh);
            for (const std::vector<uint8_t> &p : bodies)
            {
                if (p.size() > sizeof pkt - sizeof eh)
                    continue;
                std::memcpy(pkt + sizeof eh, p.data(), p.size());
                if (!g_host)
                    sendTo(pkt, sizeof eh + p.size(), g_hostAddr);
                else
                    for (int id = 1; id < kMaxPlayers; ++id)
                        if (g_remotes[id].active)
                            sendTo(pkt, sizeof eh + p.size(), g_remotes[id].addr);
            }
        }
        void emotesTick()
        {
            emotes::NetPlayer ep[kMaxPlayers];
            for (int id = 0; id < kMaxPlayers; ++id)
            {
                const Remote &r = g_remotes[id];
                if (id != g_myId && r.active && r.hasState)
                    ep[id] = {true, r.state.inVehicle != 0, r.state.x, r.state.y, r.state.z, r.puppet};
            }
            std::vector<emotes::Packet> out;
            emotes::netTick(true, g_host, g_myId, ep, out);
            sendBodies(kEmoteType, out);
        }

        // [sa] Wingman (sa_wingman.h): co-op message type 14, new without a version change, relayed by the host only while the host
        // has it on; and the host's list of co-op mods (sa_coopmods.h): type 15, host -> joiners, which older games drop. g_mu held.
        constexpr uint8_t kWingType = 14, kModsType = 15;
        // [v7] a joiner's ping (body: its steady clock in ns, 8 bytes) and the host's answer (the same body)
        constexpr uint8_t kPing = 16, kPong = 17;
        // [sa] story missions with friends (sa_coopstory.h): type 18, the host's story state to every joiner and a joiner's skip vote
        // to the host (not relayed). New without a version change: an older game drops it and plays its own story as before.
        constexpr uint8_t kStoryType = 18;
        // [sa] a driver's car damage (DamageMsg), relayed by the host like the car state. 24 rather than the next free number so a
        // type another change adds meanwhile does not collide with it.
        constexpr uint8_t kCarDamage = 24;
        void coopModsTick()
        {
            std::vector<coopmods::Packet> list;
            coopmods::netTick(true, g_host, g_myId, list); // only the host has a list to send
            if (g_host)
                sendBodies(kModsType, list);
            wingman::NetPlayer wp[kMaxPlayers];
            const auto now = Clock::now();
            for (int id = 0; id < kMaxPlayers; ++id)
            {
                const Remote &r = g_remotes[id];
                if (id != g_myId && r.active && r.hasState && now - r.heard < std::chrono::milliseconds(3000))
                    wp[id] = {true, r.state.inVehicle != 0, r.state.x, r.state.y, r.state.z, r.state.health, r.puppet};
            }
            std::vector<wingman::Packet> out;
            wingman::netTick(true, g_host, g_myId, wp, out);
            sendBodies(kWingType, out);
            std::set<int> players{g_myId};
            for (int id = 0; id < kMaxPlayers; ++id)
                if (id != g_myId && g_remotes[id].active)
                    players.insert(id);
            puppet::LocalState me;
            const bool haveMe = puppet::localState(me);
            std::vector<coopstory::Packet> story;
            coopstory::netTick(true, g_host, g_myId, players, haveMe ? me.x : 0.0f, haveMe ? me.y : 0.0f, haveMe ? me.z : 0.0f, haveMe ? me.area : (uint8_t)0, story);
            sendBodies(kStoryType, story);
        }

        // test only: SA_NET_TEST_REORDER=1 holds back every 10th incoming State packet and delivers it after the
        // next 8 State packets, the way a network can deliver one packet late, after newer ones. Off unless set to
        // exactly 1; players never set it.
        bool testReorder()
        {
            static const bool on = [] {
                const char *v = std::getenv("SA_NET_TEST_REORDER");
                return v && !std::strcmp(v, "1");
            }();
            return on;
        }

        // test only: SA_NET_TEST_DROP_BYE=1 makes a leaving client not send its bye, as if that packet was lost, so the
        // host still thinks the seat is taken when the player joins again. Off unless set to exactly 1.
        bool testDropBye()
        {
            static const bool on = [] {
                const char *v = std::getenv("SA_NET_TEST_DROP_BYE");
                return v && !std::strcmp(v, "1");
            }();
            return on;
        }

        // test only: with SA_NET_TEST_REORDER=1, count State packets applied although their seq is older than the
        // last one applied for that player (wraparound-safe). Each is a stale state the puppet is moved to: a snapback.
        // Logs a running count. Does nothing when the switch is off.
        void noteStaleState(const Remote &r, const uint8_t *buf, int id)
        {
            if (!testReorder() || !r.hasState)
                return;
            uint32_t seq;
            std::memcpy(&seq, buf + offsetof(StateMsg, seq), sizeof seq);
            if ((int32_t)(seq - r.state.seq) < 0)
            {
                static uint32_t stale = 0;
                std::fprintf(stderr, "[sa-net] test: stale state applied player=%d seq=%u last=%u stale_applied=%u\n", id, seq,
                             r.state.seq, ++stale);
            }
        }

        // Out-of-order State/Car packets: UDP can deliver an older packet after newer ones, and applying it moves the
        // puppet back (rubber-banding). Keep a packet only if its seq is newer than the last one applied for that
        // player (wraparound-safe signed difference). A seq more than kNewSessionGap behind means the sender restarted
        // its count (a new player took the seat, or rejoined) before we noticed it left, so take it as a new session.
        // Receive side only: the packets already carry seq.
        constexpr int32_t kNewSessionGap = 300;
        constexpr int kSeatSilentMs = 1000;
        bool acceptSeq(bool have, uint32_t seq, uint32_t last)
        {
            if (!have)
                return true;
            const int32_t d = (int32_t)(seq - last);
            return d > 0 || d < -kNewSessionGap;
        }
        bool acceptState(const Remote &r, const uint8_t *buf)
        {
            uint32_t seq;
            std::memcpy(&seq, buf + offsetof(StateMsg, seq), sizeof seq);
            return acceptSeq(r.hasState, seq, r.state.seq);
        }
        bool acceptCar(const Remote &r, const uint8_t *buf)
        {
            uint32_t seq;
            std::memcpy(&seq, buf + offsetof(CarMsg, seq), sizeof seq);
            return acceptSeq(r.hasCar, seq, r.car.seq);
        }
        bool acceptGear(const Remote &r, const uint8_t *buf)
        {
            uint32_t seq;
            std::memcpy(&seq, buf + offsetof(GearMsg, seq), sizeof seq);
            return acceptSeq(r.hasGear, seq, r.gear.seq);
        }

        void receiveOne(uint8_t *buf, int n, const sockaddr_in &from);

        void receive()
        {
            struct Held
            {
                bool has = false;
                int n = 0, later = 0, seen = 0;
                uint8_t buf[1500];
                sockaddr_in from{};
            };
            static Held held;
            uint8_t buf[1500];
            for (;;)
            {
                sockaddr_in from{};
                socklen_t fl = sizeof from;
                const int n = (int)recvfrom(g_sock, (char *)buf, sizeof buf, 0, (sockaddr *)&from, &fl);
                if (n <= 0)
                    return;
                if (testReorder() && n >= (int)sizeof(Header) && buf[5] == kState)
                {
                    ++held.seen;
                    if (!held.has && held.seen % 10 == 0)
                    {
                        held.has = true, held.n = n, held.later = 0, held.from = from;
                        std::fprintf(stderr, "[sa-net] test: held state packet seen=%d\n", held.seen);
                        std::memcpy(held.buf, buf, (size_t)n);
                        continue;
                    }
                    receiveOne(buf, n, from);
                    if (held.has && ++held.later >= 8)
                    {
                        held.has = false;
                        std::fprintf(stderr, "[sa-net] test: released held state packet\n");
                        receiveOne(held.buf, held.n, held.from); // the old packet, after 8 newer ones
                    }
                    continue;
                }
                receiveOne(buf, n, from);
            }
        }

        // a car message just stored in r.car: when it arrived, and when its state was the sender's (g_mu held)
        void noteCarTime(Remote &r)
        {
            r.carHeard = Clock::now();
            r.carAt = r.carHeard - std::chrono::milliseconds((int)r.car.ageMs + halfRttMs());
        }

        // a player's own message (state, look, car, gear) stored in its seat; false: not one of those, or older than what is
        // there (UDP reorders) (g_mu held)
        bool storePlayerMsg(Remote &r, uint8_t type, const uint8_t *buf, int n, int id)
        {
            if (type == kState && n == (int)sizeof(StateMsg))
            {
                if (!acceptState(r, buf))
                    return false;
                noteStaleState(r, buf, id);
                std::memcpy(&r.state, buf, sizeof(StateMsg)), r.hasState = true, ++r.states;
            }
            else if (type == kLook && n == (int)sizeof(LookMsg))
                std::memcpy(&r.look, buf, sizeof(LookMsg)), r.hasLook = true, ++r.looks;
            else if (type == kCar && n == (int)sizeof(CarMsg))
            {
                if (!acceptCar(r, buf))
                    return false;
                std::memcpy(&r.car, buf, sizeof(CarMsg)), r.hasCar = true, noteCarTime(r);
            }
            else if (type == kGear && n == (int)sizeof(GearMsg))
            {
                if (!acceptGear(r, buf))
                    return false;
                std::memcpy(&r.gear, buf, sizeof(GearMsg)), r.hasGear = true;
            }
            else
                return false;
            return true;
        }

        void receiveOne(uint8_t *buf, int n, const sockaddr_in &from)
        {
            {
                Header h;
                if (n < (int)sizeof h)
                {
                    ++g_bad;
                    return;
                }
                std::memcpy(&h, buf, sizeof h);
                if (h.magic != kMagic || h.version != kVersion)
                {
                    ++g_bad;
                    return;
                }
                ++g_received;
                if (g_host)
                {
                    // which client is this? by address
                    int cid = -1;
                    for (int id = 1; id < kMaxPlayers; ++id)
                        if (g_remotes[id].active && sameAddr(g_remotes[id].addr, from))
                            cid = id;
                    if (h.type == kDiscover)
                    {
                        uint8_t here[sizeof(Header) + 12] = {};
                        const Header hh = header(kHere, 0);
                        std::memcpy(here, &hh, sizeof hh);
                        std::snprintf((char *)here + sizeof hh, 12, "%s", g_code.c_str());
                        sendTo(here, sizeof here, from);
                        return;
                    }
                    if (h.type == kHello)
                    {
                        if (cid < 0)
                            for (int id = 1; id < kMaxPlayers && cid < 0; ++id)
                                if (!g_remotes[id].active)
                                {
                                    cid = id;
                                    Remote &r = g_remotes[id];
                                    const int keepPuppet = r.puppet; // a seat's puppet is reused by the next player in it
                                    r = Remote{};
                                    r.puppet = keepPuppet;
                                    r.active = true;
                                    r.addr = from;
                                    r.heard = Clock::now();
                                }
                        if (cid < 0)
                        {
                            const Header full = header(kFull, 0);
                            sendTo(&full, sizeof full, from);
                            return;
                        }
                        const Header w = header(kWelcome, cid);
                        sendTo(&w, sizeof w, from);
                        return;
                    }
                    if (cid < 0)
                        return;
                    Remote &r = g_remotes[cid];
                    r.heard = Clock::now();
                    if (h.type == kBye)
                    {
                        r.active = false;
                        r.hasState = r.hasLook = r.hasCar = r.hasGear = false;
                        return;
                    }
                    if (h.type == kPing && n == (int)(sizeof(Header) + 8)) // [v7] back at once, the joiner's time stamp as it came
                    {
                        buf[offsetof(Header, type)] = kPong;
                        sendTo(buf, (size_t)n, from);
                        return;
                    }
                    // a client speaks only for itself; the id is the seat, whatever the packet says
                    buf[offsetof(Header, id)] = (uint8_t)cid;
                    if (h.type == kEmoteType) // [sa] Emotes (sa_emotes.h): for this game, and on to the others while the mod is on here
                    {
                        emotes::netReceived(cid, buf + sizeof(Header), (size_t)n - sizeof(Header));
                        for (int id = 1; id < kMaxPlayers && emotes::enabled(); ++id)
                            if (id != cid && g_remotes[id].active)
                                sendTo(buf, (size_t)n, g_remotes[id].addr), ++g_relayed;
                        return;
                    }
                    if (h.type == kWingType) // [sa] Wingman (sa_wingman.h): for this game, and on to the others while the host has it on
                    {
                        wingman::netReceived(cid, buf + sizeof(Header), (size_t)n - sizeof(Header));
                        for (int id = 1; id < kMaxPlayers && wingman::enabled(); ++id)
                            if (id != cid && g_remotes[id].active)
                                sendTo(buf, (size_t)n, g_remotes[id].addr), ++g_relayed;
                        return;
                    }
                    if (h.type == kModsType) // [sa] the host's list goes one way only
                        return;
                    if (h.type == kStoryType) // [sa] a joiner's skip vote, for the host only
                    {
                        coopstory::netReceived(cid, buf + sizeof(Header), (size_t)n - sizeof(Header));
                        return;
                    }
                    if (h.type == kCarDamage && n == (int)sizeof(DamageMsg)) // [sa] a driver's car damage: kept, and on to the others
                    {
                        std::memcpy(&r.damage, buf, sizeof(DamageMsg)), r.hasDamage = true, r.damageHeard = r.heard;
                        for (int id = 1; id < kMaxPlayers; ++id)
                            if (id != cid && g_remotes[id].active)
                                sendTo(buf, (size_t)n, g_remotes[id].addr), ++g_relayed;
                        return;
                    }
                    if (h.type == kHit && n == (int)(sizeof(Header) + sizeof(networld::Hit)))
                    {
                        networld::Hit hit;
                        std::memcpy(&hit, buf + sizeof(Header), sizeof hit);
                        if (hit.owner == 0)
                            networld::hitReceived(hit);
                        else if (hit.owner < kMaxPlayers && g_remotes[hit.owner].active)
                            sendTo(buf, (size_t)n, g_remotes[hit.owner].addr), ++g_relayed;
                        return;
                    }
                    if (h.type == kTalk) // for the host's referee; not relayed (the host sends what came of it)
                    {
                        trashtalk::netReceived(cid, buf + sizeof(Header), (size_t)n - sizeof(Header));
                        return;
                    }
                    if (h.type == kWorld && n >= (int)sizeof(Header) + 1)
                    {
                        const size_t cnt = std::min<size_t>(buf[sizeof(Header)], (size_t)(n - (int)sizeof(Header) - 1) / sizeof(networld::Rec));
                        networld::received(cid, reinterpret_cast<const networld::Rec *>(buf + sizeof(Header) + 1), cnt);
                        for (int id = 1; id < kMaxPlayers; ++id)
                            if (id != cid && g_remotes[id].active)
                                sendTo(buf, (size_t)n, g_remotes[id].addr), ++g_relayed;
                        return;
                    }
                    if (!storePlayerMsg(r, h.type, buf, n, cid))
                        return; // not a player's own message, or older than what we have: do not apply, and do not pass it on
                    for (int id = 1; id < kMaxPlayers; ++id)
                        if (id != cid && g_remotes[id].active)
                            sendTo(buf, (size_t)n, g_remotes[id].addr), ++g_relayed;
                    return;
                }
                // client: a host on the local network answered the discovery; take it when any will do or its code is ours
                if (h.type == kHere && g_myId < 0 && n >= (int)sizeof(Header) + 12)
                {
                    char code[13] = {};
                    std::memcpy(code, buf + sizeof(Header), 12);
                    if (g_wantCode.empty() ? g_lan : g_wantCode == code)
                    {
                        g_hostAddr = from, g_hostKnown = true;
                        g_note = "found the game on your network";
                    }
                    return;
                }
                // client: only the host talks to us
                if (!sameAddr(from, g_hostAddr))
                    return;
                if (h.type == kWelcome)
                {
                    if (h.id >= kMaxPlayers) // a seat this build has no room for (the arrays are kMaxPlayers long)
                        return;
                    if (g_myId != h.id)
                        g_myId = h.id, g_status = "joined as player " + std::to_string(g_myId), g_note = "connected";
                    return;
                }
                if (h.type == kFull)
                {
                    g_status = "the game is full";
                    return;
                }
                if (h.type == kPong && n == (int)(sizeof(Header) + 8)) // [v7] the round trip: the smaller ones count more
                {
                    int64_t sentNs;
                    std::memcpy(&sentNs, buf + sizeof(Header), 8);
                    const int64_t rtt = (std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count() - sentNs) / 1000000;
                    if (rtt >= 0 && rtt < 2000)
                        g_rttMs = g_rttMs < 0 ? (int)rtt : (int)rtt < g_rttMs ? (g_rttMs + (int)rtt) / 2 : (g_rttMs * 7 + (int)rtt) / 8;
                    return;
                }
                if (h.type == kBye)
                {
                    g_status = "the host closed the game";
                    for (Remote &r : g_remotes)
                        r.active = false, r.hasState = r.hasCar = r.hasGear = false;
                    return;
                }
                if (h.type == kEmoteType) // [sa] Emotes
                {
                    emotes::netReceived(h.id, buf + sizeof(Header), (size_t)n - sizeof(Header));
                    return;
                }
                if (h.type == kWingType) // [sa] Wingman
                {
                    wingman::netReceived(h.id, buf + sizeof(Header), (size_t)n - sizeof(Header));
                    return;
                }
                if (h.type == kModsType) // [sa] the host's co-op mods
                {
                    coopmods::netReceived(h.id, buf + sizeof(Header), (size_t)n - sizeof(Header));
                    return;
                }
                if (h.type == kStoryType) // [sa] the host's story state
                {
                    coopstory::netReceived(h.id, buf + sizeof(Header), (size_t)n - sizeof(Header));
                    return;
                }
                if (h.type == kWorld && n >= (int)sizeof(Header) + 1 && h.id < kMaxPlayers && h.id != g_myId)
                {
                    const size_t cnt = std::min<size_t>(buf[sizeof(Header)], (size_t)(n - (int)sizeof(Header) - 1) / sizeof(networld::Rec));
                    networld::received(h.id, reinterpret_cast<const networld::Rec *>(buf + sizeof(Header) + 1), cnt);
                    return;
                }
                if (h.type == kHit && n == (int)(sizeof(Header) + sizeof(networld::Hit)))
                {
                    networld::Hit hit;
                    std::memcpy(&hit, buf + sizeof(Header), sizeof hit);
                    if (hit.owner == g_myId)
                        networld::hitReceived(hit);
                    return;
                }
                if (h.type == kTalk)
                {
                    if (h.id == 0)
                        trashtalk::netReceived(0, buf + sizeof(Header), (size_t)n - sizeof(Header));
                    return;
                }
                if (h.id >= kMaxPlayers || h.id == g_myId)
                    return;
                Remote &r = g_remotes[h.id];
                // Clients are not told when another client leaves, so a seat reused within the 10 s timeout still looks
                // active, and the new player's seq starts again from 1. A player sends ~30 states a second, so a seat
                // silent for over a second that then sends an older seq is a new session, not a late packet.
                const bool silent = Clock::now() - r.heard > std::chrono::milliseconds(kSeatSilentMs);
                if (!r.active)
                    r.hasState = r.hasCar = r.hasGear = false, r.lookApplied = 0; // a new player in this seat: forget the last one's seq (and look again)
                else if (silent && h.type == kState && n == (int)sizeof(StateMsg))
                {
                    uint32_t seq;
                    std::memcpy(&seq, buf + offsetof(StateMsg, seq), sizeof seq);
                    if (r.hasState && (int32_t)(seq - r.state.seq) <= 0)
                        r.hasState = r.hasCar = r.hasGear = false, r.lookApplied = 0;
                }
                r.active = true;
                r.heard = Clock::now();
                if (!storePlayerMsg(r, h.type, buf, n, h.id) && h.type == kCarDamage && n == (int)sizeof(DamageMsg)) // [sa] a driver's car damage
                    std::memcpy(&r.damage, buf, sizeof(DamageMsg)), r.hasDamage = true, r.damageHeard = r.heard;
            }
        }

        // [sa] CJ Trash Talk: who is where for it, and what it has to send (g_mu held)
        void trashTalk()
        {
            trashtalk::NetPlayer tp[kMaxPlayers];
            puppet::LocalState me;
            if (g_myId >= 0 && g_myId < kMaxPlayers && puppet::localState(me))
                tp[g_myId] = {true, me.inVehicle, me.x, me.y, me.z, me.health, me.in.buttons, -1};
            const auto now = Clock::now();
            for (int id = 0; id < kMaxPlayers; ++id)
            {
                const Remote &r = g_remotes[id];
                if (id != g_myId && r.active && r.hasState && now - r.heard < std::chrono::milliseconds(2000))
                    tp[id] = {true, r.state.inVehicle != 0, r.state.x, r.state.y, r.state.z, r.state.health, r.state.buttons, r.puppet};
            }
            std::vector<trashtalk::Packet> toHost, toAll;
            trashtalk::netTick(true, g_host, g_myId, tp, toHost, toAll);
            uint8_t pkt[512];
            const Header th = header(kTalk, g_myId < 0 ? 0 : g_myId);
            std::memcpy(pkt, &th, sizeof th);
            for (const trashtalk::Packet &p : toHost)
                if (!g_host && p.size() <= sizeof pkt - sizeof th)
                    std::memcpy(pkt + sizeof th, p.data(), p.size()), sendTo(pkt, sizeof th + p.size(), g_hostAddr);
            for (const trashtalk::Packet &p : toAll)
                if (g_host && p.size() <= sizeof pkt - sizeof th)
                {
                    std::memcpy(pkt + sizeof th, p.data(), p.size());
                    for (int id = 1; id < kMaxPlayers; ++id)
                        if (g_remotes[id].active)
                            sendTo(pkt, sizeof th + p.size(), g_remotes[id].addr);
                }
        }

        // until the next tick: wait on the socket and take each packet as it comes (the host relays it on at once), not
        // once a tick: a packet could sit up to a tick here, and a joiner's state reached another joiner up to two ticks late
        void waitAndReceive(Clock::time_point until)
        {
            while (g_run.load())
            {
                const auto left = std::chrono::duration_cast<std::chrono::microseconds>(until - Clock::now()).count();
                if (left <= 0)
                    return;
                fd_set rd;
                FD_ZERO(&rd);
                FD_SET(g_sock, &rd);
                timeval tv{};
                tv.tv_sec = (long)(left / 1000000), tv.tv_usec = (long)(left % 1000000);
                const int ready = select((int)g_sock + 1, &rd, nullptr, nullptr, &tv);
                if (ready < 0) // interrupted or a closed socket: no busy loop
                {
                    std::this_thread::sleep_until(until);
                    return;
                }
                if (ready > 0)
                {
                    std::lock_guard<std::mutex> lock(g_mu);
                    receive();
                }
            }
        }

        void loop()
        {
            uint32_t seq = 0;
            auto lastLook = Clock::now() - std::chrono::seconds(10), lastHello = lastLook, lastWorld = lastLook, lastPing = lastLook, lastDamage = lastLook;
            std::vector<networld::Rec> world;
            uint32_t lastLookVersion = 0;
            auto lastGear = lastLook;
            int lastGearKey = -1;
            int helloTries = 0;
            while (g_run.load())
            {
                const auto t0 = Clock::now();
                {
                    std::lock_guard<std::mutex> lock(g_mu);
                    receive();
                    // the shared world: who is where, this game's own people and cars ten times a second (packets of at
                    // most 30), and what it did to the others'
                    {
                        std::vector<networld::Player> others;
                        for (int id = 0; id < kMaxPlayers; ++id)
                            if (id != g_myId && g_remotes[id].active && g_remotes[id].hasState)
                                others.push_back({id, g_remotes[id].state.x, g_remotes[id].state.y, g_remotes[id].state.z, g_remotes[id].state.h.reserved});
                        networld::setPlayers(true, g_myId, others);
                        std::vector<networld::Hit> hits;
                        networld::takeHits(hits);
                        for (const networld::Hit &hit : hits)
                        {
                            uint8_t pkt[sizeof(Header) + sizeof hit];
                            const Header hh = header(kHit, g_myId < 0 ? 0 : g_myId);
                            std::memcpy(pkt, &hh, sizeof hh);
                            std::memcpy(pkt + sizeof hh, &hit, sizeof hit);
                            if (!g_host)
                                sendTo(pkt, sizeof pkt, g_hostAddr);
                            else if (hit.owner > 0 && hit.owner < kMaxPlayers && g_remotes[hit.owner].active)
                                sendTo(pkt, sizeof pkt, g_remotes[hit.owner].addr);
                        }
                    }
                    if (g_myId >= 0 && t0 - lastWorld >= std::chrono::milliseconds(100))
                    {
                        lastWorld = t0;
                        networld::snapshot(world);
                        constexpr size_t kPer = 30;
                        uint8_t pkt[sizeof(Header) + 1 + kPer * sizeof(networld::Rec)];
                        for (size_t at = 0; at < world.size(); at += kPer)
                        {
                            const size_t cnt = std::min(kPer, world.size() - at);
                            const Header wh = header(kWorld, g_myId);
                            std::memcpy(pkt, &wh, sizeof wh);
                            pkt[sizeof wh] = (uint8_t)cnt;
                            std::memcpy(pkt + sizeof wh + 1, world.data() + at, cnt * sizeof(networld::Rec));
                            if (!g_host)
                                sendTo(pkt, sizeof wh + 1 + cnt * sizeof(networld::Rec), g_hostAddr);
                            else
                                for (int id = 1; id < kMaxPlayers; ++id)
                                    if (g_remotes[id].active)
                                        sendTo(pkt, sizeof wh + 1 + cnt * sizeof(networld::Rec), g_remotes[id].addr);
                        }
                    }
                    // timeouts
                    for (int id = 0; id < kMaxPlayers; ++id)
                    {
                        Remote &r = g_remotes[id];
                        if (r.active && id != g_myId && t0 - r.heard > std::chrono::milliseconds(kTimeoutMs))
                        {
                            r.active = false;
                            r.hasState = r.hasLook = r.hasCar = r.hasGear = false;
                            if (r.puppet >= 0)
                                puppet::setInput(r.puppet, puppet::NetInput{});
                        }
                    }
                    if (g_myId >= 0)
                        emotesTick(), coopModsTick();
                    if (!g_host && g_myId >= 0 && g_hostKnown && t0 - lastPing >= std::chrono::milliseconds(kPingEveryMs))
                    {
                        uint8_t ping[sizeof(Header) + 8];
                        const Header ph = header((Type)kPing, g_myId);
                        const int64_t ns = std::chrono::duration_cast<std::chrono::nanoseconds>(t0.time_since_epoch()).count();
                        std::memcpy(ping, &ph, sizeof ph), std::memcpy(ping + sizeof ph, &ns, 8);
                        sendTo(ping, sizeof ping, g_hostAddr);
                        lastPing = t0;
                    }
                    if (!g_host && g_myId < 0 && t0 - lastHello > std::chrono::milliseconds(kHelloEveryMs))
                    {
                        if (g_hostKnown)
                        {
                            const Header hello = header(kHello, 0);
                            sendTo(&hello, sizeof hello, g_hostAddr);
                        }
                        // the same game may be on this network (a friend at home, behind the same router): ask around too
                        const Header disc = header(kDiscover, 0);
                        sockaddr_in to{};
                        to.sin_family = AF_INET;
                        to.sin_port = htons(kDefaultPort);
                        to.sin_addr.s_addr = htonl(INADDR_BROADCAST);
                        sendTo(&disc, sizeof disc, to);
                        to.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // a second copy on this computer
                        sendTo(&disc, sizeof disc, to);
                        lastHello = t0;
                        if (++helloTries == 15 && g_myId < 0)
                            g_note = g_lan ? "no game found on your network yet" : "no answer from that code yet: check it, or ask the host if their game says the code works";
                    }
                    puppet::LocalState me;
                    if (g_myId >= 0 && puppet::localState(me))
                    {
                        followRadio(me, t0);
                        StateMsg s{};
                        s.h = header(kState, g_myId);
                        s.h.reserved = me.area; // [sa] the interior CJ is in: a spare byte, so no protocol change (older games send 0)
                        s.seq = ++seq;
                        s.x = me.x, s.y = me.y, s.z = me.z, s.cam = me.in.cam, s.health = me.health;
                        s.armour = (uint8_t)std::clamp(std::isfinite(me.armour) ? me.armour : 0.0f, 0.0f, 255.0f);
                        // every button held in a frame since the last send, so a tap between two sends still gets there
                        s.lx = me.in.lx, s.ly = me.in.ly, s.rx = me.in.rx, s.ry = me.in.ry, s.buttons = me.in.buttons | puppet::takePressedButtons();
                        s.inVehicle = me.inVehicle ? 1 : 0;
                        s.lookVersion = lookVersion(me);
                        const bool lookDue = s.lookVersion != lastLookVersion || t0 - lastLook > std::chrono::milliseconds(kLookEveryMs);
                        CarMsg car{};
                        if (me.inVehicle)
                        {
                            car.h = header(kCar, g_myId);
                            car.seq = s.seq;
                            car.model = me.car.model;
                            std::memcpy(car.colours, me.car.colours, 4);
                            car.driver = me.car.driver ? 1 : 0;
                            car.driverId = -1;
                            car.radioValid = me.car.driver && myRadio(car.radio) ? 1 : 0;
                            if (!me.car.driver && me.car.driverPuppet >= 0)
                                for (int id = 0; id < kMaxPlayers; ++id)
                                    if (id != g_myId && g_remotes[id].active && g_remotes[id].puppet == me.car.driverPuppet)
                                        car.driverId = (int8_t)id;
                            std::memcpy(car.rot, me.car.rot, sizeof car.rot);
                            std::memcpy(car.pos, me.car.pos, sizeof car.pos);
                            std::memcpy(car.move, me.car.move, sizeof car.move);
                            std::memcpy(car.turn, me.car.turn, sizeof car.turn);
                            car.health = me.car.health;
                            const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(t0 - me.car.at).count() + halfRttMs();
                            car.ageMs = (uint16_t)std::clamp<int64_t>(age, 0, 1000);
                        }
                        // [sa] the car's damage five times a second while driving one that has any (a lost one is replaced by the next)
                        DamageMsg dmg{};
                        const bool dmgDue = me.inVehicle && me.car.driver && me.car.hasDamage && t0 - lastDamage >= std::chrono::milliseconds(200);
                        if (dmgDue)
                        {
                            lastDamage = t0;
                            dmg.h = header((Type)kCarDamage, g_myId);
                            dmg.seq = s.seq, dmg.model = me.car.model;
                            std::memcpy(dmg.wheels, me.car.wheels, 4);
                            std::memcpy(dmg.doors, me.car.doors, 6);
                            dmg.lights = me.car.lights, dmg.panels = me.car.panels;
                        }
                        LookMsg l{};
                        if (lookDue)
                        {
                            l.h = header(kLook, g_myId);
                            l.lookVersion = s.lookVersion;
                            l.character = (uint8_t)me.character;
                            std::memcpy(l.clothes, me.clothes, kClothesDescSize);
                            lastLook = t0, lastLookVersion = s.lookVersion;
                        }
                        // [sa] what CJ holds: on a change at once, else every kGearEveryMs
                        GearMsg gear{};
                        gear.h = header(kGear, g_myId);
                        gear.seq = s.seq;
                        gear.weapon = (uint8_t)std::clamp(me.weapon, 0, 255);
                        gear.flags = me.phone ? kGearPhone : 0;
                        const int gearKey = gear.weapon | gear.flags << 8;
                        const bool gearDue = gearKey != lastGearKey || t0 - lastGear > std::chrono::milliseconds(kGearEveryMs);
                        if (gearDue)
                            lastGear = t0, lastGearKey = gearKey;
                        if (g_host)
                        {
                            for (int id = 1; id < kMaxPlayers; ++id)
                                if (g_remotes[id].active)
                                {
                                    sendTo(&s, sizeof s, g_remotes[id].addr);
                                    if (me.inVehicle)
                                        sendTo(&car, sizeof car, g_remotes[id].addr);
                                    if (dmgDue)
                                        sendTo(&dmg, sizeof dmg, g_remotes[id].addr);
                                    if (lookDue)
                                        sendTo(&l, sizeof l, g_remotes[id].addr);
                                    if (gearDue)
                                        sendTo(&gear, sizeof gear, g_remotes[id].addr);
                                }
                        }
                        else
                        {
                            sendTo(&s, sizeof s, g_hostAddr);
                            if (me.inVehicle)
                                sendTo(&car, sizeof car, g_hostAddr);
                            if (dmgDue)
                                sendTo(&dmg, sizeof dmg, g_hostAddr);
                            if (lookDue)
                                sendTo(&l, sizeof l, g_hostAddr);
                            if (gearDue)
                                sendTo(&gear, sizeof gear, g_hostAddr);
                        }
                    }
                    applyRemotes();
                    trashTalk();
                }
                waitAndReceive(t0 + std::chrono::milliseconds(kTickMs));
            }
        }

        void stop()
        {
            if (!g_run.load())
                return;
            g_radioOnline.store(false), g_radioLocked.store(false); // [sa] the radio is the game's own again
            coopprofile::endSession();
            networld::setPlayers(false, -1, {});
            {
                const trashtalk::NetPlayer none[kMaxPlayers] = {};
                std::vector<trashtalk::Packet> a, b;
                trashtalk::netTick(false, false, -1, none, a, b);
                std::vector<coopmods::Packet> c; // [sa] offline again: every game's own switches
                coopmods::netTick(false, false, -1, c);
                const wingman::NetPlayer wnone[kMaxPlayers] = {};
                std::vector<wingman::Packet> w;
                wingman::netTick(false, false, -1, wnone, w);
                std::vector<coopstory::Packet> st; // [sa] offline again: a joiner held by the host's cutscene gets its controls back
                coopstory::netTick(false, false, -1, {}, 0.0f, 0.0f, 0.0f, 0, st);
            }
            {
                std::lock_guard<std::mutex> lock(g_mu);
                const Header bye = header(kBye, g_myId < 0 ? 0 : g_myId);
                if (g_host)
                {
                    for (int id = 1; id < kMaxPlayers; ++id)
                        if (g_remotes[id].active)
                            sendTo(&bye, sizeof bye, g_remotes[id].addr);
                }
                else if (!testDropBye())
                    sendTo(&bye, sizeof bye, g_hostAddr);
            }
            g_run.store(false);
            if (g_thread.joinable())
                g_thread.join();
            closeSocket(g_sock);
            g_sock = kNoSocket;
            std::lock_guard<std::mutex> lock(g_mu);
            puppet::setRespawnSlot(-1);
            for (Remote &r : g_remotes)
            {
                if (r.puppet >= 0)
                {
                    puppet::setInput(r.puppet, puppet::NetInput{});
                    puppet::setBlip(r.puppet, false);
                    puppet::setGear(r.puppet, 0, false);
                }
                r.active = r.hasState = r.hasLook = r.hasCar = r.hasGear = false; // puppets stay (reused on the next game), standing still
            }
            g_status = "off";
            g_code.clear();
            g_note.clear();
            g_mapGen.fetch_add(1);
            std::thread([] { portmap::closeUdp(); }).detach(); // the router's answer can take a moment
        }

        std::string start(bool host, const std::string &address, uint16_t port)
        {
            stop();
#ifdef _WIN32
            static bool wsa = false;
            if (!wsa)
            {
                WSADATA d;
                if (WSAStartup(MAKEWORD(2, 2), &d) != 0)
                    return "error WSAStartup failed";
                wsa = true;
            }
#endif
            sockaddr_in hostAddr{};
            if (!host && !address.empty())
            {
                addrinfo hints{}, *res = nullptr;
                hints.ai_family = AF_INET;
                hints.ai_socktype = SOCK_DGRAM;
                if (getaddrinfo(address.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res)
                    return "error cannot resolve " + address;
                std::memcpy(&hostAddr, res->ai_addr, sizeof hostAddr);
                freeaddrinfo(res);
            }
            socket_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (s == kNoSocket)
                return "error no socket";
            sockaddr_in bindAddr{};
            bindAddr.sin_family = AF_INET;
            bindAddr.sin_addr.s_addr = htonl(INADDR_ANY);
            bindAddr.sin_port = host ? htons(port) : 0;
            if (bind(s, (const sockaddr *)&bindAddr, sizeof bindAddr) != 0)
            {
                closeSocket(s);
                return "error cannot use UDP port " + std::to_string(port) + " (in use?)";
            }
            setNonBlocking(s);
            const int yes = 1;
            setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&yes, sizeof yes);
            {
                std::lock_guard<std::mutex> lock(g_mu);
                g_sock = s;
                g_host = host;
                g_hostAddr = hostAddr;
                g_port = port;
                g_myId = host ? 0 : -1;
                g_sent = g_received = g_relayed = g_bad = 0;
                g_rttMs = -1;
                g_status = host ? "hosting on UDP port " + std::to_string(port) : "joining";
                g_hostKnown = !host && hostAddr.sin_addr.s_addr != 0;
                g_code.clear();
                g_note = host ? "opening a port on your router..." : "looking for the game...";
            }
            g_run.store(true);
            g_thread = std::thread(loop);
            if (host)
            {
                // ask the router for the port in the background (a few seconds); the code appears when it is open
                const uint32_t gen = g_mapGen.load();
                // test only: SA_NET_NO_PORTMAP=1 (the multiplayer harness sets it) hosts without asking the router to open the
                // port (UPnP, NAT-PMP, PCP). Off unless set, so players' hosting is unchanged; friends on the same machine or
                // network join by address as before.
                const char *noPortmap = std::getenv("SA_NET_NO_PORTMAP");
                if (noPortmap && noPortmap[0] == '1' && noPortmap[1] == '\0')
                {
                    std::lock_guard<std::mutex> lock(g_mu);
                    g_note = "router port mapping skipped (SA_NET_NO_PORTMAP=1, test only)";
                    std::fprintf(stderr, "[sa-net] router port mapping skipped (SA_NET_NO_PORTMAP=1)\n");
                }
                else
                std::thread([port, gen] {
                    portmap::Mapping m;
                    char err[128] = {};
                    const bool ok = portmap::openUdp(port, &m, err, sizeof err);
                    std::lock_guard<std::mutex> lock(g_mu);
                    if (gen != g_mapGen.load() || !g_run.load())
                        return;
                    if (ok)
                    {
                        in_addr a{};
                        inet_pton(AF_INET, m.publicIp, &a);
                        g_code = encodeCode(ntohl(a.s_addr), m.publicPort);
                        g_note = std::string("friends can join with your code (router opened the port: ") + m.method + ")";
                    }
                    else
                        g_note = std::string(err) + " Friends on your own network can still join. Over the internet, another player can try hosting, or turn on UPnP in the router.";
                }).detach();
            }
            return "ok " + g_status;
        }

        // "ADDRESS[:PORT]" -> address, port
        void splitAddress(const std::string &in, std::string &addr, uint16_t &port)
        {
            addr = in;
            port = kDefaultPort;
            const size_t c = in.rfind(':');
            if (c != std::string::npos)
                addr = in.substr(0, c), port = (uint16_t)std::atoi(in.c_str() + c + 1);
        }
    }

    namespace
    {
        int g_character = 0;
        std::string applyCharacterAndStart(bool host, const std::string &addr, uint16_t port)
        {
            const std::string r = start(host, addr, port);
            if (r.rfind("ok", 0) == 0)
                coopprofile::beginSession(host, g_character); // the saved character, or the starting look the first time
            return r;
        }
    }

    Status status()
    {
        std::lock_guard<std::mutex> lock(g_mu);
        Status st;
        st.running = g_run.load();
        st.hosting = g_host && st.running;
        st.joined = st.running && g_myId >= 0;
        st.code = g_code;
        st.note = g_note;
        st.myId = g_myId;
        for (int id = 0; id < kMaxPlayers; ++id)
            if (g_remotes[id].active && id != g_myId)
                ++st.others;
        return st;
    }
    std::string host() { return applyCharacterAndStart(true, "", kDefaultPort); }
    std::string joinCode(const std::string &code)
    {
        uint32_t ip = 0;
        uint16_t port = 0;
        std::string norm;
        if (!decodeCode(code, ip, port, &norm))
            return "error that code is not complete: it has 10 letters and numbers, like ABCDE-FGH23";
        char addr[32];
        std::snprintf(addr, sizeof addr, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_wantCode = norm, g_lan = false;
        }
        return applyCharacterAndStart(false, addr, port);
    }
    std::string joinLocal()
    {
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_wantCode.clear(), g_lan = true;
        }
        return applyCharacterAndStart(false, "", kDefaultPort);
    }
    void leave() { stop(); }
    void padFilter(uint16_t &buttons, uint16_t up, uint16_t down)
    {
        if (g_radioLocked.load(std::memory_order_relaxed)) // [sa] a passenger of another player: the driver's radio (followRadio)
            buttons |= (uint16_t)(up | down);
    }

    int character() { return g_character; }
    void setCharacter(int c)
    {
        if (c >= 0 && c < (int)puppet::characters().size())
            g_character = c;
    }

    void install()
    {
        // net host [PORT] [CHARACTER] | net join ADDRESS[:PORT] [CHARACTER] | net leave | net status
        trainer::addFrameCallback(radioFrame);
        ps2control::addCommand("net", [](const std::string &args, ps2control::Reply reply) {
            char verb[16] = {}, a1[128] = {}, a2[32] = {};
            std::sscanf(args.c_str(), "%15s %127s %31s", verb, a1, a2);
            const std::string v = verb;
            if (v == "radiolead") // net radiolead MS: added to the play time a passenger asks for (the radio's start delay)
            {
                if (a1[0])
                    g_radioLead.store(std::atoi(a1));
                return reply("ok radiolead=" + std::to_string(g_radioLead.load()));
            }
            if (v == "host" || v == "join")
            {
                std::string addr, character;
                uint16_t port = kDefaultPort;
                if (v == "host")
                {
                    // net host [PORT] [CHARACTER]: a number first is the port
                    if (a1[0] >= '0' && a1[0] <= '9')
                        port = (uint16_t)std::atoi(a1), character = a2;
                    else
                        character = a1;
                }
                else
                {
                    if (!a1[0] || !std::strcmp(a1, "local"))
                    {
                        if (a2[0] && puppet::findCharacter(a2) >= 0)
                            setCharacter(puppet::findCharacter(a2));
                        return reply(joinLocal());
                    }
                    uint32_t ip;
                    uint16_t cp;
                    if (decodeCode(a1, ip, cp))
                    {
                        if (a2[0] && puppet::findCharacter(a2) >= 0)
                            setCharacter(puppet::findCharacter(a2));
                        return reply(joinCode(a1));
                    }
                    splitAddress(a1, addr, port);
                    character = a2;
                    {
                        std::lock_guard<std::mutex> lock(g_mu);
                        g_wantCode.clear(), g_lan = false;
                    }
                }
                int ch = -1;
                if (!character.empty() && (ch = puppet::findCharacter(character)) < 0)
                {
                    std::string names;
                    for (const puppet::Character &c : puppet::characters())
                        names += std::string(" ") + c.name;
                    return reply("error unknown character; characters:" + names);
                }
                if (ch >= 0)
                    setCharacter(ch);
                return reply(applyCharacterAndStart(v == "host", addr, port));
            }
            if (v == "leave")
            {
                stop();
                return reply("ok");
            }
            if (v == "status")
            {
                std::lock_guard<std::mutex> lock(g_mu);
                char head[512];
                std::snprintf(head, sizeof head, "ok %s me=%d code=%s sent=%u received=%u relayed=%u bad=%u rtt=%d radio=%d,%d,%d tuned=%d off=%d lead=%d radiostops=%d restores=%d locked=%d note=%s", g_status.c_str(), g_myId,
                              g_code.empty() ? "-" : g_code.c_str(), g_sent, g_received, g_relayed, g_bad, g_rttMs, (int8_t)g_radioMine[kSetStation],
                              setI32(g_radioMine, kSetCurrent), setI32(g_radioMine, kSetPlayTime), g_radioSets.load(), g_radioOff.load(),
                              g_radioLead.load(), g_radioStops.load(), g_radioRestores.load(), g_radioLocked.load() ? 1 : 0, g_note.c_str());
                std::string out = head;
                for (int id = 0; id < kMaxPlayers; ++id)
                {
                    const Remote &r = g_remotes[id];
                    if (!r.active && r.puppet < 0)
                        continue;
                    char row[200];
                    std::snprintf(row, sizeof row, " | player %d active=%d puppet=%d pos=%.1f,%.1f,%.1f veh=%d states=%u looks=%u character=%d look=%08x applied=%08x", id,
                                  r.active ? 1 : 0, r.puppet, r.state.x, r.state.y, r.state.z, r.state.inVehicle, r.states, r.looks,
                                  r.hasLook ? r.look.character : -1, r.hasLook ? r.look.lookVersion : 0u, r.lookApplied);
                    out += row;
                    if (r.hasCar && r.car.radioValid)
                        std::snprintf(row, sizeof row, " radio=%d,%d,%d", (int8_t)r.car.radio[kSetStation], setI32(r.car.radio, kSetCurrent),
                                      setI32(r.car.radio, kSetPlayTime)), out += row;
                }
                return reply(out);
            }
            reply("error usage: net host [PORT] [CHARACTER] | net join CODE|local|ADDRESS[:PORT] [CHARACTER] | net leave | net status");
        });
    }
}

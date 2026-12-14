// [sa] Online co-op over UDP: see sa_net.h.
#include "game/sa_net.h"
#include "game/sa_coopprofile.h"
#include "game/sa_networld.h"
#include "game/sa_portmap.h"
#include "game/sa_puppet.h"
#include "game/sa_script.h"

#include "runtime/ps2_control.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <mutex>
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
        using script::Arg;
        using Clock = std::chrono::steady_clock;

        constexpr uint32_t kMagic = 0x4F435341u; // "ASCO"
        constexpr uint8_t kVersion = 5; // 2: cars, 3: the shared world, 4: everyone's world, hits, 5: car radio
        constexpr int kMaxPlayers = 10;          // the host is player 0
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
        };

#pragma pack(push, 1)
        struct Header
        {
            uint32_t magic;
            uint8_t version, type, id, reserved;
        };
        struct StateMsg
        {
            Header h;
            uint32_t seq;
            float x, y, z, cam, health;
            int16_t lx, ly, rx, ry;
            uint16_t buttons;
            uint8_t inVehicle, reserved;
            uint32_t lookVersion;
        };
        struct CarMsg
        {
            Header h;
            uint32_t seq;
            int16_t model;
            uint8_t colours[4];
            uint8_t driver;   // 1: driving; 0: a passenger of driverId's car
            int8_t driverId;  // passenger: the player driving (-1: someone not playing)
            int8_t radio;     // driver: the station playing (GET_RADIO_CHANNEL); -1: not known yet
            uint8_t reserved;
            float rot[9], pos[3], move[3], turn[3], health;
        };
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

        // apply what is known about each remote player to its puppet (called from the network thread; the puppet functions
        // queue game-thread work themselves)
        // [coop] car radio: the driver's station plays in every passenger's game. The station is the game's
        // (GET_RADIO_CHANNEL 051E / SET_RADIO_CHANNEL 041E, script commands: queued onto the game thread); read 4 times a
        // second. A passenger whose station differs from the driver's is tuned to it. The game tunes with a short delay
        // (the station reads the old value until then) and a second SET_RADIO_CHANNEL restarts it, so a station asked for
        // is not asked again for 3 s unless the driver moves on to another one.
        std::atomic<int> g_radio{-1};       // this game's station (-1: not read yet)
        std::atomic<int> g_radioSets{0};    // diagnostics: times a passenger was tuned to the driver's station
        Clock::time_point g_radioRead{}, g_radioSet{};
        int g_radioAsked = -1;              // the station last asked for (net thread)

        void readRadio(Clock::time_point now)
        {
            if (now - g_radioRead < std::chrono::milliseconds(250))
                return;
            g_radioRead = now;
            script::call(0x051E, {Arg::out()}, [](const script::Result &r) {
                if (r.ok && !r.out.empty())
                    g_radio.store(r.out[0].asInt(), std::memory_order_relaxed);
            });
        }

        // me: a passenger of a car a puppet drives; tune to that player's station
        void followRadio(const puppet::LocalState &me, Clock::time_point now)
        {
            if (!me.inVehicle || me.car.driver || me.car.driverPuppet < 0)
                return;
            for (int id = 0; id < kMaxPlayers; ++id)
            {
                const Remote &r = g_remotes[id];
                if (id == g_myId || !r.active || r.puppet != me.car.driverPuppet || !r.hasCar || !r.car.driver || r.car.radio < 0)
                    continue;
                const int want = r.car.radio, have = g_radio.load(std::memory_order_relaxed);
                if (have < 0 || have == want || (want == g_radioAsked && now - g_radioSet < std::chrono::seconds(3)))
                    return;
                g_radioSet = now, g_radioAsked = want;
                script::call(0x041E, {Arg::integer(want)}, [](const script::Result &r) {
                    if (r.ok)
                        g_radioSets.fetch_add(1, std::memory_order_relaxed);
                });
                return;
            }
        }

        void applyRemotes()
        {
            for (int id = 0; id < kMaxPlayers; ++id)
            {
                Remote &r = g_remotes[id];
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
                if (!r.state.inVehicle)
                    puppet::setTarget(r.puppet, r.state.x, r.state.y, r.state.z);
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
                    const int d = r.car.driverId;
                    const bool mine = !c.driver && d == g_myId;
                    const int dp = !c.driver && d >= 0 && d < kMaxPlayers && d != g_myId ? g_remotes[d].puppet : -1;
                    if (c.driver || mine || dp >= 0)
                        puppet::setCar(r.puppet, &c, mine, dp);
                }
                else if (!r.state.inVehicle)
                    puppet::setCar(r.puppet, nullptr);
                if (r.hasLook && r.look.lookVersion != r.lookApplied && !r.state.inVehicle)
                    if (puppet::setLook(r.puppet, r.look.clothes, r.look.character))
                        r.lookApplied = r.look.lookVersion;
            }
        }

        void receive()
        {
            uint8_t buf[1500];
            for (;;)
            {
                sockaddr_in from{};
                socklen_t fl = sizeof from;
                const int n = (int)recvfrom(g_sock, (char *)buf, sizeof buf, 0, (sockaddr *)&from, &fl);
                if (n <= 0)
                    return;
                Header h;
                if (n < (int)sizeof h)
                {
                    ++g_bad;
                    continue;
                }
                std::memcpy(&h, buf, sizeof h);
                if (h.magic != kMagic || h.version != kVersion)
                {
                    ++g_bad;
                    continue;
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
                        continue;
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
                            continue;
                        }
                        const Header w = header(kWelcome, cid);
                        sendTo(&w, sizeof w, from);
                        continue;
                    }
                    if (cid < 0)
                        continue;
                    Remote &r = g_remotes[cid];
                    r.heard = Clock::now();
                    if (h.type == kBye)
                    {
                        r.active = false;
                        r.hasState = r.hasLook = false;
                        continue;
                    }
                    // a client speaks only for itself; the id is the seat, whatever the packet says
                    buf[offsetof(Header, id)] = (uint8_t)cid;
                    if (h.type == kHit && n == (int)(sizeof(Header) + sizeof(networld::Hit)))
                    {
                        networld::Hit hit;
                        std::memcpy(&hit, buf + sizeof(Header), sizeof hit);
                        if (hit.owner == 0)
                            networld::hitReceived(hit);
                        else if (hit.owner < kMaxPlayers && g_remotes[hit.owner].active)
                            sendTo(buf, (size_t)n, g_remotes[hit.owner].addr), ++g_relayed;
                        continue;
                    }
                    if (h.type == kWorld && n >= (int)sizeof(Header) + 1)
                    {
                        const size_t cnt = std::min<size_t>(buf[sizeof(Header)], (size_t)(n - (int)sizeof(Header) - 1) / sizeof(networld::Rec));
                        networld::received(cid, reinterpret_cast<const networld::Rec *>(buf + sizeof(Header) + 1), cnt);
                        for (int id = 1; id < kMaxPlayers; ++id)
                            if (id != cid && g_remotes[id].active)
                                sendTo(buf, (size_t)n, g_remotes[id].addr), ++g_relayed;
                        continue;
                    }
                    if (h.type == kState && n == (int)sizeof(StateMsg))
                        std::memcpy(&r.state, buf, sizeof(StateMsg)), r.hasState = true, ++r.states;
                    else if (h.type == kLook && n == (int)sizeof(LookMsg))
                        std::memcpy(&r.look, buf, sizeof(LookMsg)), r.hasLook = true, ++r.looks;
                    else if (h.type == kCar && n == (int)sizeof(CarMsg))
                        std::memcpy(&r.car, buf, sizeof(CarMsg)), r.hasCar = true;
                    else
                        continue;
                    for (int id = 1; id < kMaxPlayers; ++id)
                        if (id != cid && g_remotes[id].active)
                            sendTo(buf, (size_t)n, g_remotes[id].addr), ++g_relayed;
                    continue;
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
                    continue;
                }
                // client: only the host talks to us
                if (!sameAddr(from, g_hostAddr))
                    continue;
                if (h.type == kWelcome)
                {
                    if (g_myId != h.id)
                        g_myId = h.id, g_status = "joined as player " + std::to_string(g_myId), g_note = "connected";
                    continue;
                }
                if (h.type == kFull)
                {
                    g_status = "the game is full";
                    continue;
                }
                if (h.type == kBye)
                {
                    g_status = "the host closed the game";
                    for (Remote &r : g_remotes)
                        r.active = false, r.hasState = false;
                    continue;
                }
                if (h.type == kWorld && n >= (int)sizeof(Header) + 1 && h.id < kMaxPlayers && h.id != g_myId)
                {
                    const size_t cnt = std::min<size_t>(buf[sizeof(Header)], (size_t)(n - (int)sizeof(Header) - 1) / sizeof(networld::Rec));
                    networld::received(h.id, reinterpret_cast<const networld::Rec *>(buf + sizeof(Header) + 1), cnt);
                    continue;
                }
                if (h.type == kHit && n == (int)(sizeof(Header) + sizeof(networld::Hit)))
                {
                    networld::Hit hit;
                    std::memcpy(&hit, buf + sizeof(Header), sizeof hit);
                    if (hit.owner == g_myId)
                        networld::hitReceived(hit);
                    continue;
                }
                if (h.id >= kMaxPlayers || h.id == g_myId)
                    continue;
                Remote &r = g_remotes[h.id];
                r.active = true;
                r.heard = Clock::now();
                if (h.type == kState && n == (int)sizeof(StateMsg))
                {
                    std::memcpy(&r.state, buf, sizeof(StateMsg)), r.hasState = true, ++r.states;
                }
                else if (h.type == kLook && n == (int)sizeof(LookMsg))
                    std::memcpy(&r.look, buf, sizeof(LookMsg)), r.hasLook = true, ++r.looks;
                else if (h.type == kCar && n == (int)sizeof(CarMsg))
                    std::memcpy(&r.car, buf, sizeof(CarMsg)), r.hasCar = true;
            }
        }

        void loop()
        {
            uint32_t seq = 0;
            auto lastLook = Clock::now() - std::chrono::seconds(10), lastHello = lastLook, lastWorld = lastLook;
            std::vector<networld::Rec> world;
            uint32_t lastLookVersion = 0;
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
                                others.push_back({id, g_remotes[id].state.x, g_remotes[id].state.y, g_remotes[id].state.z});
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
                            r.hasState = r.hasLook = false;
                            if (r.puppet >= 0)
                                puppet::setInput(r.puppet, puppet::NetInput{});
                        }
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
                        if (me.inVehicle)
                            readRadio(t0), followRadio(me, t0);
                        StateMsg s{};
                        s.h = header(kState, g_myId);
                        s.seq = ++seq;
                        s.x = me.x, s.y = me.y, s.z = me.z, s.cam = me.in.cam, s.health = me.health;
                        s.lx = me.in.lx, s.ly = me.in.ly, s.rx = me.in.rx, s.ry = me.in.ry, s.buttons = me.in.buttons;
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
                            car.radio = (int8_t)(me.car.driver ? g_radio.load(std::memory_order_relaxed) : -1);
                            if (!me.car.driver && me.car.driverPuppet >= 0)
                                for (int id = 0; id < kMaxPlayers; ++id)
                                    if (id != g_myId && g_remotes[id].active && g_remotes[id].puppet == me.car.driverPuppet)
                                        car.driverId = (int8_t)id;
                            std::memcpy(car.rot, me.car.rot, sizeof car.rot);
                            std::memcpy(car.pos, me.car.pos, sizeof car.pos);
                            std::memcpy(car.move, me.car.move, sizeof car.move);
                            std::memcpy(car.turn, me.car.turn, sizeof car.turn);
                            car.health = me.car.health;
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
                        if (g_host)
                        {
                            for (int id = 1; id < kMaxPlayers; ++id)
                                if (g_remotes[id].active)
                                {
                                    sendTo(&s, sizeof s, g_remotes[id].addr);
                                    if (me.inVehicle)
                                        sendTo(&car, sizeof car, g_remotes[id].addr);
                                    if (lookDue)
                                        sendTo(&l, sizeof l, g_remotes[id].addr);
                                }
                        }
                        else
                        {
                            sendTo(&s, sizeof s, g_hostAddr);
                            if (me.inVehicle)
                                sendTo(&car, sizeof car, g_hostAddr);
                            if (lookDue)
                                sendTo(&l, sizeof l, g_hostAddr);
                        }
                    }
                    applyRemotes();
                }
                std::this_thread::sleep_until(t0 + std::chrono::milliseconds(kTickMs));
            }
        }

        void stop()
        {
            if (!g_run.load())
                return;
            coopprofile::endSession();
            networld::setPlayers(false, -1, {});
            {
                std::lock_guard<std::mutex> lock(g_mu);
                const Header bye = header(kBye, g_myId < 0 ? 0 : g_myId);
                if (g_host)
                {
                    for (int id = 1; id < kMaxPlayers; ++id)
                        if (g_remotes[id].active)
                            sendTo(&bye, sizeof bye, g_remotes[id].addr);
                }
                else
                    sendTo(&bye, sizeof bye, g_hostAddr);
            }
            g_run.store(false);
            if (g_thread.joinable())
                g_thread.join();
            closeSocket(g_sock);
            g_sock = kNoSocket;
            std::lock_guard<std::mutex> lock(g_mu);
            for (Remote &r : g_remotes)
            {
                if (r.puppet >= 0)
                    puppet::setInput(r.puppet, puppet::NetInput{});
                r.active = r.hasState = r.hasLook = false; // puppets stay (reused on the next game), standing still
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
    int character() { return g_character; }
    void setCharacter(int c)
    {
        if (c >= 0 && c < (int)puppet::characters().size())
            g_character = c;
    }

    void install()
    {
        // net host [PORT] [CHARACTER] | net join ADDRESS[:PORT] [CHARACTER] | net leave | net status
        ps2control::addCommand("net", [](const std::string &args, ps2control::Reply reply) {
            char verb[16] = {}, a1[128] = {}, a2[32] = {};
            std::sscanf(args.c_str(), "%15s %127s %31s", verb, a1, a2);
            const std::string v = verb;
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
                char head[400];
                std::snprintf(head, sizeof head, "ok %s me=%d code=%s sent=%u received=%u relayed=%u bad=%u radio=%d tuned=%d note=%s", g_status.c_str(), g_myId,
                              g_code.empty() ? "-" : g_code.c_str(), g_sent, g_received, g_relayed, g_bad, g_radio.load(),
                              g_radioSets.load(), g_note.c_str());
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
                    if (r.hasCar)
                        std::snprintf(row, sizeof row, " radio=%d", r.car.radio), out += row;
                }
                return reply(out);
            }
            reply("error usage: net host [PORT] [CHARACTER] | net join CODE|local|ADDRESS[:PORT] [CHARACTER] | net leave | net status");
        });
    }
}

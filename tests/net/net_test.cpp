// [sa] Multiplayer without the game (docs/MULTIPLAYER.md): the packets (round trip, every cut-off length, changed and random bytes),
// addresses, the interpolation, and whole sessions over 127.0.0.1 with a made-up clock. Run by tools/net_check.py.
#include "net/acts.h"
#include "net/finder.h"
#include "net/firewall.h"
#include "net/garages.h"
#include "net/invite.h"
#include "net/reach.h"
#include "net/session.h"
#include "net/standing.h"
#include "net/streets.h"
#include "net/things.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <thread>

#ifdef _WIN32
extern "C" __declspec(dllimport) unsigned int __stdcall timeBeginPeriod(unsigned int); // not <windows.h>: its macros "near" and "far" are names in this file
#endif

using namespace sa_net;

static int g_failed = 0, g_checks = 0;
static void check(bool ok, const char *what)
{
    ++g_checks;
    if (!ok)
        ++g_failed;
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
}

static PlayerState walker(float x, float speed)
{
    PlayerState s;
    s.pos[0] = x, s.pos[1] = -1666.0f, s.pos[2] = 13.5f;
    s.vel[0] = speed;
    s.heading = -1.5f;
    s.weapon = 22, s.health = 100, s.armour = 50, s.fullHealth = 176;
    return s;
}
static PlayerState driver()
{
    PlayerState s = walker(100.0f, 20.0f);
    s.flags = PlayerState::InVehicle;
    s.follows = 8, s.how = PlayerState::OnFire, s.radio = 7, s.taken = 5, s.skin = 288, s.model = 411, s.carHealth = 987, s.colour[0] = 3, s.colour[1] = 126;
    s.quat[0] = 0.0f, s.quat[1] = 0.1f, s.quat[2] = 0.7f, s.quat[3] = std::sqrt(1.0f - 0.5f);
    return s;
}
static Message stateMessage(const PlayerState &s)
{
    Message m;
    m.type = Type::State;
    m.token = 0x12345678u;
    m.state = s;
    return m;
}

static void packets()
{
    std::printf("packets\n");
    bool sizes = true, cut = true;
    std::vector<std::vector<uint8_t>> all;
    for (int t = 1; t <= 13; ++t)
    {
        Message m = stateMessage(driver());
        m.type = static_cast<Type>(t);
        m.nonce = 7, m.gameVersion = 9, m.cookie = 0x1122334455667788ull, m.newToken = 5, m.playerId = 2, m.maxPlayers = 4;
        m.reason = Reason::Full, m.time = 1234, m.players = t == 10 ? 3 : 5;
        writeName(m.names[0], "Sweet"), writeName(m.names[2], "Big Smoke");
        m.seq = 77, m.event.from = 1, m.event.to = 2, m.event.count = 3, m.event.id = 0xABCDEF01u, m.event.whole = 1, m.event.value[0] = 4;
        m.clock = {1, 23, 59, 8, 4}, m.rules = PlayersHurt;
        m.crowd.from = 2, m.crowd.time = 99;
        if (t == 13)
            for (int k = 0; k < 28; ++k)
            {
                CrowdOne e;
                e.id = static_cast<uint16_t>(k), e.flags = k & 1 ? CrowdOne::Car : 0, e.model = k & 1 ? 411 : 105, e.pos[0] = 1.5f, e.vel[1] = -3.0f;
                m.crowd.all.push_back(e);
            }
        const std::vector<uint8_t> d = encodeMessage(m);
        Message r;
        sizes = sizes && d.size() == messageBytes(m.type) + m.crowd.all.size() * kCrowdOneBytes + (m.type == Type::Event ? 4 * m.event.count : 0) && d.size() <= kMaxBytes && decodeMessage(d.data(), d.size(), r) == Decoded::Ok && r.type == m.type &&
                encodeMessage(r) == d;
        for (size_t n = 0; n < d.size(); ++n)
            cut = cut && decodeMessage(d.data(), n, r) == Decoded::Bad;
        std::vector<uint8_t> longer = d;
        longer.push_back(0);
        cut = cut && decodeMessage(longer.data(), longer.size(), r) == Decoded::Bad;
        all.push_back(d);
    }
    check(sizes, "every message: its length, and the same bytes after decode + encode");
    check(cut, "every shorter length and one byte more: refused");
    check(all[0].size() > all[1].size() && all[0].size() > all[2].size() && all[8].size() > all[9].size(), "the answer to a stranger is smaller than its question");

    Message r;
    const PlayerState s = driver();
    const std::vector<uint8_t> d = encodeMessage(stateMessage(s));
    decodeMessage(d.data(), d.size(), r);
    check(r.token == 0x12345678u && r.state.skin == 288 && r.state.radio == 7 && r.state.taken == 5 && r.state.follows == 8 && r.state.how == PlayerState::OnFire && r.state.model == 411 && r.state.carHealth == 987 && r.state.health == 100 && r.state.armour == 50 && r.state.fullHealth == 176 && r.state.pos[1] == s.pos[1] && r.state.vel[0] == 20.0f &&
              r.state.colour[1] == 126 && std::fabs(r.state.quat[2] - 0.7f) < 1e-4f,
          "a State's fields survive");
    { // [sa fork] an Event is as long as its values need
        Message m;
        m.type = Type::Event, m.seq = 5, m.event.from = 1, m.event.id = 6;
        bool fits = true;
        for (int count = 0; count <= kMaxEventValues; ++count)
        {
            m.event.count = static_cast<uint8_t>(count), m.event.whole = static_cast<uint16_t>((1u << count) - 1);
            for (int k = 0; k < count; ++k)
                m.event.value[k] = 0xFFFFFF00u + static_cast<uint32_t>(k);
            std::vector<uint8_t> e = encodeMessage(m);
            Message got;
            fits = fits && e.size() == kHeaderBytes + 16 + 4u * static_cast<size_t>(count) && decodeMessage(e.data(), e.size(), got) == Decoded::Ok && std::equal(m.event.value, m.event.value + kMaxEventValues, got.event.value);
            for (int says = 0; says < 256; ++says) // a count that is not the one of its length
                if (e[kHeaderBytes + 6] = static_cast<uint8_t>(says); says != count)
                    fits = fits && decodeMessage(e.data(), e.size(), got) == Decoded::Bad;
        }
        check(fits, "an event carries the values it uses and no more; another count than its length says is refused");
    }
    { // [sa fork] a driver whose passengers see the cinematic camera
        PlayerState on = s;
        on.shows = true, on.view.shot = 200, on.view.off[0] = -120.25f, on.view.off[1] = 3.5f, on.view.off[2] = 0.75f, on.view.fov = 33.5f;
        on.view.front[0] = 0.6f, on.view.front[1] = 0.0f, on.view.front[2] = -0.8f, on.view.up[0] = 0.8f, on.view.up[1] = 0.0f, on.view.up[2] = 0.6f;
        const std::vector<uint8_t> packet = encodeMessage(stateMessage(on));
        Message got;
        bool ok = packet.size() == kStateBytes + kViewBytes && decodeMessage(packet.data(), packet.size(), got) == Decoded::Ok && got.state.shows && got.state.radio == 7 && got.state.view.shot == 200 && std::fabs(got.state.view.fov - 33.5f) < 0.011f;
        for (int k = 0; k < 3; ++k)
            ok = ok && std::fabs(got.state.view.off[k] - on.view.off[k]) < 0.011f && std::fabs(got.state.view.front[k] - on.view.front[k]) < 1e-4f && std::fabs(got.state.view.up[k] - on.view.up[k]) < 1e-4f;
        check(ok && encodeMessage(got) == packet && !r.state.shows && d.size() == kStateBytes, "a driver's cinematic camera arrives; without one a State is as long as it was");
        ok = true;
        for (size_t n = 0; n < packet.size(); ++n)
            ok = ok && decodeMessage(packet.data(), n, got) == Decoded::Bad;
        std::vector<uint8_t> other = packet;
        other.push_back(0), ok = ok && decodeMessage(other.data(), other.size(), got) == Decoded::Bad;
        other = d, other.resize(kStateBytes + kViewBytes), ok = ok && decodeMessage(other.data(), other.size(), got) == Decoded::Bad; // it does not say so
        check(ok, "cut off, longer, or as long without saying so: refused");
        ok = validState(on);
        PlayerState bad = on;
        bad.seat = 1, bad.ride = 3, ok = ok && !validState(bad);
        bad = on, bad.flags = 0, ok = ok && !validState(bad);
        bad = on, bad.view.off[1] = 301.0f, ok = ok && !validState(bad);
        bad = on, bad.view.front[0] = 0.0f, bad.view.front[2] = 0.0f, ok = ok && !validState(bad);
        bad = on, bad.view.up[0] = 0.6f, bad.view.up[2] = -0.8f, ok = ok && !validState(bad);
        bad = on, bad.view.fov = 4.0f, ok = ok && !validState(bad);
        bad = on, bad.view.fov = std::numeric_limits<float>::quiet_NaN(), ok = ok && !validState(bad);
        check(ok, "a camera on foot, of a passenger, far away, or one that looks nowhere: refused");
        std::minstd_rand rnd(5);
        size_t taken = 0;
        ok = true;
        for (int i = 0; i < 100000; ++i)
        {
            other = packet;
            for (unsigned k = 1 + rnd() % 3; k; --k)
                other[kStateBytes + rnd() % kViewBytes] = static_cast<uint8_t>(rnd() >> 8);
            if (decodeMessage(other.data(), other.size(), got) == Decoded::Ok)
                ++taken, ok = ok && got.state.view.valid();
        }
        check(ok && taken > 1000, "100000 damaged cameras: what is taken is valid");
    }
    { // [sa fork] on foot on another player's vehicle: the place on it instead of the car's fields
        PlayerState on = s;
        on.flags = PlayerState::Aiming, on.how = PlayerState::Upon | PlayerState::Jetpack << 2, on.ride = 5, on.on[0] = -1.5f, on.on[1] = -9.25f, on.on[2] = 2.75f;
        const std::vector<uint8_t> packet = encodeMessage(stateMessage(on));
        Message got;
        check(decodeMessage(packet.data(), packet.size(), got) == Decoded::Ok && got.state.pose() == PlayerState::Jetpack && got.state.ride == 5 && std::fabs(got.state.on[0] + 1.5f) < 0.011f && std::fabs(got.state.on[1] + 9.25f) < 0.011f && std::fabs(got.state.on[2] - 2.75f) < 0.011f, "a place on another player's vehicle arrives");
        on.ride = on.id;
        check(!validState(on), "nobody stands on their own by this");
    }
    { // [sa fork] what a person of the streets holds, whom it aims at, what it fired; a car has its colours there
        Message m = stateMessage(driver());
        m.type = Type::Crowd, m.crowd.from = 1;
        CrowdOne man, car;
        man.id = 3, man.model = 280, man.type = 6, man.weapon = 22, man.target = kMaxPlayers, man.shots = 15;
        man.acts = CrowdOne::AllActs, man.combo = 14, man.move = 4, man.swings = 9;
        car.id = 4, car.model = 596, car.flags = CrowdOne::Car | CrowdOne::DriverDead, car.type = 6, car.colour[0] = 250, car.colour[1] = 251;
        car.driver = 399, car.shooters = 10, car.target = CrowdOne::kAhead, car.shots = 3;
        m.crowd.all = {man, car};
        std::vector<uint8_t> c = encodeMessage(m);
        Message b;
        const bool read = decodeMessage(c.data(), c.size(), b) == Decoded::Ok && b.crowd.all.size() == 2;
        const CrowdOne one = read ? b.crowd.all[0] : CrowdOne{}, two = read ? b.crowd.all[1] : CrowdOne{};
        check(one.type == 6 && one.weapon == 22 && one.target == kMaxPlayers && one.shots == 15 && one.colour[0] == 0 && two.type == 6 && two.colour[0] == 250 && two.colour[1] == 251 &&
                  two.weapon == 0 && two.flags == car.flags,
              "a person of the streets: weapon, target and shots survive; a car: its colours");
        const size_t at = c.size() - 2 * kCrowdOneBytes;
        const auto with = [&](size_t byte, uint8_t v) {
            std::vector<uint8_t> x = c;
            x[at + byte] = v;
            return decodeMessage(x.data(), x.size(), b) == Decoded::Ok;
        };
        check(one.acts == CrowdOne::AllActs && one.combo == 14 && one.move == 4 && one.swings == 9 && one.driver == 0 && two.acts == 0 && two.swings == 0 && !with(7, 0x80 | 0x12), "a person who lies there, burns, crouches, cowers, hits: it arrives, in place of a driver");
        check(two.driver == 399 && two.shooters == 10 && two.target == CrowdOne::kAhead && two.shots == 3 && one.shooters == 0 && !with(kCrowdOneBytes + 7, 0x95) && !with(kCrowdOneBytes + 6, 0xFF), "a car somebody shoots out of: who, at whom, how often; a target or a driver there is none of: refused");
        check(with(2, CrowdOne::OfScript) && b.crowd.all[0].flags == CrowdOne::OfScript, "a person whom the mission made: the flag arrives");
        check(with(9, CrowdOne::kAhead) && !with(9, kMaxPlayers + 1) && !with(8, kLastWeapon + 1) && !with(3, 32) && !with(2, 0x20) && !with(2, 0x40) && !with(2, 0x80) && !with(kCrowdOneBytes + 2, 0xC1) && with(kCrowdOneBytes + 2, 0x61), "a target, weapon, type or flag there is none of: refused");
    }
    bool named = true;
    for (uint32_t pick = 0; pick < 100000; ++pick)
        named = named && !randomName(pick * 43691u).empty() && playerNameFrom(randomName(pick * 43691u)) == randomName(pick * 43691u);
    check(named, "a name made up for a player is a valid one");
    const uint8_t known[16] = {0x53, 0x41, 0x6E, 0x74, kProtocol, 0, 7, 0, 0x78, 0x56, 0x34, 0x12, 0, 0, 22, 0};
    check(std::equal(known, known + 16, d.begin()), "the byte order is little endian on this computer too");

    auto refused = [](PlayerState x) {
        const std::vector<uint8_t> e = encodeMessage(stateMessage(x));
        Message m;
        return decodeMessage(e.data(), e.size(), m) == Decoded::Bad;
    };
    const float bad[] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(), 1e9f, -1e9f};
    bool ok = true;
    for (float v : bad)
        for (int f = 0; f < 7; ++f)
        {
            PlayerState x = driver();
            (f < 3 ? x.pos[f] : f < 6 ? x.vel[f - 3] : x.heading) = v;
            ok = ok && refused(x);
        }
    check(ok, "NaN, infinity and far-off positions, speeds and headings: refused");
    PlayerState x = driver();
    x.id = kMaxPlayers, ok = refused(x);
    x = driver(), x.weapon = 47, ok = ok && refused(x);
    x = driver(), x.radio = kRadioOff, ok = ok && !refused(x);
    for (int radio = kRadioOff + 1; radio < 256; ++radio)
        x.radio = static_cast<uint8_t>(radio), ok = ok && refused(x);
    x = driver(), x.model = 399, ok = ok && refused(x);
    x = driver(), x.model = 612, ok = ok && refused(x);
    x = driver(), x.steer(0.42f), x.flags |= PlayerState::Braking, ok = ok && !refused(x) && std::fabs(x.steered() - 0.4f) < 0.001f;
    x.steer(-9.0f), ok = ok && !refused(x) && std::fabs(x.steered() + 0.7f) < 0.001f && x.flags & PlayerState::Braking && x.flags & PlayerState::InVehicle;
    x = driver(), x.flags = 0x8000 | PlayerState::InVehicle, ok = ok && refused(x); // no such step
    x = driver(), x.flags = 0x4000, ok = ok && refused(x);                          // on foot
    x = driver(), x.flags = PlayerState::Braking, ok = ok && refused(x);
    for (float &q : x.quat)
        q = 0;
    x.flags = PlayerState::InVehicle, ok = ok && refused(x);
    x = driver(), x.seat = 1, x.ride = kMaxPlayers, ok = ok && refused(x);
        x = driver(), x.seat = 1, x.ride = x.id, ok = ok && !refused(x) && !x.rides(); // in its own car as a passenger: somebody of that game's drives
    x = driver(), x.aim[0] = 9, ok = ok && !refused(x);          // the aim is cut to its range before it leaves
    x = driver(), x.flags |= PlayerState::Through, ok = ok && !refused(x); // has finished a race and drives on
    x.flags |= PlayerState::Watching, ok = ok && refused(x);               // who watches has no car
    x.flags = PlayerState::Watching, ok = ok && refused(x);                // and is never solid
    x.flags = PlayerState::Watching | PlayerState::Through, ok = ok && !refused(x);
    x.flags |= PlayerState::Firing, ok = ok && refused(x);
    check(ok, "player, weapon and vehicle numbers, flags and rotations outside the game's: refused");

    // anything at all: never a crash (the build has the address and undefined behaviour checks on where the compiler has them), and
    // whatever is taken is valid
    std::minstd_rand rnd(1);
    size_t taken = 0;
    ok = true;
    for (int i = 0; i < 400000; ++i)
    {
        std::vector<uint8_t> e;
        if (i & 1)
        {
            e = all[rnd() % all.size()];
            for (unsigned k = 1 + rnd() % 6; k; --k)
                e[12 + rnd() % (e.size() - 12)] = static_cast<uint8_t>(rnd() >> 8);
        }
        else
        {
            e.resize(rnd() % 200);
            for (uint8_t &b : e)
                b = static_cast<uint8_t>(rnd() >> 8);
        }
        Message m;
        if (decodeMessage(e.data(), e.size(), m) != Decoded::Ok)
            continue;
        ++taken;
        ok = ok && (m.type != Type::State || validState(m.state)) && (m.type != Type::Welcome || m.playerId < kMaxPlayers);
    }
    check(ok && taken > 1000, "400000 random and damaged datagrams: what is taken is valid");
}

static std::string hexOf(const uint8_t *p, size_t n)
{
    std::string s;
    char b[3];
    for (size_t i = 0; i < n; ++i)
        std::snprintf(b, sizeof b, "%02x", p[i]), s += b;
    return s;
}
static void sealing()
{
    std::printf("encryption\n");
    // RFC 8439 2.4.2 (cipher) with the key 00..1f and the nonce 000000000000004a00000000
    Key k;
    for (size_t i = 0; i < 32; ++i)
        k[i] = static_cast<uint8_t>(i);
    const uint8_t nonce[12] = {0, 0, 0, 0, 0, 0, 0, 0x4a, 0, 0, 0, 0};
    const std::string sun = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    std::vector<uint8_t> t(sun.begin(), sun.end());
    seal::chacha(k, nonce, t.data(), t.size());
    check(hexOf(t.data(), 16) == "6e2e359a2568f98041ba0728dd0d6981" && hexOf(t.data() + 112, 2) == "874d", "the cipher gives the numbers of RFC 8439");
    // RFC 8439 2.5.2
    const uint8_t pk[32] = {0x85, 0xd6, 0xbe, 0x78, 0x57, 0x55, 0x6d, 0x33, 0x7f, 0x44, 0x52, 0xfe, 0x42, 0xd5, 0x06, 0xa8,
                            0x01, 0x03, 0x80, 0x8a, 0xfb, 0x0d, 0xb2, 0xfd, 0x4a, 0xbf, 0xf6, 0xaf, 0x41, 0x49, 0xf5, 0x1b};
    const std::string cfrg = "Cryptographic Forum Research Group";
    check(hexOf(seal::poly1305(pk, std::vector<uint8_t>(cfrg.begin(), cfrg.end())).data(), 16) == "a8061dc1305136c6c22b8baf0c0127a9", "the tag too");
    // RFC 8439 A.3 #7 to #11: the corners of the arithmetic
    auto corner = [](const char *r, const char *m) {
        auto bytes = [](const char *h) {
            std::vector<uint8_t> v;
            for (; *h; h += 2)
            {
                unsigned b = 0;
                std::sscanf(h, "%2x", &b);
                v.push_back(static_cast<uint8_t>(b));
            }
            return v;
        };
        std::vector<uint8_t> key = bytes(r);
        key.resize(32, 0);
        return hexOf(seal::poly1305(key.data(), bytes(m)).data(), 16);
    };
    const char *one = "01000000000000000000000000000000";
    check(corner(one, "fffffffffffffffffffffffffffffffff0ffffffffffffffffffffffffffffff11000000000000000000000000000000") == "05000000000000000000000000000000" &&
              corner(one, "fffffffffffffffffffffffffffffffffbfefefefefefefefefefefefefefefe01010101010101010101010101010101") == "00000000000000000000000000000000" &&
              corner("02000000000000000000000000000000", "fdffffffffffffffffffffffffffffff") == "faffffffffffffffffffffffffffffff",
          "also where its numbers roll over");
    // RFC 4231 #2, and PBKDF2-HMAC-SHA256 "password" / "salt", 2 rounds
    check(hexOf(seal::Hmac(reinterpret_cast<const uint8_t *>("Jefe"), 4).add("what do ya want for nothing?", 28).done().data(), 8) == "5bdcc146bf60754e", "HMAC: RFC 4231");
    check(hexOf(seal::stretch("password", reinterpret_cast<const uint8_t *>("salt"), 4, 2).data(), 8) == "ae4d0c95af6b46d3", "PBKDF2: the known answer");

    const std::vector<uint8_t> plain = encodeMessage(stateMessage(driver()));
    const std::vector<uint8_t> c = seal::sealUp(k, 7, plain, kHeaderBytes);
    std::vector<uint8_t> back;
    uint64_t n = 0;
    bool ok = seal::openSealed(k, c.data(), c.size(), kHeaderBytes, n, back) && back == plain && n == 7;
    for (size_t i = 0; i < c.size(); ++i)
    {
        std::vector<uint8_t> d = c;
        d[i] ^= 4;
        ok = ok && !seal::openSealed(k, d.data(), d.size(), kHeaderBytes, n, back) && !seal::openSealed(k, c.data(), i, kHeaderBytes, n, back);
    }
    check(ok, "a changed byte anywhere, or a shorter datagram: refused");
    Replay w;
    ok = w.fresh(1) && w.fresh(5) && !w.fresh(5) && w.fresh(3) && !w.fresh(3) && !w.fresh(1) && w.fresh(100) && !w.fresh(36) && w.fresh(37) && !w.fresh(0);
    check(ok, "a repeated datagram is refused, a late one is taken once");
}

static void addresses()
{
    std::printf("addresses\n");
    Address a;
    check(parseAddress("192.168.1.20:7777", false, a) && a.ip == 0xC0A80114u && a.port == 7777, "192.168.1.20:7777");
    check(parseAddress("localhost:1", false, a) && a.ip == 0x7F000001u, "localhost:1");
    check(parseAddress("7777", true, a) && a.ip == 0 && a.port == 7777, "a port alone, to host");
    bool ok = true;
    for (const char *t : {"", "7777", ":7777", "1.2.3.4", "1.2.3.4:", "1.2.3.4:0", "1.2.3.4:65536", "1.2.3:5", "1.2.3.256:5", "1.2.3.4.5:6", "a.b:5", "1.2.3.4:5x",
                          "0.0.0.0:5", "1.2.3.4: 5", "-1.2.3.4:5"})
        ok = ok && !parseAddress(t, false, a);
    check(ok && !parseAddress(":7777", true, a), "what is no address is refused");

    Invite in, back;
    in.at = {{0xC0A80114u, 7777}, {0x64656667u, 7778}}, in.code = "ABCD2345", in.version = "0.1.2";
    const std::string text = inviteText(in);
    const auto same = [&] { return back.at == in.at && back.code == in.code && back.version == in.version; };
    check(parseInvite(text, back) && same(), "an invite comes back as it was sent");
    std::string line = "[21:04] pickle: \"" + text + "\" :)";
    std::replace(line.begin(), line.end(), '\n', ' ');
    check(parseInvite(line, back) && same(), "also out of a chat, in one line");
    check(parseInvite("192.168.1.20", back) && back.at.size() == 1 && back.at[0].port == 7777 && back.code.empty(), "an address alone is an invite too");
    check(!parseInvite("", back) && !parseInvite("see you at 21:00, code red", back) && !parseInvite(std::string(5000, '.'), back), "other text is none");
    check(parseInvite("1.1.1.1 1.1.1.1 1.1.1.2 1.1.1.3 1.1.1.4 1.1.1.5 code: " + std::string(90, 'x'), back) && back.at.size() == kInviteAddresses && back.code.size() == 32,
          "a long one is cut off");
    { // [sa fork] our join code: the router's address and the code in one
        const Address pub{(81u << 24) | (2u << 16) | (33u << 8) | 4u, 7777};
        std::string lower = joinCodeText(pub, "K7M2PQRS");
        for (char &c : lower)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        check(parseInvite("ABCDE-FGH23-K7M2-PQRS", back) && back.fromJoinCode && back.code == "K7M2PQRS" && parseInvite(joinCodeText(pub, "K7M2PQRS"), back) && back.fromJoinCode && back.at.size() == 1 && back.at[0] == pub && back.code == "K7M2PQRS" &&
                  parseInvite(lower, back) && back.at[0] == pub && parseInvite("join: " + joinCodeText(pub, "ABCD2345EFGH") + " ok", back) && back.code == "ABCD2345EFGH" &&
                  parseInvite(joinCodeText(pub, ""), back) && back.code.empty() && !parseInvite("Everything-is fine", back),
              "our join code holds the address and the code");
        const std::string sixteen = joinCodeText(pub, "K7M2PQRS");
        const auto reads = [&](const std::string &t, const Address &at) { return parseInvite(t, back) && back.fromJoinCode && back.at.size() == 1 && back.at[0] == at && back.code == "K7M2PQRS"; };
        std::string bare, spaced = sixteen;
        for (char c : sixteen)
            if (c != '-')
                bare += c;
        std::replace(spaced.begin(), spaced.end(), '-', ' ');
        check(bare.size() == kJoinCodeLetters && sixteen.size() == 19 && sixteen.substr(10) == "K7M2-PQRS", "it has 16 letters and digits, the secret last");
        check(reads(bare, pub) && reads(spaced, pub) && reads(" " + sixteen + "\r\n", pub) && reads("here: \"" + sixteen + "\". come", pub) && reads("use " + bare + " now", pub),
              "read without its dashes, with spaces for them, and out of a message");
        bool ports = true;
        for (const Address a : {Address{pub.ip, 7777}, Address{pub.ip, 7784}, Address{0xDFFFFFFFu, 8032}, Address{0x01000000u, 7777}})
            ports = ports && joinCodeText(a, "K7M2PQRS").size() == 19 && reads(joinCodeText(a, "K7M2PQRS"), a);
        for (const Address a : {Address{pub.ip, 8033}, Address{pub.ip, 7776}, Address{pub.ip, 1}, Address{pub.ip, 65535}}) // the longer form
            ports = ports && joinCodeText(a, "K7M2PQRS").size() == 21 && reads(joinCodeText(a, "K7M2PQRS"), a);
        check(ports, "the host's usual ports fit; another one makes it longer and is read as well");
        bool random = true;
        for (int i = 0; i < 2000; ++i)
        {
            const std::string c = freshCode();
            const Address a{0x01000000u + static_cast<uint32_t>(i) * 1870001u % 0xDE000000u, static_cast<uint16_t>(kDefaultPort + i % 256)};
            random = random && parseInvite(joinCodeText(a, c), back) && back.at[0] == a && back.code == c;
        }
        check(random, "2000 addresses, ports and codes come back");
        check(!parseInvite("our responsibilities", back) && !parseInvite("join with this code", back) && !parseInvite("ABCD-2345-EFGH", back) && !parseInvite("K7M2-PQRS", back) &&
                  !parseInvite("AAAA-AAAA-K7M2-PQRS", back), "words, a shorter code and an impossible address are none");
        check(secretOf(sixteen) == "K7M2PQRS" && secretOf("k7m2-pqrs") == "K7M2PQRS" && secretOf("").empty(), "typed as the code of a game in the list: its secret counts");
    }
    constexpr int64_t now = 1800000000, minute = 60;
    check(codeSecondsLeft(now - 18 * minute, now) == 42 * minute && codeSecondsLeft(now - 59 * minute, now) == minute && !codeSecondsLeft(now - 60 * minute, now), "a code for the internet is good for an hour");
    check(!codeSecondsLeft(0, now) && !codeSecondsLeft(now + 300 * minute, now) && !codeSecondsLeft(INT64_MIN, now) && codeSecondsLeft(now + 60, now) == kCodeSeconds, "no time, or one that lies ahead: run out; a clock that was set back a little is fine");
    const std::string code = freshCode();
    check(code.size() == 8 && cleanCode(code) == code && code.find_first_of("0O1IL") == std::string::npos && freshCode() != code, "a new code: eight letters nobody mixes up");

    Network n;
    check(usableNetwork("en0", 0xC0A80114u, 0xFFFFFF00u, false, n) && !n.vpn && n.everybody() == 0xC0A801FFu, "a home network: shown, and all of it can be asked");
    check(usableNetwork("bridge100", 0xAC140A01u, 0xFFFFFFF0u, false, n) && !n.vpn && n.everybody() == 0xAC140A0Fu, "an iPhone's hotspot: its own small network is asked");
    check(usableNetwork("ap0", 0xC0A82B01u, 0xFFFFFF00u, false, n) && !n.vpn, "an Android hotspot");
    check(usableNetwork("utun4", 0x6476FE7Bu, 0xFFFFFFFFu, true, n) && n.vpn && usableNetwork("{A1}", 0x6476FE7Bu, 0xFFC00000u, false, n) && n.vpn &&
              usableNetwork("ztabcdef12", 0x0A93110Au, 0xFFFFFF00u, false, n) && n.vpn,
          "Tailscale and ZeroTier are VPNs");
    check(!usableNetwork("rmnet_data2", 0x0A216304u, 0xFFFFFFF8u, false, n) && !usableNetwork("pdp_ip0", 0x0A216304u, 0xFFFFFFFFu, true, n) &&
              !usableNetwork("v4-rmnet_data2", 0xC0000004u, 0xFFFFFFFFu, true, n) && !usableNetwork("lo0", 0x7F000001u, 0xFF000000u, false, n) &&
              !usableNetwork("en5", 0xA9FE1234u, 0xFFFF0000u, false, n),
          "a mobile connection, this computer itself and made-up addresses are left out");
    check(!usableNetwork("|vEthernet (WSL (Hyper-V firewall))|Hyper-V Virtual Ethernet Adapter", 0xAC138001u, 0xFFFFF000u, false, n) &&
              !usableNetwork("|vEthernet (Default Switch)|Hyper-V Virtual Ethernet Adapter #2", 0xAC177001u, 0xFFFFF000u, false, n) &&
              !usableNetwork("docker0", 0xAC110001u, 0xFFFF0000u, false, n) &&
              usableNetwork("|vEthernet (Home)|Hyper-V Virtual Ethernet Adapter #3", 0xC0A81F1Au, 0xFFFFFF00u, false, n) && !n.vpn &&
              usableNetwork("|Local Area Connection* 10|Microsoft Wi-Fi Direct Virtual Adapter #2", 0xC0A88901u, 0xFFFFFF00u, false, n) && !n.vpn,
          "networks for virtual machines are left out, a shared network card and Windows' hotspot are not");
    const std::vector<Network> own = ownNetworks();
    const uint32_t first = localAddress();
    check(std::none_of(own.begin(), own.end(), [](const Network &x) { return x.ip >> 24 == 127; }) &&
              (!first || own.empty() || own[0].vpn || own[0].ip == first || std::none_of(own.begin(), own.end(), [&](const Network &x) { return x.ip == first && !x.vpn; })),
          "this computer's networks, the way to the internet first");
    std::printf("       %d networks, %d of them VPNs\n", static_cast<int>(own.size()), static_cast<int>(std::count_if(own.begin(), own.end(), [](const Network &x) { return x.vpn; })));
}

static void interpolation()
{
    std::printf("interpolation\n");
    { // [sa fork] The driver's cinematic camera, 30 frames a second, 60 to 100 ms on the way, every 10th State lost: 25 m/s, first a camera that
      // hangs beside the car, from 5 s on one at the roadside. The passenger's camera is the one or the other, never between them
        Interpolator in;
        Shots shots;
        std::minstd_rand rnd(9);
        struct Late { double at; PlayerState s; };
        std::vector<Late> wire;
        bool cuts = true;
        uint8_t first = 0;
        const auto cameraAt = [](float x, bool beside, float out[3]) { out[0] = beside ? x - 4.0f : 160.0f, out[1] = beside ? 3.0f : 12.0f, out[2] = beside ? 1.0f : 2.0f; };
        for (int i = 1; i <= 300; ++i)
        {
            PlayerState s = driver();
            const bool beside = i < 150;
            s.pos[0] = 25.0f * static_cast<float>(i) / 30.0f, s.pos[1] = 0, s.vel[0] = 25.0f;
            s.seq = static_cast<uint32_t>(2 * i), s.time = static_cast<uint32_t>(i * 1000.0 / 30.0);
            float eye[3];
            cameraAt(s.pos[0], beside, eye);
            for (int k = 0; k < 3; ++k)
                s.view.off[k] = eye[k] - s.pos[k], s.view.front[k] = s.pos[k] - eye[k];
            CarView::unit(s.view.front);
            s.view.up[0] = 0, s.view.up[1] = -s.view.front[2], s.view.up[2] = s.view.front[1], CarView::unit(s.view.up);
            s.shows = true, s.view.shot = shots.number(18, eye, s.view);
            if (i == 1)
                first = s.view.shot;
            if (i < 150)
                cuts = cuts && s.view.shot == first; // no cut while the camera moves with the car
            if (i == 150)
                cuts = cuts && s.view.shot != first;
            if (rnd() % 10)
                wire.push_back({i * 1000.0 / 30.0 + 60.0 + rnd() % 40, s});
        }
        double worst = 0, slip = 0;
        bool roadside = false, back = false;
        size_t next = 0;
        std::stable_sort(wire.begin(), wire.end(), [](const Late &x, const Late &y) { return x.at < y.at; });
        for (double now = 1000; now < 9900; now += 1000.0 / 60.0)
        {
            while (next < wire.size() && wire[next].at <= now)
                in.push(wire[next].s, wire[next].at), ++next;
            PlayerState o;
            if (!in.sample(now, o) || !o.shows)
                continue;
            float eye[3], want[2][3];
            for (int k = 0; k < 3; ++k)
                eye[k] = o.pos[k] + o.view.off[k];
            cameraAt(o.pos[0], true, want[0]), cameraAt(o.pos[0], false, want[1]);
            const auto off = [&eye](const float w[3]) { return static_cast<double>(std::hypot(eye[0] - w[0], eye[1] - w[1], eye[2] - w[2])); };
            const bool here = off(want[1]) < off(want[0]);
            back = back || (roadside && !here), roadside = roadside || here;
            worst = std::max(worst, std::min(off(want[0]), off(want[1])));
            slip = std::max(slip, static_cast<double>(std::fabs(std::hypot(o.view.front[0], o.view.front[1], o.view.front[2]) - 1.0f)));
        }
        std::printf("       furthest from where the driver had it: %.2f m\n", worst);
        check(cuts, "a new number at the cut, none while the camera moves with the car");
        check(roadside && !back && worst < 1.5 && slip < 0.001, "a passenger sees the driver's camera from the same place, and the cut in one step");
    }
    // 7 m/s, 30 States a second, 60 ms +- 40 ms on the way, every 10th lost, the sender's clock 5000 s off
    Interpolator in;
    std::minstd_rand rnd(3);
    struct Late { double at; PlayerState s; };
    std::vector<Late> wire;
    for (int i = 1; i <= 600; ++i)
    {
        PlayerState s = walker(7.0f * static_cast<float>(i) / 30.0f, 7.0f);
        s.seq = static_cast<uint32_t>(i), s.time = static_cast<uint32_t>(5000000 + i * 1000.0 / 30.0);
        if (rnd() % 10)
            wire.push_back({i * 1000.0 / 30.0 + 20.0 + rnd() % 80, s});
    }
    double worst = 0, jump = 0, last = -1;
    for (double now = 0; now < 19000; now += 1000.0 / 60.0)
    {
        for (Late &l : wire)
            if (l.at >= 0 && l.at <= now)
                in.push(l.s, now), l.at = -1;
        PlayerState o;
        if (now < 1000 || !in.sample(now, o))
            continue;
        worst = std::max(worst, std::fabs(7.0 * now / 1000.0 - o.pos[0]));
        if (last >= 0)
            jump = std::max(jump, std::fabs(o.pos[0] - last));
        last = o.pos[0];
    }
    std::printf("       behind by at most %.2f m at 7 m/s, the largest step %.2f m (even: 0.12 m)\n", worst, jump);
    check(worst < 1.2 && jump < 0.3, "a runner over a bad line stays close and does not jump");

    // a home line, 4 ms, that is 100 ms late for 5 s of every 15: close when it is quiet, and even when it changes
    {
        Interpolator h;
        double quiet = 0, uneven = 0, before = -1, step = -1, most = 0;
        struct On { double at; PlayerState s; };
        std::vector<On> line;
        for (int k = 1; k <= 60 * 45; ++k)
        {
            const double sent = k * 1000.0 / 60.0;
            PlayerState s = walker(static_cast<float>(sent / 100.0), 10.0f);
            s.seq = static_cast<uint32_t>(k), s.time = static_cast<uint32_t>(sent);
            line.push_back({sent + 4 + rnd() % 4 + (std::fmod(sent, 15000) > 10000 ? 100 : 0), s});
        }
        size_t next = 0;
        for (double now = 0; now < 44000; now += 1000.0 / 60.0)
        {
            while (next < line.size() && line[next].at <= now)
                h.push(line[next++].s, now);
            PlayerState s;
            if (now < 1000 || !h.sample(now, s))
                continue;
            const double phase = std::fmod(now, 15000), behind = now - s.pos[0] * 100.0;
            if (phase > 6000 && phase < 10000)
                quiet = std::max(quiet, behind);
            most = std::max(most, behind);
            if (before >= 0)
                step = s.pos[0] - before, uneven = std::max(uneven, std::fabs(step - 10.0 / 60.0));
            before = s.pos[0];
        }
        std::printf("       bursts: behind by %.0f ms when quiet, %.0f ms at most; a step differs by at most %.3f m from 0.167 m\n", quiet, most, uneven);
        check(quiet < 60 && most < 220 && uneven < 0.08, "a line with bursts: shown late only while they last, and without jerks");
    }

    { // [sa fork] sixty a second, then every second, then every fourth, sixty again; 20 ms +- 10 ms, 3 % lost: a car in a bend at 20 m/s
        Interpolator h;
        struct On { double at; PlayerState s; };
        std::vector<On> line;
        const auto place = [](double ms, float out[2]) { out[0] = static_cast<float>(40.0 * std::sin(ms / 2000.0)), out[1] = static_cast<float>(40.0 * std::cos(ms / 2000.0)); };
        for (int k = 1; k <= 60 * 40; ++k)
        {
            const int every = k < 600 ? 1 : k < 1200 ? 2 : k < 1800 ? 4 : 1;
            const double sent = k * 1000.0 / 60.0;
            if (k % every || rnd() % 100 < 3)
                continue;
            PlayerState s = walker(0, 0);
            place(sent, s.pos);
            s.vel[0] = static_cast<float>(20.0 * std::cos(sent / 2000.0)), s.vel[1] = static_cast<float>(-20.0 * std::sin(sent / 2000.0));
            s.seq = static_cast<uint32_t>(k), s.time = static_cast<uint32_t>(sent);
            line.push_back({sent + 20 + rnd() % 10, s});
        }
        std::stable_sort(line.begin(), line.end(), [](const On &x, const On &y) { return x.at < y.at; });
        double late[4] = {}, uneven = 0, wrong = 0, before[2] = {};
        size_t next = 0;
        for (double now = 0; now < 39900; now += 1000.0 / 60.0)
        {
            while (next < line.size() && line[next].at <= now)
                h.push(line[next].s, now), ++next;
            PlayerState s;
            if (now < 1000 || !h.sample(now, s))
                continue;
            const int part = static_cast<int>(now / 10000.0);
            if (std::fmod(now, 10000.0) > 5000)
                late[part] = std::max(late[part], h.delay());
            if (now > 1100)
                uneven = std::max(uneven, std::fabs(std::hypot(s.pos[0] - before[0], s.pos[1] - before[1]) - 20.0 / 60.0));
            before[0] = s.pos[0], before[1] = s.pos[1], wrong = std::max(wrong, std::fabs(std::hypot(s.pos[0], s.pos[1]) - 40.0));
        }
        std::printf("       60, 30, 15 and 60 a second: %.0f, %.0f, %.0f, %.0f ms late; a step differs by at most %.3f m from 0.333 m, %.2f m off the road\n", late[0], late[1], late[2], late[3], uneven, wrong);
        check(late[0] < 45 && late[1] > 45 && late[1] < 75 && late[2] > 95 && late[2] < 130 && late[3] < 45 && uneven < 0.12 && wrong < 0.3, "fewer States: shown as late as that needs, and no jerk when the rate changes");
    }

    Interpolator p(100);
    PlayerState a = walker(0, 0), b = walker(1, 0), o;
    a.seq = 1, a.time = 0, a.heading = 3.1f, b.seq = 2, b.time = 100, b.heading = -3.1f;
    p.push(a, 0), p.push(b, 100);
    p.sample(150, o);
    check(std::fabs(o.pos[0] - 0.5f) < 0.01f && std::fabs(std::fabs(o.heading) - kPi) < 0.02f, "half way between two, and the short way round for the heading");
    check(!p.push(a, 200), "an older State is dropped");
    b.seq = 3, b.time = 133, b.pos[0] = 500;
    p.push(b, 133);
    p.sample(133 + 100 - 5, o);
    check(o.pos[0] == 500.0f, "a teleport jumps, it does not glide");
    p.sample(5000, o);
    check(o.pos[0] == 500.0f && o.vel[0] == 0.0f, "no news: it stays where it was");

    // a player who left and came back before this game heard of it counts from one again (the long run with 8 games, 2026-12-16)
    Interpolator q(100);
    for (int k = 1; k <= 100; ++k)
        a.seq = static_cast<uint32_t>(k), a.time = static_cast<uint32_t>(k * 16), q.push(a, k * 16);
    PlayerState c = walker(900, 0);
    c.seq = 1, c.time = 2600;
    check(q.push(c, 2600) && q.sample(2701, o) && o.pos[0] == 900.0f, "left and back at once: the new place, not the old one");
    check(!q.push(c, 2610), "the same State twice is dropped");
    a.seq = 99, a.time = 99 * 16, q.push(a, 2616); // an old one that was long on its way
    c.seq = 2, c.time = 2632;
    check(q.push(c, 2632) && q.sample(2733, o) && o.pos[0] == 900.0f, "and a late one from before does not bring the old place back");
    for (int k = 101; k <= 2000; ++k)
        a.seq = static_cast<uint32_t>(k + 2000), a.time = 3000u + static_cast<uint32_t>(k * 16), q.push(a, 3000 + k * 16);
    c.seq = 1, c.time = 5; // its program was started anew: another clock
    check(q.push(c, 40000) && q.sample(40101, o) && o.pos[0] == 900.0f, "the same after its game was started anew");
}

// sessions on one made-up clock
struct World
{
    double now = 100000;
    std::vector<std::unique_ptr<Session>> s;
    Address host;
    double apart = 10; // metres from one player to the next
    int asleep = -1; // nobody polls this one: a phone with another app in front
    Session &add(uint32_t version = 1) { return s.push_back(std::make_unique<Session>(version)), *s.back(); }
    void run(double ms, bool still = false, double step = 1000.0 / 60.0)
    {
        for (const double end = now + ms; now < end; now += step)
        {
            for (size_t i = 0; i < s.size(); ++i)
            {
                if (static_cast<int>(i) == asleep)
                    continue;
                PlayerState p = walker(static_cast<float>(static_cast<double>(i) * apart) + (still ? 0.0f : 5.0f * static_cast<float>((now - 100000) / 1000.0)), still ? 0.0f : 5.0f);
                s[i]->poll(now, &p);
            }
            std::this_thread::sleep_for(std::chrono::microseconds(200)); // the clock is made up, the datagrams are not: let them arrive
        }
    }
};

// cars next to the players of a World
static std::vector<CrowdOne> street(size_t n)
{
    std::vector<CrowdOne> cars(n);
    for (size_t i = 0; i < n; ++i)
        cars[i].id = static_cast<uint16_t>(i), cars[i].flags = CrowdOne::Car, cars[i].model = 420, cars[i].pos[0] = static_cast<float>(i), cars[i].pos[1] = -1666.0f;
    return cars;
}

static void sessions()
{
    std::printf("sessions over 127.0.0.1\n");
    World w;
    std::string why;
    Session &h = w.add();
    if (!h.host({0x7F000001u, 0}, 4, "ABCD2345", why))
    {
        std::printf("  FAIL no local socket: %s\n", why.c_str());
        ++g_failed;
        return;
    }
    w.host = {0x7F000001u, h.port()};
    for (int i = 0; i < 3; ++i)
    {
        w.add().join(w.host, "abcd 2345", why);
        w.run(300);
    }
    w.run(1000);
    bool ok = h.phase() == Phase::Hosting && h.players() == 15;
    for (int i = 1; i < 4; ++i)
        ok = ok && w.s[i]->phase() == Phase::Joined && w.s[i]->id() == i && w.s[i]->players() == 15;
    check(ok, "a host and three guests: everyone knows of four players");
    double worst = 0;
    bool seen = true;
    for (int i = 0; i < 4; ++i)
        for (int k = 0; k < 4; ++k)
        {
            PlayerState p;
            if (i == k)
                continue;
            seen = seen && w.s[i]->remote(k, w.now, p);
            worst = std::max(worst, std::fabs(k * 10.0 + 5.0 * (w.now - 100000) / 1000.0 - p.pos[0]));
        }
    std::printf("       furthest off: %.2f m at 5 m/s\n", worst);
    check(seen && worst < 0.8, "each sees the three others where they are");
    Session &late = w.add();
    late.join(w.host, "abcd 2345", why);
    w.run(500);
    check(late.phase() == Phase::Ended && late.why() == reasonLine(Reason::Full), "a fifth player: the game is full");
    Session &other = w.add(2);
    other.join(w.host, "abcd 2345", why);
    w.run(500);
    check(other.phase() == Phase::Ended && other.why() == reasonLine(Reason::OtherGame), "another game version: refused");

    Session &guess = w.add();
    guess.join(w.host, "ABCD2346", why);
    w.run(500);
    check(guess.phase() == Phase::Ended && guess.why() == reasonLine(Reason::WrongCode), "a wrong join code: refused");

    h.setName("Carl  Johnson!"), w.s[2]->setName("Ryder");
    h.setClock({1, 21, 15, 8, 1}), h.setRules(AllRules);
    w.run(2500);
    check(w.s[1]->name(0) == "Carl Johnson" && w.s[1]->name(2) == "Ryder" && h.name(2) == "Ryder" && h.name(1).empty() && w.s[2]->name(2) == "Ryder",
          "names reach everybody, without letters that are not allowed");
    check(w.s[3]->clock().set && w.s[3]->clock().hour == 21 && w.s[3]->clock().weather == 8, "so do the host's time and weather");
    check(w.s[3]->rules() == (NoTrainer | PlayersHurt | WholeMap) && w.s[1]->rules() == w.s[3]->rules(), "and what the host has chosen for everybody");

    Finder find(1, 27777);
    find.alsoAsk(w.host);
    check(find.start(), "the search for games starts");
    for (int i = 0; i < 100; ++i)
        find.poll(w.now), w.run(1000.0 / 60.0);
    bool found = false;
    for (const FoundGame &g : find.games())
        found = found || (g.at.port == w.host.port && g.name == "Carl Johnson" && g.players == 4 && g.maxPlayers == 4 && g.sameVersion);
    check(found, "and finds the host with its name and how many play");
    find.stop();

    std::vector<CrowdOne> cars = street(40);
    w.s[1]->sendCrowd(cars, w.now);
    w.run(200);
    size_t arrived = 0;
    for (CrowdPart c; w.s[3]->takeCrowd(c);)
        arrived += c.from == 1 ? c.all.size() : 0;
    check(arrived == 40, "40 cars around one guest arrive at another");

    size_t parts = 0;
    for (int i = 0; i < 120; ++i)
    {
        for (int k = 0; k < 5; ++k)
            w.s[1]->sendCrowd(street(40), w.now);
        w.run(1000.0 / 60.0);
        for (CrowdPart c; w.s[3]->takeCrowd(c);)
            parts += c.from == 1;
    }
    check(parts > 60 && parts < 250 && h.players() == 15 && w.s[1]->phase() == Phase::Joined, "a changed game floods the streets: what it may send a second goes on, no more");

    // two answers to strangers: the same salt and the same covered number, or codes could be tried out at home
    bool asked = true;
    std::array<std::array<uint8_t, 24>, 2> said{};
    for (size_t i = 0; i < 2; ++i)
    {
        Udp ask;
        Message hello;
        hello.type = Type::Hello, hello.nonce = 11 + static_cast<uint32_t>(i), hello.gameVersion = 1;
        ask.connect(w.host, why), ask.send({}, encodeMessage(hello), w.now);
        w.run(100);
        uint8_t buf[256];
        Address from;
        Message c;
        const int n = ask.receive(buf, sizeof buf, from);
        asked = asked && n > 0 && decodeMessage(buf, static_cast<size_t>(n), c) == Decoded::Ok && c.type == Type::Challenge;
        std::memcpy(said[i].data(), &c.hostId, 8), std::memcpy(said[i].data() + 8, c.salt, sizeof c.salt);
    }
    check(asked && said[0] == said[1], "every stranger gets the same answer: two of them do not help to find the code");

    w.s[1]->leave();
    w.run(200);
    PlayerState p;
    check(h.players() == 13 && w.s[2]->players() == 13 && !w.s[2]->remote(1, w.now, p), "a player leaves: gone everywhere");
    w.run(3100);
    w.s[1]->join(w.host, "ABCD-2345", why);
    w.run(500);
    check(w.s[1]->phase() == Phase::Joined && w.s[1]->id() == 1 && w.s[2]->remote(1, w.now, p), "and comes back to the free seat");

    // a stranger who floods the host with noise and forged States
    Udp evil;
    evil.connect(w.host, why);
    std::minstd_rand rnd(9);
    Message m = stateMessage(walker(0, 0));
    for (int i = 0; i < 2000; ++i)
    {
        std::vector<uint8_t> d(rnd() % 1400);
        for (uint8_t &b : d)
            b = static_cast<uint8_t>(rnd() >> 8);
        m.token = static_cast<uint32_t>(rnd());
        m.state.id = static_cast<uint8_t>(1 + i % 3);
        evil.send({}, i & 1 ? d : encodeMessage(m), w.now);
        if (i % 20 == 0)
            w.run(1000.0 / 60.0);
    }
    w.run(300);
    worst = 0;
    for (int k = 1; k < 4; ++k)
        if (h.remote(k, w.now, p))
            worst = std::max(worst, std::fabs(k * 10.0 + 5.0 * (w.now - 100000) / 1000.0 - p.pos[0]));
        else
            worst = 1e9;
    std::printf("       under the flood: %.2f m off, %llu not read, players %x\n", worst, static_cast<unsigned long long>(h.counters().limited), h.players());
    check(h.players() == 15 && worst < 0.8 && h.counters().limited > 0, "2000 datagrams of a stranger: nobody notices, most are not even read");

    w.s[3] = std::make_unique<Session>(1); // a crash: no goodbye
    w.run(Session::kTimeoutMs + 500);
    check(h.players() == 7 && w.s[2]->players() == 7, "a player who vanished is dropped after the timeout");
    h.leave();
    w.run(200);
    check(w.s[2]->phase() == Phase::Ended && w.s[2]->why() == reasonLine(Reason::Bye), "the host leaves: the game ends for all");

    // a bad line
    World b;
    Session &bh = b.add(), &bg = b.add();
    bh.host({0x7F000001u, 0}, 2, "", why);
    bh.setTestLink(50, 20, 5);
    b.host = {0x7F000001u, bh.port()};
    bg.join(b.host, "", why);
    bg.setTestLink(50, 20, 5);
    b.run(3000);
    // mods' messages both ways over it: each once, in order
    uint32_t next[2] = {0, 0}, put[2] = {0, 0};
    bool inOrder = true;
    for (int i = 0; i < 1800; ++i)
    {
        for (int side = 0; side < 2; ++side)
        {
            Session &from = side ? bg : bh, &to = side ? bh : bg;
            ModEvent e;
            e.id = 0x1234, e.count = 2, e.whole = 1, e.value[0] = put[side];
            const float half = 0.5f;
            std::memcpy(&e.value[1], &half, 4);
            if (i < 1200 && i % 6 == 0 && from.sendEvent(e))
                ++put[side];
            for (ModEvent g; to.takeEvent(g);)
                inOrder = inOrder && g.from == side && g.id == 0x1234 && g.value[0] == next[side]++ && g.real(1) == 0.5f;
        }
        b.run(1000.0 / 60.0);
    }
    check(inOrder && put[0] == 200 && put[1] == 200 && next[0] == 200 && next[1] == 200, "200 messages of a mod each way: all arrive, once, in order");
    // the game's own (a shot, a push): each once, and a lost one does not hold up the next
    std::vector<double> took;
    std::vector<double> left(200);
    std::vector<int> times(200);
    for (int i = 0; i < 1800; ++i)
    {
        if (i < 1200 && i % 6 == 0)
        {
            ModEvent e;
            e.id = 6, e.count = 1, e.whole = 1, e.value[0] = static_cast<uint32_t>(i / 6);
            left[static_cast<size_t>(i / 6)] = b.now;
            bg.sendEvent(e);
        }
        for (ModEvent g; bh.takeEvent(g);)
            if (g.id == 6 && g.value[0] < 200)
                ++times[g.value[0]], took.push_back(b.now - left[g.value[0]]);
        b.run(1000.0 / 60.0);
    }
    std::sort(took.begin(), took.end());
    check(took.size() == 200 && std::all_of(times.begin(), times.end(), [](int t) { return t == 1; }), "200 of the game's own over the same line: each arrives once");
    if (took.size() == 200)
        std::printf("       after %.0f ms in the middle, %.0f ms for 19 of 20, %.0f ms at most\n", took[100], took[190], took[199]);
    check(took.size() == 200 && took[190] < 160.0 && took[199] < 400.0, "a lost one comes soon again and holds up nobody");
    double sum = 0;
    int n = 0;
    worst = 0;
    for (int i = 0; i < 600; ++i)
    {
        b.run(1000.0 / 60.0);
        if (!bg.remote(0, b.now, p))
            worst = 1e9;
        const double off = std::fabs(5.0 * (b.now - 100000) / 1000.0 - p.pos[0]);
        sum += off, ++n, worst = std::max(worst, off);
    }
    std::printf("       50-70 ms each way, 5 %% lost: %.2f m off on average, %.2f m at most, at 5 m/s\n", sum / n, worst);
    // 70 ms each way, waiting for a frame at both ends: just over 200 ms is right; two frames more for a busy computer
    check(sum / n < 1.0 && worst < 1.5 && bg.pingMs() > 90 && bg.pingMs() < 240, "a bad line: close, and the ping is measured");
}

// as many as there can be
static void eight()
{
    std::printf("eight players\n");
    World w;
    std::string why;
    Session &h = w.add();
    h.host({0x7F000001u, 0}, kMaxPlayers, "ABCD2345", why);
    h.setName("Player0");
    w.host = {0x7F000001u, h.port()};
    // the host's upload, measured: everybody together, then with one street of 40 cars and people, which the host looks after
    const auto upload = [&](bool cars) {
        const uint64_t before = h.counters().sentBytes;
        const double from = w.now;
        for (int tick = 0; w.now < from + 2000; ++tick)
        {
            if (cars && tick % 4 == 0)
                h.sendCrowd(street(40), w.now);
            w.run(1000.0 / 60.0);
            for (const auto &s : w.s)
                for (CrowdPart c; s->takeCrowd(c);)
                    ;
        }
        return static_cast<double>(h.counters().sentBytes - before) / (w.now - from);
    };
    double most = 0;
    for (int i = 1; i < kMaxPlayers; ++i)
    {
        w.add().join(w.host, "ABCD2345", why);
        w.s.back()->setName("Player" + std::to_string(i));
        w.run(1200);
        const double alone = upload(false);
        most = upload(true);
        std::printf("       %d players: the host sends %.0f kB/s, with a street of 40 %.0f kB/s (%.1f Mbit/s)\n", i + 1, alone, most, most * 8 / 1000);
    }
    w.run(1200);
    const auto all = [&](unsigned who) {
        for (int i = 0; i < kMaxPlayers; ++i)
            for (int k = 0; k < kMaxPlayers; ++k)
            {
                PlayerState p;
                if (!(who >> i & 1))
                    continue;
                if (w.s[static_cast<size_t>(i)]->players() != who || w.s[static_cast<size_t>(i)]->id() != i)
                    return false;
                if (i != k && w.s[static_cast<size_t>(i)]->remote(k, w.now, p) != ((who >> k & 1) != 0))
                    return false;
                if (i != k && who >> k & 1 && (std::fabs(k * 10.0 + 5.0 * (w.now - 100000) / 1000.0 - p.pos[0]) > 0.8 || w.s[static_cast<size_t>(i)]->name(k) != "Player" + std::to_string(k)))
                    return false;
            }
        return true;
    };
    check(all(0xFF), "eight are in: each knows the seven others, their names and where they are");
    check(h.counters().limited == 0 && most < 700, "nobody runs into a limit, and the host's upload stays below 700 kB/s");
    Session ninth(1);
    ninth.join(w.host, "ABCD2345", why);
    for (int i = 0; i < 40; ++i)
        ninth.poll(w.now, nullptr), w.run(1000.0 / 60.0);
    check(ninth.phase() == Phase::Ended && ninth.why() == reasonLine(Reason::Full) && all(0xFF), "a ninth is refused: the game is full");

    // a word from the last to one, and to all
    ModEvent e;
    e.id = 0x1234, e.count = 1, e.whole = 1, e.value[0] = 7, e.to = 6;
    bool said = w.s[7]->sendEvent(e);
    e.to = kToAll, e.value[0] = 8;
    said = said && w.s[7]->sendEvent(e);
    w.run(300);
    int heard = 0;
    for (size_t i = 0; i < 7; ++i)
        for (ModEvent g; w.s[i]->takeEvent(g);)
            heard += g.from == 7 && (g.value[0] == 8 || (g.value[0] == 7 && i == 6)) ? 1 : 100;
    check(said && heard == 8, "player 8 tells one, then all: each hears what is for them");

    w.s[4]->leave();
    w.run(300);
    check(all(0xEF), "the fifth leaves: gone everywhere, the others stay");
    w.run(3100);
    w.s[4]->join(w.host, "ABCD2345", why);
    w.run(1500);
    check(all(0xFF), "and is back on the free seat");

    // the host crashes: all seven look for it at once
    w.s[0] = std::make_unique<Session>(1);
    w.run(Session::kTimeoutMs + 2000);
    w.s[0]->host(w.host, kMaxPlayers, "ABCD2345", why);
    w.run(6000);
    bool back = w.s[0]->players() == 0xFF && w.s[0]->counters().limited == 0;
    for (const auto &s : w.s)
        back = back && s->players() == 0xFF;
    check(back, "the host crashes and starts again: all seven are back");
}

// [sa fork] what play over the internet is made of: long ways, jitter and loss, and many players
static void overTheInternet()
{
    std::printf("over the internet\n");
    std::string why;
    const auto party = [&why](World &w, int players, int delay, int jitter, int loss) {
        w.add().host({0x7F000001u, 0}, kMaxPlayers, "ABCD2345", why);
        w.host = {0x7F000001u, w.s[0]->port()};
        for (int i = 1; i < players; ++i)
        {
            w.add().join(w.host, "ABCD2345", why);
            for (const auto &s : w.s)
                s->setTestLink(delay, jitter, loss);
            w.run(400);
            for (int k = 0; k < 20 && w.s.back()->phase() != Phase::Joined; ++k)
                w.run(400);
        }
        w.run(8000);
    };
    const auto say = [](Session &s, uint32_t what) {
        ModEvent e;
        e.id = 6, e.count = 3, e.whole = 7, e.value[0] = what;
        return s.sendEvent(e);
    };
    { // a slow line that loses nothing: nothing has to go out twice
        World w;
        party(w, 3, 120, 0, 0);
        Session &h = *w.s[0], &a = *w.s[1];
        const auto counted = [&](auto what) { return static_cast<double>(what(h.counters()) + what(a.counters())); };
        const auto firsts = [](const Counters &c) { return c.events; };
        const auto agains = [](const Counters &c) { return c.again; };
        const double e0 = counted(firsts), r0 = counted(agains);
        for (uint32_t i = 0; i < 100; ++i)
            say(h, i), say(a, i), w.run(100);
        w.run(1000);
        const double events = counted(firsts) - e0, again = counted(agains) - r0;
        std::printf("       120 ms each way, nothing lost: %.2f times again for each event; there and back %.0f ms, to another guest %.0f ms\n", again / events, a.answerMs(0), a.answerMs(2));
        check(events >= 400 && again / events < 0.05, "a slow line that loses nothing: an event goes out once");
        check(std::fabs(a.answerMs(0) - 260) < 30 && std::fabs(h.answerMs(1) - 260) < 30 && std::fabs(a.answerMs(2) - 520) < 60, "the way there and back is known, to another guest over both legs");
    }
    { // eight players on a bad one
        World w;
        party(w, 8, 120, 30, 3);
        std::map<uint32_t, double> left;
        std::vector<double> took;
        std::array<std::map<uint32_t, int>, 8> times;
        bool there = true;
        double worst = 0, unevenMost = 0, sum = 0;
        int looks = 0;
        std::map<int, double> before;
        for (uint32_t i = 0; i < 1500; ++i)
        {
            if (i < 1200 && i % 6 == 0)
                left[i] = w.now, say(*w.s[i / 6 % 8], i);
            w.run(1000.0 / 60.0);
            for (size_t k = 0; k < 8; ++k)
            {
                for (ModEvent g; w.s[k]->takeEvent(g);)
                    ++times[k][g.value[0]], took.push_back(w.now - left[g.value[0]]);
                for (int p = 0; p < 8; ++p)
                {
                    PlayerState s;
                    if (p == static_cast<int>(k))
                        continue;
                    if (!w.s[k]->remote(p, w.now, s))
                    {
                        there = false;
                        continue;
                    }
                    const double off = std::fabs(p * 10.0 + 5.0 * (w.now - 100000) / 1000.0 - s.pos[0]);
                    double &last = before[static_cast<int>(k) * 8 + p];
                    if (last > 0)
                        unevenMost = std::max(unevenMost, std::fabs(s.pos[0] - last - 5.0 / 60.0));
                    last = s.pos[0], worst = std::max(worst, off), sum += off, ++looks;
                }
            }
        }
        std::sort(took.begin(), took.end());
        bool once = took.size() == 200 * 7;
        for (const auto &t : times)
            once = once && std::all_of(t.begin(), t.end(), [](const auto &x) { return x.second == 1; });
        const Counters &c = w.s[0]->counters();
        std::printf("       8 players, 120-150 ms each way, 3 %% lost: %.2f m off on average, %.2f m at most at 5 m/s, a step differs by at most %.3f m from 0.083 m\n", sum / looks, worst, unevenMost);
        std::printf("       an event is there after %.0f ms in the middle, %.0f ms for 19 of 20, %.0f ms at most; the host sent %.2f times again for each\n", took[took.size() / 2], took[took.size() * 19 / 20], took.back(),
                    static_cast<double>(c.again) / static_cast<double>(c.events));
        check(there && worst < 3.5 && unevenMost < 0.12, "eight players on a bad line see each other move evenly");
        check(once && c.limited == 0 && took[took.size() * 19 / 20] < 700, "every event arrives once at everybody");
        check(std::fabs(w.s[3]->answerMs(0) - 290) < 80 && std::fabs(w.s[3]->answerMs(5) - 580) < 150, "and the way is known all the same");
    }
    for (int players : {4, 8}) // the host's upload
    {
        World w;
        party(w, players, 20, 5, 0);
        const auto rate = [&](double apart) {
            w.apart = apart;
            w.run(2000);
            const uint64_t from = w.s[0]->counters().sentBytes;
            const double t = w.now;
            w.run(5000);
            return static_cast<double>(w.s[0]->counters().sentBytes - from) / (w.now - t);
        };
        const double near = rate(5), far = rate(100), dots = rate(400);
        std::printf("       %d players: the host sends %.0f kB/s when they are together, %.0f kB/s 100 m apart, %.0f kB/s 400 m apart\n", players, near, far, dots);
        check(players == 4 ? near > 65 && far < 45 : near < 240 && far < 240, players == 4 ? "four together: every State; further apart half of them" : "from five players on half the States");
    }
}

// [sa fork] a line that is full shows by its delay: less is sent until that is over, but not for ever when the way has just become longer
static void fullLine()
{
    std::printf("a full line\n");
    std::string why;
    World w;
    w.add().host({0x7F000001u, 0}, 2, "", why);
    w.host = {0x7F000001u, w.s[0]->port()};
    Session &h = *w.s[0], &a = w.add();
    a.join(w.host, "", why);
    const auto waits = [&](int ms) { h.setTestLink(ms, 0, 0), a.setTestLink(10, 0, 0); };
    const auto rate = [&] {
        const uint64_t from = a.counters().received;
        w.run(2000);
        return static_cast<int>(a.counters().received - from) / 2;
    };
    // both tell of a street of two datagrams for two seconds: how often it came to each, and whether always whole
    bool whole = true;
    const auto streets = [&] {
        int came[2] = {};
        for (int i = 0; i < 40; ++i)
        {
            if (i < 30)
                h.sendCrowd(street(40), w.now), a.sendCrowd(street(40), w.now);
            w.run(66);
            for (Session *to : {&h, &a})
                for (CrowdPart c; to->takeCrowd(c);)
                    ++came[to == &a];
        }
        whole = whole && came[0] % 2 == 0 && came[1] % 2 == 0;
        return std::pair(came[0] / 2, came[1] / 2);
    };
    waits(10), w.run(5000);
    const int good = rate();
    const auto all = streets();
    waits(200), w.run(6000);
    const int full = rate();
    const auto some = streets();
    waits(10), w.run(12000);
    const int again = rate();
    waits(200), w.run(30000);
    const int longer = rate();
    PlayerState s;
    const double off = a.remote(0, w.now, s) ? std::fabs(5.0 * (w.now - 100000) / 1000.0 - s.pos[0]) : 1e9;
    std::printf("       datagrams a second: %d on a good line, %d on a full one, %d after it, %d on a way that stays longer\n", good, full, again, longer);
    std::printf("       streets of 30: %d and %d on a good line, %d and %d on a full one\n", all.first, all.second, some.first, some.second);
    check(whole && all == std::pair(30, 30) && some.first >= 14 && some.first <= 16 && some.second >= 14 && some.second <= 16, "every second street while the line is full, each of them whole");
    check(good > 58 && full < 40 && again > 58 && longer > 58 && off < 1.5, "half the States while the line is full, all of them after it");
}

// [sa fork] a guest's clock against the host's: put right once, then both run on, the guest's a little faster
static void hostsClock()
{
    std::printf("the host's clock\n");
    std::string why;
    World w;
    Session &h = w.add();
    h.host({0x7F000001u, 0}, 2, "", why);
    w.host = {0x7F000001u, h.port()};
    Session &a = w.add();
    a.join(w.host, "", why);
    h.setTestLink(120, 30, 3), a.setTestLink(120, 30, 3);
    const double from = w.now;
    const auto hosts = [&] { return 23 * 60 + 30.3 + (w.now - from) / 1000.0; }; // over midnight
    double ahead = 0; // the guest's game against the host's, minutes
    int set = 0;
    double worst = 0, saidAt = -1e9, lookedAt = -1e9;
    ahead = 300;
    while (w.now < from + 180000)
    {
        if (w.now >= saidAt + 500)
        {
            const int m = static_cast<int>(hosts()) % 1440;
            saidAt = w.now, h.setClock({1, static_cast<uint8_t>(m / 60), static_cast<uint8_t>(m % 60), 0, 0});
        }
        if (w.now >= lookedAt + 510 && a.clock().set)
        {
            lookedAt = w.now;
            if (const int goal = Session::clockGoal(a.clock(), a.clockAgeMs(), static_cast<int>(hosts() + ahead) % 1440); goal >= 0)
                ++set, ahead = std::remainder(goal - hosts(), 1440.0);
        }
        if (w.now > from + 5000)
            worst = std::max(worst, std::fabs(ahead));
        w.run(1000.0 / 60.0, true);
        ahead += 0.01 / 60; // its game runs a hundredth faster
    }
    std::printf("       three minutes at 120-150 ms each way: put right %d times, %.1f minutes off at most\n", set, worst);
    check(set >= 1 && set <= 3 && worst < 4, "a guest's clock is put right now and then and not back and forth");
    check(Session::clockGoal({1, 0, 1, 0, 0}, 0, 1439) == -1 && Session::clockGoal({1, 0, 1, 0, 0}, 0, 1436) == 1 && Session::clockGoal({1, 12, 0, 0, 0}, 4000, 720) == 724, "also over midnight, and an old word counts from when it was said");
}

// what the host passes on to a guest who is far away
static void farAway()
{
    std::printf("far apart\n");
    Session h(1), a(1), b(1);
    std::string why;
    h.host({0x7F000001u, 0}, 3, "", why);
    const Address at{0x7F000001u, h.port()};
    a.join(at, "", why);
    double now = 100000;
    float away = 2000.0f; // b from the two others
    const auto run = [&](double ms) {
        for (const double end = now + ms; now < end; now += 1000.0 / 60.0)
        {
            const double t = (now - 100000) / 1000.0;
            PlayerState p[3] = {walker(static_cast<float>(5 * t), 5), walker(static_cast<float>(5 * t) + 10, 5), walker(static_cast<float>(5 * t) + away, 5)};
            h.poll(now, &p[0]), a.poll(now, &p[1]), b.poll(now, &p[2]);
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    };
    run(1000);
    b.join(at, "", why);
    run(1500);
    const auto received = [&](Session &s) {
        const uint64_t before = s.counters().received;
        run(1000);
        return static_cast<int>(s.counters().received - before);
    };
    const int far = received(b), near = received(a);
    PlayerState p;
    const double off = b.remote(0, now, p) ? std::fabs(5 * (now - 100000) / 1000.0 - p.pos[0]) : 1e9;
    std::printf("       a second brings the far one %d datagrams, the near one %d; the far one sees the host %.2f m off\n", far, near, off);
    check(far < 40 && near > 70 && off < 0.8, "2 km away: a quarter of the States, and the dot on the map is right all the same");
    h.sendCrowd(street(40), now), a.sendCrowd(street(40), now);
    run(200);
    size_t has[2] = {0, 0};
    for (CrowdPart c; b.takeCrowd(c);)
        has[1] += c.all.size();
    for (CrowdPart c; a.takeCrowd(c);)
        has[0] += c.all.size();
    check(has[0] == 40 && has[1] == 0, "the streets are only for who is near");
    away = 20.0f;
    run(500);
    h.sendCrowd(street(40), now), a.sendCrowd(street(40), now);
    run(200);
    for (CrowdPart c; b.takeCrowd(c);)
        has[1] += c.all.size();
    check(has[1] == 80 && received(b) > 110, "near again: everything, at the full rate");
}

// a host that is gone, and several addresses to ask
static void lostHost()
{
    std::printf("a host that vanishes\n");
    World w;
    std::string why;
    w.add().host({0x7F000001u, 0}, 4, "ABCD2345", why);
    w.host = {0x7F000001u, w.s[0]->port()};
    Session &a = w.add(), &b = w.add();
    a.join(w.host, "ABCD2345", why), b.join(w.host, "ABCD2345", why);
    w.run(1500);
    check(a.phase() == Phase::Joined && b.phase() == Phase::Joined, "two guests are in");
    const auto crash = [&] { w.s[0] = std::make_unique<Session>(1); }; // no goodbye
    const auto back = [&](const char *code) { return w.s[0]->host(w.host, 4, code, why); };

    crash();
    w.run(Session::kTimeoutMs - 2000);
    check(a.phase() == Phase::Joined, "silent for 8 seconds: still in");
    w.run(3000);
    PlayerState p;
    check(a.lost() && b.lost() && a.id() == -1 && a.players() == 0 && !a.remote(0, w.now, p) && !a.remote(2, w.now, p) && a.rules() == 0 && a.name(0).empty(),
          "after 10 they look for it, and nobody is left of the old session");
    w.run(60000, false, 100);
    check(a.lost() && b.lost(), "a minute later they still do");
    check(back("ABCD2345"), "the host starts again at the same port");
    w.run(6000);
    check(a.phase() == Phase::Joined && b.phase() == Phase::Joined && a.id() != b.id() && a.players() == 7 && a.remote(0, w.now, p) && a.remote(b.id(), w.now, p) &&
              w.s[0]->remote(a.id(), w.now, p),
          "with the same code: everybody is together again by themselves");
    ModEvent e;
    e.id = 0x1234, e.count = 1, e.whole = 1, e.value[0] = 7, e.to = 0;
    ModEvent g;
    check(a.sendEvent(e) && (w.run(300), w.s[0]->takeEvent(g)) && g.value[0] == 7, "and messages arrive as before");

    // a mission in between: the guest asks nobody, and the time does not count
    crash();
    w.run(Session::kTimeoutMs + 1000);
    a.hold(true);
    back("ABCD2345");
    w.run(2.0 * Session::kLookMs, false, 100);
    check(a.lost() && b.phase() == Phase::Joined, "a guest on a mission stays away, however long it takes");
    a.hold(false);
    w.run(6000);
    check(a.phase() == Phase::Joined, "and comes back after it");

    // a phone with another app in front: its game sleeps, and goes on as if nothing had been
    w.asleep = 0;
    w.run(3.0 * Session::kTimeoutMs, false, 100);
    check(a.lost() && b.lost() && w.s[0]->phase() == Phase::Hosting, "the host's phone sleeps for 30 s: the guests look for it");
    w.asleep = -1;
    w.run(8000);
    check(a.phase() == Phase::Joined && b.phase() == Phase::Joined && w.s[0]->phase() == Phase::Hosting && w.s[0]->port() == w.host.port, "it wakes up: all are together again");
    w.asleep = 1;
    w.run(3.0 * Session::kTimeoutMs, false, 100);
    check(b.phase() == Phase::Joined && w.s[0]->players() == (1 | 1 << b.id()), "a guest's phone sleeps: the host lets it go, the others play on");
    w.asleep = -1;
    w.run(8000);
    check(a.phase() == Phase::Joined, "it wakes up and is back by itself");

    crash();
    w.run(Session::kTimeoutMs + 1000);
    back("WXYZ2345");
    w.run(6000);
    check(a.phase() == Phase::Ended && a.why() == reasonLine(Reason::WrongCode), "a host with another code: it ends, and says why");

    back("ABCD2345");
    a.join(w.host, "ABCD2345", why), b.join(w.host, "ABCD2345", why);
    w.run(1500);
    b.leave();
    w.s[0]->leave();
    w.run(500);
    check(a.phase() == Phase::Ended && a.why() == reasonLine(Reason::Bye) && b.phase() == Phase::Off, "a host that says goodbye, a guest that leaves: nobody looks for anybody");

    back("ABCD2345");
    a.join(w.host, "ABCD2345", why);
    w.run(1500);
    a.setTestLink(0, 0, 100); // only the way to the host is cut
    w.run(Session::kTimeoutMs + 1000);
    const bool cut = a.lost();
    a.setTestLink(0, 0, 0);
    w.run(6000);
    check(cut && a.phase() == Phase::Joined, "the host drops a guest it cannot hear: that one comes back too");

    // two seats: the host still holds the old one when the guest asks again
    World two;
    two.add().host({0x7F000001u, 0}, 2, "", why);
    two.host = {0x7F000001u, two.s[0]->port()};
    Session &one = two.add();
    one.join(two.host, "", why);
    two.run(1000);
    two.s[0]->setTestLink(0, 0, 100); // only the way to the guest is cut
    two.run(Session::kTimeoutMs + 500);
    const bool gone = one.lost();
    two.s[0]->setTestLink(0, 0, 0);
    two.run(500);
    const bool waits = one.lost();
    two.run(Session::kTimeoutMs + 5000);
    check(gone && waits && one.phase() == Phase::Joined, "a full game whose last seat is this guest's own: it waits for the seat");

    crash();
    w.run(Session::kTimeoutMs + 1000 + Session::kLookMs - 5000, false, 100);
    check(a.lost(), "a host that never returns: after nearly five minutes the guest still looks");
    w.run(10000, false, 100);
    check(a.phase() == Phase::Ended && a.why() == kHostStaysAway, "then it gives up with a plain message");

    // an invite's addresses: nobody at the first, a stranger's game at the second
    World l;
    Udp silent;
    silent.listen({0x7F000001u, 0}, why);
    const Address nobody{0x7F000001u, silent.port()};
    l.add().host({0x7F000001u, 0}, 2, "SOMEBODY", why);
    l.add().host({0x7F000001u, 0}, 2, "ABCD2345", why);
    const Address stranger{0x7F000001u, l.s[0]->port()}, friends{0x7F000001u, l.s[1]->port()};
    Session &c = l.add();
    check(c.join({nobody, stranger, friends}, "ABCD2345", why, Session::kLookMs), "a list of three addresses");
    l.run(1000);
    check(c.phase() == Phase::Joining && !c.lost(), "the first is asked for a few seconds");
    l.run(5000);
    check(c.phase() == Phase::Joined && l.s[1]->players() == 3 && l.s[0]->players() == 1, "the one that answers with the right code is kept");
    c.join({stranger, nobody}, "ABCD2345", why, Session::kLookMs);
    l.run(6000);
    check(c.phase() == Phase::Ended && c.why() == reasonLine(Reason::WrongCode), "refused and nobody else there: the refusal is what the player reads");
    c.join({nobody, {0x7F000001u, 9}}, "", why, Session::kLookMs);
    l.run(Session::kLookMs - 5000, false, 100);
    const bool looks = c.phase() == Phase::Joining;
    l.run(10000, false, 100);
    check(looks && c.phase() == Phase::Ended && c.why() == kNobodyAnswers, "nobody anywhere: five minutes, then it says so");
}

// ---- "Check connection" ----
static const uint32_t kHome = 0xC0A80114u, kHomeMask = 0xFFFFFF00u; // 192.168.1.20
static Reach reachOf(std::vector<Asked> all, std::vector<Network> own, bool online = true, bool apple = false)
{
    return judgeReach(all, own, online, apple, true).what;
}
static void reachRules()
{
    std::printf("check connection: what is known\n");
    const Network wifi{kHome, kHomeMask, false}, tailscale{0x64656667u, 0xFFFFFFFFu, true}, otherVpn{0x0A080002u, 0xFFFFFF00u, true};
    const auto at = [](uint32_t ip) { Asked a; a.at = {ip, 7777}, a.sent = true; return a; };
    const Asked home = at(0xC0A80132u), away = at(0xC0A80032u), vpn = at(0x64656601u), web = at(0xCB007109u);
    const auto with = [](Asked a, auto change) { change(a); return a; };
    const auto closed = [](Asked &a) { a.heard = Reach::NoGame; };
    const auto nobody = [](Asked &a) { a.nobody = true; };
    check(reachOf({home}, {wifi}) == Reach::Silence && reachOf({vpn}, {wifi, tailscale}) == Reach::Silence && reachOf({web}, {wifi}) == Reach::Silence, "silence at home, in the VPN, on the internet: no claim about why");
    check(reachOf({with(home, nobody)}, {wifi}) == Reach::NoDevice, "no device has the address");
    check(reachOf({with(home, nobody), vpn}, {wifi, tailscale}) == Reach::Silence, "but with a VPN both are in it is only silence");
    check(reachOf({away}, {wifi}) == Reach::OtherNetwork && reachOf({away, vpn}, {wifi}) == Reach::OtherNetwork, "an address of another home network");
    check(reachOf({away}, {wifi, otherVpn}) == Reach::Silence, "not said when a VPN here may lead there");
    check(reachOf({vpn}, {wifi}) == Reach::NoVpn, "a Tailscale address, and no VPN here");
    check(reachOf({home}, {}, false) == Reach::NoNetwork && reachOf({home}, {}, true) == Reach::MobileOnly, "no network, only mobile data");
    check(reachOf({web}, {}, true) == Reach::Silence, "an internet address can be reached over mobile data");
    check(reachOf({with(home, closed), vpn}, {wifi, tailscale}) == Reach::NoGame, "the device answers that nobody listens");
    const Asked noWay = with(home, [](Asked &a) { a.sent = false, a.first = Trouble::NoWay; });
    check(reachOf({noWay}, {wifi}, true, true) == Reach::NoPermission && reachOf({noWay}, {wifi}) == Reach::Silence, "no way from the first datagram on: the permission of an Apple device, only there");
    check(reachOf({with(noWay, [](Asked &a) { a.sent = true; })}, {wifi}, true, true) == Reach::Silence, "allowed while the check ran: no such claim");
    check(reachOf({with(home, [](Asked &a) { a.sent = false, a.first = Trouble::NotAllowed; })}, {wifi}) == Reach::NotAllowed, "sending is refused by something on this device");
    const Asked full = with(home, [](Asked &a) { a.heard = Reach::Full, a.ms = 3; }), yes = with(vpn, [](Asked &a) { a.heard = Reach::Yes, a.ms = 40; });
    const ReachResult r = judgeReach({full, yes}, {wifi, tailscale}, true, false, true);
    check(r.what == Reach::Yes && r.ms == 40, "two answers: the game one can join counts");
    bool texts = true;
    for (int k = 1; k <= static_cast<int>(Reach::Silence); ++k)
        texts = texts && *reachLine(static_cast<Reach>(k)) && reachTips({static_cast<Reach>(k), 0, true, true, false}).size() <= 4;
    check(texts && reachTips({Reach::Silence, 0, true, false, false}).size() == 3, "every answer has a sentence, silence three things to check");
}

static constexpr uint32_t kVersion = 1; // World::add's
static ReachResult askWith(World &w, std::vector<Address> to, uint32_t version, bool code = true)
{
    ReachCheck c;
    c.start(to, version, code);
    while (!c.done())
        w.run(5), std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return c.result();
}
static void reachLive()
{
    std::printf("check connection: over 127.0.0.1\n");
    World w;
    std::string why;
    Session &h = w.add();
    h.host({0x7F000001u, 0}, 2, "ABCD2345", why);
    const Address at{0x7F000001u, h.port()};
    ReachResult r = askWith(w, {at}, kVersion);
    check(r.what == Reach::Yes && r.ms >= 1 && r.ms < 500, "a game answers: reached, with a time");
    check(askWith(w, {at}, kVersion, false).what == Reach::NeedsCode, "no code in the invite, and the game asks for one");
    check(askWith(w, {at}, kVersion + 1).what == Reach::OtherVersion, "a game of another version");
    check(h.players() == 1 && h.counters().bad == 0, "nobody took a seat, nothing strange arrived");
    check(!h.asked(), "a question from this computer itself is not a friend's");
    Session &g = w.add();
    g.join(at, "ABCD2345", why);
    w.run(1500);
    check(g.phase() == Phase::Joined && askWith(w, {at}, kVersion).what == Reach::Full, "a full game");
    h.leave();

    uint32_t closed = at.port; // nobody listens there any more
    r = askWith(w, {{0x7F000001u, static_cast<uint16_t>(closed)}}, kVersion);
    check(r.what == Reach::NoGame, "a closed port: the device is there, no game is");

    // a firewall: datagrams arrive and nobody hears of them. Then it opens, and the guest gets in by itself.
    Udp wall;
    wall.listen({0x7F000001u, 0}, why);
    const Address blocked{0x7F000001u, wall.port()};
    Session &late = w.add(), &host = w.add();
    late.join(std::vector<Address>{blocked}, "ABCD2345", why, Session::kLookMs);
    const auto begin = std::chrono::steady_clock::now();
    r = askWith(w, {blocked}, kVersion);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    check(r.what == Reach::Silence && took > 5 && took < 8, "a port that swallows everything: silence, after six seconds");
    int asks = 0;
    size_t bytes = 0;
    Address from;
    for (uint8_t buf[kMaxBytes]; true;)
    {
        const int n = wall.receive(buf, sizeof buf, from);
        if (n < 0)
            break;
        bytes = std::max(bytes, static_cast<size_t>(n)), ++asks;
    }
    check(bytes == kHelloBytes && messageBytes(Type::Here) < kHelloBytes && messageBytes(Type::Refuse) < kHelloBytes && messageBytes(Type::Challenge) < kHelloBytes, "no answer is larger than its question");
    check(late.phase() == Phase::Joining && asks > 12, "the guest goes on asking meanwhile");
    wall.close();
    check(host.host(blocked, 2, "ABCD2345", why), "the port opens");
    w.run(6000);
    check(late.phase() == Phase::Joined, "and the guest is in by itself");
    check(askWith(w, {{0x7F000001u, static_cast<uint16_t>(closed)}, blocked}, kVersion).what == Reach::Full, "several addresses: one of them has the game");

    // a host of another protocol: it knows our Hello, not our Look
    Udp old;
    old.listen({0x7F000001u, 0}, why);
    ReachCheck c;
    c.start({{0x7F000001u, old.port()}}, kVersion, true);
    while (!c.done())
    {
        uint8_t buf[kMaxBytes];
        const int n = old.receive(buf, sizeof buf, from);
        if (n == static_cast<int>(kHelloBytes) && buf[6] == static_cast<uint8_t>(Type::Hello))
        {
            Message a;
            a.type = Type::Refuse, a.nonce = sa_util::le32(buf + kHeaderBytes), a.reason = Reason::OtherProtocol;
            std::vector<uint8_t> d = encodeMessage(a);
            d[4] = 99;
            old.send(from, d, 0);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(c.result().what == Reach::OtherVersion, "a host of another protocol: another version");
    c.start({blocked}, kVersion, true);
    const auto t = std::chrono::steady_clock::now();
    c.stop();
    check(std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count() < 0.5 && c.result().what == Reach::Asking, "a check can be dropped at once");
}

static void firewallRules()
{
    std::printf("the firewall of Windows\n");
    const std::string game = "C:\\Games\\SA\\sa.exe";
    const FirewallProfile priv{2}, pub{4};
    const auto rule = [&](bool allow, int profiles, std::string ports = "*", int protocol = 17) { return FirewallRule{allow, "c:\\games\\sa\\SA.EXE", protocol, ports, profiles}; };
    const auto is = [&](std::vector<FirewallRule> r, std::vector<FirewallProfile> p) { return judgeFirewall(r, p, game, 7777); };
    check(is({}, {priv}) == Firewall::NotAsked && is({}, {}) == Firewall::Unknown, "no rule: Windows has not asked yet");
    check(is({rule(true, 6)}, {priv}) == Firewall::Open && is({rule(true, 2)}, {pub}) == Firewall::Blocked && is({rule(true, 2)}, {priv, pub}) == Firewall::Partly, "a rule that allows, in the network that is in use; asked once, so a network without a rule blocks (the question ticks private only)");
    check(is({rule(false, 6)}, {priv}) == Firewall::Blocked && is({rule(true, 6), rule(false, 6)}, {priv}) == Firewall::Blocked, "a block wins over a permission");
    check(is({rule(true, 2), rule(false, 4)}, {priv, pub}) == Firewall::Partly, "blocked in one of two networks");
    check(is({rule(false, 6, "*", 6)}, {priv}) == Firewall::NotAsked, "a rule for TCP is not ours");
    check(is({FirewallRule{false, "C:\\other.exe", 17, "*", 7}}, {priv}) == Firewall::NotAsked, "nor one for another program");
    check(is({FirewallRule{true, "", 17, "5000,7000-8000", 7}}, {priv}) == Firewall::Open && is({FirewallRule{true, "", 17, "*", 7}}, {priv}) == Firewall::NotAsked, "a port opened by hand; a Store app's rule without a name");
    check(is({rule(false, 6)}, {{2, false}}) == Firewall::Open && is({rule(true, 6)}, {{2, true, true}}) == Firewall::Blocked, "switched off; \"block everything\"");
    const auto since = [](std::chrono::steady_clock::time_point t) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(); };
    auto t = std::chrono::steady_clock::now();
    int asked = 0;
    bool open = false;
    Udp other;
    std::string why;
    const uint16_t port = other.listen({0, 0}, why) ? other.port() : uint16_t{0};
    other.close();
    const auto answered = [&] {
        if (++asked == 1)
            return Firewall::NotAsked;
        Udp second;
        open = !second.listen({0, port}, why); // taken: that is what Windows asks about
        return Firewall::Open;
    };
    check(askFirewall(port, 10000, answered) == Firewall::Open && asked == 2 && open && since(t) < 5, "the question: the port is open until Windows has its answer");
    check(other.listen({0, port}, why), "and free again afterwards");
    t = std::chrono::steady_clock::now();
    check(askFirewall(port, 10000, [] { return Firewall::NotAsked; }) == Firewall::NotAsked && since(t) < 1, "a port that is taken: no waiting");
    other.close();
    check(askFirewall(port, 300, [] { return Firewall::NotAsked; }) == Firewall::NotAsked && since(t) < 5, "nobody answers: it ends by itself");
    check(askFirewall(port, 10000, [] { return Firewall::Blocked; }) == Firewall::Blocked && since(t) < 5, "answered before: nothing is asked");
#if !defined(_WIN32)
    check(readFirewall("", 7777) == Firewall::Unknown && !openFirewallPage(), "other systems say nothing");
#endif
}

static void thrownThings()
{
    using namespace sa_net::things;
    std::printf("thrown things\n");
    Thing t;
    t.number = 0xFFFFFF, t.what = kRocket;
    t.at[0] = 1490, t.at[1] = -2493, t.at[2] = 14, t.speed[1] = 60;
    Thing u;
    const ModEvent thrown = packThing(Say::Thrown, t);
    check(validEvent([&] { ModEvent e = thrown; e.from = 1; return e; }()) && unpackThing(Say::Thrown, thrown, u) && u.number == t.number && u.what == kRocket && u.at[1] == t.at[1] && u.speed[1] == 60,
          "a rocket arrives as it left");
    { // [sa fork]
        std::vector<Fire> burn{{-2490.25f, 1668.5f, 13.0f}, {5000.0f, 0, 0}, {1, 2, -3.1f}}, got;
        std::vector<uint8_t> b = packFires(burn);
        bool ok = b.size() == 13 && unpackFires(b, got) && got.size() == 2 && std::fabs(got[0][0] + 2490.25f) < 0.06f && std::fabs(got[0][1] - 1668.5f) < 0.01f && std::fabs(got[1][2] + 3.1f) < 0.01f;
        b.pop_back(), ok = ok && !unpackFires(b, got);
        ok = ok && unpackFires(packFires({}), got) && got.empty() && !unpackFires({}, got) && !unpackFires({1}, got);
        burn.assign(40, {1, 1, 1});
        ok = ok && unpackFires(packFires(burn), got) && got.size() == kMostFires;
        b.assign(1 + 6 * (kMostFires + 1), kMostFires + 1), ok = ok && !unpackFires(b, got);
        check(ok, "the fires on the ground: places survive to a decimetre, none off the map, no more than there may be, nothing cut off");
        std::vector<std::pair<float, Fire>> near; // 20 fires in a row, seen from one end and then from the other
        for (int k = 0; k < 20; ++k)
            near.push_back({static_cast<float>(20 - k), {static_cast<float>(2 * k), 0, 0}});
        std::vector<Fire> first, then;
        unpackFires(packFires(orderFires(near, {})), first);
        ok = first.size() == kMostFires && first[0][0] == 38 && first[15][0] == 8;
        for (auto &f : near)
            f.first = 21 - f.first;
        unpackFires(packFires(orderFires(near, first)), then), ok = ok && then == first;
        near.erase(near.begin() + 10); // one is out: the nearest of the others in its place
        unpackFires(packFires(orderFires(near, first)), then);
        ok = ok && then.size() == kMostFires && std::count(then.begin(), then.end(), Fire{20, 0, 0}) == 0 && then.back()[0] == 0 && then[0] == first[0];
        check(ok, "more fires than may be told: the ones told stay, the nearest come first");
    }
    Thing on = t;
    on.what = static_cast<uint32_t>(Stuck::Crowd), on.which = 2u << 16 | 77, on.at[0] = 1, on.at[1] = -2, on.at[2] = 0.5f;
    on.turn[0] = on.turn[3] = 0, on.turn[1] = 0.6f, on.turn[2] = 0.8f;
    const ModEvent stuck = packThing(Say::Stuck, on);
    check(unpackThing(Say::Stuck, stuck, u) && u.which == on.which && u.at[1] == -2 && u.turn[2] == 0.8f, "so does what a satchel sticks to");
    t.what = kLastKind;
    const ModEvent boom = packThing(Say::Boom, t);
    const ModEvent gone = packThing(Say::Gone, t);
    check(unpackThing(Say::Boom, boom, u) && u.at[0] == 1490 && unpackThing(Say::Gone, gone, u) && u.number == t.number, "an explosion, and the end of a thing");

    const auto with = [](ModEvent e, int i, float v) { std::memcpy(&e.value[i], &v, 4); return e; };
    const auto word = [](ModEvent e, int i, uint32_t v) { e.value[i] = v; return e; };
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    bool refused = true;
    for (const float bad : {nan, inf, -inf, 1e9f})
    {
        for (int i = 1; i < 7; ++i)
            refused = refused && !unpackThing(Say::Thrown, with(thrown, i, bad), u);
        for (int i = 1; i < 4; ++i)
            refused = refused && !unpackThing(Say::Boom, with(boom, i, bad), u);
        for (int i = 2; i < 9; ++i)
            refused = refused && !unpackThing(Say::Stuck, with(stuck, i, bad), u);
    }
    check(refused, "no place, speed or turn that is not a sensible number");
    check(!unpackThing(Say::Thrown, word(thrown, 0, 1u << 8 | 22), u) && !unpackThing(Say::Thrown, word(thrown, 0, kRocket), u) && !unpackThing(Say::Boom, word(boom, 0, 1u << 8 | (kLastKind + 1)), u) &&
              !unpackThing(Say::Stuck, word(stuck, 0, 1u << 8 | 4), u) && !unpackThing(Say::Stuck, word(stuck, 1, static_cast<uint32_t>(kMaxPlayers) << 16 | 1), u) && !unpackThing(Say::Stuck, with(stuck, 2, 30), u),
          "no other weapon, kind, player, and nothing that sticks far from its car");
    check(!unpackThing(Say::Thrown, boom, u) && !unpackThing(Say::Boom, thrown, u) && !unpackThing(Say::Gone, boom, u) && !unpackThing(Say::Stuck, thrown, u), "one kind of message is never read as another");
    check(unpackThing(Say::Boom, word(boom, 0, kShell), u) && u.what == kShell && !unpackThing(Say::Boom, word(boom, 0, kShell + 1), u) && unpackThing(Say::Thrown, word(thrown, 0, 1u << 8 | kFlare), u), "[sa fork] a tank's shell and an aircraft's flares");
    const float push[12] = {0.2f, -0.9f, 0, 12, -3, 0.5f, 40, 1, 0, 0.01f, 0, 2};
    bool fair = fairPush(push, 12);
    for (const float bad : {nan, inf, 3e38f, -3e38f, 1001.0f})
        for (size_t i = 0; i < 12; ++i)
        {
            float v[12];
            std::copy(push, push + 12, v), v[i] = bad;
            fair = fair && !fairPush(v, 12);
        }
    check(fair, "no push with a number that makes a car's speed none");
    ModelsWanted w;
    std::vector<int> back;
    const auto giveBack = [&back](int m) { return back.push_back(m), true; };
    bool few = true;
    for (int m = 400; m < 600; ++m)
        few = w.want(m) == (m < 400 + static_cast<int>(ModelsWanted::kMost)) && few;
    w.done(400);
    for (int f = 0; f < ModelsWanted::kKeepFrames; ++f)
        w.want(401), w.frame(giveBack);
    few = few && back.empty() && !w.has(400) && w.has(402);
    w.frame([](int) { return false; });
    few = few && w.has(402);
    w.frame(giveBack);
    check(few && w.size() == 1 && w.has(401) && back.size() == ModelsWanted::kMost - 2, "a changed game asks for every model of the disc: few at a time, and those nobody takes are given back");
    uint32_t seed = 12345;
    size_t read = 0;
    for (int n = 0; n < 200000; ++n)
    {
        ModEvent e;
        seed = seed * 1664525u + 1013904223u;
        e.count = static_cast<uint8_t>(seed >> 28), e.whole = static_cast<uint16_t>(seed >> 24 & 3);
        for (uint32_t &v : e.value)
            seed = seed * 1664525u + 1013904223u, v = seed ^ seed >> 13;
        for (int s = 0; s < 5; ++s)
            if (unpackThing(static_cast<Say>(s), e, u))
                for (const float v : {u.at[0], u.at[1], u.at[2], u.speed[0], u.speed[1], u.speed[2]})
                    read += !(std::fabs(v) <= kMaxXY);
    }
    check(read == 0, "random numbers never give a place outside the world");

    Budget b;
    int taken = 0;
    for (int ms = 0; ms < 10000; ++ms)
        taken += b.take(ms, 8, 4);
    check(taken >= 44 && taken <= 48, "a game that throws a thousand things a second gets 8 at once and 4 a second");
}

// the rules alone: no network, the clock is a number
static void voteRules()
{
    std::printf("vote to kick: the rules\n");
    using A = Ballot::Answer;
    using E = Ballot::End;
    const Ballot::Players three = {1, 2, 3}, four = {1, 2, 3, 4}, five = {1, 2, 3, 4, 5}, two = {1, 2};
    {
        Ballot b;
        check(b.start(1, 0, two, 0) == A::NotHim && b.start(0, 1, two, 0) == A::TooFew, "two players: no vote, and never about the host");
        check(b.start(1, 1, three, 0) == A::NotHim && b.start(1, 5, three, 0) == A::NotHim && b.start(-1, 1, three, 0) == A::NotHim && b.start(1, 99, three, 0) == A::NotHim, "not about oneself, an empty seat or a number that is none");
    }
    {
        Ballot b;
        check(b.start(1, 2, three, 0) == A::Ok && b.look(three, 0) == E::None, "three players: the one who starts it is not enough");
        check(!b.say(2, b.running(), false, three) && !b.say(0, b.running() + 1, true, three) && !b.say(1, b.running(), true, three), "the one it is about has no vote, another vote's answer and a second one do not count");
        check(b.start(0, 2, three, 10) == A::Running, "one vote at a time");
        check(b.say(0, b.running(), true, three) && b.look(three, 20) == E::Kicked && !b.running(), "both others: kicked");
    }
    {
        Ballot b;
        b.start(1, 2, four, 0);
        check(b.say(3, b.running(), false, four) && b.look(four, 10) == E::None && b.say(0, b.running(), true, four) && b.look(four, 20) == E::Kicked, "four players: two of three");
    }
    {
        Ballot b;
        b.start(1, 2, five, 0);
        check(b.say(0, b.running(), true, five) && b.look(five, 10) == E::None, "five players: two of four is half, not more");
        check(b.look(five, kVoteMs + 1) == E::Stays, "no answer is a no");
        check(b.start(1, 3, five, kVoteMs + 2) == A::TooSoon && b.start(0, 2, five, kVoteMs + 2) == A::Spared, "not again at once: the same starter, the same player");
        check(b.start(1, 3, five, kVoteAgainMs + 1) == A::Ok, "after two minutes the starter may again");
        b.say(0, b.running(), false, five), b.say(2, b.running(), false, five);
        check(b.look(five, kVoteAgainMs + 2) == E::Stays, "it ends at once when it cannot succeed any more");
        check(b.start(0, 2, five, kVoteMs + kVoteTargetMs + 2) == A::Ok, "after five minutes the player may be voted on again");
    }
    {
        Ballot b;
        b.start(1, 2, four, 0);
        const Ballot::Players other = {1, 2, 3, 9}, gone = {1, 2, 0, 4}, small = {1, 2, 3};
        check(!b.say(3, b.running(), true, other), "who sits down later in a voter's seat has no vote");
        check(b.look(small, 5) == E::None && b.say(0, b.running(), false, small) && b.look(small, 6) == E::Stays, "a voter who leaves makes it no easier");
        b.start(0, 1, four, 10);
        const Ballot::Players left = {1, 0, 3, 4};
        check(b.look(left, 11) == E::Stays && !b.running() && b.start(3, 2, gone, 12) == A::NotHim, "the one it is about has left: over");
    }
    std::mt19937 rnd(5);
    int good = 0, bad = 0;
    for (int n = 0; n < 200000; ++n)
    {
        ModEvent e;
        e.from = static_cast<uint8_t>(rnd() % 10), e.id = kEventVote, e.count = static_cast<uint8_t>(rnd() % 8 ? 5 : rnd() % 17), e.whole = static_cast<uint16_t>(rnd() % 8 ? 31 : rnd());
        for (int i = 0; i < 5; ++i)
            e.value[i] = rnd() % 4 ? rnd() % 9 : rnd();
        const bool host = rnd() & 1;
        VoteWord v;
        if (!readVote(e, host, v))
            continue;
        ++good;
        const bool about = v.kind == VoteWord::Start ? v.a > 0 && v.a < kMaxPlayers : v.kind == VoteWord::Runs ? v.b > 0 && v.b < kMaxPlayers && v.c < kMaxPlayers && v.d <= 30 : true;
        bad += !about || host != (e.from != 0) || host != (v.kind == VoteWord::Start || v.kind == VoteWord::Say);
    }
    check(good > 100 && bad == 0, "200000 thrown words: only what that side may say, with seats that exist");
}

static void voteLive()
{
    std::printf("vote to kick: over the network\n");
    World w;
    std::string why;
    Session &h = w.add();
    h.host({0x7F000001u, 0}, 8, "ABCD2345", why);
    w.host = {0x7F000001u, h.port()};
    const auto guest = [&](uint8_t n, const char *name) -> Session & {
        Session &g = w.add();
        Key k{};
        k[0] = n;
        g.setSecret(k), g.setName(name), g.join(w.host, "ABCD2345", why);
        w.run(700);
        return g;
    };
    const auto news = [](Session &s, Session::VoteNews::What what) {
        bool found = false;
        for (Session::VoteNews n; s.takeVoteNews(n);)
            found = found || n.what == what;
        return found;
    };
    using News = Session::VoteNews;
    Session &a = guest(2, "CJ"), &b = guest(3, "Ryder");
    a.startVote(0), w.run(300);
    check(!h.vote().id && h.phase() == Phase::Hosting, "nobody votes the host out");
    a.startVote(b.id()), w.run(300);
    check(h.vote().id && h.vote().byName == "CJ" && h.vote().targetName == "Ryder" && a.vote().said && b.vote().target == b.id() && news(h, News::Runs) && news(b, News::Runs), "everybody is told, also the one it is about");
    b.sayVote(false), w.run(300);
    check(h.vote().id != 0, "whose word does not count");
    h.sayVote(false), w.run(300);
    check(!h.vote().id && !a.vote().id && !b.vote().id && b.phase() == Phase::Joined && news(a, News::Stays), "a no: the player stays, everybody reads it");
    a.startVote(b.id()), w.run(300);
    check(!h.vote().id && news(a, News::Refused), "not again at once: the starter reads why");
    w.run(301000, true, 100);
    ModEvent forged = voteEvent(0, {VoteWord::Say, 2, 1});
    check(!a.sendEvent(forged), "a mod cannot send a vote");
    a.startVote(b.id()), w.run(300), h.sayVote(true), w.run(500);
    check(b.phase() == Phase::Ended && b.why() == reasonLine(Reason::VotedOut) && a.phase() == Phase::Joined && news(a, News::Kicked), "enough yes: out, and it reads why");
    w.run(61000, true, 100);
    Session &b2 = guest(3, "Other");
    check(b2.phase() == Phase::Ended && b2.why() == reasonLine(Reason::VotedOut), "a minute later, under another name: not yet");
    w.run(245000, true, 100);
    Session &b3 = guest(3, "Ryder");
    check(b3.phase() == Phase::Joined, "after five minutes it is in again");
}

static void whoMayPlay()
{
    std::printf("who may play\n");
    World w;
    std::string why;
    Session &h = w.add();
    h.host({0x7F000001u, 0}, 8, "ABCD2345", why);
    w.host = {0x7F000001u, h.port()};
    const auto secret = [](uint8_t n) {
        Key k{};
        k[0] = n;
        return k;
    };
    h.setSecret(secret(1));
    const auto guest = [&](uint8_t n, const char *name) -> Session & {
        Session &g = w.add();
        g.setSecret(secret(n)), g.setName(name), g.join(w.host, "ABCD2345", why);
        w.run(700);
        return g;
    };
    const auto seatOf = [&](const Session &g) { return g.id(); };
    Session &a = guest(2, "CJ"), &b = guest(3, "CJ");
    const uint64_t whoA = h.visitor(seatOf(a)).who, whoB = h.visitor(seatOf(b)).who;
    check(whoA && whoB && whoA != whoB && visitorTag(whoA) != visitorTag(whoB) && h.visitor(seatOf(a)).name == "CJ" && h.visitor(seatOf(b)).name == "CJ", "two guests with one name are told apart");
    h.kick(seatOf(a), false);
    w.run(300);
    check(a.phase() == Phase::Ended && a.why() == reasonLine(Reason::Kicked) && b.phase() == Phase::Joined && h.players() == 5, "kicked: out, and it reads why; the other with the same name stays");
    Session &a2 = guest(2, "Innocent");
    check(a2.phase() == Phase::Ended && a2.why() == reasonLine(Reason::Kicked), "not back at once");
    w.run(61000);
    Session &a3 = guest(2, "Innocent");
    check(a3.phase() == Phase::Joined && h.visitor(seatOf(a3)).who == whoA, "later it may come again, and the host knows it under another name");
    h.kick(seatOf(a3), true);
    w.run(20000);
    Session &a4 = guest(2, "Ryder");
    check(a4.phase() == Phase::Ended && a4.why() == reasonLine(Reason::Blocked), "blocked: it stays out, whatever its name is");
    Session &fresh = guest(4, "Ryder");
    check(fresh.phase() == Phase::Ended && fresh.why() == reasonLine(Reason::Blocked), "a new key from the same address: not for ten minutes");
    b.leave(), w.run(300), b.join(w.host, "ABCD2345", why), w.run(4000);
    check(b.phase() == Phase::Joined, "somebody from that address who was in before: yes");
    w.run(600000, true, 200);
    Session &fresh2 = guest(4, "Ryder"), &a5 = guest(2, "Ryder");
    check(fresh2.phase() == Phase::Joined && a5.phase() == Phase::Ended, "ten minutes later only the blocked player is out");
    h.setBlocked({});
    Session &a6 = guest(2, "CJ");
    check(a6.phase() == Phase::Joined, "unblocked: in again");

    h.setGuard(true, false);
    Session &c = guest(5, "Sweet");
    check(c.phase() == Phase::Ended && c.why() == reasonLine(Reason::Locked), "locked: nobody new");
    a6.leave(), w.run(300), a6.join(w.host, "ABCD2345", why), w.run(4000);
    check(a6.phase() == Phase::Joined, "locked: who was in comes back");
    h.setGuard(false, true);
    Session &d = guest(6, "Kendl");
    w.run(3000);
    const std::vector<Session::Visitor> asks = h.asking();
    check(d.phase() == Phase::Joining && d.waitsForYes() && asks.size() == 1 && asks[0].name == "Kendl" && !(h.players() >> 7 & 1), "the host is asked, the guest waits and has no seat");
    w.run(20000);
    h.decide(h.asking().at(0).who, true);
    const bool comes = h.asking().empty() && h.somebodyComes();
    w.run(1500);
    check(d.phase() == Phase::Joined && h.asking().empty(), "after the yes it is in");
    w.run(10000);
    check(comes && !h.somebodyComes(), "between the yes and the game it counts as on the way (the code waits for it)");
    Session &e = guest(7, "Smoke");
    h.decide(h.asking().at(0).who, false);
    w.run(1500);
    check(e.phase() == Phase::Ended && e.why() == reasonLine(Reason::Declined), "after a no it reads that");
    Session &gone = guest(8, "Cesar");
    const bool knocked = h.asking().size() == 1;
    gone.leave(), w.run(6000);
    check(knocked && h.asking().empty(), "who gives up is not asked about any more");
    h.setGuard(false, false);

    Session &other = w.add();
    other.setSecret(secret(99));
    other.host({0x7F000001u, 0}, 8, "ABCD2345", why);
    Session &f = w.add();
    f.setSecret(secret(3)), f.setName("CJ"), f.join(Address{0x7F000001u, other.port()}, "ABCD2345", why);
    w.run(700);
    check(f.phase() == Phase::Joined && other.visitor(f.id()).who != whoB, "another host sees another number for the same player");
    other.kick(f.id(), false), f.leave();

    const uint8_t before = h.players();
    h.changeCode("WXYZ6789");
    w.run(1000);
    Session &n = guest(9, "Late");
    check(h.players() == before && n.phase() == Phase::Ended && n.why() == reasonLine(Reason::CodeOver), "a new code: who is in stays, the old code opens nothing, and its owner reads that it has run out");
    n.join(w.host, "MNPQ2345", why), w.run(700);
    check(n.phase() == Phase::Ended && n.why() == reasonLine(Reason::WrongCode), "who guesses hears nothing of that");
    n.join(w.host, "WXYZ6789", why), w.run(700);
    check(n.phase() == Phase::Joined, "the new one does");

    check(!h.keptOut(), "nobody from outside has been here");
}

// [sa fork] who fills the streets: every game must come to the same answer, also when they have not seen the same past
static void whoseStreets()
{
    std::printf("whose streets\n");
    using streets::Seat;
    const auto at = [](float x) { Seat s; s.here = true, s.pos[0] = x; return s; };
    int with[kMaxPlayers];
    std::fill(std::begin(with), std::end(with), -1);
    Seat s[kMaxPlayers];
    s[0] = at(0), s[1] = at(35), s[2] = at(87);
    streets::choose(s, with);
    check(with[0] == -1 && with[1] == 0 && with[2] == -1, "near share, the third is on its own");
    s[1] = at(50);
    streets::choose(s, with);
    check(with[1] == 0 && with[2] == -1, "a convoy: the middle one still follows the first, so the last one fills its own streets");
    s[1] = at(57);
    streets::choose(s, with);
    check(with[1] == -1 && with[2] == 1, "too far from the first: the middle one leads, the last one follows it");
    s[2].wanted = true;
    streets::choose(s, with);
    check(with[2] == -1 && with[1] == 2, "a wanted player leads");
    s[2].still = true;
    streets::choose(s, with);
    check(with[2] == -1 && with[1] == -1, "one in the pause menu does not");
    s[2] = at(57), s[2].job = true;
    streets::choose(s, with);
    check(with[2] == -1 && with[1] == 2, "who is on a side job leads: the fares are people of its own streets");
    s[1].wanted = true;
    streets::choose(s, with);
    check(with[1] == -1 && with[2] == 1, "but the police come first");
    s[1].wanted = false, s[2].job = false, s[2].still = true;
    streets::choose(s, with);
    s[2] = at(57), s[2].area = 3;
    streets::choose(s, with);
    check(with[2] == -1, "nor is anybody shared with a room");
    s[2] = Seat{}, s[1] = at(10), s[0].pos[2] = 60;
    streets::choose(s, with);
    check(with[1] == -1, "who flies over the others does not make their streets");
    s[0].pos[2] = 0;
    s[2] = Seat{}, s[1] = at(50);
    int late[kMaxPlayers], early[kMaxPlayers]; // 50 m apart: it counts who followed whom, and who joined a moment ago hears it from them
    std::fill(std::begin(late), std::end(late), -1), std::fill(std::begin(early), std::end(early), -1);
    early[1] = late[1] = 0;
    streets::choose(s, early), streets::choose(s, late);
    check(early[1] == 0 && late[1] == 0, "a late one agrees with what the player says");
    late[1] = -1;
    streets::choose(s, late);
    check(late[1] == -1, "and with who says to be on their own");
    using streets::overtaken; // [sa fork]
    check(overtaken(1000, 1066) && overtaken(1066, 1066) && !overtaken(1132, 1066), "news of the streets that were overtaken on the way are old");
    check(!overtaken(20, 0xFFFFFFF0u) && overtaken(0xFFFFFFF0u, 20), "also when the clock runs over");
    check(!overtaken(100, 90000), "a clock set anew is not");
    streets::Unsaid u;
    u.hurt(25, 1000, 800), u.hurt(25, 1100, 800);
    check(u.left(100, 1200) == 50, "two hits on a copy count at once");
    u.told(100, 75);
    check(u.left(75, 1300) == 50, "one its owner has heard of counts once");
    u.told(75, 40);
    check(u.left(40, 1300) == 40 && (u.told(40, 60), u.left(60, 1300) == 60), "what somebody else did as well gives nothing back");
    u.hurt(25, 1400, 800);
    check(u.left(60, 2199) == 35 && u.left(60, 2201) == 60, "one its owner takes no notice of runs out");
    u.hurt(10, 5000, 800);
    check(u.left(60, 5001) == 50, "and does not come back with the next");
}

// [sa fork] what arrives in the pause menu
static void whileStanding()
{
    std::printf("while standing\n");
    using Kind = Standing::Kind;
    Standing w;
    const auto ev = [](uint8_t from, uint32_t id, uint32_t v) { ModEvent e; e.from = from, e.id = id, e.count = 1, e.value[0] = v; return e; };
    for (uint32_t k = 0; k < 5000; ++k) // a look in two parts, again and again
        w.add(ev(1, 20, 2 * k), Kind::Latest, true), w.add(ev(1, 20, 2 * k + 1), Kind::Latest, false);
    w.add(ev(2, 20, 7), Kind::Latest, true);
    w.add(ev(1, 6, 0), Kind::Stale, true);
    ModEvent e;
    check(w.size() == 3, "of a state only the newest is kept, per sender; an old shot is not");
    check(w.take(e) && e.value[0] == 9998 && w.take(e) && e.value[0] == 9999, "with all its parts, in order");
    w.clear();
    for (uint32_t k = 0; k < 3; ++k) // [sa fork] two kinds of state under one id, the second in two parts
        w.add(ev(0, 18, 10 + k), Kind::Latest, true, 1), w.add(ev(0, 18, 20 + k), Kind::Latest, true, 4), w.add(ev(0, 18, 30 + k), Kind::Latest, false);
    check(w.size() == 3 && w.take(e) && e.value[0] == 12 && w.take(e) && e.value[0] == 22 && w.take(e) && e.value[0] == 32, "the kinds of one id are kept apart, parts and all");
    w.add(ev(0, 18, 1), Kind::Latest, false), w.add(ev(0, 18, 2), Kind::Latest, true, 1), w.add(ev(0, 26, 3), Kind::Chat, true, 2), w.add(ev(0, 26, 4), Kind::Latest, false), w.add(ev(0, 26, 5), Kind::Chat, true, 2);
    check(w.size() == 5 && w.take(e) && e.value[0] == 1, "the end of a body that began before is kept, and a later part waits as its first does");
    w.clear();
    w.add(ev(1, 2, 42), Kind::Keep, true);
    for (uint32_t k = 0; k < 3000; ++k)
        w.add(ev(1, 13, k), Kind::Chat, true);
    check(w.size() == Standing::kMost && w.take(e) && e.id == 2 && e.value[0] == 42, "a taken car outlives any amount of chatter");
    check(w.take(e) && e.value[0] == 3000 - (Standing::kMost - 1), "the oldest chatter went first");
}

// a guest without a game, for a check with real ones (tools/net_meet_live_check.py): `guest ADDRESS CODE NAME VERSION [SEAT]`. With SEAT it asks
// for a vote about that player once it is in. It prints why it ends
static int guestAlone(int argc, char **argv)
{
    Address host;
    std::string why;
    if (argc < 6 || !parseAddress(argv[2], false, host))
        return 2;
    Session s(static_cast<uint32_t>(std::stoul(argv[5])));
    Key k{};
    k[0] = static_cast<uint8_t>(argv[4][0]);
    s.setSecret(k), s.setName(argv[4]);
    if (!s.join(host, argv[3], why))
        return 2;
    const auto start = std::chrono::steady_clock::now();
    double in = 0;
    for (double now = 0; now < 120000 && s.phase() != Phase::Ended; std::this_thread::sleep_for(std::chrono::milliseconds(16)))
    {
        now = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        s.poll(now + 1000, nullptr);
        if (argc > 6 && s.phase() == Phase::Joined && in == 0)
            in = now;
        if (in > 0 && now > in + 2000)
            s.startVote(std::atoi(argv[6])), in = -1;
    }
    std::printf("%s\n", s.why().c_str());
    return 0;
}

// [sa fork] net/acts.h: what a script has a player do travels as a number of a list
void scriptedActs()
{
    namespace acts = sa_net::acts;
    std::printf("what a script has a player do\n");
    bool good = true;
    for (uint8_t k = 1; k <= acts::kLastAct; ++k)
        good = good && acts::numberOf(acts::kActs[k].name) == k && std::strlen(acts::kActs[k].name) <= acts::kLongestName && std::strlen(acts::kActs[k].block) < 16;
    check(good, "every name is there once and fits what the game keeps of one");
    check(acts::numberOf("eat_burger") == acts::numberOf("EAT_Burger") && !acts::numberOf("") && !acts::numberOf("EAT_Burge") && !acts::numberOf("EAT_Burgers") && !acts::numberOf("PARA_float"), "the case does not count, another name is none of them");
    bool phone = false;
    acts::Now now;
    check(acts::kFirstRide == 60 && acts::kLastRide == 185 && acts::rides(60) && acts::rides(185) && !acts::rides(59) && !acts::rides(186), "the numbers are still those of 0.5.0: new names only at the end");
    check(acts::read(acts::write(true, {acts::kLastAct, 255}), phone, now) && phone && now == acts::Now{acts::kLastAct, 255} && acts::read(acts::write(false, {}), phone, now) && !phone && now == acts::Now{}, "it arrives as it was, with the phone");
    bool right = false, pulls = true;
    const auto pulled = [&](const char *by, const char *out, bool rhs) {
        const uint8_t is = acts::pulledBy(acts::numberOf(by), right);
        pulls = pulls && is && is == acts::numberOf(out) && right == rhs;
    };
    pulled("CAR_pullout_LHS", "CAR_jackedLHS", false), pulled("CAR_pulloutL_RHS", "CAR_jackedRHS", true), pulled("TRUCK_pullout_LHS", "TRUCK_jackedLHS", false), pulled("BUS_pullout_LHS", "BUS_jacked_LHS", false);
    check(pulls && !acts::pulledBy(0, right) && !acts::pulledBy(acts::numberOf("CAR_getout_LHS"), right) && !acts::pulledBy(255, right), "who pulls somebody out of a car, and what that one does meanwhile");
    size_t taken = 0;
    for (int v = 0; v < 65536; ++v)
        taken += acts::read({static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v), 1}, phone, now) && now.is <= acts::kLastAct;
    check(taken == 2u * (acts::kLastAct + 1u) && now.is <= acts::kLastAct && !acts::read({}, phone, now) && !acts::read({1}, phone, now) && !acts::read({1, 1}, phone, now) && !acts::read({1, 1, 1, 1}, phone, now), "a number that is not in the list and a body of another length are not taken");
}

// [sa fork] net/garages.h: which places are in a garage, from lines as an .ipl has them (made up)
void garages()
{
    std::printf("garages\n");
    std::vector<Garage> all;
    int odd = 0;
    readGarages("inst\r\n1, name, 0, 1, 2, 3, 0, 0, 0, 1, -1\r\nend\r\ngrge\r\n"
                "100.0, 200.0, 10.0, 106.0, 200.0, 100.0, 208.0, 14.0, 1, 16, home # a comment\r\n"
                "0, 0, 0, 5, 5, -5, 5, 4, 1, 5, turned\r\n"
                "0, 0, 0, 5, 0, 5, 1, 4, 1, 5, slanted\r\n1, 2, 3\r\nend\r\nenex\r\n0, 0, 0, 6, 0, 0, 8, 4, 1, 16, no\r\nend\r\n", all, odd);
    check(all.size() == 2 && odd == 2 && all[0].type == 16 && all[0].name == "home" && all[1].name == "turned", "the section's lines are read, no other's; one that is not a garage is counted");
    if (all.size() != 2)
        return;
    const auto in = [](const Garage &g, float x, float y, float z) { const float p[3] = {x, y, z}; return g.holds(p); };
    check(in(all[0], 103, 204, 10.6f) && !in(all[0], 99, 204, 10.6f) && !in(all[0], 103, 209, 10.6f) && !in(all[0], 103, 204, 20) && !in(all[0], 103, 204, 5), "inside, beside, above and below");
    check(in(all[1], 0, 5, 1) && !in(all[1], 4, 1, 1) && !in(all[1], 0, 11, 1) && !in(all[1], NAN, 5, 1), "one that stands at an angle");
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    timeBeginPeriod(1); // a 0.2 ms sleep of World::run takes 15.6 ms by default: the whole check would run for many minutes
#endif
    if (argc > 1 && std::string(argv[1]) == "guest")
        return guestAlone(argc, argv);
    packets();
    sealing();
    addresses();
    interpolation();
    sessions();
    voteRules();
    voteLive();
    whoMayPlay();
    eight();
    overTheInternet();
    fullLine();
    hostsClock();
    farAway();
    lostHost();
    reachRules();
    reachLive();
    firewallRules();
    thrownThings();
    whoseStreets();
    whileStanding();
    scriptedActs();
    garages();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}

// [sa] Multiplayer without the game (docs/MULTIPLAYER.md): the packets (round trip, every cut-off length, changed and random bytes),
// addresses, the interpolation, and whole sessions over 127.0.0.1 with a made-up clock. Run by tools/net_check.py.
#include "net/finder.h"
#include "net/session.h"

#include <cstdio>
#include <limits>
#include <memory>
#include <thread>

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
    s.weapon = 22, s.health = 100, s.armour = 50;
    return s;
}
static PlayerState driver()
{
    PlayerState s = walker(100.0f, 20.0f);
    s.flags = PlayerState::InVehicle;
    s.model = 411, s.carHealth = 987, s.colour[0] = 3, s.colour[1] = 126;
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
        sizes = sizes && d.size() == messageBytes(m.type) + m.crowd.all.size() * kCrowdOneBytes && d.size() <= kMaxBytes && decodeMessage(d.data(), d.size(), r) == Decoded::Ok && r.type == m.type &&
                encodeMessage(r) == d;
        for (size_t n = 0; n < d.size(); ++n)
            cut = cut && decodeMessage(d.data(), n, r) == Decoded::Bad;
        std::vector<uint8_t> longer = d;
        longer.push_back(0);
        cut = cut && decodeMessage(longer.data(), longer.size(), r) == Decoded::Bad;
        all.push_back(d);
    }
    check(sizes, "every message: its fixed length, and the same bytes after decode + encode");
    check(cut, "every shorter length and one byte more: refused");
    check(all[0].size() > all[1].size() && all[0].size() > all[2].size() && all[8].size() > all[9].size(), "the answer to a stranger is smaller than its question");

    Message r;
    const PlayerState s = driver();
    const std::vector<uint8_t> d = encodeMessage(stateMessage(s));
    decodeMessage(d.data(), d.size(), r);
    check(r.token == 0x12345678u && r.state.model == 411 && r.state.carHealth == 987 && r.state.pos[1] == s.pos[1] && r.state.vel[0] == 20.0f &&
              r.state.colour[1] == 126 && std::fabs(r.state.quat[2] - 0.7f) < 1e-4f,
          "a State's fields survive");
    bool named = true;
    for (uint32_t pick = 0; pick < 100000; ++pick)
        named = named && !randomName(pick * 43691u).empty() && playerNameFrom(randomName(pick * 43691u)) == randomName(pick * 43691u);
    check(named, "a name made up for a player is a valid one");
    const uint8_t known[16] = {0x53, 0x41, 0x6E, 0x74, 4, 0, 7, 0, 0x78, 0x56, 0x34, 0x12, 0, 0, 22, 0};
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
    x.id = 4, ok = refused(x);
    x = driver(), x.weapon = 47, ok = ok && refused(x);
    x = driver(), x.model = 399, ok = ok && refused(x);
    x = driver(), x.model = 612, ok = ok && refused(x);
    x = driver(), x.flags = 0x4000 | PlayerState::InVehicle, ok = ok && refused(x);
    for (float &q : x.quat)
        q = 0;
    x.flags = PlayerState::InVehicle, ok = ok && refused(x);
    x = driver(), x.seat = 1, x.ride = 0, ok = ok && refused(x); // in its own car as a passenger
    x = driver(), x.aim[0] = 9, ok = ok && !refused(x);          // the aim is cut to its range before it leaves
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

    Interpolator p;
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
}

// sessions on one made-up clock
struct World
{
    double now = 100000;
    std::vector<std::unique_ptr<Session>> s;
    Address host;
    Session &add(uint32_t version = 1) { return s.push_back(std::make_unique<Session>(version)), *s.back(); }
    void run(double ms, bool still = false)
    {
        for (const double end = now + ms; now < end; now += 1000.0 / 60.0)
        {
            for (size_t i = 0; i < s.size(); ++i)
            {
                PlayerState p = walker(static_cast<float>(i) * 10.0f + (still ? 0.0f : 5.0f * static_cast<float>((now - 100000) / 1000.0)), still ? 0.0f : 5.0f);
                s[i]->poll(now, &p);
            }
            std::this_thread::sleep_for(std::chrono::microseconds(200)); // the clock is made up, the datagrams are not: let them arrive
        }
    }
};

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
    check(seen && worst < 0.8, "each sees the three others where they are (100 ms late)");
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
    h.setClock({1, 21, 15, 8, 1}), h.setRules(NoTrainer | PlayersHurt);
    w.run(2500);
    check(w.s[1]->name(0) == "Carl Johnson" && w.s[1]->name(2) == "Ryder" && h.name(2) == "Ryder" && h.name(1).empty() && w.s[2]->name(2) == "Ryder",
          "names reach everybody, without letters that are not allowed");
    check(w.s[3]->clock().set && w.s[3]->clock().hour == 21 && w.s[3]->clock().weather == 8, "so do the host's time and weather");
    check(w.s[3]->rules() == (NoTrainer | PlayersHurt) && w.s[1]->rules() == w.s[3]->rules(), "and what the host has chosen for everybody");

    Finder find(1);
    find.alsoAsk(w.host);
    check(find.start(), "the search for games starts");
    for (int i = 0; i < 100; ++i)
        find.poll(w.now), w.run(1000.0 / 60.0);
    bool found = false;
    for (const FoundGame &g : find.games())
        found = found || (g.at.port == w.host.port && g.name == "Carl Johnson" && g.players == 4 && g.maxPlayers == 4 && g.sameVersion);
    check(found, "and finds the host with its name and how many play");
    find.stop();

    std::vector<CrowdOne> cars(40);
    for (size_t i = 0; i < cars.size(); ++i)
        cars[i].id = static_cast<uint16_t>(i), cars[i].flags = CrowdOne::Car, cars[i].model = 420, cars[i].pos[0] = static_cast<float>(i);
    w.s[1]->sendCrowd(cars, w.now);
    w.run(200);
    size_t arrived = 0;
    for (CrowdPart c; w.s[3]->takeCrowd(c);)
        arrived += c.from == 1 ? c.all.size() : 0;
    check(arrived == 40, "40 cars around one guest arrive at another");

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

int main()
{
    packets();
    sealing();
    addresses();
    interpolation();
    sessions();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}

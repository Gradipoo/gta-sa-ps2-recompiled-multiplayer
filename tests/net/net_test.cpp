// [sa] Multiplayer without the game (docs/MULTIPLAYER.md): the packets (round trip, every cut-off length, changed and random bytes),
// addresses, the interpolation, and whole sessions over 127.0.0.1 with a made-up clock. Run by tools/net_check.py.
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
    for (int t = 1; t <= 8; ++t)
    {
        Message m = stateMessage(driver());
        m.type = static_cast<Type>(t);
        m.nonce = 7, m.gameVersion = 9, m.cookie = 0x1122334455667788ull, m.newToken = 5, m.playerId = 2, m.maxPlayers = 4;
        m.reason = Reason::Full, m.time = 1234, m.players = 5;
        const std::vector<uint8_t> d = encodeMessage(m);
        Message r;
        sizes = sizes && d.size() == messageBytes(m.type) && d.size() <= kMaxBytes && decodeMessage(d.data(), d.size(), r) == Decoded::Ok && r.type == m.type &&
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
    check(all[0].size() > all[1].size(), "the answer to a stranger is smaller than its question");

    Message r;
    const PlayerState s = driver();
    const std::vector<uint8_t> d = encodeMessage(stateMessage(s));
    decodeMessage(d.data(), d.size(), r);
    check(r.token == 0x12345678u && r.state.model == 411 && r.state.carHealth == 987 && r.state.pos[1] == s.pos[1] && r.state.vel[0] == 20.0f &&
              r.state.colour[1] == 126 && std::fabs(r.state.quat[2] - 0.7f) < 1e-4f,
          "a State's fields survive");
    const uint8_t known[16] = {0x53, 0x41, 0x6E, 0x74, 1, 0, 7, 0, 0x78, 0x56, 0x34, 0x12, 0, 0, 22, 0};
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
    x = driver(), x.flags = 0x8000 | PlayerState::InVehicle, ok = ok && refused(x);
    for (float &q : x.quat)
        q = 0;
    x.flags = PlayerState::InVehicle, ok = ok && refused(x);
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
            std::this_thread::yield();
        }
    }
};

static void sessions()
{
    std::printf("sessions over 127.0.0.1\n");
    World w;
    std::string why;
    Session &h = w.add();
    if (!h.host({0x7F000001u, 0}, 4, why))
    {
        std::printf("  FAIL no local socket: %s\n", why.c_str());
        ++g_failed;
        return;
    }
    w.host = {0x7F000001u, h.port()};
    for (int i = 0; i < 3; ++i)
    {
        w.add().join(w.host, why);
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
    late.join(w.host, why);
    w.run(500);
    check(late.phase() == Phase::Ended && late.why() == reasonLine(Reason::Full), "a fifth player: the game is full");
    Session &other = w.add(2);
    other.join(w.host, why);
    w.run(500);
    check(other.phase() == Phase::Ended && other.why() == reasonLine(Reason::OtherGame), "another game version: refused");

    w.s[1]->leave();
    w.run(200);
    PlayerState p;
    check(h.players() == 13 && w.s[2]->players() == 13 && !w.s[2]->remote(1, w.now, p), "a player leaves: gone everywhere");
    w.run(3100);
    w.s[1]->join(w.host, why);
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
    bh.host({0x7F000001u, 0}, 2, why);
    bh.setTestLink(50, 20, 5);
    b.host = {0x7F000001u, bh.port()};
    bg.join(b.host, why);
    bg.setTestLink(50, 20, 5);
    b.run(3000);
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
    check(sum / n < 1.0 && worst < 1.5 && bg.pingMs() > 90 && bg.pingMs() < 200, "a bad line: close, and the ping is measured");
}

int main()
{
    packets();
    addresses();
    interpolation();
    sessions();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}

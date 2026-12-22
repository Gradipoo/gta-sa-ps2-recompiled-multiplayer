// [sa] The meeting point's game side (src/net/meet.h), without the game: what is sealed, what a hostile server can say, and whole joins through
// the real server code (server/meeting/node.mjs, its address is argv[1]) with stand-ins for routers of every kind and for the STUN
// server. All on 127.0.0.1, with a clock that runs faster than the real one. Run by tools/net_meet_check.py.
#include "net/meet.h"
#include "net/meet_address.h"
#include "util/bytes.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#ifdef _WIN32
#include <windows.h>

#include <timeapi.h>
#endif

using namespace sa_net;

static int g_failed = 0, g_checks = 0;
static void check(bool ok, const std::string &what)
{
    ++g_checks, g_failed += !ok;
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    std::fflush(stdout);
}
static std::string g_url;
static const char kCode[] = "ABCD-2345-EFGH";

enum class Nat { None, Cone, Restricted, Symmetric }; // Cone: lets everybody in at its port; Restricted: only who was written to; Symmetric: also a new port for each
static const char *const kNatName[] = {"no router", "cone", "port-restricted", "symmetric"};

struct Router // one player's
{
    Nat kind;
    Udp in;
    struct Hole
    {
        Address client, to; // `to`: Symmetric only
        std::unique_ptr<Udp> out = std::make_unique<Udp>();
        std::set<std::pair<uint32_t, uint16_t>> written;
    };
    std::vector<Hole> holes;
    uint64_t passed = 0;
    explicit Router(Nat k) : kind(k)
    {
        std::string why;
        in.listen({0x7F000001u, 0}, why);
    }
    Address gate() const { return {0x7F000001u, in.port()}; }
    void poll()
    {
        uint8_t b[2000];
        Address from;
        for (int n; (n = in.receive(b, sizeof b - 8, from)) >= 6;)
        {
            const Address to{sa_util::le32(b), sa_util::le16(b + 4)};
            Hole *h = nullptr;
            for (Hole &x : holes)
                if (x.client == from && (kind != Nat::Symmetric || x.to == to))
                    h = &x;
            if (!h)
            {
                std::string why;
                h = &holes.emplace_back();
                h->client = from, h->to = to;
                h->out->listen({0x7F000001u, 0}, why);
            }
            h->written.insert({to.ip, to.port});
            h->out->send(to, std::vector<uint8_t>(b + 6, b + n), 0);
            ++passed;
        }
        for (Hole &h : holes)
            for (int n; (n = h.out->receive(b, sizeof b - 8, from)) >= 0;)
            {
                if (kind != Nat::Cone && !h.written.count({from.ip, from.port}))
                    continue;
                std::vector<uint8_t> d;
                sa_util::putLe32(d, from.ip), sa_util::putLe16(d, from.port);
                d.insert(d.end(), b, b + n);
                in.send(h.client, d, 0);
            }
    }
};
struct StunServer
{
    Udp at[2];
    int asked = 0;
    StunServer()
    {
        std::string why;
        for (Udp &u : at)
            u.listen({0x7F000001u, 0}, why);
    }
    std::vector<Address> addresses() const { return {{0x7F000001u, at[0].port()}, {0x7F000001u, at[1].port()}}; }
    void poll()
    {
        uint8_t b[600];
        Address from;
        for (Udp &u : at)
            while (u.receive(b, sizeof b, from) == 20)
            {
                ++asked;
                std::vector<uint8_t> a = {1, 1, 0, 12};
                a.insert(a.end(), b + 4, b + 20);
                a.insert(a.end(), {0, 0x20, 0, 8, 0, 1});
                const uint16_t port = static_cast<uint16_t>(from.port ^ (kStunCookie >> 16));
                a.push_back(static_cast<uint8_t>(port >> 8)), a.push_back(static_cast<uint8_t>(port));
                sa_util::putBe32(a, from.ip ^ kStunCookie);
                u.send(from, a, 0);
            }
    }
};

struct Player
{
    Session s{1};
    Meet meet;
    std::unique_ptr<Router> router;
    MeetCard card{"Carl", 1, 4, 1, false};
};
struct Town
{
    double now = 100000;
    StunServer stun;
    std::vector<std::unique_ptr<Player>> all;
    Meet::Setup setup()
    {
        Meet::Setup p;
        p.url = g_url, p.stun = stun.addresses(), p.loopback = true;
        p.networks = [] { return std::vector<Network>(); }; // nothing but the routers leads to anybody
        return p;
    }
    Player &add(Nat k)
    {
        Player &p = *all.emplace_back(std::make_unique<Player>());
        if (k != Nat::None)
            p.router = std::make_unique<Router>(k), p.s.setTestGate(p.router->gate());
        Key secret{};
        secret[0] = static_cast<uint8_t>(all.size());
        p.s.setSecret(secret);
        return p;
    }
    void step(double ms = 16.0)
    {
        // Made-up time runs sixteen times too fast for the making of the keys: on a busy computer the minute was over before they were there. So it goes slower then
        now += std::any_of(all.begin(), all.end(), [](const auto &p) { return p->meet.makesKeys(); }) ? std::min(ms, 1.0) : ms;
        for (auto &p : all)
        {
            PlayerState me;
            me.pos[2] = 13, me.health = 100;
            p->s.poll(now, &me);
            p->card.players = 0;
            for (int i = 0; i < kMaxPlayers; ++i)
                p->card.players += p->s.players() >> i & 1;
            p->meet.poll(p->s, now, p->card);
            if (p->router)
                p->router->poll();
        }
        stun.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    template <class F> bool until(F ready, double ms)
    {
        for (const double end = now + ms; now < end;)
            if (step(); ready())
                return true;
        return false;
    }
};
static bool hosts(Town &t, Player &h, Meet::Setup setup, const char *code = kCode)
{
    std::string why;
    return h.s.host({0x7F000001u, 0}, 4, code, why) && h.meet.start(true, code, 1, std::move(setup)) && t.until([&] { return h.meet.state() == Meeting::Open; }, 60000);
}
static bool looks(Town &t, Player &g, Meet::Setup setup, const char *code = kCode)
{
    return g.meet.start(false, code, 1, std::move(setup)) && t.until([&] { return g.meet.state() == Meeting::Found; }, 60000);
}
static void saysYes(Player &g, const char *code = kCode)
{
    std::string why;
    g.s.joinOpen(code, why);
    g.meet.accept();
}

static void boxes()
{
    std::printf("what is sealed\n");
    const MeetKeys k = meetKeys(kCode), same = meetKeys("abcd 2345 efgh"), other = meetKeys("ABCD2345EFGJ");
    check(k.room.size() == 32 && k.room == same.room && k.room != other.room && k.host != k.guest && k.host != k.card, "the number and the keys come from the code, each another one");
    MeetWays w{0x1122334455667788ull, 99, true, {{0x01020304u, 5000}, {0xC0A80105u, 7777}}}, r;
    const std::string box = sealWays(k.host, w);
    check(openWays(k.host, box, r) && r.at == w.at && r.session == w.session && r.guest == 99 && r.changing && box.size() == kWaysDigits && box != sealWays(k.host, w), "addresses arrive as they were, and no two boxes are alike");
    bool refused = !openWays(k.guest, box, r) && !openWays(other.host, box, r) && !openWays(k.host, "", r) && !openWays(k.host, box + "0", r);
    for (size_t i = 0; i < box.size(); i += 7)
    {
        std::string b = box;
        b[i] = b[i] == '0' ? '1' : '0';
        refused = refused && !openWays(k.host, b, r);
    }
    check(refused, "another key, another length or one changed digit: not opened");
    MeetCard c{"Big Smoke", 3, 8, 77, true}, d;
    uint64_t session = 0;
    check(openCard(k.card, sealCard(k.card, c, 5), d, session) && d.name == c.name && d.players == 3 && d.maxPlayers == 8 && d.gameVersion == 77 && d.locked && session == 5, "the card too");
    MeetAnswer a;
    const std::string line(kWaysDigits, 'a');
    check(readAnswer("ok 5\n", kWaysDigits, a) && a.again == 5 && readAnswer("ok 999 seen\n" + line + "\n", kWaysDigits, a) && a.again == 60 && a.word == "seen" && a.boxes.size() == 1, "answers are read");
    bool bad = true;
    std::string many = "ok 5\n";
    for (int i = 0; i < 9; ++i)
        many += line + "\n";
    for (const std::string &s : {std::string(), std::string("ok"), std::string("ok 5"), std::string("ok \n"), std::string("ok -5\n"), std::string("ok 5x\n"), std::string("ok 5 hello\n"), "ok 5\n" + line,
                                 "ok 5\n" + line + "0\n", "ok 5\n" + std::string(kWaysDigits, 'G') + "\n", many, std::string("<html>ok 5\n</html>"), std::string(5000, '\n')})
        bad = bad && !readAnswer(s, kWaysDigits, a);
    check(bad, "anything else is no answer");
    std::array<uint8_t, 12> id{};
    id[3] = 7;
    Address own;
    uint32_t seed = 1;
    bool none = true;
    for (int i = 0; i < 200000; ++i)
    {
        std::vector<uint8_t> x(20 + (seed >> 8) % 60);
        for (uint8_t &v : x)
            v = static_cast<uint8_t>((seed = seed * 1103515245u + 12345u) >> 16);
        x[0] = x[1] = 1, x[2] = 0, x[3] = static_cast<uint8_t>(x.size() - 20);
        if (i % 2)
            std::copy(id.begin(), id.end(), x.begin() + 8);
        if (stunAnswer(x, id, own))
            none = none && i % 2;
    }
    check(none, "random STUN answers: only the asked number counts");
    bool never = true;
    for (const Address &x : {Address{0x7F000001u, 5000}, Address{0, 5000}, Address{0xFFFFFFFFu, 5000}, Address{0xE0000001u, 5000}, Address{0x08080808u, 53}, Address{0xA9FE0101u, 5000}, Address{0x08080808u, 0}})
        never = never && !playersAddress(x);
    check(never && playersAddress({0x08080808u, 40000}) && playersAddress({0xC0A80105u, 7777}), "no reserved address and no port of a service");
}

static void switchedOff()
{
    std::printf("without a meeting point\n");
    int requests = 0;
    Meet m;
    Meet::Setup p;
    p.transport = [&](const sa_https::Request &, const std::atomic<bool> *) { return ++requests, sa_https::Response(); };
    const bool noAddress = !m.start(true, kCode, 1, p);
    p.url = g_url;
    const bool shortCode = !m.start(true, "ABCD2345", 1, p);
    Session s(1);
    m.poll(s, 1000, {});
    check(noAddress && shortCode && m.state() == Meeting::Off && requests == 0, "no address, or a code of eight: nothing starts and nobody is asked");
}

static void routers()
{
    std::printf("routers\n");
    for (Nat h : {Nat::None, Nat::Cone, Nat::Restricted, Nat::Symmetric})
        for (Nat g : {Nat::None, Nat::Cone, Nat::Restricted, Nat::Symmetric})
        {
            if (h == Nat::None && g == Nat::Cone) // like two others
                continue;
            Town t;
            Player &a = t.add(h), &b = t.add(g);
            const bool hard = (h == Nat::Symmetric && (g == Nat::Symmetric || g == Nat::Restricted)) || (g == Nat::Symmetric && h == Nat::Restricted);
            bool ok = hosts(t, a, t.setup()) && looks(t, b, t.setup());
            if (ok)
            {
                saysYes(b);
                ok = hard ? t.until([&] { return b.meet.state() == Meeting::NoWay; }, 60000) && b.s.phase() == Phase::Joining
                          : t.until([&] { return b.s.phase() == Phase::Joined; }, 40000) && a.s.players() == 3;
            }
            std::string what = std::string("host ") + kNatName[static_cast<int>(h)] + ", guest " + kNatName[static_cast<int>(g)] + (hard ? ": the guest reads that it cannot work" : ": they meet");
            check(ok, what + " (" + std::to_string(a.meet.requests()) + " + " + std::to_string(b.meet.requests()) + " requests, " + std::to_string(a.meet.punches()) + " knocks)");
        }
}

static void courses()
{
    std::printf("what can happen\n");
    Town t;
    Player &h = t.add(Nat::Restricted), &g = t.add(Nat::Restricted);
    check(hosts(t, h, t.setup()), "the host is open");
    const int stun = t.stun.asked;
    const uint64_t passed = h.router->passed;
    check(looks(t, g, t.setup()) && g.meet.card().name == "Carl" && g.meet.card().players == 1 && g.meet.card().maxPlayers == 4, "the guest reads whose game it is and how many play");
    t.until([] { return false; }, 5000);
    check(g.router->passed == 0 && t.stun.asked - stun <= 2 && h.router->passed - passed <= 4 && h.meet.punches() == 0, "before the guest's yes neither game sends anything to the other, nor the guest to anybody");
    Player &wrong = t.add(Nat::Restricted);
    wrong.meet.start(false, "ABCD-2345-EFGX", 1, t.setup());
    check(t.until([&] { return wrong.meet.state() == Meeting::NoGame; }, 60000), "a wrong code: no such game");
    Player &old = t.add(Nat::Restricted);
    old.meet.start(false, kCode, 2, t.setup());
    check(t.until([&] { return old.meet.state() == Meeting::OtherVersion; }, 60000), "another version of the game: said before anything else");
    saysYes(g);
    check(t.until([&] { return g.s.phase() == Phase::Joined; }, 40000), "after the yes they meet");
    const int quiet = g.meet.requests();
    t.until([] { return false; }, 60000);
    check(g.s.phase() == Phase::Joined && g.meet.requests() == quiet, "a minute later they play on, and the guest has asked the meeting point nothing more");
    // the host's program is started anew: another session, another port
    h.meet.stop(), h.meet.waitGone(3000);
    Player &again = t.add(Nat::Restricted);
    h.s.setTestGate({0x7F000001u, 9}); // the old one falls silent
    check(hosts(t, again, t.setup()) && t.until([&] { return g.s.phase() == Phase::Joined && again.s.players() == 3; }, 60000), "the host crashed and is back at another address: the guest finds it again");
    again.meet.stop(), again.meet.waitGone(3000);
    Player &late = t.add(Nat::Restricted);
    late.meet.start(false, kCode, 1, t.setup());
    check(t.until([&] { return late.meet.state() == Meeting::NoGame; }, 60000), "the host has ended: the room is gone at once");
}

static void serverDown()
{
    std::printf("no server, and a hostile one\n");
    Town t;
    Player &h = t.add(Nat::None), &lan = t.add(Nat::None);
    Meet::Setup dead = t.setup();
    dead.url = "http://127.0.0.1:9";
    std::string why;
    h.s.host({0x7F000001u, 0}, 4, kCode, why);
    h.meet.start(true, kCode, 1, dead);
    check(t.until([&] { return h.meet.state() == Meeting::Silent; }, 60000) && h.s.phase() == Phase::Hosting, "the server is down: the host's game is open all the same");
    lan.s.join(Address{0x7F000001u, h.s.port()}, kCode, why);
    check(t.until([&] { return lan.s.phase() == Phase::Joined; }, 5000), "and a friend joins by address as always");
    t.until([] { return false; }, 300000);
    check(h.meet.requests() <= 10, "it is asked less and less: " + std::to_string(h.meet.requests()) + " times in five minutes");

    // slow: an answer that never comes holds up nothing
    Player &slow = t.add(Nat::None);
    Meet::Setup stuck = t.setup();
    stuck.transport = [](const sa_https::Request &, const std::atomic<bool> *stop) {
        while (!*stop)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        sa_https::Response r;
        r.error = sa_https::Error::Cancelled;
        return r;
    };
    slow.meet.start(false, kCode, 1, stuck);
    t.until([&] { return !slow.meet.makesKeys(); }, 60000);
    const auto began = std::chrono::steady_clock::now();
    t.until([] { return false; }, 1600);
    slow.meet.stop(), slow.meet.waitGone(1000);
    check(std::chrono::steady_clock::now() - began < std::chrono::seconds(2), "a server that never answers holds up nothing");

    // It knows the room and all boxes it was ever given. It hands the host a guest's box again and again, and an old one of another session.
    const MeetKeys k = meetKeys(kCode);
    Player &victim = t.add(Nat::None);
    std::mutex mutex;
    std::string boxes;
    int mode = 0;
    Meet::Setup evil = t.setup();
    evil.transport = [&](const sa_https::Request &, const std::atomic<bool> *) {
        std::lock_guard<std::mutex> lock(mutex);
        static uint32_t seed = 7;
        sa_https::Response r;
        r.status = 200, r.body = "ok 3\n" + boxes;
        if (mode == 1)
            for (char &c : r.body)
                if ((seed = seed * 1103515245u + 12345u) >> 16 & 1)
                    c = static_cast<char>(seed >> 20);
        return r;
    };
    victim.s.host({0x7F000001u, 0}, 4, kCode, why);
    victim.meet.start(true, kCode, 1, evil);
    boxes = sealWays(k.guest, {12345, 1, false, {{0x7F000001u, 50000}}}) + "\n" + sealWays(k.host, {12345, 2, false, {{0x7F000001u, 50000}}}) + "\n" + std::string(kWaysDigits, '0') + "\n";
    t.until([] { return false; }, 60000);
    check(victim.meet.state() == Meeting::Open && victim.meet.punches() == 0, "boxes of another session, of the wrong kind or made up: the host sends nothing to anybody");
    {
        std::lock_guard<std::mutex> lock(mutex);
        mode = 1;
    }
    t.until([] { return false; }, 120000);
    check(victim.s.phase() == Phase::Hosting && victim.meet.punches() == 0, "noise for answers: nothing happens");
    victim.meet.stop(), victim.meet.waitGone(5000); // its thread uses what ends here
}

// friends with the code who are not friendly: the most a host sends
static void limits()
{
    std::printf("limits\n");
    const MeetKeys k = meetKeys(kCode);
    Town t;
    Player &h = t.add(Nat::None);
    std::mutex mutex;
    uint64_t session = 0, guest = 0;
    Meet::Setup p = t.setup();
    p.transport = [&](const sa_https::Request &q, const std::atomic<bool> *) {
        sa_https::Response r;
        r.status = 200, r.body = "ok 3\n";
        MeetWays w;
        std::lock_guard<std::mutex> lock(mutex);
        if (const size_t at = q.formBody.find("&box="); at != std::string::npos && openWays(k.host, q.formBody.substr(at + 5), w))
            session = w.session;
        for (int i = 0; i < 8; ++i)
            r.body += sealWays(k.guest, {session, ++guest, false, {{0x7F000001u, 9}, {0x7F000001u, 10}, {0x7F000001u, 11}, {0x7F000001u, 12}, {0x7F000001u, 13}, {0x7F000001u, 14}, {0x7F000001u, 15}, {0x7F000001u, 16}}}) + "\n";
        return r;
    };
    std::string why;
    h.s.host({0x7F000001u, 0}, 4, kCode, why);
    h.meet.start(true, kCode, 1, p);
    t.until([&] { return h.meet.punches() > 0; }, 60000);
    const int before = h.meet.punches();
    t.until([] { return false; }, 60000);
    const int all = h.meet.punches() - before;
    check(all > 100 && all <= 41 * 60, "eight new guests with eight addresses every three seconds: " + std::to_string(all / 60) + " small datagrams a second, no more than 40");
    h.meet.stop(), h.meet.waitGone(5000);
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    timeBeginPeriod(1); // a 1 ms sleep takes 15.6 ms by default
#endif
    g_url = argc > 1 ? argv[1] : "";
    boxes(), switchedOff(), routers(), courses(), serverDown(), limits();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}

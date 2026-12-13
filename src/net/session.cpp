// [sa] See session.h.
#include "net/session.h"

#include "util/sha256.h"

#include <cstdlib>

namespace sa_net
{
    namespace
    {
        constexpr double kHelloEveryMs = 500.0, kPingEveryMs = 1000.0;
        constexpr double kSeatRestMs = 3000.0;    // a seat stays empty this long after a player left: the others hear of it in between
        constexpr double kCookieMs = 10000.0;     // a cookie is good for one to two of these
        constexpr int kReadsPerPoll = 512;        // a flood cannot hold up the frame
        constexpr double kGuestPerSecond = 90.0, kStrangerPerSecond = 40.0; // datagrams a guest / all strangers together may send

        // a token bucket with one second's worth of room; false: too many
        bool allowed(double &tokens, double &at, double perSecond, double now)
        {
            tokens = std::min(perSecond, tokens + (now - at) * perSecond / 1000.0);
            at = now;
            if (tokens < 1.0)
                return false;
            tokens -= 1.0;
            return true;
        }
        bool due(double &next, double every, double now)
        {
            if (now < next)
                return false;
            next = now - next > every ? now + every : next + every; // keeps the rate, does not make up for a long pause
            return true;
        }
    }

    const char *reasonLine(Reason r)
    {
        static const char *const kLine[] = {
            "no reason given",
            "the game is full",
            "the other game speaks another multiplayer protocol: both need the same version",
            "the other game is another version: both need the same one",
            "the host ended the game",
            "the connection was lost",
        };
        static_assert(sizeof kLine / sizeof *kLine == static_cast<size_t>(Reason::Count), "one line per Reason");
        return kLine[r < Reason::Count ? static_cast<size_t>(r) : 0];
    }

    uint32_t Session::randomToken()
    {
        uint32_t t = 0;
        while (!t)
            t = static_cast<uint32_t>(m_random());
        return t;
    }

    void Session::start()
    {
        m_why.clear();
        m_id = -1;
        m_token = 0, m_seq = 0, m_cookie = 0, m_present = 0;
        m_nonce = randomToken();
        m_heard = m_nextHello = m_nextState = m_nextPing = 0;
        m_pingMs = -1;
        m_strangerAllowance = m_strangerAt = 0;
        m_count = {};
        for (uint64_t &s : m_secret)
            s = (static_cast<uint64_t>(m_random()) << 32) | m_random();
        m_guests = {};
        for (Remote &r : m_remotes)
            r = {};
    }

    bool Session::host(const Address &at, int maxPlayers, std::string &why)
    {
        leave();
        start();
        if (!m_udp.listen(at, why))
            return m_why = why, false;
        m_phase = Phase::Hosting;
        m_id = 0;
        m_maxPlayers = std::max(2, std::min(maxPlayers, kMaxPlayers));
        return true;
    }

    bool Session::join(const Address &to, std::string &why)
    {
        leave();
        start();
        if (!m_udp.connect(to, why))
            return m_why = why, false;
        m_phase = Phase::Joining;
        m_host = to;
        return true;
    }

    void Session::end(const std::string &why)
    {
        m_udp.close();
        m_phase = Phase::Ended;
        m_why = why;
        m_id = -1;
        for (Remote &r : m_remotes)
            r = {};
    }

    void Session::leave()
    {
        Message m;
        m.type = Type::Leave;
        m.reason = Reason::Bye;
        m_udp.setTestLink(0, 0, 0); // nothing sends a held-back datagram after this
        if (m_phase == Phase::Joined)
            send(m_host, m, m_token, m_now);
        else if (m_phase == Phase::Hosting)
            for (const Guest &g : m_guests)
                if (g.here)
                    send(g.at, m, g.token, m_now);
        end("");
        m_phase = Phase::Off;
    }

    void Session::send(const Address &to, Message m, uint32_t token, double now)
    {
        m.token = token;
        m_udp.send(to, encodeMessage(m), now);
        ++m_count.sent;
    }

    uint8_t Session::players() const
    {
        if (m_phase == Phase::Joined)
            return static_cast<uint8_t>(m_present | (1u << m_id));
        uint8_t mask = m_phase == Phase::Hosting ? 1 : 0;
        for (int i = 1; i < kMaxPlayers; ++i)
            if (m_guests[i].here)
                mask |= static_cast<uint8_t>(1u << i);
        return mask;
    }

    bool Session::remote(int player, double nowMs, PlayerState &out) const
    {
        if (player < 0 || player >= kMaxPlayers || player == m_id || !(players() >> player & 1) || nowMs - m_remotes[player].heard > kTimeoutMs)
            return false;
        return m_remotes[player].motion.sample(nowMs, out);
    }

    // The proof that a guest really has the address it sends from: it must give back what was sent there. Made from the address, so the
    // host has to remember nothing.
    uint64_t Session::cookieOf(const Address &a, uint32_t nonce, uint32_t round) const
    {
        std::vector<uint8_t> d;
        for (uint64_t s : m_secret)
            sa_util::putLe64(d, s);
        sa_util::putLe32(d, a.ip);
        sa_util::putLe16(d, a.port);
        sa_util::putLe32(d, nonce);
        sa_util::putLe32(d, round);
        const uint64_t c = std::strtoull(sa_util::sha256Hex(d.data(), d.size()).substr(0, 16).c_str(), nullptr, 16);
        return c ? c : 1;
    }

    void Session::takeState(const PlayerState &s, double now)
    {
        m_remotes[s.id].heard = now;
        m_remotes[s.id].motion.push(s, now);
    }

    void Session::dropGuest(int seat, Reason r, double now)
    {
        Guest &g = m_guests[seat];
        Message m;
        m.type = Type::Leave;
        m.reason = r;
        if (r != Reason::Bye)
            send(g.at, m, g.token, now);
        g = {};
        g.freeAt = now + kSeatRestMs;
        m_remotes[seat] = {};
        m_nextPing = now; // tell the others at once
    }

    void Session::hello(const Address &from, const Message &m, double now)
    {
        Message a;
        a.nonce = m.nonce;
        auto refuse = [&](Reason r) {
            a.type = Type::Refuse;
            a.reason = r;
            send(from, a, 0, now);
        };
        if (m.gameVersion != m_gameVersion)
            return refuse(Reason::OtherGame);
        const uint32_t round = static_cast<uint32_t>(now / kCookieMs);
        if (!m.cookie || (m.cookie != cookieOf(from, m.nonce, round) && m.cookie != cookieOf(from, m.nonce, round - 1)))
        {
            a.type = Type::Challenge;
            a.cookie = cookieOf(from, m.nonce, round);
            return send(from, a, 0, now);
        }
        int seat = 0;
        for (int i = 1; i < m_maxPlayers && !seat; ++i)
            if (m_guests[i].here && m_guests[i].at == from && m_guests[i].nonce == m.nonce)
                seat = i; // its Welcome was lost: the same one again
        for (int i = 1; i < m_maxPlayers && !seat; ++i)
            if (!m_guests[i].here && now >= m_guests[i].freeAt)
            {
                seat = i;
                Guest &g = m_guests[i];
                g = {};
                g.here = true, g.at = from, g.token = randomToken(), g.nonce = m.nonce;
                g.allowance = kGuestPerSecond, g.allowedAt = now;
                m_remotes[i] = {};
                m_nextPing = now;
            }
        if (!seat)
        {
            for (int i = 1; i < m_maxPlayers; ++i)
                if (!m_guests[i].here)
                    return; // a seat is free in a moment: it asks again
            return refuse(Reason::Full);
        }
        m_guests[seat].heard = now;
        a.type = Type::Welcome;
        a.newToken = m_guests[seat].token;
        a.playerId = static_cast<uint8_t>(seat);
        a.maxPlayers = static_cast<uint8_t>(m_maxPlayers);
        send(from, a, 0, now);
    }

    void Session::hostMessage(const Address &from, const Message &m, double now)
    {
        if (m.type == Type::Hello)
            return hello(from, m, now);
        int seat = 0;
        for (int i = 1; i < kMaxPlayers; ++i)
            if (m_guests[i].here && m_guests[i].at == from && m_guests[i].token == m.token)
                seat = i;
        if (!seat)
        {
            ++m_count.strange;
            return;
        }
        Guest &g = m_guests[seat];
        if (m.type == Type::State)
        {
            if (m.state.id != seat) // a guest speaks for itself only
            {
                ++m_count.strange;
                return;
            }
            g.heard = now;
            takeState(m.state, now);
            for (int i = 1; i < kMaxPlayers; ++i)
                if (i != seat && m_guests[i].here)
                    send(m_guests[i].at, m, m_guests[i].token, now);
        }
        else if (m.type == Type::Ping)
        {
            g.heard = now;
            Message a;
            a.type = Type::Pong;
            a.time = m.time;
            send(from, a, g.token, now);
        }
        else if (m.type == Type::Leave)
            dropGuest(seat, Reason::Bye, now);
    }

    void Session::guestMessage(const Message &m, double now)
    {
        if (m_phase == Phase::Joining)
        {
            if (m.nonce != m_nonce)
                return;
            if (m.type == Type::Challenge)
                m_cookie = m.cookie, m_nextHello = now;
            else if (m.type == Type::Refuse)
                end(reasonLine(m.reason));
            else if (m.type == Type::Welcome)
            {
                m_token = m.newToken, m_id = m.playerId, m_maxPlayers = m.maxPlayers;
                m_heard = now;
                m_phase = Phase::Joined;
            }
            return;
        }
        if (m.token != m_token)
        {
            ++m_count.strange;
            return;
        }
        m_heard = now;
        if (m.type == Type::State && m.state.id != m_id)
            takeState(m.state, now);
        else if (m.type == Type::Ping)
        {
            const uint8_t gone = static_cast<uint8_t>(m_present & ~m.players);
            for (int i = 0; i < kMaxPlayers; ++i)
                if (gone >> i & 1)
                    m_remotes[i] = {};
            m_present = m.players;
        }
        else if (m.type == Type::Pong)
            m_pingMs = std::fmod(now, 4294967296.0) - m.time;
        else if (m.type == Type::Leave)
            end(reasonLine(m.reason));
    }

    void Session::readAll(double now)
    {
        uint8_t buf[kMaxBytes];
        Address from;
        for (int i = 0; i < kReadsPerPoll && m_udp.isOpen(); ++i)
        {
            const int n = m_udp.receive(buf, sizeof buf, from);
            if (n < 0)
                return;
            ++m_count.received;
            if (m_phase == Phase::Hosting)
            {
                Guest *g = nullptr;
                for (Guest &x : m_guests)
                    if (x.here && x.at == from)
                        g = &x;
                if (!(g ? allowed(g->allowance, g->allowedAt, kGuestPerSecond, now) : allowed(m_strangerAllowance, m_strangerAt, kStrangerPerSecond, now)))
                {
                    ++m_count.limited;
                    continue;
                }
            }
            Message m;
            const Decoded d = decodeMessage(buf, static_cast<size_t>(n), m);
            if (d == Decoded::OtherProtocol && m_phase == Phase::Hosting && m.type == Type::Hello && n >= static_cast<int>(kHelloBytes))
            {
                Message a;
                a.type = Type::Refuse;
                a.nonce = m.nonce;
                a.reason = Reason::OtherProtocol;
                send(from, a, 0, now);
            }
            else if (d == Decoded::OtherProtocol && m_phase == Phase::Joining && m.type == Type::Refuse && m.nonce == m_nonce)
                end(reasonLine(Reason::OtherProtocol));
            else if (d != Decoded::Ok)
                ++m_count.bad;
            else if (m_phase == Phase::Hosting)
                hostMessage(from, m, now);
            else
                guestMessage(m, now);
        }
    }

    void Session::poll(double now, const PlayerState *local)
    {
        m_now = now;
        if (!m_udp.isOpen())
            return;
        readAll(now);
        if (m_phase == Phase::Joining && due(m_nextHello, kHelloEveryMs, now))
        {
            Message m;
            m.type = Type::Hello;
            m.nonce = m_nonce, m.gameVersion = m_gameVersion, m.cookie = m_cookie;
            send(m_host, m, 0, now);
            m_cookie = 0; // an answer that got lost: the next Hello asks for a fresh one
        }
        if (m_phase == Phase::Joined && now - m_heard > kTimeoutMs)
            end(reasonLine(Reason::Timeout));
        if (m_phase == Phase::Hosting)
            for (int i = 1; i < kMaxPlayers; ++i)
                if (m_guests[i].here && now - m_guests[i].heard > kTimeoutMs)
                    dropGuest(i, Reason::Timeout, now);
        if (m_phase != Phase::Hosting && m_phase != Phase::Joined)
            return m_udp.flush(now);

        auto toAll = [&](const Message &m) {
            if (m_phase == Phase::Joined)
                return send(m_host, m, m_token, now);
            for (const Guest &g : m_guests)
                if (g.here)
                    send(g.at, m, g.token, now);
        };
        const uint32_t clock = static_cast<uint32_t>(std::fmod(now, 4294967296.0));
        if (due(m_nextPing, kPingEveryMs, now))
        {
            Message m;
            m.type = Type::Ping;
            m.time = clock;
            m.players = m_phase == Phase::Hosting ? players() : 0;
            toAll(m);
        }
        if (local && due(m_nextState, kStateEveryMs, now))
        {
            Message m;
            m.type = Type::State;
            m.state = *local;
            m.state.id = static_cast<uint8_t>(m_id);
            m.state.seq = ++m_seq;
            m.state.time = clock;
            if (validState(m.state)) // nobody would take it
                toAll(m);
        }
        m_udp.flush(now);
    }
}

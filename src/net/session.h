// [sa] A multiplayer session (docs/MULTIPLAYER.md): hosting or joining, who is here, and the players' States in and out. Knows the
// protocol and the clock, nothing about the game; runs in whatever thread calls poll() (one at a time).
//
// The host is player 0 and passes every guest's State on to the others, so guests only ever talk to the host. Nothing is sent or
// opened before host() / join().
#pragma once

#include "net/interp.h"
#include "net/protocol.h"
#include "net/udp.h"

#include <array>
#include <random>
#include <string>

namespace sa_net
{
    enum class Phase { Off, Hosting, Joining, Joined, Ended }; // Ended: the guest's session is over, why() says how

    struct Counters
    {
        uint64_t sent = 0, received = 0, bad = 0, strange = 0, limited = 0; // bad: not a valid message; strange: no such guest / token
    };

    class Session
    {
    public:
        // how often a State leaves (ms), how long a silent partner stays (ms)
        static constexpr double kStateEveryMs = 1000.0 / 30.0, kTimeoutMs = 10000.0;

        explicit Session(uint32_t gameVersion) : m_gameVersion(gameVersion) {}

        bool host(const Address &at, int maxPlayers, std::string &why);
        bool join(const Address &to, std::string &why);
        void leave(); // tells the others and closes the socket; the State of everyone is forgotten

        // once a frame: reads what arrived, answers, sends what is due. `local`: this player now, null while there is none (a menu, a
        // loading screen); then nothing is sent but the session goes on
        void poll(double nowMs, const PlayerState *local);

        Phase phase() const { return m_phase; }
        const std::string &why() const { return m_why; } // the last reason a session ended or could not start
        int id() const { return m_id; }                  // this player's number (host 0), -1 while not in
        int maxPlayers() const { return m_maxPlayers; }
        uint16_t port() const { return m_udp.port(); }
        uint8_t players() const; // bit n: player n is here (this one too)
        double pingMs() const { return m_pingMs; } // a guest's way to the host and back, -1: not known
        const Counters &counters() const { return m_count; }
        // another player as it is now (interpolated); false: not here, or nothing heard of it yet
        bool remote(int player, double nowMs, PlayerState &out) const;
        void setTestLink(int delayMs, int jitterMs, int lossPercent) { m_udp.setTestLink(delayMs, jitterMs, lossPercent); }

    private:
        struct Guest // host: one seat
        {
            bool here = false;
            Address at;
            uint32_t token = 0, nonce = 0;
            double heard = 0, freeAt = 0, allowance = 0, allowedAt = 0;
        };
        struct Remote
        {
            Interpolator motion;
            double heard = 0;
        };

        void readAll(double now);
        void hostMessage(const Address &from, const Message &m, double now);
        void hello(const Address &from, const Message &m, double now);
        void guestMessage(const Message &m, double now);
        void takeState(const PlayerState &s, double now);
        void dropGuest(int seat, Reason r, double now);
        void end(const std::string &why);
        void start();
        void send(const Address &to, Message m, uint32_t token, double now);
        uint64_t cookieOf(const Address &a, uint32_t nonce, uint32_t round) const;
        uint32_t randomToken();

        Udp m_udp;
        Phase m_phase = Phase::Off;
        std::string m_why;
        uint32_t m_gameVersion;
        int m_id = -1, m_maxPlayers = kMaxPlayers;
        Address m_host;
        uint32_t m_token = 0, m_nonce = 0, m_seq = 0;
        uint64_t m_cookie = 0;
        uint8_t m_present = 0; // guest: the host's last word on who is here
        double m_heard = 0, m_nextHello = 0, m_nextState = 0, m_nextPing = 0, m_pingMs = -1, m_now = 0;
        double m_strangerAllowance = 0, m_strangerAt = 0;
        std::array<uint64_t, 4> m_secret{};
        std::array<Guest, kMaxPlayers> m_guests;
        std::array<Remote, kMaxPlayers> m_remotes;
        Counters m_count;
        std::random_device m_random;
    };

    const char *reasonLine(Reason r);
}

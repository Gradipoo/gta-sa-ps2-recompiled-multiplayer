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
#include <deque>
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

        // `code`: what a guest has to know to join (cleanCode); "" lets everyone in
        bool host(const Address &at, int maxPlayers, const std::string &code, std::string &why);
        bool join(const Address &to, const std::string &code, std::string &why);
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
        // this player's name, and another's ("" while it is not known or none was given)
        void setName(const std::string &name) { writeName(m_own, name); }
        std::string name(int player) const;
        // A mod's message: arrives once, in order, on every computer it is for. False: not connected, that player is not here, the
        // values cannot be sent, or too many are still on their way.
        bool sendEvent(ModEvent e);
        bool takeEvent(ModEvent &out); // the next one that arrived for this player
        // the host's time of day and weather: set by the host, read by the guests (set == 0: not known)
        void setClock(const Clock &c) { m_clock = c; }
        const Clock &clock() const { return m_clock; }
        void setRules(uint8_t r) { m_rules = r; } // the host's: Rules
        uint8_t rules() const { return m_rules; }
        // the cars and people this player looks after, to everybody: as often as the caller likes, split into datagrams here
        void sendCrowd(const std::vector<CrowdOne> &all, double nowMs);
        bool takeCrowd(CrowdPart &out); // the next part that arrived
        void setTestLink(int delayMs, int jitterMs, int lossPercent) { m_udp.setTestLink(delayMs, jitterMs, lossPercent); }

    private:
        struct Line // the keys of one link: ours to write with, the other side's to read with
        {
            Key out{}, in{};
            uint64_t sent = 0;
            Replay seen;
        };
        struct Guest // host: one seat
        {
            bool here = false;
            Address at;
            uint32_t token = 0, nonce = 0;
            double heard = 0, freeAt = 0, allowance = 0, allowedAt = 0;
            Line line;
            Message welcome; // sent again when it got lost
        };
        // the events between this side and one other, both ways
        struct Link
        {
            std::deque<ModEvent> out; // not confirmed yet; the first has the number `first`
            uint32_t first = 1, expect = 1;
            size_t sent = 0; // how many of them went out already
            double again = 0;
            bool ack = false;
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
        static bool queueEvent(Link &l, const ModEvent &e);
        void serveLink(int partner, double now);
        void eventMessage(Link &l, const Message &m, int seat); // seat: the guest it came from, 0: the host
        void answerLook(const Address &from, const Message &m, double now);
        // what the session key and the proofs are made of
        Key derive(const char *what, const Message &m) const;
        void makeLine(Line &l, const Message &welcome, bool host) const;
        void send(const Address &to, Message m, uint32_t token, double now); // readable: the handshake and the search
        void sendTo(int partner, Message m, double now);                     // encrypted: to a seat (host), or 0: to the host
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
        std::string m_code;
        Key m_key{};                   // made from the code and m_salt
        std::array<uint8_t, 16> m_salt{};
        bool m_haveKey = false;
        Line m_line; // guest: to the host
        Clock m_clock;
        uint8_t m_rules = 0;
        std::deque<CrowdPart> m_crowd;
        uint8_t m_present = 0; // guest: the host's last word on who is here
        double m_heard = 0, m_nextHello = 0, m_nextState = 0, m_nextPing = 0, m_pingMs = -1, m_now = 0;
        double m_strangerAllowance = 0, m_strangerAt = 0;
        std::array<uint64_t, 4> m_secret{};
        std::array<Guest, kMaxPlayers> m_guests;
        std::array<Remote, kMaxPlayers> m_remotes;
        std::array<Link, kMaxPlayers> m_links; // host: one per seat; a guest: [0], to the host
        std::deque<ModEvent> m_events;
        char m_own[kNameBytes] = {};                    // this player's name
        char m_names[kMaxPlayers][kNameBytes] = {};     // the others', by their number
        Counters m_count;
        std::random_device m_random;
    };

    const char *reasonLine(Reason r);
}

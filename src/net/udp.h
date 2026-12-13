// [sa] One non-blocking IPv4 UDP socket for the multiplayer session (docs/MULTIPLAYER.md), the same on every platform. No thread:
// the session asks for what has arrived. For tests it can lose and delay what it sends.
#pragma once

#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace sa_net
{
    struct Address
    {
        uint32_t ip = 0; // host byte order; 0: every network of this computer (only to listen on)
        uint16_t port = 0;
        bool operator==(const Address &o) const { return ip == o.ip && port == o.port; }
        bool operator!=(const Address &o) const { return !(*this == o); }
    };
    // "192.168.1.20:7777" (or "localhost:7777"); with `portOnly` also "7777" (ip 0). Numbers only: a name would need a lookup, which
    // can stop the game for seconds. False: not an address, or port 0.
    bool parseAddress(const std::string &text, bool portOnly, Address &out);

    class Udp
    {
    public:
        Udp() = default;
        ~Udp() { close(); }
        Udp(const Udp &) = delete;
        Udp &operator=(const Udp &) = delete;

        bool listen(const Address &at, std::string &why); // the host: anyone may send to it
        bool connect(const Address &to, std::string &why); // a guest: the system drops what does not come from `to`
        void close();
        bool isOpen() const { return m_open; }
        uint16_t port() const { return m_port; } // the port listen() got (0 asked for: the system's choice)

        void send(const Address &to, const std::vector<uint8_t> &data, double nowMs);
        // the next datagram that has arrived; its length (one longer than `size` comes as size + 1: the caller drops it), -1: none
        int receive(uint8_t *buf, size_t size, Address &from);
        void flush(double nowMs); // sends what a test's delay held back

        // tests: every datagram sent is lost with `lossPercent`, the others leave delayMs + 0..jitterMs later
        void setTestLink(int delayMs, int jitterMs, int lossPercent) { m_delay = delayMs, m_jitter = jitterMs, m_loss = lossPercent; }

    private:
        bool open(std::string &why);
        void sendNow(const Address &to, const std::vector<uint8_t> &data);

        struct Held
        {
            double at;
            Address to;
            std::vector<uint8_t> data;
        };
        intptr_t m_socket = -1;
        bool m_open = false, m_connected = false;
        Address m_peer;
        uint16_t m_port = 0;
        int m_delay = 0, m_jitter = 0, m_loss = 0;
        std::vector<Held> m_held;
        std::minstd_rand m_rand{12345};
    };
}

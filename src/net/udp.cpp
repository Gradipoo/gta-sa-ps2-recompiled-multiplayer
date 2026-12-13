// [sa] See udp.h.
#include "net/udp.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <cstdio>
#include <cstdlib>

namespace sa_net
{
    namespace
    {
#if defined(_WIN32)
        using Handle = SOCKET;
        using Length = int;
        void closeHandle(Handle s) { ::closesocket(s); }
        std::string socketError() { return "error " + std::to_string(WSAGetLastError()); }
        bool tooLong() { return WSAGetLastError() == WSAEMSGSIZE; }
        // "nobody listens there" of an earlier send: not this datagram's fault, the next may be fine
        bool portUnreachable() { return WSAGetLastError() == WSAECONNRESET; }
#else
        using Handle = int;
        using Length = socklen_t;
        void closeHandle(Handle s) { ::close(s); }
        std::string socketError() { return std::strerror(errno); }
        bool tooLong() { return false; } // recvfrom cuts it and gives the buffer's length
        bool portUnreachable() { return errno == ECONNREFUSED || errno == EINTR; }
#endif
        sockaddr_in toSystem(const Address &a)
        {
            sockaddr_in s{};
            s.sin_family = AF_INET;
            s.sin_port = htons(a.port);
            s.sin_addr.s_addr = htonl(a.ip);
            return s;
        }
    }

    bool parseAddress(const std::string &text, bool portOnly, Address &out)
    {
        const size_t colon = text.rfind(':');
        const std::string port = colon == std::string::npos ? text : text.substr(colon + 1);
        std::string ip = colon == std::string::npos ? std::string() : text.substr(0, colon);
        if ((ip.empty() && (!portOnly || colon != std::string::npos)) || port.empty() || port.size() > 5 ||
            port.find_first_not_of("0123456789") != std::string::npos)
            return false;
        const int p = std::atoi(port.c_str());
        if (p < 1 || p > 65535)
            return false;
        Address a;
        a.port = static_cast<uint16_t>(p);
        if (ip == "localhost")
            ip = "127.0.0.1";
        if (!ip.empty())
        {
            unsigned b[4];
            char rest;
            if (ip.size() > 15 || ip.find_first_not_of("0123456789.") != std::string::npos ||
                std::sscanf(ip.c_str(), "%3u.%3u.%3u.%3u%c", &b[0], &b[1], &b[2], &b[3], &rest) != 4 || b[0] > 255 || b[1] > 255 || b[2] > 255 ||
                b[3] > 255)
                return false;
            a.ip = (b[0] << 24) | (b[1] << 16) | (b[2] << 8) | b[3];
            if (a.ip == 0 && !portOnly)
                return false;
        }
        out = a;
        return true;
    }

    bool Udp::open(std::string &why)
    {
        close();
#if defined(_WIN32)
        WSADATA data;
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
            return why = "no network", false;
        const Handle s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == INVALID_SOCKET)
        {
            why = socketError();
            WSACleanup();
            return false;
        }
        u_long on = 1;
        ::ioctlsocket(s, FIONBIO, &on);
#else
        const Handle s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s < 0)
            return why = socketError(), false;
        ::fcntl(s, F_SETFL, ::fcntl(s, F_GETFL, 0) | O_NONBLOCK);
        ::fcntl(s, F_SETFD, FD_CLOEXEC); // "Restart now" starts a new process: the port must not go with it
#endif
        m_socket = static_cast<intptr_t>(s);
        m_open = true;
        return true;
    }

    bool Udp::listen(const Address &at, std::string &why)
    {
        if (!open(why))
            return false;
        sockaddr_in a = toSystem(at);
        Length n = sizeof a;
        if (::bind(static_cast<Handle>(m_socket), reinterpret_cast<sockaddr *>(&a), n) != 0 ||
            ::getsockname(static_cast<Handle>(m_socket), reinterpret_cast<sockaddr *>(&a), &n) != 0)
        {
            why = socketError();
            close();
            return false;
        }
        m_port = ntohs(a.sin_port);
        return true;
    }

    bool Udp::connect(const Address &to, std::string &why)
    {
        if (!open(why))
            return false;
        const sockaddr_in a = toSystem(to);
        if (::connect(static_cast<Handle>(m_socket), reinterpret_cast<const sockaddr *>(&a), sizeof a) != 0)
        {
            why = socketError();
            close();
            return false;
        }
        m_peer = to;
        m_connected = true;
        return true;
    }

    void Udp::close()
    {
        if (!m_open)
            return;
        closeHandle(static_cast<Handle>(m_socket));
#if defined(_WIN32)
        WSACleanup();
#endif
        m_socket = -1;
        m_open = m_connected = false;
        m_port = 0;
        m_held.clear();
    }

    void Udp::sendNow(const Address &to, const std::vector<uint8_t> &data)
    {
        // a full buffer or an unreachable host drops the datagram: the protocol lives with lost ones
        const auto *p = reinterpret_cast<const char *>(data.data());
        if (m_connected)
            (void)::send(static_cast<Handle>(m_socket), p, static_cast<int>(data.size()), 0);
        else
        {
            const sockaddr_in a = toSystem(to);
            (void)::sendto(static_cast<Handle>(m_socket), p, static_cast<int>(data.size()), 0, reinterpret_cast<const sockaddr *>(&a), sizeof a);
        }
    }

    void Udp::send(const Address &to, const std::vector<uint8_t> &data, double nowMs)
    {
        if (!m_open)
            return;
        if (m_loss > 0 && static_cast<int>(m_rand() % 100u) < m_loss)
            return;
        if (m_delay <= 0 && m_jitter <= 0)
            return sendNow(to, data);
        if (m_held.size() < 4096)
            m_held.push_back({nowMs + m_delay + (m_jitter > 0 ? static_cast<double>(m_rand() % static_cast<unsigned>(m_jitter + 1)) : 0.0), to, data});
    }

    void Udp::flush(double nowMs)
    {
        size_t kept = 0;
        for (size_t i = 0; i < m_held.size(); ++i)
        {
            if (m_held[i].at <= nowMs)
                sendNow(m_held[i].to, m_held[i].data);
            else
            {
                if (kept != i)
                    m_held[kept] = std::move(m_held[i]);
                ++kept;
            }
        }
        m_held.resize(kept);
    }

    int Udp::receive(uint8_t *buf, size_t size, Address &from)
    {
        if (!m_open)
            return -1;
        // one byte more than asked: a datagram that does not fit is told apart from one that just does
        uint8_t big[2048];
        const size_t room = size + 1 < sizeof big ? size + 1 : sizeof big;
        for (int tries = 0; tries < 16; ++tries)
        {
            sockaddr_in a{};
            Length n = sizeof a;
            const auto got = ::recvfrom(static_cast<Handle>(m_socket), reinterpret_cast<char *>(big), static_cast<int>(room), 0,
                                        reinterpret_cast<sockaddr *>(&a), &n);
            if (got < 0)
            {
                if (portUnreachable())
                    continue;
                if (!tooLong())
                    return -1;
            }
            from = m_connected ? m_peer : Address{ntohl(a.sin_addr.s_addr), ntohs(a.sin_port)};
            if (got < 0 || static_cast<size_t>(got) > size)
                return static_cast<int>(size) + 1;
            for (int i = 0; i < static_cast<int>(got); ++i)
                buf[i] = big[i];
            return static_cast<int>(got);
        }
        return -1;
    }

}

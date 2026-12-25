// [sa] Online co-op: open a UDP port on the player's router without the player doing anything (UPnP IGD, then NAT-PMP,
// then PCP). Taken from the user's own Fuzion Frenzy recompilation (src/net/port_map.cpp), without its relay process
// and guard: here the game's own socket is the one mapped, and the mapping is removed when hosting stops.
#include "game/sa_portmap.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace gtasa::portmap {
static bool Ipv4Bytes(const char* text, uint8_t out[4]) {
    if (!text || !text[0] || !out) return false;
    unsigned a = 0, b = 0, c = 0, d = 0;
    char extra = 0;
    if (std::sscanf(text, "%u.%u.%u.%u%c", &a, &b, &c, &d, &extra) != 4) return false;
    if (a > 255 || b > 255 || c > 255 || d > 255) return false;
    out[0] = uint8_t(a);
    out[1] = uint8_t(b);
    out[2] = uint8_t(c);
    out[3] = uint8_t(d);
    return true;
}

bool PublicIPv4(const char* text) {
    uint8_t o[4];
    if (!Ipv4Bytes(text, o)) return false;
    if (o[0] == 0 || o[0] == 10 || o[0] == 127) return false;
    if (o[0] == 172 && o[1] >= 16 && o[1] <= 31) return false;
    if (o[0] == 192 && o[1] == 168) return false;
    if (o[0] == 100 && o[1] >= 64 && o[1] <= 127) return false;
    if (o[0] == 169 && o[1] == 254) return false;
    if (o[0] >= 224) return false;
    return true;
}

bool BuildPcpMap(uint8_t* out, int out_n, const uint8_t nonce[12], const char* client_ip, uint16_t internal_port,
                 uint16_t external_port, uint32_t lifetime) {
    if (!out || out_n < 60 || !nonce || internal_port == 0) return false;
    uint8_t client[4];
    if (!Ipv4Bytes(client_ip, client)) return false;
    std::memset(out, 0, 60);
    out[0] = 2;
    out[1] = 1;
    out[4] = uint8_t(lifetime >> 24);
    out[5] = uint8_t(lifetime >> 16);
    out[6] = uint8_t(lifetime >> 8);
    out[7] = uint8_t(lifetime);
    out[18] = 0xff;
    out[19] = 0xff;
    std::memcpy(out + 20, client, 4);
    std::memcpy(out + 24, nonce, 12);
    out[36] = 17;
    out[40] = uint8_t(internal_port >> 8);
    out[41] = uint8_t(internal_port);
    out[42] = uint8_t(external_port >> 8);
    out[43] = uint8_t(external_port);
    return true;
}

bool ParsePcpMap(const uint8_t* pkt, int n, const uint8_t nonce[12], uint16_t internal_port, char* external_ip, int ip_n,
                 uint16_t* external_port, uint32_t* lifetime) {
    if (!pkt || n < 60 || !nonce || !external_ip || ip_n < 16 || !external_port || !lifetime) return false;
    if (pkt[0] != 2 || pkt[1] != 0x81 || pkt[3] != 0) return false;
    if (std::memcmp(pkt + 24, nonce, 12) != 0) return false;
    if (pkt[36] != 17) return false;
    unsigned internal = (unsigned(pkt[40]) << 8) | unsigned(pkt[41]);
    if (internal != internal_port) return false;
    unsigned pub = (unsigned(pkt[42]) << 8) | unsigned(pkt[43]);
    if (pub == 0 || pub > 65535) return false;
    for (int i = 0; i < 10; i++)
        if (pkt[44 + i] != 0) return false;
    if (pkt[54] != 0xff || pkt[55] != 0xff) return false;
    *lifetime = (uint32_t(pkt[4]) << 24) | (uint32_t(pkt[5]) << 16) | (uint32_t(pkt[6]) << 8) | uint32_t(pkt[7]);
    *external_port = uint16_t(pub);
    std::snprintf(external_ip, size_t(ip_n), "%u.%u.%u.%u", pkt[56], pkt[57], pkt[58], pkt[59]);
    return true;
}
}  // namespace gtasa::portmap

#include <atomic>
#include <cerrno>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#if defined(_MSC_VER)
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")
#endif
#include <windows.h>
#include <iphlpapi.h>

#include <random>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <libproc.h>
#include <net/route.h>
#include <stdlib.h>
#include <sys/sysctl.h>
#else
#include <net/if.h>
#endif

extern char** environ;
#endif

namespace gtasa::portmap {
namespace {

constexpr int kLease = 3600;
constexpr const char* kNoRelay = "Could not start the relay.";
constexpr const char* kNoPort = "The router did not open the port.";
constexpr const char* kNoInet = "Internet play is not available.";

// Sockets and processes differ on Windows. A socket is Sock, a process is its pid.
#if defined(_WIN32)
using Sock = SOCKET;
using SockLen = int;
constexpr Sock kNoSock = INVALID_SOCKET;
#ifndef POLLIN
#define POLLIN POLLRDNORM
#endif

struct WsaOnce {
    WsaOnce() {
        WSADATA w;
        WSAStartup(MAKEWORD(2, 2), &w);
    }
};

Sock OpenSock(int family, int type, int proto) {
    static WsaOnce wsa;
    return socket(family, type, proto);
}

void CloseSock(Sock s) {
    if (s != kNoSock) closesocket(s);
}

int Poll(Sock s, short events, int ms) {
    WSAPOLLFD p{};
    p.fd = s;
    p.events = events == POLLOUT ? POLLWRNORM : POLLRDNORM;
    return WSAPoll(&p, 1, ms);
}

void SetBlocking(Sock s, bool on) {
    u_long nb = on ? 0 : 1;
    ioctlsocket(s, FIONBIO, &nb);
}

bool ConnectPending() { return WSAGetLastError() == WSAEWOULDBLOCK; }
bool SockRetry() {
    int e = WSAGetLastError();
    return e == WSAEINTR || e == WSAEWOULDBLOCK;
}
int SelfPid() { return int(GetCurrentProcessId()); }
#else
using Sock = int;
using SockLen = socklen_t;
constexpr Sock kNoSock = -1;

Sock OpenSock(int family, int type, int proto) { return socket(family, type, proto); }

void CloseSock(Sock s) {
    if (s >= 0) close(s);
}

int Poll(Sock s, short events, int ms) {
    pollfd p{s, events, 0};
    return poll(&p, 1, ms);
}

void SetBlocking(Sock s, bool on) {
    int flags = fcntl(s, F_GETFL, 0);
    if (flags < 0) return;
    fcntl(s, F_SETFL, on ? (flags & ~O_NONBLOCK) : (flags | O_NONBLOCK));
}

bool ConnectPending() { return errno == EINPROGRESS; }
bool SockRetry() { return errno == EINTR || errno == EAGAIN; }
int SelfPid() { return int(getpid()); }
#endif

int SendTo(Sock s, const void* data, int n, const sockaddr_in& to) {
    return int(sendto(s, static_cast<const char*>(data), n, 0, reinterpret_cast<const sockaddr*>(&to), sizeof to));
}

int RecvFrom(Sock s, void* buf, int cap, sockaddr_in* from) {
    SockLen fl = sizeof *from;
    return int(recvfrom(s, static_cast<char*>(buf), cap, 0, reinterpret_cast<sockaddr*>(from), &fl));
}

bool SameText(const char* a, const char* b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (x >= 'a' && x <= 'z') x = char(x - 32);
        if (y >= 'a' && y <= 'z') y = char(y - 32);
        if (x != y) return false;
        if (!x) return true;
    }
    return true;
}

struct MapState {
    int kind = 0;  // 1 UPnP, 2 NAT-PMP, 3 PCP
    int relay_pid = -1;
    int guard_pid = -1;
    uint16_t local_port = 0;
    uint16_t public_port = 0;
    char public_ip[16]{};
    char relay_start[80]{};
    char guard_start[80]{};
    char gateway[64]{};
    char client[64]{};
    char service[128]{};
    char control[512]{};
    uint8_t nonce[12]{};
};

std::mutex g_mu;
MapState g_state;
std::atomic<int> g_gen{0};

void SetErr(char* error, int error_n, const char* text) {
    if (error && error_n > 0) std::snprintf(error, size_t(error_n), "%s", text ? text : "");
}

Sock Dial(const char* host, int port) {
    char port_s[8];
    std::snprintf(port_s, sizeof port_s, "%d", port);
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
#if defined(_WIN32)
    static WsaOnce wsa;  // getaddrinfo needs Winsock before the first socket.
#endif
    if (getaddrinfo(host, port_s, &hints, &res) != 0) return kNoSock;
    Sock fd = kNoSock;
    for (addrinfo* it = res; it; it = it->ai_next) {
        fd = OpenSock(it->ai_family, it->ai_socktype, it->ai_protocol);
        if (fd == kNoSock) continue;
#if defined(SO_NOSIGPIPE)
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
        SetBlocking(fd, false);
        int rc = connect(fd, it->ai_addr, SockLen(it->ai_addrlen));
        if (rc != 0 && !ConnectPending()) {
            CloseSock(fd);
            fd = kNoSock;
            continue;
        }
        if (Poll(fd, POLLOUT, 2000) <= 0) {
            CloseSock(fd);
            fd = kNoSock;
            continue;
        }
        int err = 0;
        SockLen el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&err), &el);
        if (err != 0) {
            CloseSock(fd);
            fd = kNoSock;
            continue;
        }
        SetBlocking(fd, true);
        break;
    }
    freeaddrinfo(res);
    return fd;
}

bool SendAll(Sock fd, const char* data, int n) {
    int off = 0;
    while (off < n) {
        if (Poll(fd, POLLOUT, 3000) <= 0) return false;
#if defined(MSG_NOSIGNAL)
        int w = int(send(fd, data + off, size_t(n - off), MSG_NOSIGNAL));
#else
        int w = int(send(fd, data + off, n - off, 0));
#endif
        if (w < 0) {
            if (SockRetry()) continue;
            return false;
        }
        if (w == 0) return false;
        off += int(w);
    }
    return true;
}

bool RecvAppend(Sock fd, std::string* raw, int cap) {
    char buf[2048];
    int pr = Poll(fd, POLLIN, 3000);
    if (pr < 0 && SockRetry()) return true;
    if (pr <= 0) return false;
    int n = int(recv(fd, buf, int(sizeof buf), 0));
    if (n < 0) return SockRetry();
    if (n == 0) return false;
    if (int(raw->size()) + int(n) > cap) return false;
    raw->append(buf, buf + n);
    return true;
}

void Decode(const char* in, int len, char* out, int n) {
    int j = 0;
    for (int i = 0; i < len && j + 1 < n;) {
        if (in[i] == '&') {
            if (i + 5 <= len && std::memcmp(in + i, "&amp;", 5) == 0) {
                out[j++] = '&';
                i += 5;
                continue;
            }
            if (i + 4 <= len && std::memcmp(in + i, "&lt;", 4) == 0) {
                out[j++] = '<';
                i += 4;
                continue;
            }
            if (i + 4 <= len && std::memcmp(in + i, "&gt;", 4) == 0) {
                out[j++] = '>';
                i += 4;
                continue;
            }
            if (i + 6 <= len && std::memcmp(in + i, "&quot;", 6) == 0) {
                out[j++] = '"';
                i += 6;
                continue;
            }
        }
        out[j++] = in[i++];
    }
    out[j] = '\0';
}

bool TagText(const std::string& xml, const char* tag, char* out, int n) {
    if (out && n > 0) out[0] = '\0';
    const char* p = xml.c_str();
    size_t tlen = std::strlen(tag);
    while ((p = std::strstr(p, tag)) != nullptr) {
        if (p > xml.c_str()) {
            char before = p[-1];
            if (before != '<' && before != ':') {
                p += tlen;
                continue;
            }
        }
        const char* gt = std::strchr(p, '>');
        if (!gt) return false;
        if (gt > p && gt[-1] == '/') {
            p = gt + 1;
            continue;
        }
        const char* start = gt + 1;
        const char* end = std::strstr(start, "</");
        if (!end) return false;
        while (start < end && (*start == ' ' || *start == '\n' || *start == '\r' || *start == '\t')) start++;
        while (end > start && (end[-1] == ' ' || end[-1] == '\n' || end[-1] == '\r' || end[-1] == '\t')) end--;
        Decode(start, int(end - start), out, n);
        return true;
    }
    return false;
}

struct Url {
    char host[256]{};
    int port = 80;
    char path[700]{};
};

bool ParseUrl(const char* text, Url* u) {
    std::memset(u, 0, sizeof *u);
    u->port = 80;
    if (!text || std::strncmp(text, "http://", 7) != 0) return false;
    const char* p = text + 7;
    const char* slash = std::strchr(p, '/');
    const char* host_end = slash ? slash : p + std::strlen(p);
    const char* colon = nullptr;
    for (const char* q = p; q < host_end; q++)
        if (*q == ':') colon = q;
    int host_n = int((colon ? colon : host_end) - p);
    if (host_n <= 0 || host_n >= int(sizeof u->host)) return false;
    std::memcpy(u->host, p, size_t(host_n));
    u->host[host_n] = '\0';
    if (colon) {
        int port = std::atoi(colon + 1);
        if (port <= 0 || port > 65535) return false;
        u->port = port;
    }
    if (!slash) std::snprintf(u->path, sizeof u->path, "/");
    else if (std::strlen(slash) >= sizeof u->path) return false;
    else std::snprintf(u->path, sizeof u->path, "%s", slash);
    return true;
}

bool JoinUrl(const char* base, const char* ref, char* out, int n) {
    if (!ref || !ref[0] || !out || n < 8) return false;
    if (std::strncmp(ref, "http://", 7) == 0) {
        if (int(std::strlen(ref)) >= n) return false;
        std::snprintf(out, size_t(n), "%s", ref);
        return true;
    }
    Url base_url;
    if (!ParseUrl(base, &base_url)) return false;
    if (ref[0] == '/') {
        return std::snprintf(out, size_t(n), "http://%s:%d%s", base_url.host, base_url.port, ref) < n;
    }
    const char* slash = std::strrchr(base + 7, '/');
    if (!slash) return std::snprintf(out, size_t(n), "http://%s:%d/%s", base_url.host, base_url.port, ref) < n;
    int keep = int(slash - base) + 1;
    if (keep + int(std::strlen(ref)) >= n) return false;
    std::memcpy(out, base, size_t(keep));
    std::snprintf(out + keep, size_t(n - keep), "%s", ref);
    return true;
}

bool Http(const Url& url, const char* body, const char* soap_action, std::string* raw) {
    Sock fd = Dial(url.host, url.port);
    if (fd == kNoSock) return false;
    char head[1400];
    int body_n = body ? int(std::strlen(body)) : 0;
    int hn = 0;
    if (soap_action) {
        hn = std::snprintf(head, sizeof head,
                           "POST %s HTTP/1.1\r\nHost: %s:%d\r\nContent-Type: text/xml; charset=\"utf-8\"\r\n"
                           "SOAPAction: \"%s\"\r\nContent-Length: %d\r\nConnection: close\r\n\r\n",
                           url.path, url.host, url.port, soap_action, body_n);
    } else {
        hn = std::snprintf(head, sizeof head,
                           "GET %s HTTP/1.1\r\nHost: %s:%d\r\nConnection: close\r\n\r\n", url.path, url.host, url.port);
    }
    bool ok = hn > 0 && hn < int(sizeof head) && SendAll(fd, head, hn) && (body_n == 0 || SendAll(fd, body, body_n));
    raw->clear();
    if (ok) {
        while (raw->size() < 512 * 1024) {
            size_t before = raw->size();
            if (!RecvAppend(fd, raw, 512 * 1024)) break;
            if (raw->size() == before) break;
        }
    }
    CloseSock(fd);
    if (!ok || raw->empty()) return false;
    size_t line = raw->find("\r\n");
    std::string status = raw->substr(0, line == std::string::npos ? raw->size() : line);
    return status.find(" 200") != std::string::npos;
}

std::string BodyOf(const std::string& raw) {
    size_t at = raw.find("\r\n\r\n");
    if (at == std::string::npos) return {};
    std::string body = raw.substr(at + 4);
    std::string headers = raw.substr(0, at);
    if (headers.find("chunked") == std::string::npos && headers.find("Chunked") == std::string::npos) return body;
    std::string out;
    const char* p = body.c_str();
    while (*p) {
        char* end = nullptr;
        unsigned long n = std::strtoul(p, &end, 16);
        if (end == p) break;
        if (n == 0) break;
        const char* data = std::strstr(end, "\r\n");
        if (!data) break;
        data += 2;
        if (data + n > body.c_str() + body.size()) break;
        out.append(data, data + n);
        p = data + n;
        if (std::strncmp(p, "\r\n", 2) == 0) p += 2;
    }
    return out;
}

bool LocationOf(const char* msg, char* out, int n) {
    const char* p = msg;
    while (p && *p) {
        if (SameText(p, "LOCATION:", 9)) {
            p += 9;
            while (*p == ' ' || *p == '\t') p++;
            int i = 0;
            while (*p && *p != '\r' && *p != '\n' && i + 1 < n) out[i++] = *p++;
            out[i] = '\0';
            return i > 0;
        }
        const char* nl = std::strchr(p, '\n');
        if (!nl) break;
        p = nl + 1;
    }
    return false;
}

bool LocalIp(const char* peer, int port, char* out, int n) {
    if (!peer || !out || n < 8) return false;
    char port_s[8];
    std::snprintf(port_s, sizeof port_s, "%d", port > 0 ? port : 9);
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* res = nullptr;
    Sock fd = OpenSock(AF_INET, SOCK_DGRAM, 0);
    if (getaddrinfo(peer, port_s, &hints, &res) != 0 || !res) {
        CloseSock(fd);
        return false;
    }
    bool ok = false;
    if (fd != kNoSock && connect(fd, res->ai_addr, SockLen(res->ai_addrlen)) == 0) {
        sockaddr_in me{};
        SockLen len = sizeof me;
        if (getsockname(fd, reinterpret_cast<sockaddr*>(&me), &len) == 0)
            ok = inet_ntop(AF_INET, &me.sin_addr, out, size_t(n)) != nullptr;
    }
    CloseSock(fd);
    freeaddrinfo(res);
    return ok && out[0];
}

bool Soap(const char* control, const char* service, const char* action, const char* inner, std::string* body) {
    Url url;
    if (!ParseUrl(control, &url)) return false;
    char action_urn[256];
    std::snprintf(action_urn, sizeof action_urn, "%s#%s", service, action);
    char payload[1200];
    int pn = std::snprintf(payload, sizeof payload,
                           "<?xml version=\"1.0\"?>"
                           "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                           "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
                           "<s:Body><u:%s xmlns:u=\"%s\">%s</u:%s></s:Body></s:Envelope>",
                           action, service, inner ? inner : "", action);
    if (pn <= 0 || pn >= int(sizeof payload)) return false;
    std::string raw;
    if (!Http(url, payload, action_urn, &raw)) return false;
    *body = BodyOf(raw);
    if (body->find("Fault") != std::string::npos) return false;
    return true;
}

bool ControlUrl(const std::string& xml, const char* service_tail, char* service, int service_n, char* url, int url_n) {
    const char* p = std::strstr(xml.c_str(), service_tail);
    if (!p) return false;
    const char* close = std::strchr(p, '>');
    if (!close) return false;
    const char* urn = close;
    while (urn > xml.c_str() && urn[-1] != '>') urn--;
    const char* urn_end = std::strchr(p, '<');
    if (!urn_end || urn_end <= urn) return false;
    while (urn < urn_end && (*urn == ' ' || *urn == '\n' || *urn == '\r' || *urn == '\t')) urn++;
    int un = int(urn_end - urn);
    if (un <= 0 || un >= service_n) return false;
    std::memcpy(service, urn, size_t(un));
    service[un] = '\0';
    while (un > 0 && (service[un - 1] == ' ' || service[un - 1] == '\n' || service[un - 1] == '\r')) service[--un] = '\0';
    if (std::strstr(service, service_tail) == nullptr) return false;
    const char* next = std::strstr(urn_end, "serviceType");
    const char* slice_end = next ? next : xml.c_str() + xml.size();
    std::string slice(urn_end, slice_end);
    return TagText(slice, "controlURL", url, url_n) && url[0];
}

bool Discover(char locations[][512], int* count, int cap) {
    *count = 0;
    Sock fd = OpenSock(AF_INET, SOCK_DGRAM, 0);
    if (fd == kNoSock) return false;
    int ttl = 2;
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, reinterpret_cast<const char*>(&ttl), sizeof ttl);
    sockaddr_in dest{};
    dest.sin_family = AF_INET;
    dest.sin_port = htons(1900);
    inet_pton(AF_INET, "239.255.255.250", &dest.sin_addr);
    const char* sts[] = {
        "urn:schemas-upnp-org:device:InternetGatewayDevice:1",
        "urn:schemas-upnp-org:service:WANIPConnection:1",
        "urn:schemas-upnp-org:service:WANPPPConnection:1",
    };
    for (const char* st : sts) {
        char pkt[400];
        int n = std::snprintf(pkt, sizeof pkt,
                              "M-SEARCH * HTTP/1.1\r\n"
                              "HOST: 239.255.255.250:1900\r\n"
                              "MAN: \"ssdp:discover\"\r\n"
                              "MX: 1\r\n"
                              "ST: %s\r\n"
                              "\r\n",
                              st);
        if (n > 0) SendTo(fd, pkt, n, dest);
    }
    char buf[2048];
    for (;;) {
        if (Poll(fd, POLLIN, *count == 0 ? 1500 : 400) <= 0) break;
        sockaddr_in from{};
        int n = RecvFrom(fd, buf, int(sizeof buf) - 1, &from);
        if (n <= 0) continue;
        buf[n] = '\0';
        char loc[512];
        if (!LocationOf(buf, loc, int(sizeof loc))) continue;
        bool seen = false;
        for (int i = 0; i < *count; i++)
            if (std::strcmp(locations[i], loc) == 0) seen = true;
        if (seen || *count >= cap) continue;
        std::snprintf(locations[*count], 512, "%s", loc);
        (*count)++;
    }
    CloseSock(fd);
    return *count > 0;
}

// local_port 0: only the router's address is asked for, nothing is opened (here and in AddPmp)
bool AddUpnp(MapState* st, uint16_t local_port) {
    char locations[4][512];
    int count = 0;
    if (!Discover(locations, &count, 4)) {
        std::fprintf(stderr, "port_map: no UPnP reply\n");
        return false;
    }
    for (int i = 0; i < count; i++) {
        Url desc;
        if (!ParseUrl(locations[i], &desc)) continue;
        std::string raw, xml;
        if (!Http(desc, nullptr, nullptr, &raw)) continue;
        xml = BodyOf(raw);
        const char* tails[] = {"WANIPConnection:1", "WANPPPConnection:1"};
        for (const char* tail : tails) {
            char service[128];
            char control_rel[512];
            if (!ControlUrl(xml, tail, service, int(sizeof service), control_rel, int(sizeof control_rel))) continue;
            char control[700];
            if (!JoinUrl(locations[i], control_rel, control, int(sizeof control))) continue;
            if (!LocalIp(desc.host, desc.port, st->client, int(sizeof st->client))) continue;
            std::string body;
            if (!Soap(control, service, "GetExternalIPAddress", "", &body)) continue;
            char ip[64];
            if (!TagText(body, "NewExternalIPAddress", ip, int(sizeof ip))) continue;
            if (!PublicIPv4(ip)) {
                in_addr parsed{};
                if (inet_pton(AF_INET, ip, &parsed) == 1) st->kind = -1;
                continue;
            }
            if (!local_port) {
                std::snprintf(st->public_ip, sizeof st->public_ip, "%s", ip);
                return true;
            }
            char inner[400];
            std::snprintf(inner, sizeof inner,
                          "<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort>"
                          "<NewProtocol>UDP</NewProtocol><NewInternalPort>%u</NewInternalPort>"
                          "<NewInternalClient>%s</NewInternalClient><NewEnabled>1</NewEnabled>"
                          "<NewPortMappingDescription>RingHost</NewPortMappingDescription>"
                          "<NewLeaseDuration>%d</NewLeaseDuration>",
                          unsigned(local_port), unsigned(local_port), st->client, kLease);
            if (!Soap(control, service, "AddPortMapping", inner, &body)) continue;
            st->kind = 1;
            st->local_port = local_port;
            st->public_port = local_port;
            std::snprintf(st->public_ip, sizeof st->public_ip, "%s", ip);
            std::snprintf(st->service, sizeof st->service, "%s", service);
            std::snprintf(st->control, sizeof st->control, "%s", control);
            return true;
        }
    }
    return false;
}

bool Gateway(char* out, int n) {
#if defined(_WIN32)
    // The next hop toward a public address is the default gateway.
    MIB_IPFORWARDROW row{};
    in_addr probe{};
    inet_pton(AF_INET, "8.8.8.8", &probe);
    if (GetBestRoute(probe.s_addr, 0, &row) != NO_ERROR || row.dwForwardNextHop == 0) return false;
    in_addr gw{};
    gw.s_addr = row.dwForwardNextHop;
    return inet_ntop(AF_INET, &gw, out, size_t(n)) != nullptr;
#elif defined(__APPLE__)
    int mib[6] = {CTL_NET, PF_ROUTE, 0, AF_INET, NET_RT_FLAGS, RTF_GATEWAY};
    size_t len = 0;
    if (sysctl(mib, 6, nullptr, &len, nullptr, 0) == 0 && len > 0) {
        std::vector<char> buf(len);
        if (sysctl(mib, 6, buf.data(), &len, nullptr, 0) == 0) {
            char* p = buf.data();
            char* end = p + len;
            while (p + sizeof(rt_msghdr) <= end) {
                auto* hdr = reinterpret_cast<rt_msghdr*>(p);
                if (hdr->rtm_msglen < sizeof(rt_msghdr) || p + hdr->rtm_msglen > end) break;
                if ((hdr->rtm_flags & (RTF_UP | RTF_GATEWAY)) == (RTF_UP | RTF_GATEWAY) &&
                    (hdr->rtm_addrs & (RTA_DST | RTA_GATEWAY)) == (RTA_DST | RTA_GATEWAY)) {
                    char* ap = p + sizeof(rt_msghdr);
                    auto* dst = reinterpret_cast<sockaddr*>(ap);
                    int dlen = dst->sa_len > 0 ? dst->sa_len : int(sizeof(sockaddr));
                    dlen = (dlen + 3) & ~3;
                    if (dst->sa_family == AF_INET) {
                        auto* din = reinterpret_cast<sockaddr_in*>(dst);
                        if (din->sin_addr.s_addr == 0 && ap + dlen + int(sizeof(sockaddr_in)) <= p + hdr->rtm_msglen) {
                            auto* gw = reinterpret_cast<sockaddr_in*>(ap + dlen);
                            if (gw->sin_family == AF_INET && gw->sin_addr.s_addr != 0 &&
                                inet_ntop(AF_INET, &gw->sin_addr, out, socklen_t(n))) {
                                return true;
                            }
                        }
                    }
                }
                p += hdr->rtm_msglen;
            }
        }
    }
    FILE* f = popen("/sbin/route -n get default", "r");
    if (!f) return false;
    char line[256];
    bool ok = false;
    while (std::fgets(line, int(sizeof line), f)) {
        unsigned a, b, c, d;
        if (std::sscanf(line, " gateway: %u.%u.%u.%u", &a, &b, &c, &d) == 4 && a <= 255 && b <= 255 && c <= 255 &&
            d <= 255) {
            std::snprintf(out, size_t(n), "%u.%u.%u.%u", a, b, c, d);
            ok = true;
            break;
        }
    }
    pclose(f);
    return ok;
#else
    FILE* f = std::fopen("/proc/net/route", "r");
    if (!f) return false;
    char line[256];
    bool ok = false;
    if (std::fgets(line, int(sizeof line), f)) {
        while (std::fgets(line, int(sizeof line), f)) {
            unsigned dest = 0, gw = 0, flags = 0;
            if (std::sscanf(line, "%*s %x %x %x", &dest, &gw, &flags) != 3) continue;
            if (dest != 0 || gw == 0 || (flags & 0x2) == 0) continue;
            in_addr addr{};
            addr.s_addr = gw;
            ok = inet_ntop(AF_INET, &addr, out, socklen_t(n)) != nullptr;
            break;
        }
    }
    std::fclose(f);
    return ok;
#endif
}

bool PmpExchange(const char* gateway, const uint8_t* req, int req_n, uint8_t* resp, int resp_n) {
    Sock fd = OpenSock(AF_INET, SOCK_DGRAM, 0);
    if (fd == kNoSock) return false;
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(5351);
    if (inet_pton(AF_INET, gateway, &to.sin_addr) != 1) {
        CloseSock(fd);
        return false;
    }
    int wait_ms = 250;
    bool ok = false;
    for (int attempt = 0; attempt < 4 && !ok; attempt++) {
        if (SendTo(fd, req, req_n, to) != req_n) break;
        if (Poll(fd, POLLIN, wait_ms) <= 0) {
            wait_ms *= 2;
            continue;
        }
        sockaddr_in from{};
        int n = RecvFrom(fd, resp, resp_n, &from);
        if (n == resp_n && from.sin_addr.s_addr == to.sin_addr.s_addr) ok = true;
        else wait_ms *= 2;
    }
    CloseSock(fd);
    return ok;
}

bool RandomBytes(uint8_t* out, int n) {
    if (!out || n <= 0) return false;
#if defined(_WIN32)
    std::random_device rd;  // rand_s on the Windows runtimes, which is the system generator.
    for (int i = 0; i < n; i++) out[i] = uint8_t(rd());
    return true;
#elif defined(__APPLE__)
    arc4random_buf(out, size_t(n));
    return true;
#else
    FILE* f = std::fopen("/dev/urandom", "rb");
    if (!f) return false;
    size_t got = std::fread(out, 1, size_t(n), f);
    std::fclose(f);
    return int(got) == n;
#endif
}

// PCP shares UDP 5351 with NAT-PMP. The version byte is 2, so a NAT-PMP
// server (version 0) does not treat this as its own request.
bool PcpExchange(const char* gateway, const char* client, const uint8_t* req, int req_n, uint8_t* resp, int resp_cap,
                 int* got) {
    if (got) *got = 0;
    if (!gateway || !client || !req || req_n <= 0 || !resp || resp_cap < 24) return false;
    Sock fd = OpenSock(AF_INET, SOCK_DGRAM, 0);
    if (fd == kNoSock) return false;
    sockaddr_in local{};
    local.sin_family = AF_INET;
#if defined(__APPLE__)
    local.sin_len = uint8_t(sizeof local);
#endif
    if (inet_pton(AF_INET, client, &local.sin_addr) != 1 ||
        bind(fd, reinterpret_cast<sockaddr*>(&local), sizeof local) != 0) {
        CloseSock(fd);
        return false;
    }
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(5351);
#if defined(__APPLE__)
    to.sin_len = uint8_t(sizeof to);
#endif
    if (inet_pton(AF_INET, gateway, &to.sin_addr) != 1) {
        CloseSock(fd);
        return false;
    }
    int wait_ms = 250;
    bool ok = false;
    for (int attempt = 0; attempt < 4 && !ok; attempt++) {
        if (SendTo(fd, req, req_n, to) != req_n) break;
        if (Poll(fd, POLLIN, wait_ms) <= 0) {
            wait_ms *= 2;
            continue;
        }
        sockaddr_in from{};
        int n = RecvFrom(fd, resp, resp_cap, &from);
        if (n >= 24 && n <= resp_cap && from.sin_addr.s_addr == to.sin_addr.s_addr) {
            if (got) *got = int(n);
            ok = true;
        } else {
            wait_ms *= 2;
        }
    }
    CloseSock(fd);
    return ok;
}

bool SendPcp(const char* gateway, const uint8_t nonce[12], uint16_t internal_port, uint16_t external_port,
             uint32_t lifetime, uint8_t* resp, int cap, int* got) {
    char client[64];
    if (!LocalIp(gateway, 5351, client, int(sizeof client))) return false;
    uint8_t req[60];
    if (!BuildPcpMap(req, int(sizeof req), nonce, client, internal_port, external_port, lifetime)) return false;
    return PcpExchange(gateway, client, req, int(sizeof req), resp, cap, got);
}

bool AddPmp(MapState* st, uint16_t local_port, bool* saw_private, bool* answered) {
    char gw[64];
    if (!Gateway(gw, int(sizeof gw))) {
        std::fprintf(stderr, "port_map: no default gateway\n");
        return false;
    }
    uint8_t ext_req[2] = {0, 0};
    uint8_t ext_resp[12];
    if (!PmpExchange(gw, ext_req, 2, ext_resp, 12)) {
        std::fprintf(stderr, "port_map: nat-pmp %s did not answer\n", gw);
        return false;
    }
    if (answered) *answered = true;
    if (ext_resp[0] != 0 || ext_resp[1] != 128) return false;
    int result = (int(ext_resp[2]) << 8) | int(ext_resp[3]);
    if (result != 0) return false;
    char ip[16];
    if (!inet_ntop(AF_INET, ext_resp + 8, ip, sizeof ip)) return false;
    if (!PublicIPv4(ip)) {
        *saw_private = true;
        std::snprintf(st->public_ip, sizeof st->public_ip, "%s", ip);
        return false;
    }
    if (!local_port) {
        std::snprintf(st->public_ip, sizeof st->public_ip, "%s", ip);
        return true;
    }
    uint8_t map[12] = {};
    map[0] = 0;
    map[1] = 1;
    map[4] = uint8_t(local_port >> 8);
    map[5] = uint8_t(local_port);
    map[6] = map[4];
    map[7] = map[5];
    uint32_t life = htonl(uint32_t(kLease));
    std::memcpy(map + 8, &life, 4);
    uint8_t resp[16];
    if (!PmpExchange(gw, map, 12, resp, 16)) return false;
    if (resp[0] != 0 || resp[1] != 129) return false;
    result = (int(resp[2]) << 8) | int(resp[3]);
    if (result != 0) return false;
    unsigned pub = (unsigned(resp[10]) << 8) | unsigned(resp[11]);
    if (pub == 0 || pub > 65535) return false;
    st->kind = 2;
    st->local_port = local_port;
    st->public_port = uint16_t(pub);
    std::snprintf(st->public_ip, sizeof st->public_ip, "%s", ip);
    std::snprintf(st->gateway, sizeof st->gateway, "%s", gw);
    return true;
}

bool AddPcp(MapState* st, uint16_t local_port, bool* saw_private) {
    char gw[64];
    if (!Gateway(gw, int(sizeof gw))) {
        std::fprintf(stderr, "port_map: no default gateway\n");
        return false;
    }
    uint8_t nonce[12];
    if (!RandomBytes(nonce, 12)) return false;
    uint8_t resp[128];
    int got = 0;
    if (!SendPcp(gw, nonce, local_port, local_port, uint32_t(kLease), resp, int(sizeof resp), &got)) {
        std::fprintf(stderr, "port_map: pcp %s did not answer\n", gw);
        return false;
    }
    char ip[16];
    uint16_t pub = 0;
    uint32_t life = 0;
    if (!ParsePcpMap(resp, got, nonce, local_port, ip, int(sizeof ip), &pub, &life)) return false;
    if (!PublicIPv4(ip)) {
        *saw_private = true;
        std::snprintf(st->public_ip, sizeof st->public_ip, "%s", ip);
        if (life > 0) {
            uint8_t drop[128];
            int dropped = 0;
            SendPcp(gw, nonce, local_port, 0, 0, drop, int(sizeof drop), &dropped);
        }
        return false;
    }
    if (life == 0) return false;
    st->kind = 3;
    st->local_port = local_port;
    st->public_port = pub;
    std::snprintf(st->public_ip, sizeof st->public_ip, "%s", ip);
    std::snprintf(st->gateway, sizeof st->gateway, "%s", gw);
    std::memcpy(st->nonce, nonce, 12);
    return true;
}

bool RenewUpnp(const MapState& st) {
    char inner[400];
    std::snprintf(inner, sizeof inner,
                  "<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort>"
                  "<NewProtocol>UDP</NewProtocol><NewInternalPort>%u</NewInternalPort>"
                  "<NewInternalClient>%s</NewInternalClient><NewEnabled>1</NewEnabled>"
                  "<NewPortMappingDescription>RingHost</NewPortMappingDescription>"
                  "<NewLeaseDuration>%d</NewLeaseDuration>",
                  unsigned(st.public_port), unsigned(st.local_port), st.client, kLease);
    std::string body;
    return Soap(st.control, st.service, "AddPortMapping", inner, &body);
}

bool RenewPmp(const MapState& st) {
    uint8_t map[12] = {};
    map[1] = 1;
    map[4] = uint8_t(st.local_port >> 8);
    map[5] = uint8_t(st.local_port);
    map[6] = uint8_t(st.public_port >> 8);
    map[7] = uint8_t(st.public_port);
    uint32_t life = htonl(uint32_t(kLease));
    std::memcpy(map + 8, &life, 4);
    uint8_t resp[16];
    if (!PmpExchange(st.gateway, map, 12, resp, 16)) return false;
    return resp[0] == 0 && resp[1] == 129 && resp[2] == 0 && resp[3] == 0;
}

bool RenewPcp(const MapState& st) {
    uint8_t resp[128];
    int got = 0;
    if (!SendPcp(st.gateway, st.nonce, st.local_port, st.public_port, uint32_t(kLease), resp, int(sizeof resp), &got))
        return false;
    char ip[16];
    uint16_t pub = 0;
    uint32_t life = 0;
    if (!ParsePcpMap(resp, got, st.nonce, st.local_port, ip, int(sizeof ip), &pub, &life)) return false;
    return life > 0 && pub == st.public_port && PublicIPv4(ip);
}

// Lifetime 0 deletes the PCP MAP (RFC 6887). The nonce and internal port name it.
// A lost delete still ends when the one hour lease runs out.
void UnmapPcp(const MapState& st) {
    uint8_t resp[128];
    int got = 0;
    SendPcp(st.gateway, st.nonce, st.local_port, 0, 0, resp, int(sizeof resp), &got);
}

void Unmap(const MapState& st) {
    if (st.kind == 1 && st.control[0] && st.service[0]) {
        char inner[200];
        std::snprintf(inner, sizeof inner,
                      "<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort><NewProtocol>UDP</NewProtocol>",
                      unsigned(st.public_port));
        std::string body;
        Soap(st.control, st.service, "DeletePortMapping", inner, &body);
    } else if (st.kind == 2 && st.gateway[0]) {
        uint8_t map[12] = {};
        map[1] = 1;
        map[4] = uint8_t(st.local_port >> 8);
        map[5] = uint8_t(st.local_port);
        uint8_t resp[16];
        PmpExchange(st.gateway, map, 12, resp, 16);
    } else if (st.kind == 3 && st.gateway[0]) {
        UnmapPcp(st);
    }
}

void Renew(const MapState& st) {
    if (st.kind == 1) RenewUpnp(st);
    else if (st.kind == 2) RenewPmp(st);
    else if (st.kind == 3) RenewPcp(st);
}
}  // namespace

bool openUdp(uint16_t localPort, Mapping *out, char *error, int errorN)
{
    if (out)
        *out = {};
    closeUdp();
    MapState mapped;
    bool sawPrivate = false, up = false;
    try
    {
        up = AddUpnp(&mapped, localPort);
        if (!up && mapped.kind == -1)
            sawPrivate = true;
        // UPnP, then NAT-PMP; PCP only when the gateway sent no NAT-PMP reply
        if (!up)
        {
            MapState pmp;
            bool pmpAnswered = false;
            if (AddPmp(&pmp, localPort, &sawPrivate, &pmpAnswered))
                mapped = pmp, up = true;
            else if (pmp.public_ip[0] && !PublicIPv4(pmp.public_ip))
                sawPrivate = true;
            if (!up && !pmpAnswered)
            {
                MapState pcp;
                if (AddPcp(&pcp, localPort, &sawPrivate))
                    mapped = pcp, up = true;
                else if (pcp.public_ip[0] && !PublicIPv4(pcp.public_ip))
                    sawPrivate = true;
            }
        }
    }
    catch (...)
    {
        up = false;
    }
    if (!up || !PublicIPv4(mapped.public_ip))
    {
        if (up)
            Unmap(mapped);
        SetErr(error, errorN, sawPrivate ? kNoInet : kNoPort);
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_state = mapped;
        g_gen.fetch_add(1, std::memory_order_acq_rel);
    }
    // the lease is an hour: renewed every two minutes while hosting
    static std::once_flag once;
    std::call_once(once, [] {
        std::thread([] {
            for (;;)
            {
                const int seen = g_gen.load(std::memory_order_acquire);
                for (int i = 0; i < 120 && g_gen.load(std::memory_order_acquire) == seen; ++i)
                    std::this_thread::sleep_for(std::chrono::seconds(1));
                std::lock_guard<std::mutex> lock(g_mu);
                if (g_gen.load(std::memory_order_relaxed) == seen && g_state.kind > 0)
                    Renew(g_state);
            }
        }).detach();
        std::atexit(closeUdp);
    });
    if (out)
    {
        out->localPort = mapped.local_port;
        out->publicPort = mapped.public_port;
        std::snprintf(out->publicIp, sizeof out->publicIp, "%s", mapped.public_ip);
        out->method = mapped.kind == 1 ? "UPnP" : mapped.kind == 2 ? "NAT-PMP" : "PCP";
    }
    return true;
}

bool askPublicIp(char *out, int n)
{
    try
    {
        MapState upnp, pmp;
        bool sawPrivate = false;
        const MapState *const said = AddUpnp(&upnp, 0) ? &upnp : AddPmp(&pmp, 0, &sawPrivate, nullptr) ? &pmp : nullptr;
        if (!said || !PublicIPv4(said->public_ip))
            return false;
        std::snprintf(out, size_t(n), "%s", said->public_ip);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

void closeUdp()
{
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_state.kind > 0)
        Unmap(g_state);
    g_state = MapState{};
    g_gen.fetch_add(1, std::memory_order_acq_rel);
}

}  // namespace gtasa::portmap

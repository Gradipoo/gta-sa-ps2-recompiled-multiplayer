// [sa] Online co-op: ask the player's router to forward a UDP port to this machine (UPnP IGD, NAT-PMP, PCP), so friends can
// reach a host with no router settings and no server. See sa_portmap.cpp.
#pragma once

#include <cstdint>

namespace gtasa::portmap
{
    struct Mapping
    {
        uint16_t localPort = 0, publicPort = 0;
        char publicIp[16] = {};
        const char *method = "";
    };

    // Blocking (a few seconds at most): map UDP localPort on the router. False with a sentence in error when the router did
    // not open it, or when the address it reports is not a public one (a shared "carrier" address: internet play cannot work).
    bool openUdp(uint16_t localPort, Mapping *out, char *error, int errorN);
    // Blocking as well: only asks for the internet address and opens nothing (UPnP, NAT-PMP). False: no answer, or no public address.
    bool askPublicIp(char *out, int n);
    void closeUdp(); // removes the mapping this process made; safe when there is none

    // helpers kept from the original (and its tests)
    bool PublicIPv4(const char *text);
    bool BuildPcpMap(uint8_t *out, int out_n, const uint8_t nonce[12], const char *client_ip, uint16_t internal_port,
                     uint16_t external_port, uint32_t lifetime);
    bool ParsePcpMap(const uint8_t *pkt, int n, const uint8_t nonce[12], uint16_t internal_port, char *external_ip, int ip_n,
                     uint16_t *external_port, uint32_t *lifetime);
}

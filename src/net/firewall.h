// [sa] What Windows' own firewall does with a program that friends want to reach (docs/MULTIPLAYER.md "It does not connect"). Only reads: no
// rule and no setting is ever changed, and it needs no administrator. Another maker's firewall or a router is not seen.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace sa_net
{
    enum class Firewall : uint8_t
    {
        Unknown,  // not Windows, or it did not say
        Open,     // off, or a rule lets the program in
        NotAsked, // no rule yet: Windows asks when the program first listens, or is asking now
        Blocked,  // a rule keeps friends out (Cancel was pressed), or everything is blocked
        Partly,   // blocked in one of the networks this computer is in, open in another
    };

    struct FirewallRule // an inbound one that is switched on
    {
        bool allow = false;
        std::string program; // as the rule has it, "" for every program
        int protocol = 256;  // 17 UDP, 256 any
        std::string ports;   // "*", "7777", "7000-8000,9000"
        int profiles = 0;    // bits: 1 domain, 2 private, 4 public
    };
    struct FirewallProfile // one that is in use now
    {
        int bit = 0;
        bool on = true, blocksAll = false, opensAll = false;
    };
    Firewall judgeFirewall(const std::vector<FirewallRule> &rules, const std::vector<FirewallProfile> &now, const std::string &program, int port);

    // `program`: its full path, "" for this one. May take a tenth of a second: call it outside the main thread, or use firewallNow().
    Firewall readFirewall(const std::string &program, int port);
    // The same from a thread of its own, looked up again every few seconds while somebody asks; Unknown until the first answer.
    Firewall firewallNow(const std::string &program, int port);
    bool openFirewallPage(); // Windows' own "Allowed apps" page; false elsewhere
}

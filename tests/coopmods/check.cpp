// [sa] Co-op mod switches: headless check of src/game/sa_coopmods.cpp (the host's list, the joiners' side, the mods' versions) with the
// trainer and control channel stubbed. python3 tools/coopmods_check.py
#include "game/sa_coopmods.h"

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

// ---- stubs for what sa_coopmods.cpp calls ----
static std::function<void()> g_frame;
static std::vector<std::string> g_toasts;
static std::function<void(const std::string &, std::function<void(const std::string &)>)> g_command;
namespace gtasa::trainer
{
    void addFrameCallback(std::function<void()> fn) { g_frame = std::move(fn); }
    void showToast(const std::string &text) { g_toasts.push_back(text); }
    void showToast(const std::string &text, float) { g_toasts.push_back(text); }
}
namespace ps2control
{
    using Reply = std::function<void(const std::string &answer)>;
    using CommandHandler = std::function<void(const std::string &args, Reply reply)>;
    void addCommand(const std::string &, CommandHandler handler) { g_command = std::move(handler); }
}

#include "game/sa_coopmods.cpp"

using namespace gtasa::coopmods;

static int g_fail = 0;
static void check(bool ok, const std::string &what)
{
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++g_fail;
}
static std::string status()
{
    std::string out;
    g_command("", [&](const std::string &a) { out = a; });
    return out;
}
// the host's list as a joiner hears it: `versions` empty = an older host (8 bytes only)
static void hear(uint16_t bits, uint32_t seq, std::vector<uint8_t> versions = {kVersions[0], kVersions[1], kVersions[2]})
{
    const ListMsg m{1, (uint8_t)kModCount, bits, seq};
    std::vector<uint8_t> p((const uint8_t *)&m, (const uint8_t *)&m + sizeof m);
    p.insert(p.end(), versions.begin(), versions.end());
    netReceived(0, p.data(), p.size());
}
static void joined()
{
    std::vector<Packet> out;
    netTick(true, false, 1, out);
}
static void offline()
{
    std::vector<Packet> out;
    netTick(false, false, -1, out);
}

int main()
{
    install();
    for (int m = 0; m < kModCount; ++m)
        registerSwitch(m, [](bool, std::string &) { return true; }, [] { return true; });

    // ---- the host sends its switches and its versions ----
    setLocal(kEmotes, true), setLocal(kTrashTalk, false), setLocal(kWingman, true);
    std::vector<Packet> out;
    netTick(true, true, 0, out);
    check(out.size() == 1 && out[0].size() == sizeof(ListMsg) + kModCount, "host: the list is 8 bytes and one version byte a mod");
    if (!out.empty() && out[0].size() >= sizeof(ListMsg) + kModCount)
    {
        ListMsg m;
        std::memcpy(&m, out[0].data(), sizeof m);
        check(m.sub == 1 && m.count == kModCount && m.bits == 5u, "host: emotes and wingman on");
        check(out[0][8] == kVersions[0] && out[0][9] == kVersions[1] && out[0][10] == kVersions[2], "host: its versions follow");
    }
    check(on(kWingman, false) && !on(kTrashTalk, true), "host: its own switches count");
    offline();

    // ---- a joiner follows the host ----
    setLocal(kEmotes, true), setLocal(kTrashTalk, true), setLocal(kWingman, false);
    joined();
    check(!hostDecides() && on(kEmotes, true) && !on(kWingman, false), "joiner before the list: the fallbacks");
    hear(0b100, 1);
    check(hostDecides() && !on(kEmotes, true) && !on(kTrashTalk, true) && on(kWingman, false), "joiner: the host's list, not its own switches");
    check(compatible(kTrashTalk) && compatible(kWingman), "joiner: same versions are compatible");
    g_frame();
    hear(0b101, 2);
    g_frame();
    check(g_toasts.size() == 1 && g_toasts[0] == "The host turned Emotes on", "joiner: a toast when the host switches a mod");

    // ---- a quiet host does not hand the choice back (the 3 second fallback is gone) ----
    setLocal(kEmotes, true);
    hear(0b100, 3); // host turns Emotes off
    for (int i = 0; i < 5; ++i)
        joined();
    check(hostDecides() && !on(kEmotes, true), "joiner, host quiet: Emotes stays off as the host left it");
    check(flip(kEmotes, true) == "the host decides", "joiner: the page cannot flip a mod");

    // ---- an older host (no versions) counts as version 1 for every mod ----
    hear(0b111, 4, {});
    check(on(kEmotes, false) == (kVersions[kEmotes] == 1) && on(kTrashTalk, false) == (kVersions[kTrashTalk] == 1) && on(kWingman, false) == (kVersions[kWingman] == 1),
          "older host (8 bytes): version 1, the mods that still are on version 1 are on");

    // ---- another version of a mod: it sits out on the joiner, with a note ----
    g_toasts.clear();
    hear(0b111, 5, {kVersions[0], (uint8_t)(kVersions[1] + 1), kVersions[2]});
    check(on(kEmotes, false) && !on(kTrashTalk, true) && on(kWingman, false), "Trash Talk of another version: off here, the others on");
    check(!compatible(kTrashTalk) && compatible(kEmotes), "compatible(): false for the mismatched mod only");
    g_frame();
    check(g_toasts.size() == 1 && g_toasts[0] == "CJ Trash Talk is off here: the host has another version of it", "a note for the mod that sits out");
    g_frame();
    check(g_toasts.size() == 1, "the note is shown once");
    check(status().find("mismatch=2") != std::string::npos && status().find("trashtalk=0") != std::string::npos, "status: mismatch=2 trashtalk=0");
    hear(0b101, 6, {kVersions[0], (uint8_t)(kVersions[1] + 1), kVersions[2]});
    g_frame();
    check(g_toasts.size() == 1, "no 'turned off' toast for a mod that already sits out");

    // ---- leaving the game forgets the host ----
    offline();
    check(!hostDecides() && compatible(kTrashTalk) && on(kTrashTalk, false) == local(kTrashTalk), "offline: own switches again");
    joined();
    check(!hostDecides() && on(kEmotes, true), "a new game: the fallback until the host's list comes");

    std::printf(g_fail ? "coopmods check: %d FAILED\n" : "coopmods check: ok\n", g_fail);
    return g_fail ? 1 : 0;
}

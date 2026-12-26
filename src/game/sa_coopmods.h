// [sa] Co-op mods the host switches for everyone: which of the online co-op mods (Emotes, CJ Trash Talk, Wingman) run in a game.
//
// Each mod keeps its own switch (Emotes: F2 > Gameplay > Emotes; Trash Talk and Wingman: their Enabled setting in F5 > Mods). On the
// host's game that switch is the whole game's: the host sends the list once a second (co-op message type 15, sa_net.cpp), and a joiner
// runs a mod exactly when the host has it on, whatever its own switch says. A change on the host reaches everyone already in the game
// within about a second (the mods let their people go and end what they were doing when they go off). Offline, and on the host, a
// game uses its own switches. A joiner that hears no list (an older host) keeps the old rules: Emotes its own switch, the others off.
// Once a joiner has heard the list it keeps the host's last choice until it leaves the game (a few seconds without the host's messages
// do not hand the choice back to the joiner's own switches).
// Each mod has a version number (kVersions): the host sends its numbers with the list, and a joiner whose number for a mod differs
// runs that mod off (with a note), since the two games would not understand each other's messages. A host that sends no numbers
// (older than the numbers) counts as version 1 for every mod.
// A mod's `force` test command counts only while the game decides for itself (offline, the host); a joiner follows the host.
// The top of F5 > Add-ons > Mods shows the list (sa_menu_tabs.cpp coopModRows), each with its key (setKey): the host's switches as
// toggles while hosting, the host's choice (read only) while joined. The Play online page has one row that leads there.
// Control channel: `coopmods` (status), `coopmods set emotes|trashtalk|wingman on|off` (the host's switch, as the page's toggle).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gtasa::coopmods
{
    enum Mod : int { kEmotes = 0, kTrashTalk = 1, kWingman = 2, kModCount = 3 };
    // Each mod's version: raise a mod's number whenever its co-op messages or their meaning change, so a joiner on another version of
    // the mod sits it out instead of misreading the host's messages. 1 is what every game before the numbers ran.
    inline constexpr uint8_t kVersions[kModCount] = {2, 1, 1}; // Emotes 2: the dance challenge's time line
    const char *name(int mod);  // "Emotes", "CJ Trash Talk", "Wingman"
    const char *word(int mod);  // "emotes", "trashtalk", "wingman" (the control channel)

    // A mod's own switch on this game (any thread; each mod calls it whenever it reads its settings).
    void setLocal(int mod, bool on);
    bool local(int mod);
    // [sa] The key that starts the mod on this game (platform key code; 0 = not known yet), for the toggles' labels ("Emotes (G)").
    // Each mod calls it where it reads its settings.
    void setKey(int mod, int key);
    int key(int mod);
    // Does the mod run on this game? Offline or hosting: its own switch. Joined: the host's, and only when this game's version of the mod
    // is the host's (`fallback` when no list was heard in this game: an older host).
    bool on(int mod, bool fallback);
    // A joiner heard the host's list in this game (the host decides); false offline and on the host.
    bool hostDecides();
    // false only on a joiner whose version of the mod differs from the host's (the mod sits out); for mods that follow the host
    // through their own messages (Trash Talk)
    bool compatible(int mod);

    // The page's toggles (main thread): a mod registers how its switch is flipped and whether it can be (a mod folder that is not
    // installed or not enabled in the Mod Manager cannot); flip() returns "" or why not.
    void registerSwitch(int mod, std::function<bool(bool on, std::string &why)> set, std::function<bool()> available);
    bool available(int mod);
    std::string flip(int mod, bool on);

    // ---- the network layer (sa_net.cpp, its thread, its lock held) ----
    using Packet = std::vector<uint8_t>;
    // every tick: the host's list to send to every joiner (once a second, and at once a few times after a change)
    void netTick(bool online, bool host, int myId, std::vector<Packet> &toAll);
    // a body of type 15 from player `from` (a joiner hears only the host's; the host ignores it)
    void netReceived(int from, const uint8_t *body, size_t n);

    // ---- the wire (exposed for the headless check) ----
#pragma pack(push, 1)
    struct ListMsg
    {
        uint8_t sub;    // 1
        uint8_t count;  // mods the sender knows (kModCount)
        uint16_t bits;  // bit m: mod m is on in this game
        uint32_t seq;
        // followed by `count` bytes: the sender's version of each mod (kVersions). A game from before the numbers reads only the
        // first 8 bytes; a list of only 8 bytes (an older host) means version 1 for every mod.
    };
#pragma pack(pop)
    static_assert(sizeof(ListMsg) == 8, "wire size");

    void install(); // main thread, after net::install: the `coopmods` command and the joiner's "the host turned X on" notes
}

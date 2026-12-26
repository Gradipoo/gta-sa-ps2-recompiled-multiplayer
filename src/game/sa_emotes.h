// [sa] Emotes NPCs react to (online co-op mod; docs/mods/emotes.md). Off unless `coop.emotes` is on in sa.ini.
//
// Each CJ fires quick emotes (G opens the list, a number picks; N toggles talking while walking) with the game's own animations
// and speech; nearby people react by ped type, and several CJs doing the same thing stack up and escalate. Every game decides
// the reactions of its own people (the shared world's rule: whoever owns a ped moves it) and tells the others, who play the
// same reaction on their copies. Rules and wire format: sa_emotes_core.h. Network: co-op message type 13 (sa_net.cpp).
// Control channel: `emotes [status] | do NAME|N | talk on|off | force on|off|auto | peds`.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace gtasa::emotes
{
    void registerSettings(); // coop.emotes, coop.emote_menu_key, coop.emote_talk_key (with the other add()s)
    void install();          // main thread, after trainer::install: the frame callback and the `emotes` command

    bool enabled(); // the mod is on for this game (any thread): online, the host's switch (sa_coopmods.h)

    // [sa] Wingman's ties (sa_wingman.h), game thread; each does nothing while this mod is off.
    int fanCount(int player); // the fans of that CJ this game sees (dance challenge fans)
    using EmoteListener = std::function<void(int player, int emote, float x, float y, float heading)>;
    void setListener(EmoteListener fn); // every cheer (7) and point-and-laugh (5) on foot, anyone's, as this game sees it
    // The network layer (sa_net.cpp, game thread): a copy of `player` shows an emote now, so it is given no walk and no stand that would
    // end it. `moves`: that player walks again, which ends the emote.
    bool holdsCopy(int player, bool moves);
    // a flip-off by `player` at (x, y), facing `heading` (radians), decided for this game's own people: a gang group's heat, a cop's
    // warning then chase. false: the mod is off here.
    bool provoke(int player, float x, float y, float z, float heading);

    // The camera of a dance challenge this game's CJ dances in (game thread, sa_trainer.cpp's camera hook). false: the game's own.
    bool camera(float src[3], float front[3], float up[3], float &fov);

    // ---- the network layer (sa_net.cpp, its thread, its lock held) ----
    struct NetPlayer
    {
        bool active = false, inVehicle = false;
        float x = 0, y = 0, z = 0;
        int puppet = -1; // the player's puppet on this game (-1: none, or this game's own player)
    };
    using Packet = std::vector<uint8_t>;
    // every tick: who is where; `out` gets the bodies to send (a joiner: to the host; the host: to every joiner)
    void netTick(bool online, bool host, int myId, const NetPlayer (&players)[8] /* kMaxPlayers in the core header and sa_net.cpp */, std::vector<Packet> &out);
    // a body of type 13 from player `from` (the host: also relays it, see sa_net.cpp)
    void netReceived(int from, const uint8_t *body, size_t n);
}

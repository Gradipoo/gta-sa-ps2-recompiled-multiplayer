// [sa] Multiplayer: a fight between players that a script runs (multiplayer.fight, docs/MULTIPLAYER.md "Fights"). While it is on, this player
//  - can be hurt by the players of the fight, whatever the host's rule says, and by nothing else: no fall, fire or own grenade;
//  - has the fight's own health and no armour. At none they have fallen: they lie there until the script puts them up again (revive). The game itself
//    never sees a death, so there is no hospital, no bill and no weapon lost. The others are told "dead" meanwhile, and who it was, as ever;
//  - has no trainer, no god mode and no cheat codes (sa_net.cpp), and the game cannot be saved.
// It ends with the script, or when another game is loaded; health and armour are then as before. Off: nothing here touches the game. Game thread.
#pragma once

#include "net/protocol.h"

#include <cstdint>
#include <string>

namespace gtasa::net::fight
{
    constexpr float kFullHealth = 100.0f;
    // begins it, or changes whom this player fights: bit p = player p; `guarded`: who of them is protected now. false: not in the world
    bool fightWith(const std::string &mod, uint8_t with, uint8_t guarded);
    void end();
    void endOf(const std::string &mod);                     // the script has ended
    bool fighting();                                        // any thread
    bool against(int p);
    bool shielded(int p);                                    // any thread: protected for a moment, nothing this player does touches them
    void attacked();                                        // this player has shot, thrown or hit: their own protection is over
    double guardLeft();                                     // ms this player is still protected
    bool countHit(int by, uint32_t amount, double now);     // false: it costs nothing now
    int fallen();                                           // -2: no, -1: yes, by nobody known, else who did it
    void revive(double safeMs);                             // up again with full health; nobody can hurt this player for so long
    void frame(uint32_t ped, uint32_t world);               // once a frame; `ped` 0: not in the world
    void markFallen(sa_net::PlayerState &me);               // what the others are told
}

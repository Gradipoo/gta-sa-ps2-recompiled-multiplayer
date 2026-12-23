// [sa fork] Multiplayer: this game's own people (police, gangs, a mission's enemies) hurt another player. That player's copy here is safe from
// everything (sa_net.cpp made()); when one of this game's people hits it, the game works out what the hit costs as for anybody else, the copy
// gets its health back at once, and the cost goes to the player's own game, which takes it (kEventHarm). Not told: what this player does (the
// rule "Players can hurt each other" is about that), what copies of the others' people do (their own game tells it), traffic, falls, fire and
// explosions. Game thread.
#pragma once

#include "net/protocol.h"

#include <cstdint>

class PS2Runtime;

namespace gtasa::net::harm
{
    constexpr uint32_t kMostAtOnce = 150; // health and armour of one message
    void install(PS2Runtime &runtime);
    // once a frame: each player's person in this game (its address, 0: none); `own`: which one this player is; `fair`: the police of the streets may
    // hurt that player: wanted, or has hurt somebody here (a policeman who is after this player hits whoever stands by)
    void watch(const uint32_t peds[sa_net::kMaxPlayers], int own, const bool fair[sa_net::kMaxPlayers]);
    // what player `p` lost here since the last call, whole numbers; 0: nothing, or the last one was told a moment ago
    uint32_t take(int p, double now);
}

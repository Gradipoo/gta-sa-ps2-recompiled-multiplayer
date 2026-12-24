// [sa fork] Multiplayer: this game's own people (police, gangs, a mission's enemies) hurt another player. That player's copy here is safe from
// everything (sa_net.cpp made()); when one of this game's people hits it, the game works out what the hit costs as for anybody else, the copy
// gets its health back at once, and the cost goes to the player's own game, which takes it (kEventHarm). The same for a bullet into the car that
// player drives (carHit). Not told: what this player does (the
// rule "Players can hurt each other" is about that), what copies of the others' people do (their own game tells it), traffic, falls and fire;
// of explosions only those of the streets' cars, and only when no player is behind them (blastFor). Game thread.
#pragma once

#include "net/protocol.h"

#include <cstdint>
#include <functional>

class PS2Runtime;

namespace gtasa::net::harm
{
    constexpr uint32_t kMostAtOnce = 150, kMostOfCar = 1500; // of one message: health and armour; the car's health
    void install(PS2Runtime &runtime);
    // once a frame: each player's person in this game (its address, 0: none); `own`: which one this player is; `fair`: the police of the streets may
    // hurt that player: wanted, or has hurt somebody here (a policeman who is after this player hits whoever stands by)
    // `cars`: the car each player drives here, 0: none; `all`: players can hurt each other
    void watch(const uint32_t peds[sa_net::kMaxPlayers], const uint32_t cars[sa_net::kMaxPlayers], int own, const bool fair[sa_net::kMaxPlayers], bool all);
    // what player `p` and their car lost here since the last call, whole numbers; false: nothing, or the last one was told a moment ago
    bool take(int p, double now, uint32_t &body, uint32_t &car);
    // sa_net_shots.cpp: a bullet of `by` hits `victim`; `hit` is the game's own way to deal with it. False: not one of this game's people at a
    // player's car, nothing was done
    bool carHit(uint32_t by, uint32_t victim, const std::function<void()> &hit);
    // `ped`, a mission's, was hit by player `by` (their person here; script handles) in that player's game: it feels a hit from them, and does what
    // its script has it do about hits, then goes on with its task. Its health stays: what the hit cost was told and taken already.
    void feel(int32_t ped, int32_t by, uint32_t weapon);
    struct Blast
    {
        uint8_t whom = 0;   // the players (a bit each) it hurts through blast(); 0: none that way
        bool spare = false; // this player and their car lose nothing: another player's doing while players cannot hurt each other, or what it costs comes from that player's game
    };
    // sa_net_boom.cpp: `car` blows up here, `who` is who did it as the game has it.
    // A player's doing hurts the others only when players can, and then this player's goes the usual way (hurtGhost in sa_net.cpp).
    Blast blastFor(uint32_t car, uint32_t who, const float at[3]);
    void blast(const Blast &b, const float at[3], const std::function<void()> &run); // `run`: the game's own blast
}

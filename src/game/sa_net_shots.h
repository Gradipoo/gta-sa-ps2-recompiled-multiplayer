// [sa] Multiplayer's bullets. The game's function that says where a bullet ends is watched, so it is known at once, and exactly, when and
// where this player shoots; the others hear of every shot by itself. A copy of another player never fires on its own, its arms only move: its
// gun goes off when that player's did, at the same point. Its bullets hit walls here, never a person or a car, because what a shot does is
// for the shooter's own game to say. Game thread.
#pragma once

#include "net/protocol.h"

#include <cstdint>

class PS2Runtime;

namespace gtasa::net::shots
{
    constexpr uint32_t kFirstGun = 22, kLastGun = 32, kSniper = 34, kMinigun = 38; // eWeaponType: 22 to 32 pistols to the Tec-9
    inline bool isGun(uint32_t weapon) { return (weapon >= kFirstGun && weapon <= kSniper) || weapon == kMinigun; } // its bullets arrive at once

    // [sa fork] what is held up to aim: also rocket launchers, the flamethrower, the spray can (41), the extinguisher (42) and the photo camera (43), which fire no bullets
    inline bool canAim(uint32_t weapon) { return (weapon >= kFirstGun && weapon <= kMinigun) || (weapon >= 41 && weapon <= 43); }

    struct Shot // the last one
    {
        uint32_t count = 0;
        double at = 0; // ms
        float from[3] = {}, to[3] = {};
        uint32_t victim = 0; // what it hit, 0: nothing
    };

    void install(PS2Runtime &runtime);
    // whose bullets are watched, once a frame: each player's person in this game (its address, 0: none); `own`: which one this player is
    void watch(const uint32_t peds[sa_net::kMaxPlayers], int own);
    const Shot &last(int player);
    double mountedAt(); // [sa fork] when the guns of the vehicle this player steers fired last

    struct Fired
    {
        uint8_t weapon = 0;
        float to[3] = {};
    };
    bool takeOwn(Fired &out); // this player's next shot that nobody was told of yet; a shotgun's pellets are one
    // [sa fork] shots this person of this game's streets has fired from a gun, modulo 16
    uint8_t shotsOf(uint32_t ped);
    const Shot *lastOf(uint32_t ped); // the newest of them, nullptr: none
    // [sa fork] a friend's bullet hit that object of this game's (script handle; sa_storyprops.h): the object takes it as this player's own, `times` times
    void hitObject(int32_t object, uint32_t weapon, int times, const float from[3], const float at[3]);
    // another player has shot: flash, sound and bullet of their person here, with the weapon it holds; `car`: it sits in one
    void fireCopy(int32_t ped, const Fired &shot, bool car); // [sa fork] also a copy of the streets
}

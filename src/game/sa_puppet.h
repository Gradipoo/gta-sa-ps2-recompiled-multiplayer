// [sa] Online co-op groundwork: "puppet" player peds outside CWorld::Players (spikes A and B of the online co-op plan).
//
// The game has two player slots. A puppet is a CPlayerPed made the way CPlayerPed::SetupPlayerPed (0x1A06E0) makes one
// (operator new 0x7E0 bytes, the constructor with player index 1, CWorld::Add) but never stored in CWorld::Players, so
// the two-player logic, the camera and the HUD do not see it. Each puppet is driven by a pad of its own: while the game
// processes it, its pad stands in for player 2's. Each has its own look: body proportions (a bone-scale layer on its
// animation hierarchy) and its own clothes description (hair, clothes, fat, muscle) rebuilt by the game's clothes builder.
// Control channel: `puppet spawn [x y z]`, `puppet list`, `puppet pad N ...`, `puppet look N PRESET`, `puppet clothes ...`,
// `puppet self CHARACTER` (the local CJ's starting look).
// The online layer (sa_net.cpp) drives puppets through the functions below.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class PS2Runtime;

namespace gtasa::puppet
{
    void install(PS2Runtime &runtime); // main thread, after the trainer: hooks and control commands

    constexpr uint32_t kClothesDescSize = 0x78u; // CPedClothesDesc: model keys [10], texture keys [18], fat, muscle

    // a player's controller as the network carries it
    enum Button : uint16_t
    {
        kCross = 1, kSquare = 2, kCircle = 4, kTriangle = 8, kL1 = 16, kR1 = 32, kL2 = 64, kR2 = 128
    };
    struct NetInput
    {
        int16_t lx = 0, ly = 0, rx = 0, ry = 0;
        uint16_t buttons = 0;
        float cam = 0; // the sender's camera heading (radians, atan2 of its forward y / x)
    };

    // The local player as the game has it this frame (sampled on the game thread after CPlayerInfo::Process of player 1).
    struct LocalState
    {
        bool valid = false;
        float x = 0, y = 0, z = 0;
        NetInput in;
        bool inVehicle = false;
        float health = 0;
        uint8_t clothes[kClothesDescSize] = {}; // CJ's clothes description with fat / muscle from his stats
        int character = 0;                      // the starting look's index (characters()); its bones are not gameplay state
    };
    bool localState(LocalState &out); // any thread; false before the first frame

    // The starting looks: proportions, hair and body. Hair, clothes, fat and muscle are ordinary game state from then on
    // (barbers, clothes shops, the gym, eating change them); the proportions stay.
    struct Character
    {
        const char *name;
        const char *preset;                  // bone preset
        const char *hairModel, *hairTexture; // shopping.dat Haircuts (model, texture); null: CJ's own
        float fat, muscle;                   // < 0: unchanged
    };
    const std::vector<Character> &characters();
    int findCharacter(const std::string &name); // -1: none

    // Game-thread-safe from any thread. Indices are puppet indices (spawn order).
    bool spawnAt(float x, float y, float z, std::function<void(int index)> done); // done on the game thread; -1: failed
    void setInput(int index, const NetInput &in);
    void setTarget(int index, float x, float y, float z); // pull an on-foot puppet toward where its player is
    // the puppet's whole clothes description (fat / muscle at +0x70 / +0x74) and its character's proportions
    bool setLook(int index, const uint8_t clothes[kClothesDescSize], int character);
    bool setSelfCharacter(int character, std::function<void(bool ok)> done); // the local CJ's starting look
    // the local CJ's saved look (co-op profile): his whole clothes description, fat / muscle (+0x70 / +0x74) into his stats,
    // the character's proportions; rebuilt by the game's clothes builder
    bool setSelfLook(const uint8_t clothes[kClothesDescSize], int character, std::function<void(bool ok)> done);
}

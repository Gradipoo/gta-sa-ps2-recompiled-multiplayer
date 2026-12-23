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

#include <chrono>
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
        kCross = 1, kSquare = 2, kCircle = 4, kTriangle = 8, kL1 = 16, kR1 = 32, kL2 = 64, kR2 = 128,
        // [sa] L3 (left stick click): the horn in a vehicle. New in the state's spare bits, no wire change: an older game ignores it.
        // A puppet gets it only in a vehicle (on foot L3 is crouch, which the network does not carry).
        kL3 = 256
    };
    struct NetInput
    {
        int16_t lx = 0, ly = 0, rx = 0, ry = 0;
        uint16_t buttons = 0;
        float cam = 0; // the sender's camera heading (radians, atan2 of its forward y / x)
    };

    // a player's vehicle as the network carries it: the driver's game owns it, everyone else's copy follows it
    struct NetCar
    {
        int16_t model = 0;        // vehicle model id
        uint8_t colours[4] = {};  // CVehicle +0x43C
        bool driver = true;       // false: a passenger; driverPuppet / driverIsMe say whose car it is
        int driverPuppet = -1;    // passenger: the puppet driving it on the sender's game (-1: none / not a puppet)
        float rot[9] = {};        // matrix rows right, forward, up
        float pos[3] = {};
        float move[3] = {}, turn[3] = {}; // CPhysical move / turn speed (per 1/50 s)
        float health = 1000;
        // [sa] its visible damage (automobiles: CDamageManager at +0x5E0, see sa_vehfeat.cpp): tyres (+0x05, 0 ok, 1 burst, 2 gone),
        // doors (+0x09: bonnet, boot, front left, front right, rear left, rear right; 0 shut, 1 open, 2 bashed, 3 bashed and open,
        // 4 gone), lights (+0x10, 2 bits each), panels (+0x14, 4 bits each: wings, windscreen, bumpers; 0 ok .. 3 gone). The
        // driver's game owns it; a copy is damaged and repaired the game's own way (script commands) until it matches.
        bool hasDamage = false;
        uint8_t wheels[4] = {}, doors[6] = {};
        uint32_t lights = 0, panels = 0;
        // when this state was the car's: this machine's clock (for a remote car: estimated from the sender's sample age and the
        // network delay, sa_net.cpp). The copy is moved on from here by its speed. Unset (zero): when setCar is called.
        std::chrono::steady_clock::time_point at{};
    };

    // The local player as the game has it this frame (sampled on the game thread after CPlayerInfo::Process of player 1).
    struct LocalState
    {
        bool valid = false;
        float x = 0, y = 0, z = 0;
        NetInput in;
        bool inVehicle = false;
        NetCar car;              // when inVehicle
        float health = 0, armour = 0;
        uint8_t area = 0;        // [sa] the interior CJ is in (CGame::currArea, 0: outside)
        uint8_t clothes[kClothesDescSize] = {}; // CJ's clothes description with fat / muscle from his stats
        int character = 0;                      // the starting look's index (characters()); its bones are not gameplay state
        int weapon = 0;                         // [sa] the weapon type in CJ's hand (0: fists)
        bool phone = false;                     // [sa] CJ has his phone out (a script gave him TASK_USE_MOBILE_PHONE 0729)
        std::chrono::steady_clock::time_point at{}; // when the game thread sampled it (car.at is the same)
    };
    bool localState(LocalState &out); // any thread; false before the first frame
    // The buttons held in any frame sampled since the last call (any thread; the network's sender calls it once per send).
    // The network sends ~30 times a second; at a higher frame rate a tap can start and end between two sends, and only
    // the current frame's buttons would miss it.
    uint16_t takePressedButtons();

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
    // [sa] the interior its player is in (0: outside). The puppet's area byte follows it: the game draws it only while this game is
    // in the same interior, and a puppet whose player is in another one (or outside while this game is inside) is held where its
    // player is instead of standing or falling in this game's world.
    void setArea(int index, uint8_t area);
    // the remote player's own health and armour: the puppet shows them (its own damage here is overwritten). Health > 0 keeps
    // it alive (one that died here, from a hit or a fall, gets back up); <= 0 kills it the game's way, and it stays down
    // until its player has health again (respawned).
    void setHealth(int index, float health, float armour);
    // the puppet's whole clothes description (fat / muscle at +0x70 / +0x74) and its character's proportions
    bool setLook(int index, const uint8_t clothes[kClothesDescSize], int character);
    // [sa fork] upstream's multiplayer: a ped of CJ's model that is no puppet (a player's ghost, by script handle) in a player's look,
    // with the game's clothes rebuild (held back while a cutscene is loaded, like every look) and the character's proportions. done
    // (game thread): false when the ped is gone or has another model. undressPed: its proportions are forgotten (it is going).
    bool dressPed(int32_t handle, const uint8_t clothes[kClothesDescSize], int character, std::function<void(bool)> done = nullptr);
    void undressPed(int32_t handle);
    // this game's CJ's look as last sampled (clothes description with fat / muscle, starting character); false before the first frame
    bool localLook(uint8_t clothes[kClothesDescSize], int &character);
    // the puppet's car: null = on foot (it gets out), else a copy of the remote player's vehicle is made the first time
    // (or the last one it drove is reused), the puppet is put in, and the copy follows the remote one from then on.
    // A passenger is put in the car of the puppet / local player named by driverIsMe / driverPuppet.
    void setCar(int index, const NetCar *car, bool driverIsMe = false, int driverPuppet = -1);
    // [sa] when a puppet last got into or out of a vehicle on this machine (any thread; car radio: sa_net.cpp). The game takes
    // a puppet for a player, so its getting in / out can retune or stop the one radio this machine plays.
    std::chrono::steady_clock::time_point lastCarChange();
    // a puppet, a puppet's car copy, or a car a puppet sits in (game thread; the shared world leaves these out)
    bool isPlayerEntity(uint32_t ent);
    // [sa] the puppet's ped as a script handle (pool slot << 8 | flags), 0 when there is none (game thread: reads the ped pool)
    uint32_t scriptHandle(int index);
    // [sa] what the remote player holds: the weapon type in their hand (0: fists) and their phone. The puppet is given the
    // weapon (its model loaded first) and holds it; the phone is the game's own TASK_USE_MOBILE_PHONE (0729).
    void setGear(int index, int weapon, bool phone);
    // [sa] a green blip on the radar and map (and the arrow over the head) for the puppet while its player is in the game
    void setBlip(int index, bool on);
    // [sa] this game's seat while online (-1: offline). After CJ comes back from dying (the hospital) with another player's
    // puppet on the same spot, he is moved a step aside, a different way for each seat, so two CJs respawning at the same
    // hospital do not end up inside each other.
    void setRespawnSlot(int seat);
    // [sa] called by the script hook (sa_networld.cpp) before a script runs its next command: notes CJ taking his phone out
    // or putting it away (game thread)
    void observeScript(uint32_t script);

    bool setSelfCharacter(int character, std::function<void(bool ok)> done); // the local CJ's starting look
    // the local CJ's saved look (co-op profile): his whole clothes description, fat / muscle (+0x70 / +0x74) into his stats,
    // the character's proportions; rebuilt by the game's clothes builder. Both wait while CJ is in a vehicle or not in the
    // world yet (a loading screen) and are applied once he is on foot; `done` runs then (false: a newer one replaced it).
    bool setSelfLook(const uint8_t clothes[kClothesDescSize], int character, std::function<void(bool ok)> done);
}

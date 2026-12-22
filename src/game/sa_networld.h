// [sa] Online co-op: the shared world - pedestrians, traffic, parked cars, police; time of day and weather.
//
// Every game shares the people and cars it made itself (its "own"): ten times a second it lists those within
// kShareRange of its CJ (not the players, their puppets, the cars players drive, or copies of someone else's), and the
// network layer sends the list to everyone (the host relays). Whose streets are they? A game makes no traffic, people or
// parked cars of its own (sa_population online suppression) while a player with a lower id (the host is 0) is within
// kShareRange; it clears the ones it had and shows that player's instead. What it still makes - the police after its
// own player, ambulances, fire engines - it keeps and shares. So two friends far from the host share the streets of the
// one who joined first, and a lone joiner keeps (and shares) its own.
//
// Copies are script-made peds and cars (a car with a copy of its driver) that follow the owner's: cars through their
// speed, people walking or running to where they are. What a game does to a copy goes back to the owner: damage and
// kills (Hit) are applied to the real one and come back to everyone; getting into a copied car takes it (the owner
// removes its real one; the car is then the taker's, shared as a player's car). The host's time of day and weather go
// to everyone. Control channel: `networld`.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

class PS2Runtime;

namespace gtasa::networld
{
#pragma pack(push, 1)
    struct Rec // one person or car, 42 bytes on the wire
    {
        uint16_t id;          // the owner's script handle (pool slot << 8 | its flags byte)
        uint8_t kind;         // 0 person, 1 car, 2 the host's clock and weather (model = minutes of the day)
        uint8_t pedType;      // person: its ped type; car: its driver's (0: no driver)
        int16_t model, driverModel; // driverModel: -1 without a driver
        uint8_t colours[2];
        int16_t fwd[3], up[3]; // unit vectors x 32767 (a person's up is unused)
        int16_t move[3];      // speed per 1/50 s x 16384
        float pos[3];
        int16_t health;       // person 0..; car 0..1000
    };
    struct Hit // a game did something to a copy: for the owner to do to the real one
    {
        uint8_t owner, kind; // kind: 0 person, 1 car
        uint16_t id;
        int16_t health;      // the copy's health now (lower than the owner's)
        uint8_t take, reserved; // take: the sender got into this car; the owner removes its own
    };
#pragma pack(pop)
    static_assert(sizeof(Rec) == 42 && sizeof(Hit) == 8, "wire sizes");

    constexpr float kShareRange = 150.0f;
    constexpr size_t kMaxRecs = 64;

    // [sa] Emotes (sa_emotes.h): this game's copy of another game's person, by the owner and the id it shares it by (its script
    // handle here, 0: none); whether a ped entity is a copy; which person a copy's handle is; and a hold: a copy the shared
    // world stops moving (its health still goes both ways) while the emotes mod has it fight here. Game thread.
    uint32_t copyHandle(int owner, uint16_t id);
    bool isCopy(uint32_t ent);
    bool copyKey(uint32_t handle, int &owner, uint16_t &id);
    void setHold(int owner, uint16_t id, bool on);

    void install(PS2Runtime &runtime); // main thread, after trainer::install

    struct Player
    {
        int id;
        float x, y, z;
        uint8_t area = 0; // [sa] the interior that player is in (0: outside): only players in the same one share people and cars
    };
    // the network layer, every tick (any thread): online or not, this game's player id, the other players' positions
    void setPlayers(bool online, int myId, const std::vector<Player> &others);
    void snapshot(std::vector<Rec> &out);                  // this game's own, to send (with the clock when it hosts)
    void received(int owner, const Rec *recs, size_t n);   // another game's own
    void takeHits(std::vector<Hit> &out);                  // to send to the owners
    void hitReceived(const Hit &h);                        // for this game's own

    // [sa] People near a point as every game knows them (CJ Trash Talk, sa_trashtalk.h): this game's own (owner = this game's id, id = the
    // id it shares them by) and the copies of the others' (their owner and id), so a choice made from (owner, id) is the same on every
    // game. Not the players, their puppets, people in vehicles, the dead, police and crews. Game thread; empty when not online.
    struct Person
    {
        uint32_t handle; // script handle on this game
        int owner;
        uint16_t id;
        bool own;        // this game's own (it moves them); else a copy (its movement follows the owner's)
        float x, y, z, d2; // where it is, squared distance to the point
        bool standing;   // hardly moving
    };
    void peopleNear(float x, float y, float z, float radius, std::vector<Person> &out);

    // [sa] A puppet is about to get into its player's car here (sa_puppet.cpp board) at (x, y, z): an empty, unwrecked car of that
    // model already within a few metres - this game's copy of the owner's car (the host got into a parked car), or this game's own
    // car a remote player got into - becomes the puppet's car, instead of a second car made on top of it (the two pushed each other
    // apart and the copy blew up on everyone else's screen). A copy of that model there with a driver is removed. Copies of a
    // claimed record are not made again for a few seconds (the owner's last snapshots still name it). Returns the car, 0: none
    // (make one). skip: cars that are already a puppet's. Game thread.
    uint32_t claimCar(int model, float x, float y, float z, const std::vector<uint32_t> &skip);

    // [sa] The F5 trainer spawned this vehicle (its entity address): the shared world keeps it, like a script's car, when this game
    // clears its own street cars near a player with a lower id. Game thread.
    void noteTrainerCar(uint32_t veh);
}

// [sa] Online co-op: the shared world - pedestrians, traffic and parked cars.
//
// The host's game is the real world. Near the host's CJ it lists its people and cars (not the players, their puppets or
// the cars players drive) about ten times a second, and the network layer sends that to everyone. A joiner within
// kShareRange of the host makes none of its own (sa_population: online suppression), clears the ones it had, and shows
// copies of the host's: script-made peds and cars (a car with a copy of its driver) that follow the host's ones - cars
// through their speed, people walking or running to where they are. A copy the joiner gets into is let go (it is theirs).
// A joiner far from the host keeps its own world, unshared. Control channel: `networld`.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace gtasa::networld
{
#pragma pack(push, 1)
    struct Rec // one person or car, 40 bytes on the wire
    {
        uint16_t id;          // the host's script handle (pool slot << 8 | its flags byte)
        uint8_t kind;         // 0 person, 1 car
        uint8_t pedType;      // person: its ped type; car: its driver's (0: no driver)
        int16_t model, driverModel; // driverModel: -1 without a driver
        uint8_t colours[2];
        int16_t fwd[3], up[3]; // unit vectors x 32767 (a person's up is unused)
        int16_t move[3];      // speed per 1/50 s x 16384
        float pos[3];
    };
#pragma pack(pop)
    static_assert(sizeof(Rec) == 40, "wire size");

    constexpr float kShareRange = 150.0f; // the host shares what is this near its CJ
    constexpr size_t kMaxRecs = 64;

    void install(); // main thread, after trainer::install

    // host: the latest list (any thread)
    void hostSnapshot(std::vector<Rec> &out);
    // joiner: the host's latest list arrived (any thread); stop() clears every copy and gives the world back
    void joinerReceived(const Rec *recs, size_t n);
    void setRole(bool host, bool joiner);
    void setHostPosition(float x, float y, float z); // joiner: where the host's CJ is (decides sharing on / off)
}

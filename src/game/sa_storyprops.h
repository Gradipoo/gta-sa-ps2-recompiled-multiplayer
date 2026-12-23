#pragma once
// [sa fork] Story together: the things the host's mission puts into the world - its props and its pickups - in the joiners' games. The host's
// game sees the mission's own script make them; a joiner's game shows a copy at the same place: a pickup's is a picture that nobody can take
// (the mission waits for the host's own to be taken), a standing prop is as solid as the host's. Under sa_coopstory's lock, on the game thread.
// Travels in sa_coopstory's messages (kSubProps).
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gtasa::coopstory::props
{
    constexpr uint8_t kSubProps = 4;
    constexpr size_t kMostProps = 40;
#pragma pack(push, 1)
    struct Prop
    {
        uint32_t which; // the host's handle; a pickup's place in the table | kPickupBit | its count << 16
        uint16_t model;
        uint8_t flags, area;
        float pos[3];
        int16_t turn[4]; // a rotation, x 32767
        bool operator==(const Prop &) const = default;
    };
    struct Head
    {
        uint8_t sub, props, whole, reserved; // whole: all there are; else only those that have moved
    };
#pragma pack(pop)
    static_assert(sizeof(Prop) == 28 && sizeof(Head) == 4, "wire sizes");
    enum : uint8_t { Visible = 1, Solid = 2, Pickup = 4 };

    // the host: a script command is about to run; `mission`: it is the shared mission's own script
    void observe(uint16_t op, bool mission);
    bool watches(uint16_t op);
    void forgetMine();
    void tell(double now, bool on, std::vector<std::vector<uint8_t>> &out);
    // a joiner
    void heard(const uint8_t *body, size_t n);
    void frame(bool follow);
    void beforeSave(); // the copies are not in a save
    void worldGone();
    std::string report();
    std::string list(); // `coopstory props`: this game's things of the mission, or the copies: number:model:x,y,z:flags
}

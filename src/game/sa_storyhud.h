#pragma once
// [sa fork] Story together: what the host's mission puts on the screen besides its texts - the markers on the radar (and in the street), the
// clock and the counters - on the joiners' screens. The host's game sees the mission's own script make and clear them; a joiner's game shows its
// own with the same values. Everything under sa_coopstory's lock, on the game thread. Travels in sa_coopstory's messages (kSubHud).
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gtasa::coopstory::hud
{
    constexpr uint8_t kSubHud = 3;
    constexpr int kMostBlips = 40, kMostCounters = 4;
    constexpr uint32_t kNobody = ~0u;
#pragma pack(push, 1)
    struct Shown // the clock or a counter
    {
        uint16_t var;  // which variable of the scripts holds it (the same on every disc), 0: none
        uint8_t way;   // the clock: 0 counts up, 1 down; a counter: 0 a number, 1 a bar
        uint8_t line;  // a counter's line, 0: the usual one; the clock: 1 while it stands
        int32_t value;
        char label[8];
        bool operator==(const Shown &) const = default;
    };
    struct Blip
    {
        uint32_t which; // the host's handle
        uint32_t colour;
        float pos[3];
        uint8_t size, sprite, flags, show; // as in the game's table: +0x1C, +0x24, +0x25, +0x26 (its type left out)
        uint32_t on; // the car or person it goes with, by the name the streets have for it (crowd::sharedName): an arrow over it; kNobody: a place
        int16_t door[2]; // the entrance it is tied to (08DC), in quarters of a metre: from outside the arrow points there, not into the room
        uint8_t doorWithin; // and how near to that the entrance is, m; 0: none
    };
    struct Head
    {
        uint8_t sub, blips, reserved[2];
        Shown clock, counter[kMostCounters];
    };
#pragma pack(pop)
    static_assert(sizeof(Shown) == 16 && sizeof(Blip) == 33 && sizeof(Head) == 84, "wire sizes");

    // the host: a script command is about to run; `mission`: it is the shared mission's own script
    void observe(uint32_t script, uint32_t ip, uint16_t op, bool mission);
    bool watches(uint16_t op);
    void forgetMine();
    void tell(double now, bool on, std::vector<std::vector<uint8_t>> &out);
    // a joiner
    void heard(const uint8_t *body, size_t n);
    void frame(bool follow, bool still = false); // follow: the host is on a mission and this game shows it; still: the host's game stands still, its clock too
    void beforeSave(); // this game's own values in the variables that show the host's
    void worldGone();
    std::string report();
}

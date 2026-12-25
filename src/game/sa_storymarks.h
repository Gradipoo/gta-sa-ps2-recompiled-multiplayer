#pragma once
// [sa fork] Story together: the markers in the street that the host's mission draws - the red cylinder of a LOCATE check and the checkpoints
// (CREATE_CHECKPOINT) - on the joiners' screens. The host's game reads them as the mission's own script runs the command; a joiner's game makes
// its own at the same place, only to look at: the mission waits for the host. Under sa_coopstory's lock, on the game thread. Travels in
// sa_coopstory's messages (kSubMarks).
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gtasa::coopstory::marks
{
    constexpr uint8_t kSubMarks = 5;
    constexpr size_t kMostMarks = 16;
#pragma pack(push, 1)
    struct Mark
    {
        uint32_t which;
        uint8_t checkpoint, type; // 0: a cylinder; 1: a checkpoint, of that type
        uint16_t reserved;
        float pos[3], next[3], radius; // next: where a checkpoint's arrow points
        bool operator==(const Mark &) const = default;
    };
    struct Head
    {
        uint8_t sub, marks, reserved[2];
    };
#pragma pack(pop)
    static_assert(sizeof(Mark) == 36 && sizeof(Head) == 4, "wire sizes");

    // a variable of `script`; ~0 (no number) when there is none
    uint32_t wordOf(uint32_t script, bool global, uint32_t at);
    // the host: a script command is about to run; `mission`: it is the shared mission's own script
    void observe(uint32_t script, uint32_t ip, uint16_t op, bool mission);
    bool watches(uint16_t op);
    void forgetMine();
    void tell(double now, bool on, std::vector<std::vector<uint8_t>> &out);
    // a joiner
    void heard(const uint8_t *body, size_t n);
    void frame(bool follow);
    void worldGone();
    std::string report();
}

#pragma once
// [sa fork] Story together: the buildings of the map that the host's mission changes - another model in its place (SWAP_NEAREST_BUILDING_MODEL
// 03B6), shown or hidden (0363) - look the same to the joiners while they follow the mission. Then theirs stand as they were before: what
// a building looks like for good is each player's own story. Under sa_coopstory's lock, on the game thread. Travels in sa_coopstory's
// messages (kSubBuild).
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gtasa::coopstory::build
{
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

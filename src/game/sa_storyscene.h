#pragma once
// [sa fork] Story together: what the host's mission does with the picture - its scripted camera scenes, black bars and fades - on the joiners'
// screens, and the rooms it takes the host into. The cutscenes of files are sa_coopstory's own. Under its lock, on the game thread; camera()
// is asked by the game's camera code. Travels in sa_coopstory's messages (kSubScene).
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gtasa::coopstory::scene
{
    constexpr uint8_t kSubScene = 6;
#pragma pack(push, 1)
    struct Msg
    {
        uint8_t sub, flags, area, fades; // area: the one the mission's script selected last; fades: +1 for each fade
        uint16_t fadeMs, reserved;
        float pos[3], front[3], up[3], fov;
    };
#pragma pack(pop)
    static_assert(sizeof(Msg) == 48, "wire size");
    enum : uint8_t { Scene = 1, Bars = 2, Dark = 4 };

    // the host: a script command is about to run (its operands at p); `mission`: it is the shared mission's own script
    bool watches(uint16_t op);
    void observe(uint16_t op, const uint8_t *p, bool mission);
    void forgetMine();
    void tell(double now, bool on, bool inCutscene, uint8_t area, std::vector<std::vector<uint8_t>> &out);
    // a joiner
    void heard(const uint8_t *body, size_t n);
    // `watches`: this player wants to see the scenes; else there is no camera, no bars and no fades. The controls stay theirs either way.
    // at: the host, in `area`; true: this player has to be put beside the host outside
    enum class Host : uint8_t { Gone, Silent, Idle, Cutscene, Mission }; // Gone: this game is on its own; Idle: on no mission; Cutscene: one plays here
    bool frame(Host host, const float at[3], uint8_t area, bool watches);
    bool arriving(); // this player is being put where the host stands
    bool leaving(); // on the way into a room, or just turned back: this player belongs outside, whatever the game shows yet
    bool camera(float src[3], float front[3], float up[3], float &fov); // false: the game's own
    bool shows(); // this player sees the host's scene now. Any thread
    void worldGone();
    std::string report();
}

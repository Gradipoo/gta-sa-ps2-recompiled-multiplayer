// [sa fork] The original cheats of San Andreas: which there are, and how the host's reach every player. No game, no sockets: tests/cheats/check.cpp
// includes it alone. The game's side is sa_trainer_cheats.inc, the way over the network sa_coop_bridge.cpp.
//
// The game has 92 slots: a table of functions (addr::kCheatTable) and one byte each, on or off (addr::kCheatsActive). A typed code calls the slot's
// function, or flips the slot's byte when it has none. Read out of v1.03's code (2026-12-26): what each function does, and who reads each byte.
// Three do not fit that pattern: function 81 flips byte 91 (nitro in the taxis), function 77 flips byte 75 (the country theme; slot 75's own code flips
// the byte without the clothes), and byte 77 (recruit with an AK-47) is read by the game but no code reaches it. Slot 59 does nothing, and byte 90 is
// a reward of the story, not a cheat.
//
// Online: a switch (Kind::Switch) is a state, so the host tells which are on and every other game does the same; whoever joins later gets them too. What
// happens once (Kind::Once) is told once. The weather and the clock are the host's for everybody anyway (net/protocol.h Clock).
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <vector>

namespace gtasa::cheats
{
    constexpr int kSlots = 92;
    enum class Kind : uint8_t
    {
        Switch, // stays on until it is switched off: byte `flag`
        Once,   // does something to every player
        Car,    // a vehicle in front of every player
        Sky,    // the weather: the host's counts for everybody
        Speed,  // the game's speed, twice as fast or half as fast each time
        Alone   // only for who uses it, also when that is the host
    };
    struct Cheat
    {
        int id;   // the byte of a switch, else the slot
        int run;  // the slot whose function does it; -1: none, the byte is flipped
        Kind kind;
    };
    inline constexpr int kFast = 12, kSlow = 13, kDriveBy = 73;
    // dup-ok: a table of the game's cheat slots, not code
    inline constexpr Cheat kCheats[] = {
        {0, 0, Kind::Once}, {1, 1, Kind::Once}, {2, 2, Kind::Once}, {3, 3, Kind::Once}, {4, 4, Kind::Once}, {5, 5, Kind::Once},
        {6, 6, Kind::Sky}, {7, 7, Kind::Sky}, {8, 8, Kind::Sky}, {9, 9, Kind::Sky}, {10, 10, Kind::Sky},
        {11, -1, Kind::Switch}, {kFast, 12, Kind::Speed}, {kSlow, 13, Kind::Speed}, {14, 14, Kind::Switch}, {15, 15, Kind::Switch}, {16, -1, Kind::Switch},
        {17, 17, Kind::Car}, {18, 18, Kind::Car}, {19, 19, Kind::Car}, {20, 20, Kind::Car}, {21, 21, Kind::Car}, {22, 22, Kind::Car},
        {23, 23, Kind::Car}, {24, 24, Kind::Car}, {25, 25, Kind::Car}, {26, 26, Kind::Once}, {27, -1, Kind::Switch}, {28, -1, Kind::Switch},
        {29, 29, Kind::Alone}, {30, -1, Kind::Switch}, {31, -1, Kind::Switch}, {32, 32, Kind::Switch}, {33, 33, Kind::Switch}, {34, -1, Kind::Switch},
        {35, -1, Kind::Switch}, {36, 36, Kind::Once}, {37, 37, Kind::Once}, {38, 38, Kind::Once}, {39, 39, Kind::Switch}, {40, 40, Kind::Switch},
        {41, 41, Kind::Switch}, {42, 42, Kind::Switch}, {43, 43, Kind::Switch}, {44, 44, Kind::Switch}, {45, 45, Kind::Switch}, {46, 46, Kind::Switch},
        {47, 47, Kind::Switch}, {48, -1, Kind::Switch}, {49, -1, Kind::Switch}, {50, 50, Kind::Car}, {51, 51, Kind::Car}, {52, -1, Kind::Switch},
        {53, -1, Kind::Switch}, {54, -1, Kind::Switch}, {55, 55, Kind::Switch}, {56, 56, Kind::Switch}, {57, 57, Kind::Sky}, {58, 58, Kind::Sky},
        {60, -1, Kind::Switch}, {61, -1, Kind::Switch}, {62, -1, Kind::Switch}, {63, 63, Kind::Once}, {64, 64, Kind::Once}, {65, -1, Kind::Switch},
        {66, 66, Kind::Once}, {67, -1, Kind::Switch}, {68, -1, Kind::Switch}, {69, 69, Kind::Switch}, {70, 70, Kind::Switch}, {71, 71, Kind::Switch},
        {72, -1, Kind::Switch}, {kDriveBy, 73, Kind::Switch}, {74, -1, Kind::Switch}, {75, 77, Kind::Switch}, {76, -1, Kind::Switch}, {77, -1, Kind::Switch},
        {78, -1, Kind::Switch}, {79, -1, Kind::Switch}, {80, -1, Kind::Switch}, {82, 82, Kind::Once}, {83, 83, Kind::Once}, {84, 84, Kind::Car},
        {85, 85, Kind::Car}, {86, 86, Kind::Car}, {87, 87, Kind::Car}, {88, 88, Kind::Car}, {89, 89, Kind::Car}, {91, 81, Kind::Switch},
    };
    inline const Cheat *find(int id)
    {
        const auto it = std::find_if(std::begin(kCheats), std::end(kCheats), [id](const Cheat &c) { return c.id == id; });
        return it != std::end(kCheats) ? it : nullptr;
    }
    inline bool isSwitch(int id)
    {
        const Cheat *c = find(id);
        return c && c->kind == Kind::Switch;
    }
    // the host's happens to every player
    inline bool toldOnce(int id)
    {
        const Cheat *c = find(id);
        return c && (c->kind == Kind::Once || c->kind == Kind::Car);
    }

    // ---- what the host has on ----
    struct State
    {
        std::array<uint8_t, (kSlots + 7) / 8> bits{};
        int8_t speed = 0; // the game runs 2 to the power of this times as fast
        bool on(int id) const { return id >= 0 && id < kSlots && (bits[static_cast<size_t>(id) / 8] >> (id % 8) & 1); }
        void set(int id, bool v)
        {
            uint8_t &b = bits[static_cast<size_t>(id) / 8];
            b = static_cast<uint8_t>(v ? b | 1u << (id % 8) : b & ~(1u << (id % 8)));
        }
        bool operator==(const State &o) const { return bits == o.bits && speed == o.speed; }
        bool operator!=(const State &o) const { return !(*this == o); }
    };
    constexpr int kMostSpeed = 2; // the game's own limits: 4 times as fast, a quarter
    inline float speedOf(int power) { return std::ldexp(1.0f, power); }
    // the power of a speed that the two cheats make; false: another one (a scene, a mission, a mod)
    inline bool powerOf(float speed, int &power)
    {
        for (int p = -kMostSpeed; p <= kMostSpeed; ++p)
            if (std::fabs(speed - speedOf(p)) < 0.001f * speedOf(p))
                return power = p, true;
        return false;
    }

    // over the network: byte 0 what it is, then either all that is on, or the one that is used once
    enum : uint8_t { kSaysState = 1, kSaysOnce = 2 };
    inline std::vector<uint8_t> packState(const State &s)
    {
        std::vector<uint8_t> b{kSaysState, static_cast<uint8_t>(s.speed)};
        b.insert(b.end(), s.bits.begin(), s.bits.end());
        return b;
    }
    inline std::vector<uint8_t> packOnce(int id) { return {kSaysOnce, static_cast<uint8_t>(id)}; }
    // false: not a message that a game of this version sends. What is not a switch is left out
    inline bool readState(const std::vector<uint8_t> &b, State &s)
    {
        State r;
        if (b.size() != 2 + r.bits.size() || b[0] != kSaysState)
            return false;
        r.speed = static_cast<int8_t>(b[1]);
        if (r.speed < -kMostSpeed || r.speed > kMostSpeed)
            return false;
        std::copy(b.begin() + 2, b.end(), r.bits.begin());
        for (int k = 0; k < kSlots; ++k)
            if (r.on(k) && !isSwitch(k))
                r.set(k, false);
        return s = r, true;
    }
    inline int readOnce(const std::vector<uint8_t> &b) { return b.size() == 2 && b[0] == kSaysOnce && toldOnce(b[1]) ? b[1] : -1; }

    // ---- a guest's game follows the host's ----
    // One at a time: the game's functions switch each other (40 flips 15 and sets 16, 44 switches 33 on and off with it, 32 and 33 end each other), so
    // after each one what is on is looked at again. From the highest number down: 40 and 44 come before the ones they flip, and that ends.
    // What this player has switched on alone stays theirs: only what came from the host goes when the host switches it off.
    class Mirror
    {
    public:
        // the next switch to flip, -1: none. `on(id)`: what is on here
        template <class On>
        int next(const State &host, On on)
        {
            for (int k = kSlots - 1; k >= 0; --k)
            {
                if (!isSwitch(k))
                    continue;
                const bool here = on(k), there = host.on(k);
                if (there && !here)
                {
                    note(k);
                    withIt(k, on);
                    return k;
                }
                if (!there && m_from[static_cast<size_t>(k)])
                {
                    if (here)
                        return withIt(k, on), k; // still the host's until it is seen to be off: a lost command is given again
                    m_from[static_cast<size_t>(k)] = false;
                }
            }
            return -1;
        }
        bool fromHost(int id) const { return id >= 0 && id < kSlots && m_from[static_cast<size_t>(id)]; }
        bool any() const { return std::find(m_from.begin(), m_from.end(), true) != m_from.end(); }

    private:
        // what goes on together with it is the host's as well. Function 40 flips 15, so switching 40 off can switch 15 on
        template <class On>
        void withIt(int id, On on)
        {
            for (const int with : {15, 16, 33})
                if (id == (with == 33 ? 44 : 40) && !on(with))
                    note(with);
        }
        void note(int id) { m_from[static_cast<size_t>(id)] = true; }
        std::array<bool, kSlots> m_from{};
    };
}

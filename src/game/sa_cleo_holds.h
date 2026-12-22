// [sa] What a running CLEO script holds of the player: menus it opened, controls it locked, the player frozen in place, black
// bars, a faded screen, a moved camera, stopped time, red markers, on-screen timers (docs/CLEO.md "Cleanup"). When a script is stopped (an unsupported
// command, switched off, unloaded) nothing of it runs on that would give these back, so sa_cleo.cpp runs the undo commands of
// release(). A script that ends by itself keeps what it set, as on the PC (a "no radar" script sets and ends).
// Plain C++ (tools/tests/cleo_plus_test.cpp tests it without a game).
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace gtasa::cleo::holds
{
    struct Undo
    {
        uint16_t id = 0; // the game command that gives it back
        std::vector<uint32_t> args;
        bool global = false; // the argument is the byte offset of a global variable, not a value
    };
    // what one command did: `key` / `what` name the held thing (two commands about the same thing have the same pair)
    struct Change
    {
        bool known = false, held = false;
        uint16_t key = 0;
        uint32_t what = 0;
        Undo undo;
    };

    // Commands this file knows (a quick test before the operands are collected).
    inline bool about(uint16_t id)
    {
        switch (id)
        {
        case 0x08D4: case 0x0964: case 0x08DA: case 0x01B4: case 0x07CC: case 0x082A: case 0x0881: case 0x0901: case 0x0992:
        case 0x04D7: case 0x0575: case 0x02A3: case 0x016A: case 0x015D: case 0x0158: case 0x0159: case 0x015F: case 0x0160:
        case 0x015A: case 0x02EB:
        case 0x03BC: case 0x03BD: case 0x014E: case 0x03C3: case 0x014F: case 0x03C4: case 0x04F7: case 0x0151:
            return true;
        default:
            return false;
        }
    }

    // `v`: the command's number operands (an int or the bits of a float; the byte offset of a global variable the game keeps), `out` what it returned (a menu handle), `player` the
    // player's ped handle
    inline Change changeOf(uint16_t id, const std::vector<uint32_t> &v, uint32_t out, uint32_t player)
    {
        const auto at = [&](size_t i) { return i < v.size() ? v[i] : 0u; };
        constexpr uint32_t kFloatOne = 0x3F800000u;
        switch (id)
        {
        case 0x08D4: case 0x0964: // CREATE_MENU, CREATE_MENU_GRID (the game has two menus)
            return {out < 2, true, 0x08DA, out, {0x08DA, {out}}};
        case 0x08DA: // DELETE_MENU
            return {true, false, 0x08DA, at(0), {}};
        case 0x01B4: // SET_PLAYER_CONTROL and the single buttons (enter car, duck, fire, jump, cycle weapon): (player, enabled)
        case 0x07CC: case 0x082A: case 0x0881: case 0x0901: case 0x0992:
            return {v.size() > 1, at(1) == 0, id, at(0), {id, {at(0), 1u}}};
        case 0x04D7: case 0x0575: // FREEZE_CHAR_POSITION (ped, frozen): the player only
            return {v.size() > 1 && at(0) == player, at(1) != 0, 0x04D7, player, {id, {player, 0u}}};
        case 0x02A3: // SWITCH_WIDESCREEN (on)
            return {!v.empty(), at(0) != 0, id, 0, {id, {0u}}};
        case 0x016A: // DO_FADE (ms, 0 out / 1 in)
            return {v.size() > 1, at(1) == 0, id, 0, {id, {500u, 1u}}};
        case 0x015D: // SET_TIME_SCALE: stopped time only (other mods and cheats set a slower or faster game too)
            return {!v.empty(), at(0) == 0, id, 0, {id, {kFloatOne}}};
        case 0x0158: case 0x0159: case 0x015F: case 0x0160: // the camera pointed at a car / ped / point, or fixed
            return {true, true, 0x02EB, 0, {0x02EB, {}}};
        case 0x015A: case 0x02EB: // RESTORE_CAMERA, RESTORE_CAMERA_JUMPCUT
            return {true, false, 0x02EB, 0, {}};
        case 0x03BC: // ADD_SPHERE: the red marker stays until it is removed
            return {out != ~0u, true, 0x03BD, out, {0x03BD, {out}}};
        case 0x03BD: // REMOVE_SPHERE
            return {!v.empty(), false, 0x03BD, at(0), {}};
        case 0x014E: case 0x03C3: // an on-screen timer: the game goes on counting the variable
            return {!v.empty(), true, 0x014F, at(0), {0x014F, {at(0)}, true}};
        case 0x014F:
            return {!v.empty(), false, 0x014F, at(0), {}};
        case 0x03C4: case 0x04F7: // an on-screen counter
            return {!v.empty(), true, 0x0151, at(0), {0x0151, {at(0)}, true}};
        case 0x0151:
            return {!v.empty(), false, 0x0151, at(0), {}};
        default:
            return {};
        }
    }

    class Held
    {
    public:
        // the script itself ran the command
        void note(const Change &c)
        {
            if (!c.known)
                return;
            givenBack(c);
            if (c.held)
                held_.push_back(c);
        }
        // any script ran it: what it did about the same thing counts from now on, not this script's older command
        void givenBack(const Change &c)
        {
            if (c.known)
                held_.erase(std::remove_if(held_.begin(), held_.end(), [&](const Change &h) { return h.key == c.key && h.what == c.what; }), held_.end());
        }
        // the commands that give everything back, the newest first; nothing is held afterwards
        std::vector<Undo> release()
        {
            std::vector<Undo> out;
            for (auto it = held_.rbegin(); it != held_.rend(); ++it)
                out.push_back(std::move(it->undo));
            held_.clear();
            return out;
        }

    private:
        std::vector<Change> held_;
    };
}

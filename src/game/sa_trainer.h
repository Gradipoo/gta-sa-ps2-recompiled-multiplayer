// [sa] In-game trainer overlay (F5, mouse-clickable Dear ImGui; SA_TRAINER=0 disables).
//
// Every action is queued and run on the GAME thread at a safe point: a hook in the runtime's scePadRead (the game polls the
// pad every frame from its own update) drains the queue, with a copy of the guest CPU context so the action can
// also call guest functions (CPed::GiveWeapon, the cheat table, teleport...). Nothing touches guest RAM from the UI
// thread. Each action is also a control-channel command ("trainer <action> ..."), which is how hidden runs test them.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "game/sa_cheats_core.h"

class PS2Runtime;

namespace gtasa::trainer
{
    // Main thread, before runtime.run(): the trampoline and the control-channel commands.
    void install(PS2Runtime &runtime);
    // Main thread, once per host frame inside the Dear ImGui frame: F5 toggles, draws the window when open.
    void draw();
    // [sa] A toast at the right edge (the same popups the trainer's actions show); the F2 settings menu uses it for its changes.
    void notify(const std::string &text, float seconds = 0.0f);
    // [sa] The trainer menu: opens it at a tab ("mods", "cleo", "player" ...) from the next frame. Any thread.
    bool openTab(const std::string &tab);
    // [sa] The same, and into one of the Mods tab's pages (menu::ModsPage).
    bool openModsPage(int page);
    // [sa] Multiplayer: the host has switched the trainer off for everybody. Its actions, its permanent switches (god mode, never wanted, the
    // frozen clock: they come back afterwards), no-clip, the free camera and the game's own cheat codes do nothing then. Mods are not touched.
    void setForbidden(bool on); // game thread
    bool forbidden();           // any thread
    // [sa fork] a guest online: the clock and the weather are the host's (said every frame); the frozen clock and the locked weather
    // here wait meanwhile
    void hostsWorld();
    bool worldIsTheHosts();
    // [sa fork] The game's maximum wanted level, for a mission's limit (sa_coopstory.cpp). While "never wanted" holds it at 0, the one it gives back is
    // meant instead. ownMaxWanted: `then` is told 1 to 6 on the game thread, in the same frame's jobs. False: not queued. Game thread.
    bool setMaxWanted(int level);
    bool ownMaxWanted(std::function<void(int)> then);
    // [sa fork] The original cheats online: what the host has on or uses once counts for every player (sa_cheats_core.h). Game thread.
    void cheatRan(int slot);               // the function of a slot of the game's cheat table is about to run, typed or from the menu (sa_achievements.cpp)
    int takeCheat();                       // the next cheat used once in this game, for the host to tell; -1: none
    cheats::State cheatState();            // the switches that are on in this game
    void hostCheats(const cheats::State *is); // a guest: what the host has on, null: not a guest (any more). What came from the host goes then
    void hostUsedCheat(int id, int player);   // a guest: the host used it once; `player`: this one's number
    void setShield(bool on);    // a fight of players (sa_net_fight.h): the two kills that ignore the proofs are skipped, as with god mode
    void registerSettings(); // [sa] audio.trainer_beep (F2 Sound page); call with the other add()s
    // The panel is on screen: the touch controls show the menu buttons and leave the screen to it.
    bool panelOpen();
    // The keyboard menu is open and takes this key (Up / Down / Left / Right / Enter / Backspace, Tab): the pad mapping must not hand it to the game. The mouse and all other keys are never taken.
    bool menuTakesKey(int key);
    // [sa] The pad mapping calls this with the pad's buttons (active low) and sticks before the keyboard layer: while the F5 menu is open
    // it records the D-pad, Cross, Circle, Triangle, L1, R1 and Start for itself. With ui.menu_locks_input (default on) the game sees
    // EVERY button released and both sticks centred; with it off, only the buttons the menu took.
    void padFilter(uint16_t &btns, float &lx, float &ly, float &rx, float &ry);
    // [sa] ui.menu_locks_input (SA_MENU_LOCKS_INPUT=0: off): the F5 menu is open and the game's keyboard, mouse and pad input is locked
    // (the pad mapping, mod script keys and vehicle keys read it). F2 does the same through settingsMenuBlocksInput().
    bool locksGame();

    // No-clip (free flight). While on, sa_controls hands the movement keys to the trainer instead of the game's pad:
    // noclipActive() asks, noclipInput() passes this poll's keys (forward, back, left, right, up, down, fast, turn -1..1).
    bool noclipActive();
    void noclipInput(bool fwd, bool back, bool left, bool right, bool up, bool down, bool fast, float turn);

    // Free camera (detached): while on, the game's camera is replaced by one the keys fly; sa_controls gives the game an idle pad.
    // freecamInput(): this poll's keys and the I J K L look rates (-1..1); freecamMouse(): mouse counts (right, up) since the last poll.
    bool freecamActive();
    void freecamInput(bool fwd, bool back, bool left, bool right, bool up, bool down, bool fast, float yaw, float pitch);
    void freecamMouse(float dx, float dyUp);

    // [sa] Game-thread guest calls for other host modules (the script layer, sa_script.h). A step either finishes the job (done)
    // or asks for one guest function call (addr, a[0..3]); the next step gets that call's v0 and the stage counter. `scratch` is
    // 0x3F0 bytes of guest stack the job may use; it stays valid across the whole job, including a scheduler unwind.
    struct GuestStep
    {
        bool done = true;
        std::string msg = "ok";
        uint32_t addr = 0, a[4] = {};
    };
    using GuestStepFn = std::function<GuestStep(uint32_t scratch, uint32_t v0, int stage)>;
    bool guestAvailable();                 // the trainer hook is installed (SA_TRAINER=0 turns it off)
    uint32_t heldOnMission();              // the address of the script variable ONMISSION while it must stay 1 (a trainer mission is taken back), else 0
    uint8_t *guestRam();                   // guest RAM base, PS2_RAM_SIZE bytes (null when not installed)
    // false: not installed or the queue is full. changesGame: the trainer's own world actions pass true (they lock the achievements
    // session, docs/ACHIEVEMENTS.md); Lua, CLEO, the mod pages and the other host modules post with the default (not wired yet).
    bool postGuest(GuestStepFn step, bool changesGame = false);
    std::string jobReport(); // [sa fork] how many jobs wait, the most since the last question, how many were lost

    // [sa] M3 (mod scripts, sa_lua.h): `fn` runs on the game thread once per game frame, before the job queue is drained (jobs it
    // posts run in the same frame). showToast: a toast at the right edge regardless of the trainer's toast setting.
    void addFrameCallback(std::function<void()> fn);
    void showToast(const std::string &text);
    void showToast(const std::string &text, float seconds); // [sa] shown for `seconds` (longer prompts)
    int modelOfWeapon(int type); // the model a weapon type (eWeaponType) is held with, 0 for none: to request it before it is given
    bool skinKeepsStats(); // whoever wears a skin has CJ's line of pedstats.dat, not the skin's: this player and the others' copies (sa_net.cpp)
    bool playerReady(); // the player ped exists (in game, not loading)
    // [sa] the CWeaponInfo model of a weapon type, to load before CPed::GiveWeapon (0: none to load: fists, the parachute ...)
    int weaponModel(int type);
    // [sa fork] The mission the player is on ends as failed, by its own script (game thread). False: none runs, it is one of the trainer's, or it begins in
    // a way this does not know. canFailMission: whether it could.
    bool failMission();
    bool canFailMission();
    bool missionReplay(); // a story mission is replayed (Experimental > Missions): the script's state is put back after it
    // [sa] Achievement pop-ups (core/achievements/card.h): a frontend sound of the game's own menu bank through the trainer beep's path
    // (a game-thread job; not without a player ped); true when it was sent. And: the game's picture is hidden by a full-screen menu,
    // a loading screen / the title or a fade to black (the pop-ups wait). False without the hook (SA_TRAINER=0).
    bool playFrontendSound(int event);
    bool pictureCovered();
    // The toasts' stack as drawn last frame (screen pixels), false when none is shown.
    bool toastRect(float &l, float &t, float &r, float &b);

    // [sa] An upright entity matrix facing the unit forward vector (fx, fy, 0): writes the right, forward, up rows (0x10 apart)
    // of the CMatrix at `m` through the caller's float writer `wrf(addr, value)`, row by row. The position (+0x30) is untouched.
    template <class WriteFloat>
    void writeUprightRows(uint32_t m, float fx, float fy, WriteFloat &&wrf)
    {
        const float rows[3][3] = {{fy, -fx, 0.0f}, {fx, fy, 0.0f}, {0.0f, 0.0f, 1.0f}}; // right, forward, up
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                wrf(m + 0x10u * static_cast<uint32_t>(r) + 4u * static_cast<uint32_t>(c), rows[r][c]);
    }
}

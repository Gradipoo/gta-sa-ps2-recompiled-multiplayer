// [sa] RetroAchievements, the game side (docs/ACHIEVEMENTS.md): installs the per-VBlank evaluation (one per emulated PS2 vertical
// blank, in every game state), the cheat hooks and the `ach` control command, and (only with SA_ACHIEVEMENTS=1 in this stage) creates the
// rc_client of sa_achievements_core.h. OFF by default: no rc_client, no memory read, no network, no VBlank hook. Casual mode only, no
// hardcore switch exists. The events become pop-up cards (ui/achievement_card.h).
// Stage 1 has no sign-in or settings page: SA_ACHIEVEMENTS_DEBUG_SET=<file> loads a canned local set (a debug switch for tests).
#pragma once

#include "game/sa_achievements_session.h"

#include <filesystem>
#include <string>
#include <vector>

class PS2Runtime;

namespace gtasa::achievements
{
    // Main thread, after the ELF is loaded (the game's cheat table is data of the ELF). Every cheat source records itself from here
    // on, achievements on or not.
    // `dir`: the achievements folder (<settings folder>/achievements: the launcher uses the same one: settings.ini, the token's file, badges/).
    // `executable`: the staged SLUS_209.46 the runtime loads; its RetroAchievements hash is compared with ours ("not supported" when it
    // differs; nothing is sent then). The setting on (settings.ini, or SA_ACHIEVEMENTS=1) creates the session; off creates nothing.
    void install(PS2Runtime &runtime, const std::filesystem::path &dir, const std::filesystem::path &executable);
    // The host's main thread, once per host frame (next to ui::achcard::draw): idles the client while the whole game is halted (no
    // emulated frame for half a second) and delivers its events on this thread then. Off: one atomic load. Never evaluates anything.
    void hostFrame();

    // THE one function every cheat source calls. From the first call until the process ends no unlock is processed or sent; loading
    // a save does not lift it. Any thread; cheap; the first reason is kept. Works when achievements are off (a later switch-on stays locked).
    void cheatUsed(const char *reason);
    // What the sources call: `ruleId` is a row of the rules table (sa_achievements_rules.h). The row counts: cheatUsed(its reason).
    // The row does not count, or is unknown: nothing happens. THE place a rule is changed is that table.
    void ruleHit(const char *ruleId);
    // The mods changed (installed at start, reloaded, enabled / disabled): an enabled mod that replaces handling, weapon or ped data
    // (row "mod-gameplay-data") locks the session. Main thread or game thread; cheap.
    void modsChanged();
    bool sessionLocked();
    std::string lockReason(); // the first reason, "" while open
}

// ---- the interface of the screens (the achievements page, the trainer tab, the toasts; the next stage draws them) -----------------------
// Every call is safe from any thread and cheap. With achievements off all of them answer "off" / empty and send nothing.
namespace gtasa::achievements
{
    // state (off, signed out, signing in, signed in, offline, locked + reason, unsupported, sign in again), user name, points, counts,
    // the plain message of the last failure, where the token is kept
    ach::Info currentInfo();
    // the set's achievements (title, description, points, badge urls, progress, unlocked, rarity, bucket): a snapshot the game thread
    // refreshes when the set loads or something unlocks. Empty until the set is loaded.
    std::vector<ach::AchievementInfo> achievementList();
    // the PNG bytes of a badge / avatar url from list() (a download starts on the first ask, "" until it has arrived)
    std::string badge(const std::string &url);
    // The setting (achievements.enabled, in settings.ini: the launcher and the game share it). On without a sign-in is fine ("signed out").
    // Turning it on in a running game creates the session then (nothing was sent before); off logs out locally and sends nothing more.
    void setOn(bool on);
    bool isOn();
    // One request to RetroAchievements; false (nothing sent) while off, unsupported or already signing in. `password` is wiped before
    // this returns. The result is currentInfo(): signing in, then signed in or the failure's message.
    bool signIn(const std::string &user, std::string &password);
    // Deletes the token (no network). The running session logs out at the next frame.
    void signOut();
    // The launcher may have changed settings.ini or the token: call at the game's start and when its window gets focus.
    void refreshShared();
}

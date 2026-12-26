// [sa] Online co-op: story missions with friends. The host's story is the group's story.
//
// The host's game runs the mission as it always does; this module tells everyone about it (co-op message type 18, sa_net.cpp,
// whole state twice a second, sa_coopstory_core.h):
//   - the host starts a story mission (script command 0417): every joiner gets a toast and is put beside the host's CJ;
//   - [sa fork] the host's game plays a cutscene (02E7 START_CUTSCENE .. 02EA CLEAR_CUTSCENE): joiners see it with the host's camera and walk about in it, where
//     everybody sees them (sa_storystage.h; loaded from the host's LOAD_CUTSCENE on when its script holds the host). Who has "Watch the host's cutscenes" off
//     (setWatch) walks around without seeing it. Who is far off when it is over is put beside the host (missions move CJ across the map). The same choice
//     counts for the scenes a mission makes with the camera (sa_storyscene.h);
//   - skipping a shared cutscene is a vote of those who see it: Cross (the game's skip) on the host's game, the camera button on a joiner's, whose Cross is the sprint, casts that player's vote instead
//     of skipping, they see "votes / needed", and once more than half of them voted the host's game skips (a Cross
//     press on its pad) and the cutscene ends for everyone;
//   - the host's mission ends (its mission thread is gone and ONMISSION is clear): a toast on every game; a pass (the mission's
//     "MISSION PASSED!", 01E3 PRINT_WITH_NUMBER_BIG M_PASS..) shows the same text and plays the jingle on every game instead;
//   - interiors: the host's state carries its interior; a joiner is never teleported after a host who walked into a shop, the
//     barber or a restaurant (each player walks in through the entrance), and one inside somewhere is not pulled out to regroup.
// While joined, a game's own story does not start missions from CJ's front door (sa_networld.cpp holds INT's marker checks); the
// host saves the story to its co-op card (sa_coopprofile.h), a joiner's own story save is never touched.
// A game that is opened in the middle of a mission shares it from there on, and who comes in the middle of one is put beside the host once no
// cutscene runs and the host is outside. A joiner's own mission ends as failed first (sa_net.cpp).
// Nothing changes offline (the own mission is only watched), or on a host alone in its game. Control channel: `coopstory` (status), `coopstory vote` (this game's
// player votes, as pressing the button would).
#pragma once

#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>

namespace gtasa::coopstory
{
    void install(); // main thread, after trainer::install and script::install

    // sa_networld.cpp's CRunningScript::ProcessOneCommand hook, before the command at the script's IP runs (game thread)
    void observe(uint32_t script);
    // sa_controls.cpp's pad mapping, the game's buttons (active low) for this poll (game thread): a vote press is taken from the game,
    // and the host's game gets its skip press once the vote passed
    void padFilter(uint16_t &btns, uint16_t crossMask, uint16_t cameraMask);
    // a joiner's own story is held back (game thread or any)
    bool holdOwnStory();
    // The story's special characters (models 290-299) in the shared world (sa_networld.cpp): the host shares them while the group plays
    // its mission (they are in its state, by name); a joiner makes a copy of one only once it has loaded the host's character into
    // the same slot. Any thread.
    bool shareSpecials();
    bool specialReady(int model);
    bool followsMission(); // [sa fork] a joiner in the host's mission. Any thread
    // [sa fork] This game shows a shared cutscene now (the host's, or a joiner's who watches): others walk around and cannot hurt or push its CJ, and it
    // makes no traffic. Any thread
    bool inScene();
    bool hostIsActor();   // [sa fork] a joiner in the host's cutscene: the host's CJ is one of its actors, the one who stands by is not shown. Any thread
    bool cameraIsHosts(); // [sa fork] a joiner sees the host's scene: the controls are theirs, but the mouse does not turn the camera. Any thread
    void setWatch(bool on); // [sa fork] a joiner sees the host's cutscenes, instead of only walking around meanwhile; from the next one on. Any thread
    // [sa fork] This game's own mission is one that may go on while it begins to host (`host`; also in a scene), or be ended so that it can join, and it is no
    // bad moment for that (sa_coopstory_core.h mayHostIn, mayInterrupt). It is watched offline too, so that a game opened in the middle of a mission can share it. Any thread.
    bool ownMissionFree(bool host);

    // ---- the network layer (sa_net.cpp, its thread, its lock held) ----
    using Packet = std::vector<uint8_t>;
    // every tick: `players` the seats in the game (this one included); x, y, z this game's CJ. Out: what to send (a joiner's go
    // to the host, the host's to every joiner).
    // `area`: the interior this game's CJ is in (0: outside).
    void netTick(bool online, bool host, int myId, const std::set<int> &players, float x, float y, float z, uint8_t area, std::vector<Packet> &out,
                 bool hostStill = false, bool down = false); // the host's game stands still; this player is dead or arrested
    void netReceived(int from, const uint8_t *body, size_t n);
}

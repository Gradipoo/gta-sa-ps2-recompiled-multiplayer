// [sa] Experimental multiplayer, the game's side (docs/MULTIPLAYER.md): reads what this player does, hands it to the session
// (src/net/session.h), and shows every other player as a person the game walks, or a person in a car.
//
// OFF unless asked for: SA_NET_HOST=PORT (or ADDRESS:PORT) hosts, SA_NET_JOIN=ADDRESS:PORT joins, SA_NET_PLAYERS=2..4 is the host's
// limit. Off: one atomic read a frame, no socket, no thread. Control command `net` (hidden test runs; tools/net_live_check.py):
//   net                          the state, this player and the others as they stand in this game's world
//   net host [ADDRESS:]PORT | join ADDRESS:PORT | leave
//   net link DELAY_MS JITTER_MS LOSS_PERCENT     tests: what this side sends is late and gets lost
#pragma once

#include <string>

namespace gtasa::net
{
    void install(const std::string &version); // main thread, after the trainer (its frame callback); `version`: both sides need the same
    void keepAlive();                          // main thread, every picture: keeps the connection while the game itself stands (pause menu, loading)
    void shutdown();                           // main thread, at the end: says goodbye so the others need not wait for the timeout
}

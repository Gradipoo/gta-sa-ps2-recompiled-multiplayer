// [sa] Online co-op: each player's own character, kept on their own computer (the co-op profile).
//
// One small text file, <data>/coop/profile.txt: the starting character, the clothes description (hair, clothes, fat,
// muscle), money, weapons and the skill stats (stamina, max health, weapon, driving, flying, bike, cycling, lung). It is
// loaded onto the local CJ when a game is hosted or joined, saved every minute while playing online and when leaving, and
// follows the player whoever hosts. The first time, there is no file: the chosen starting look is applied and saved.
//
// The story save is never touched: while online, the memory card is <data>/coop/card-host (the host's co-op world)
// or <data>/coop/card-guest (what a guest saves), each first copied from the normal card.
// Control channel: `coopprofile show|save|load|path|new`.
#pragma once

#include <string>

class PS2Runtime;

namespace gtasa::coopprofile
{
    void install(PS2Runtime &runtime); // main thread, after trainer::install

    bool exists();
    std::string summary(); // one line for the menu: "$1,250, 4 weapons, buff"

    // net calls these: start applies the profile (or the starting character when there is none) and switches the card
    void beginSession(bool host, int startCharacter);
    void endSession(); // saves, puts the normal card and the single-player CJ (as he was before going online) back
    void newCharacter(); // keeps the old profile as profile-<time>.txt; the next session starts from a starting look again
}

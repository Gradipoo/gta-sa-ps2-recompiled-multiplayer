// [sa] Quick save, quick load and autosave (docs/SAVES.md "Quick saves and autosaves").
//
// A quick save is the game's own save: its save function (MC.NM) runs at a safe moment between two frames and what it writes to the
// memory card is taken here and kept as a file of our own (util/quicksave_file.h). Nothing in the game changes by it: the clock, the
// health and the wanted level that a house's save touches are changed by the menu around that function, not by it. A load is the
// game's own load (what the pause menu asks for), with the card's bytes coming from the file. Settings: save.auto, save.mission, save.before.
// SA_QUICKSAVE=0: off. Control command `quicksave`.
#pragma once

#include "ui/saves_page.h"
#include "util/quicksave_file.h"

#include <array>
#include <functional>
#include <string>
#include <vector>

class PS2Runtime;

namespace gtasa::quicksave
{
    using sa_util::quicksave::Info;
    using sa_util::quicksave::Kind;

    void registerSettings(); // main thread, before settings::load()
    void frame();            // main thread, once per host frame: the two keys
    void install(PS2Runtime &runtime);
    void cardOverlayLoaded(PS2Runtime &runtime, const char *name); // like mapsave's: after the overlay became the active one

    bool inUse(); // false: switched off
    // Any thread. The answer comes as a toast.
    void save();
    void saveTo(int slot); // 1..8: over the player's own save in it
    void load(const std::filesystem::path &file);
    void loadNewest(); // the newest quick save; asks for a second press first, as what was played since is lost

    ui::savespage::Host pageHost(); // what the shared Saves page (ui/saves_page.h) asks

    bool ownsKey(int key);     // the quick save or the quick load key: a mod script does not see it
    std::string saveKeyText(); // "F6", "" without a key or on a phone

    std::filesystem::path quickFolder(); // of the card in use
    std::vector<Info> quickSaves();      // newest first; kept until a file is added or removed
    std::array<Info, sa_util::quicksave::kSlots> slots(); // the player's own eight; an empty path: free. Looked up anew after lookAgain()
    void lookAgain();
    std::string whyNotNow();        // "" when a save can be made now (the last look of the game thread, an English sentence)
}

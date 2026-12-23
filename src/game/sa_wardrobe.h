// [sa] The trainer's Wardrobe (F5 > Player > Wardrobe): CJ's haircut, clothes and tattoos from anywhere, not only in a shop.
//
// The list of pieces per body part is read from the game's own price list (DATA/SHOPPING.DAT as the game reads it, mods
// included): texture name, GXT key of the name, model name, body part. The names shown are the game's own texts (the shops'
// signs). A piece is put on with the script commands the shops use, GIVE_PLAYER_CLOTHES (0784) with the keys of the texture
// and the model, then BUILD_PLAYER_MODEL (070D) builds CJ again. The game keeps the clothes in the player's CPedClothesDesc
// (player data + 4: 10 model keys at +0, 18 texture keys at +0x28), which is saved with the game as always.
// Control channel: `trainer wardrobe ...` (sa_wardrobe.cpp command()). SA_TRAINER_WARDROBE=0 removes the page.
#pragma once

#include "game/sa_trainer_world.h"

#include <functional>
#include <string>
#include <vector>

namespace gtasa::trainer::wardrobe
{
    // pages (the world module's Page entries kWardrobe ... map to these)
    enum Page { kHome = 0, kSlot, kTattoos, kOutfits };

    bool wardrobeEnabled();
    const char *wardrobePageTitle(int page, int arg);
    void buildWardrobePage(int page, int arg, std::vector<world::Row> &rows);
    void install(); // after the trainer's frame hook: the frame step that builds CJ again after a change
    // `trainer wardrobe ...`; false: not this verb
    bool command(const std::string &verb, const std::string &rest, const std::function<void(const std::string &)> &reply);
}

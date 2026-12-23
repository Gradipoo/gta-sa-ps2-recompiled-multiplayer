// What the launcher knows about San Andreas (core/game.h, which includes this file).
#pragma once

#include "disc/sa_disc_id.h"
#include "util/sa_game_info.h" // San Andreas' descriptor (core/game_info.h)

namespace core
{
    inline constexpr Title kTitles[] = {
        {gtasa::kGameInfo.id, "San Andreas", "sa", "GTA: San Andreas", "v1.03", gtasa::disc::kElfName, gtasa::disc::kElfSha1, gtasa::disc::kTitle,
         "san andreas", TR_NOOP("No San Andreas .iso found yet."), "Grand Theft Auto - San Andreas (USA).iso", "SA_ISO"}};
    inline constexpr Game kGame = {
        gtasa::kGameInfo.id, "GRAND THEFT AUTO", "GTA San Andreas Recompiled", "Grand Theft Auto", "F2", gtasa::kGameInfo.settingsFile,
        gtasa::kGameInfo.settingsFile, "SA_SKIP_MOVIES", nullptr, nullptr, true,
        // [sa fork] the Catalogue (upstream's one-click mod packs and its online list from upstream's website) is hidden at first, by the
        // person's choice (upstream merge, Dec 2026); true and the URL bring it back
        false, true, .modCatalogue = false, .cleoFilter = true, .catalogueUrl = nullptr,
        .achievementsHash = "fe8b1b6c64c24e7eaaef6de8af1aeb9e"}; // dataFolder / dataEnv null: its data is in the data home (src/util/sa_home.h), not a folder of the game's own
}

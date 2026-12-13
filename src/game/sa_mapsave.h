// [sa] Saves and map mods (docs/MODS_MAPS.md "Saves and map mods").
//
// A save names buildings by their place in the game's pool and spray tags by their number; both follow the order of the text IPL
// lines, so a map mod's own lines shifted them: the game hid other buildings than the save meant, and with one tag more or less it
// refused the save and started a new game. The mods layer marks the lines the disc does not have (sa_mapmods.h markSaveOrder);
// here their entities go behind the disc's. The tags' block is read with the save's own count (the game's loader writes its count
// into the buffer instead of reading the save's). What is written without mods is unchanged. SA_MAPSAVE=0: the old behaviour.
#pragma once

class PS2Runtime;

namespace gtasa::mapsave
{
    void install(PS2Runtime &runtime);
    void overlayLoaded(PS2Runtime &runtime, const char *name); // from the LoadOverlay hook, after the overlay became the active one
}

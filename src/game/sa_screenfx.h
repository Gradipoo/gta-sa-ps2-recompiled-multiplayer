// [sa] The game's glow and its rain grain as settings, and the CRT filter's (sa_screenfx.cpp, docs/SETTINGS.md "Glow", "Film grain",
// "Filters").
#pragma once

class PS2Runtime;

namespace gtasa::screenfx
{
    // F2 Graphics > Effects: graphics.glow (SA_GLOW), graphics.film_grain (SA_FILM_GRAIN)
    void registerSettings();
    // F2 Graphics > Filters: graphics.crt_filter (SA_CRT_FILTER), graphics.filter_strength (SA_FILTER_STRENGTH); drawn by render/crt.h
    void registerFilters();
    void setGlow(bool on); // any thread, live from the next frame
    void setGrain(bool on);
    // Wraps the two screen effect steps and adds the `screenfx` and `crt` control commands (main thread, once)
    void install(PS2Runtime &runtime);
}

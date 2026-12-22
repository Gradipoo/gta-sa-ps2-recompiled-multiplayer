// [sa] The script that is part of the game: the races of multiplayer. Its files are those of examples/mods/multiplayer-race, put into the
// program as text when it is built (CMakeLists.txt, race_data.cpp in the build folder). sa_lua.cpp runs it while this game is connected.
#pragma once

namespace gtasa::lua
{
    struct BuiltinFile
    {
        const char *name; // "race.lua", "mod.ini"
        const char *text;
    };
    extern const BuiltinFile kRaceFiles[]; // ends with a null name
}

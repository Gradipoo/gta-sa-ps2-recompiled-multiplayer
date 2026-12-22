// [sa] The multiplayer modes that are part of the game: the folders of modes/ (docs/MULTIPLAYER_MODES.md), put into the program as text when it is built
// (CMakeLists.txt, modes_data.cpp in the build folder), like the races (sa_lua_builtin.h). What a mode says about itself in its mod.ini, its number and
// its checksum: the same for a mode in the player's mods folder. Standard C++ only, no game code: tests/modes checks it alone. sa_lua.cpp runs them.
#pragma once

#include "game/sa_lua_builtin.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace gtasa::lua
{
    struct ModeFile
    {
        const char *mode; // the folder
        const char *name; // "main.lua", "mod.ini"
        const char *text;
    };
    extern const ModeFile kModeFiles[];   // ends with a null mode
    extern const BuiltinFile kLibFiles[]; // modes/lib, what require("lib/...") gives every script; names with "lib/"

    struct Mode
    {
        std::string folder, name, author, version, about, licence;
        int least = 2, most = 8; // players
        int32_t id = 0;          // of the folder's name: how the games of several players speak of a mode
        int32_t sum = 0;         // of its scripts without the translations: the same number means the same rules
    };
    using Files = std::vector<std::pair<std::string, std::string>>; // name, text

    int32_t modeId(const std::string &folder);
    int32_t modeSum(Files scripts);
    // false: not a mode (its mod.ini has no line such as "players=2-8")
    bool readMode(const std::string &folder, const std::string &ini, const Files &scripts, Mode &out);
    // A text of a mode in a language: from the mode's words_<language>.lua, else as it is. Reads only lines of the form  ["English"] = "Deutsch",
    std::string inWords(const std::string &words, const std::string &english);
    Files filesOf(const std::string &folder); // of a mode that is built in
    const std::vector<Mode> &builtinModes();
    const char *libFile(const std::string &name); // nullptr: there is none
}

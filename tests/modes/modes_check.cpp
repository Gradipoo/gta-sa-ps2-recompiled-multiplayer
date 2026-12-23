// src/game/sa_lua_modes.* without the game: mod.ini of a mode, its number and checksum (tools/mode_check.py makes the same), a text in a language.
// modes_check FOLDER: prints "id sum least most" of a mode's folder, for mode_check.py to compare.
#include "game/sa_lua_modes.h"
#include "util/file_io.h"
#include "util/u8path.h"

#include <cstdio>
#include <filesystem>

namespace gtasa::lua
{
    const ModeFile kModeFiles[] = {{"tag", "main.lua", "print(1)"}, {"tag", "mod.ini", "name=Tag\nplayers=2-4\n"}, {"broken", "mod.ini", "name=No players\n"}, {nullptr, nullptr, nullptr}};
    const BuiltinFile kLibFiles[] = {{"lib/mode.lua", "return {}"}, {nullptr, nullptr}};
}

using namespace gtasa::lua;

int main(int argc, char **argv)
{
    Mode m;
    if (argc == 2)
    {
        const std::filesystem::path dir = sa_util::pathOf(argv[1]);
        Files scripts;
        for (const auto &e : std::filesystem::recursive_directory_iterator(dir / "scripts"))
            if (e.path().extension() == ".lua")
                scripts.emplace_back(sa_util::u8Generic(e.path().lexically_relative(dir / "scripts")), sa_util::readFile(e.path()));
        if (!readMode(sa_util::u8(dir.filename()), sa_util::readFile(dir / "mod.ini"), scripts, m))
            return std::puts("not a mode"), 1;
        return std::printf("%d %d %d %d\n", m.id, m.sum, m.least, m.most), 0;
    }
    int failed = 0;
    const auto check = [&](bool ok, const char *what) {
        if (!ok)
            ++failed, std::printf("FAIL %s\n", what);
    };
    const Files one = {{"main.lua", "a\r\nb"}};
    check(readMode("My-Mode", "\xEF\xBB\xBF; a comment\nname = My mode \r\nauthor=Ann\r\nPlayers= 3 - 6\ndescription=x = y\nlicense=MIT\n[settings]\nname=no\n", one, m), "a mod.ini is read");
    check(m.name == "My mode" && m.author == "Ann" && m.least == 3 && m.most == 6 && m.about == "x = y" && m.licence == "MIT", "with everything in it");
    check(m.id == modeId("my-mode") && m.id != modeId("my-mode2"), "the number is the folder's, small or large letters");
    for (const char *bad : {"name=x\n", "players=1-4\n", "players=2-9\n", "players=5-3\n", "players=many\n", "[a]\nplayers=2-8\n", ""})
        check(!readMode("x", bad, one, m), bad);
    check(readMode("x", "players=2", one, m) && m.least == 2 && m.most == 2 && m.name == "x", "two players, and the folder is the name");
    check(modeSum(one) == modeSum({{"main.lua", "a\nb"}}), "the same file written on Windows");
    check(modeSum(one) == modeSum({{"words_de.lua", "x"}, {"readme.md", "y"}, {"main.lua", "a\nb"}}), "translations and other files do not count");
    check(modeSum(one) != modeSum({{"main.lua", "a\nc"}}) && modeSum(one) != modeSum({{"other.lua", "a\nb"}}), "the rules and the names of the files do");
    check(modeSum({{"a.lua", "1"}, {"b.lua", "2"}}) == modeSum({{"b.lua", "2"}, {"a.lua", "1"}}), "in any order");
    const std::string words = "return {\n  [\"Tag\"] = \"Fangen\",\n  [\"Say \\\"hi\\\"\"] = \"Sag \\\"hallo\\\"\",\n  [\"Empty\"] = \"\",\n";
    check(inWords(words, "Tag") == "Fangen" && inWords(words, "Say \"hi\"") == "Sag \"hallo\"", "a translation");
    check(inWords(words, "Nothing") == "Nothing" && inWords(words, "Empty") == "Empty" && inWords("", "Tag") == "Tag" && inWords("[\"Tag", "Tag") == "Tag" && inWords("[\"Tag\"]", "Tag") == "Tag", "without one: English");
    check(builtinModes().size() == 1 && builtinModes()[0].folder == "tag" && filesOf("tag").size() == 2, "the modes in the program, without one that has no players");
    check(libFile("lib/mode.lua") && !libFile("mode.lua") && !libFile("lib/none.lua"), "what they share");
    return std::printf("%s\n", failed ? "FAILED" : "ok   the program reads modes"), failed ? 1 : 0;
}

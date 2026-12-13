// The game's own .7z / .rar / .zip reader (src/game/sa_modmgr_archive.cpp, libarchive) as a command line, for
// tools/mods_space_check.py: archive_cli ARCHIVE FOLDER   prints "ok" or the reason (exit 0 / 1; 77: no libarchive here).
#include "game/sa_modmgr_archive.h"

#include <cstdio>

int main(int argc, char **argv)
{
    if (argc != 3)
        return 2;
    namespace archive = gtasa::modmgr::archive;
    std::string why;
    if (!archive::available(why))
    {
        std::printf("%s\n", why.c_str());
        return 77;
    }
    std::vector<std::string> notes;
    const std::string error = archive::extract(argv[1], argv[2], archive::Limits{}, notes);
    std::printf("%s\n", error.empty() ? "ok" : error.c_str());
    return error.empty() ? 0 : 1;
}

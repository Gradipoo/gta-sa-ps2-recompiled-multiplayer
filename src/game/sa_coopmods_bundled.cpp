// [sa] The co-op mod folders the game ships: see sa_coopmods_bundled.h.
#include "game/sa_coopmods_bundled.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <system_error>

namespace gtasa::coopmods
{
    namespace
    {
        struct Bundled
        {
            const char *folder;
            const char *modIni;
        };
        const Bundled kBundled[] = {
#include "game/sa_coopmods_bundled.inc"
        };

        std::string lower(std::string s)
        {
            for (char &c : s)
                c = (char)std::tolower((unsigned char)c);
            return s;
        }
        // a file or folder of that name in `dir`, whatever its letter case (a folder copied by hand as "Wingman" counts)
        bool hasEntry(const std::filesystem::path &dir, const std::string &name)
        {
            std::error_code ec;
            if (std::filesystem::exists(dir / name, ec))
                return true;
            const std::string want = lower(name);
            for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
                if (lower(it->path().filename().string()) == want)
                    return true;
            return false;
        }
    }

    std::vector<std::string> seedModFolders(const std::filesystem::path &modsRoot)
    {
        std::vector<std::string> wrote;
        if (const char *e = std::getenv("SA_COOPMODS_SEED"); (e && !std::strcmp(e, "0")) || modsRoot.empty())
            return wrote;
        std::error_code ec;
        std::filesystem::create_directories(modsRoot, ec);
        if (!std::filesystem::is_directory(modsRoot, ec))
            return wrote;
        for (const Bundled &b : kBundled)
        {
            if (hasEntry(modsRoot, b.folder))
                continue;
            const std::filesystem::path dir = modsRoot / b.folder, tmp = dir / "mod.ini.tmp";
            if (!std::filesystem::create_directory(dir, ec) || ec)
            {
                std::fprintf(stderr, "[sa-coopmods] could not create %s: %s\n", dir.string().c_str(), ec.message().c_str());
                continue;
            }
            bool ok = false;
            {
                std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
                ok = f && f.write(b.modIni, (std::streamsize)std::strlen(b.modIni)) && f.flush();
            }
            if (ok)
                std::filesystem::rename(tmp, dir / "mod.ini", ec), ok = !ec;
            if (!ok)
            {
                std::filesystem::remove_all(dir, ec); // no half folder: tried again at the next start
                std::fprintf(stderr, "[sa-coopmods] could not write %s/mod.ini\n", dir.string().c_str());
                continue;
            }
            std::fprintf(stderr, "[sa-coopmods] put the %s mod folder into %s (Enabled off)\n", b.folder, modsRoot.string().c_str());
            wrote.push_back(b.folder);
        }
        return wrote;
    }
}

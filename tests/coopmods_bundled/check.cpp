// [sa] The co-op mod folders the game ships: headless check of src/game/sa_coopmods_bundled.cpp. python3 tools/coopmods_bundled_check.py
// (argv[1]: the repository root, for examples/mods)
#include "game/sa_coopmods_bundled.cpp"

#include <algorithm>
#include <sstream>

namespace fs = std::filesystem;
static int g_fail = 0;
static void check(bool ok, const std::string &what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    g_fail += ok ? 0 : 1;
}
static std::string readAll(const fs::path &p)
{
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    std::string t = s.str();
    t.erase(std::remove(t.begin(), t.end(), '\r'), t.end());
    return t;
}

int main(int argc, char **argv)
{
    if (argc < 2)
        return std::printf("usage: check <repository root>\n"), 2;
    const fs::path root = argv[1];
    const fs::path tmp = fs::temp_directory_path() / ("sa_coopmods_bundled_" + std::to_string((long)std::rand()));
    fs::remove_all(tmp);
    const fs::path mods = tmp / "mods"; // not there yet: made

    std::vector<std::string> w = gtasa::coopmods::seedModFolders(mods);
    check(w == std::vector<std::string>{"trash-talk", "wingman", "open-map"}, "an empty (missing) mods folder gets trash-talk, wingman and open-map");
    for (const char *m : {"trash-talk", "wingman", "open-map"})
    {
        const std::string got = readAll(mods / m / "mod.ini"), want = readAll(root / "examples" / "mods" / m / "mod.ini");
        check(!want.empty() && got == want, std::string(m) + "/mod.ini is examples/mods/" + m + "/mod.ini");
        check(got.find("enabled.default = off") != std::string::npos, std::string(m) + ": Enabled is off by default");
        check(!fs::exists(mods / m / "mod.ini.tmp"), std::string(m) + ": no temporary file left");
    }

    // a folder already there is never touched (the person's settings, an older copy)
    { std::ofstream(mods / "wingman" / "mod.ini", std::ios::binary | std::ios::trunc) << "name=Mine\n"; }
    { std::ofstream(mods / "wingman" / "settings.ini", std::ios::binary) << "enabled=on\n"; }
    fs::remove_all(mods / "trash-talk");
    w = gtasa::coopmods::seedModFolders(mods);
    check(w == std::vector<std::string>{"trash-talk"}, "a second start writes only the missing folder");
    check(readAll(mods / "wingman" / "mod.ini") == "name=Mine\n", "an existing wingman/mod.ini is left alone");
    check(readAll(mods / "wingman" / "settings.ini") == "enabled=on\n", "its settings.ini is left alone");

    // another letter case counts as there
    fs::remove_all(mods / "trash-talk");
    fs::create_directories(mods / "Trash-Talk");
    w = gtasa::coopmods::seedModFolders(mods);
    check(w.empty(), "a folder named Trash-Talk counts as installed");

    // SA_COOPMODS_SEED=0: nothing
    fs::remove_all(mods);
#ifdef _WIN32
    _putenv_s("SA_COOPMODS_SEED", "0");
#else
    setenv("SA_COOPMODS_SEED", "0", 1);
#endif
    w = gtasa::coopmods::seedModFolders(mods);
    check(w.empty() && !fs::exists(mods), "SA_COOPMODS_SEED=0 writes nothing");

    fs::remove_all(tmp);
    std::printf(g_fail ? "%d failed\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}

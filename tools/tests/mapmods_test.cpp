// Command line check of the map-mod id remap on real files:
//   mapmods_test <disc data dir> <mod ide> <mod ipl> [out prefix]
// Build: clang++ -std=c++17 -o mapmods_test tools/tests/mapmods_test.cpp src/game/sa_mapmods.cpp
#include "../../src/game/sa_mapmods.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;

static std::vector<uint8_t> rd(const fs::path &p)
{
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

// no arguments: a section line with a comment behind it ("inst // built by ...") is a section: the mod's ids become the PS2's
static int sectionComment(const char *inst, const char *end, const char *what)
{
    auto b = [](const char *s) { return std::vector<uint8_t>(s, s + std::strlen(s)); };
    gtasa::mapmods::Remapper r;
    r.addDiscIde(b("objs\n12742, cs_landbit, cs_town, 200, 0\n700, tree, trees, 200, 0\nend\n"));
    const auto ide = b("objs // new things\n12742, carspaces, road, 120, 4 // paint\nend\n");
    r.addModIde("m", ide);
    r.assign(15080, [](const std::string &, const std::string &) { return false; }); // no model: its placements are left out
    const std::string src = std::string(inst) + "\n12742, carspaces, 0, 1, 2, 3, 0, 0, 0, 1, -1 //here\n"
                            "615, tree, 0, 4, 5, 6, 0, 0, 0, 1, -1\n" + end + "\n";
    const auto out = r.rewriteIpl("m", b(src.c_str()));
    const std::string text(out.begin(), out.end());
    const bool ok = text.find("carspaces") == std::string::npos && text.find("700, tree") != std::string::npos && r.rewriteIde("m", ide).size() < ide.size();
    std::printf("%s: %s\n%s", what, ok ? "ok" : "FAILED", ok ? "" : text.c_str());
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc == 1)
        return sectionComment("inst // Built by somebody, and friends", "end", "section with a comment") |
               sectionComment("inst,,,,,,,,,,", "end,,,,", "section lines with trailing commas");
    if (argc < 4)
        return 2;
    gtasa::mapmods::Remapper r;
    for (auto &e : fs::recursive_directory_iterator(argv[1]))
        if (e.path().extension() == ".IDE" && e.path().filename() != "VEHICLES.IDE" && e.path().filename() != "PEDS.IDE")
            r.addDiscIde(rd(e.path()));
    r.addModIde("m", rd(argv[2]));
    r.assign(15080, nullptr);
    auto ide = r.rewriteIde("m", rd(argv[2]));
    auto ipl = r.rewriteIpl("m", rd(argv[3]));
    std::printf("ide lines %zu changed %zu dropped %zu | ipl lines %zu changed %zu dropped %zu | new %zu\n", r.ideLines, r.ideChanged,
                r.ideDropped, r.iplLines, r.iplChanged, r.iplPlaceholder, r.newModels().size());
    for (auto &n : r.notes)
        std::printf("%s\n", n.c_str());
    if (argc > 4)
    {
        std::ofstream(std::string(argv[4]) + ".ide", std::ios::binary).write(reinterpret_cast<char *>(ide.data()), static_cast<std::streamsize>(ide.size()));
        std::ofstream(std::string(argv[4]) + ".ipl", std::ios::binary).write(reinterpret_cast<char *>(ipl.data()), static_cast<std::streamsize>(ipl.size()));
    }
    return 0;
}

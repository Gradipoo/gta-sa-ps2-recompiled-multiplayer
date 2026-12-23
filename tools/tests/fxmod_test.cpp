// Unit test for src/game/sa_fxmod.h (effects of mods: the effects list merge and console textures made from pictures).
// Without arguments: a made-up effects project and texture dictionary. With `EFFECTS.FXP EFFECTS.TXD` of an own disc (never
// copied into the repository) it also merges into the real list and checks that a made 32 x 32 texture carries the same
// raster header and GIF headers as the disc's own 32-bit texture of that size (fireball6), byte for byte.
// Built by tools/fxmod_check.py. Exit code 1 on any failure.
#include "game/sa_fxmod.h"
#include "util/file_io.h" // readBytes

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace platform // the game's inflate lives in the SDL layer; not needed here
{
    bool inflate(const uint8_t *, size_t, bool, size_t, std::vector<uint8_t> &) { return false; } // dup-ok: a link stand-in of a test
}

namespace
{
    int g_fail = 0;
    void check(bool ok, const char *what)
    {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        g_fail += ok ? 0 : 1;
    }
    const char *kSys = "FX_SYSTEM_DATA:\r\n109\r\n\r\nFILENAME: x/%s.fxs\r\nNAME: %s\r\nLENGTH: 1.000\r\nNUM_PRIMS: 1\r\n"
                       "FX_PRIM_BASE_DATA:\r\nNAME: p\r\nTEXTURE: %s\r\nTEXTURE2: NULL\r\nTEXTURE3: NULL\r\nTEXTURE4: NULL\r\nTXDNAME: NOTXDSET\r\n\r\n";
    std::string sys(const char *name, const char *tex)
    {
        char b[1024];
        std::snprintf(b, sizeof b, kSys, name, name, tex);
        return b;
    }
}

int main(int argc, char **argv)
{
    using namespace sa::fxmod;
    // the list
    const std::string disc = "FX_PROJECT_DATA:\r\n\r\n" + sys("prt_blood", "sphere") + sys("water", "wjet2") + "FX_PROJECT_DATA_END:\r\n";
    std::string mod = sys("snowfxI", "flake2");
    for (char &c : mod) // a mod file written with LF only
        if (c == '\r')
            c = ' ';
    const std::vector<System> add = systemsOf(mod), add2 = systemsOf(sys("prt_blood", "blood2"));
    check(add.size() == 1 && add[0].name == "snowfxI", "an .fxs holds one system, its name");
    check(texturesOf(add[0]) == std::vector<std::string>{"flake2"}, "its textures (NULL left out)");
    std::string out;
    std::vector<std::string> replaced;
    std::vector<System> both = add;
    both.push_back(add2[0]);
    check(mergeProject(disc, both, out, replaced), "merge");
    const std::vector<System> all = systemsOf(out);
    check(all.size() == 3 && all[0].name == "prt_blood" && all[1].name == "water" && all[2].name == "snowfxI", "order: the disc's, then the new one");
    check(replaced.size() == 1 && texturesOf(all[0]) == std::vector<std::string>{"blood2"}, "a system of a disc name replaces it in place");
    check(out.rfind("FX_PROJECT_DATA_END:\r\n") == out.size() - 22 && out.find("NOTXDSET\r\n\r\nFX_SYSTEM_DATA:") != std::string::npos,
          "blocks end in one empty line, the end mark stays last");
    check(!mergeProject("garbage", add, out, replaced), "not a project");

    // a texture
    core::rw::teximage::Image img;
    img.width = img.height = 300;
    img.rgba.assign(300 * 300, 0xFF00FF00u);
    NewTexture t = fromImage("Flake2", img);
    check(t.width == 128 && t.height == 128 && t.name == "flake2" && t.rgba.size() == 128u * 128u, "a 300 picture becomes 128 x 128");
    std::vector<uint8_t> txd;
    if (argc > 2)
        txd = sa_util::readBytes(argv[2]);
    else // a dictionary with no texture
    {
        const uint32_t v = 0x1803FFFFu;
        auto p32 = [&](uint32_t x) { for (int i = 0; i < 4; ++i) txd.push_back(static_cast<uint8_t>(x >> (8 * i))); };
        p32(0x16), p32(16 + 12), p32(v), p32(1), p32(4), p32(v), p32(0x00060000u), p32(3), p32(0), p32(v);
    }
    std::vector<core::rw::teximage::Ps2Texture> before, after;
    core::rw::teximage::listPs2Txd(txd.data(), txd.size(), before);
    std::string err;
    check(addTextures(txd, {t}, err), "add a texture to the dictionary");
    check(core::rw::teximage::listPs2Txd(txd.data(), txd.size(), after) && after.size() == before.size() + 1 && after.back().name == "flake2" &&
              after.back().width == 128 && after.back().psm == 0 && after.back().pixelBytes == 128u * 128u * 4u,
          "the dictionary walker finds it: 128 x 128, PSMCT32, its pixels");
    check(txd[after.back().pixelOffset + 3] == 128, "alpha 255 is the console's 128");
    {
        std::set<std::string> names;
        check(dictionaryTextures(txd, names) && names.count("flake2"), "textureNames");
    }
    if (argc > 2) // the disc's own 32-bit 32 x 32 texture against a made one
    {
        const std::vector<uint8_t> d = sa_util::readBytes(argv[2]);
        const std::string key = "fireball6";
        size_t at = 0;
        for (size_t i = 0; i + key.size() < d.size(); ++i)
            if (std::memcmp(d.data() + i, key.c_str(), key.size() + 1) == 0)
            {
                at = i;
                break;
            }
        check(at > 0, "fireball6 found");
        NewTexture f;
        f.name = "fireball6";
        f.mask = "fireball6m";
        f.width = f.height = 32;
        f.rgba.assign(32 * 32, 0);
        const std::vector<uint8_t> mine = ps2Texture(f, 0x1803FFFFu);
        // the disc's texture native starts 12 + 20 + 12 bytes before its name (chunk, struct 8, string chunk header)
        const size_t start = at - 44;
        bool same = start + mine.size() <= d.size();
        size_t firstDiff = 0;
        const size_t pixelsAt = 44 + 24 + 12 + 12 + 64 + 12 + 80; // header chunks, raster header, data chunk, GIF headers
        for (size_t i = 0; same && i < mine.size(); ++i)
        {
            const bool pixel = i >= pixelsAt && i < pixelsAt + 4096;
            if (!pixel && mine[i] != d[start + i])
            {
                same = false;
                firstDiff = i;
            }
        }
        if (!same)
            std::printf("     first difference at byte %zu of the texture\n", firstDiff);
        check(same, "a made 32 x 32 texture = the disc's fireball6 but for the pixels");
        const std::vector<uint8_t> fxp = sa_util::readBytes(argv[1]);
        const std::string ptxt(fxp.begin(), fxp.end());
        const size_t n = systemsOf(ptxt).size();
        check(n > 50, "the disc's list has its systems");
        check(mergeProject(ptxt, add, out, replaced) && systemsOf(out).size() == n + 1 && out.size() > ptxt.size(), "merge into the disc's list");
    }
    std::printf("%s\n", g_fail ? "FAILED" : "all passed");
    return g_fail ? 1 : 0;
}

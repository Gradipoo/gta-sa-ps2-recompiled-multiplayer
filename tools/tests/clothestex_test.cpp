// Unit test for src/game/sa_clothestex.cpp (CJ's clothes from a PC player.img). Standalone, all inputs made here (no game
// data): a console dictionary with GIF headers in a VER2 archive on a fake disc, patched with synthetic PC textures.
//   clang++ -std=c++20 -O1 -I src -I third_party/PS2Recomp/ps2xRuntime/include tools/tests/clothestex_test.cpp \
//       src/game/sa_clothestex.cpp src/core/rw/teximage.cpp src/core/rw/rwpc.cpp -o <out>/clothestex_test
// Exit code 1 on any failure.
#include "game/sa_clothestex.h"
#include "core/rw/teximage.h"
#include "platform/platform.h"
#include "util/bytes.h" // putLe16 / putLe32 / putLe64

#include <cstdio>
#include <cstdlib>
#include <cstring>

// the game's inflate lives in the SDL platform layer: no PNG is read here
namespace platform
{
    // dup-ok: link stub of platform::inflate for this test (it reads no PNG)
    bool inflate(const uint8_t *, size_t, bool, size_t, std::vector<uint8_t> &) { return false; }
}

static int g_fail = 0;
#define CHECK(c, ...) do { if (!(c)) { ++g_fail; std::printf("  FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

using Bytes = std::vector<uint8_t>;
using sa_util::putLe16;
using sa_util::putLe32;
using sa_util::putLe64;

// dup-ok: a test's own chunk writer; uvdict_test.cpp, another program, has the like
static Bytes rwChunk(uint32_t type, const Bytes &body)
{
    Bytes c;
    putLe32(c, type);
    putLe32(c, uint32_t(body.size()));
    putLe32(c, 0x1803FFFFu);
    c.insert(c.end(), body.begin(), body.end());
    return c;
}
static void addBytes(Bytes &a, const Bytes &b) { a.insert(a.end(), b.begin(), b.end()); }
static Bytes chunkText(const char *s)
{
    Bytes b(s, s + std::strlen(s) + 1);
    b.resize((b.size() + 3) & ~size_t(3));
    return b;
}
// a GIF upload: tag, TRXPOS / TRXREG / TRXDIR, image tag, payload
static void upload(Bytes &out, uint32_t rw, uint32_t rh, uint8_t fill)
{
    putLe64(out, 3ull | (1ull << 60));
    putLe64(out, 0x0E);
    putLe64(out, 0), putLe64(out, 0x51);
    putLe64(out, uint64_t(rw) | (uint64_t(rh) << 32)), putLe64(out, 0x52);
    putLe64(out, 0), putLe64(out, 0x53);
    const uint32_t bytes = rw * rh * 4;
    putLe64(out, uint64_t(bytes / 16) | (2ull << 58));
    putLe64(out, 0);
    out.insert(out.end(), bytes, fill);
}

struct Tex
{
    const char *name;
    uint32_t w, h, levels;
};
static Bytes ps2Txd(const std::vector<Tex> &texs)
{
    Bytes info;
    putLe16(info, uint16_t(texs.size())), putLe16(info, 0);
    Bytes dict = rwChunk(1, info);
    for (const Tex &t : texs)
    {
        Bytes pixels, pal;
        for (uint32_t l = 0; l < t.levels; ++l)
        {
            const uint32_t w = std::max(16u, t.w >> l), h = std::max(8u, t.h >> l);
            upload(pixels, w / 2, h / 2, 0xEE);
        }
        upload(pal, 16, 16, 0xEE);
        Bytes head;
        putLe32(head, t.w), putLe32(head, t.h), putLe32(head, 8), putLe32(head, 0x22504);
        putLe64(head, uint64_t(0x13) << 20);
        head.resize(48);
        putLe32(head, uint32_t(pixels.size())), putLe32(head, uint32_t(pal.size()));
        head.resize(64);
        Bytes data = pixels;
        addBytes(data, pal);
        Bytes raster = rwChunk(1, head);
        addBytes(raster, rwChunk(1, data));
        Bytes platform;
        putLe32(platform, 0x00325350u), putLe32(platform, 0x1106);
        Bytes native = rwChunk(1, platform);
        addBytes(native, rwChunk(2, chunkText(t.name)));
        addBytes(native, rwChunk(2, chunkText("")));
        addBytes(native, rwChunk(1, raster));
        addBytes(dict, rwChunk(0x15, native));
    }
    return rwChunk(0x16, dict);
}

// texel (x, y) of a level as the game would see it: unswizzled, through the CSM1 palette
static uint32_t texel(const Bytes &d, const core::rw::teximage::Ps2Texture &t, size_t levelOffset, uint32_t bufW, uint32_t x, uint32_t y)
{
    const uint32_t i = d[levelOffset + sa::clothes::swizzle8(x, y, bufW)];
    const uint32_t slot = (i & ~0x18u) | ((i & 0x08u) << 1) | ((i & 0x10u) >> 1);
    uint32_t c;
    std::memcpy(&c, &d[t.clutOffset + slot * 4], 4);
    return c;
}

static core::rw::pc::Texture pcTex(const char *name, uint32_t w, uint32_t h, uint32_t (*f)(uint32_t, uint32_t))
{
    core::rw::pc::Texture t;
    t.name = name, t.width = w, t.height = h;
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x)
            t.rgba.push_back(f(x, y));
    return t;
}
static uint32_t quarters(uint32_t x, uint32_t y) // four colours, one of them see-through
{
    static const uint32_t c[4] = {0xFF0000FFu, 0xFF00FF00u, 0xFFFF0000u, 0x00000000u};
    return c[(x >= 32) + 2 * (y >= 32)];
}
static uint32_t manyColours(uint32_t x, uint32_t y) { return 0xFF000000u | (x * 4) | ((y * 4) << 8); } // 4096 colours

class FakeDisc : public IPS2DiscImage
{
public:
    Bytes data; // the whole disc: the archive at sector 2
    bool findFile(std::string_view p, uint32_t &lsn, uint32_t &size, bool &dir) const override
    {
        lsn = 2, size = uint32_t(data.size() - 4096), dir = false;
        return p == "MODELS/PLAYER.IMG";
    }
    bool readBytes(uint64_t o, size_t n, void *dst) const override
    {
        if (o + n > data.size())
            return false;
        std::memcpy(dst, data.data() + o, n);
        return true;
    }
    uint32_t totalSectors() const override { return uint32_t(data.size() / 2048); }
    bool listDirectory(std::string_view, std::vector<DirEntry> &) const override { return false; }
};

int main()
{
    using namespace sa::clothes;
    { // the swizzle is a permutation of the buffer
        for (uint32_t w : {16u, 64u, 128u, 256u})
            for (uint32_t h : {8u, 32u, 64u})
            {
                std::vector<uint8_t> seen(size_t(w) * h, 0);
                bool ok = true;
                for (uint32_t y = 0; y < h; ++y)
                    for (uint32_t x = 0; x < w; ++x)
                    {
                        const size_t i = swizzle8(x, y, w);
                        ok = ok && i < seen.size() && !seen[i]++;
                    }
                CHECK(ok, "swizzle %ux%u", w, h);
            }
    }
    std::vector<std::string> notes;
    { // one texture, another name on the PC side, a mip level, four colours
        Bytes d = ps2Txd({{"shirt", 32, 32, 2}});
        const Bytes before = d;
        CHECK(patchPs2Txd(d, {pcTex("othername", 64, 64, quarters)}, notes) == 1 && notes.empty(), "patched");
        CHECK(d.size() == before.size() && d != before, "same size, new content");
        std::vector<core::rw::teximage::Ps2Texture> l;
        CHECK(core::rw::teximage::listPs2Txd(d.data(), d.size(), l) && l.size() == 1, "still a dictionary");
        const size_t level0 = l[0].pixelOffset, level1 = level0 + l[0].pixelBytes + 80;
        CHECK(texel(d, l[0], level0, 32, 3, 3) == 0x800000FFu, "red, alpha 128: %08x", texel(d, l[0], level0, 32, 3, 3));
        CHECK(texel(d, l[0], level0, 32, 20, 3) == 0x8000FF00u, "green");
        CHECK(texel(d, l[0], level0, 32, 3, 20) == 0x80FF0000u, "blue");
        CHECK(texel(d, l[0], level0, 32, 31, 31) == 0u, "see-through");
        CHECK(texel(d, l[0], level1, 16, 12, 2) == 0x8000FF00u, "mip level");
    }
    { // more colours than the palette holds: close to the original
        Bytes d = ps2Txd({{"shirt", 64, 64, 1}});
        CHECK(patchPs2Txd(d, {pcTex("shirt", 64, 64, manyColours)}, notes) == 1, "manyColours patched");
        std::vector<core::rw::teximage::Ps2Texture> l;
        core::rw::teximage::listPs2Txd(d.data(), d.size(), l);
        int worst = 0;
        for (uint32_t y = 0; y < 64; ++y)
            for (uint32_t x = 0; x < 64; ++x)
            {
                const uint32_t c = texel(d, l[0], l[0].pixelOffset, 64, x, y);
                worst = std::max({worst, std::abs(int(c & 255) - int(x * 4)), std::abs(int((c >> 8) & 255) - int(y * 4))});
            }
        CHECK(worst <= 16, "quantization error %d", worst);
    }
    { // two textures: by name only; what has no PC picture keeps the disc's and is reported
        Bytes d = ps2Txd({{"torso", 64, 64, 1}, {"torso_fat", 64, 64, 1}});
        const Bytes before = d;
        notes.clear();
        CHECK(patchPs2Txd(d, {pcTex("else", 8, 8, quarters)}, notes) == 0 && notes.size() == 2 && d == before, "no names match");
        notes.clear();
        CHECK(patchPs2Txd(d, {pcTex("torso_fat", 8, 8, quarters)}, notes) == 1 && notes.size() == 1 && d != before, "by name");
        Bytes junk(64, 7);
        notes.clear();
        CHECK(patchPs2Txd(junk, {pcTex("torso", 8, 8, quarters)}, notes) == 0 && junk == Bytes(64, 7), "not a dictionary");
    }
    { // the disc overlay: only the archive's patched entry changes, whatever the read's boundaries; a new generation asks again
        const Bytes txd = ps2Txd({{"shirt", 64, 64, 1}});
        const uint32_t sectors = uint32_t((txd.size() + 2047) / 2048);
        FakeDisc disc;
        disc.data.assign(2 * 2048, 0x11);
        Bytes img = {'V', 'E', 'R', '2'};
        putLe32(img, 2);
        const char *names[2] = {"Shirt.txd", "keep.txd"};
        for (uint32_t i = 0; i < 2; ++i)
        {
            putLe32(img, 1 + i * sectors), putLe16(img, uint16_t(sectors)), putLe16(img, 0);
            Bytes n(24, 0);
            std::memcpy(n.data(), names[i], std::strlen(names[i]));
            addBytes(img, n);
        }
        img.resize(2048);
        for (int i = 0; i < 2; ++i)
        {
            Bytes e = txd;
            e.resize(sectors * 2048);
            addBytes(img, e);
        }
        addBytes(disc.data, img);
        disc.data.resize(disc.data.size() + 4096, 0x22);

        uint64_t gen = 1;
        int calls = 0;
        bool on = true;
        OverlayDisc over(disc, "MODELS/PLAYER.IMG", [&] { return gen; }, [&](const std::string &name, Bytes &b) {
            ++calls;
            std::vector<std::string> n;
            return on && name == "shirt.txd" && patchPs2Txd(b, {pcTex("shirt", 64, 64, quarters)}, n) == 1;
        });
        CHECK(over.entries().size() == 2 && over.entries()[0].name == "shirt.txd", "directory");
        Bytes whole(disc.data.size());
        CHECK(over.readBytes(0, whole.size(), whole.data()), "read");
        const size_t lo = 3 * 2048, hi = lo + sectors * 2048;
        CHECK(!std::memcmp(whole.data(), disc.data.data(), lo) && !std::memcmp(&whole[hi], &disc.data[hi], whole.size() - hi), "outside untouched");
        CHECK(std::memcmp(&whole[lo], &disc.data[lo], hi - lo) != 0, "entry patched");
        Bytes pieces(whole.size());
        for (size_t o = 0; o < pieces.size(); o += 1000)
            over.readBytes(o, std::min<size_t>(1000, pieces.size() - o), &pieces[o]);
        CHECK(pieces == whole && calls == 2, "pieces and cache (%d calls)", calls);
        gen = 2, on = false;
        CHECK(over.readBytes(0, whole.size(), whole.data()) && whole == disc.data, "new generation: the disc again");
        OverlayDisc none(disc, "MODELS/OTHER.IMG", [] { return 1ull; }, [](const std::string &, Bytes &) { return true; });
        CHECK(none.entries().empty() && none.readBytes(0, whole.size(), whole.data()) && whole == disc.data, "no archive");
    }
    std::printf(g_fail ? "clothestex_test: %d FAILED\n" : "clothestex_test: ok\n", g_fail);
    return g_fail ? 1 : 0;
}

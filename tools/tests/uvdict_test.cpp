// [sa] Unit test: model files that begin with a UV animation dictionary (chunk 0x2B, moving textures) are read like any other.
// Synthetic files made here: one triangle, no mod or game content. Run: python3 tools/uvdict_check.py
#include "game/sa_carlogic.h"
#include "game/sa_mod_formats.h"
#include "core/rw/rwpc.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{
    using Bytes = std::vector<uint8_t>;
    int g_checks = 0, g_fails = 0;
    void check(bool ok, const std::string &what)
    {
        ++g_checks;
        if (!ok)
            ++g_fails;
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    }
    void leWord(Bytes &b, uint32_t v)
    {
        for (int i = 0; i < 4; ++i)
            b.push_back(static_cast<uint8_t>(v >> (8 * i)));
    }
    void leFloat(Bytes &b, float f)
    {
        uint32_t v;
        std::memcpy(&v, &f, 4);
        leWord(b, v);
    }
    // dup-ok: a test's own chunk writer; clothestex_test.cpp, another program, has the like
    Bytes rwChunk(uint32_t type, const Bytes &body)
    {
        Bytes b;
        leWord(b, type);
        leWord(b, static_cast<uint32_t>(body.size()));
        leWord(b, 0x1803FFFFu);
        b.insert(b.end(), body.begin(), body.end());
        return b;
    }
    Bytes ints(std::initializer_list<uint32_t> v)
    {
        Bytes b;
        for (uint32_t x : v)
            leWord(b, x);
        return b;
    }
    Bytes glueAll(std::initializer_list<Bytes> parts)
    {
        Bytes b;
        for (const Bytes &p : parts)
            b.insert(b.end(), p.begin(), p.end());
        return b;
    }
    // a material whose plug-ins name a UV animation, as the files with a dictionary have them (effect 5, plug-in 0x135)
    Bytes animatedMaterial()
    {
        Bytes names(32, 0);
        std::memcpy(names.data(), "moving", 6);
        const Bytes uv = rwChunk(0x135, rwChunk(0x1, glueAll({ints({1}), names})));
        const Bytes fx = rwChunk(0x120, ints({5, 5, 0}));
        return rwChunk(0x7, glueAll({rwChunk(0x1, ints({0, 0xFFFFFFFFu, 0, 0, 0x3F800000u, 0x3F800000u, 0x3F800000u})), rwChunk(0x3, glueAll({fx, uv}))}));
    }
    Bytes clump(uint32_t nativeFlag)
    {
        Bytes frames = ints({1});
        for (float f : {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f})
            leFloat(frames, f);
        leWord(frames, 0xFFFFFFFFu);
        leWord(frames, 0);
        Bytes geo = ints({0x2u | nativeFlag, 1, 3, 1});
        if (!nativeFlag)
        {
            const Bytes tri = ints({1u | (0u << 16), 0u | (2u << 16)}); // vertex 2 and 1, material and vertex 3
            geo.insert(geo.end(), tri.begin(), tri.end());
        }
        for (float f : {0.f, 0.f, 0.f, 2.f})
            leFloat(geo, f);
        leWord(geo, nativeFlag ? 0 : 1);
        leWord(geo, 0);
        if (!nativeFlag)
            for (float f : {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f})
                leFloat(geo, f);
        const Bytes materials = rwChunk(0x8, glueAll({rwChunk(0x1, ints({1, 0xFFFFFFFFu})), animatedMaterial()}));
        const Bytes geometry = rwChunk(0xF, glueAll({rwChunk(0x1, geo), materials, rwChunk(0x3, {})}));
        return rwChunk(0x10, glueAll({rwChunk(0x1, ints({1, 0, 0})), rwChunk(0xE, glueAll({rwChunk(0x1, frames), rwChunk(0x3, {})})),
                                 rwChunk(0x1A, glueAll({rwChunk(0x1, ints({1})), geometry})), rwChunk(0x14, glueAll({rwChunk(0x1, ints({0, 0, 5, 0})), rwChunk(0x3, {})}))}));
    }
}

int main()
{
    using namespace gtasa::mods;
    const Bytes dict = rwChunk(0x2B, glueAll({rwChunk(0x1, ints({1})), rwChunk(0x1B, Bytes(120, 0))}));
    const Bytes pc = clump(0), ps2 = clump(0x01000000u), pcUv = glueAll({dict, pc, Bytes(64, 0)}), ps2Uv = glueAll({dict, ps2});

    const auto start = [](const Bytes &b) { return core::rw::pc::clumpStart(b.data(), b.size()); };
    check(start(pc) == 0 && start(pcUv) == dict.size(), "the clump is found at 0 / behind the dictionary");
    check(start(dict) == dict.size(), "a dictionary alone has no clump");
    Bytes wild = pcUv;
    wild[4] = wild[5] = wild[6] = wild[7] = 0xFF;
    check(start(wild) == wild.size(), "a dictionary that claims more bytes than the file has is refused");

    for (const Bytes *b : {&pc, &pcUv})
    {
        core::rw::pc::Clump c;
        std::string err;
        const bool ok = core::rw::pc::parseDff(b->data(), b->size(), c, err);
        check(ok && c.geometries.size() == 1 && c.atomics.size() == 1 && c.frames.size() == 1, std::string(b == &pc ? "plain file" : "file with a dictionary") + " is read " + err);
    }
    for (size_t n = 0; n < pcUv.size(); ++n) // every cut-off file: an answer, never a read past the end (the sanitizer watches)
    {
        const Bytes cut(pcUv.begin(), pcUv.begin() + static_cast<long>(n));
        core::rw::pc::Clump c;
        std::string err;
        core::rw::pc::parseDff(cut.data(), cut.size(), c, err);
        core::rw::pc::dffPlatform(cut.data(), cut.size());
    }
    check(true, "cut-off files at every length");

    const formats::Handler *h = formats::find(".dff");
    check(h && h->probe, "the .dff handler");
    if (h && h->probe)
    {
        check(h->probe(pc).format == formats::Format::Pc && h->probe(pcUv).format == formats::Format::Pc, "PC file, with and without: PC format");
        check(h->probe(ps2).format == formats::Format::Ps2 && h->probe(ps2Uv).format == formats::Format::Ps2, "console file, with and without: console format");
        const formats::Probe p = h->probe(dict), q = h->probe(rwChunk(0x16, Bytes(40, 0)));
        check(p.format == formats::Format::Invalid && q.format == formats::Format::Invalid, "no clump: refused (" + p.note + " / " + q.note + ")");
    }

    std::string whyA, whyB;
    Bytes a, b;
    const bool okA = sa::carlogic::buildStandIn(pc, ps2, "x", a, nullptr, whyA), okB = sa::carlogic::buildStandIn(pcUv, ps2, "x", b, nullptr, whyB);
    check(okA == okB && a == b && whyA == whyB, "a car's stand-in is the same with and without the dictionary (" + whyB + ")");
    std::printf("%d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

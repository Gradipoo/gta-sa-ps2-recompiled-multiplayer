// Headless check of src/game/sa_roads.h (map.road and map.route of the mods' Lua API) with a small made-up road network.
// tools/roads_check.py builds and runs it. With a folder of NODES*.DAT files and "x1 y1 x2 y2 [x3 y3 ...]" it prints the way
// along the real streets through these places, for whoever lays out a track.
#include "game/sa_roads.h"

#include "util/file_io.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace gtasa::roads;

namespace
{
    int g_fail = 0;
    void check(bool ok, const char *what)
    {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        g_fail += !ok;
    }

    struct Node { float x, y, z; uint32_t flags; std::vector<uint32_t> links; }; // a link: area << 16 | node
    struct Lanes { uint32_t to; int there, back; };                             // one for each link
    template <class T> void put(std::vector<uint8_t> &b, T v)
    {
        const size_t o = b.size();
        b.resize(o + sizeof v);
        std::memcpy(b.data() + o, &v, sizeof v);
    }
    // the bytes of one area's file; every link gets a navi node of its own, in the same area
    std::vector<uint8_t> file(uint16_t area, const std::vector<Node> &nodes, const std::vector<Lanes> &lanes)
    {
        std::vector<uint8_t> b;
        uint32_t links = 0;
        for (const Node &n : nodes)
            links += uint32_t(n.links.size());
        for (uint32_t v : {uint32_t(nodes.size()), uint32_t(nodes.size()), 0u, uint32_t(lanes.size()), links})
            put(b, v);
        uint16_t first = 0, id = 0;
        for (const Node &n : nodes)
        {
            put<uint64_t>(b, 0);
            for (float v : {n.x, n.y, n.z})
                put(b, int16_t(v * 8));
            put<uint16_t>(b, 0);
            put(b, first), put(b, area), put(b, id++), put<uint16_t>(b, 0);
            put(b, uint32_t(n.links.size()) | n.flags);
            first = uint16_t(first + n.links.size());
        }
        for (const Lanes &l : lanes)
        {
            put<uint32_t>(b, 0);
            put(b, uint16_t(l.to >> 16)), put(b, uint16_t(l.to)), put<uint16_t>(b, 0);
            put(b, uint32_t(l.there) << 8 | uint32_t(l.back) << 11);
        }
        for (const Node &n : nodes)
            for (uint32_t to : n.links)
                put(b, uint16_t(to >> 16)), put(b, uint16_t(to));
        b.resize(b.size() + 768, 0xFF);
        for (uint32_t i = 0; i < links; ++i)
            put(b, uint16_t(uint32_t(area) << 10 | i));
        b.resize(b.size() + 2048); // a file ends with its sector
        return b;
    }
    bool isAt(const Point &p, float x, float y) { return std::fabs(p.x - x) < 0.2f && std::fabs(p.y - y) < 0.2f; }

    void madeUp()
    {
        //   2 --- 3      0 -> 1 is one way, 1 to 4 is in the next area, 4 - 5 is a river below it all, 6 - 7 another island.
        //   |     |      2 - 3 goes round; 8 - 9 is a bridge over 0 - 1, 10 - 11 an alley south of it.
        //   0 --> 1 --- 4
        const uint32_t next = 1u << 16;
        std::vector<Node> a = {{0, 0, 10, 0, {1, 2}}, {100, 0, 10, 0, {0, 3, next}}, {0, 100, 10, 0, {0, 3}}, {100, 100, 10, 0, {2, 1}}, {50, 5, 0, 0x80, {5}},
                               {60, 5, 0, 0x80, {4}}, {500, 500, 10, 0, {7}}, {600, 500, 10, 0, {6}}, {50, 4, 30, 0, {9}}, {70, 4, 30, 0, {8}}, {0, -60, 10, 0x100, {11}}, {100, -60, 10, 0x100, {10}}};
        std::vector<Lanes> l = {{1, 2, 0}, {2, 1, 1}, {1, 2, 0}, {3, 1, 1}, {next, 1, 1}, {0, 1, 1}, {3, 1, 1}, {2, 1, 1}, {1, 1, 1}, {5, 1, 1}, {4, 1, 1}, {7, 1, 1}, {6, 1, 1}, {9, 1, 1}, {8, 1, 1}, {11, 1, 1}, {10, 1, 1}};
        std::vector<Node> b = {{200, 0, 10, 0, {1}}};
        Network net;
        check(!net.load([](int, std::vector<uint8_t> &) { return false; }) && net.empty(), "no files: no streets, no crash");
        const auto read = [&](int area, std::vector<uint8_t> &out) {
            if (area > 1)
                return false;
            out = area ? file(1, b, {{1, 1, 1}}) : file(0, a, l);
            return true;
        };
        check(net.load(read), "the network is read");
        Point p;
        float heading = -1;
        check(net.nearest(40, 3, nullptr, p, heading) && isAt(p, 40, 0) && std::fabs(p.z - 10) < 0.1f && std::fabs(heading - 270) < 0.1f, "the nearest street, on the line between two nodes, one way: east");
        const float high = 30;
        check(net.nearest(55, 1, &high, p, heading) && isAt(p, 55, 4) && p.z > 29, "with a height: the bridge");
        check(net.nearest(40, -40, nullptr, p, heading) && isAt(p, 40, 0) && net.nearest(40, -70, nullptr, p, heading) && isAt(p, 40, -60), "the street rather than the alley in front of it");
        std::vector<Point> way;
        check(net.streets(-10, -10, 210, 110).size() == 4 * 6 && net.streets(400, 400, 700, 700).size() == 4, "the streets of a drawn map: each once, no alley, no river, only those near");
        check(net.route(10, 2, nullptr, 180, 3, nullptr, way).empty() && way.size() == 3 && isAt(way[0], 10, 0) && isAt(way[1], 100, 0) && isAt(way[2], 180, 0), "the way over an area's border");
        check(net.route(180, 0, nullptr, 0, 10, nullptr, way).empty() && way.size() == 5 && isAt(way[2], 100, 100) && isAt(way[3], 0, 100), "back: round the block, not up the one-way street");
        check(net.route(20, 0, nullptr, 60, 0, nullptr, way).empty() && way.size() == 2, "both on one street: straight on");
        check(!net.route(0, 0, nullptr, 550, 500, nullptr, way).empty() && way.empty(), "another island: no way, and why");
        for (size_t cut : {size_t(0), size_t(19), size_t(60), size_t(400)})
            check(!net.load([&](int area, std::vector<uint8_t> &out) { return read(area, out) && area == 0 && (out.resize(std::min(out.size(), cut)), true); }), "a cut file is left out");
    }
}

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        madeUp();
        std::printf("%d failed\n", g_fail);
        return g_fail ? 1 : 0;
    }
    Network net;
    const std::string dir = argv[1];
    if (!net.load([&](int a, std::vector<uint8_t> &out) { return !(out = sa_util::readBytes(dir + "/nodes" + std::to_string(a) + ".dat")).empty(); }))
        return std::printf("no NODES files in %s\n", dir.c_str()), 1;
    bool first = true;
    for (int i = 2; i + 3 < argc; i += 2)
    {
        std::vector<Point> way;
        const std::string why = net.route(float(atof(argv[i])), float(atof(argv[i + 1])), nullptr, float(atof(argv[i + 2])), float(atof(argv[i + 3])), nullptr, way);
        if (!why.empty())
            return std::printf("%s\n", why.c_str()), 1;
        for (size_t k = first ? 0 : 1; k < way.size(); ++k)
            std::printf("%.1f %.1f %.1f\n", way[k].x, way[k].y, way[k].z);
        first = false;
    }
    return 0;
}

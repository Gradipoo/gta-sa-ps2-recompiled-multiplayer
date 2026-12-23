// [sa] The road network of the disc (NODES0.DAT .. NODES63.DAT in GTA3.IMG) for mod scripts: the nearest road and the way along the
// streets between two places, anywhere on the map (docs/MODS.md, `map.road` and `map.route`). The game itself holds only the part
// around the player, so the files are read from the disc, once, the first time a script asks.
// Standard C++ without the game: tools/roads_check.py tests it with a made-up network.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gtasa::roads
{
    struct Point
    {
        float x = 0, y = 0, z = 0;
    };

    class Network
    {
    public:
        static constexpr int kAreas = 64; // the map in 8 x 8 squares of 750 m, a file each
        // `read(area, bytes)`: the file of one area; false: there is none. False when no road came out of them.
        bool load(const std::function<bool(int, std::vector<uint8_t> &)> &read);
        bool empty() const { return m_nodes.empty(); }

        // The nearest point on a street; a street rather than an alley or a driveway up to 40 m nearer. `z` null: the height does not matter (a marker on the map has none). `heading`: where the
        // street leads there, in degrees as the game counts them (0 north, 90 west); a one-way street's own direction.
        bool nearest(float x, float y, const float *z, Point &out, float &heading) const;

        // The points along the streets from the one nearest to `a` to the one nearest to `b`, the quickest way: one-way streets the
        // right way round and side alleys only where needed. "" or why there is none.
        std::string route(float ax, float ay, const float *az, float bx, float by, const float *bz, std::vector<Point> &out) const;

        // The streets (no alleys) that may cross a rectangle, each once: x, y, x, y, for a drawn map.
        std::vector<float> streets(float x0, float y0, float x1, float y1) const;

    private:
        struct Link
        {
            uint32_t to = 0;
            float cost = 0; // metres, more for a way one would rather not take
            bool side = false;
        };
        struct Node
        {
            Point at;
            uint32_t first = 0, count = 0; // in m_links
        };
        struct Place // on the link `link` of node `from`, `part` of the way along
        {
            uint32_t from = 0, link = 0;
            float part = 0;
            Point at;
        };
        bool find(float x, float y, const float *z, Place &out) const;
        std::vector<Node> m_nodes;
        std::vector<Link> m_links;
    };
}

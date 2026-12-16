// [sa] See sa_roads.h. The format of a NODES file (little endian): 5 x u32 (nodes, of them for cars, of them for people, navi nodes,
// links); the nodes, 28 bytes each; the navi nodes, 14 bytes each; the links, u16 area + u16 node each; 768 bytes of filler; for each
// link the u16 of its navi node (10 bits number, 6 bits area). A navi node lies between two nodes and knows the lanes each way:
// bits 8 to 10 of its flags count the ones towards the node it names, bits 11 to 13 the ones back.
#include "game/sa_roads.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <queue>
#include <unordered_map>

namespace gtasa::roads
{
    namespace
    {
        constexpr size_t kHeader = 20, kNodeBytes = 28, kNaviBytes = 14, kLinkBytes = 4, kFiller = 768;
        constexpr uint32_t kMaxPerArea = 4096;                       // the disc has up to 1100
        constexpr uint32_t kWater = 0x80u, kSideWay = 0x100u;        // a node's flags: for boats; alleys, car parks, airfields, dirt tracks
        constexpr float kSideWayCost = 2.0f, kWrongWayCost = 6.0f;
        constexpr float kSideWayFurther = 40.0f;                     // metres: who stands in a driveway is brought to the street
        constexpr float kHeightWeight = 4.0f;                        // a street 5 m below is further away than one 15 m aside

        template <class T> T fieldAt(const std::vector<uint8_t> &b, size_t o)
        {
            T v{};
            std::memcpy(&v, b.data() + o, sizeof v);
            return v;
        }
        struct Area
        {
            std::vector<uint8_t> bytes;
            uint32_t nodes = 0, cars = 0, navis = 0, links = 0;
            size_t navi() const { return kHeader + kNodeBytes * nodes; }
            size_t link() const { return navi() + kNaviBytes * navis; }
            size_t naviOfLink() const { return link() + kLinkBytes * links + kFiller; }
            bool good()
            {
                if (bytes.size() < kHeader)
                    return false;
                nodes = fieldAt<uint32_t>(bytes, 0), cars = fieldAt<uint32_t>(bytes, 4), navis = fieldAt<uint32_t>(bytes, 12), links = fieldAt<uint32_t>(bytes, 16);
                return nodes <= kMaxPerArea && cars <= nodes && navis <= kMaxPerArea && links <= kMaxPerArea * 4 && naviOfLink() + 2 * size_t(links) <= bytes.size();
            }
        };
        float metresBetween(const Point &a, const Point &b) { return std::hypot(b.x - a.x, b.y - a.y, b.z - a.z); }
    }

    bool Network::load(const std::function<bool(int, std::vector<uint8_t> &)> &read)
    {
        m_nodes.clear(), m_links.clear();
        std::vector<Area> areas(kAreas);
        std::unordered_map<uint32_t, uint32_t> numbers; // area << 16 | node -> its place in m_nodes
        for (int a = 0; a < kAreas; ++a)
        {
            Area &r = areas[size_t(a)];
            if (!read(a, r.bytes) || !r.good())
            {
                r = {};
                continue;
            }
            for (uint32_t k = 0; k < r.cars; ++k)
            {
                const size_t o = kHeader + kNodeBytes * k;
                if (fieldAt<uint32_t>(r.bytes, o + 24) & kWater)
                    continue;
                Node n;
                n.at = {fieldAt<int16_t>(r.bytes, o + 8) / 8.0f, fieldAt<int16_t>(r.bytes, o + 10) / 8.0f, fieldAt<int16_t>(r.bytes, o + 12) / 8.0f};
                numbers[uint32_t(a) << 16 | k] = uint32_t(m_nodes.size());
                m_nodes.push_back(n);
            }
        }
        for (int a = 0; a < kAreas; ++a)
        {
            const Area &r = areas[size_t(a)];
            for (uint32_t k = 0; k < r.cars; ++k)
            {
                const auto self = numbers.find(uint32_t(a) << 16 | k);
                if (self == numbers.end())
                    continue;
                const size_t o = kHeader + kNodeBytes * k;
                const uint32_t first = fieldAt<uint16_t>(r.bytes, o + 16), flags = fieldAt<uint32_t>(r.bytes, o + 24);
                Node &n = m_nodes[self->second];
                n.first = uint32_t(m_links.size());
                for (uint32_t l = first; l < first + (flags & 15u) && l < r.links; ++l)
                {
                    const uint32_t name = uint32_t(fieldAt<uint16_t>(r.bytes, r.link() + kLinkBytes * l)) << 16 | fieldAt<uint16_t>(r.bytes, r.link() + kLinkBytes * l + 2);
                    const auto to = numbers.find(name);
                    if (to == numbers.end() || to->second == self->second)
                        continue;
                    float cost = std::max(0.1f, metresBetween(n.at, m_nodes[to->second].at));
                    if (flags & kSideWay)
                        cost *= kSideWayCost;
                    const uint16_t navi = fieldAt<uint16_t>(r.bytes, r.naviOfLink() + 2 * size_t(l));
                    const Area &other = areas[navi >> 10];
                    if (const uint32_t which = navi & 1023u; which < other.navis)
                    {
                        const size_t v = other.navi() + kNaviBytes * which;
                        const uint32_t lanes = fieldAt<uint32_t>(other.bytes, v + 10), there = lanes >> 8 & 7u, back = lanes >> 11 & 7u;
                        const bool towards = (uint32_t(fieldAt<uint16_t>(other.bytes, v + 4)) << 16 | fieldAt<uint16_t>(other.bytes, v + 6)) == name;
                        if (!(towards ? there : back) && (towards ? back : there))
                            cost *= kWrongWayCost;
                    }
                    m_links.push_back({to->second, cost, (flags & kSideWay) != 0});
                }
                n.count = uint32_t(m_links.size()) - n.first;
            }
        }
        if (m_links.empty())
            m_nodes.clear();
        return !m_nodes.empty();
    }

    bool Network::find(float x, float y, const float *z, Place &out) const
    {
        float best = std::numeric_limits<float>::max();
        for (uint32_t i = 0; i < m_nodes.size(); ++i)
        {
            const Node &n = m_nodes[i];
            for (uint32_t l = n.first; l < n.first + n.count; ++l)
            {
                const Point &a = n.at, &b = m_nodes[m_links[l].to].at;
                const float dx = b.x - a.x, dy = b.y - a.y, len = dx * dx + dy * dy;
                const float part = len > 0 ? std::clamp(((x - a.x) * dx + (y - a.y) * dy) / len, 0.0f, 1.0f) : 0.0f;
                const Point p{a.x + part * dx, a.y + part * dy, a.z + part * (b.z - a.z)};
                // of a street's two directions the cheaper one: not against the traffic
                const float d = std::hypot(p.x - x, p.y - y, z ? (p.z - *z) * kHeightWeight : 0.0f) + m_links[l].cost / std::max(0.1f, metresBetween(a, b)) * 0.01f + (m_links[l].side ? kSideWayFurther : 0.0f);
                if (d < best)
                    best = d, out = {i, l, part, p};
            }
        }
        return best < std::numeric_limits<float>::max();
    }

    std::vector<float> Network::streets(float x0, float y0, float x1, float y1) const
    {
        std::vector<float> out;
        for (uint32_t i = 0; i < m_nodes.size(); ++i)
            for (uint32_t l = m_nodes[i].first; l < m_nodes[i].first + m_nodes[i].count; ++l)
            {
                const uint32_t o = m_links[l].to;
                const Point &a = m_nodes[i].at, &b = m_nodes[o].at;
                if (m_links[l].side || std::max(a.x, b.x) < x0 || std::min(a.x, b.x) > x1 || std::max(a.y, b.y) < y0 || std::min(a.y, b.y) > y1)
                    continue;
                const auto back = m_links.begin() + m_nodes[o].first;
                if (o < i && std::any_of(back, back + m_nodes[o].count, [&](const Link &k) { return k.to == i && !k.side; }))
                    continue; // drawn from the other end
                out.insert(out.end(), {a.x, a.y, b.x, b.y});
            }
        return out;
    }

    bool Network::nearest(float x, float y, const float *z, Point &out, float &heading) const
    {
        Place p;
        if (!find(x, y, z, p))
            return false;
        const Point &a = m_nodes[p.from].at, &b = m_nodes[m_links[p.link].to].at;
        out = p.at;
        heading = std::fmod(std::atan2(-(b.x - a.x), b.y - a.y) * 57.29578f + 360.0f, 360.0f);
        return true;
    }

    std::string Network::route(float ax, float ay, const float *az, float bx, float by, const float *bz, std::vector<Point> &out) const
    {
        out.clear();
        Place from, to;
        if (!find(ax, ay, az, from) || !find(bx, by, bz, to))
            return "no streets are known";
        const uint32_t goalA = to.from, goalB = m_links[to.link].to;
        // the link between the same two nodes, the other way round
        const auto linkBack = [&](uint32_t node, uint32_t other) -> const Link * {
            for (uint32_t l = m_nodes[node].first; l < m_nodes[node].first + m_nodes[node].count; ++l)
                if (m_links[l].to == other)
                    return &m_links[l];
            return nullptr;
        };
        const uint32_t startB = m_links[from.link].to;
        if (from.from == goalA && startB == goalB) // both on one piece of street
        {
            out = {from.at, to.at};
            return {};
        }
        struct Step
        {
            float guess, cost;
            uint32_t node;
            bool operator<(const Step &o) const { return guess > o.guess; }
        };
        constexpr uint32_t kNone = ~0u;
        std::vector<float> cost(m_nodes.size(), std::numeric_limits<float>::max());
        std::vector<uint32_t> before(m_nodes.size(), kNone);
        std::priority_queue<Step> open;
        const auto reach = [&](uint32_t node, float c, uint32_t by_) {
            if (c >= cost[node])
                return;
            cost[node] = c, before[node] = by_;
            open.push({c + metresBetween(m_nodes[node].at, to.at), c, node});
        };
        reach(startB, m_links[from.link].cost * (1.0f - from.part), kNone);
        if (const Link *b = linkBack(startB, from.from))
            reach(from.from, b->cost * from.part, kNone);
        const Link *toBack = linkBack(goalB, goalA);
        float best = std::numeric_limits<float>::max();
        uint32_t last = kNone;
        while (!open.empty())
        {
            const Step s = open.top();
            open.pop();
            if (s.guess >= best)
                break;
            if (s.cost > cost[s.node])
                continue;
            const auto arrive = [&](float rest) {
                if (s.cost + rest < best)
                    best = s.cost + rest, last = s.node;
            };
            if (s.node == goalA)
                arrive(m_links[to.link].cost * to.part);
            if (s.node == goalB && toBack)
                arrive(toBack->cost * (1.0f - to.part));
            const Node &n = m_nodes[s.node];
            for (uint32_t l = n.first; l < n.first + n.count; ++l)
                reach(m_links[l].to, s.cost + m_links[l].cost, s.node);
        }
        if (last == kNone)
            return "no road leads there";
        out.push_back(to.at);
        for (uint32_t n = last; n != kNone; n = before[n])
            out.push_back(m_nodes[n].at);
        out.push_back(from.at);
        std::reverse(out.begin(), out.end());
        // no two points in one place (a start or an end right on a node)
        out.erase(std::unique(out.begin(), out.end(), [](const Point &p, const Point &q) { return metresBetween(p, q) < 0.5f; }), out.end());
        return {};
    }
}

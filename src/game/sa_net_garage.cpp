// [sa fork] See sa_net_garage.h.
#include "game/sa_net_garage.h"

#include "disc/iso_image.h"
#include "game/sa_net_world.h"
#include "net/garages.h"

#include <algorithm>
#include <cstdio>

namespace gtasa::net::garage
{
    namespace
    {
        using namespace world;
        std::vector<sa_net::Garage> g_all;
    }

    void install(const IsoImage &disc)
    {
        constexpr uint32_t kFileMost = 4u << 20;
        int odd = 0;
        g_all.clear();
        for (const auto &[path, e] : disc.entries())
        {
            if (e.isDirectory || e.size > kFileMost || path.size() < 4 || path.compare(path.size() - 4, 4, ".IPL") != 0)
                continue;
            std::string text(e.size, '\0');
            if (disc.readBytes(static_cast<uint64_t>(e.lba) * IsoImage::kSectorSize, e.size, text.data()))
                sa_net::readGarages(text, g_all, odd);
        }
        std::fprintf(stderr, "[net] garages of the map: %zu, lines not understood: %d\n", g_all.size(), odd);
    }

    bool holds(const float pos[3])
    {
        for (const sa_net::Garage &g : g_all)
            if (g.holds(pos))
                return true;
        return false;
    }

    bool sprays(const float pos[3])
    {
        constexpr int kSprayShop = 5; // eGarageType
        return std::any_of(g_all.begin(), g_all.end(), [pos](const sa_net::Garage &g) { return g.type == kSprayShop && g.holds(pos); });
    }

    bool keeps(uint32_t car, bool copies)
    {
        constexpr uint8_t kMadeByScript = 2;
        if (!copies && sa_guest::rd8(car + a::kVehMadeBy) == kMadeByScript)
            return false;
        float pos[3];
        entityPosition(car, pos);
        if (!holds(pos))
            return false;
        for (uint32_t s = 0; s < 9; ++s)
            if (sa_guest::inRam(rd32(car + n::kVehDriver + 4 * s), n::kPedPoolStride))
                return false;
        return true;
    }
}

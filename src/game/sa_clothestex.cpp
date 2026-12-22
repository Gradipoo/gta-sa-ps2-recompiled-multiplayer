// [sa] CJ's clothes from a PC player.img: see sa_clothestex.h.
#include "game/sa_clothestex.h"
#include "core/rw/teximage.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace sa::clothes
{
    namespace teximage = core::rw::teximage;
    namespace
    {
        constexpr uint32_t kColours = 256;

        uint32_t channel(uint32_t c, int k) { return (c >> (8 * k)) & 0xFFu; }
        uint32_t colourDistance(uint32_t a, uint32_t b)
        {
            uint32_t d = 0;
            for (int k = 0; k < 4; ++k)
            {
                const int x = int(channel(a, k)) - int(channel(b, k));
                d += uint32_t(x * x);
            }
            return d;
        }

        // At most 256 colours for the pixels of an image (R G B A bytes): exact when it has no more, else median cut
        std::vector<uint32_t> makePalette(const std::vector<uint32_t> &px)
        {
            std::unordered_map<uint32_t, uint32_t> hist;
            for (uint32_t c : px)
                ++hist[c];
            std::vector<std::pair<uint32_t, uint32_t>> col(hist.begin(), hist.end()); // colour, count
            std::sort(col.begin(), col.end());
            std::vector<uint32_t> pal;
            if (col.size() <= kColours)
            {
                for (const auto &c : col)
                    pal.push_back(c.first);
                return pal;
            }
            struct Box
            {
                size_t begin, end;
                int axis = 0;
                uint64_t score = 0; // range x pixels: what is split next
            };
            auto measure = [&](Box b) {
                uint32_t lo[4] = {255, 255, 255, 255}, hi[4] = {0, 0, 0, 0};
                uint64_t n = 0;
                for (size_t i = b.begin; i < b.end; ++i)
                {
                    n += col[i].second;
                    for (int k = 0; k < 4; ++k)
                        lo[k] = std::min(lo[k], channel(col[i].first, k)), hi[k] = std::max(hi[k], channel(col[i].first, k));
                }
                for (int k = 1; k < 4; ++k)
                    if (hi[k] - lo[k] > hi[b.axis] - lo[b.axis])
                        b.axis = k;
                b.score = b.end - b.begin > 1 ? uint64_t(hi[b.axis] - lo[b.axis]) * n : 0;
                return b;
            };
            std::vector<Box> boxes = {measure({0, col.size()})};
            while (boxes.size() < kColours)
            {
                auto it = std::max_element(boxes.begin(), boxes.end(), [](const Box &a, const Box &b) { return a.score < b.score; });
                if (!it->score)
                    break;
                const Box b = *it;
                std::sort(col.begin() + b.begin, col.begin() + b.end, [&](const auto &x, const auto &y) { return channel(x.first, b.axis) < channel(y.first, b.axis); });
                uint64_t n = 0, half = 0;
                for (size_t i = b.begin; i < b.end; ++i)
                    n += col[i].second;
                size_t cut = b.begin;
                while (cut < b.end - 1 && half < n / 2)
                    half += col[cut++].second;
                cut = std::max(cut, b.begin + 1);
                *it = measure({b.begin, cut});
                boxes.push_back(measure({cut, b.end}));
            }
            for (const Box &b : boxes)
            {
                uint64_t sum[4] = {0, 0, 0, 0}, n = 0;
                for (size_t i = b.begin; i < b.end; ++i)
                {
                    n += col[i].second;
                    for (int k = 0; k < 4; ++k)
                        sum[k] += uint64_t(channel(col[i].first, k)) * col[i].second;
                }
                uint32_t c = 0;
                for (int k = 0; k < 4; ++k)
                    c |= uint32_t((sum[k] + n / 2) / n) << (8 * k);
                pal.push_back(c);
            }
            return pal;
        }

        struct Image8 // one IMAGE payload of the pixel data and the PSMCT32 rectangle it is sent as
        {
            size_t offset, bytes;
            uint32_t width, height; // of the swizzled 8-bit buffer
        };
        // The level images from the GIF packets before the first payload: each is a tag, 3 register writes, an image tag
        bool levelImages(const std::vector<uint8_t> &d, size_t firstPayload, uint32_t levels, std::vector<Image8> &out)
        {
            if (firstPayload < 80)
                return false;
            size_t o = firstPayload - 80;
            while (out.size() < levels && o + 80 <= d.size())
            {
                uint64_t tag, imageTag, trx = 0;
                std::memcpy(&tag, &d[o], 8);
                std::memcpy(&imageTag, &d[o + 64], 8);
                if ((tag & 0x7FFFu) != 3 || ((tag >> 58) & 3u) != 0 || ((imageTag >> 58) & 3u) != 2)
                    break;
                for (size_t r = o + 16; r < o + 64; r += 16)
                    if (d[r + 8] == 0x52) // TRXREG
                        std::memcpy(&trx, &d[r], 8);
                const uint32_t rw = uint32_t(trx & 0xFFFu), rh = uint32_t((trx >> 32) & 0xFFFu);
                const size_t bytes = size_t(imageTag & 0x7FFFu) * 16u;
                if (!rw || !rh || size_t(rw) * rh * 4u != bytes || o + 80 + bytes > d.size())
                    break; // not a swizzled 8-bit level
                out.push_back({o + 80, bytes, rw * 2, rh * 2});
                o += 80 + bytes;
            }
            return !out.empty() && out.size() == levels;
        }

        bool patchOne(std::vector<uint8_t> &d, const teximage::Ps2Texture &t, const core::rw::pc::Texture &pc, std::string &why)
        {
            if (t.depth != 8 || t.clutBytes < kColours * 4 || !(t.rasterFormat & 0x20000u))
                return why = "not an 8-bit texture of the known layout", false;
            std::vector<Image8> levels;
            if (!levelImages(d, t.pixelOffset, t.mipLevels, levels))
                return why = "not a swizzled texture of the known layout", false;
            for (size_t l = 0; l < levels.size(); ++l)
                if (levels[l].width < std::max(1u, t.width >> l) || levels[l].height < std::max(1u, t.height >> l) ||
                    levels[l].width % 16 || levels[l].height % 4)
                    return why = "a mip level of an unexpected size", false;
            if (!pc.width || !pc.height || pc.rgba.size() != size_t(pc.width) * pc.height)
                return why = "the PC texture has no pixels", false;

            teximage::Image src;
            src.width = pc.width, src.height = pc.height, src.rgba = pc.rgba;
            std::vector<teximage::Image> scaled(levels.size());
            for (size_t l = 0; l < levels.size(); ++l)
            {
                teximage::resample(src, std::max(1u, t.width >> l), std::max(1u, t.height >> l), scaled[l]);
                for (uint32_t &c : scaled[l].rgba) // alpha 0..255 -> the PS2's 0..128
                    c = ((c << 8) >> 8) | ((((c >> 24) * 128u + 127u) / 255u) << 24);
            }
            const std::vector<uint32_t> pal = makePalette(scaled[0].rgba);
            std::unordered_map<uint32_t, uint8_t> nearest;
            auto indexOf = [&](uint32_t c) {
                if (const auto it = nearest.find(c); it != nearest.end())
                    return it->second;
                size_t best = 0;
                uint32_t bd = ~0u;
                for (size_t i = 0; i < pal.size(); ++i)
                    if (const uint32_t x = colourDistance(c, pal[i]); x < bd)
                        bd = x, best = i;
                return nearest[c] = uint8_t(best);
            };
            for (size_t l = 0; l < levels.size(); ++l)
            {
                const teximage::Image &img = scaled[l];
                const Image8 &lv = levels[l];
                for (uint32_t y = 0; y < lv.height; ++y) // past the picture (small levels are padded): the edge texel
                    for (uint32_t x = 0; x < lv.width; ++x)
                        d[lv.offset + swizzle8(x, y, lv.width)] =
                            indexOf(img.rgba[size_t(std::min(y, img.height - 1)) * img.width + std::min(x, img.width - 1)]);
            }
            for (uint32_t i = 0; i < kColours; ++i)
            {
                const uint32_t slot = (i & ~0x18u) | ((i & 0x08u) << 1) | ((i & 0x10u) >> 1); // CSM1 order
                const uint32_t c = i < pal.size() ? pal[i] : 0u;
                std::memcpy(&d[t.clutOffset + slot * 4u], &c, 4);
            }
            return true;
        }
    }

    size_t swizzle8(uint32_t x, uint32_t y, uint32_t width)
    {
        const size_t block = size_t(y & ~0xFu) * width + size_t(x & ~0xFu) * 2;
        const uint32_t select = (((y + 2) >> 2) & 1) * 4;
        const uint32_t posY = (((y & ~3u) >> 1) + (y & 1)) & 7;
        const size_t column = size_t(posY) * width * 2 + ((x + select) & 7) * 4;
        return block + column + ((y >> 1) & 1) + ((x >> 2) & 2);
    }

    size_t patchPs2Txd(std::vector<uint8_t> &ps2, const std::vector<core::rw::pc::Texture> &pc, std::vector<std::string> &notes)
    {
        std::vector<teximage::Ps2Texture> list;
        if (!teximage::listPs2Txd(ps2.data(), ps2.size(), list))
        {
            notes.push_back("the disc's entry is not a console texture dictionary");
            return 0;
        }
        size_t done = 0;
        for (const teximage::Ps2Texture &t : list)
        {
            const core::rw::pc::Texture *from = nullptr;
            for (const core::rw::pc::Texture &p : pc)
                if (p.name == t.name)
                    from = &p;
            if (!from && list.size() == 1 && pc.size() == 1)
                from = &pc.front();
            std::string why = "no PC texture of this name";
            if (from && patchOne(ps2, t, *from, why))
                ++done;
            else
                notes.push_back(t.name + ": " + why);
        }
        return done;
    }

    bool listImg(const IPS2DiscImage &disc, uint64_t base, uint64_t size, std::vector<ImgEntry> &out)
    {
        uint8_t head[8];
        if (size < 8 || !disc.readBytes(base, 8, head) || std::memcmp(head, "VER2", 4) != 0)
            return false;
        uint32_t n;
        std::memcpy(&n, head + 4, 4);
        if (!n || 8ull + 32ull * n > size)
            return false;
        std::vector<uint8_t> dir(size_t(n) * 32);
        if (!disc.readBytes(base + 8, dir.size(), dir.data()))
            return false;
        for (uint32_t i = 0; i < n; ++i)
        {
            const uint8_t *r = &dir[size_t(i) * 32];
            uint32_t off;
            uint16_t sectors;
            std::memcpy(&off, r, 4);
            std::memcpy(&sectors, r + 4, 2);
            ImgEntry e;
            e.name.assign(reinterpret_cast<const char *>(r + 8), strnlen(reinterpret_cast<const char *>(r + 8), 24));
            for (char &c : e.name)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            e.offset = base + uint64_t(off) * 2048u;
            e.bytes = uint64_t(sectors) * 2048u;
            if (e.bytes && uint64_t(off) * 2048u + e.bytes <= size)
                out.push_back(std::move(e));
        }
        std::sort(out.begin(), out.end(), [](const ImgEntry &a, const ImgEntry &b) { return a.offset < b.offset; });
        return true;
    }

    OverlayDisc::OverlayDisc(IPS2DiscImage &lower, const std::string &archive, Generation generation, Patch patch)
        : m_lower(lower), m_generation(std::move(generation)), m_patch(std::move(patch))
    {
        uint32_t lsn = 0, size = 0;
        bool dir = false;
        if (lower.findFile(archive, lsn, size, dir) && !dir)
            listImg(lower, uint64_t(lsn) * 2048u, size, m_entries);
    }

    bool OverlayDisc::readBytes(uint64_t offset, size_t count, void *dst) const
    {
        if (!m_lower.readBytes(offset, count, dst))
            return false;
        const uint64_t end = offset + count;
        if (m_entries.empty() || end <= m_entries.front().offset || offset >= m_entries.back().offset + m_entries.back().bytes)
            return true;
        auto it = std::upper_bound(m_entries.begin(), m_entries.end(), offset, [](uint64_t o, const ImgEntry &e) { return o < e.offset; });
        if (it != m_entries.begin())
            --it;
        std::lock_guard<std::mutex> lock(m_mutex);
        if (const uint64_t gen = m_generation(); gen != m_gen)
        {
            m_gen = gen;
            m_cache.clear();
        }
        for (; it != m_entries.end() && it->offset < end; ++it)
        {
            const uint64_t lo = std::max(offset, it->offset), hi = std::min(end, it->offset + it->bytes);
            if (lo >= hi)
                continue;
            const size_t index = size_t(it - m_entries.begin());
            auto have = m_cache.find(index);
            if (have == m_cache.end())
            {
                std::vector<uint8_t> bytes(size_t(it->bytes));
                std::shared_ptr<const std::vector<uint8_t>> patched;
                if (!m_lower.readBytes(it->offset, bytes.size(), bytes.data()))
                    continue;
                if (m_patch(it->name, bytes) && bytes.size() == it->bytes)
                    patched = std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
                have = m_cache.emplace(index, std::move(patched)).first;
            }
            if (have->second)
                std::memcpy(static_cast<uint8_t *>(dst) + (lo - offset), have->second->data() + (lo - it->offset), size_t(hi - lo));
        }
        return true;
    }
}

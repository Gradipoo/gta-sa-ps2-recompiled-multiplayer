// [sa] CLEO+ and plug-in commands (see sa_cleo_plus.h). Behaviour follows the public command lists named in docs/CLEO.md.
#include "game/sa_cleo_plus.h"

#include "game/sa_addr.h"
#include "game/sa_modsettings.h"
#include "util/str.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace gtasa::cleo::plus
{
    namespace
    {
        namespace fs = std::filesystem;
        constexpr size_t kMaxLists = 64, kMaxEntries = 16384;
        constexpr uint32_t kMaxCases = 75;

        float bitsF(uint32_t v) { float f; std::memcpy(&f, &v, 4); return f; }
        uint32_t fBits(float f) { uint32_t v; std::memcpy(&v, &f, 4); return v; }
        uint32_t labelOffset(uint32_t raw) { const int32_t v = static_cast<int32_t>(raw); return static_cast<uint32_t>(v < 0 ? -v : v); }

        bool readText(const fs::path &p, std::string &out)
        {
            std::error_code ec;
            const auto size = fs::file_size(p, ec);
            if (ec || size > kMaxFileBytes)
                return false;
            std::ifstream in(p, std::ios::binary);
            std::ostringstream ss;
            ss << in.rdbuf();
            out = ss.str();
            return true;
        }

        // the text operand of a path / section / key
        bool three(Env &e, size_t first, std::string &path, std::string &sec, std::string &key)
        {
            return e.text(first, path) && e.text(first + 1, sec) && e.text(first + 2, key);
        }

        bool entityDistance(Env &e, const float a[3], const float b[3], float r)
        {
            const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
            (void)e;
            return dx * dx + dy * dy + dz * dz <= r * r;
        }
    } // namespace

    Res run(Env &e, State &st, uint16_t id)
    {
        uint32_t x = 0, y = 0, z = 0;
        auto fail = [&](const std::string &m) { e.err = m; return Res::Fail; };
        auto getList = [&](size_t i, List *&l) {
            uint32_t h = 0;
            if (!e.num(i, h))
                return false;
            if (h == 0 || h > st.lists.size() || !st.used[h - 1])
                return e.err = "list handle " + std::to_string(static_cast<int32_t>(h)) + " is not a list of this script", false;
            l = &st.lists[h - 1];
            return true;
        };
        switch (id)
        {
        case 0x0872: // only meaningful behind a 0871, which reads it
            return Res::Ok;
        case 0x0871:
        {
            uint32_t value = 0, count = 0, hasDef = 0;
            if (!e.num(0, value) || !e.num(1, count) || !e.num(2, hasDef))
                return Res::Fail;
            if (count > kMaxCases)
                return fail("switch with " + std::to_string(count) + " cases (at most 75)");
            const uint32_t defLabel = e.label(3);
            std::vector<std::pair<uint32_t, uint32_t>> cases; // (case value, target)
            for (uint32_t k = 0; k < std::min<uint32_t>(7, count); ++k)
            {
                uint32_t v = 0;
                if (!e.num(4 + 2 * k, v))
                    return Res::Fail;
                cases.push_back({v, e.label(5 + 2 * k)});
            }
            uint32_t pos = e.next();
            for (int guard = 0; cases.size() < count && guard < 9; ++guard)
            {
                std::vector<uint32_t> vals;
                uint32_t len = 0;
                if (!e.operandsAt(pos, 0x0872, vals, len) || vals.size() < 18)
                    return fail("a switch table of " + std::to_string(count) + " cases is not followed by its SWITCH_CONTINUED lines");
                for (int k = 0; k < 9 && cases.size() < count; ++k)
                    cases.push_back({vals[2 * k], labelOffset(vals[2 * k + 1])});
                pos += len;
            }
            if (cases.size() < count)
                return fail("switch table is incomplete");
            for (const auto &c : cases)
                if (c.first == value)
                    return e.jump(c.second) ? Res::Jumped : Res::Fail;
            return e.jump(hasDef ? defLabel : pos) ? Res::Jumped : Res::Fail;
        }
        case 0x0AF0: case 0x0AF2: case 0x0AF4: // read
        {
            std::string path, sec, key, text, value;
            if (!three(e, 0, path, sec, key))
                return Res::Fail;
            fs::path p;
            const bool have = e.resolve(path, false, p) && readText(p, text) && modsettings::iniRead(text, sec + ":" + key, value);
            if (!have)
            {
                if (id == 0x0AF4 ? !e.storeText(3, "") : !e.store(3, 0))
                    return Res::Fail;
                e.cond(false);
                return Res::Ok;
            }
            bool ok = true;
            if (id == 0x0AF0)
                ok = e.store(3, static_cast<uint32_t>(static_cast<int32_t>(std::strtol(value.c_str(), nullptr, 0))));
            else if (id == 0x0AF2)
                ok = e.store(3, fBits(std::strtof(value.c_str(), nullptr)));
            else
                ok = e.storeText(3, value);
            if (!ok)
                return Res::Fail;
            e.cond(true);
            return Res::Ok;
        }
        case 0x0AF1: case 0x0AF3: case 0x0AF5: // write
        {
            std::string path, sec, key, value, text;
            if (!three(e, 1, path, sec, key))
                return Res::Fail;
            if (id == 0x0AF5)
            {
                if (!e.text(0, value))
                    return Res::Fail;
            }
            else
            {
                if (!e.num(0, x))
                    return Res::Fail;
                char b[48];
                if (id == 0x0AF1)
                    std::snprintf(b, sizeof b, "%d", static_cast<int32_t>(x));
                else
                    std::snprintf(b, sizeof b, "%g", static_cast<double>(bitsF(x)));
                value = b;
            }
            fs::path p;
            if (!e.resolve(path, true, p))
            {
                e.cond(false);
                return Res::Ok;
            }
            std::error_code ec;
            if (fs::exists(p, ec) && !readText(p, text))
            {
                e.cond(false);
                return Res::Ok;
            }
            const std::string out = modsettings::iniWith(text, sec + ":" + key, value);
            if (out.size() > kMaxFileBytes)
                return fail("ini file larger than 1 MB");
            std::ofstream f(p, std::ios::binary | std::ios::trunc);
            f.write(out.data(), static_cast<std::streamsize>(out.size()));
            e.cond(static_cast<bool>(f));
            return Res::Ok;
        }
        case 0x0A4A:
            return e.store(0, fBits(0.0f)) && e.store(1, fBits(0.0f)) ? Res::Ok : Res::Fail;
        case 0x0A4B:
            e.cond(e.padInUse());
            return Res::Ok;
        case 0x0EFE: // GET_LOADED_LIBRARY: a PC plug-in (.asi / .dll / .cleo) is never loaded here
            e.cond(false);
            return e.store(1, 0) ? Res::Ok : Res::Fail;
        case 0x0E25: case 0x0EB7:
            e.cond(false);
            return Res::Ok;
        case 0x0E1D:
        {
            const uint32_t ofs = e.rd32(addr::kOnMissionOfsVar);
            e.cond(ofs < 0x10000u && e.rd32(addr::kScriptSpace + ofs) != 0);
            return Res::Ok;
        }
        case 0x0E40:
        {
            const uint32_t h = e.rd32(addr::kClockHours) & 0xFFu;
            return e.store(0, h) ? Res::Ok : Res::Fail;
        }
        case 0x0E4D:
        {
            if (!e.num(0, x))
                return Res::Fail;
            st.rng ^= st.rng << 13;
            st.rng ^= st.rng >> 17;
            st.rng ^= st.rng << 5;
            e.cond(static_cast<int32_t>(x) > 0 && st.rng % 100u < x);
            return Res::Ok;
        }
        case 0x0EBC:
        {
            if (!e.num(0, x) || !e.num(1, y) || !e.num(2, z))
                return Res::Fail;
            const int32_t lo = static_cast<int32_t>(y), hi = static_cast<int32_t>(z);
            uint64_t h = (static_cast<uint64_t>(x) + 0x9E3779B97F4A7C15ull) * 0xBF58476D1CE4E5B9ull;
            h ^= h >> 29;
            h *= 0x94D049BB133111EBull;
            h ^= h >> 32;
            const int32_t r = hi > lo ? lo + static_cast<int32_t>(h % static_cast<uint64_t>(static_cast<int64_t>(hi) - lo)) : lo;
            return e.store(3, static_cast<uint32_t>(r)) ? Res::Ok : Res::Fail;
        }
        case 0x0E3D:
        {
            if (!e.num(0, x))
                return Res::Fail;
            const uint32_t k = x & 0xFFu;
            const uint64_t f = e.frame();
            if (st.keyFrame[k] != f + 1)
            {
                st.keyPrev[k] = st.keyNow[k];
                st.keyNow[k] = e.keyDown(x);
                st.keyFrame[k] = f + 1;
            }
            e.cond(st.keyNow[k] && !st.keyPrev[k]);
            return Res::Ok;
        }
        case 0x0EBE:
        {
            uint32_t r = 0;
            if (!e.num(0, x) || !e.num(1, y) || !e.num(2, z) || !e.num(3, r))
                return Res::Fail;
            float cam[3], at[3] = {bitsF(x), bitsF(y), bitsF(z)};
            for (int i = 0; i < 3; ++i)
                cam[i] = bitsF(e.rd32(addr::kCameraMatrix + 0x30u + 4u * i));
            e.cond(std::isfinite(cam[0]) && std::isfinite(cam[1]) && std::isfinite(cam[2]) && entityDistance(e, cam, at, bitsF(r)));
            return Res::Ok;
        }
        case 0x0EEA: case 0x0EEB:
        {
            uint32_t h = 0, r = 0, cx = 0, cy = 0, cz = 0;
            if (!e.num(0, h) || !e.num(1, cx) || !e.num(2, cy) || !e.num(3, cz) || !e.num(4, r))
                return Res::Fail;
            float p[3], at[3] = {bitsF(cx), bitsF(cy), bitsF(cz)};
            e.cond(e.entityPos(id == 0x0EEA ? 'c' : 'v', h, p) && entityDistance(e, p, at, bitsF(r)));
            return Res::Ok;
        }
        case 0x0EE4: case 0x0EE5: case 0x0EE6: case 0x0EE7: case 0x0EE8: case 0x0EE9:
        {
            const char ka = id == 0x0EE4 || id == 0x0EE5 || id == 0x0EE6 ? 'c' : id == 0x0EE9 ? 'j' : 'v';
            const char kb = id == 0x0EE4 ? 'c' : id == 0x0EE5 || id == 0x0EE8 ? 'v' : 'j';
            uint32_t a = 0, b = 0, r = 0;
            if (!e.num(0, a) || !e.num(1, b) || !e.num(2, r))
                return Res::Fail;
            float pa[3], pb[3];
            e.cond(e.entityPos(ka, a, pa) && e.entityPos(kb, b, pb) && entityDistance(e, pa, pb, bitsF(r)));
            return Res::Ok;
        }
        case 0x0E72:
        {
            size_t slot = st.lists.size();
            for (size_t i = 0; i < st.used.size(); ++i)
                if (!st.used[i])
                {
                    slot = i;
                    break;
                }
            if (slot >= kMaxLists)
                return fail("more than 64 lists in one script");
            if (slot == st.lists.size())
            {
                st.lists.emplace_back();
                st.used.push_back(true);
            }
            st.lists[slot] = {};
            st.used[slot] = true;
            return e.store(1, static_cast<uint32_t>(slot + 1)) ? Res::Ok : Res::Fail;
        }
        case 0x0E73:
        {
            List *l;
            if (!getList(0, l))
                return Res::Fail;
            *l = {};
            st.used[static_cast<size_t>(l - st.lists.data())] = false;
            return Res::Ok;
        }
        case 0x0E74: case 0x0E7B:
        {
            List *l;
            if (!getList(0, l))
                return Res::Fail;
            if (std::max(l->nums.size(), l->strs.size()) >= kMaxEntries)
                return fail("list with more than 16384 entries");
            if (id == 0x0E74)
            {
                if (!e.num(1, x))
                    return Res::Fail;
                l->nums.push_back(x);
            }
            else
            {
                std::string t;
                if (!e.text(1, t))
                    return Res::Fail;
                l->strs.push_back(t);
            }
            return Res::Ok;
        }
        case 0x0E75: case 0x0E7C:
        {
            List *l;
            if (!getList(0, l))
                return Res::Fail;
            if (id == 0x0E75)
            {
                if (!e.num(1, x))
                    return Res::Fail;
                l->nums.erase(std::remove(l->nums.begin(), l->nums.end(), x), l->nums.end());
            }
            else
            {
                std::string t;
                if (!e.text(1, t))
                    return Res::Fail;
                l->strs.erase(std::remove(l->strs.begin(), l->strs.end(), t), l->strs.end());
            }
            return Res::Ok;
        }
        case 0x0E76: case 0x0E7D:
        {
            List *l;
            uint32_t from = 0, to = 0;
            if (!getList(0, l) || !e.num(1, from) || (id == 0x0E7D && !e.num(2, to)))
                return Res::Fail;
            if (id == 0x0E76)
                to = from;
            // the index applies to the number entries (strings have their own commands); out of range: nothing removed
            if (from <= to && from < l->nums.size())
                l->nums.erase(l->nums.begin() + from, l->nums.begin() + std::min<size_t>(l->nums.size(), static_cast<size_t>(to) + 1));
            return Res::Ok;
        }
        case 0x0E77:
        {
            List *l;
            if (!getList(0, l))
                return Res::Fail;
            return e.store(1, static_cast<uint32_t>(std::max(l->nums.size(), l->strs.size()))) ? Res::Ok : Res::Fail;
        }
        case 0x0E78: case 0x0E7A:
        {
            List *l;
            if (!getList(0, l) || !e.num(1, x))
                return Res::Fail;
            const size_t n = id == 0x0E78 ? l->nums.size() : l->strs.size();
            if (x >= n)
                return fail("list index " + std::to_string(static_cast<int32_t>(x)) + " is outside the list (" + std::to_string(n) + " entries)");
            return (id == 0x0E78 ? e.store(2, l->nums[x]) : e.storeText(2, l->strs[x])) ? Res::Ok : Res::Fail;
        }
        case 0x0E79:
        {
            List *l;
            if (!getList(0, l))
                return Res::Fail;
            *l = {};
            return Res::Ok;
        }
        default:
            return Res::NotMine;
        }
    }
}

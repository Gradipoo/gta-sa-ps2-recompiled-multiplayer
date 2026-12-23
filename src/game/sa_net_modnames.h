// [sa fork] Which mods of another player differ from this one's, by name (sa_net.cpp compareMods only knows that something does). Each game tells who
// comes its mods with scripts, data files or map placements: a number and a name each, a body over sa_coop_bridge. Game thread.
#pragma once

#include "net/protocol.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace gtasa::net::modnames
{
    struct Mod
    {
        std::string name;
        uint32_t sum = 0;
    };
    inline std::vector<Mod> g_mine;
    struct Theirs
    {
        bool known = false;
        std::vector<Mod> mods;
    };
    inline Theirs g_theirs[sa_net::kMaxPlayers];
    constexpr size_t kLongest = 40, kMost = 80;

    // u8 how many, then u32 sum, u8 length, the name
    inline std::vector<uint8_t> body()
    {
        std::vector<uint8_t> b{static_cast<uint8_t>(std::min(g_mine.size(), kMost))};
        for (size_t k = 0; k < b[0]; ++k)
        {
            const Mod &m = g_mine[k];
            for (int s = 0; s < 32; s += 8)
                b.push_back(static_cast<uint8_t>(m.sum >> s));
            b.push_back(static_cast<uint8_t>(m.name.size()));
            b.insert(b.end(), m.name.begin(), m.name.end());
        }
        return b;
    }
    inline void heard(int from, const std::vector<uint8_t> &b)
    {
        Theirs t;
        size_t at = 1;
        for (size_t k = 0; !b.empty() && k < b[0]; ++k)
        {
            if (at + 5 > b.size() || at + 5 + b[at + 4] > b.size() || b[at + 4] > kLongest)
                return;
            Mod m;
            m.sum = b[at] | b[at + 1] << 8 | b[at + 2] << 16 | static_cast<uint32_t>(b[at + 3]) << 24;
            for (size_t c = 0; c < b[at + 4]; ++c)
                if (const char ch = static_cast<char>(b[at + 5 + c]); static_cast<unsigned char>(ch) >= 32 && ch != 127)
                    m.name += ch;
            at += 5u + b[at + 4];
            t.mods.push_back(std::move(m));
        }
        t.known = !b.empty() && at == b.size();
        if (t.known)
            g_theirs[from] = std::move(t);
    }
    // a name that is cut stays whole letters
    inline std::string shortened(std::string s)
    {
        if (s.size() > kLongest)
        {
            size_t n = kLongest;
            while (n && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80)
                --n;
            s.resize(n);
        }
        return s;
    }
    struct Difference
    {
        std::string there, here, other; // only there, only here, another version; empty: none
    };
    inline Difference compare(const std::vector<Mod> &mine, const std::vector<Mod> &theirs)
    {
        const auto list = [](const std::vector<std::string> &v) {
            std::string s;
            for (size_t k = 0; k < v.size() && k < 3; ++k)
                s += (k ? ", " : "") + v[k];
            return v.size() > 3 ? s + " +" + std::to_string(v.size() - 3) : s;
        };
        const auto find = [](const std::vector<Mod> &v, const Mod &m) { return std::find_if(v.begin(), v.end(), [&m](const Mod &o) { return o.name == m.name; }); };
        const auto same = [](const std::vector<Mod> &v, const Mod &m) { return std::any_of(v.begin(), v.end(), [&m](const Mod &o) { return o.sum == m.sum; }); }; // by another folder's name
        std::vector<std::string> there, here, other;
        for (const Mod &m : theirs)
            if (const auto o = find(mine, m); o != mine.end())
            {
                if (o->sum != m.sum)
                    other.push_back(m.name);
            }
            else if (!same(mine, m))
                there.push_back(m.name);
        for (const Mod &m : mine)
            if (find(theirs, m) == theirs.end() && !same(theirs, m))
                here.push_back(m.name);
        return {list(there), list(here), list(other)};
    }
}

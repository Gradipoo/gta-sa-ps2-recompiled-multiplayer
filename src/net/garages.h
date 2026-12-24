// [sa fork] Where the garages of the map are, from the `grge` lines of the disc's text .ipl files (sa_net_garage.h):
//   x, y, z, x2, y2, x3, y3, ceiling, door, type, name
// one corner of the floor, the ends of the two sides that begin there, how high it is. A line whose sides are not about at right angles is
// not what we take it for: it is left out and counted.
#pragma once

#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>
#include <string>
#include <vector>

namespace sa_net
{
    struct Garage
    {
        float at[3], side[2][2], top;
        int type;
        std::string name;

        bool holds(const float p[3]) const
        {
            if (!(p[2] >= at[2] - 1.0f && p[2] <= top + 1.0f)) // a low car's middle, a floor that is not quite where the line says
                return false;
            const float x = p[0] - at[0], y = p[1] - at[1];
            for (const auto &s : side)
                if (const float along = x * s[0] + y * s[1]; !(along >= 0.0f && along <= s[0] * s[0] + s[1] * s[1]))
                    return false;
            return true;
        }
    };

    // adds the garages of one file; `odd`: lines of the section that are none
    inline void readGarages(const std::string &file, std::vector<Garage> &out, int &odd)
    {
        std::istringstream lines(file);
        bool in = false;
        for (std::string line; std::getline(lines, line);)
        {
            line.erase(std::min(std::min(line.find('#'), line.find("//")), line.size()));
            std::replace(line.begin(), line.end(), ',', ' ');
            std::istringstream words(line);
            words.imbue(std::locale::classic());
            std::string first;
            if (!(words >> first))
                continue;
            if (first == "grge" || first == "GRGE" || first == "end" || first == "END")
            {
                in = first[0] == 'g' || first[0] == 'G';
                continue;
            }
            if (!in)
                continue;
            words.clear(), words.str(line);
            float v[8] = {};
            for (float &f : v)
                words >> f;
            int door = 0;
            Garage g;
            words >> door >> g.type;
            const bool read = !words.fail();
            words >> g.name;
            g.at[0] = v[0], g.at[1] = v[1], g.at[2] = v[2], g.top = v[7];
            g.side[0][0] = v[3] - v[0], g.side[0][1] = v[4] - v[1], g.side[1][0] = v[5] - v[0], g.side[1][1] = v[6] - v[1];
            const float a = std::hypot(g.side[0][0], g.side[0][1]), b = std::hypot(g.side[1][0], g.side[1][1]);
            const float slant = std::fabs(g.side[0][0] * g.side[1][0] + g.side[0][1] * g.side[1][1]);
            if (read && a > 1.0f && b > 1.0f && a < 300.0f && b < 300.0f && slant < 0.2f * a * b && g.top > g.at[2])
                out.push_back(g);
            else
                ++odd;
        }
    }
}

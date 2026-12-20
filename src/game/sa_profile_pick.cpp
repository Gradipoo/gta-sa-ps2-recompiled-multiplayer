// [sa] See sa_profile_pick.h.
#include "game/sa_profile_pick.h"
#include "util/str.h" // sa_util string helpers

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace gtasa::profile
{
    namespace
    {
        // The same keys in every profile, so switching from one to another leaves nothing of the last behind.
        // display.vsync 1: frames wait for the panel's refresh (even pacing of the 30 fps game frames on a phone, no
        // queue of finished frames thrown away). display.msaa 1 = off. Densities: the PS2's 100% on Battery; the
        // desktop's defaults (175 / 150 / 125) only on High.
        const std::vector<Value> kBatteryValues = {
            {"display.frame_cap", 30},       {"display.vsync", 1},        {"display.scale", 1},
            {"display.msaa", 1},             {"display.aniso", 0},        {"graphics.view_distance", 100},
            {"graphics.lod_distance", 100},  {"game.traffic_density", 100}, {"game.ped_density", 100},
            {"game.spawn_distance", 100},    {"graphics.grass", 2},
        };
        const std::vector<Value> kBalancedValues = {
            {"display.frame_cap", 30},       {"display.vsync", 1},        {"display.scale", 2},
            {"display.msaa", 1},             {"display.aniso", 2},        {"graphics.view_distance", 100},
            {"graphics.lod_distance", 100},  {"game.traffic_density", 125}, {"game.ped_density", 125},
            {"game.spawn_distance", 100},    {"graphics.grass", 1},
        };
        const std::vector<Value> kHighValues = {
            {"display.frame_cap", 60},       {"display.vsync", 1},        {"display.scale", 2},
            {"display.msaa", 1},             {"display.aniso", 4},        {"graphics.view_distance", 125},
            {"graphics.lod_distance", 125},  {"game.traffic_density", 175}, {"game.ped_density", 150},
            {"game.spawn_distance", 125},    {"graphics.grass", 1},
        };

        using sa_util::lower; // util/str.h

        // the first number after `word` in `s` ("adreno (tm) 840" -> 840), or 0
        int numberAfter(const std::string &s, const char *word)
        {
            size_t at = s.find(word);
            if (at == std::string::npos)
                return 0;
            at += std::char_traits<char>::length(word);
            while (at < s.size() && !std::isdigit(static_cast<unsigned char>(s[at])))
            {
                if (s[at] != ' ' && s[at] != '(' && s[at] != ')' && s[at] != 't' && s[at] != 'm' && s[at] != '-' && s[at] != 'g')
                    return 0; // another word in between
                ++at;
            }
            return std::atoi(s.c_str() + at);
        }

        // `lowEnd` (when given): the GPU is a known low-end class, the one `isKnownLowEndGpu` reports. Narrower than "lands on
        // Battery" on purpose: Battery also takes low memory, software renderers, PowerVR and Mali of unknown size.
        Level gpuLevel(const std::string &name, std::string &family, bool *lowEnd = nullptr)
        {
            const std::string n = lower(name);
            if (n.find("adreno") != std::string::npos)
            {
                const int m = numberAfter(n, "adreno");
                family = m ? "Adreno " + std::to_string(m) : "Adreno";
                if (lowEnd)
                    *lowEnd = m > 0 && m < 620; // 610 / 612 / 619 ...: the entry 6xx; 630 and up are not called slow
                if (m >= 730)
                    return kHigh; // Snapdragon 8 Gen 2 and newer (740, 750, 830, 840, ...)
                if (m >= 640 || (m >= 700 && m < 730))
                    return kBalanced; // 8 Gen 1 / 888 / 865 class, the 7xx mid range
                return m ? kBattery : kBalanced; // 610 / 619 ...; an unknown Adreno: the middle
            }
            if (n.find("immortalis") != std::string::npos)
            {
                family = "Immortalis";
                return kHigh;
            }
            if (n.find("mali") != std::string::npos)
            {
                const int m = numberAfter(n, "mali");
                family = m ? "Mali-G" + std::to_string(m) : "Mali";
                // Mali-G31 / G51 / G52 / G57 (a run: one G52 MC2, about 5 fps): the small Bifrost and early Valhall parts. Needs
                // the "-g" (the old Mali-T and Mali-4xx names carry other numbers) and not G6x / G7x, which are not called slow.
                if (lowEnd)
                    *lowEnd = n.find("mali-g") != std::string::npos && m >= 30 && m < 60;
                // G710 / G715 / G720 / G925 (3 digits, 7xx and up) and G77 / G78 (2 digits): the big ones
                if ((m >= 700 && m < 1000) || m == 77 || m == 78)
                    return kBalanced;
                return kBattery;
            }
            if (n.find("xclipse") != std::string::npos)
            {
                family = "Xclipse";
                return kBalanced;
            }
            if (n.find("powervr") != std::string::npos)
            {
                family = "PowerVR";
                return kBattery;
            }
            if (n.find("apple") != std::string::npos)
            {
                family = "Apple";
                // iPad / Mac M-series: High; A-series (A14 ... A17 Pro) Balanced
                const bool mSeries = n.find("apple m") != std::string::npos;
                return mSeries ? kHigh : kBalanced;
            }
            if (n.find("swiftshader") != std::string::npos || n.find("llvmpipe") != std::string::npos)
            {
                family = "software renderer";
                return kBattery;
            }
            family = name.empty() ? "unknown GPU" : name;
            return kBalanced;
        }
    }

    const char *name(Level level)
    {
        switch (level)
        {
        case kBattery:
            return "Battery";
        case kBalanced:
            return "Balanced";
        case kHigh:
            return "High";
        default:
            return "Custom";
        }
    }

    const std::vector<Value> &values(Level level)
    {
        return level == kBattery ? kBatteryValues : level == kHigh ? kHighValues : kBalancedValues;
    }

    std::vector<Value> extFramegenValues(int cap, bool hideTouch)
    {
        return {
            {"display.frame_cap", cap == 60 ? 60 : 30}, // a fixed rate, never "Unlimited" / "Match display" (uneven for the capture)
            {"display.vsync", 1},                       // frames wait for the panel: even frame times, nothing thrown away
            {"display.frame_interp", 0},                // the game's own in-between frames would fight the app's
            {"display.upscaler", 0},                    // the app does the scaling: one scaler at a time
            {"display.render_pct", 100},
            {"display.scale", 1},                       // the original's resolution: the app's input, the cheapest for the GPU
            {"display.msaa", 1},                        // off
            {"touch.mode", hideTouch ? 2 : 0},          // Off / Auto: the buttons would be interpolated with the picture
        };
    }

    bool isKnownLowEndGpu(const std::string &gpuName)
    {
        std::string family;
        bool lowEnd = false;
        gpuLevel(gpuName, family, &lowEnd);
        return lowEnd;
    }

    int startScale(const std::string &gpuName, uint64_t cardMb, int windowW, int windowH)
    {
        constexpr int kDefault = 2, kMatchWindow = 0;
        const std::string n = lower(gpuName);
        const bool appleM = n.find("apple m") != std::string::npos;
        const bool appleBig = appleM && (n.find("pro") != std::string::npos || n.find("max") != std::string::npos || n.find("ultra") != std::string::npos);
        // (a card reports a little less than its name says: 10 GB as 10053, 6 GB as 5957, 2 GB as 1991)
        const int tier = cardMb >= 9500 ? 3 : appleBig || cardMb >= 5800 ? 2 : appleM || cardMb >= 1900 ? 1 : 0;
        if (!tier || windowW <= 0 || windowH <= 0)
            return kDefault;
        constexpr int64_t kMatchUpTo[] = {0, 1920 * 1200, 2560 * 1600, 4096 * 2400};
        return int64_t(windowW) * windowH <= kMatchUpTo[tier] ? kMatchWindow : tier == 1 ? 3 : 4;
    }

    Pick recommend(const std::string &gpuName, uint64_t ramMb)
    {
        Pick p;
        std::string family;
        p.level = gpuLevel(gpuName, family);
        // the memory: High wants 8 GB (the bigger textures and the denser streets), Balanced 6 GB (4 GB tablets: Battery)
        if (ramMb && ramMb < 7000 && p.level > kBalanced)
            p.level = kBalanced;
        if (ramMb && ramMb < 5000 && p.level > kBattery)
            p.level = kBattery;
        char text[96];
        if (ramMb)
            std::snprintf(text, sizeof(text), "%s, %.0f GB", family.c_str(), ramMb / 1024.0);
        else
            std::snprintf(text, sizeof(text), "%s", family.c_str());
        p.reason = text;
        return p;
    }
}

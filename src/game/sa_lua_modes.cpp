// [sa] See sa_lua_modes.h.
#include "game/sa_lua_modes.h"

#include "util/crc32.h"
#include "util/kv.h"
#include "util/str.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace gtasa::lua
{
    namespace
    {
        uint32_t crcOf(const std::string &s, uint32_t from = 0) { return sa_util::crc32(reinterpret_cast<const uint8_t *>(s.data()), s.size(), from); }
        // the Lua string that starts at text[at] == '"'; `at` goes behind it. Only \" \\ and \n, what a translation needs
        bool luaString(const std::string &text, size_t &at, std::string &out)
        {
            out.clear();
            if (at >= text.size() || text[at] != '"')
                return false;
            for (++at; at < text.size() && text[at] != '\n'; ++at)
            {
                if (text[at] == '"')
                    return ++at, true;
                if (text[at] == '\\' && at + 1 < text.size())
                    ++at, out += text[at] == 'n' ? '\n' : text[at];
                else
                    out += text[at];
            }
            return false;
        }
    }

    int32_t modeId(const std::string &folder) { return static_cast<int32_t>(crcOf(sa_util::lower(folder))); }

    int32_t modeSum(Files scripts)
    {
        std::sort(scripts.begin(), scripts.end());
        uint32_t crc = 0;
        for (auto &[name, text] : scripts)
        {
            if (!sa_util::endsWith(name, ".lua") || sa_util::startsWith(sa_util::leafName(name), "words_"))
                continue;
            text.erase(std::remove(text.begin(), text.end(), '\r'), text.end()); // the same file, written on Windows
            crc = crcOf(text, crcOf(name + '\n', crc));
        }
        return static_cast<int32_t>(crc);
    }

    bool readMode(const std::string &folder, const std::string &ini, const Files &scripts, Mode &out)
    {
        out = Mode{};
        out.folder = out.name = folder;
        bool players = false;
        for (const std::string &line : sa_util::split(ini, '\n'))
        {
            std::string k, v;
            const std::string clean = sa_util::trim(line);
            if (!clean.empty() && clean[0] == '[')
                break; // [settings] and the rest
            if (clean.empty() || clean[0] == ';' || clean[0] == '#' || !sa_util::splitLine(clean, k, v))
                continue;
            k = sa_util::lower(k);
            if (k == "name" && !v.empty())
                out.name = v.substr(0, 80);
            else if (k == "author")
                out.author = v.substr(0, 80);
            else if (k == "version")
                out.version = v.substr(0, 40);
            else if (k == "description")
                out.about = v.substr(0, 300);
            else if (k == "license" || k == "licence")
                out.licence = v.substr(0, 80);
            else if (k == "players")
            {
                const size_t dash = v.find('-');
                out.least = std::atoi(v.c_str()), out.most = dash == std::string::npos ? out.least : std::atoi(v.c_str() + dash + 1);
                players = out.least >= 2 && out.least <= out.most && out.most <= 8;
            }
        }
        out.id = modeId(folder), out.sum = modeSum(scripts);
        return players;
    }

    std::string inWords(const std::string &words, const std::string &english)
    {
        for (size_t at = 0; (at = words.find("[\"", at)) != std::string::npos;)
        {
            std::string key, value;
            ++at;
            if (!luaString(words, at, key) || key != english)
                continue;
            at = words.find('"', at);
            if (at != std::string::npos && luaString(words, at, value) && !value.empty())
                return value;
            break;
        }
        return english;
    }

    Files filesOf(const std::string &folder)
    {
        Files out;
        for (const ModeFile *f = kModeFiles; f->mode; ++f)
            if (folder == f->mode)
                out.emplace_back(f->name, f->text);
        return out;
    }

    const std::vector<Mode> &builtinModes()
    {
        static const std::vector<Mode> modes = [] {
            std::vector<Mode> out;
            for (const ModeFile *f = kModeFiles; f->mode; ++f)
                if (Mode m; std::strcmp(f->name, "mod.ini") == 0 && readMode(f->mode, f->text, filesOf(f->mode), m))
                    out.push_back(m);
            return out;
        }();
        return modes;
    }

    const char *libFile(const std::string &name)
    {
        for (const BuiltinFile *f = kLibFiles; f->name; ++f)
            if (name == f->name)
                return f->text;
        return nullptr;
    }
}

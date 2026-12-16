// [sa] The text a host sends to friends and they paste: in the launcher's Multiplayer page and on the game's (docs/MULTIPLAYER.md).
//
//   Join my San Andreas game (version 0.1.2)
//   Address: 192.168.1.20:7777 or 100.101.102.103:7777
//   Code: ABCD2345
//
// It may come back with anything around it (a chat's name and time, quote marks, one line instead of three). What is read: up to
// kInviteAddresses addresses, the code and the version. All of them are tried in their order, so nobody has to know which one fits.
// The words are the same in every language, or the other side could not read them.
#pragma once

#include "net/seal.h"
#include "net/udp.h"

#include <algorithm>
#include <cctype>
#include <random>
#include <string>
#include <vector>

namespace sa_net
{
    inline constexpr size_t kInviteAddresses = 4;

    struct Invite
    {
        std::vector<Address> at; // the host's addresses, the likeliest first
        std::string code;        // cleanCode(); "": the game is open to everybody who knows the address
        std::string version;     // "" when the text does not say
    };

    inline std::string inviteText(const Invite &i)
    {
        std::string t = "Join my San Andreas game" + (i.version.empty() ? std::string() : " (version " + i.version + ")") + "\nAddress: ";
        for (size_t k = 0; k < i.at.size() && k < kInviteAddresses; ++k)
            t += (k ? " or " : "") + addressText(i.at[k]);
        return t + (i.code.empty() ? std::string() : "\nCode: " + i.code);
    }

    // A new join code: eight letters and digits that are not mistaken for each other (no 0 O 1 I L).
    inline std::string freshCode()
    {
        static const char kLetters[] = "23456789ABCDEFGHJKMNPQRSTUVWXYZ";
        std::random_device random;
        std::uniform_int_distribution<size_t> pick(0, sizeof kLetters - 2);
        std::string c;
        while (c.size() < 8)
            c += kLetters[pick(random)];
        return c;
    }

    // False: no address in it. `text` is whatever was in the clipboard: only its first 2000 bytes are looked at.
    inline bool parseInvite(const std::string &text, Invite &out)
    {
        out = {};
        std::vector<std::string> words(1);
        for (char c : text.substr(0, 2000))
        {
            if (std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == ':' || c == '-')
                words.back() += c;
            else if (!words.back().empty())
                words.emplace_back();
        }
        const auto is = [](std::string w, const char *what) {
            while (!w.empty() && w.back() == ':')
                w.pop_back();
            std::transform(w.begin(), w.end(), w.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return w == what;
        };
        for (size_t k = 0; k < words.size(); ++k)
        {
            std::string w = words[k];
            while (!w.empty() && (w.back() == '.' || w.back() == ':'))
                w.pop_back();
            if (Address a; parseAddress(w, false, a) || (std::count(w.begin(), w.end(), '.') == 3 && parseAddress(w + ":7777", false, a)))
            {
                if (out.at.size() < kInviteAddresses && std::find(out.at.begin(), out.at.end(), a) == out.at.end())
                    out.at.push_back(a);
            }
            else if (is(w, "code") && k + 1 < words.size() && out.code.empty())
                out.code = cleanCode(words[k + 1]);
            else if (is(w, "version") && k + 1 < words.size() && out.version.empty())
                out.version = words[k + 1].substr(0, 16);
        }
        return !out.at.empty();
    }
}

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
#include <cstdint>
#include <cstring>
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
        bool fromJoinCode = false; // [sa fork] read from one of our join codes (joinCodeText): its code is the one to use
    };

    // [sa fork] Our join code: the host's internet address (what the router opened, game/sa_portmap.h) as 10 letters, then the host's
    // secret code, so a friend in another home types one thing and nothing is looked up anywhere (this fork has no meeting point):
    //   ABCDE-FGH23            an open game
    //   ABCDE-FGH23-K7M2-PQRS  a game with a code
    // The address part is 48 bits in an alphabet without 0 O 1 I (typed 0 / O and 1 / I are read as Q and L).
    inline constexpr char kAddressLetters[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    inline std::string addressCode(const Address &a)
    {
        uint64_t v = (static_cast<uint64_t>(a.ip) << 16) | a.port;
        std::string out(10, 'A');
        for (int i = 9; i >= 0; --i)
            out[static_cast<size_t>(i)] = kAddressLetters[v & 31u], v >>= 5;
        return out.substr(0, 5) + "-" + out.substr(5);
    }
    inline std::string joinCodeText(const Address &publicAt, const std::string &code)
    {
        const std::string c = cleanCode(code);
        std::string t = addressCode(publicAt);
        if (!c.empty())
            for (size_t k = 0; k < c.size(); k += 4)
                t += "-" + c.substr(k, 4);
        return t;
    }
    // False: not one of our join codes. Wants the dash after the first five letters ("ABCDE-..."), so a word of a message is not
    // taken for one.
    inline bool parseJoinCode(const std::string &word, Address &at, std::string &code)
    {
        if (word.size() < 11 || word[5] != '-')
            return false;
        std::string clean;
        for (char c : word)
        {
            if (c == '-' || c == ' ')
                continue;
            if (c >= 'a' && c <= 'z')
                c = static_cast<char>(c - 'a' + 'A');
            clean += c;
        }
        if (clean.size() != 10 && clean.size() != 18 && clean.size() != 22)
            return false;
        uint64_t v = 0;
        for (size_t k = 0; k < 10; ++k)
        {
            char c = clean[k];
            if (c == '0' || c == 'O')
                c = 'Q';
            if (c == '1' || c == 'I')
                c = 'L';
            const char *p = std::strchr(kAddressLetters, c);
            if (!p || !c)
                return false;
            v = (v << 5) | static_cast<uint64_t>(p - kAddressLetters);
        }
        at = {static_cast<uint32_t>(v >> 16), static_cast<uint16_t>(v & 0xFFFFu)};
        code = cleanCode(clean.substr(10));
        return at.ip != 0 && at.port != 0;
    }

    inline std::string inviteText(const Invite &i)
    {
        std::string t = "Join my San Andreas game" + (i.version.empty() ? std::string() : " (version " + i.version + ")") + "\nAddress: ";
        for (size_t k = 0; k < i.at.size() && k < kInviteAddresses; ++k)
            t += (k ? " or " : "") + addressText(i.at[k]);
        return t + (i.code.empty() ? std::string() : "\nCode: " + i.code);
    }

    // A new join code: eight letters and digits that are not mistaken for each other (no 0 O 1 I L).
    // For friends on the internet twelve of them (net/meet_address.h says why).
    inline std::string freshCode(size_t letters = 8)
    {
        static const char kLetters[] = "23456789ABCDEFGHJKMNPQRSTUVWXYZ";
        std::random_device random;
        std::uniform_int_distribution<size_t> pick(0, sizeof kLetters - 2);
        std::string c;
        while (c.size() < letters)
            c += kLetters[pick(random)];
        return c;
    }

    // A code for the internet runs out after an hour, so one that got into wrong hands does not open every later game. `made`, `now`: seconds since 1970
    // (net.codetime in sa.ini). The seconds it is still good; 0: too old, or a time that is missing or lies ahead
    inline constexpr int64_t kCodeSeconds = 3600;
    inline int64_t codeSecondsLeft(int64_t made, int64_t now)
    {
        if (made <= 0 || made > now + 600 || now - made >= kCodeSeconds)
            return 0;
        return std::min(kCodeSeconds, kCodeSeconds - (now - made));
    }

    // "ABCD-2345-EFGH": easier to read out; cleanCode() takes the dashes away again
    inline std::string codeText(std::string code)
    {
        if (code.size() == 8 || code.size() == 12)
            for (size_t at = code.size() - 4; at > 0; at -= 4)
                code.insert(at, "-");
        return code;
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
            Address jcAt;
            std::string jc;
            if (out.at.empty() && parseJoinCode(w, jcAt, jc)) // [sa fork] one of our join codes
            {
                out.at.push_back(jcAt);
                out.code = jc;
                out.fromJoinCode = true;
            }
            else if (Address a; parseAddress(w, false, a) || (std::count(w.begin(), w.end(), '.') == 3 && parseAddress(w + ":7777", false, a)))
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

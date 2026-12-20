// [sa] Co-op mods the host switches for everyone: see sa_coopmods.h.
#include "game/sa_coopmods.h"

#include "game/sa_trainer.h"

#include "runtime/ps2_control.h"
#include "util/strfmt.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <mutex>

namespace gtasa::coopmods
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        constexpr int kEveryMs = 1000, kChangeRepeats = 3;

        std::atomic<uint16_t> g_local{0};      // this game's own switches
        std::atomic<int> g_keys[kModCount] = {}; // each mod's key (setKey)
        std::mutex g_mu;                       // the rest
        bool g_online = false, g_host = false;
        uint16_t g_hostBits = 0;               // a joiner: the host's list
        uint16_t g_mismatch = 0;               // ... the mods whose version differs from the host's (they sit out)
        bool g_heardAny = false;               // ... heard in this game (kept until this game leaves)
        uint32_t g_seq = 0, g_lastSeq = 0, g_sent = 0, g_received = 0;
        uint16_t g_sentBits = 0xFFFF;
        int g_burst = 0;
        Clock::time_point g_sentAt{};

        struct Switch
        {
            std::function<bool(bool, std::string &)> set;
            std::function<bool()> available;
        };
        Switch g_switches[kModCount];

        bool decidesLocked() { return g_online && !g_host && g_heardAny; }
        uint16_t runBitsLocked() { return (uint16_t)(g_hostBits & ~g_mismatch); } // a joiner: what runs here
    }

    const char *name(int mod)
    {
        static const char *const k[] = {"Emotes", "CJ Trash Talk", "Wingman"};
        return mod >= 0 && mod < kModCount ? k[mod] : "-";
    }
    const char *word(int mod)
    {
        static const char *const k[] = {"emotes", "trashtalk", "wingman"};
        return mod >= 0 && mod < kModCount ? k[mod] : "-";
    }

    void setLocal(int mod, bool on)
    {
        if (mod < 0 || mod >= kModCount)
            return;
        uint16_t v = g_local.load();
        while (!g_local.compare_exchange_weak(v, on ? (uint16_t)(v | 1u << mod) : (uint16_t)(v & ~(1u << mod))))
        {
        }
    }
    bool local(int mod) { return mod >= 0 && mod < kModCount && (g_local.load() >> mod & 1u); }

    bool on(int mod, bool fallback)
    {
        if (mod < 0 || mod >= kModCount)
            return false;
        std::lock_guard<std::mutex> lock(g_mu);
        if (!g_online || g_host)
            return local(mod);
        return g_heardAny ? (runBitsLocked() >> mod & 1u) != 0 : fallback;
    }
    void setKey(int mod, int k)
    {
        if (mod >= 0 && mod < kModCount)
            g_keys[mod].store(k);
    }
    int key(int mod) { return mod >= 0 && mod < kModCount ? g_keys[mod].load() : 0; }
    bool hostDecides()
    {
        std::lock_guard<std::mutex> lock(g_mu);
        return decidesLocked();
    }
    bool compatible(int mod)
    {
        if (mod < 0 || mod >= kModCount)
            return false;
        std::lock_guard<std::mutex> lock(g_mu);
        return !decidesLocked() || !(g_mismatch >> mod & 1u);
    }

    void registerSwitch(int mod, std::function<bool(bool, std::string &)> set, std::function<bool()> available)
    {
        if (mod >= 0 && mod < kModCount)
            g_switches[mod] = {std::move(set), std::move(available)};
    }
    bool available(int mod) { return mod >= 0 && mod < kModCount && g_switches[mod].available && g_switches[mod].available(); }
    std::string flip(int mod, bool want)
    {
        if (mod < 0 || mod >= kModCount || !g_switches[mod].set)
            return "unknown mod";
        if (hostDecides())
            return "the host decides";
        std::string why;
        if (!g_switches[mod].set(want, why))
            return why.empty() ? "cannot change it" : why;
        setLocal(mod, want); // the page shows it at once; the mod reads its setting again within a second
        return "";
    }

    void netTick(bool online, bool host, int myId, std::vector<Packet> &toAll)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        const bool was = g_online && !g_host;
        g_online = online && myId >= 0, g_host = host;
        if (!g_online || (was && host))
            g_heardAny = false, g_hostBits = 0, g_mismatch = 0, g_lastSeq = 0;
        if (!g_online || !host)
            return;
        const uint16_t bits = g_local.load();
        const auto now = Clock::now();
        if (bits != g_sentBits)
            g_burst = kChangeRepeats, g_sentBits = bits;
        if (g_burst <= 0 && now - g_sentAt < std::chrono::milliseconds(kEveryMs))
            return;
        if (g_burst > 0)
            --g_burst;
        g_sentAt = now;
        const ListMsg m{1, (uint8_t)kModCount, bits, ++g_seq};
        Packet p((const uint8_t *)&m, (const uint8_t *)&m + sizeof m);
        p.insert(p.end(), std::begin(kVersions), std::end(kVersions));
        toAll.push_back(std::move(p));
        ++g_sent;
    }

    void netReceived(int from, const uint8_t *body, size_t n)
    {
        ListMsg m;
        if (from != 0 || n < sizeof m || body[0] != 1)
            return;
        std::memcpy(&m, body, sizeof m);
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_host || !g_online)
            return;
        // a much lower number: the host started a new game
        if (g_heardAny && m.seq <= g_lastSeq && m.seq + 1000 >= g_lastSeq)
            return;
        g_lastSeq = m.seq;
        // mods the host does not know about (an older host) count as off
        const uint16_t known = (uint16_t)((1u << std::min<int>(m.count, 16)) - 1u);
        g_hostBits = (uint16_t)(m.bits & known);
        // the host's version of each mod both games know (none sent: an older host, version 1)
        const bool hasVersions = n >= sizeof m + m.count;
        uint16_t mismatch = 0;
        for (int i = 0; i < std::min<int>(m.count, kModCount); ++i)
            if ((hasVersions ? body[sizeof m + i] : (uint8_t)1) != kVersions[i])
                mismatch |= (uint16_t)(1u << i);
        g_mismatch = mismatch;
        g_heardAny = true;
        ++g_received;
    }

    namespace
    {
        std::string statusText()
        {
            std::lock_guard<std::mutex> lock(g_mu);
            const bool decides = decidesLocked();
            std::string out = sa_str::fmt<200>("ok online=%d host=%d host_decides=%d local=%u host_bits=%u mismatch=%u sent=%u received=%u", g_online ? 1 : 0,
                                               g_host ? 1 : 0, decides ? 1 : 0, (unsigned)g_local.load(), (unsigned)g_hostBits, (unsigned)g_mismatch, g_sent, g_received);
            for (int m = 0; m < kModCount; ++m)
            {
                const bool l = (g_local.load() >> m & 1u) != 0;
                const bool eff = (!g_online || g_host) ? l : decides ? (runBitsLocked() >> m & 1u) != 0 : (m == kEmotes && l); // the joiners' fallback
                out += sa_str::fmt<48>(" %s=%d", word(m), eff ? 1 : 0);
            }
            return out;
        }

        // a joiner: say when the host switches a mod, and when a mod the host has on sits out here (another version) (game thread)
        uint16_t g_shownBits = 0, g_shownSitOut = 0;
        bool g_shownValid = false;
        void frame()
        {
            uint16_t bits, mismatch;
            bool decides;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                decides = decidesLocked();
                bits = g_hostBits, mismatch = g_mismatch;
            }
            if (!decides)
            {
                g_shownValid = false, g_shownSitOut = 0;
                return;
            }
            const uint16_t sitOut = (uint16_t)(bits & mismatch);
            for (int m = 0; m < kModCount; ++m)
                if ((sitOut & ~g_shownSitOut) >> m & 1u)
                    trainer::showToast(sa_str::fmt<96>("%s is off here: the host has another version of it", name(m)), 4.0f);
                else if (g_shownValid && ((bits ^ g_shownBits) & ~mismatch) >> m & 1u)
                    trainer::showToast(sa_str::fmt<64>("The host turned %s %s", name(m), (bits >> m & 1u) ? "on" : "off"), 3.0f);
            g_shownBits = bits, g_shownSitOut = sitOut, g_shownValid = true;
        }
    }

    void install()
    {
        trainer::addFrameCallback(frame);
        ps2control::addCommand("coopmods", [](const std::string &args, ps2control::Reply reply) {
            char verb[16] = {}, a1[24] = {}, a2[16] = {};
            std::sscanf(args.c_str(), "%15s %23s %15s", verb, a1, a2);
            const std::string v = verb;
            if (v == "set")
            {
                int mod = -1;
                for (int m = 0; m < kModCount; ++m)
                    if (!std::strcmp(a1, word(m)))
                        mod = m;
                const std::string want = a2;
                if (mod < 0 || (want != "on" && want != "off"))
                    return reply("error usage: coopmods set emotes|trashtalk|wingman on|off");
                const std::string why = flip(mod, want == "on");
                return reply(why.empty() ? statusText() : "error " + why);
            }
            if (v.empty() || v == "status")
                return reply(statusText());
            reply("error usage: coopmods [status] | set emotes|trashtalk|wingman on|off");
        });
    }
}

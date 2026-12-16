#pragma once
// [sa] Co-op looks (sa_puppet.cpp): when CClothes::RebuildPlayer may run, and the looks held back until then.
// RebuildPlayer loads CLOTHES.NM into the one region the 8 .NM overlays share and unloads it after. A cutscene keeps CUTSCENE.NM
// there while it is loaded or playing and its script calls into it (0x30F910 -> 0x890010). The game's own rebuild for a cutscene
// (fn_003044B0) loads CUTSCENE.NM again after it; a co-op look does not, so the cutscene's next call lands on nothing and the game
// thread stops (FREEZEA). The job decides when it would call the game, not when it is queued: a cutscene starts with the game's
// own CLOTHES.NM load and then CUTSCENE.NM, so a look queued in between would run with the cutscene loaded.
#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace sa_lookgate
{
    // `overlay`: sa_overlays::activeName() ("" when none is loaded); `menuUp`: the front end is up (addr::kMenuActive)
    inline bool rebuildMayRun(const std::string &overlay, bool menuUp)
    {
        if (overlay.empty() || overlay == "clothes.nm")
            return true;
        if (overlay == "cutscene.nm")
            return false; // a cutscene is loaded or playing: it calls into it until it unloads it
        return !menuUp;   // MC.NM and the rest stay loaded after use (the game's own rebuild replaces them); in the front end
                          // (saving, loading) they may be in use
    }

    // The held-back rebuilds: one per key (the latest wins; the one it replaces gets its `cancel`), taken in the order their latest
    // was put. Not locked: the caller holds its own mutex.
    class Pending
    {
    public:
        using Fn = std::function<void()>;
        // returns the replaced one's cancel (call it outside the caller's lock), or an empty Fn
        Fn put(int64_t key, Fn run, Fn cancel)
        {
            Fn replaced;
            auto it = m_entries.find(key);
            if (it != m_entries.end())
                replaced = std::move(it->second.cancel);
            m_entries[key] = Entry{++m_seq, std::move(run), std::move(cancel)};
            return replaced;
        }
        std::vector<Fn> take()
        {
            std::vector<std::pair<uint64_t, Fn>> order;
            order.reserve(m_entries.size());
            for (auto &kv : m_entries)
                order.emplace_back(kv.second.seq, std::move(kv.second.run));
            m_entries.clear();
            std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
            std::vector<Fn> out;
            out.reserve(order.size());
            for (auto &o : order)
                out.push_back(std::move(o.second));
            return out;
        }
        size_t size() const { return m_entries.size(); }
        bool empty() const { return m_entries.empty(); }

    private:
        struct Entry
        {
            uint64_t seq = 0;
            Fn run, cancel;
        };
        std::map<int64_t, Entry> m_entries;
        uint64_t m_seq = 0;
    };
}

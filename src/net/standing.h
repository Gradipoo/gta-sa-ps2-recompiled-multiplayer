// [sa fork] What the others send while this game stands still (the pause menu, a loading screen). The session's queue holds 512 events and refuses
// the rest; on the host that also stopped what guests send each other. So they are taken out here meanwhile, and the next frame gets what
// still matters: of what is said again and again only the newest, no old shots, hits or shoves.
#pragma once

#include "net/protocol.h"

#include <algorithm>
#include <cstdint>
#include <deque>

namespace sa_net
{
    class Standing
    {
    public:
        enum class Kind : uint8_t
        {
            Keep,   // each one counts (a car taken, a person's death)
            Latest, // a state in one or more parts: a new one's first part replaces the older ones of that sender, id and `sub`
            Chat,   // each one counts a little: the first to go when there are too many
            Stale   // means nothing a moment later
        };
        static constexpr size_t kMost = 1024;

        // `sub`: which of several states that travel under one id. Only the first part says so: the later ones go with it.
        void add(const ModEvent &e, Kind kind, bool firstPart, uint16_t sub = 0)
        {
            if (kind == Kind::Stale)
                return;
            if (!firstPart)
            {
                sub = kNoSub; // its beginning came before this game stood still
                if (const auto begun = std::find_if(m_all.rbegin(), m_all.rend(), [&](const Held &h) { return h.e.from == e.from && h.e.id == e.id; }); begun != m_all.rend())
                    kind = begun->kind, sub = begun->sub;
            }
            if (kind == Kind::Latest && firstPart)
                m_all.erase(std::remove_if(m_all.begin(), m_all.end(), [&](const Held &h) { return h.kind == Kind::Latest && h.e.from == e.from && h.e.id == e.id && h.sub == sub; }), m_all.end());
            if (m_all.size() >= kMost)
            {
                const auto chat = std::find_if(m_all.begin(), m_all.end(), [](const Held &h) { return h.kind == Kind::Chat; });
                m_all.erase(chat != m_all.end() ? chat : m_all.begin());
            }
            m_all.push_back({e, kind, sub});
        }
        bool take(ModEvent &out)
        {
            if (m_all.empty())
                return false;
            out = m_all.front().e;
            m_all.pop_front();
            return true;
        }
        void clear() { m_all.clear(); }
        size_t size() const { return m_all.size(); }

    private:
        struct Held
        {
            ModEvent e;
            Kind kind;
            uint16_t sub;
        };
        static constexpr uint16_t kNoSub = 0xFFFF;
        std::deque<Held> m_all;
    };
}

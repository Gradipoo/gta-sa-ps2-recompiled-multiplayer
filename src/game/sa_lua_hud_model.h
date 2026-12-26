// [sa] What Lua scripts draw on the HUD (docs/MODS.md "Drawing"): the store the game thread fills and the overlay reads,
// and the mapping from the script's 640 x 448 space to the screen. Header-only standard C++ (no Dear ImGui, no game
// code), so tests/lua_hud checks it without a window. sa_lua_hud.cpp draws it, sa_lua.cpp fills it.
//
// Script coordinates: x 0..640, y 0..448, the console's picture (shown 4:3). A script that draws nothing in a frame has
// nothing on the screen: each mod keeps only what its newest frame submitted, and that for no more than kStaleFrames
// game frames (a mod whose frame handler stops, or a game that is paused for long, shows nothing stale for ever).
#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace gtasa::luahud
{
    constexpr float kW = 640.0f, kH = 448.0f; // the script's space
    constexpr uint32_t kStaleFrames = 3;      // game frames a submission stays on the screen without being submitted again
    constexpr size_t kMaxItems = 256;         // per mod and frame
    constexpr size_t kMaxText = 240;          // bytes of one text
    constexpr size_t kMaxMods = 16;

    enum Anchor : uint8_t { AnchorCentre = 0, AnchorLeft = 1, AnchorRight = 2 };
    enum Align : uint8_t { AlignLeft = 0, AlignCentre = 1, AlignRight = 2 };
    enum Layout : int { KeepPicture = 0, Stretch = 1, ScreenEdges = 2 }; // display.hud, as gtasa::hud::setLayout

    // A drawn map (hud.map): streets and one way along them, in metres of the world (x east, y north).
    struct MapPicture
    {
        std::vector<float> streets; // x, y, x, y of each piece
        std::vector<float> way;     // x, y of each point
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0; // what the way covers
    };

    struct Item
    {
        // Tap: nothing to see, the place of a button; text = its name. Panel, Selected, Title: pieces of our own menus (ui/theme.h), for ui.menu
        // Mark: a place in the world (x, y, z = w; metres), with text; round 1: a flag (hud.mark)
        // Arrow (our own mods): size 1 up, 2 down, 3 left, 4 right
        enum Kind : uint8_t { Text, Rect, Tap, Map, Panel, Selected, Title, Mark, Arrow } kind = Text;
        float x = 0, y = 0, w = 0, h = 0; // rect size; text: w = wrap width (0 = one line)
        float size = 18.0f;               // text height; rect: outline thickness (0 = filled), in script units
        float round = 0;                  // rect corner radius, script units
        uint8_t r = 255, g = 255, b = 255, a = 255;
        uint8_t align = AlignLeft, anchor = AnchorCentre;
        bool shadow = true;
        bool whole = false; // Rect, Tap: the whole picture of the game instead of x, y, w, h
        std::string text;
        std::shared_ptr<const MapPicture> map;
    };

    // The buttons of scripts (hud.button): where they were drawn, and which finger or mouse is on one. A button is tapped when it goes down
    // and up on it. What has only just appeared cannot be tapped yet: that finger was meant for what stood there before.
    class Buttons
    {
    public:
        struct Area
        {
            std::string id; // mod, kSep, name
            float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            uint64_t sinceMs = 0;
            bool holds(float x, float y) const { return x >= x0 && x < x1 && y >= y0 && y < y1; }
        };
        static constexpr char kSep = '\x1f';
        static constexpr uint64_t kNewMs = 300;
        static constexpr size_t kMaxTaps = 16;

        // Draw thread, each picture: what is there now.
        void show(std::vector<Area> &&now, uint64_t nowMs)
        {
            std::lock_guard<std::mutex> lock(m_);
            for (Area &a : now)
            {
                const auto old = std::find_if(areas_.begin(), areas_.end(), [&](const Area &o) { return o.id == a.id; });
                a.sinceMs = old == areas_.end() ? nowMs : old->sinceMs;
            }
            areas_ = std::move(now);
        }
        // True: the finger is on a button, nobody else gets it until it is up.
        bool down(uint64_t finger, float x, float y, uint64_t nowMs)
        {
            std::lock_guard<std::mutex> lock(m_);
            for (auto a = areas_.rbegin(); a != areas_.rend(); ++a) // the last drawn is on top
                if (a->holds(x, y))
                {
                    held_.push_back({finger, nowMs - a->sinceMs < kNewMs ? std::string() : a->id});
                    return true;
                }
            return false;
        }
        bool owns(uint64_t finger) { return anyHeld([&](const auto &h) { return h.first == finger; }); }
        bool up(uint64_t finger, float x, float y, bool cancelled)
        {
            std::lock_guard<std::mutex> lock(m_);
            const auto h = std::find_if(held_.begin(), held_.end(), [&](const auto &f) { return f.first == finger; });
            if (h == held_.end())
                return false;
            if (!cancelled && !h->second.empty() && taps_.size() < kMaxTaps &&
                std::any_of(areas_.begin(), areas_.end(), [&](const Area &a) { return a.id == h->second && a.holds(x, y); }))
                taps_.push_back(h->second);
            held_.erase(h);
            return true;
        }
        bool pressed(const std::string &id) { return anyHeld([&](const auto &h) { return h.second == id; }); }
        // Game thread: the names of this mod's buttons that were tapped since the last call.
        std::vector<std::string> take(const std::string &mod)
        {
            std::vector<std::string> out;
            std::lock_guard<std::mutex> lock(m_);
            for (auto it = taps_.begin(); it != taps_.end();)
                if (it->size() > mod.size() && it->compare(0, mod.size(), mod) == 0 && (*it)[mod.size()] == kSep)
                    out.push_back(it->substr(mod.size() + 1)), it = taps_.erase(it);
                else
                    ++it;
            return out;
        }
        // The middle of a button and since when it is there without a break, for tests: false when it is not there.
        bool middle(const std::string &name, float &x, float &y, uint64_t *sinceMs = nullptr)
        {
            std::lock_guard<std::mutex> lock(m_);
            for (const Area &a : areas_)
                if (a.id.size() > name.size() && a.id[a.id.size() - name.size() - 1] == kSep && a.id.compare(a.id.size() - name.size(), name.size(), name) == 0)
                {
                    if (sinceMs)
                        *sinceMs = a.sinceMs;
                    return x = (a.x0 + a.x1) * 0.5f, y = (a.y0 + a.y1) * 0.5f, true;
                }
            return false;
        }

    private:
        template <class F>
        bool anyHeld(F &&is)
        {
            std::lock_guard<std::mutex> lock(m_);
            return std::any_of(held_.begin(), held_.end(), is);
        }
        std::mutex m_;
        std::vector<Area> areas_;
        std::vector<std::pair<uint64_t, std::string>> held_; // finger, the button it went down on
        std::vector<std::string> taps_;
    };

    // A message of hud.print / hud.big / hud.help with free text.
    struct Message
    {
        enum Kind : uint8_t { Print, Big, Help } kind = Print;
        std::string text;
        uint64_t bornMs = 0, ms = 3000;
    };

    // The part of the screen the picture's HUD is placed in: a 4:3 box (the same for Keep 4:3 and Screen edges, which
    // differ in where an element sits), or the whole area for Stretch. Screen edges moves the box to the side the
    // element is anchored to. (sx0, sy0, sx1, sy1) is the screen less the safe area.
    struct Box
    {
        float x = 0, y = 0, w = 0, h = 0;
    };
    inline Box boxFor(float sx0, float sy0, float sx1, float sy1, int layout, int anchor)
    {
        const float W = std::max(1.0f, sx1 - sx0), H = std::max(1.0f, sy1 - sy0);
        if (layout == Stretch)
            return {sx0, sy0, W, H};
        float bw = H * 4.0f / 3.0f, bh = H;
        if (bw > W)
            bw = W, bh = W * 3.0f / 4.0f;
        float x = sx0 + (W - bw) * 0.5f;
        if (layout == ScreenEdges)
            x = anchor == AnchorLeft ? sx0 : anchor == AnchorRight ? sx1 - bw : x;
        return {x, sy0 + (H - bh) * 0.5f, bw, bh};
    }
    inline float mapX(const Box &b, float vx) { return b.x + vx * b.w / kW; }
    inline float mapY(const Box &b, float vy) { return b.y + vy * b.h / kH; }
    inline float mapSize(const Box &b, float v) { return v * b.h / kH; } // sizes follow the height (text stays upright in any layout)

    // How large a text is drawn (hud.textSize), in pixels. Dear ImGui's own measuring loads letters as it goes and belongs to the thread that draws,
    // scripts ask on the game's: these are its rules (1.92, CalcTextSizeA without flags) over a table of letter widths. `next` reads one UTF-8 letter
    // (const char *&p, const char *end) -> its code, `wide` gives a letter's width at `px`.
    struct TextExtent
    {
        float w = 0, h = 0;
    };
    // figures of one width, so that a running clock or a speed does not shake; a text that wraps stays the font's own
    inline bool evenFigures(const std::string &text, float wrap)
    {
        return wrap <= 0.0f && text.find('\n') == std::string::npos && std::any_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
    }
    // where the line that starts at s ends when it may be `room` wide
    template <class Next, class Wide>
    const char *lineEnd(const char *s, const char *end, float room, Next &&next, Wide &&wide)
    {
        enum { Other, Blank, Stop };
        const char *const start = s, *cut = s; // cut: behind the last word that fits
        float line = 0.0f, blanks = 0.0f, word = 0.0f;
        for (int before = Other; s < end;)
        {
            const char *p = s;
            const uint32_t c = next(p, end);
            if (c == '\n')
                return s;
            if (c == '\r')
            {
                s = p;
                continue;
            }
            const int now = c == ' ' || c == '\t' || c == 0x3000 ? Blank : c == '.' || c == ',' || c == ';' || c == '!' || c == '?' || c == '"' || c == 0x3001 || c == 0x3002 ? Stop : Other;
            if (now == Blank)
            {
                if (before != Blank)
                    cut = s, line += word, word = 0.0f;
                blanks += wide(c);
            }
            else
            {
                if (before == Stop && now != Stop && !(c >= '0' && c <= '9'))
                    cut = s, line += word + blanks, word = blanks = 0.0f;
                word += wide(c);
            }
            if (word + blanks + line > room)
            {
                if (word + blanks > room)
                    break; // a word wider than the line is cut
                return cut;
            }
            before = now, s = p;
        }
        if (s == start && s < end)
            next(s, end); // one letter at least
        return s;
    }
    template <class Next, class Wide>
    TextExtent textExtent(const std::string &text, float px, float wrap, Next &&next, Wide &&wide)
    {
        TextExtent t;
        float line = 0.0f;
        const char *s = text.c_str(), *const end = s + text.size();
        if (evenFigures(text, wrap))
        {
            float cell = 0.0f;
            for (uint32_t d = '0'; d <= '9'; ++d)
                cell = std::max(cell, wide(d));
            while (s < end)
                if (const uint32_t c = next(s, end); c != '\r')
                    t.w += c >= '0' && c <= '9' ? cell : wide(c);
            return t.h = px, t;
        }
        const auto newLine = [&] { t.w = std::max(t.w, line), t.h += px, line = 0.0f; };
        for (const char *eol = nullptr; s < end;)
        {
            if (wrap > 0.0f)
            {
                if (!eol)
                    eol = lineEnd(s, end, wrap - line, next, wide);
                if (s >= eol)
                {
                    newLine();
                    while (s < end && (*s == ' ' || *s == '\t'))
                        ++s;
                    s += s < end && *s == '\n';
                    eol = nullptr;
                    continue;
                }
            }
            const uint32_t c = next(s, end);
            if (c == '\n')
                newLine();
            else if (c != '\r')
                line += wide(c);
        }
        if (line > 0.0f || t.h == 0.0f) // a line break at the end adds nothing
            newLine();
        return t;
    }

    class Model
    {
    public:
        // Game thread. The first submission of a newer frame drops what the mod drew before. False: refused (limits).
        bool submit(const std::string &mod, uint32_t frame, Item &&item)
        {
            if (item.text.size() > kMaxText)
                item.text.resize(kMaxText);
            std::lock_guard<std::mutex> lock(m_);
            Bucket *b = bucket(mod);
            if (!b)
                return false;
            if (frame != b->tag)
            {
                b->done.swap(b->items); // complete now: what pictures show while this frame's is still being submitted
                b->doneTag = b->tag;
                b->tag = frame;
                b->items.clear();
            }
            if (b->items.size() >= kMaxItems)
                return false;
            if (item.kind == Item::Tap)
                item.text = mod + Buttons::kSep + item.text;
            b->items.push_back(std::move(item));
            return true;
        }
        // Game thread: a free-text message (the newest of a kind replaces the one before, per mod).
        void say(const std::string &mod, Message::Kind kind, std::string text, uint64_t nowMs, uint64_t ms)
        {
            if (text.size() > kMaxText)
                text.resize(kMaxText);
            std::lock_guard<std::mutex> lock(m_);
            Bucket *b = bucket(mod);
            if (!b)
                return;
            auto it = std::find_if(b->msgs.begin(), b->msgs.end(), [&](const Message &m) { return m.kind == kind; });
            Message msg{kind, std::move(text), nowMs, ms};
            if (it != b->msgs.end())
                *it = std::move(msg);
            else
                b->msgs.push_back(std::move(msg));
        }
        // A message cleared at once (hud.say("", ...)).
        void clearMessages(const std::string &mod)
        {
            std::lock_guard<std::mutex> lock(m_);
            if (Bucket *b = find(mod))
                b->msgs.clear();
        }
        // The mod is unloaded or reloaded: nothing of it stays on the screen.
        void drop(const std::string &mod)
        {
            std::lock_guard<std::mutex> lock(m_);
            buckets_.erase(std::remove_if(buckets_.begin(), buckets_.end(), [&](const Bucket &b) { return b.mod == mod; }), buckets_.end());
        }
        // Draw thread: calls fi(item) for each item that is current at game frame `now`, fm(message, ageMs) for each live message.
        // Expired messages go. The lock is held: the callbacks only draw.
        template <class FI, class FM>
        void forEach(uint32_t now, uint64_t nowMs, FI &&fi, FM &&fm)
        {
            std::lock_guard<std::mutex> lock(m_);
            for (Bucket &b : buckets_)
            {
                // The script may be in the middle of this frame's drawing: then the frame before, or pieces would be missing in some pictures
                // (and a button that is missing for one picture counts as new, see Buttons). Unsigned: a frame counter that restarted shows
                // nothing for a moment, not for ever.
                const bool before = now == b.tag && !b.done.empty() && now - b.doneTag <= kStaleFrames;
                if (before || now - b.tag <= kStaleFrames)
                    for (const Item &it : before ? b.done : b.items)
                        fi(it);
                b.msgs.erase(std::remove_if(b.msgs.begin(), b.msgs.end(), [&](const Message &m) { return nowMs - m.bornMs > m.ms; }), b.msgs.end());
                for (const Message &m : b.msgs)
                    fm(m, nowMs - m.bornMs);
            }
        }
        // For tests: items / messages held for `mod` (stale or not).
        size_t itemCount(const std::string &mod)
        {
            std::lock_guard<std::mutex> lock(m_);
            const Bucket *b = find(mod);
            return b ? b->items.size() : 0;
        }
        size_t messageCount(const std::string &mod)
        {
            std::lock_guard<std::mutex> lock(m_);
            const Bucket *b = find(mod);
            return b ? b->msgs.size() : 0;
        }

    private:
        struct Bucket
        {
            std::string mod;
            uint32_t tag = 0, doneTag = 0;
            std::vector<Item> items, done; // submitted in frame tag (maybe not all yet) / in the one before it
            std::vector<Message> msgs;
        };
        Bucket *find(const std::string &mod)
        {
            for (Bucket &b : buckets_)
                if (b.mod == mod)
                    return &b;
            return nullptr;
        }
        Bucket *bucket(const std::string &mod)
        {
            if (Bucket *b = find(mod))
                return b;
            if (buckets_.size() >= kMaxMods)
                return nullptr;
            buckets_.emplace_back();
            buckets_.back().mod = mod;
            return &buckets_.back();
        }
        std::mutex m_;
        std::vector<Bucket> buckets_;
    };
}

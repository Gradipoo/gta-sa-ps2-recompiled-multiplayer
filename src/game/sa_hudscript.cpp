// [sa] See sa_hudscript.h.
#include "game/sa_hudscript.h"
#include "game/sa_addr.h"
#include "game/sa_guest.h"
#include "core/guest/hook.h"
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "util/env.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <vector>

namespace gtasa::hudscript
{
    namespace
    {
        enum class Kind : uint8_t
        {
            Line,   // of text: x[0], y[0] - x[1], y[1]
            Bar,    // a counter's, with its border: the same
            Sprite, // the four corners
        };
        struct Item
        {
            Kind kind = Kind::Sprite;
            Owner owner = Owner::Screen;
            uint32_t frame = 0;
            float x[4] = {}, y[4] = {};
        };
        constexpr uint32_t kKeep = 3u;                  // game frames: the renderer draws an item a little after the game did
        constexpr float kCorner = 1.5f, kMargin = 4.0f; // 640x448 pixels
        constexpr float kSymbol = 40.0f;                // the largest button symbol in a text
        constexpr float kGlyphHeight = 22.0f;           // at a vertical scale of 1 (the font's line step is 18)

        std::atomic<bool> g_on{sa_env::defaultOn("SA_HUD_SCRIPT")};
        std::atomic<bool> g_any{false};
        std::mutex g_mutex;
        std::vector<Item> g_items;   // g_mutex
        uint32_t g_frame = 0;        // the game thread, like the next
        Owner g_string = Owner::None; // whose string is being printed
        PS2Runtime::RecompiledFunction g_origHud = nullptr, g_origPrint = nullptr, g_origLine = nullptr, g_origSprites = nullptr,
                                       g_origBar = nullptr;

        void noteItem(Item item)
        {
            item.frame = g_frame;
            std::lock_guard<std::mutex> lock(g_mutex);
            g_items.push_back(item);
            g_any.store(true, std::memory_order_relaxed);
        }

        // the HUD's draw, once per game frame: the items of older frames go
        PS2_GUEST_CC void newHudFrame(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            ++g_frame;
            if (g_any.load(std::memory_order_relaxed))
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                g_items.erase(std::remove_if(g_items.begin(), g_items.end(), [](const Item &i) { return g_frame - i.frame > kKeep; }), g_items.end());
                g_any.store(!g_items.empty(), std::memory_order_relaxed);
            }
            g_origHud(rdram, ctx, runtime);
        }

        bool inCounters(uint32_t ra) { return ra >= addr::kFnCountersDraw && ra < addr::kCountersDrawEnd; }

        // whose string it is tells the return address: a checkpoint can cut the call short, so no "inside" flag around the callers
        PS2_GUEST_CC void printString(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t ra = GPR_U32(ctx, 31);
            g_string = ra == addr::kRaScriptTextPrint || (ra >= addr::kFnScriptMenuDraw && ra < addr::kScriptMenuDrawEnd) ? Owner::Screen
                       : inCounters(ra)                                                                                   ? Owner::Counter
                                                                                                                          : Owner::None;
            g_origPrint(rdram, ctx, runtime);
        }

        // one line of a string, its place and width known (the line processor's registers)
        PS2_GUEST_CC void printLine(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t ra = GPR_U32(ctx, 31);
            if (g_string != Owner::None && (ra == addr::kRaFontLineWrapped || ra == addr::kRaFontLineLast))
            {
                const bool fromLeft = !rdram[addr::kFontCentre] && !rdram[addr::kFontRightJustify];
                const float width = fromLeft ? ctx->f[23] - ctx->f[24] : ctx->f[23]; // $f24: the string's x, $f23: the line's end / width
                Item i;
                i.kind = Kind::Line;
                i.owner = g_string;
                i.x[0] = ctx->f[12] - kMargin;
                i.x[1] = ctx->f[12] + width + kMargin;
                if (rdram[addr::kFontJustify]) // its spaces are stretched to the wrap edge
                    i.x[1] = std::max(i.x[1], sa_guest::load<float>(rdram, addr::kFontWrapX, true));
                i.y[0] = ctx->f[13] - kMargin;
                i.y[1] = ctx->f[13] + kGlyphHeight * sa_guest::load<float>(rdram, addr::kFontScaleX + 4u, true);
                noteItem(i);
            }
            g_origLine(rdram, ctx, runtime);
        }

        // a progress bar: $f12 left, $f13 top, $a0 width, $a1 height
        PS2_GUEST_CC void counterBar(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (inCounters(GPR_U32(ctx, 31)))
            {
                Item i;
                i.kind = Kind::Bar;
                i.owner = Owner::Counter;
                i.x[0] = ctx->f[12] - kMargin;
                i.x[1] = ctx->f[12] + static_cast<float>(GPR_U32(ctx, 4) & 0xFFFFu) + kMargin;
                i.y[0] = ctx->f[13] - kMargin;
                i.y[1] = ctx->f[13] + static_cast<float>(GPR_U32(ctx, 5) & 0xFFu) + kMargin;
                noteItem(i);
            }
            g_origBar(rdram, ctx, runtime);
        }

        // the script's sprites and rectangles; $a0: those drawn before the fade, or the ones after it
        PS2_GUEST_CC void scriptSprites(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint8_t when = static_cast<uint8_t>(GPR_U32(ctx, 4));
            for (uint32_t n = 0; n < addr::kScriptSpriteCount; ++n)
            {
                const uint32_t at = addr::kScriptSprites + n * addr::kScriptSpriteSize;
                const uint32_t type = sa_guest::load<uint32_t>(rdram, at, true);
                if (type == 0u || type > 5u || rdram[at + 4u] != when)
                    continue;
                float b[5]; // left, top, right, bottom, angle
                std::memcpy(b, rdram + at + 8u, sizeof b);
                const float cx = 0.5f * (b[0] + b[2]), cy = 0.5f * (b[1] + b[3]), hx = cx - b[0], hy = cy - b[1];
                const float c = type == 5u ? std::cos(b[4]) : 1.0f, s = type == 5u ? std::sin(b[4]) : 0.0f;
                Item i;
                for (int k = 0; k < 4; ++k)
                {
                    const float dx = k & 1 ? hx : -hx, dy = k & 2 ? hy : -hy;
                    i.x[k] = cx + dx * c - dy * s;
                    i.y[k] = cy + dx * s + dy * c;
                }
                noteItem(i);
            }
            g_origSprites(rdram, ctx, runtime);
        }

        bool inItem(const Item &i, const float *xy, uint32_t count, bool text)
        {
            if (i.kind != Kind::Sprite)
            {
                float lo[2] = {xy[0], xy[1]}, hi[2] = {xy[0], xy[1]};
                for (uint32_t k = 2; k < 2u * count; ++k)
                {
                    lo[k & 1u] = std::min(lo[k & 1u], xy[k]);
                    hi[k & 1u] = std::max(hi[k & 1u], xy[k]);
                }
                if (i.kind == Kind::Bar)
                    return lo[0] >= i.x[0] && hi[0] <= i.x[1] && lo[1] >= i.y[0] && hi[1] <= i.y[1];
                if (!text && (hi[0] - lo[0] > kSymbol || hi[1] - lo[1] > kSymbol))
                    return false;
                const float x = 0.5f * (lo[0] + hi[0]), y = 0.5f * (lo[1] + hi[1]); // the glyph's middle: an outline's edge may lie outside
                return x >= i.x[0] && x <= i.x[1] && y >= i.y[0] && y <= i.y[1];
            }
            for (uint32_t k = 0; k < count; ++k)
            {
                bool corner = false;
                for (int c = 0; c < 4 && !corner; ++c)
                    corner = std::fabs(xy[2 * k] - i.x[c]) < kCorner && std::fabs(xy[2 * k + 1] - i.y[c]) < kCorner;
                if (!corner)
                    return false;
            }
            return true;
        }
    }

    void keepWhole(bool on) { g_on = on; }

    Owner ownerOf(const float *xy, uint32_t count, bool text)
    {
        if (!g_any.load(std::memory_order_relaxed) || !g_on.load(std::memory_order_relaxed))
            return Owner::None;
        std::lock_guard<std::mutex> lock(g_mutex);
        for (const Item &i : g_items)
            if ((i.kind == Kind::Line || !text) && inItem(i, xy, count, text)) // a line has sprites too: its button symbols
                return i.owner;
        return Owner::None;
    }

    void install(PS2Runtime &runtime)
    {
        if (!g_on.load())
            return;
        // the list is only kept short by the HUD's draw: nothing is noted without it
        if (!core::hook::replace(runtime, addr::kFnHudDraw, &newHudFrame, g_origHud, "hud"))
            return;
        if (core::hook::replace(runtime, addr::kFnFontPrintString, &printString, g_origPrint, "hud"))
            core::hook::replace(runtime, addr::kFnFontPrintLine, &printLine, g_origLine, "hud");
        core::hook::replace(runtime, addr::kFnDrawScriptSprites, &scriptSprites, g_origSprites, "hud");
        core::hook::replace(runtime, addr::kFnDrawBar, &counterBar, g_origBar, "hud");
    }
}

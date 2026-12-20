// [sa] See sa_glyphs.h.
#include "game/sa_glyphs.h"
#include "util/clock.h" // sa_clock::nowMs
#include "util/str.h" // sa_util string helpers (trimChars, splitVerb)
#include "util/env.h" // environment switches: the one parser (docs/HELPERS.md)

#include "game/sa_controls.h"
#include "game/sa_trainer.h" // notify
#include "ui/gametext.h" // tr
#include "platform/input_router.h" // the touch controls' share of the pad (frame)
#include "platform/platform.h"
#include "platform/touch/touch.h"   // the on-screen controls (Device::Touch: pressCount, touchPrimary)
#include "runtime/ps2_control.h"
#include "runtime/ps2_side_executor.h"
#include "settings/settings.h"
#include "util/settings_rows.h"
#include "game/sa_addr.h"
#include "game/sa_hook.h"
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace gtasa::glyphs
{
    namespace
    {
        // CFont (SLUS_209.46). The string is $a0 except where noted. GetNumberLines (0x2a6fd0) and the print path of
        // PrintString (0x2a6fe0) reach the line processor by a tail jump that no hook sees, so their callers are hooked.
        constexpr uint32_t kFnPrintString = addr::kFnFontPrintString;       // PrintString(x, y, text)
        constexpr uint32_t kFnGetNumberLines = addr::kFnFontGetNumberLines; // GetNumberLines(x, y, text)
        constexpr uint32_t kFnProcessString = addr::kFnFontProcessString;   // the line processor (print, text in $a1, x, y)
        constexpr uint32_t kFnGetTextRect = addr::kFnFontGetTextRect;       // GetTextRect(rect *, x, y, text in $a1)
        constexpr uint32_t kFnGetStringWidth = addr::kFnFontGetStringWidth; // GetStringWidth(text, whole, ...)

        constexpr uint32_t kSlotSize = 1024u; // a rewritten string (the game's longest help text is ~400 bytes)
        constexpr uint32_t kSlots = 16u;      // ring: a rewritten string lives until 15 more were made

        enum Setting
        {
            SetAuto,
            SetPlayStation,
            SetXbox,
            SetNintendo,
            SetKeyboard,
            SetTouch,
        };

        const bool g_envOff = sa_env::off("SA_GLYPHS");
        std::atomic<bool> g_on{!g_envOff};                                   // `glyphs on|off`
        std::atomic<bool> g_simPad{false}; // glyphs sim pad: one frame of "a gamepad button" (tests; hidden runs have no pad)
        std::atomic<int> g_last{static_cast<int>(Device::Keyboard)};         // Auto: the device used last
        std::atomic<uint64_t> g_rewritten{0}, g_seen{0};                     // `glyphs` statistics
        std::atomic<int64_t> g_climbSaid{-1}; // ms, the last time the game's throttle help named the pitch keys too (rewrite, flyHint)
        uint32_t g_ring = 0;                                                 // guest address of the slots (game thread)
        uint32_t g_next = 0;
        bool g_ringFailed = false;
        PS2Runtime::RecompiledFunction g_origPrint = nullptr, g_origLines = nullptr, g_origProcess = nullptr,
                                       g_origRect = nullptr, g_origWidth = nullptr;

        Device padDevice()
        {
            switch (platform::gamepadFamily())
            {
            case platform::GamepadFamily::PlayStation: return Device::PlayStation;
            case platform::GamepadFamily::Nintendo: return Device::Nintendo;
            default: return Device::Xbox;
            }
        }

        // ---- names ----
        int bound(const char *action) { return settings::value(std::string("controls.k_") + action); }

        // The key that presses `b` now (sa_controls.cpp's mapper by context; ps2_pad.cpp's fixed PS2 layout), 0 = none.
        int keyFor(Button b)
        {
            using platform::Key;
            if (controls::legacyKeymap())
            {
                switch (b)
                {
                case Button::Cross: return platform::KEY_LEFT_SHIFT;
                case Button::Square: return platform::KEY_SPACE;
                case Button::Triangle: return platform::KEY_F;
                case Button::Circle: return platform::KEY_LEFT_CONTROL;
                case Button::L1: return platform::KEY_Q;
                case Button::R1: return platform::KEY_E;
                case Button::L2: return platform::KEY_Z;
                case Button::R2: return platform::KEY_X;
                case Button::L3: return platform::KEY_C;
                case Button::R3: return platform::KEY_V;
                case Button::Start: return platform::KEY_ENTER;
                case Button::Select: return platform::KEY_BACKSPACE;
                case Button::Up: return platform::KEY_UP;
                case Button::Down: return platform::KEY_DOWN;
                case Button::Left: return platform::KEY_LEFT;
                case Button::Right: return platform::KEY_RIGHT;
                }
                return 0;
            }
            using controls::Context;
            const Context ctx = controls::context();
            switch (b) // the same in every context
            {
            case Button::Start: return platform::KEY_ESCAPE;
            case Button::Left: return platform::KEY_LEFT;
            case Button::Right: return platform::KEY_RIGHT;
            default: break;
            }
            if (ctx == Context::Menu)
            {
                switch (b)
                {
                case Button::Cross: return platform::KEY_ENTER;
                case Button::Triangle: return bound("use") ? bound("use") : platform::KEY_BACKSPACE; // short: the menu's prompts sit at fixed places
                case Button::Select: return bound("camera");
                case Button::Up: return platform::KEY_UP;
                case Button::Down: return platform::KEY_DOWN;
                // the map screen's buttons (sa_mapmenu.h): zoom in / out, target on / off, blip menu
                case Button::L2: return platform::KEY_Q;
                case Button::R2: return platform::KEY_E;
                case Button::Circle: return platform::KEY_LEFT_CONTROL;
                case Button::R1: return platform::KEY_B;
                default: return 0;
                }
            }
            if (ctx == Context::OnFoot)
            {
                switch (b)
                {
                case Button::Cross: return bound("sprint");
                case Button::Square: return bound("jump");
                case Button::Triangle: return bound("use");
                case Button::Circle: return bound("fire");
                case Button::R1: return bound("aim");
                case Button::L1: return bound("l1");
                case Button::L2: return bound("look_left");
                case Button::R2: return bound("look_right");
                case Button::L3: return bound("crouch");
                case Button::R3: return bound("behind");
                case Button::Select: return bound("camera");
                case Button::Up: return platform::KEY_UP;
                case Button::Down: return platform::KEY_DOWN;
                default: return 0;
                }
            }
            switch (b) // a vehicle
            {
            case Button::Cross: return bound("forward");
            case Button::Square: return bound("back");
            case Button::Triangle: return bound("use");
            case Button::Circle: return bound("fire");
            case Button::R1: return bound("handbrake");
            case Button::L1: return bound("aim");
            case Button::L2: return bound("look_left");
            case Button::R2: return bound("look_right");
            case Button::L3: return bound("horn");
            case Button::R3: return bound("submission");
            case Button::Select: return bound("camera");
            case Button::Up: return ctx == Context::Aircraft || ctx == Context::Bike ? platform::KEY_WHEEL_UP : platform::KEY_UP; // the arrows pitch
            case Button::Down: return ctx == Context::Aircraft || ctx == Context::Bike ? platform::KEY_WHEEL_DOWN : platform::KEY_DOWN;
            default: return 0;
            }
        }

        const char *padName(Button b, Device d)
        {
            const int i = static_cast<int>(b);
            //                                  Cross       Circle    Square    Triangle    Up           Down           Left           Right           L1    L2    L3    R1    R2    R3    Start    Select
            static const char *const kPs[] = {"Cross", "Circle", "Square", "Triangle", "Up", "Down", "Left", "Right", "L1", "L2", "L3", "R1", "R2", "R3", "Start", "Select"};
            static const char *const kXbox[] = {"A", "B", "X", "Y", "D-pad up", "D-pad down", "D-pad left", "D-pad right", "LB", "LT", "LS", "RB", "RT", "RS", "Menu", "View"};
            // SDL maps by position: the bottom button (Cross) is B on a Nintendo pad, the right one (Circle) A
            static const char *const kNin[] = {"B", "A", "Y", "X", "D-pad up", "D-pad down", "D-pad left", "D-pad right", "L", "ZL", "LS", "R", "ZR", "RS", "+", "-"};
            switch (d)
            {
            case Device::Xbox: return kXbox[i];
            case Device::Nintendo: return kNin[i];
            default: return kPs[i];
            }
        }

        // The game's token letter -> button (CFont's token parser 0x2a7f20: x o q t u d < > k m a j v c, either case)
        bool tokenButton(char c, Button &b)
        {
            switch (c)
            {
            case 'x': case 'X': b = Button::Cross; return true;
            case 'o': case 'O': b = Button::Circle; return true;
            case 'q': case 'Q': b = Button::Square; return true;
            case 't': case 'T': b = Button::Triangle; return true;
            case 'u': case 'U': b = Button::Up; return true;
            case 'd': case 'D': b = Button::Down; return true;
            case '<': b = Button::Left; return true;
            case '>': b = Button::Right; return true;
            case 'k': case 'K': b = Button::L1; return true;
            case 'm': case 'M': b = Button::L2; return true;
            case 'a': case 'A': b = Button::L3; return true;
            case 'j': case 'J': b = Button::R1; return true;
            case 'v': case 'V': b = Button::R2; return true;
            case 'c': case 'C': b = Button::R3; return true;
            default: return false;
            }
        }

        // [sa] PADLAYOUT: the pad button that does `b`'s job now. For the game's own texts only: our menus keep Cross = select.
        Button padButtonFor(Button b)
        {
            if (!controls::modernPadNow())
                return b;
            switch (b)
            {
            case Button::Cross: return Button::R2;
            case Button::R2: return Button::Cross;
            case Button::Square: return Button::L2;
            case Button::L2: return Button::Square;
            default: return b;
            }
        }

        // A button as the game's texts name it on `d`.
        std::string promptName(Button b, Device d)
        {
            return name(d == Device::Keyboard || d == Device::Touch ? b : padButtonFor(b), d);
        }

        bool isDpad(Button b) { return b == Button::Up || b == Button::Down || b == Button::Left || b == Button::Right; }

        // In the air, on a bike and in a car the left stick's up and down are the arrow keys (sa_controls.cpp, arrowsTilt).
        bool tiltsWithArrows()
        {
            const controls::Context c = controls::context();
            return c == controls::Context::Aircraft || c == controls::Context::Bike || c == controls::Context::Car;
        }

        // The keyboard's words for the sticks: the movement keys, the mouse.
        std::string moveKeys()
        {
            if (!controls::legacyKeymap() && tiltsWithArrows() && bound("left") && bound("right")) // W / S is the throttle
                return std::string("arrow Up/Down and ") + platform::keyName(bound("left")) + "/" + platform::keyName(bound("right")) + " keys";
            std::string s;
            for (const char *a : {"forward", "left", "back", "right"})
            {
                const int k = controls::legacyKeymap() ? 0 : bound(a);
                if (!k)
                    return "W/A/S/D keys";
                if (!s.empty())
                    s += '/';
                s += platform::keyName(k);
            }
            return s + " keys";
        }

        bool replacePhrase(std::string &s, const char *from, const std::string &to)
        {
            bool any = false;
            for (size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size()))
            {
                s.replace(at, std::strlen(from), to);
                any = true;
            }
            return any;
        }

        // [sa] The lessons of the schools say where to push the left stick ("pull back on the left analog stick to lift the nose"). With the
        // keys' names alone that read "pull back on the W/A/S/D keys", and S is the brake: each direction becomes its own key.
        void nameStickDirections(std::string &s)
        {
            if (controls::legacyKeymap() || s.find("analog stick") == std::string::npos)
                return;
            const bool arrows = tiltsWithArrows();
            auto key = [](const char *action) { const int k = bound(action); return k ? "(" + std::string(platform::keyName(k)) + ")" : std::string(); };
            const std::string back = arrows ? "(Arrow down)" : key("back"), ahead = arrows ? "(Arrow up)" : key("forward"), left = key("left"), right = key("right");
            if (back.empty() || ahead.empty() || left.empty() || right.empty())
                return;
            struct Phrase
            {
                const char *said; // the first letter is also tried as a capital
                std::string key;
            };
            const Phrase phrases[] = {
                {"hold the left analog stick diagonally down and left", "hold " + back + " and " + left},
                {"hold the left analog stick diagonally down and right", "hold " + back + " and " + right},
                {"hold the left analog stick diagonally up and either left or right", "hold " + ahead + " and " + left + " or " + right},
                {"pull back quickly and hold the left analog stick", "quickly press and hold " + back},
                {"pull back on the left analog stick", "hold " + back},
                {"push and hold the left analog stick directly left", "hold " + left},
                {"push the left analog stick directly left quickly and hold", "quickly press and hold " + left},
                {"push and hold the left analog stick forward", "hold " + ahead},
                {"push the left analog stick forward", "hold " + ahead},
                {"push forward on the left analog stick", "hold " + ahead},
            };
            for (const Phrase &p : phrases)
            {
                std::string said = p.said, to = p.key;
                replacePhrase(s, said.c_str(), to);
                said[0] = static_cast<char>(said[0] - 'a' + 'A');
                to[0] = static_cast<char>(to[0] - 'a' + 'A');
                replacePhrase(s, said.c_str(), to);
            }
        }

        // Quick test (game thread, every font call): any token the rewrite would change.
        bool hasButtonToken(const char *s, Device d)
        {
            for (const char *p = std::strchr(s, '~'); p && p[1]; p = std::strchr(p + 1, '~'))
            {
                Button b;
                if (p[2] == '~' && tokenButton(p[1], b) && !isDpad(b))
                    return true;
            }
            return d == Device::Keyboard && (std::strstr(s, "analog stick") || std::strstr(s, "Analog stick"));
        }

        Device setting()
        {
            switch (settings::value("controls.prompts"))
            {
            case SetPlayStation: return Device::PlayStation;
            case SetXbox: return Device::Xbox;
            case SetNintendo: return Device::Nintendo;
            case SetKeyboard: return Device::Keyboard;
            case SetTouch: return Device::Touch;
            default: return static_cast<Device>(g_last.load(std::memory_order_relaxed));
            }
        }

        // ---- the font hooks (game thread) ----
        // `reg` holds a guest string pointer: when it has tokens to rewrite, point it at a rewritten copy.
        void rewriteArg(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, int reg)
        {
            if (!g_on.load(std::memory_order_relaxed))
                return;
            const Device d = active();
            if (d == Device::Touch || (d == Device::PlayStation && !controls::modernPadNow()))
                return;
            const uint32_t ptr = GPR_U32(ctx, reg) & 0x1FFFFFFFu;
            if (ptr == 0u || ptr >= PS2_RAM_SIZE)
                return;
            char text[kSlotSize];
            const size_t avail = std::min<size_t>(kSlotSize - 1, PS2_RAM_SIZE - ptr);
            const void *end = std::memchr(rdram + ptr, 0, avail);
            if (!end)
                return; // longer than a slot: as it is
            const size_t len = static_cast<const uint8_t *>(end) - (rdram + ptr);
            std::memcpy(text, rdram + ptr, len + 1);
            g_seen.fetch_add(1, std::memory_order_relaxed);
            if (!hasButtonToken(text, d))
                return;
            const std::string out = rewrite(text, d);
            if (out.size() + 1 > kSlotSize || out == text)
                return;
            if (!g_ring && !g_ringFailed)
            {
                g_ring = ps2MainOf(runtime)->guestMalloc(kSlotSize * kSlots, 16u);
                g_ringFailed = g_ring == 0u;
                if (g_ringFailed)
                    std::fprintf(stderr, "[sa-glyphs] no guest memory for the rewritten text: PS2 symbols stay\n");
            }
            if (!g_ring)
                return;
            const uint32_t slot = (g_ring & 0x1FFFFFFFu) + (g_next++ % kSlots) * kSlotSize;
            std::memcpy(rdram + slot, out.c_str(), out.size() + 1);
            SET_GPR_U32(ctx, reg, slot);
            g_rewritten.fetch_add(1, std::memory_order_relaxed);
        }

        // A prompt that is one button and nothing else ("~X~": the lesson screens of the driving, flying, bike and boat schools) stands
        // in a gap as wide as the symbol, and its word is a text of its own right of it. A key's name is drawn smaller there, and the
        // word moves right by what the name takes more. The word can be drawn before the button, so the gap is the one of a frame ago:
        // by the clock, since the host's frames run ahead of the game's without a frame cap (the word then stood on the name).
        struct Gap
        {
            float x = 0.0f, y = 0.0f, shift = 0.0f;
            int64_t ms = 0; // when it was drawn
        };
        Gap g_gaps[4];
        uint32_t g_nextGap = 0;
        constexpr int64_t kGapMs = 250;
        constexpr float kGapWidth = 48.0f, kGapLine = 6.0f, kGapScale = 0.5f; // in the script's 640 x 448 screen

        bool loneButton(const uint8_t *rdram, uint32_t ptr, Button &b)
        {
            ptr &= 0x1FFFFFFFu;
            if (ptr == 0u || ptr + 4u > PS2_RAM_SIZE)
                return false;
            const char *s = reinterpret_cast<const char *>(rdram + ptr);
            return s[0] == '~' && s[1] && s[2] == '~' && !s[3] && tokenButton(s[1], b) && !isDpad(b);
        }

        PS2_GUEST_CC void printHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const Device d = active();
            Button b;
            if (!g_on.load(std::memory_order_relaxed) || d == Device::PlayStation || d == Device::Touch)
            {
                rewriteArg(rdram, ctx, runtime, 4); // [sa] PADLAYOUT: another symbol, as wide
                return g_origPrint(rdram, ctx, runtime);
            }
            const int64_t now = sa_clock::nowMs();
            if (!loneButton(rdram, GPR_U32(ctx, 4), b) || promptName(b, d).empty())
            {
                for (const Gap &g : g_gaps)
                    if (g.ms && now - g.ms <= kGapMs && ctx->f[12] > g.x && ctx->f[12] < g.x + kGapWidth && std::fabs(ctx->f[13] - g.y) < kGapLine)
                    {
                        ctx->f[12] += g.shift;
                        break;
                    }
                rewriteArg(rdram, ctx, runtime, 4);
                return g_origPrint(rdram, ctx, runtime);
            }
            float scale[2], small[2];
            std::memcpy(scale, rdram + addr::kFontScaleX, sizeof(scale));
            small[0] = scale[0] * kGapScale, small[1] = scale[1];
            const float wide = static_cast<float>(promptName(b, d).size() + 2) * scale[0] * kGapScale * 20.0f;
            g_gaps[g_nextGap++ % 4u] = {ctx->f[12], ctx->f[13], std::max(0.0f, wide - 26.0f), now};
            std::memcpy(rdram + addr::kFontScaleX, small, sizeof(small));
            rewriteArg(rdram, ctx, runtime, 4);
            const uint32_t ra = GPR_U32(ctx, 31);
            g_origPrint(rdram, ctx, runtime); // leaves by a tail jump to the line processor: run on until that is done too
            if (ctx->pc != ra && !sa_hook::finishGuestCall(ra, rdram, ctx, runtime))
                return; // cut short: the next text sets its own scale
            std::memcpy(rdram + addr::kFontScaleX, scale, sizeof(scale));
        }

        template <PS2Runtime::RecompiledFunction *Orig, int Reg>
        PS2_GUEST_CC void fontHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            rewriteArg(rdram, ctx, runtime, Reg);
            (*Orig)(rdram, ctx, runtime);
        }
    }

    const char *deviceName(Device d)
    {
        switch (d)
        {
        case Device::Keyboard: return "keyboard";
        case Device::PlayStation: return "playstation";
        case Device::Xbox: return "xbox";
        case Device::Nintendo: return "nintendo";
        case Device::Touch: return "touch";
        }
        return "?";
    }

    Device active()
    {
        if (g_envOff)
            return Device::PlayStation;
        return setting();
    }

    std::string name(Button b, Device d)
    {
        if (d == Device::Touch)
        {
            // The on-screen controls are drawn as the PlayStation symbols (neon rings, L1 / R1 tabs: touch_overlay.cpp), no
            // word (GAS, BRAKE ...) is on them any more, so the prompt names the symbol the player sees. Only the top row's
            // two buttons are words.
            if (b == Button::Start)
                return "Pause";
            if (b == Button::Select)
                return "Camera";
            return padName(b, Device::PlayStation);
        }
        if (d != Device::Keyboard)
            return padName(b, d);
        const int k = keyFor(b);
        return k ? platform::keyName(k) : "";
    }

    bool padPrompts()
    {
        return !g_envOff && active() != Device::Keyboard;
    }

    std::string rewrite(const std::string &text, Device d)
    {
        if (d == Device::PlayStation && controls::modernPadNow()) // [sa] PADLAYOUT: the symbols of the buttons that do it now
        {
            std::string out = text;
            for (size_t i = 0; i + 2 < out.size(); ++i)
            {
                Button b;
                if (out[i] != '~' || out[i + 2] != '~' || !tokenButton(out[i + 1], b))
                    continue;
                switch (padButtonFor(b))
                {
                case Button::Cross: out[i + 1] = 'x'; break;
                case Button::Square: out[i + 1] = 'q'; break;
                case Button::L2: out[i + 1] = 'm'; break;
                case Button::R2: out[i + 1] = 'v'; break;
                default: break;
                }
                i += 2;
            }
            return out;
        }
        if (d == Device::PlayStation || d == Device::Touch) // the touch controls show the PS2 symbols: the game's own tokens
            return text;
        std::string out;
        out.reserve(text.size() + 32);
        for (size_t i = 0; i < text.size(); ++i)
        {
            Button b;
            if (text[i] == '~' && i + 2 < text.size() && text[i + 2] == '~' && tokenButton(text[i + 1], b) &&
                !isDpad(b)) // the D-pad's arrows: right for a gamepad, and the arrow keys are the D-pad on the keyboard
            {
                const std::string n = promptName(b, d);
                if (!n.empty()) // a keyboard without a key for it: the PS2 symbol stays
                {
                    // the game's fonts draw '[' and ']' as other symbols; parentheses are in every font
                    out += '(';
                    out += n;
                    out += ')';
                    i += 2;
                    continue;
                }
            }
            out += text[i];
        }
        if (d == Device::Keyboard)
        {
            nameStickDirections(out);
            const std::string move = moveKeys();
            replacePhrase(out, "left analog stick", move);
            replacePhrase(out, "Left analog stick", move);
            replacePhrase(out, "right analog stick", "mouse");
            replacePhrase(out, "Right analog stick", "Mouse");
            // [sa] "Supply Lines" explains throttle, rudder and guns, never how to climb: its throttle help (the only one that names
            // Cross and Square to who flies a toy plane) says it too. English like the keys above: the game's font has no other letters for sure
            bool heli = false, remote = false;
            if (text.find("~x~") != std::string::npos && text.find("~q~") != std::string::npos && !controls::legacyKeymap() &&
                controls::flying(heli, remote) && remote && !heli)
            {
                out += " Press (Arrow down) to climb, (Arrow up) to dive.";
                g_climbSaid.store(sa_clock::nowMs());
            }
        }
        return out;
    }

    void registerSettings()
    {
        settings::Rows{"Keyboard & mouse", "Button prompts"}.choice(
            "controls.prompts", "Button prompts",
            "Which button names the game shows. Auto follows what you used last.",
            {{"Auto", SetAuto}, {"PlayStation", SetPlayStation}, {"Xbox", SetXbox}, {"Nintendo", SetNintendo},
             {"Keyboard & mouse", SetKeyboard}, {"Touch controls", SetTouch}},
            SetAuto, "SA_PROMPTS");
    }

    // [sa] The arrow keys are not what a keyboard player tries first to climb, and the game seldom says it. "Supply Lines" explains the
    // throttle, the rudder and the guns only: rewrite() adds it to that help. Every other toy plane a mission hands over ("Beefy Baron"
    // has no help at all) gets it as a message at the right edge for eight seconds, and so do the first plane and the first helicopter
    // of a start, in the first three starts with one (sa.ini's state). "New Model Army" explains its helicopter itself. A hidden run
    // only with SA_FLY_HINT=1.
    static void flyHint()
    {
        static uint32_t last = 0; // the aircraft of the last frame
        static int64_t since = 0;
        static bool toldIt = false, told[2] = {}; // this aircraft; plane, helicopter
        bool heli = false, remote = false;
        const uint32_t veh = controls::flying(heli, remote);
        const int64_t now = sa_clock::nowMs();
        if (veh != last)
            toldIt = false;
        if (!veh || veh != last || active() != Device::Keyboard || controls::legacyKeymap() || controls::heldByScene() || ps2control::gameInputBlocked())
        {
            last = veh;
            since = now;
            return;
        }
        const int64_t kSettleMs = remote ? 5000 : 1500; // remote: the mission's own help comes first
        constexpr float kSeconds = 8.0f;
        if (now - since < kSettleMs || toldIt || (remote && g_climbSaid.load() >= since) || (remote ? heli : told[heli]))
            return;
        const bool forced = sa_env::is1("SA_FLY_HINT");
        const char *const state = heli ? "controls.fly_hint_heli" : "controls.fly_hint";
        const int seen = std::atoi(settings::state(state).c_str());
        toldIt = told[heli] = true;
        if (!forced && (ps2control::hiddenMode() || (!remote && seen >= 3)))
            return;
        trainer::notify(heli ? ui::gametext::tr("Helicopter: Arrow up tilts it forward, Arrow down back.") : ui::gametext::tr("Flying: Arrow down goes up, Arrow up goes down."), kSeconds);
        if (!forced && seen < 3)
            settings::setState({{state, std::to_string(seen + 1)}});
    }

    void frame()
    {
        flyHint();
        const float mouse = platform::takeRealMouseActivity(); // every frame: drains what this frame's events added
        // A controller plugged in (or taken out) and a touch screen with no press yet are a device change too: the
        // prompts must not wait for the first button press to stop naming keys. The count is real controllers only
        // (gamepadConnected() also counts the on-screen touch pad).
        static int padsSeen = -1;
        const int pads = platform::gamepadCount();
        if (pads != padsSeen)
        {
            const bool first = padsSeen < 0;
            const int before = padsSeen;
            padsSeen = pads;
            const Device now = static_cast<Device>(g_last.load(std::memory_order_relaxed));
            if (pads > 0 && pads > before)
            {
                if (settings::value("controls.pad_roles") != 1)
                    g_last.store(static_cast<int>(padDevice()), std::memory_order_relaxed);
            }
            else if (pads == 0 && (first || now == Device::PlayStation || now == Device::Xbox || now == Device::Nintendo))
                g_last.store(static_cast<int>(touch::touchPrimary() ? Device::Touch : Device::Keyboard), std::memory_order_relaxed);
        }
        // a press on the on-screen touch controls: the touch prompts
        static uint64_t touchSeen = touch::pressCount();
        if (const uint64_t n = touch::pressCount(); n != touchSeen)
        {
            touchSeen = n;
            g_last.store(static_cast<int>(Device::Touch), std::memory_order_relaxed);
            return;
        }
        // a gamepad button, a stick or trigger well off centre: the gamepad (player 1's: platform::gamepadButton is
        // empty when the pad plays player 2). The touch controls' share of the merged pad is not a gamepad's.
        bool pad = g_simPad.exchange(false);
        if (platform::gamepadConnected())
        {
            const input::VirtualPad vp = input::virtualPad();
            for (int b = 0; b < platform::GAMEPAD_BUTTON_COUNT && !pad; ++b)
                pad = platform::gamepadButton(static_cast<platform::GamepadButton>(b)) && !(vp.buttons >> b & 1u);
            for (int a = 0; a < platform::AXIS_COUNT && !pad; ++a)
                pad = std::fabs(platform::gamepadAxis(static_cast<platform::GamepadAxis>(a))) > 0.5f && std::fabs(vp.axes[a]) < 0.5f;
        }
        if (pad)
        {
            g_last.store(static_cast<int>(padDevice()), std::memory_order_relaxed);
            return;
        }
        bool keys = mouse > 2.0f;
        for (int k = platform::KEY_SPACE; k <= platform::KEY_WHEEL_DOWN && !keys; ++k)
            keys = ps2control::keyDown(k);
        if (keys)
            g_last.store(static_cast<int>(Device::Keyboard), std::memory_order_relaxed);
    }

    void install(PS2Runtime &runtime)
    {
        // (frame() seeds the first device from the real controllers and the screen: it runs before the first text)
        ps2control::addCommand("glyphs", [](const std::string &args, ps2control::Reply reply) {
            // glyphs                     state
            // glyphs on|off              the rewrite (A/B in one run)
            // glyphs last <device>       what Auto thinks was used last (hidden runs have no pad)
            // glyphs text <device> TEXT  TEXT rewritten for a device (keyboard / playstation / xbox / nintendo)
            std::string verb, rest;
            sa_util::splitVerb(args, verb, rest);
            auto parseDevice = [](const std::string &s, Device &d) {
                for (Device c : {Device::Keyboard, Device::PlayStation, Device::Xbox, Device::Nintendo, Device::Touch})
                    if (s == deviceName(c))
                        return d = c, true;
                return false;
            };
            if (verb == "on" || verb == "off")
            {
                g_on = verb == "on" && !g_envOff;
                return reply(g_on ? "ok on" : "ok off");
            }
            if (verb == "last")
            {
                Device d;
                if (!parseDevice(rest, d))
                    return reply("error glyphs last keyboard|playstation|xbox|nintendo|touch");
                g_last = static_cast<int>(d);
                return reply("ok");
            }
            if (verb == "sim") // glyphs sim mouse|pad|key: one frame of that device's use, as frame() sees it
            {
                if (rest == "mouse")
                    platform::noteRealMouseActivity(40.0f);
                else if (rest == "pad")
                    g_simPad = true;
                else
                    return reply("error glyphs sim mouse|pad");
                return reply("ok");
            }
            if (verb == "text")
            {
                const size_t sp2 = rest.find(' ');
                Device d;
                if (sp2 == std::string::npos || !parseDevice(rest.substr(0, sp2), d))
                    return reply("error glyphs text <device> TEXT");
                return reply("ok " + rewrite(rest.substr(sp2 + 1), d));
            }
            char out[256];
            std::snprintf(out, sizeof out, "ok on=%d env_off=%d setting=%d active=%s last=%s pad=%d family=%d ctx=%s seen=%llu rewritten=%llu",
                          g_on.load() ? 1 : 0, g_envOff ? 1 : 0, settings::value("controls.prompts"), deviceName(active()),
                          deviceName(static_cast<Device>(g_last.load())), platform::gamepadConnected() ? 1 : 0,
                          static_cast<int>(platform::gamepadFamily()), controls::contextName(controls::context()),
                          static_cast<unsigned long long>(g_seen.load()), static_cast<unsigned long long>(g_rewritten.load()));
            reply(out);
        });
        if (g_envOff)
        {
            std::fprintf(stderr, "[sa-glyphs] SA_GLYPHS=0: PS2 button symbols\n");
            return;
        }
        bool ok = sa_hook::replace(runtime, kFnPrintString, &printHook, g_origPrint, "glyphs");
        ok = sa_hook::replace(runtime, kFnGetNumberLines, &fontHook<&g_origLines, 4>, g_origLines, "glyphs") && ok;
        ok = sa_hook::replace(runtime, kFnProcessString, &fontHook<&g_origProcess, 5>, g_origProcess, "glyphs") && ok;
        ok = sa_hook::replace(runtime, kFnGetTextRect, &fontHook<&g_origRect, 5>, g_origRect, "glyphs") && ok;
        ok = sa_hook::replace(runtime, kFnGetStringWidth, &fontHook<&g_origWidth, 4>, g_origWidth, "glyphs") && ok;
        std::fprintf(stderr, "[sa-glyphs] button prompts follow the controller%s\n", ok ? "" : " (some font calls not hooked)");
    }
}

// See sa_modkeymap.h.
#include "game/sa_modkeymap.h"

#include "game/sa_modkeys.h"
#include "game/sa_modsettings_host.h"
#include "game/sa_modscript.h"
#include "game/sa_mods.h"
#include "game/sa_toolkeys.h"
#include "game/sa_trainer.h"
#include "game/sa_trainer_world.h"
#include "platform/platform.h"
#include "runtime/ps2_control.h"
#include "util/env.h"
#include "util/file_io.h"
#include "ui/gametext.h"
#include "util/str.h"
#include "util/u8path.h" // u8 / pathOf: a path as UTF-8 text and back

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <unordered_set>

namespace gtasa::modkeymap
{
    namespace
    {
        namespace fs = std::filesystem;
        using Clock = std::chrono::steady_clock;
        using sa_util::lower;
        using sa_util::upper;

        std::mutex g_mu;
        Doc g_doc;
        std::string g_sig = "?";
        bool g_loaded = false;
        Clock::time_point g_checked{};
        std::atomic<uint64_t> g_gen{1};
        std::atomic<int> g_live{0}; // resolved rules + presses pending: what anyChange() reports
        std::atomic<int> g_pressN{0};

        struct KeyRule
        {
            int ask = 0;
            Target t;
            mutable bool prev = false;
        };
        struct WordRule
        {
            std::string word;
            Target t;
            mutable bool prev = false, armed = false;
        };

        // a press from the "Press now" button
        struct Press
        {
            std::string mod, file, ask;
            Kind kind = Kind::Key;
            int key = 0;
            int state = 0; // 0 waits for the menu to close, 1 runs, (erased when over)
            Clock::time_point from{}, until{};
            bool fired = false, sentDown = false;
        };
        std::vector<Press> g_press;

        constexpr auto kLead = std::chrono::milliseconds(150); // the menu's fade: the script sees the key after it
        constexpr auto kHold = std::chrono::milliseconds(350);

        int usableRules(const Doc &d)
        {
            int n = 0;
            for (const Rule &r : d.rules)
                n += targetOf(r.target).ok() ? 1 : 0;
            return n;
        }
        void recount()
        {
            g_pressN = static_cast<int>(g_press.size());
            g_live = usableRules(g_doc) + g_pressN.load();
        }
        // g_mu held
        void reloadLocked(bool force)
        {
            const Clock::time_point now = Clock::now();
            if (g_loaded && !force && now - g_checked < std::chrono::milliseconds(700))
                return;
            g_checked = now;
            const std::string sig = sa_util::statStamp(storePath());
            if (g_loaded && !force && sig == g_sig)
                return;
            g_sig = sig;
            g_doc = readKeyDoc(sa_util::readFile(storePath()));
            g_loaded = true;
            ++g_gen;
            recount();
        }
        void saveLocked(const std::string &text)
        {
            std::error_code ec;
            fs::create_directories(fs::path(storePath()).parent_path(), ec);
            sa_util::writeFileAtomic(storePath(), text);
            g_sig = sa_util::statStamp(storePath());
            g_checked = Clock::now();
            g_doc = readKeyDoc(text);
            g_loaded = true;
            ++g_gen;
            recount();
        }
        // the file as text now (g_mu held)
        std::string textLocked() { return sa_util::readFile(storePath()); }

        bool keyHeld(int k)
        {
            if (k == platform::KEY_LEFT_SHIFT)
                return ps2control::keyDown(k) || ps2control::keyDown(platform::KEY_RIGHT_SHIFT);
            if (k == platform::KEY_LEFT_CONTROL)
                return ps2control::keyDown(k) || ps2control::keyDown(platform::KEY_RIGHT_CONTROL);
            if (k == platform::KEY_LEFT_ALT)
                return ps2control::keyDown(k) || ps2control::keyDown(platform::KEY_RIGHT_ALT);
            return ps2control::keyDown(k);
        }
        platform::GamepadButton padButton(size_t i)
        {
            static const platform::GamepadButton b[] = {platform::GAMEPAD_DPAD_UP,   platform::GAMEPAD_DPAD_DOWN,      platform::GAMEPAD_DPAD_LEFT,
                                                        platform::GAMEPAD_DPAD_RIGHT, platform::GAMEPAD_SOUTH,           platform::GAMEPAD_EAST,
                                                        platform::GAMEPAD_WEST,      platform::GAMEPAD_NORTH,           platform::GAMEPAD_LEFT_SHOULDER,
                                                        platform::GAMEPAD_RIGHT_SHOULDER, platform::GAMEPAD_START,       platform::GAMEPAD_BACK,
                                                        platform::GAMEPAD_LEFT_STICK, platform::GAMEPAD_RIGHT_STICK};
            return b[i];
        }
        // the player's key / pad buttons are down, and the game may treat them as the game's (no menu open ...)
        bool targetDown(const Target &t)
        {
            if (t.key)
                return modscript::keysForGame(t.key) && keyHeld(t.key);
            if (!t.pad || !modscript::keysForGame(0))
                return false;
            for (size_t i = 0; i < padButtonNames().size(); ++i)
                if ((t.pad >> i & 1u) && !platform::gamepadButton(padButton(i)))
                    return false;
            return true;
        }

        std::string idOf(const std::string &mod, const std::string &file, bool lua) { return mod + "\n" + (lua ? std::string("*lua") : file); }
        bool sameScript(const Press &p, const std::string &mod, const std::string &file, bool lua)
        {
            return p.mod == mod && (lua ? p.kind == Kind::Lua : (p.kind != Kind::Lua && p.file == file));
        }
        // g_mu held: moves a press along; true when it is over
        bool stepPress(Press &p)
        {
            const Clock::time_point now = Clock::now();
            if (p.state == 0)
            {
                if (trainer::panelOpen())
                    return false;
                p.state = 1;
                p.from = now + kLead;
                p.until = p.from + kHold;
            }
            return now >= p.until;
        }
        bool pressRunning(const Press &p) { return p.state == 1 && Clock::now() >= p.from && Clock::now() < p.until; }
    } // namespace

    struct ScriptRules
    {
        std::vector<KeyRule> keys;
        std::vector<WordRule> words;
    };

    bool keymapOn()
    {
        static const bool on = sa_env::defaultOn("SA_MODKEYMAP");
        return on;
    }
    bool anyChange() { return g_live.load(std::memory_order_relaxed) > 0; }

    std::string storePath() { return trainer::world::iniFolderFile("SA_MODKEYMAP_FILE", "modkeys.ini"); }

    Doc doc()
    {
        std::lock_guard<std::mutex> l(g_mu);
        reloadLocked(false);
        return g_doc;
    }
    const Rule *ruleOf(const Doc &d, const std::string &mod, const std::string &file, Kind kind, const std::string &ask)
    {
        return findRule(d, mod, kind == Kind::Lua ? std::string() : file, kind, ask);
    }

    Target targetOf(const std::string &target)
    {
        Target t;
        if (isPadTarget(target))
        {
            const std::vector<std::string> b = padButtons(target);
            const std::vector<std::string> &all = padButtonNames();
            for (const std::string &n : b)
                t.pad |= 1u << (std::find(all.begin(), all.end(), n) - all.begin());
            return t;
        }
        t.key = modkeys::keyOfName(target);
        return t;
    }

    std::string refusalFor(int key)
    {
        if (key == platform::KEY_ESCAPE)
            return "Esc cancels here and is the menu's key: scripts never see it";
        for (const toolkeys::Reserved &p : toolkeys::reservedKeys())
            if (!p.control && p.key == key)
                return std::string(platform::keyName(key)) + " is " + p.what + ": scripts never see it";
        return {};
    }

    bool setRule(const std::string &mod, const std::string &file, Kind kind, const std::string &ask, const std::string &target, std::string &why)
    {
        if (!keymapOn())
            return why = "key changes are off (SA_MODKEYMAP=0)", false;
        const Target t = targetOf(target);
        if (!t.ok())
            return why = "\"" + target + "\" is not a key or a pad button", false;
        if (t.key)
            if (const std::string r = refusalFor(t.key); !r.empty())
                return why = r, false;
        bool ok = false;
        std::lock_guard<std::mutex> l(g_mu);
        const std::string text = withRule(textLocked(), {mod, kind == Kind::Lua ? std::string() : file, kind, ask, target}, &ok);
        if (!ok)
            return why = "cannot store that key", false;
        saveLocked(text);
        return true;
    }
    void resetRule(const std::string &mod, const std::string &file, Kind kind, const std::string &ask)
    {
        std::lock_guard<std::mutex> l(g_mu);
        saveLocked(withoutRule(textLocked(), {mod, kind == Kind::Lua ? std::string() : file, kind, ask, ""}));
    }
    void resetMod(const std::string &mod)
    {
        std::lock_guard<std::mutex> l(g_mu);
        saveLocked(withoutMod(textLocked(), mod));
    }

    // ---- the script hosts ----
    namespace
    {
        void reloadRules(Cache &c, const std::string &mod, const std::string &file, bool lua)
        {
            std::lock_guard<std::mutex> l(g_mu);
            c.gen = g_gen.load();
            std::shared_ptr<ScriptRules> r;
            for (const Rule &ru : g_doc.rules)
            {
                if (ru.mod != mod)
                    continue;
                if (lua ? ru.kind != Kind::Lua : (ru.kind == Kind::Lua || ru.file != file))
                    continue;
                const Target t = targetOf(ru.target);
                if (!t.ok())
                    continue;
                if (!r)
                    r = std::make_shared<ScriptRules>();
                if (ru.kind == Kind::Word)
                {
                    WordRule w;
                    w.word = upper(ru.ask), w.t = t;
                    r->words.push_back(std::move(w));
                }
                else if (const int k = modkeys::keyOfName(ru.ask))
                {
                    KeyRule kr;
                    kr.ask = k, kr.t = t;
                    r->keys.push_back(std::move(kr));
                }
            }
            c.rules = r;
        }
    } // namespace

    bool askKey(Cache &c, const std::string &mod, const std::string &file, bool lua, int key, bool &down)
    {
        if (c.gen != g_gen.load())
            reloadRules(c, mod, file, lua);
        bool handled = false;
        down = false;
        if (c.rules)
            for (const KeyRule &r : c.rules->keys)
                if (r.ask == key)
                {
                    down = targetDown(r.t);
                    handled = true;
                    break;
                }
        if (g_pressN.load() > 0)
        {
            std::lock_guard<std::mutex> l(g_mu);
            for (size_t i = 0; i < g_press.size();)
            {
                Press &p = g_press[i];
                if (stepPress(p) && p.kind != Kind::Lua)
                {
                    g_press.erase(g_press.begin() + static_cast<long>(i));
                    recount();
                    continue;
                }
                if (p.kind != Kind::Word && p.key == key && sameScript(p, mod, file, lua) && pressRunning(p))
                    down = handled = true;
                ++i;
            }
        }
        return handled;
    }

    bool askWord(Cache &c, const std::string &mod, const std::string &file, const std::string &word)
    {
        if (c.gen != g_gen.load())
            reloadRules(c, mod, file, false);
        bool fire = false;
        if (c.rules)
            for (const WordRule &w : c.rules->words)
                if (w.word == word)
                {
                    const bool now = targetDown(w.t);
                    fire = now && w.armed && !w.prev;
                    w.prev = now;
                    w.armed = true;
                    break;
                }
        if (g_pressN.load() > 0)
        {
            std::lock_guard<std::mutex> l(g_mu);
            for (size_t i = 0; i < g_press.size();)
            {
                Press &p = g_press[i];
                if (stepPress(p))
                {
                    g_press.erase(g_press.begin() + static_cast<long>(i));
                    recount();
                    continue;
                }
                if (p.kind == Kind::Word && !p.fired && p.ask == word && sameScript(p, mod, file, false) && pressRunning(p))
                    p.fired = fire = true;
                ++i;
            }
        }
        return fire;
    }

    void luaEvents(Cache &c, const std::string &mod, std::vector<int> &pressed, std::vector<int> &released)
    {
        if (c.gen != g_gen.load())
            reloadRules(c, mod, std::string(), true);
        if (c.rules)
        {
            auto asked = [&](int k) {
                for (const KeyRule &r : c.rules->keys)
                    if (r.ask == k)
                        return true;
                return false;
            };
            pressed.erase(std::remove_if(pressed.begin(), pressed.end(), asked), pressed.end());
            released.erase(std::remove_if(released.begin(), released.end(), asked), released.end());
            for (const KeyRule &r : c.rules->keys)
            {
                const bool now = targetDown(r.t);
                if (now && !r.prev)
                    pressed.push_back(r.ask);
                else if (!now && r.prev)
                    released.push_back(r.ask);
                r.prev = now;
            }
        }
        if (g_pressN.load() > 0)
        {
            std::lock_guard<std::mutex> l(g_mu);
            for (size_t i = 0; i < g_press.size();)
            {
                Press &p = g_press[i];
                if (p.kind != Kind::Lua || p.mod != mod)
                {
                    ++i;
                    continue;
                }
                const bool over = stepPress(p);
                if (!over && pressRunning(p) && !p.sentDown)
                    p.sentDown = true, pressed.push_back(p.key);
                if (over)
                {
                    if (p.sentDown)
                        released.push_back(p.key);
                    g_press.erase(g_press.begin() + static_cast<long>(i));
                    recount();
                    continue;
                }
                ++i;
            }
        }
    }

    void pressNow(const std::string &mod, const std::string &file, Kind kind, const std::string &ask)
    {
        if (!keymapOn())
            return;
        Press p;
        p.mod = mod, p.file = kind == Kind::Lua ? std::string() : file, p.kind = kind, p.ask = kind == Kind::Word ? upper(ask) : ask;
        if (kind != Kind::Word)
            p.key = modkeys::keyOfName(ask);
        if (kind != Kind::Word && !p.key)
            return;
        std::lock_guard<std::mutex> l(g_mu);
        g_press.erase(std::remove_if(g_press.begin(), g_press.end(), [&](const Press &o) { return o.mod == p.mod && o.file == p.file && o.kind == p.kind && o.ask == p.ask; }),
                      g_press.end());
        g_press.push_back(std::move(p));
        recount();
    }
    bool pressPending()
    {
        std::lock_guard<std::mutex> l(g_mu);
        return !g_press.empty();
    }

    // ---- the notice ----
    void noteUse(const std::string &mod, const std::string &keyName)
    {
        if (!keymapOn() || mod.empty())
            return;
        static std::unordered_set<std::string> checked; // game thread only
        if (!checked.insert(mod).second)
            return;
        std::lock_guard<std::mutex> l(g_mu);
        reloadLocked(false);
        std::string text = textLocked();
        if (!g_doc.seeded)
        {
            // the first run with this feature: the mods that are already installed are not "new"
            std::error_code ec;
            if (mods::ModDisc *md = mods::current())
                for (const fs::directory_entry &e : fs::directory_iterator(md->root(), ec))
                    if (e.is_directory(ec) && !sa_util::startsWith(sa_util::u8(e.path().filename()), "."))
                        text = withNotified(text, sa_util::u8(e.path().filename()));
            text = withSeeded(text);
            saveLocked(text);
        }
        if (wasNotified(g_doc, mod))
            return;
        saveLocked(withNotified(text, mod));
        trainer::showToast("This mod uses " + keyName + ". Change it in F5 > Mods > " + mod + " > Keys", 6.0f);
    }

    // ---- the capture ----
    namespace
    {
        Capture g_cap;
        bool g_capOn = false, g_capArmed = false;
        uint32_t g_capPad = 0;
        std::mutex g_capMu;
    } // namespace
    void armCapture(Capture c)
    {
        std::lock_guard<std::mutex> l(g_capMu);
        g_cap = std::move(c);
        g_capOn = true, g_capArmed = false, g_capPad = 0;
    }
    bool capturing()
    {
        std::lock_guard<std::mutex> l(g_capMu);
        return g_capOn;
    }
    Capture capturingWhat()
    {
        std::lock_guard<std::mutex> l(g_capMu);
        return g_cap;
    }
    void cancelCapture()
    {
        std::lock_guard<std::mutex> l(g_capMu);
        g_capOn = false;
    }
    bool captureFrame(const std::vector<int> &pressedKeys, uint32_t padHeld, bool anyKeyHeld)
    {
        Capture cap;
        {
            std::lock_guard<std::mutex> l(g_capMu);
            if (!g_capOn)
                return false;
            if (!g_capArmed)
            {
                g_capArmed = !anyKeyHeld && padHeld == 0;
                return true;
            }
            cap = g_cap;
        }
        std::string target;
        for (int k : pressedKeys)
        {
            if (k == platform::KEY_ESCAPE)
            {
                cancelCapture();
                trainer::showToast("Not changed");
                return false;
            }
            if (const std::string why = refusalFor(k); !why.empty())
            {
                trainer::showToast("Not that key: " + why);
                return true;
            }
            target = platform::keyName(k);
            break;
        }
        if (target.empty())
        {
            std::lock_guard<std::mutex> l(g_capMu);
            g_capPad |= padHeld;
            if (padHeld != 0 || g_capPad == 0)
                return true;
            std::vector<std::string> names;
            for (size_t i = 0; i < padButtonNames().size(); ++i)
                if (g_capPad >> i & 1u)
                    names.push_back(padButtonNames()[i]);
            target = padTarget(names);
        }
        cancelCapture();
        std::string why;
        bool done = false;
        if (cap.setting && isPadTarget(target))
            why = "this setting takes a key, not pad buttons";
        else
            done = cap.setting ? modsettings::host::setValue(cap.mod, cap.ask, target, why) : setRule(cap.mod, cap.file, cap.kind, cap.ask, target, why);
        if (done)
            trainer::showToast(ui::gametext::tagged("{0} is now {1}", {cap.what, targetLabel(target)}));
        else
            trainer::showToast("Not changed: " + why);
        return false;
    }

    // ---- the control command (tests) ----
    void install()
    {
        static bool done = false;
        if (done || !keymapOn())
            return;
        done = true;
        {
            std::lock_guard<std::mutex> l(g_mu);
            reloadLocked(true);
        }
        ps2control::addCommand("modkeymap", [](const std::string &args, ps2control::Reply reply) {
            std::string verb, rest;
            sa_util::splitVerb(args, verb, rest);
            // rest: parts separated by ';' = mod;file;kind(k|w|l);ask[;target]
            const std::vector<std::string> p = sa_util::splitParts(rest, ';');
            auto kindOf = [&](size_t i) { return p.size() > i && p[i] == "w" ? Kind::Word : p.size() > i && p[i] == "l" ? Kind::Lua : Kind::Key; };
            if (verb == "set" && p.size() >= 5)
            {
                std::string why;
                return reply(setRule(p[0], p[1], kindOf(2), p[3], p[4], why) ? "ok" : "error " + why);
            }
            if (verb == "reset" && p.size() >= 4)
                return resetRule(p[0], p[1], kindOf(2), p[3]), reply("ok");
            if (verb == "resetmod" && !p.empty())
                return resetMod(p[0]), reply("ok");
            if (verb == "press" && p.size() >= 4)
                return pressNow(p[0], p[1], kindOf(2), p[3]), reply("ok");
            if (verb == "capture" && p.size() >= 4)
                return armCapture({p[0], p[1], p[3], p[3], kindOf(2)}), reply("ok");
            if (verb == "cancel")
                return cancelCapture(), reply("ok");
            if (verb.empty() || verb == "list" || verb == "state")
            {
                const Doc d = doc();
                std::string out = "ok rules=" + std::to_string(d.rules.size()) + " active=" + (anyChange() ? "1" : "0") + " damaged=" + std::to_string(d.damaged) +
                                  " capture=" + (capturing() ? "1" : "0") + " press=" + (pressPending() ? "1" : "0");
                for (const Rule &r : d.rules)
                    out += " | " + r.mod + ";" + r.file + ";" + kindToken(r.kind) + ";" + r.ask + ";" + r.target;
                for (const std::string &n : d.notified)
                    out += " | notified;" + n;
                return reply(out);
            }
            reply("error usage: modkeymap [list | set mod;file;k|w|l;ask;target | reset mod;file;kind;ask | resetmod mod | press mod;file;kind;ask | capture mod;file;kind;ask | cancel]");
        });
    }
}

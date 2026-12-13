// See sa_modkeymap_page.h.
#include "game/sa_modkeymap_page.h"

#include "game/sa_modkeymap.h"
#include "game/sa_modkeys.h"
#include "game/sa_modsettings_host.h"
#include "game/sa_mods.h"
#include "game/sa_trainer.h"
#include "platform/platform.h"
#include "ui/gametext.h"
#include "util/str.h"

#include <algorithm>

namespace gtasa::modkeymap::page
{
    namespace
    {
        using modkeys::ModKey;
        using ui::gametext::tagged; // a text with a key, a mod or a count in it: shown in the menu language (ui/gametext.h)
        enum Tone { kDim = 0, kTeal, kGreen, kAmber, kRed, kBlue, kPurple };

        struct State
        {
            const ModKey *k = nullptr;
            const Rule *rule = nullptr;
            std::string now;        // what answers the ask now
            std::string said;       // what the mod itself says
            modkeys::Clash clash;
            bool changed = false;
        };

        const Rule *ruleFor(const Doc &d, const ModKey &k) { return k.type == ModKey::Type::Script || k.type == ModKey::Type::Word || k.type == ModKey::Type::Lua ? ruleOf(d, k.mod, k.file, k.kind, k.ask) : nullptr; }

        // the setting's current value and default (a [settings] key)
        bool settingOf(const ModKey &k, std::string &value, std::string &def)
        {
            modsettings::Def d;
            if (!modsettings::host::def(k.mod, k.settingKey, d))
                return false;
            value = modsettings::host::valueOf(k.mod, k.settingKey);
            def = d.def;
            return true;
        }

        std::string said(const ModKey &k, const std::string &readme)
        {
            if (!k.note.empty())
                return k.note;
            const std::string r = mentionIn(readme, k.type == ModKey::Type::Word ? k.ask : k.ask);
            return r.empty() ? std::string() : tagged("readme: {0}", {r});
        }

        State keyStateOf(const ModKey &k, const Doc &d, const std::string &readme)
        {
            State s;
            s.k = &k;
            s.rule = ruleFor(d, k);
            s.said = said(k, readme);
            s.changed = s.rule != nullptr;
            int effective = k.key;
            if (s.rule)
            {
                s.now = targetLabel(s.rule->target);
                effective = isPadTarget(s.rule->target) ? 0 : targetOf(s.rule->target).key;
            }
            else if (k.type == ModKey::Type::Setting)
                s.now = k.ask;
            if (k.type != ModKey::Type::Info || k.key)
                s.clash = modkeys::clashOf(effective, k.mod);
            return s;
        }

        // the names of what else uses the key: a control of the game in the menu language, a mod's own name
        std::string usedBy(const State &s)
        {
            std::string out;
            for (const std::string &by : s.clash.names)
                out += (out.empty() ? "" : ", ") + tagged("{0}", {by});
            return out;
        }
        std::string subText(const State &s, bool withMod)
        {
            std::string t = s.said.empty() ? tagged(s.k->type == ModKey::Type::Setting ? "set on the mod's Settings page" : "not named by the mod", {}) : s.said;
            if (!s.clash.alsoUsedBy.empty())
                t += "  -  " + tagged("also used by: {0}", {usedBy(s)});
            if (withMod)
                t = s.k->mod + "  -  " + t;
            return t;
        }
        void addMarks(Row &r, const State &s)
        {
            if (s.changed)
                r.marks.push_back({"CHANGED", kTeal});
            if (s.clash.tier == 2)
                r.marks.push_back({"clash", kRed}), r.stripe = kRed;
            else if (s.clash.tier == 1)
                r.marks.push_back({"game key", kAmber}), r.stripe = kAmber;
            else if (s.clash.tier == 3)
                r.marks.push_back({"2 mods", kPurple}), r.stripe = kPurple;
            else if (s.changed)
                r.stripe = kTeal;
            if (!s.changed && s.k->type != ModKey::Type::Setting)
                r.marks.push_back({s.k->seen ? TR_NOOP("seen") : TR_NOOP("guess"), s.k->seen ? kGreen : kDim});
        }

        std::string helpOf(const State &s)
        {
            const ModKey &k = *s.k;
            std::string h = tagged("{0} in {1}", {k.label, k.mod}) + "\n";
            if (!k.shownFile.empty())
                h += tagged("Where: {0}", {k.shownFile}) + "\n";
            switch (k.type)
            {
            case ModKey::Type::Script: h += tagged("A script of the mod asks whether this key is down.", {}) + "\n"; break;
            case ModKey::Type::Word: h += tagged("A script of the mod waits for this word to be typed, like a cheat code. A key can fire it instead.", {}) + "\n"; break;
            case ModKey::Type::Lua: h += tagged("The mod's Lua script reads this key (keys.down / keys.on).", {}) + "\n"; break;
            case ModKey::Type::Setting: h += tagged("A key on the mod's Settings page.", {}) + "\n"; break;
            case ModKey::Type::Info: h += tagged("The mod names this key, but no script of it was seen asking for it, so it cannot be changed here.", {}) + "\n"; break;
            }
            h += (s.said.empty() ? tagged("The mod does not say what it is for.", {}) : tagged("The mod says: {0}", {s.said})) + "\n";
            h += tagged(k.seen ? "Seen in use while the game ran (exact)." : "Found in the files, not seen in use yet (a guess).", {}) + "\n";
            if (s.changed)
                h += "\n" + tagged("Changed: the script asks for {0}, you use {1}.", {k.label, s.now}) + "\n";
            if (!s.clash.alsoUsedBy.empty())
                h += "\n" + tagged("Also used by: {0}.", {usedBy(s)}) + "\n";
            h += "\n" + tagged("Enter opens the key: Choose another key, Press now, Reset.", {});
            return h;
        }
    } // namespace

    std::string Summary::text() const
    {
        std::string s = tagged(keys == 1 ? "{0} key" : "{0} keys", {std::to_string(keys)});
        if (changed)
            s += ", " + tagged("{0} changed", {std::to_string(changed)});
        if (clashes)
            s += ", " + tagged(clashes == 1 ? "{0} clash" : "{0} clashes", {std::to_string(clashes)});
        return s;
    }

    Summary keysSummary(const std::string &mod)
    {
        Summary s;
        const Doc d = doc();
        for (const ModKey &k : modkeys::modKeys(mod))
        {
            if (k.type == ModKey::Type::Info)
                continue;
            ++s.keys;
            const Rule *r = ruleFor(d, k);
            s.changed += r ? 1 : 0;
            const int effective = r ? (isPadTarget(r->target) ? 0 : targetOf(r->target).key) : k.key;
            const modkeys::Clash c = effective ? modkeys::clashOf(effective, k.mod) : modkeys::Clash{};
            s.clashes += c.tier == 2 ? 1 : 0;
        }
        return s;
    }

    namespace
    {
        void beginKeyCapture(const ModKey &k)
        {
            Capture c;
            c.mod = k.mod, c.file = k.file, c.kind = k.kind, c.ask = k.type == ModKey::Type::Setting ? k.settingKey : k.ask, c.what = k.label, c.setting = k.type == ModKey::Type::Setting;
            if (k.type == ModKey::Type::Word)
                c.what = k.label;
            armCapture(std::move(c));
        }
        bool capturingThis(const ModKey &k)
        {
            if (!capturing())
                return false;
            const Capture c = capturingWhat();
            return c.mod == k.mod && c.file == k.file && c.kind == k.kind && c.ask == (k.type == ModKey::Type::Setting ? k.settingKey : k.ask) && c.setting == (k.type == ModKey::Type::Setting);
        }
        const char *const kChooseHelp = TR_NOOP(
            "Press Enter, then press the key you want (Esc cancels). On a pad: hold the buttons you want together and let go. The mod's own key then does nothing for "
            "this script, and the old key is free for the game. The mod's files are not changed.");
    } // namespace

    void keysRows(std::vector<Row> &rows, const std::string &mod, const std::string &readme, int keyPage)
    {
        const std::vector<ModKey> keys = modkeys::modKeys(mod);
        const Doc d = doc();
        const bool all = mod.empty();
        {
            Row r;
            r.kind = Row::Info;
            r.label = all ? "Mod keys" : "Keys";
            r.value = keysSummary(mod).text();
            r.help = tagged(all ? "The keys the enabled mods' scripts ask for." : "The keys this mod's scripts ask for.", {}) + "\n" +
                     tagged("Open a key to choose another key (or pad buttons) for it, press it for the script (for a pad or a phone), or reset it. Changes are kept when the mod is "
                     "updated or switched off and on, and are saved with your settings. The mod's files are not touched.", {}) + "\n" +
                     tagged("Red: the same key as one of the game's own; amber: a game control (CJ reacts too); purple: another mod uses it. \"seen\": the script asked while the game ran (exact); "
                     "\"guess\": found in its files.", {});
            rows.push_back(std::move(r));
        }
        if (keys.empty())
        {
            Row r;
            r.kind = Row::Info;
            r.label = "No keys found";
            r.help = all ? "No enabled mod has a script that tests a key. A mod with only PC plug-ins (.asi) has no keys here: that code does not run."
                         : "No key found for this mod yet: its scripts have not asked for one, and its files do not name one. Keys show here once a script asks for them while the game runs.";
            rows.push_back(std::move(r));
        }
        for (size_t i = 0; i < keys.size(); ++i)
        {
            const ModKey &k = keys[i];
            const State s = keyStateOf(k, d, readme);
            Row r;
            r.kind = k.type == ModKey::Type::Info ? Row::Info : Row::Sub;
            r.label = k.label;
            r.value = s.changed ? "-> " + s.now : "";
            r.sub = subText(s, all);
            r.wholeSub = true;
            addMarks(r, s);
            r.help = helpOf(s);
            if (r.kind == Row::Sub)
            {
                r.page = keyPage;
                r.arg = static_cast<int>(i) * 2 + (all ? 1 : 0);
            }
            rows.push_back(std::move(r));
            // a clash gets its one-press way out right below it
            if (s.clash.tier > 0 && k.type != ModKey::Type::Info)
            {
                Row c;
                c.kind = Row::Item;
                c.label = "Choose another key";
                c.indent = 1;
                c.value = capturingThis(k) ? "press a key now..." : "";
                const ModKey copy = k;
                c.enter = [copy] { beginKeyCapture(copy); };
                c.help = tagged("Also used by: {0}.", {usedBy(s)}) + "\n" + tagged(kChooseHelp, {});
                rows.push_back(std::move(c));
            }
        }
        // reset
        std::vector<std::string> mods;
        for (const ModKey &k : keys)
            if (ruleFor(d, k) && std::find(mods.begin(), mods.end(), k.mod) == mods.end())
                mods.push_back(k.mod);
        for (const std::string &m : mods)
        {
            Row r;
            r.kind = Row::Item;
            r.label = all ? tagged("Reset the keys of {0}", {m}) : std::string(TR_NOOP("Reset all keys of this mod"));
            r.value = tagged("{0} changed", {std::to_string(countFor(d, m))});
            r.enter = [m] {
                resetMod(m);
                trainer::showToast(tagged("Keys of {0}: the mod's own keys again", {m}));
            };
            r.help = "Every key of this mod goes back to the one the mod asks for.";
            rows.push_back(std::move(r));
        }
    }

    void keyPageRows(std::vector<Row> &rows, const std::string &mod, int index, const std::string &readme, const std::function<void()> &closeMenu)
    {
        const std::vector<ModKey> keys = modkeys::modKeys(mod);
        if (index < 0 || index >= static_cast<int>(keys.size()))
        {
            Row r;
            r.kind = Row::Info;
            r.label = "This key is gone";
            r.help = "The list changed (a mod was switched off or its scripts changed). Go back.";
            rows.push_back(std::move(r));
            return;
        }
        const ModKey k = keys[static_cast<size_t>(index)];
        const Doc d = doc();
        const State s = keyStateOf(k, d, readme);
        auto info = [&](std::string label, std::string value, std::string help, int stripe = -1) {
            Row r;
            r.kind = Row::Info;
            r.label = std::move(label);
            r.value = std::move(value);
            r.help = std::move(help);
            r.stripe = stripe;
            rows.push_back(std::move(r));
        };
        {
            Row r;
            r.kind = Row::Info;
            r.label = k.mod;
            r.longName = true;
            r.sub = k.type == ModKey::Type::Word      ? tagged("{0} (a word the script waits for)", {k.label})
                    : k.type == ModKey::Type::Setting ? tagged("{0} (a setting of the mod)", {k.label})
                                                      : tagged("{0} (a key the script asks for)", {k.label});
            r.wholeSub = true;
            r.help = helpOf(s);
            rows.push_back(std::move(r));
        }
        info(TR_NOOP("The mod says"), s.said.empty() ? TR_NOOP("nothing") : "", s.said.empty() ? TR_NOOP("The mod's readme, mod.ini and ini files do not say what this key is for.") : s.said);
        if (!s.said.empty())
            rows.back().sub = s.said, rows.back().wholeSub = true;
        std::string value, def;
        const bool isSetting = k.type == ModKey::Type::Setting && settingOf(k, value, def);
        info(TR_NOOP("Used now"), isSetting ? (value.empty() ? TR_NOOP("none") : value) : s.changed ? s.now : k.ask,
             isSetting ? TR_NOOP("The key on the mod's Settings page.") : s.changed ? tagged("You changed it: the script asks for {0} and gets {1}.", {k.label, s.now}) : TR_NOOP("Not changed: the script's own key."));
        if (!s.clash.alsoUsedBy.empty())
            info(TR_NOOP("Also used by"), usedBy(s),
                 tagged("With the key you use now, these react as well: {0}.", {usedBy(s)}) + "\n" + tagged("Outside the menus both the game and the mod see the press. Choose another key to avoid it.", {}),
                 s.clash.tier == 2 ? kRed : s.clash.tier == 1 ? kAmber : kPurple);
        if (k.type == ModKey::Type::Info)
            return;
        {
            Row r;
            r.kind = Row::Item;
            r.label = "Choose another key";
            r.value = capturingThis(k) ? "press a key now..." : "";
            r.enter = [k] { beginKeyCapture(k); };
            r.help = kChooseHelp;
            rows.push_back(std::move(r));
        }
        if (k.type != ModKey::Type::Setting)
        {
            Row r;
            r.kind = Row::Item;
            r.label = k.type == ModKey::Type::Word ? tagged("Type {0} now", {k.ask}) : tagged("Press {0} now", {k.label});
            const ModKey copy = k;
            r.enter = [copy, closeMenu] {
                pressNow(copy.mod, copy.file, copy.kind, copy.ask);
                if (closeMenu)
                    closeMenu();
                trainer::showToast(copy.type == ModKey::Type::Word ? tagged("Typing {0} for {1}", {copy.ask, copy.mod}) : tagged("Pressing {0} for {1}", {copy.label, copy.mod}));
            };
            r.help = tagged("For a pad or a phone: closes this menu, then presses {0} for this script only, for a moment, as if you had pressed it. Nothing else sees it.", {k.label});
            rows.push_back(std::move(r));
        }
        if (s.changed || (isSetting && value != def))
        {
            Row r;
            r.kind = Row::Item;
            r.label = "Reset";
            r.value = isSetting ? def : k.ask;
            const ModKey copy = k;
            const std::string defCopy = def;
            r.enter = [copy, defCopy, isSetting] {
                if (isSetting)
                {
                    std::string why;
                    modsettings::host::setValue(copy.mod, copy.settingKey, defCopy, why);
                }
                else
                    resetRule(copy.mod, copy.file, copy.kind, copy.ask);
                trainer::showToast(tagged("{0}: back to the mod's own", {copy.label}));
            };
            r.help = isSetting ? tagged("Back to the setting's default ({0}).", {def}) : tagged("Back to the key the mod asks for ({0}).", {k.ask});
            rows.push_back(std::move(r));
        }
    }
}

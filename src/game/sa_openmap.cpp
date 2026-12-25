// [sa fork] See sa_openmap.h.
#include "game/sa_openmap.h"

#include "game/sa_achievements.h"
#include "game/sa_mods.h"
#include "game/sa_modsettings_host.h"
#include "game/sa_net_map.h"
#include "game/sa_trainer.h"
#include "runtime/ps2_control.h"
#include "util/kv.h"
#include "util/str.h"
#include "util/strfmt.h"

#include <atomic>
#include <optional>

namespace gtasa::openmap
{
    namespace
    {
        constexpr const char *kFolder = "open-map", *kEnabled = "enabled";
        std::atomic<bool> g_on{false};
        std::atomic<int> g_force{-1}; // `openmap force`: 1 on, 0 off, -1 the setting

        std::optional<mods::ModDisc::ModEntry> modFolder()
        {
            if (mods::ModDisc *md = mods::current())
                for (const mods::ModDisc::ModEntry &e : md->enabledMods())
                    if (sa_util::lowerAscii(e.name) == kFolder)
                    {
                        (void)modsettings::host::of(e.name, e.dir); // reads the declarations and settings.ini
                        return e;
                    }
            return std::nullopt;
        }
        void readSwitch()
        {
            const std::optional<mods::ModDisc::ModEntry> mod = modFolder();
            const int force = g_force.load();
            g_on = force >= 0 ? force == 1 : mod && sa_util::truthy(modsettings::host::valueOf(mod->name, kEnabled));
        }
        void frame()
        {
            static unsigned count = 0;
            if (count++ % 30 == 0)
                readSwitch();
            static bool told = false;
            if (!told && on() && trainer::playerReady() && net::wholemap::storyKeepsClosed())
                told = true, achievements::ruleHit("open-map");
        }
    }

    bool on() { return g_on.load(std::memory_order_relaxed); }
    bool installed() { return modFolder().has_value(); }
    bool flip(bool want, std::string &why)
    {
        const std::optional<mods::ModDisc::ModEntry> mod = modFolder();
        if (!mod)
            return why = "the open-map mod folder is not installed or switched off", false;
        if (!modsettings::host::setValue(mod->name, kEnabled, want ? "on" : "off", why))
            return false;
        readSwitch();
        return true;
    }

    void install()
    {
        trainer::addFrameCallback(frame);
        ps2control::addCommand("openmap", [](const std::string &args, ps2control::Reply reply) {
            std::string verb, value;
            sa_util::splitVerb(args, verb, value);
            if (verb == "force" && (value == "on" || value == "off" || value == "auto"))
                g_force = value == "on" ? 1 : value == "off" ? 0 : -1, readSwitch();
            else if (!verb.empty())
                return reply("error usage: openmap [force on|off|auto]");
            reply(sa_str::fmt<64>("ok on=%d force=%d installed=%d", on(), g_force.load(), installed()));
        });
    }
}

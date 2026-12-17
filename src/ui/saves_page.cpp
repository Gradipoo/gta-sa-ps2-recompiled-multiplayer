// [sa] See saves_page.h.
#include "ui/saves_page.h"

#include "game/sa_quicksave.h"
#include "settings/settings.h"
#include "ui/gametext.h"
#include "ui/row_page.h"
#include "ui/theme.h"
#include "util/clock.h"
#include "util/strfmt.h"

#include "imgui.h"

#include <string>
#include <vector>

namespace ui::savespage
{
    namespace
    {
        namespace qs = gtasa::quicksave;
        using gametext::tagged;
        using rowpage::Row;
        using sa_str::fmt;

        rowpage::Page g_page("saves", "savespage", TR_NOOP("SAVES"));
        std::filesystem::path g_asked; // the save whose row was pressed once
        double g_askedUntil = 0.0;

        // a row for a switch or a setting with a short list of values: the same one F2's pages have
        Row valueRow(const char *key)
        {
            const settings::Spec &s = *settings::byKey(key);
            const int now = settings::value(key), n = static_cast<int>(s.choices.size());
            if (s.type == settings::Type::Toggle)
            {
                const auto turn = [&s, now](int) { settings::set(s.key, now ? 0 : 1); };
                return {Row::Choice, s.label, now ? TR_NOOP("On") : TR_NOOP("Off"), s.help, [turn] { turn(1); }, turn};
            }
            int at = 0;
            for (int i = 0; i < n; ++i)
                at = s.choices[static_cast<size_t>(i)].value == now ? i : at;
            const auto turn = [&s, at, n](int d) { settings::set(s.key, s.choices[static_cast<size_t>((at + d + n) % n)].value); };
            return {Row::Choice, s.label, s.choices[static_cast<size_t>(at)].label, s.help, [turn] { turn(1); }, turn};
        }

        Row fileRow(const qs::Info &i)
        {
            const bool asked = g_asked == i.path && ImGui::GetTime() < g_askedUntil;
            const std::string when = sa_clock::localStamp("%Y-%m-%d %H:%M", i.time);
            const unsigned minutes = i.playMs / 60000u;
            std::string help = tagged("Played {0}, clock {1}.", {fmt<32>("%u:%02u", minutes / 60u, minutes % 60u), fmt<16>("%02d:%02d", i.hour, i.minute)});
            if (!i.title.empty())
                help = tagged("Last mission: {0}.", {i.title}) + " " + help;
            return {Row::Action, i.kind == qs::Kind::Auto ? TR_NOOP("Autosave") : i.kind == qs::Kind::Mission ? TR_NOOP("Before the mission") : TR_NOOP("Quick save"),
                    asked ? std::string(TR_NOOP("Press again to load")) : i.place.empty() ? when : i.place + ", " + when,
                    help + " " + TR_NOOP("Loading it loses what you did since your last save."),
                    [path = i.path, asked] {
                        if (!asked)
                            return g_asked = path, g_askedUntil = ImGui::GetTime() + 4.0, void();
                        g_asked.clear();
                        g_page.leaveToGame();
                        qs::load(path);
                    },
                    {}};
        }

        rowpage::Content content(bool opened)
        {
            if (opened)
                g_asked.clear();
            rowpage::Content c;
            const std::string why = qs::whyNotNow();
            c.head = gametext::trs(why.empty() ? TR_NOOP("Quick saves and autosaves are kept beside your eight saves and never replace one of them.") : why);
            c.headColour = why.empty() ? theme::palette().dim : theme::palette().red;
            c.rows.push_back({Row::Action, TR_NOOP("Quick save now"), qs::saveKeyText(), TR_NOOP("Saves where you stand. The three newest quick saves are kept."),
                              [] {
                                  if (const std::string no = qs::whyNotNow(); !no.empty())
                                      return g_page.say(no);
                                  qs::save();
                              },
                              {}});
            c.rows.push_back({Row::Heading, TR_NOOP("Load"), "", "", {}, {}});
            const std::vector<qs::Info> files = qs::quickSaves();
            if (files.empty())
                c.rows.push_back({Row::Info, TR_NOOP("No quick save or autosave yet"), "", TR_NOOP("Your own saves are in the pause menu, as always."), {}, {}});
            for (const qs::Info &i : files)
                c.rows.push_back(fileRow(i));
            c.rows.push_back({Row::Heading, TR_NOOP("Autosave"), "", "", {}, {}});
            c.rows.push_back(valueRow("save.auto"));
            c.rows.push_back(valueRow("save.mission"));
            c.rows.push_back(valueRow("save.before"));
            return c;
        }
    }

    bool savesShown() { return g_page.shown(); }
    void showSaves(bool fromSettingsMenu) { g_page.show(fromSettingsMenu); }
    void showSavesFromTab(const std::string &tab) { g_page.showFromTab(tab); }
    void install()
    {
        if (qs::inUse())
            g_page.install();
    }
    void draw() { g_page.draw(&content); }
}

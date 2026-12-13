#include "mod_keys.h"

#include "core/i18n.h"
#include "game/sa_modkeymap_core.h"
#include "util/file_io.h"

#include <algorithm>
#include <filesystem>

namespace screens::modkeys
{
    using namespace render;
    using ui::ButtonStyle;
    namespace fs = std::filesystem;
    namespace km = gtasa::modkeymap;

    namespace
    {
        // the file as the game keeps it, re-read when it changes on disk
        struct Cache
        {
            fs::path path;
            fs::file_time_type time{};
            km::Doc doc;
            bool have = false;
        } g;

        const km::Doc &docOf(const fs::path &path)
        {
            std::error_code ec;
            const fs::file_time_type t = fs::last_write_time(path, ec);
            if (!g.have || g.path != path || (!ec && t != g.time) || (ec && g.time != fs::file_time_type{}))
            {
                g.path = path, g.time = ec ? fs::file_time_type{} : t, g.have = true;
                g.doc = km::readKeyDoc(sa_util::readFile(path));
            }
            return g.doc;
        }
        void saveText(const fs::path &path, const std::string &text)
        {
            sa_util::writeFileAtomic(path, text);
            g.have = false;
        }
        // the next / previous name in the list of keys (a pad combination or an unknown name starts from the first)
        std::string stepKey(const std::string &now, int dir)
        {
            const std::vector<std::string> &all = km::keyNameChoices();
            const auto it = std::find(all.begin(), all.end(), now);
            const long at = it == all.end() ? (dir > 0 ? -1 : 0) : it - all.begin();
            const long n = static_cast<long>(all.size());
            return all[static_cast<size_t>(((at + dir) % n + n) % n)];
        }
        // a button's text size that fits `width` (the body size when it does; a long translation gets smaller, never cut with "...")
        float fitButtonSize(const std::string &text, float width)
        {
            float size = px(theme::bodyText());
            while (size > px(10) && ui::buttonWidth(text, 0, size) > width)
                size -= px(0.5f);
            return size;
        }
    } // namespace

    float keysSection(App &app, Rect r, float y, const std::string &folder)
    {
        const fs::path path = app.build / "modkeys.ini";
        const km::Doc &doc = docOf(path);
        ui::label(kFontSemibold, px(theme::smallText()), {r.x, y, r.w, px(20)}, theme::kText, tr("Keys you changed"));
        y += px(24);
        std::vector<km::Rule> mine;
        for (const km::Rule &rule : doc.rules)
            if (rule.mod == folder)
                mine.push_back(rule);
        if (mine.empty())
        {
            y += ui::paragraph(kFontBody, px(theme::smallText()), {r.x, y, r.w, 0}, theme::kFaint,
                               trf("None. A mod's keys are changed in the game: F5 > Mods > {0} > Keys.", {folder}), 1.3f) + px(8);
            return y;
        }
        for (const km::Rule &rule : mine)
        {
            // two lines: what the script asks for, then (arrows and) the player's key with Reset at the right end: a narrow page (a phone, the
            // detail column) has no room for all of it on one line
            const bool word = rule.kind == km::Kind::Word, pad = km::isPadTarget(rule.target);
            const std::string ask = word ? trf("Type {0}", {rule.ask}) : rule.ask;
            ui::label(kFontBody, px(theme::smallText()), {r.x, y, r.w, px(22)}, theme::kText, ask);
            y += px(22);
            const float bh = px(theme::tap(30)), bw = px(34), gap = px(6);
            const float rw = std::min(std::max(px(64), ui::buttonWidth(tr("Reset"))), r.w * 0.45f);
            const float room = r.w - rw - gap; // left of Reset
            const float tx = pad ? r.x : r.x + bw + gap, tw = std::max(px(30), room - (pad ? 0.0f : 2 * (bw + gap)));
            if (!pad && ui::button("<", {r.x, y - px(3), bw, bh}, ButtonStyle::Ghost, 0, !app.busy()))
            {
                km::Rule next = rule;
                next.target = stepKey(rule.target, -1);
                saveText(path, km::withRule(sa_util::readFile(path), next));
            }
            ui::label(kFontSemibold, px(theme::smallText()), {tx, y - px(3) + (bh - px(22)) * 0.5f, tw, px(22)}, theme::kTeal, km::targetLabel(rule.target)); // level with the buttons
            if (!pad && ui::button(">", {tx + tw + gap, y - px(3), bw, bh}, ButtonStyle::Ghost, 0, !app.busy()))
            {
                km::Rule next = rule;
                next.target = stepKey(rule.target, +1);
                saveText(path, km::withRule(sa_util::readFile(path), next));
            }
            if (ui::button(tr("Reset"), {r.right() - rw, y - px(3), rw, bh}, ButtonStyle::Ghost, 0, !app.busy(), fitButtonSize(tr("Reset"), rw)))
                saveText(path, km::withoutRule(sa_util::readFile(path), rule));
            y += bh + px(4);
        }
        if (mine.size() > 1 && ui::button(tr("Reset all keys of this mod"), {r.x, y, r.w, px(theme::tap(34))}, ButtonStyle::Ghost, 0, !app.busy(),
                                          fitButtonSize(tr("Reset all keys of this mod"), r.w)))
            saveText(path, km::withoutMod(sa_util::readFile(path), folder));
        if (mine.size() > 1)
            y += px(theme::tap(34) + 6);
        y += ui::paragraph(kFontBody, px(12), {r.x, y, r.w, 0}, theme::kFaint, tr("Saved with your settings and kept when the mod is updated. The mod's own files are not changed.")) + px(8);
        return y;
    }
}

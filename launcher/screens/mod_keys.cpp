#include "mod_keys.h"

#include "core/i18n.h"
#include "game/sa_modkeymap_core.h"
#include "game/sa_modkeys_files.h"
#include "util/file_io.h"

#include <algorithm>
#include <cctype>
#include <map>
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
        // the keys the mod's scripts ask for (read once per folder; the files do not change under an open page)
        const std::vector<km::Rule> &askedKeys(const std::string &folder, const fs::path &dir)
        {
            static std::map<std::string, std::vector<km::Rule>> seen;
            const auto found = seen.find(sa_util::u8(dir));
            if (found != seen.end())
                return found->second;
            std::vector<km::Rule> &out = seen[sa_util::u8(dir)];
            namespace mk = gtasa::modkeys;
            mk::forEachKeyFile(dir, [&](const std::string &rel, bool ini, bool, const std::vector<mk::Hit> &hits) {
                char name[16];
                for (const mk::Hit &h : hits)
                {
                    km::Rule r;
                    r.mod = folder, r.file = rel;
                    if (h.how == mk::How::Cheat)
                    {
                        r.kind = km::Kind::Word, r.ask = h.text;
                        std::transform(r.ask.begin(), r.ask.end(), r.ask.begin(), [](unsigned char c) { return char(std::toupper(c)); });
                    }
                    else if (!ini && h.key && (h.how == mk::How::ScriptKey || h.how == mk::How::PadDigit))
                        r.kind = km::Kind::Key, r.ask = platform::keyNameOf(mk::sameKey(h.key), name);
                    else if (h.key && h.how == mk::How::LuaKey)
                        r.kind = km::Kind::Lua, r.ask = platform::keyNameOf(mk::sameKey(h.key), name), r.file.clear();
                    else
                        continue;
                    if (std::find(out.begin(), out.end(), r) == out.end())
                        out.push_back(r);
                }
            });
            return out;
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

    float keysSection(App &app, Rect r, float y, const std::string &folder, const fs::path &dir)
    {
        const fs::path path = app.build / "modkeys.ini";
        const km::Doc &doc = docOf(path);
        std::vector<km::Rule> rows = askedKeys(folder, dir);
        for (km::Rule &row : rows)
            row.target = row.kind == km::Kind::Word ? std::string() : row.ask; // as the mod has it
        for (const km::Rule &rule : doc.rules)
            if (rule.mod == folder)
            {
                const auto at = std::find(rows.begin(), rows.end(), rule);
                if (at == rows.end())
                    rows.push_back(rule);
                else
                    at->target = rule.target;
            }
        // keys the mod names itself (mod.ini `keys = F7:Open the menu`): said, not changed
        namespace mk = gtasa::modkeys;
        std::error_code ec;
        const std::vector<mk::Hit> named = fs::is_regular_file(dir / "mod.ini", ec)
                                               ? mk::scanDeclared(sa_util::readFile(dir / "mod.ini"), mk::keyFromName)
                                               : std::vector<mk::Hit>();
        if (rows.empty() && named.empty())
            return y;
        ui::label(kFontSemibold, px(theme::smallText()), {r.x, y, r.w, px(20)}, theme::kText, tr("Keys"));
        y += px(24);
        for (const mk::Hit &h : named)
            y += ui::paragraph(kFontBody, px(theme::smallText()), {r.x, y, r.w, 0}, theme::kText, h.text, 1.35f) + px(4);
        const float bh = px(theme::tap(30)), bw = px(34), gap = px(6);
        int changed = 0;
        for (size_t i = 0; i < rows.size(); ++i)
        {
            const km::Rule &row = rows[i];
            const bool word = row.kind == km::Kind::Word, pad = km::isPadTarget(row.target);
            const bool mine = km::findRule(doc, folder, row.file, row.kind, row.ask) != nullptr;
            changed += mine;
            // what the script asks for, then the player's key between two arrows, Reset at the right end of a changed one
            ui::label(kFontBody, px(theme::smallText()), {r.x, y, r.w, px(22)}, theme::kDim, word ? trf("Type {0}", {row.ask}) : trf("Mod's own key: {0}", {row.ask}));
            y += px(30); // the row below starts 3 above y
            const float rw = mine ? std::min(std::max(px(64), ui::buttonWidth(tr("Reset"))), r.w * 0.45f) : 0.0f;
            const float room = r.w - (mine ? rw + gap : 0.0f), tw = std::max(px(30), room - (pad ? 0.0f : 2 * (bw + gap)));
            auto pick = [&](int dir2) {
                km::Rule next = row;
                next.target = stepKey(row.target, dir2);
                saveText(path, !word && next.target == row.ask ? km::withoutRule(sa_util::readFile(path), next) : km::withRule(sa_util::readFile(path), next));
            };
            ui::pushId(int(i));
            if (!pad && ui::button("<", {r.x, y - px(3), bw, bh}, ButtonStyle::Secondary, 0, !app.busy()))
                pick(-1);
            ui::label(kFontSemibold, px(theme::smallText()), {pad ? r.x : r.x + bw + gap, y - px(3) + (bh - px(22)) * 0.5f, tw, px(22)},
                      mine ? theme::kTeal : theme::kText, row.target.empty() ? std::string("-") : km::targetLabel(row.target), ui::Align::Centre);
            if (!pad && ui::button(">", {r.x + bw + gap + tw + gap, y - px(3), bw, bh}, ButtonStyle::Secondary, 0, !app.busy()))
                pick(+1);
            if (mine && ui::button(tr("Reset"), {r.right() - rw, y - px(3), rw, bh}, ButtonStyle::Ghost, 0, !app.busy(), fitButtonSize(tr("Reset"), rw)))
                saveText(path, km::withoutRule(sa_util::readFile(path), row));
            ui::popId();
            y += bh + px(4);
        }
        if (changed > 1)
        {
            if (ui::button(tr("Reset all keys of this mod"), {r.x, y, r.w, px(theme::tap(34))}, ButtonStyle::Ghost, 0, !app.busy(),
                           fitButtonSize(tr("Reset all keys of this mod"), r.w)))
                saveText(path, km::withoutMod(sa_util::readFile(path), folder));
            y += px(theme::tap(34) + 6);
        }
        return y + px(8);
    }
}

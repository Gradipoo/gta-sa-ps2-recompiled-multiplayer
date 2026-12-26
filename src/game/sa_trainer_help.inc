// [uipolish2] The trainer's help: one line under the list and a longer text in the help panel (ui.help_panel) for the
// highlighted row. Included by sa_trainer_menu.inc (inside the trainer's anonymous namespace). Rows carry no text of
// their own: a table by label gives the specific words, and every row without an entry gets a sentence from its kind and the
// page it is on, so the help line is never empty (tools/ui_audit.py checks that over the control channel).
        struct HelpEntry
        {
            const char *label, *text;
        };
        // label (the start of it counts: "Wanted level" also covers "Wanted level: 3") -> what the row does
        constexpr HelpEntry kHelp[] = {
#include "game/sa_trainer_help_table.inc"
        };

        std::string rowHelp(const Level &lv, const Row &r)
        {
            // an information row with a value ("Money  500") says what it shows; the table is for rows you can press
            if (r.kind == Row::Info && !r.value.empty())
                return gt::tagged("{0}: {1}. Information only; nothing to press.", {r.label, r.value});
            const std::string english = gt::plainText(r.label);
            for (const HelpEntry &e : kHelp)
            {
                const size_t n = std::strlen(e.label);
                if (english.compare(0, n, e.label) == 0)
                    return e.text;
            }
            // generic, by what the row is
            const std::string page = levelTitle(lv);
            if (r.item >= 0)
            {
                switch (lv.id)
                {
                case Lv::VehicleList: return gt::tagged("Enter spawns {0} next to you (see Vehicle > Sit in the driver's seat). Left / Right or Tab change the category.", {r.label});
                case Lv::Peds: return gt::tagged("Enter spawns the pedestrian {0} next to you. Left / Right or Tab change the category.", {r.label});
                case Lv::Skin: return gt::tagged("Enter makes you the pedestrian {0} (not in a vehicle). Reset to CJ brings him back. Left / Right or Tab change the category.", {r.label});
                case Lv::Weapons: return gt::tagged("Enter gives you {0} with the ammo set above. Left / Right or Tab change the category.", {r.label});
                case Lv::TeleportList: return gt::tagged("Enter teleports you to {0}.", {r.label});
                case Lv::Cheats: return gt::tagged("Runs the cheat \"{0}\" as if you had typed it. When you host an online game, for every player.", {r.label}); // [sa fork]
                default: break;
                }
            }
            if (lv.id == Lv::Cheats && r.kind == Row::Toggle) // [sa fork]
                return gt::tagged("The cheat \"{0}\" stays on until you switch it off. When you host an online game, it is on for every player.", {r.label});
            switch (r.kind)
            {
            case Row::Sub: return gt::tagged("Enter opens {0}.", {r.label});
            case Row::Toggle: return gt::tagged(r.on ? "Enter or Left / Right switches \"{0}\" off. It is on now." : "Enter or Left / Right switches \"{0}\" on. It is off now.", {r.label});
            case Row::Adjust:
                return gt::tagged(r.enter ? "Left / Right change \"{0}\" (now {1}); Enter applies it." : "Left / Right change \"{0}\" (now {1}).", {r.label, r.value});
            case Row::Info: // a sentence in the list is said as it is, not with a second full stop
                return english.empty() || english.back() == '.' ? r.label : gt::tagged("{0}. Information only; nothing to press.", {r.label});
            case Row::Item: return gt::tagged("Enter runs \"{0}\" ({1}).", {r.label, page});
            }
            return "";
        }

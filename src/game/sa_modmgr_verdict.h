// [sa] Mod Bay verdict: ONE primary chip per mod (does it work, partly, not at all, does its script need your OK) and the reasons
// behind it in plain words, computed from what the loader reported (sa_mods.h ModReport: every file's FileStatus and detail) and what the
// running game knows (Extras: which scripts run, which stopped and why). The chips and the one-line reasons are core/mods/mod_status.h's, the
// same in the launcher. No ImGui, no file access, no clock: the same report always gives the same verdict, so
// tools/modmgr_verdict_check.py can test it on canned reports. The rules, in plain words, are in docs/MODS.md "Does it work? The chip".
//
// Two kinds of files left out (both only count when they are the mod's own game files; readmes, pictures, settings, PC plug-ins,
// a second copy, binary IPL streams and files another mod replaces never count):
//   missed   a model, collision, animation, sound or map file that was refused: PARTLY when more than 1 in 20 of the mod's files
//   spare    a texture dictionary, picture or data file nothing here uses: PARTLY when there are as many of them as files in use
// Always PARTLY: the archive of the whole game's files that is not unpacked, a refused main.scm, a stopped script, a missing mod.
#pragma once

#include "core/mods/mod_status.h"
#include "game/sa_mods.h"

#include <set>
#include <string>
#include <vector>

namespace gtasa::modmgr
{
    using VerdictKind = core::modstatus::Chip;
    enum class WhyGroup { Applied, LeftOut, NotSupported, NeedsOk, Note };
    const char *groupTitle(WhyGroup g); // "Applied", "Left out because", "Not supported because", "Needs your OK", "Good to know"

    struct Why
    {
        WhyGroup group = WhyGroup::Note;
        int count = 0;                     // files this line is about (0 = not about files)
        std::string text;                  // the reason, one plain sentence
        std::vector<std::string> examples; // up to 3 file names
        bool harmless = false;             // listed, but does not lower the verdict
    };
    struct Verdict
    {
        VerdictKind kind = VerdictKind::NotTried;
        core::modstatus::Status status;        // the chip again with its one-line reason: what the launcher shows too
        std::string chip;                // "WORKS", "PARTLY", ...
        std::string headline;            // one sentence under the chip (status.why filled in, English)
        std::vector<std::string> kinds;  // secondary chips: "models", "sounds", "scripts", "map", "text", "animations", "data"
        std::vector<Why> why;            // ordered: Applied, Needs your OK, Left out, Not supported, Good to know
        int applied = 0, leftOut = 0, total = 0; // files: took effect / not used (harmless ones excluded) / all in the folder
    };
    // What only the running game knows (the loader's report has no room for it); sa_mod_results.cpp fills it in.
    struct ScriptFact
    {
        enum State { Runs, NeedsAccess, Cannot, Stopped }; // Runs: running, or ended by itself; Cannot: stopped at a command the PS2 game does not have
        std::string file; // leaf name
        State state = Runs;
        std::string why;  // the script layer's words ("" while it runs)
    };
    struct Extras
    {
        std::vector<std::string> notes;       // the scan's notes: "map mods: ids rewritten by model name ...", "vehicle X: not added"
        std::vector<ScriptFact> scripts;      // the mod's CLEO scripts that were started; empty: none has started yet
        enum Lua { LuaWaiting, LuaRuns, LuaStopped } lua = LuaWaiting;
        std::string luaWhy;
        std::set<std::string> spareImages;    // pictures (paths inside the mod, lower case) whose name no texture of the game has
        int settings = 0;                     // settings the mod's own page declares (settings.json, [settings], Lua): a mod that is only a page works
    };
    Verdict judgeMod(const mods::ModDisc::ModReport &mod, const Extras &extras = Extras());
    // "3 files, e.g. a.dff, b.dff, c.dff" for a Why line (the sentence itself is Why::text); "" when the line is not about files
    std::string whyExamples(const Why &w);
    void setStatus(Verdict &v, const core::modstatus::Status &s); // the chip, its sentence and kind from `s`
}

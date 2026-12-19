#!/usr/bin/env python3
"""The desktop Mods page's profile bar, clicked in a real launcher run, with the results read from the disk.

Runs GTASALauncher hidden (--screenshot, never a window) on a scratch mods folder with three made-up mods (no real mod, no
game file), a scratch data home and HOME. Each step is one run whose finger script clicks the profile bar's buttons by their
labels: a run that only looks comes first (--hits, tools/launcher_hits.py) and finds where the button is after the clicks
before it; the folder is put back after each look, so only the last run of a step changes anything.

  * New profile, type a name, Save profile: mods_meta.json holds it with the mods that are on, made active
  * a mod's switch off, then a second profile
  * Switch to it (asks, then switches): modmanager.ini turns the mod back on, the profile is active
  * Switch, then Undo in the same run: back to how it was (the mod off, the other profile active)
  * Save the mods that are on: the profile's list follows the switches
  * Rename (typed), Delete (asks, then deletes)
  * a mod pack (its own folder, made up): one row, closed; a click or Tab + Enter opens it, its switch off and on again gives back
    the same parts, a search opens it, and open / closed is kept in launcher.ini
  * Export... / Import... (SA_LAUNCHER_PICK_FILE answers the file panel a screenshot run never opens): the export holds
    the profiles, the import brings a deleted one back

Usage:  python3 tools/launcher_mod_profiles_check.py [path/to/GTASALauncher]
Exit code 0 when everything holds. SA_KEEP_SCRATCH=1 keeps the scratch folder after a failure.
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402  Checks: the ok / FAIL lines
import launcher_hits as lh  # noqa: E402

EXE = lh.launcher_exe()
MODS = ("Alpha Car", "Beta Car", "Gamma Car")
ACTIVE = "● "  # the bar marks the active profile
check = gamectl.Checks()
failures = check.fails


class Page:
    """The Mods page of a desktop launcher on work/data/mods (mods_meta.json beside it)."""

    def __init__(self, work):
        self.work = work
        self.data = os.path.join(work, "data")
        self.mods = os.path.join(self.data, "mods")
        self.runs = 0
        for m in MODS:
            os.makedirs(os.path.join(self.mods, m))
            with open(os.path.join(self.mods, m, "car.dff"), "w") as f:
                f.write(m * 50)

    def run(self, name, script, wait, pick=None):
        self.runs += 1
        extra = {"SA_MODS_DIR": self.mods}
        if pick:
            extra["SA_LAUNCHER_PICK_FILE"] = pick
        env = lh.scratch_env(os.path.join(self.work, "env"), **extra)
        hits = os.path.join(self.work, name + ".hits")
        cmd = [EXE, "--screenshot", os.path.join(self.work, name + ".png"), "--screen", "mods", "--wait", str(wait), "--hits", hits]
        if script:
            cmd += ["--touch-script", script]
        r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=300, cwd=self.work)
        if r.returncode != 0:
            failures.append(f"{name}: the launcher failed ({r.returncode}): {r.stderr.strip()[:200]}")
            return []
        return lh.read_hits(hits) if os.path.isfile(hits) else []

    def look(self, name, script, wait):
        """A run whose effects are undone: the data folder is put back as it was."""
        keep = self.data + ".keep"
        shutil.copytree(self.data, keep, symlinks=True)
        try:
            return self.run(name, script, wait)
        finally:
            shutil.rmtree(self.data)
            os.rename(keep, self.data)

    def step(self, name, actions, wait=3.0, pick=None):
        """Clicks `actions` in one run: a label (str), (label, nth), ("text", TEXT) or ("profile", NAME). Every click is
        found by a look at the page after the ones before it; False (and a failure) when one is not on the page."""
        script, t = "", 1.0
        for i, a in enumerate(actions):
            if isinstance(a, tuple) and a[0] == "text":
                script = lh.join(script, "t:%s@%g" % (a[1], t))
                t += 0.4
                continue
            hits = self.look("%s-look%d" % (name, i), script, t + 0.3)
            if isinstance(a, tuple) and a[0] == "profile":
                h = lh.find_hit(hits, a[1], path="#mp-bar") or lh.find_hit(hits, ACTIVE + a[1], path="#mp-bar")
                what = "the profile " + a[1]
            else:
                label, nth = a if isinstance(a, tuple) else (a, 0)
                h = lh.find_hit(hits, label, nth=nth)
                what = repr(label) + (" #%d" % (nth + 1) if nth else "")
            if h is None:
                check(False, f"{name}: {what} is on the page (and takes a click)")
                return False
            script = lh.join(script, lh.tap(*lh.center(h), t, hover=True))
            t += 0.5
        self.run(name, script, max(wait, t + 1.0), pick)
        return True

    def meta(self):
        p = os.path.join(self.data, "mods_meta.json")
        if not os.path.isfile(p):
            return {}
        with open(p, encoding="utf-8") as f:
            return json.load(f)

    def profile(self, name):
        return next((p for p in self.meta().get("profiles", []) if p.get("name") == name), None)

    def enabled(self, mod):
        """The mod's switch as modmanager.ini says ([enabled] NAME=0 is off; no line is on)."""
        p = os.path.join(self.mods, "modmanager.ini")
        if not os.path.isfile(p):
            return True
        section = ""
        with open(p, encoding="utf-8") as f:
            for line in f:
                s = line.strip()
                if s.startswith("["):
                    section = s.lower()
                elif section == "[enabled]" and "=" in s and s.split("=", 1)[0].strip().lower() == mod.lower():
                    return s.split("=", 1)[1].strip() not in ("0", "false", "no", "off")
        return True


def count(hits, label):
    return sum(h.label == label for h in hits)


def pack_rows(work):
    """One row per mod pack: opened by a click and by the keyboard, its switch, the search, what is remembered."""
    parts = ["Bonus - Boom", "Bonus - Fire", "Big One", "Urbanize - Map"]
    page = Page(work)
    for p in parts:
        os.makedirs(os.path.join(page.mods, p))
        with open(os.path.join(page.mods, p, p.lower().replace(" ", "") + ".dff"), "w") as f:
            f.write(p * 50)
        with open(os.path.join(page.mods, p, "mod.ini"), "w") as f:
            f.write("pack=Made Up Pack\npack_id=made-up\npack_version=1.0\n")
    with open(os.path.join(page.mods, "modmanager.ini"), "w") as f:
        f.write("[enabled]\nUrbanize - Map=0\n")
    os.environ["SA_LAUNCHER_SAVE_SETTINGS"] = "1"  # the runs' data home is the scratch one
    home_files = lambda: [os.path.join(r, f) for r, _, fs in os.walk(os.path.join(work, "env")) for f in fs if f == "launcher.ini"]  # noqa: E731
    try:
        base = page.run("pack-closed", "", 2.0)  # the hit list has the rows in view only: an open pack goes on below the window
        check(count(base, "#pack") == 1 and count(base, "#row") == len(MODS), "a pack is one row, closed at first (%d pack, %d mod rows)" %
              (count(base, "#pack"), count(base, "#row")))
        tabs = next((i for i, h in enumerate([h for h in base if h.on]) if h.label == "#pack"), -1) + 1
        script, t = "", 1.0
        for _ in range(tabs):  # one Tab a frame
            script, t = lh.join(script, "t:\t@%g" % t), t + 0.1
        keys = page.look("pack-tab-enter", lh.join(script, "t:\n@%g" % t), t + 1)
        check(count(keys, "#row") > len(MODS), "Tab to it and Enter opens it (%d mod rows)" % count(keys, "#row"))
        for f in home_files():
            os.remove(f)
        page.step("pack-open", ["#pack"])
        again = page.run("pack-reopened", "", 2.0)
        check(count(again, "#row") > len(MODS), "a click opens it, and it is open at the next start (%d mod rows)" % count(again, "#row"))
        page.step("pack-close", ["#pack"])
        check(count(page.run("pack-closed-again", "", 2.0), "#row") == len(MODS), "a second click closes it, also at the next start")
        field = lh.find_hit(base, "#mods-filter")  # the search field is left of the filter button, on its line
        x, y = lh.center(lh.find_hit(base, "#pack"))[0] - 100, lh.center(field)[1]
        found = page.look("pack-search", lh.join(lh.tap(x, y, 1, hover=True), "t:fire@1.5"), 2.5)
        check(count(found, "#pack") == 1 and count(found, "#row") == 1, "a search finds a part inside the closed pack (%d rows)" % count(found, "#row"))
        page.step("pack-off", ["#pack-on"])
        check(not any(page.enabled(p) for p in parts) and all(page.enabled(m) for m in MODS), "the pack's switch: every part off, the other mods as they were")
        page.step("pack-on", ["#pack-on"])
        check([page.enabled(p) for p in parts] == [True, True, True, False], "...and on again: the same parts as before, the one left off stays off")
    finally:
        del os.environ["SA_LAUNCHER_SAVE_SETTINGS"]
    return page.runs


def on_list(prof):
    return sorted(prof.get("enabled", [])) if prof else None


def main():
    if not os.path.isfile(EXE):
        print("no launcher at", EXE, "(python3 tools/build.py --launcher)")
        return 2
    work = tempfile.mkdtemp(prefix="sa_mod_profiles_")
    page = Page(work)
    try:
        if page.step("new1", ["#mods-more", "New profile", ("text", "Set One"), "Save profile"]):
            one = page.profile("Set One")
            check(on_list(one) == sorted(MODS), "New profile: 'Set One' holds the three mods that are on (%s)" % on_list(one))
            check(page.meta().get("active") == "Set One", "New profile: it is active")

        if page.step("gamma-off", [("#on", 2)]):
            check(not page.enabled("Gamma Car"), "the third row's switch: Gamma Car is off in modmanager.ini")
        if page.step("new2", ["New profile", ("text", "Set Two"), "Save profile"]):
            check(on_list(page.profile("Set Two")) == ["Alpha Car", "Beta Car"], "New profile: 'Set Two' holds the two that are on")
            check(page.meta().get("active") == "Set Two", "New profile: 'Set Two' is active")

        if page.step("switch", [("profile", "Set One"), "Switch to it", "Switch to Set One"]):
            check(page.enabled("Gamma Car"), "Switch to it: Gamma Car is on again in modmanager.ini")
            check(page.meta().get("active") == "Set One", "Switch to it: 'Set One' is active")

        if page.step("undo", [("profile", "Set Two"), "Switch to it", "Switch to Set Two", "Undo: Switched to Set Two"]):
            check(page.enabled("Gamma Car"), "Undo: the switch to 'Set Two' is undone (Gamma Car on again)")
            check(page.meta().get("active") == "Set One", "Undo: 'Set One' is active again")

        if page.step("save", [("#on", 0), ("profile", "Set One"), "Save the mods that are on"]):
            check(on_list(page.profile("Set One")) == ["Beta Car", "Gamma Car"],
                  "Save the mods that are on: 'Set One' follows the switches (%s)" % on_list(page.profile("Set One")))

        if page.step("rename", [("profile", "Set Two"), "Rename", ("text", " renamed"), "Rename"]):
            check(page.profile("Set Two") is None and page.profile("Set Two renamed") is not None, "Rename: 'Set Two' is now 'Set Two renamed'")

        export = os.path.join(work, "export.json")
        if page.step("export", ["Export..."], pick=export):
            doc = json.load(open(export, encoding="utf-8")) if os.path.isfile(export) else {}
            names = sorted(p.get("name") for p in doc.get("meta", {}).get("profiles", []))
            check(doc.get("format") == "sa-mods-meta-export" and names == ["Set One", "Set Two renamed"],
                  "Export...: the file holds both profiles (%s)" % names)

        if page.step("delete", [("profile", "Set Two renamed"), "Delete", "Delete"]):
            check(page.profile("Set Two renamed") is None and page.profile("Set One") is not None, "Delete: the profile is gone, the other stays")
            check(all(os.path.isdir(os.path.join(page.mods, m)) for m in MODS), "Delete: no mod folder was touched")

        if page.step("import", ["Import..."], pick=export):
            check(page.profile("Set Two renamed") is not None, "Import...: the deleted profile is back")
        page.runs += pack_rows(os.path.join(work, "packs"))
    finally:
        print("%d launcher runs" % page.runs)
        if failures and os.environ.get("SA_KEEP_SCRATCH"):
            print("pictures and hit lists kept in", work)
        else:
            shutil.rmtree(work, ignore_errors=True)
    print("FAILED" if failures else "all ok")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())

"""std::filesystem::path::string() is in the system's code page on Windows: a mod folder with Cyrillic or Japanese letters throws there,
or becomes "???". The mod installers, the mod manager and the mods loader use src/util/u8path.h (u8 / u8Generic / pathOf) only."""
import os
import re
import subprocess
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FILES = ["src/game/" + n for n in ("sa_mod_install.cpp", "sa_mod_external.h", "sa_mod_limits.h", "sa_mod_pack.h", "sa_modmgr_meta.h", "sa_modmgr.cpp",
                                   "sa_modmgr_archive.cpp", "sa_modmgr_catalog.cpp", "sa_modmgr_ui.cpp", "sa_mods.cpp", "sa_mods.h", "sa_lua.cpp", "sa_moddraw.cpp",
                                   "sa_modkeymap.cpp", "sa_modkeys.cpp", "sa_textmod.cpp", "sa_cleo.cpp")]
FILES += ["launcher/" + n for n in ("model/mods_native.cpp", "model/mod_packs.cpp", "model/mod_about.cpp", "model/mod_category.cpp", "model/modlog.cpp",
                                    "screens/mods.cpp", "screens/mod_packs.cpp")]


class Utf8Paths(unittest.TestCase):
    def test_no_path_string(self):
        found = []
        for name in FILES:
            with open(os.path.join(ROOT, name), encoding="utf-8") as f:
                for number, line in enumerate(f, 1):
                    if re.search(r"\.(generic_)?string\(\)", line.split("//")[0]):
                        found.append("%s:%d" % (name, number))
        self.assertEqual(found, [], "path.string() instead of sa_util::u8 (src/util/u8path.h)")

    def test_sa_paths_prints_any_path(self):
        """The launcher copies its source with sa_paths.py first: a home in an alphabet the code page lacks must not stop it."""
        env = dict(os.environ, LC_ALL="en_US.ISO8859-1", SA_HOME=os.path.join(ROOT, "build", "Игрок 走る"))
        r = subprocess.run([sys.executable, "-I", "-X", "utf8=0", os.path.join(ROOT, "tools", "sa_paths.py")], env=env, capture_output=True)
        self.assertEqual(r.returncode, 0, r.stderr.decode("utf-8", "replace"))
        self.assertIn("走る", r.stdout.decode("utf-8"))


if __name__ == "__main__":
    unittest.main()

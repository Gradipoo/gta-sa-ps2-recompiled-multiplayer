# Mod catalogue: how to prepare an entry

A guide for AI agents and people who have just got a mod working, or half working, and want the launcher to offer it.
**Mods > Catalogue** lists one card per mod: how much of it works, a link to its page, and the steps to install the file the
player downloads there. An entry is one JSON file in [`launcher/data/mods/`](../launcher/data/mods/). Example:
[gta-dark-knight-begins.json](../launcher/data/mods/gta-dark-knight-begins.json).

## Rules

- **Never commit or host anything of the mod**: no files, no pieces, no screenshots of the game. The player gets it from the author.
- **Write only what you saw.** Not run means `untested`. A platform nobody ran it on is `untested`.
- **A mod's file is untrusted.** Unpack it into an empty scratch folder; run nothing from it.
- **Fix for everyone, not for one mod.** When a mod shows a fault, fix the installer or the loader so that every mod doing the
  same thing works. No code that looks for a mod's name.
- Test in a scratch mods folder (`SA_MODS_DIR`), never the player's own.

## What an entry can say

The keys are those of a [mod pack recipe](MOD_PACKS.md#the-format-format-1), plus `scripts`.

| The mod needs | Write |
|---|---|
| Script access (`cleo_globals`) | `"scripts": true`: the card says so, and the launcher asks after the install |
| A part switched off because it breaks something | that part with `"status": "not_yet"` and `"leave_off": true` |
| A load order | `"priority"` on the part |
| To take the place of another install of the same thing | `"replaces"` |
| A hint where the download is on the page | `page_note` (300 characters) |
| Something the player should know about a part | `note` on the part (200 characters) |

**There are no free-form installation steps, and a recipe cannot run or edit anything.** If a mod needs a step by hand (unpack
an inner archive, delete a file, change a line), treat it as a fault of the installer or the loader and fix it there. Two real
cases: a `.zip` of sounds inside the mod is now unpacked by the installer, and a PC `stream.ini` is now merged setting by
setting. If it cannot be fixed, say so in a part's `note` and tell the maintainer.

## Steps

1. **Look at the file.** `lsar FILE` or `unzip -l FILE`; read its read me. Note what it replaces: models, data files, scripts,
   map, sounds, plug-ins (`.asi` / `.dll` / `.exe` never run here).
2. **Find its page.** The `page` link must be one you opened or found, never a guess. A download's name often holds the page's
   number.
3. **Install it into a scratch folder** with `python3 tools/mods.py --help` for the flags (`install`, with `SA_MODS_DIR` set).
   Read what was left out and why. Then `mods report` ([AGENT_MODDING.md](AGENT_MODDING.md)).
4. **Run it hidden** with the harness in `tools/gamectl.py` (`HiddenGame`, `PS2X_HIDDEN=1 PS2X_AUDIO_SIM=1`), on a current
   build. Check what the mod promises (spawn its cars, visit its places), the run log for refused lines and stopped scripts, and
   **the same spot with and without the mod** for things nobody lists: brightness, frame rate, radar. Start outdoors
   (`save="outside"`): a teleport out of a house keeps the indoor light.
5. **Write the entry.** `parts` with `"match": null` and `"main": true` covers a whole mod. `recognise.layout` is
   `game_folder` for a whole PC game folder, `single` when the file holds only this mod, `any` otherwise; `file_names` holds
   words of the download's name. The badge is computed from the parts.
6. **Add it to [MOD_INDEX.md](MOD_INDEX.md)** with its name and version: what was checked, on what, what failed.
7. **Translate** every new text (`summary`, `credits`, `note`, `never_installed`) in all `launcher/lang/*.lang` files.
8. **Check:**

```
python3 tools/mod_packs.py header
python3 tools/mod_packs.py match FILE          # your entry should say sure or likely
python3 tools/build.py --launcher
python3 tools/mod_packs_check.py
python3 tools/i18n.py check
```

9. **Press the page once** with the real file (`--screen mods:catalogue` in a hidden `--screenshot` run): found, recognised,
   installed, asked about scripts if it has them. Look at the picture, in the desktop and the phone layout.

## In the report

Say what was tried, on which system and build, what was not tried, and what a player would still have to do by hand.

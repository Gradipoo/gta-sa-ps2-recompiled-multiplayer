# Tasks to pick up

Small, open jobs that somebody outside the project can finish and prove. With an AI agent, start at
[Contributing with an AI coding agent](AI_CONTRIBUTING.md); without one, at [Contributing](../CONTRIBUTING.md).

Take one task per pull request, and remove its row and section here in the same pull request (the other numbers stay). Check the code first: somebody may have been faster.

Size: **S** is an evening, **M** a few evenings. "Disc" means you need your own disc and a build of the game to prove the result.
Every task also has to pass `sh tools/hooks/pre-merge-gates.sh`.

| # | Task | Size | Disc |
|---|---|---|---|
| 1 | [READMEs for three example mods](#1-readmes-for-three-example-mods) | S | to try them |
| 2 | [A Windows page in the docs](#2-a-windows-page-in-the-docs) | S | no |
| 3 | [Check pictures and the index in the docs check](#3-check-pictures-and-the-index-in-the-docs-check) | S | no |
| 4 | [Run the forgotten Python tests](#4-run-the-forgotten-python-tests) | S | no |
| 5 | [Run the gates from a plain Windows prompt](#5-run-the-gates-from-a-plain-windows-prompt) | S | no |
| 6 | [Test the SHA-1 and MD5 helpers](#6-test-the-sha-1-and-md5-helpers) | S | no |
| 7 | [Test the ini and JSON helpers](#7-test-the-ini-and-json-helpers) | S | no |
| 8 | [Clear words on Linux systems we have no package list for](#8-clear-words-on-linux-systems-we-have-no-package-list-for) | S | no |
| 9 | [Proofread a launcher language](#9-proofread-a-launcher-language) | M | no |
| 10 | [Translate the game's menus](#10-translate-the-games-menus) | M | to try it |
| 11 | [Example mods without a number pad](#11-example-mods-without-a-number-pad) | S | yes |
| 12 | [Lua: the missing controller buttons](#12-lua-the-missing-controller-buttons) | S | yes |
| 13 | [Lua: engine and siren](#13-lua-engine-and-siren) | S | yes |
| 14 | [Lua: measure a text](#14-lua-measure-a-text) | M | yes |
| 15 | [One missing CLEO command](#15-one-missing-cleo-command) | M | yes |
| 16 | [Look at the "approx." teleport places](#16-look-at-the-approx-teleport-places) | S | yes |
| 17 | [The run log on Windows](#17-the-run-log-on-windows) | M | yes |

Looking for something larger? [Multiplayer](MULTIPLAYER.md#open-tasks) has its own list. Ask before you start one of those.

## No disc needed

### 1. READMEs for three example mods

`examples/mods/README.md` says each folder has its own README, but `hello-lua`, `lua-events` and `white-infernus` have none. They are
the first ones a new modder opens.

- **Start in:** those three folders in `examples/mods/`; `examples/mods/stunt-timer/README.md` is a good model.
- **Done when:** each has a short README (what it does, which keys, how it works, what it needs) that matches its files, and
  `python3 tools/check_docs.py` passes. Trying the mods in the game is better than only reading them; say which you did.

### 2. A Windows page in the docs

There is a page for the Mac and one for Linux, but none for Windows. What players need is spread over several pages.

- **Start in:** `docs/MACOS.md` for the shape; the facts are in `README.md`, `docs/GETTING_STARTED.md`, `docs/UPSCALING.md`, `docs/OFFLINE_SETUP.md`,
  `docs/SAVES.md` and `start-windows.bat`.
- **Done when:** a short page `WINDOWS.md` in `docs/` covers what you need, the first start, the SmartScreen question, Direct3D 11 or Vulkan, where
  the data is and what to do when a download is blocked. Link to longer pages instead of copying them. Add it to `docs/README.md` and
  follow the steps once on a Windows PC. `python3 tools/check_docs.py` passes.

### 3. Check pictures and the index in the docs check

`tools/check_docs.py` skips pictures (`![...](...)` and `<img src>`), so a missing one goes unnoticed. It also does not notice a page
that is missing from the index: `ACHIEVEMENTS.md` and `MOD_PACKS.md` are in `docs/` but not in `docs/README.md`.

- **Start in:** `tools/check_docs.py`, `docs/README.md`.
- **Done when:** the check fails on a missing picture and on a page in `docs/` that the index does not list, a small test in
  `tests/tools/` shows both, and the two rows are added.

### 4. Run the forgotten Python tests

Six tests in `tools/tests/` need no disc, but no gate runs them, so they can break without anyone noticing: `bugreport_test.py`,
`gamectl_test.py`, `phone_abi_test.py`, `recomplauncher_test.py`, `sa_paths_test.py` and `scm_convert_test.py`.

- **Start in:** the table `GATES` in `tools/run_gates.py`.
- **Done when:** one new gate in the `merge` set runs all six, and fails when you break one on purpose (show that output).
  `SA_GATES_ONLY="<name>" sh tools/hooks/pre-merge-gates.sh --set merge` runs it alone. Leave the `commit` set as fast as it is.

### 5. Run the gates from a plain Windows prompt

`tools/run_gates.py` builds shell commands with `env NAME=0` and an unquoted Python path, and uses `os.killpg` when a gate takes too long.
Windows has neither `env` nor `os.killpg`, and a Python path with a space breaks the command.

- **Start in:** `GATES`, `python_cmds` and `run_one` in `tools/run_gates.py`; tests in `tests/tools/test_guard_tools.py`.
- **Done when:** `python tools/run_gates.py` runs the `commit` set from the Windows command prompt, a gate that hangs is stopped together with
  its child processes, and macOS and Linux behave as before. Needs a Windows PC. Paste the output from it.

### 6. Test the SHA-1 and MD5 helpers

`src/util/sha1.h` recognises the disc's program, and `src/util/md5.h` is our own code too. SHA-256 has tests with known answers; these two
have none.

- **Start in:** `tests/update/update_apply.cpp` (the SHA-256 part) as the model, `tools/headless.py` for the runner.
- **Done when:** a new `tests/<name>/` and `tools/<name>_check.py` compare both with published test values: empty text, `abc`, lengths around
  55, 56, 63, 64 and 65 bytes, and a long input. For MD5 also feed it in pieces.

### 7. Test the ini and JSON helpers

`src/util/kv.h` reads the settings files of mods, and `src/util/json_out.h` writes JSON. Many files use them, but no test covers them directly.

- **Start in:** those two headers, `tests/test_files.h`, `tools/headless.py`. Task 6 is the same kind of job.
- **Done when:** a check covers yes / no words, sections, comments, lines without `=`, Windows line ends and JSON escapes (quotes, backslash, control
  characters, letters outside ASCII), and reads the JSON back with Python. Found a bug? Put it in the description; do not change the behaviour
  in the same pull request.

### 8. Clear words on Linux systems we have no package list for

The tools know Debian / Ubuntu, Fedora and Arch. Every other system, such as openSUSE or Alpine, is treated as Debian, so it gets an
`apt` command that cannot work there.

- **Start in:** `_linux_family` in `tools/toolchain.py` and `family` in `tools/linux_packages.py`.
- **Done when:** an unknown system gets a plain sentence (which programs and libraries are missing, and that the AppImage needs none of them)
  instead of an `apt` command. Test it in `tests/tools/` with made-up `/etc/os-release` texts; the three known families, and systems based
  on them, must stay as they are. A package list for another system would be a separate pull request, tried on that system.

## Languages

For people who speak the language well. An agent may draft, but you read every line. One language per pull request. These may be long.

### 9. Proofread a launcher language

Italian, Polish, Russian and Indonesian are marked "Beta" in the launcher because no native speaker has read them yet.

- **Start in:** `launcher/lang/README.md` (the rules and how to try a file without a build), then `it.lang`, `pl.lang`, `ru.lang` or `id.lang` there.
- **Done when:** you have read the whole file and seen it in the launcher, the `@beta 1` line is gone, and `python3 tools/i18n.py check` reports 0 missing.
  In the description, say that it is your native language and name a few things you changed.

### 10. Translate the game's menus

The launcher speaks Italian, Polish, Russian and Indonesian, but the menus inside the game (F2 and F5) do not: there is no file for them in
`src/ui/lang/`. It is about 2,200 short texts.

- **Start in:** `launcher/lang/README.md`, "The game's own menus"; `src/ui/lang/en.lang` is the template. Use the same words as the launcher's file.
- **Done when:** the new file passes `python3 tools/i18n.py check-game` with 0 missing. To see it in the game, put it in the `lang` folder of your data
  folder and start with `SA_MENU_LANG=<code>`. Look for texts that are cut off.

## With your disc

New Lua functions go into the table in [MODS.md](MODS.md) "Scripts". Do not change the number in `game.api`; the maintainer does that. The Lua check without
a game is `python3 tools/lua_hud_check.py`.

### 11. Example mods without a number pad

`popup-menu` opens with Keypad 5 and `photo-camera` with Keypad 0. Many laptops have no such keys, and phones have no keyboard at all.

- **Start in:** `examples/mods/popup-menu` and `examples/mods/photo-camera`. `examples/mods/multiplayer-race/scripts/` shows `pad.chord`, `pad.label` and
  `hud.button`.
- **Done when:** both also work with a controller and with a button on the screen, the README names the controls, and you tried keyboard and
  controller in the game. Keep them short: they are examples.

### 12. Lua: the missing controller buttons

`pad.down` knows L1 and R1 but not L2, R2, L3 and R3, so a script cannot ask for them.

- **Start in:** `l_padDown` in `src/game/sa_lua.cpp`; buttons and axes in `src/platform/platform.h` (L2 and R2 are axes there).
- **Done when:** `pad.down("l2")`, `"r2"`, `"l3"` and `"r3"` work, an unknown name still gives an error, the table in `docs/MODS.md` lists them, and a
  three-line test mod showed all four with a real controller.

### 13. Lua: engine and siren

Scripts cannot switch a car's engine or siren by a plain call, though the game's own commands for it are already in the command table
(`SET_CAR_ENGINE_ON`, `SWITCH_CAR_SIREN` in `src/game/sa_cleo_opcodes.inc`).

- **Start in:** the `vehicle` part of `src/game/sa_lua_prelude.inc`; `vehicle.freeze` is the same kind of function.
- **Done when:** `vehicle.setEngine(h, on)` and `vehicle.setSiren(h, on)` exist and are in `docs/MODS.md`, `tests/lua_hud/lua_hud_check.cpp` checks which command
  each one calls, and you saw both work on a police car.

### 14. Lua: measure a text

A script cannot ask how wide a text will be, so it cannot draw a box that fits ([the list of missing calls](AGENT_MODDING.md#host-calls-pc-mods-need-that-are-missing), row 1).

- **Start in:** `src/game/sa_lua_hud.cpp` (it measures texts when it draws them) and `hud.text` in `src/game/sa_lua_prelude.inc`.
- **Done when:** `hud.textSize(text [, size [, wrap]])` gives width and height in the units of `hud.text`, also before anything was drawn. A test mod draws
  `hud.rect` around short, long and accented texts, and the box fits at 4:3 and 16:9.

### 15. One missing CLEO command

Some PC scripts stop because a CLEO command is not there. Open ones are listed in [CLEO.md](CLEO.md) as "Not implemented". Good first ones:
`0AD4` (read values out of a text), `0AB6` (where the map's marker is; `map.marker` in Lua already knows) and `0ADE` (a text by its name).

- **Start in:** the command's row in `src/game/sa_cleo_opcodes.inc` (the top explains the format), then the commands of class `Host` in `src/game/sa_cleo.cpp`.
- **Done when:** one command runs, a short script of your own shows the result in the game, also for wrong input, and `docs/CLEO.md` is right again. Work from
  public descriptions of what the command does, never from a plug-in's code.

### 16. Look at the "approx." teleport places

67 places in the F5 menu's Teleport page are marked "approx.": nobody has looked at them in the game yet.

- **Start in:** `src/game/sa_trainer_places.cpp`; the last value of a row is the mark (`true`: not looked at).
- **Done when:** you went to ten or more places, each was the place its name says, and you stood or parked safely. Correct the position if needed and set the mark to
  `false`. List every place in the pull request with one or two words about what you saw. Only places you looked at yourself.

### 17. The run log on Windows

On macOS and Linux the game writes a log of each run into `logs/`. On Windows it does not, so a report from there has less in it
([Reporting](REPORTING.md)).

- **Start in:** `SA_DIAG_SINK` and `installSink` in `src/game/sa_diag.cpp`.
- **Done when:** a game started on Windows from the launcher and from a console both write the log with the same limits as elsewhere, the old output still
  arrives where it did, `SA_RUNLOG=0` turns it off, and `docs/REPORTING.md` says so. Tell us first how you want to do it: this one can slow the game down.

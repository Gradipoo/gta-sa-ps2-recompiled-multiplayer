# The launcher

**GTA San Andreas Recompiled** (`GTASALauncher.app` on macOS, `GTASALauncher` / `GTASALauncher.exe` elsewhere) takes you
from your own disc image to playing, without a terminal: it checks the disc, runs the build pipeline with a progress
bar and its log, starts the game, and keeps mods, saves, logs and the phone at hand. Built with `--bundle-source` it
carries the source it builds from and needs no clone ("A self-contained launcher" below). It is a front end over the Python tools in `tools/` - every button runs a script you can also run by hand - so the
launcher and the README's manual build are one pipeline.

It is the native launcher of [gta-vcs-recomp](https://github.com/gothamor/gta-vcs-recomp) (its own window and renderer,
the Setup -> Home -> Task flow), adapted to San Andreas with a look of its own. See "Credits" below.

It is one C++ program on every platform: Windows, macOS and Linux (each with its own window layer), and the Android and
iOS apps, where it runs on SDL3 and is the first screen before the game. The screens, the rules, the strings and the touch
layout are written once; a platform adds a window and input layer and hooks for what only it can do (picking a file,
starting the game, device facts; `docs/PLATFORM_RULES.md`). This page goes from the desktop's use of it (build, flow,
sheets) to how the same code serves a phone (capabilities, touch, turning, backends, renderers, the game pack, the apps),
then the languages, the Mods page, the data home and packaging, and ends with the command line.

## Build and start it

macOS 14.5 or later on Apple Silicon (the platform this project is exercised on; see [MACOS.md](MACOS.md)):

```sh
python3 tools/build.py --launcher        # build/launcher; GTASALauncher.app in the repository root (seconds)
open GTASALauncher.app
```

Building the launcher needs no disc and no generated code; it needs Apple's Command Line Tools. CMake and Ninja are
downloaded when missing (network, first time only), and the shader
compilers `tools/shader_tools.py` builds once (`SA_GLSLANG` / `SA_SPIRV_CROSS` point at other copies). Inside a clone the
app finds the repository from its own folder; built with `--bundle-source` it carries the source and can go anywhere.
`python3 tools/package_mac.py` turns that into a signed `.dmg` with a checksum; what a Mac needs to run it, and what to do
when Gatekeeper stops an unsigned copy, is in [MACOS.md](MACOS.md).

Every command-line form is in "Command line" at the end.

### The launcher of another game

`-DLAUNCHER_GAME=bully` builds the same launcher for Bully (`games/bully`): `BullyLauncher`, made by
`python3 games/bully/bully.py launcher`. The names, the disc, the folders, the release address and what the game has (mods, a phone app, which tool
keys) are fields of its descriptor `games/bully/launcher.h` (San Andreas': `launcher/core/game_sa.h`; the fields:
`launcher/core/game.h`). Its colours are the face `Campus` (`launcher/ui/theme_faces.h`), its scene and mark
`games/bully/launcher/campus.cpp`, its icon `games/bully/launcher/icon.py`.

What another game's launcher offers is `Caps::builds()` (`launcher/model/caps.h`): Setup, Saves, Media, Logs, Report a problem, Settings and the
update check, without San Andreas' own pages (Multiplayer, Achievements, the game's language, keys, graphics and profiles). Mods and
Mobile are there when the descriptor says that the game has them. The launcher runs the tool in the game's own tools folder when there is
one (`games/bully/tools`, `games/stories/tools`), else the shared one in `tools/`, which reads what differs from `tools/games/<id>.json`.

Such a game keeps its saves in a folder of its own in the system's place for program data. Settings > Your data can choose another one:
`tools/data_dir.py` copies everything there, deletes nothing and leaves the choice in `location.txt` in the usual folder, where the
launcher, the tools and the game (`src/util/sa_home.h`) read it.

`-DLAUNCHER_GAME=stories` builds GTA Stories' (`games/stories`): `GTAStoriesLauncher`, made by
`python3 games/stories/stories.py launcher`. Its descriptor lists two titles, each with its disc, program, build and data folder; the
launcher then shows a tab per title. A game's own pages are files in its folder that implement `launcher/model/game_part.h`
(`SA_GAME_PART_SOURCES` in `launcher/CMakeLists.txt`): GTA Stories' are described in its own LAUNCHER.md.

## The flow

**Setup** is a guided sequence of four steps, shown until everything is ready:

1. **Folder**: the data home (below; `build/` in a clone set up before it), its free space and anything that would get
   in the way (cloud-synced or network folders, long paths, game files inside the source folder).
2. **Disc**: drop your disc image on the window or choose it. The launcher reads `SYSTEM.CNF` and checks
   `SLUS_209.46`'s SHA-1 against the one supported build (GTA: San Andreas, PS2, USA, v1.03; the same check as
   `tools/sa_disc.py check` and the game's own). It names other discs (a PAL release, another GTA) and archives,
   `.bin` images that need converting first. An `.iso` and the same disc as a `.chd` ([DISC.md](DISC.md)) are both right. A bare `SLUS_209.46` copied off the disc is recognised and A folder or another file dropped later never replaces a disc that works (`App::offerDisc`).
   verified, but the game also reads the disc's data while it runs, so the disc image itself is what is used. The chosen
   disc is remembered where it is, as `iso=` in the data home's `sa.ini` (where `build.py` and the game look), and
   checked again at every start; it is copied only when you ask (Settings > Your data, 4.5 GB, free space shown first). A disc in `SA_ISO`, or an `.iso`
   with "San Andreas" in its name in this folder, `build/`, Downloads or Documents, is found by itself.
3. **Build tools**: the compiler and what the first build downloads, from `tools/doctor.py`. On macOS a missing
   Command Line Tools install opens Apple's installer (`build.py --install-deps`).
4. **Game**: builds it. The whole pipeline is one `tools/prepare.py <iso>` run: the data home is set up, the disc
   checked, missing build tools installed where the system allows it (macOS opens Apple's installer for the Command Line
   Tools; Linux asks for your password for the packages), then `tools/build.py --recompile-if-needed <iso> --opt lto`
   extracts the executable and the code overlays from your disc, recompiles them to `generated-sa/` (with the VU1
   microcode) when the generated code is not current, and compiles and links the game with ThinLTO. There is one build
   type, the optimised one, with the profile that comes with the source (docs/PERFORMANCE.md "Profile-guided optimisation"). The first build takes
   longer than later ones (about 6 minutes on an M5 Pro Mac); later ones only compile what changed, and a stopped build continues where it stopped.

**Task** takes the window while the build runs: a percentage, a bar, the time so far and an estimate, the stages as a
timeline (from the `@sa {...}` progress events `tools/toolchain.py` prints), and the log in a drawer (Ctrl+L). Stop
continues where it stopped next time. A failure shows what went wrong and what to do (the error codes the tools report),
with "Try again" where it makes sense, **Copy log** (the last 200 lines to the clipboard, scrubbed), **Show the log file**
(not on a phone: there is no file manager) and "Make a report".

**Task logs.** Every tool the launcher runs as a task (the build, the Android setup, the pack, the installs, prepare,
recompile, backup, mods, the report) is written line by line, both output streams in the order they came, to
`<data home>/logs/launcher/task-<kind>-<YYYYmmdd-HHMMSS>.log` while it runs; each line is flushed, so a crash or a kill keeps
what was printed. The Mods page's native commands (a phone, `--native-mods`) use the same writer. The header has the time,
the task, the command line (the home folder as `~`), the names of the environment variables the launcher set (not their
values) and the launcher's and the source's version; the launcher's own decisions are lines starting `[launcher]` (the
tool's error code, `licences_pending`, a phone or iPad chosen, a stop asked, an error code made plainer from the output); the
end is `Exit code`, `Duration` and a one-line `Result`. The newest 20 are kept. A quiet question that went well (the mods list,
the phone's status, the doctor, the device lists) deletes its own file at the end, so asking again and again never pushes the
log of a failed build out. Logs > TASK LOGS lists the newest six, each with Open and Copy. `tools/report.py` adds the newest
five to the report zip (`logs/launcher/`, scrubbed: home folder, user name, device serials and ids, tokens and passwords) and
names the deployed game binary in `MANIFEST.txt` (the game has no `--version`: size, modified time, the start of its SHA-256,
and a note when `build_info.json` is older than the binary). `python3 tools/launcher_tasklog_check.py` checks all of this
headless (`GTASALauncher --task-test SCRIPT.py` runs any script as a task and prints what Copy log would copy).

**Is the game up to date?** The doctor answers by content, not by git commit: `tools/build.py` records a SHA-256 of exactly
what goes into the game (`tools/toolchain.py` `game_inputs_hash()`: `CMakeLists.txt`, `VERSION`, `src/` without `src/android` and
`src/ios`, `game/`, `third_party/` without markdown, and the two scripts that choose compiler flags, `tools/build.py` and
`tools/toolchain.py`) in `build_info.json` as `inputs_hash`. Docs, tests, the launcher and the other tools are not part of it, so
editing them (or a commit that only touches them) never offers "Update the build"; neither does a tarball update with the same
content. The per-file digests are cached by modification time and size (`inputs_hash_*.json` in the build folder), so the check
stays fast. A game built before the hash existed is compared by git commit once, until its next build. `python3
tools/check_inputs_hash.py` is the headless test.
When the build is current but its commit is not the checked-out one, `tools/doctor.py` adds a note saying how many files changed
since (docs among them) and that none is a game input, so a docs-only change never reads as "stale". `python3 tools/deploy.py
build/final_lto4` puts a finished build into `build/play_release`: it keeps `sa_play.prev_<stamp>` / `sa.prev_<stamp>` copies,
always copies `build_info.json` with the `inputs_hash` (so the doctor answers for the deployed game), refuses when the source
or destination is missing or the game is running from it, and has `--dry-run`. The launcher runs the exe named in
`build/launcher_state.json` (`build.exe`, e.g. `build/sa`) and `play_release/launcher_state.json`, not necessarily `play_release`: deploy
updates those exes and the `build_info.json` beside them too (`.prev_<stamp>` kept), prints their paths and sha1 before and after,
and ends with `launcher will run commit X`, or `DEPLOY INCOMPLETE` (exit 1) if a launcher exe differs from the deployed build; `python3 tools/deploy_check.py` tests it on fake folders.

**Home** is the sunset: one big button for the next thing to do (Play, or Check again), "Update the build" when the
source or generated code changed since the last build, and the gallery tile (below). Setup, Mods and Saves are in the title bar
(a computer). A phone or tablet has no title bar: Mods, Saves and Report are tabs, so its Home keeps cards only for the disc and
the game pack (see "Touch", Layouts); a card along the bottom shows up only when something needs you (Report a
problem after a bad run, Manual setup after a blocked download). Next to Play sits **Multiplayer** (below, "Multiplayer") and
**Discord**, which opens the project's server in the browser. Nothing else belongs there: the game's language is on the **Language** page, **Game keys** (on a computer) and Help are in Settings. Game keys opens a side panel with what the F keys do in the game
(the keys the player really has, read from the game's `sa.ini` by the game's own rules - `src/core/input/tool_keys_core.h`: F2 settings, F5 / Insert trainer (Mods and CLEO are its tabs), and the tools: on a new install Ctrl+Shift+F8 screenshot, +F9 bug capture, +F12 record, +F3 debug overlay and no key for the report page; plain F-keys in an old Plain F-keys mode; a tool without a key shows "F5 > Tools". Same in the logs sheet, the Media page and the report page texts. docs/CONTROLS.md "Tool keys"; `--screen sheet:gamekeys`). The button at the top of the Language page (the
language's own name, or "Automatic") opens a side panel: a side panel lists Automatic, English, Français, Deutsch, Italiano and Español (a slot without a text file says so, and a language you added shows under the name you gave it) and writes `game.language`
into sa.ini (docs/SETTINGS.md "Game language"). Below the list "Add a language" copies a `.gxt` text file (or the folder with one) into the languages folder as the file of a slot, under a name you give (`python3 tools/launcher_language_check.py` drives it; in a `--screenshot` run the pick comes from `SA_LAUNCHER_PICK_FILE`). It is the game's text, not the launcher's language. Play starts the built game
with the disc, `SA_HOME` (in the data home) and
`SA_SKIP_MOVIES` (Settings > At start-up, on by default: the logos and the intro movie are skipped) from Settings (an
environment that sets them wins); nothing it passes turns the game's run log off. Its output goes to
`run/launcher_game.log`; the launcher minimizes and comes back when the game ends, and explains a crash or a refused disc
by its exit code. Stop game asks the game to close and ends it if it is still there 6 seconds later.

The title bar's tabs open the sheets, and **Setup** (the four steps again, also when everything is ready; a second click goes
back Home):

Setting up and building is walked through, never jumped through. Setup starts at its first step (opened again, too, and
for an update: Home's "Update the build" opens it); a step that is already met says so and waits for **Next**, a build
that ends comes back to the step it was started from, and Next on the last step goes Home. The rail goes straight to any
step. The Mobile page's two walks and a phone's own (disc, then game pack) work the same way. A start with everything
built opens on Home.

| Sheet | What it does | Tool |
|---|---|---|
| **Mods** | drop a `.zip`, a folder or a mod file on the window to install it; "Install a file / folder", "Open the mods folder"; each mod with a switch and Remove (moved to a `mods-removed` folder next to the mods folder, nothing deleted) | `tools/mods.py` |
| **Saves** | the game's files on the memory card, "Back up now", the backups with Restore (the card as it is goes into a backup first; refused while the game runs); **Import a PS2 or PC save** (a PS2 save, a .psu or .max file, a save folder, a .zip, a PS2 memory card image: checked, the card backed up first, nothing overwritten, `.ps2x-order` written; a PC save is refused until the converter exists, one call site `convertPcSave`) with **Import a save folder**, and the exports: **Export my saves (zip)**, **Export as a memory card image (.ps2)** and **Export** on a save's row (that one save as a zip or a .psu) (a computer asks where, a phone shows its share sheet): `docs/SAVES.md`. On a phone the whole page runs in C++ | `tools/backup.py`, `launcher/model/saves_native.cpp`, `saves_formats.cpp` |
| **Language** | the launcher's language: the system's or one of the built-in ones (see Languages below) | `launcher.ini` |
| **Settings** | what the launcher does when the game starts, skipping the intro movies, Your data (the data home: open, choose another place, "Move my data to the data home", copy the disc into it, make the disc image smaller), Look (PS2, PC-like, My own), Graphics on Windows (renderer, upscaler, DLSS: see "Graphics" below; Setup's build step has the Renderer choice too), light / dark / system, reduce motion | `launcher.ini`, `tools/sa_paths.py`, `sa.ini`, `tools/deps.py streamline` |
| **Logs** | the checks (`doctor.py`), the game's last run and the build logs; the folders: run logs, crash reports, bug captures, screenshots, recordings, the build folder; the launcher's task logs (what each build, setup or install printed: open, copy); "Make a report" (one scrubbed zip: the newest run logs, the newest crash / freeze report or bug capture, sa.ini, the game's output summarised, the build's logs, the newest 5 task logs, the checks; the memory card only with "Include my saves"), then the Report dialog: what is in it and what is not, Show in Finder / Explorer, Copy path, Copy summary, Export to Desktop, Export to... (`docs/REPORTING.md`). After a game that stopped unexpectedly (a crash or freeze report, an error code, its run left marked as running) the launcher offers the report itself | `tools/report.py` |
| **Mobile** | one step at a time, like the first-run pages, for Android and for iPhone / iPad (macOS only; elsewhere it says iOS builds need a Mac with Xcode), chosen by a switch at the top; "Overview" is the whole checklist on one page. Android: your computer (tools, Google's licence), your disc, the app (build it or use a ready-made APK), the game pack, your phone (USB debugging steps, pick one), install, ready. iPhone / iPad: your Mac (Xcode), your Apple ID (signing, the app's provisioning profile, asked first), your device, build (optimised or quick), install, your disc (chosen on the device), ready (trust the certificate, Developer Mode, the 7-day limit). A folded "Share your APK" part (in Overview) makes and backs up a signing key and builds a release APK | `tools/android.py`, `tools/phone.py`, `tools/ios.py` |

The game's own settings (resolution, anti-aliasing, frame rate, sound, controls) are in the game: F2, live, kept in
`sa.ini`. The launcher has no page for them, except the few a game cannot change while it runs (Graphics, below), the Look choice and its
text language.

### Look (every platform)

Settings > **Look** (`drawLookSettings` in `launcher/screens/graphics_page.cpp`, `App::lookState` / `setLook`): PS2, PC-like or My own, the
same choice as F2 > Graphics > Look ([SETTINGS.md](SETTINGS.md) "Look" has the values). The launcher builds the game's own table and rules
(`src/settings/look.cpp`) and works on the text of `sa.ini`: it shows what the game would show and writes only the settings that change
(plus `look.own`, the player's own values, and `look.card`). Locked while the game runs. On Windows the list of graphics cards says
whether PC-like adds edge smoothing; on Linux and macOS that is what the game found when a look was last chosen in it.

### Graphics (Windows): renderer, upscaler, NVIDIA DLSS

Settings > **Graphics** (`launcher/screens/graphics_page.cpp`, model `launcher/model/graphics.*`; Windows computers only, absent
elsewhere) writes the same `sa.ini` keys as the game's F2 rows, and applies at the next start of the game (locked while it runs):

- **Renderer**: **Direct3D 11 (recommended)** or **Vulkan**, two radio rows and one line on each ("works on every PC and is the most
  tested" / "needed for DLSS and frame generation, worth a try when Direct3D 11 gives you trouble"): `display.renderer` 0 / 1
  (src/main.cpp "Render backend"). One function (`drawRendererChoice`) draws it in Settings and in Setup's build step (above the
  DLSS row, before the first build; `--screen setup:game`), so both write the same setting. Direct3D 11 is the default and is in
  every Windows build, so there is always a way back. Vulkan is built in only when it is chosen (or DLSS is wanted): an ordinary
  build has none. With Vulkan chosen on a build that has none (`build_info.json` `rhi_vulkan` false) Settings says "Needs a new build
  (a few minutes)" with **Build with Vulkan**, and Setup's build step lists "the Vulkan renderer you chose is not built in yet"
  under NEEDS AN UPDATE (tools/doctor.py `vulkan_missing`; a build, not a recompile of the game's code). Before the first build the
  line says the first build adds Vulkan (a few more downloads and minutes). No `vulkan-1.dll` in the system folder
  (`graphics::vulkanLoaderPresent`, a file test; `SA_GRAPHICS_VULKAN=0|1` replaces it for screenshots) adds an amber line: the game
  starts with Direct3D 11. The choice survives until the first start: a new `sa.ini` (empty, or with only `iso=`) gets
  `defaults.version` with it (`profiles::needsDefaultsMark`, also used for the game-language and Lossless Scaling writes), so the
  game still counts the install as new; before, a file with only `iso=` plus `display.renderer` / `display.upscaler` read as an old
  player's and got 30 fps, 1x and the other old defaults. `SA_GRAPHICS_PREVIEW=windows` draws these Windows pages on another OS
  (screenshots only).
- **Upscaler**: Off / FSR 1 / DLSS: `display.upscaler` 0 / 1 / 10 (src/game/sa_upscale.cpp). DLSS is offered only when the build
  has it (`build_info.json` `streamline`, or, in a build_info from before that key, the four NVIDIA DLLs next to sa.exe, which the
  build copies only then). The note under it: DLSS needs a restart of the game and falls back to FSR 1 when it can't run.
- **DLSS** status line (no NVIDIA DLL is loaded to find it out: files next to sa.exe, `build_info.json`, sa.ini, and the names of
  the graphics cards from DXGI): "Needs an NVIDIA RTX GPU" (names the card; FSR 1 works everywhere), "This build has no DLSS
  support (built without SA_STREAMLINE)", "DLSS files missing" (n of the 4 DLLs), "Needs the Vulkan renderer" (with **Use
  Vulkan**), "Ready (NVIDIA RTX found, DLSS files present)", or before the first build "Optional: get the DLSS files before the
  build". `SA_GRAPHICS_GPUS=10de:NAME;8086:NAME` (or `none`) replaces DXGI's answer for screenshots and tests.
- **Frame generation** (only when the DLSS status is Ready: the files, an RTX card, Vulkan): Off / DLSS 2x / 3x / 4x,
  `display.framegen` 0 / 2 / 3 / 4 (written only once chosen), with any upscaler: choosing it no longer sets the Upscaler
  to DLSS (2026-11-30). Notes: best when the real frame rate is 60+,
  V-sync is off while frame generation runs (Vulkan), needs a restart, 3x / 4x need an RTX 50, the game's Frame interpolation
  goes off. Greyed out with an amber line when the 5 frame generation DLLs (`kFrameGenDlls`: sl.dlss_g, nvngx_dlssg,
  sl.reflex, sl.pcl, NvLowLatencyVk) are not all next to sa.exe. docs/UPSCALING.md "DLSS Frame Generation".
- **Get DLSS files...** opens a panel first: NVIDIA Streamline SDK 2.14.16, 276 MB, from NVIDIA's GitHub release, size and SHA-256
  checked, only the headers / 4 signed DLLs / licence texts kept; the DLSS library is under the NVIDIA RTX SDKs licence (RTX
  Supplement), Streamline's own code MIT, with **Read NVIDIA's DLSS licence** and **Read Streamline's licence** (their GitHub
  pages), **Accept and download (276 MB)**, Cancel, and **Have the file? Install manually** (Manual setup, `streamline-windows`).
  Nothing is downloaded before the player presses Accept. The task (`dlss_get`) runs `tools/deps.py streamline --game-dir <the
  game's folder>`: the same fetch as by hand (an archive already in `deps-nvidia/download` is used, not downloaded again; a failed
  or blocked download offers Manual setup), then the 4 DLLs next to sa.exe as the build's copy step puts them. Afterwards **Open
  NVIDIA's licence** opens the unpacked `bin/x64/nvngx_dlss.license.txt`.
- The build (`graphics::buildEnv(root, windows, vulkan)`, used by Setup's Build and Update): `SA_RHI_VULKAN=1` when Vulkan is chosen
  (Setup's row, Settings) or the game already has it (`wantsVulkanBuild`: switching back to Direct3D 11 never drops it silently),
  plus `SA_STREAMLINE=1` with the SDK in `deps-nvidia/streamline` (a player who fetched the files before the first build, or builds
  again after "This build has no DLSS support", gets a game with Vulkan and DLSS). A Direct3D 11 player without the SDK gets neither:
  no Vulkan libraries to download, no shader compilers to build. A value in the launcher's own environment wins. `tools/build.py`
  records `rhi_vulkan` / `streamline` in `build_info.json` (Windows).
- What Vulkan adds to that build: Vulkan-Headers, volk, VMA (header-only) and the shader compilers' project (glslang, built once
  into `<data>/build-tools/shader-tools` by `tools/shader_tools.py` as on macOS, with SPIRV-Cross, which that project builds too)
  come with CMake's FetchContent (git) like the other libraries; measured 2026-12-12: a shallow clone of the five is about 14 MB
  of transfer and 137 MB on disk. Time: the glslang / SPIRV-Cross build is about a minute on the Mac (docs/MACOS.md); on Windows
  and for the Vulkan backend's own files (`sa_rhi` and what includes it) a few minutes more is a guess, not measured. Behind a
  proxy: Manual setup lists the five as optional `vulkan-windows-*` entries (`{root}/deps/<name>`, docs/OFFLINE_SETUP.md); a
  `deps/` made without them does not stop a Vulkan build (`tc.deps_defines(vulkan=True)` lets the missing ones download), and
  `python tools/deps.py fetch --vulkan` puts them in a bundle.
- If the game cannot use the Vulkan it was asked for (the build has none, no Vulkan driver, the device is refused), it starts with
  Direct3D 11, says so once (the log, F2's graphics events, a toast) and leaves `display.renderer` as it is (src/render/presenter.cpp,
  `backend_choice.h`). The game's own F2 > Graphics > Advanced "Render backend" row exists only when two renderers are built in; to
  get it, choose Vulkan here and build.

**Through RecompLauncher** (Windows) the setup screen has two boxes (`recomplauncher.json` `prepare.options`), both off at first:
**Add the Vulkan renderer** (`--vulkan`) and, on a PC with an RTX card, **Add NVIDIA DLSS and frame generation** (`--dlss`; the tick
accepts NVIDIA's licence; Vulkan comes with it). `tools/recomplauncher.py` (`graphics_plan`) builds them in and writes
`display.renderer` / `display.upscaler` only when the part is new in the game, so Set Up after an update keeps what was chosen in the
game since; a part the game has stays in it. The SDK goes to `<data>/h/deps-nvidia/streamline` (`SA_STREAMLINE_DIR`), outside the
source an update replaces, with the same size and SHA-256 check as above; a failed download stops the setup with the reason. Adding
one later: tick it and press Set Up again. Tests: `tests/tools/test_recomplauncher.py`.

### Graphics (macOS): upscaler, MetalFX frame generation

On a Mac Settings > **Graphics** (`drawMacGraphicsSettings`, `Probe::mac`) has two rows, the same `sa.ini` keys as the game's F2 rows,
applied at the next start (locked while the game runs): **Upscaler** Off / FSR 1 / MetalFX / MetalFX temporal (`display.upscaler`
0 / 1 / 2 / 3) and **Frame generation** Off / MetalFX 2x (`display.framegen` 0 / 2, with any upscaler; macOS 26 or later; the game's
row is locked on an older system). docs/UPSCALING.md "MetalFX Frame Generation".

Setup's build step (4 of 4) shows the same status and button as an optional row, "NVIDIA DLSS (optional, RTX GPUs)", skippable, on
a PC whose graphics cards include an NVIDIA RTX (or are not known). No Home hint: Home's cards are for things that need the player.

Test: `python tools/launcher_graphics_check.py [launcher]` (the model's cases headless; the fetch against the archive already in
deps-nvidia/download, hard-linked into a scratch folder, plus a damaged one refused; on Windows the Settings sheet and Setup step
drawn offscreen in their states, one press on Get DLSS files... - Accept and download is never pressed).

### Report a problem

One page on every platform (`launcher/screens/report.cpp`, model in `launcher/model/report_plan.*`, `report_make.cpp`,
`report_share.*`; `caps.hasReportPanel`, true everywhere). Where it is: the **Report** tab on a phone, **Logs > Report a
problem...** on a computer, Home's "Report a problem" card (on a computer, a phone and a tablet, only when the
last run or task ended badly, so Home looks as before otherwise), the failure screen's **Report this problem** next to Copy log,
and the "The game stopped unexpectedly" dialog. It says what a report is and promises that nothing is uploaded, then:

- **What happened?**: a text box (the phone's keyboard comes up and the page makes room); saved into the zip as `notes.txt`, scrubbed.
- **What to include**, each with its size: game logs (newest 3 runs), task logs (newest 5), the newest crash / freeze report or bug
  capture, device and system info, settings (`sa.ini` without the disc's path, `launcher.ini`), the mods' names, and, off by
  default, the memory card.
- **Screenshots**: thumbnails of the newest 6 screenshots (a 32 x 18 mosaic of its own; the Media page's thumbnails are real images, see Media); tap
  to choose. **Recordings**: the newest 3 with size and date; none unless chosen, a warning above 50 MB, and the choice to put it
  in the zip or to share it by itself next to the zip (over 200 MB it always goes by itself).
- **Make the report**: a computer runs `tools/report.py` with the choices as flags (`--no-logs --no-task-logs --no-crash
  --no-device --no-settings --no-mods --screenshot F --recording F --notes F`; the defaults are the report as it always was); a
  phone (no Python) makes the zip in C++ with `src/debug/bundle.h` and `scrub.h`, scrubbed like `tools/bugreport.py`
  (`SA_REPORT_NATIVE=1` or `--native-report` does it on a computer, for tests). The made report shows its path, size and every
  file in it (`MANIFEST.txt` lists the same).
- **Send it**: **Share** opens the system's share sheet on a phone (`launcher/model/report_share.h`: Android
  `LauncherBridge.shareFiles` -> `ShareHelper` over JNI, iOS `sa_launcher_host.share` -> `sa_ios_share_files`), **Show in folder**
  and **Copy the path** on a computer; **Open the issue page** (`https://github.com/<owner>/<repo>/issues/new` from
  `update::kRepoOwner` / `kRepoName`, only `https://github.com/` pages); **Copy a short summary** (version, commit, OS, device,
  GPU and driver, last error; no names).

Test: `python3 tools/launcher_report_check.py [launcher] [--baseline OLD_LAUNCHER]` against the made-up data home in
`tests/report_panel/` (`GTASALauncher --report-test PLAN.json [--native-report]` makes the report without a window); screenshots
with `--screen sheet:report | report-made | report-notes | report-ticked`.

### Media

A page on a computer (`launcher/screens/media_page.cpp`, model `launcher/model/media.*`; `caps.hasMedia`, off on a phone; the
**Media** button in the title bar, with a picture icon; it keeps its name when the other buttons drop to icons). It lists what the
game saved, newest first, with a filter (All, Screenshots, Photos, Videos, Bug captures): screenshots (`<home>/screenshots/*.png`),
the in-game camera's photos (`SA_PHOTO_DIR`, else `<home>/photos/*.png|jpg`; written by the game, not the launcher; a missing folder
lists nothing, and its folder button makes it), videos (`<data>/recordings/*.mp4`) and bug captures
(`<home>/captures/<time>/`: frames, `state.txt`, `device.json` ...), the same folders the Logs page opens. Each row has a
thumbnail (screenshot and photo: itself; capture: its middle frame; a 320 x 180 / 160 x 90 area-averaged image read on a worker
thread by `launcher/model/thumbs.*`, so a big PNG never stalls the window; a JPEG photo and a video show an icon, a video its
length, read from the MP4 header, because the launcher has no video decoder), the date, size and, for a capture, the build line
of `state.txt`. Buttons: **Open** (the picture or video in its program; a capture's folder), **Show in Finder / Explorer**,
**Copy path**, **Details** (a capture's `state.txt`, first 16 lines, and the other files in the folder) and **Delete**, which asks
first in the row ("This can't be undone") and only removes entries that sit directly inside one of the four folders.
`SA_SCREENSHOT_DIR`, `SA_RECORD_DIR`, `SA_BUGSHOT_DIR` and `SA_PHOTO_DIR` move the folders here as they do in the game; `record.dir`
in `sa.ini` is not read yet. Nothing is uploaded.

**Gallery tile** (Home, a computer): the newest 8 pictures (screenshots, photos, a capture's middle frame) as the same thumbnails,
one at a time, crossfading every 4 s (0.8 s fade; none with reduce motion or while the game runs: the launcher stays idle then).
A slide changes only once the next picture has been read (off the UI thread). With no pictures it says so ("<the screenshot key, Ctrl+Shift+F8 on a new install> in the game takes
a screenshot"). A click opens the Media page. It sits right of the name when the window has the room (about 1000 px wide; up to
440 px wide), else under the name's column when the window has the height, else it is left out (the title bar's Media is the way in).

**Thumbnails** (`launcher/model/thumbs.*`): the worker reads the PNG and box-filters its 16:9 centre (exact area average, not
point samples) to 320 x 180, and that to 160 x 90. They are drawn as images: `render::image()` (render/draw.cpp) puts a picture's
red, green and blue bytes into the shared R8 glyph atlas as three planes one under the other, the first time it is drawn, and a
`kImage` instance samples them bilinearly in the one shader (`render/d3d11/ui.hlsl`, `KIND_IMAGE`), with rounded corners and a
fade. So Metal, Direct3D 11 and Vulkan draw pictures with no texture code of their own: the atlas upload they already do carries
them. The UI draws the size closest above the one on screen (160 x 90 in a 1x list row, 320 x 180 at 2x and in the gallery tile),
so a thumbnail is never shrunk by more than about 1.25 (no shimmer) and one instance per thumbnail. When the atlas fills (about
90 thumbnails of 320 x 180 at its 4096 px limit, with the text) it is cleared before the next frame, as for glyphs, and the
pictures on screen are placed again; that frame shows the wells. `SA_LAUNCHER_THUMB_IMAGE=0` draws the old way (2026-11-28
mediathumbs): each 160 x 90 row cut into horizontal gradient strips, at most 3000. On real game frames the strips smeared along
rows and stepped between them (streaks, the "artifacted thumbnail" report); kept only as the switch back. Finished thumbnails stay
in an LRU cache of 200 (216 KB each, about 43 MB at most), keyed by
path, size and time, that outlives scrolling and leaving the page; reads for rows on screen go first (in the order the rows come),
rows within about 420 px of the window are read ahead, and a row still loading shows a soft sheen instead of an empty well. The
Media list asks only for rows near the window; its size line (`640 x 360`) shows once a thumbnail is in the cache.

Test: `python3 tools/launcher_media_check.py [launcher]` (made-up files; `GTASALauncher --media-test [--media-delete PATH]` lists
and deletes without a window); screenshots with `--screen sheet:media | media-details | media-delete | media-videos |
media-photos` (in a `--screenshot` run the thumbnails are read synchronously, so the picture is complete and repeatable; `--async-thumbs` reads
them on the worker as the app does, and `--state` then also prints `thumbs: entries= reads= evicted= segs= busy=`). The check also draws a busy made-up picture (rings
under noise) at 1x and 2x and fails if the thumbnail streaks (changes far more down a column than along a row).

### Manual setup

When an antivirus, a company network or a proxy blocks a download (a certificate error, "SSL", "could not resolve host", a download
that stops), the page **Manual setup** (`launcher/screens/offline_page.cpp`, model `launcher/model/offline.*`; every platform) lists
what the project downloads and lets the person do it in a browser. Each entry says what it is for and who needs it, the address
(**Copy address**, **Open page**), the name the browser saves it under, its size and SHA-256 when known, the folder it goes in on this
computer (**Open folder**; a phone has **Copy folder path**), what to do after, and **Check**: is the file (or what it unpacks to) there,
and does its checksum fit - Done, "File found, not checked yet" (the quick look, which never hashes; it repeats every 2 s so a file just
saved shows up), "Doesn't match" (a cut-off or replaced download; the checksum is not shown as a pass) or Missing. **Check all** compares
every checksum. The Android build tools are folded away unless asked for.

The list is one file, `launcher/data/offline_manifest.json` (id, group, title, why, needs, url, filename, sha256, size, targetDir,
marker, kind, extractSteps, platforms, required). `python3 tools/gen_offline_setup.py` makes `docs/OFFLINE_SETUP.md` and
`launcher/model/offline_data.h` (the table the launcher is built with, texts in `TR_NOOP` so they are in `en.lang`) from it, and
`--check` (also in `tools/check_platform_rules.py`, rule 6) fails when the manifest disagrees with the pins in `tools/toolchain.py`,
`tools/deps.py` and `tools/android_pins.py`, or the two generated files are stale. A new download adds one entry.

Where it is reachable: Setup's build-tools and build steps ("Downloads blocked? Install manually"), Settings (Downloads, and Updates),
Logs, a Home card that appears once a download failed this session, and the failure card of a task whose error reads like a blocked
download: certificate, TLS / SSL, proxy or connection words in the message or the last 200 log lines, or the codes `download_failed`,
`update_download`, `dependency_failed`, `sdk_package_failed`. That card says so and its **Blocked? Install manually** button opens the
page at the entry the text is about (CMake, Ninja, llvm-mingw, FFmpeg, Gradle, the JDK, a library by its repository address, the update).

The tools use what the person saved, with no network: `tools/toolchain.py` takes an archive already in `<data>/build-tools` when its
SHA-256 is the pinned one (and ignores one that differs, with a message that names the file and the folder), `deps/<Name>` folders and
`deps/ffmpeg-*` archives are used by CMake as before (`toolchain.deps_defines`), `tools/android_deps.py` adopts a GitHub zip of the
pinned commit unzipped into `<data>/android/deps`, `tools/android_env.py` unpacks a JDK or command-line-tools archive saved in
`<data>/android/env/downloads`. The folders are the data home's (`SA_HOME`); `<source>` is `<data>/source` for an app, the clone itself
for a git checkout.

Test: `python3 tools/launcher_offline_check.py [launcher]` (made-up files in a scratch folder; `GTASALauncher --offline-test
[--offline-full] [--offline-classify CODE MESSAGE LOG]` prints the rows and the classifier's answer without a window;
`SA_OFFLINE_PLATFORM` chooses the computer to describe, `SA_OFFLINE_MANIFEST` a test list); screenshots with `--screen sheet:offline |
offline-blocked | offline-phone` and `--demo errorblocked` for the failure card.

## Mobile

A phone can't compile the game, so what it needs from your disc is made on this computer and copied over. Android takes
two files: the app (SDL, the runtime, the renderer and the controls: no code from any disc, so it can be shared) and the
game pack (`GTASARecompiled-pack.sapack`: the code recompiled from your disc for arm64, for your own phone only). Both
go to `<data home>/android/out/`.

**Step by step.** The page opens as a walk through the steps, built like the first-run pages (docs "The flow"): a rail of
numbered circles that turn green as steps are done, one card for the step you are on (what it does in a sentence, where it
stands, the one big button that does it, hints), **Back** and **Next**, and a **Show details** fold with the commands the step
runs and the task logs' folder. A switch at the top picks **Android** or **iPhone / iPad**; each platform remembers its
step while it is open. The walk starts at the first step whenever the page is opened: a step that is already green says
so and waits for **Next**, nothing moves on by itself (not after an install either), and the rail goes to any step, with its
tooltip saying where it stands. Once a step is done its big button becomes **Next** (the step's own action stays beside it,
"Build again"), and the first step still to do has a ring on its circle.
**Overview** (top right) is the older one-page checklist for people who like to see everything; "Step by step" goes back.

Android, the seven steps: **Your computer** (Java, the Android SDK and NDK, CMake; Google's licence is asked first; skipped
when you already have the app and the pack, since nothing has to be built) - **Your disc** - **The app** (build it, or "Use a
ready-made APK") - **The game pack** - **Your phone** (the USB debugging steps written out, the phone's problem in plain
words, "Use <name>" with several) - **Install** (asks once; if something is missing it says what and has a button to that
step) - **Ready** (what the first start does, "Open the app on the phone", the phone's log, where the Logs page is).

iPhone / iPad, the seven steps (docs/IOS.md): **Your Mac** (Xcode and its command line tools, from `ios.py setup`; Developer
Mode is explained here, it is switched on later, on the device) - **Your Apple ID** (the signing identity and team; the
app's provisioning profile is made only after you confirm, it registers the app id and the device with your team) - **Your
iPhone / iPad** (a real device, simulators are not offered; "Use <name>" with several) - **Build the app** (**Optimised**,
`--opt lto`, the tool's default and the one to play with, or **Quick**, `--opt quick`, a much shorter build for trying changes;
install uses the same one; it says if the game's code is not made from the disc yet) - **Install** ("Install and open") -
**Your disc** (it is not in the app: you choose it on the device in the app's own file picker, Files, iCloud Drive or a USB
drive; an advanced fold copies it over the cable with `ios.py push-disc`, with the warning that it takes a while, needs
4.5 GB free and leaves the half-copied file on the device if you stop it) - **Ready** (trust the developer certificate,
Developer Mode, the 7-day limit of a free Apple ID, open the app).

**A task comes back to the page it was started from.** A long task (the Android tools, the app, the pack, the iOS build, the
install, a disc copy...) takes the window with its progress. When it ends, success or failure, and you press OK, you are
back on the page that started it, at the step that started it, with the result on the card (green for what went well, red
with the plain-words reason and what to do for a failure, from the error codes) and the next step offered as the big
button. A task started from another page (Settings, Saves) comes back to that page the same way (`Shell::returnSheet`,
`returnPos`, `outcome`; a page writes its own place into `pagePos`); one started from Setup or Home ends in Setup or Home.

**The Overview's guided flow.** The Android part of the Overview is a checklist with a green or amber dot on each line, and one button
under it that does the next missing thing:

| Line | Green when | The button when it is the next thing |
|---|---|---|
| Computer ready | Java 17, the Android SDK and NDK, CMake are installed | "Set up the Android tools": asks first (Google's licence, with a link to read it), then downloads into the project's own folder: no Android Studio, no administrator rights |
| The app | an APK was built here or a ready-made one was chosen | "Build the app" (long the first time; carries on where it stopped); beside it "Use a ready-made APK" |
| Your disc | the disc was chosen and checked | "Choose your disc" |
| Game pack | the pack is there and made for this app | "Prepare the game pack" (or "again" when it was made for another version) |
| Phone | one phone is connected and has allowed this computer | "Look for the phone", with the steps for USB debugging written out (Developer options, the "Allow USB debugging?" question, a data cable, wireless debugging) and the plain-words problem of a phone that is `unauthorized` or `offline`; with several phones, "Use <name>" picks one (remembered with `phone.py select`) |
| Installed | the install ran from this page | "Install on <phone>" (asks once), then "Open the app on the phone" |

The order is fixed (`model/mobile_flow.cpp`): tools, then the app, then the disc and the pack, then the phone, install,
open. Tools are only asked for when something still has to be built. Long steps (tools, app, pack) run on the Task screen
with progress and Cancel; a failure is named in plain words with what to do (`errorHelp`: no allowed phone, a stale pack,
no space...). A button that can't act is never only grey: the reason is written under it in amber, with a button for the
step that clears it. "Show details" unfolds the tools, the files, the phone list, "Install app and pack on phone", "Copy to
a folder" and "Phone log". "Share your APK" (folded) is for whoever hands the app to others: "Create my signing key" (asks
first: the key must be backed up and never shared; the tool makes and keeps the passwords, nothing is typed), "Back up the
key" (a folder), the key's fingerprint, "Build the release APK", "Show the APK file" and "Copy the APK to a folder".

The page reads the tools' real answers: `phone.py status --json` (the files, the phones with `state`, `state_reason` and the
`verdict` of whether the app can run on them), `android.py doctor --json` (`items` with `ok` and `optional`, `missing`,
`download_mb`, `licences`; the release key is optional and never blocks), `android.py key-status --json` (the signing key),
`phone.py selected --json` (the remembered phone) and `ios.py devices --json`. The doctor's answer is optional: without it
(an older `tools/` folder) the flow works from the status alone. The commands it runs: `android.py setup --accept-licences
--json --progress json` (Google's licences are accepted by the button that says so; the tool stops with `licences_pending`
otherwise), `build [--release] --progress json`, `pack --recompile-if-needed ISO --progress json`, `keygen --auto --json`,
`key-backup --to DIR`, and `phone.py install [--serial S]`, `open`, `select --platform android|ios --id S`. A tool's error
code (`stale_generated`, `no_space`, `device_unauthorized`, `licences_pending`...) has plain words in `errorHelp`;
`tools/launcher_mobile_page_check.py` fails when a code the phone tools use has none.

```sh
python3 tools/phone.py status | devices | selected | select | setup-sdk [--accept-licenses] | install [--dry-run] | open | copy-to DIR | log
```

**Testing it without a phone.** `--mobile-fixture F.json` gives the page canned answers (`{status, doctor, key, ios_devices, ios_setup,
ios_lines, ios_built, ios_installed, ios_disc_done, ios_opt, ios_chosen, disc, installed, chosen, open}`; `open` is a list of words: `overview`
(the one-page checklist, with `details`, `maintainer`, `licence`, `install`, `key` folding parts open), or for the steps `android` /
`ios`, `step:<id>` (`computer disc app pack phone install ready`; iOS `mac signing device build install disc ready`),
`confirm:licence|install|provision|disc`, `advanced`, `wdetails`), so `--screenshot` shows any state and no tool is asked; `GTASALauncher
--mobile-flow F.json` prints the flow and both platforms' steps worked out from one as JSON. `--state` prints one line after the
picture (the sheet, the mode, the page's step, the last task's result); `--fake-task SCRIPT.py [--fake-kind ios_build]` runs a script
as that kind of task over the page and dismisses it when it ends, so a picture shows the page it came back to. `python3
tools/launcher_mobile_page_check.py` drives the states through all of this, in English and German at 900x600 and 1100x700; some are
made from the tools' real answers, saved (serials, ids and paths scrubbed) in `tests/mobile_flow/`.

```sh
GTASALauncher --screenshot m.png --screen sheet:mobile --mobile-fixture state.json --size 900x600
GTASALauncher --screenshot m.png --screen sheet:mobile --mobile-fixture ios-at-build.json --fake-task tests/mobile_flow/fake_task.py --fake-kind ios_build --state
```

iPhone and iPad (macOS only, `docs/IOS.md`): iOS runs only code signed together with the app, so the app is a personal
build with the game recompiled from your disc inside, built on your Mac and signed with your Apple ID - never share it. With a free Apple ID (Personal Team) it stops opening after 7 days: build and install again
(saves stay on the device). The page shows what `tools/ios.py setup` finds (Xcode, signing identity, team, provisioning
profile, devices with model and iOS version) and offers "Create the app's provisioning profile..." only behind a
confirmation, since it registers the app id (and the device) with your team. "Build for iPhone / iPad" runs on the
Task screen like the game's build and continues where it stopped (**Optimised**, the default, or **Quick**: `--opt`); "Install and
open" installs and starts it; the disc is chosen on the device, and "Copy the disc to the device over the cable" (advanced) copies
it once (4.5 GB: the device needs that much free space). Failures are named in plain words:
Developer Mode off, the developer certificate not trusted on the device, no signing identity, Xcode's licence not
accepted, the device locked. On Windows and Linux the page says iOS builds need a Mac with Xcode.

Building the Android app is also a command line job (`python3 tools/android.py build` in a clone, docs/ANDROID.md): the
page runs the same command. An app built on another machine can't update this one's app without an uninstall (the debug key
is per machine; "Share your APK" makes a key of your own), and an app and a pack must come from the same version: the page
marks a pack made for another version and offers to prepare it again, and the app checks a pack when it imports it.

### Saves

The game keeps its memory cards in its data folder - `SA_DATA_DIR`, else the data home's `data/` (below); in a clone set
up before the data home `GTASARecomp/SA` under `~/Library/Application Support` (macOS), `%LOCALAPPDATA%` (Windows) or
`$XDG_DATA_HOME` / `~/.local/share` (Linux) - apart from the source, so builds never touch them. A backup is
`<data>/backups/saves-<date>.zip` with a manifest of every file's times in creation order, which a restore puts back.

```sh
python3 tools/backup.py create [--name N] | list | restore NAME [--force]
```

## Look and idle

An idle window uses no CPU or GPU: the frame loop sleeps in the OS until input, a tool's output or an animation wants a
frame; Home's scene runs at 30 frames a second while it shows and stops while the game runs.

The look: a warm sunset orange for the thing to do, Grove green for done, gold and red for attention, on plum-black or
warm paper (`ui/theme.h`); Home's scene is a big sun going down behind the mountains of a West Coast city, a downtown of
towers, a freeway with traffic and palms on a ridge (`screens/backdrop.cpp`). The icon is the same scene, drawn from
plain shapes by `launcher/make_icon.py` (no game or Rockstar art, no logo or typeface). If you have a font called
Pricedown installed it is used for the name and the big button, never bundled.

Other art, one line each: `ICON_SOURCE = "art/icon.png"` at the top of `launcher/make_icon.py` makes every icon size (.icns,
.ico, Android, X11) from that square PNG (8-bit RGB / RGBA, 1024 px best) instead of the drawn scene; `kBackdropLook` in
`launcher/ui/theme.h` picks the backdrop's palette in the dark theme (0 the sunset, 1 golden hour, 2 painted wall at dusk,
3 PS2-era gradient; `SA_LAUNCHER_LOOK=N` previews one without a rebuild). The backdrop stays the drawn scene: pictures are drawn
from the glyph atlas (`render::image()`, sized for thumbnails), and a full-window picture would need a texture of its own.

On a desktop window narrower than about 700 px the Mods page uses the phone's layout instead of the list and details side by
side.

The top of the page, on every width (`screens/mods.cpp`, `topBar`): **My mods | Catalogue** (a phone: and **Profile**), one main
button, **Add mod** (opens *Install files...* and *Install a folder...*), and three dots with what is needed now and then (Enable
all, Disable all, Refresh, the boot log, the guide, the mods and inbox folders; on the desktop also the profile bar while no
profile is saved). No Play button here: that is Home. A bar with **Install all** shows only while files wait in the inbox, then
one row with the search and a filter button. The filter button opens a panel (show all / CLEO scripts / conflicts, the category,
the contents) and shows how many filters are on; closed, the filters in use are one line with Clear.

**A mod's state is a mark:** green tick (works), grey "i" (works in part: its page says what is missing), red cross (does not
work), grey question mark (not known yet), amber triangle (waits for the player: the only mark that asks for something), amber
question mark (an untested add-on of a pack); another mod that is off shows none. The catalogue has the word beside the mark. A phone's row has its tile, the
title, one second line (the mark, then who wins between conflicting mods, or the category and author), a chevron, and the switch
at the right end (60 x 48 dp, a hairline apart). A tap on the row opens the mod's page: its switch, the description, one line
about what is wrong (only if something is), who wins, **Settings** and Remove. **Settings** holds what can be changed: the keys
the mod's scripts use (read from the files with `src/core/mods/mod_keys_files.h`, the game's own walk; written to `modkeys.ini`, as
F5 > Mods > Keys does), script access, the player's category and note. Back returns to the list at the same
place and lights the row up for a moment (`ui::keepScroll`: each filter
keeps its own place). The list is read again each time the page opens.
On a touch screen a list of three screens or more has a handle at its right edge to pull (`ui::endScroll`). Mods with the same `pack=` in their mod.ini are one group row ("Packs" under "The Mods page"): an arrow (tap to open or close),
the pack's name, "3 of 5 on", how many parts need a look, and the pack's switch. At 680 dp
and wider (a tablet, the inside of a foldable, a phone on its side) the list and the selected mod's details are side by side.
Checked by `tools/launcher_mods_mobile_check.py` at 360 x 807 dp.

## Capabilities

`model/caps.h` says what a launcher can do. The desktop has every feature. A phone cannot start a process, so its
launcher is the part that needs none: the disc and pack status, mods, settings and Play. The screens ask the caps for
a feature instead of testing the platform, so one set of screens serves both:

| Cap | Desktop | Phone | What it switches |
|---|---|---|---|
| `runsTools` | yes | no | the Python tools (`model/tasks_tools.cpp`): the check, build, recompile, prepare |
| `hasSetupPipeline` | yes | no | the four setup steps; without it Setup is the disc step alone, Home shows a Disc card |
| `hasDiscInstall` | yes | no | copy the disc into the data home, copy from a DVD drive, moving the data home |
| `hasPackImport` | no | yes | the game's code arrives as a prepared pack that is imported (a desktop makes the pack, it does not import one): the Game pack card on Home, the pack step after the disc in Setup, and Play waits for a ready pack |
| `hasDataChoice` | no (yes in the launcher of another game) | no | the saves' folder of a game without a data home, shown and changed in Settings |
| `hasModsPage`, `hasBackup`, `hasReport`, `hasPhoneInstall` | yes | mods only | the Mods, Saves, Logs and Mobile pages and their title bar (or tab strip) tabs |
| `hasReportPanel` | yes | yes | the Report a problem page: a phone makes the zip in C++ and shares it |
| `spawnsGame` | yes | no | "When the game starts" (the launcher steps aside); a phone's game replaces the launcher; also picks how Play starts it (see "How Play starts the game") |
| `hasUpdateCheck` | yes | no | the update banner and Settings > Updates (a store updates a phone); with `runsTools` also the Update button (see "Updating from GitHub") |
| `nativeMods` | no (`--native-mods`) | yes | the Mods page runs `model/mods_native.*` (C++) instead of `tools/mods.py`; also on when `runsTools` is off |
| `touchFirst` | no | yes | the layout for a finger: see "Touch" (it hides the keyboard hints, replaces the title bar with a tab strip, and sizes controls for a thumb) |


`GTASALauncher --caps mobile` (or `SA_LAUNCHER_CAPS=mobile`; `ios` is mobile without pack import) shows the phone's set in a desktop run or screenshot, so
the phone's screens are checked with `--screenshot` like the rest. The default is `desktop`.
`model/tasks.cpp` is two files for the same reason: `tasks_core.cpp` (the task state, what a finished task changes, the disc, settings,
profiles, the game) is neutral, `tasks_tools.cpp` (the interpreter and every tool's command line) is the part a phone
leaves out.


## Touch

The same screens serve a finger. `touchFirst` (from the caps, or `--touch`) switches the layout; whether the pointer is a
finger is a separate thing the platform layer reports (`platform::window.touchPointer`), so a phone's backend and a
desktop test drive it the same way.

**The input.** `platform/touch.cpp` is written once for every backend. A backend with real touch calls
`platform::touchFeed(id, Down|Move|Up|Cancel, x, y)`; the desktop backends have none, so with `--touch` the left mouse
button is a finger (`touchSimulate`). Either way the first finger is the pointer the widgets already read, with no hover
(a finger is "inside" only while it is on the glass), and the frame's events are in `platform::input.touches` for what
needs more than one finger. A tap is spread over frames the way a mouse makes it (the pointer arrives, then presses), which
keeps "what is under the pointer" decided a frame behind, as it is for a mouse. The window also reports the safe area
(`window.safeArea`, pixels), the soft keyboard (`window.keyboardHeight`; a text field asks with `wantTextInput`), the
orientation (`portrait`) and the size class (`Compact` under 600 dp, `Medium` under 840, `Expanded`).

**The look.** Sizes are dp, the logical units `ui::px` already scales. `ui/theme.h` has the tokens, each the identity with
`touchFirst` off (so the desktop is byte for byte what it was): `tap(h)` at least 48 dp, `space(gap)` 25% more, `type(size)`
12% larger. Buttons, icon buttons, switches and the segmented control grow to a 48 dp hit target by themselves; there is no
hover and no tooltip; keyboard hints are left out. The title bar gives way to a 60 dp tab strip along the bottom (Play, then
Mods and the sheets the caps allow); content keeps inside the safe area and above the strip, or above the keyboard while one
is up (the strip hides). Sheets are full-width pages on a phone and a side panel on a tablet; dialogs stack their buttons.

**Scrolling.** Every scrollable area follows a finger. A finger that moves more than 8 dp (`ui::kTouchSlop`) in an area
that can scroll takes the gesture: the area follows it, and what was under the finger loses its tap. Let go while
moving and the area keeps going at that speed, slowing down (stopping at an end); resting before letting go leaves it. A
second drag over a moving list stops it first. The nearest scrollable area under the finger wins.

**Layouts.** Home: the name and a full-width Play, the cards as 72 dp rows under them (phone upright), in a column beside
them (phone on its side) or in a row along the bottom (tablet; cards 300 to 420 dp wide, a second row when they do not fit).
The cards are what the tab strip has no way to: the disc (Setup with the setup pipeline) and the game pack, plus Report a
problem while the last run or task ended badly; a row grows to 90 dp when a card's line takes two lines (a longer language),
and cards that do not fit under Play are left out from the last one (the disc's card stays). Setup's disc step: the card runs the width, the footer's
buttons stack (upright), the drop zone is a button. Mods: one column that scrolls as a whole, the sidebar as chips, rows
76 dp with the switch on them, a tap opening the mod's details as a page with a back button; the search field scrolls into
view while the keyboard rises. Settings and the other sheets: pages. A phone is told from a tablet by its short side
(under 600 dp).

**Try it on a computer.** Everything above runs headless (nothing opens a window):

```sh
GTASALauncher --caps mobile --touch --screenshot home.png --screen home --demo ready \
    --viewport 390x844 --safe-area 47,0,34,0 --scale 2        # a phone upright, with a notch
GTASALauncher --caps mobile --touch --screenshot home.png --screen sheet:settings \
    --viewport 844x390 --safe-area 0,47,21,47                 # on its side
GTASALauncher --caps mobile --touch --screenshot t.png --screen mods --demo mods --viewport 1024x768 # a tablet
# a drag with a flick, photographed after the coast (dp; seconds on the screenshot's clock)
GTASALauncher --caps mobile --touch --screenshot s.png --screen mods --demo mods --viewport 390x844 --wait 3 \
    --touch-script "d:200,600@0.4;m:200,500@0.45;m:200,330@0.5;u:200,300@0.53"
# the soft keyboard: tap the search field, and the page makes room
GTASALauncher --caps mobile --touch --screenshot k.png --screen mods --demo mods --viewport 390x844 --wait 2 \
    --keyboard-height 300 --touch-script "d:200,263@0.4;u:200,263@0.5"
```

Not done: pinch and other two-finger gestures, haptics, and phone layouts of the Saves, Logs and Mobile sheets (they work,
with grown controls, but are not arranged for a phone). The Android and iOS launchers run this touch layer on the SDL3
backend.

## Turning and resizing

**Turning and resizing.** The window's size, scale, safe area, `portrait` and `sizeClass` are read at the start of every frame:
the backend pumps the OS events (SDL3: `refreshSize` on a resize, a pixel-size, a scale, a display or a safe-area event), then
`touchFrame()` works out `portrait` and `sizeClass`, then the UI lays out from them. The renderer takes the same numbers
(`rendererRender(clear, width, height)`: a new swap chain or drawable size at that frame), so a turn has no frame drawn at the
old size or with the old layout, and no restart. What carries across a turn is the UI's own state: the page, an open sheet or
dialog, a focused text field and its text (the field keeps the keyboard; the page makes room for the new height), a running
task. The things that change are layouts: phone upright, phone on its side, tablet and foldable, chosen by the size class on
each frame (a sheet is a page or a side panel by width; the tab strip is at the bottom). A scrolled list keeps its **place as
a fraction of the way down**, because the content reflows with the width: `beginScroll` notices the width or the scale
changed, `endScroll` (which knows the new content height) puts the list at the same fraction, and `ui::state.relayout`
makes the loop draw that frame once more, with the finger's input already used and no time passing (`main.cpp` `runFrame`),
so the picture shown is already the right one. A list at its end (a log that follows) stays at its end.

Test it without a phone: `--viewport-script "WxH[:T,R,B,L]@S;..."` changes the window's size (dp) and safe area at S seconds
on the run's clock in a `--screenshot` run (the clock starts when the start-up checks have answered), and `--shot-at "S;..."`
saves a picture at each time (`F-000.png`...):

```sh
GTASALauncher --caps mobile --touch --screenshot r.png --screen mods --demo mods --scale 1 \
    --viewport-script "390x844:47,0,34,0@0;844x390:0,47,21,47@1;1768x2208:38,0,24,0@2;904x2208:38,0,24,0@3" \
    --shot-at "0.8;0.95;1.0;1.8;2.95;3.0;3.8"      # portrait settled; before / at / after the turn to landscape; ...
python3 tools/launcher_rotate_check.py [--baseline OLDER_LAUNCHER]
```

`tools/launcher_rotate_check.py` runs portrait 390x844, landscape 844x390, tablet 1024x768 and a foldable open 1768x2208 /
closed 904x2208 (each with a safe area) one after another on Settings, the disc step, the quit dialog, Mods (and a mod's page
and Home), and checks: every picture has its viewport's size; the frame of the change equals the settled picture (nothing
waits a frame); the settled picture equals a fresh run at that size (nothing left over from the sizes before); a scrolled list
is still scrolled after a turn and back; the keyboard is still up; and with `--baseline`, that desktop pictures are byte for
byte an older launcher's. Not covered on a computer: the OS's real rotation animation and the phone's own events (the offscreen
run changes the numbers directly).


## Platform backends

A CMake project of its own in `launcher/` (no generated code, no third-party code), in layers that each use only those
below: `screens/` (the window's modes and sheets) -> `ui/` (immediate-mode widgets, the theme) -> `render/` (one
instanced draw per frame) -> `platform/` (window, input, dialogs) -> `core/`; `model/` is the state and the tools it runs.

| | macOS | Windows | Linux |
|---|---|---|---|
| Window | Cocoa | Win32 | X11 or Wayland |
| Renderer | Metal (the shader from `render/d3d11/ui.hlsl` through `tools/hlsl_msl.py`) | Direct3D 11 | Vulkan (see "Renderers" for Android and iOS) |
| Text | Core Text | DirectWrite | FreeType + fontconfig |
| Package | `GTASALauncher.app` (`Info.plist.in`, `launcher.icns` from `make_icon.py`) | one exe (`launcher.rc`, `launcher.ico`) | one binary |

### SDL3 backend

`cmake -DLAUNCHER_BACKEND=sdl3` (default `native`: Cocoa, Win32, X11 / Wayland, as above) builds the launcher on
`launcher/platform/platform_sdl3.cpp`, the platform layer written once on SDL3, the version the game pins
(`src/platform/CMakeLists.txt`; `FETCHCONTENT_SOURCE_DIR_SDL3` points at a copy already on disk, nothing is downloaded
then). It is what the Android and iOS launchers run on; on a Mac it also runs for testing, and the native backend stays the
desktop's. It is built on macOS, as `libsa_launcher.so` for Android ("On Android") and as a static library for iOS ("In an
app (iOS)").

| What | How |
|---|---|
| Window, size, dp scale | an SDL window, created hidden (shown after the first frame); `window.dpiScale` is SDL's display scale, sizes are pixels |
| Fingers | `SDL_EVENT_FINGER_*` go to `platform::touchFeed` with small ids (SDL makes no mouse events of them); mouse and keyboard work as on the desktop |
| Safe area | `SDL_GetWindowSafeArea`, refreshed when SDL says it changed; a `--safe-area` still wins in a test |
| Soft keyboard | text input starts and stops with what the UI asked for (`wantTextInput`); a desktop keeps it on. SDL has no keyboard height: Android shrinks the window (the layout follows the size), iOS pans the view from the text input area, which is set to a band at the last finger. `keyboardHeight` stays 0 on a real phone |
| Lifecycle | going to the background sets `window.minimized` (no frames), coming back redraws, terminating asks to quit; Android's Back key is Escape |
| Orientation, size class | the window's size, as everywhere (`touchFrame` works out portrait and the size class); a rotation, a fold or a split-view resize is a `SDL_EVENT_WINDOW_RESIZED` / `PIXEL_SIZE_CHANGED` / `SAFE_AREA_CHANGED`, handled before the next frame ("Turning and resizing") |
| Renderer's surface | `nativeHandle()`: the `CAMetalLayer` on macOS / iOS (`SDL_Metal_GetLayer`), the `ANativeWindow` on Android |
| Files | SDL's dialogs, unless the platform sets its own: `platform::sdl3::setDialogHook` (Android: the Java picker that keeps the grant, see "On Android") |
| Clipboard | `platform::sdl3::clipboardText()` / `setClipboardText()` (`platform_sdl3.h`), and `launcher::copyText` on a phone |

`model/system.h` has phone backends as well: `system_android.cpp` (the app's internal and external folders through SDL,
the language), `system_ios.mm` (the sandbox's Documents and Application Support) and `system_sdl_common.cpp` for what
both share (open a link, the clipboard, keep the screen awake with `SDL_DisableScreenSaver`; no terminal, no shortcut,
no file manager: `hasFileManager` is off).

Test it without a window: `SDL_VIDEODRIVER=dummy GTASALauncher --self-test` and `--hidden --quit-after 3` run the real
frame loop on the dummy driver. `--sdl-test-script "d:200,600@0.4;m:200,500@0.45;u:200,300@0.53"` (the
`--touch-script` form) with `--screenshot` sends the finger through SDL's own event queue, the path a phone's touches
take. `python3 tools/launcher_sdl3_check.py` builds both backends in a scratch folder and checks that they draw the same
pictures (also with the scripted finger), that the build has no warnings, and that the phone files compile against the
iPhone simulator SDK and the Android NDK.

### A bundled font

A phone cannot ask the system for a text font the way the desktop does (Android has no fontconfig). The launcher can
carry one: `core/bundled_font.h` hands out the bytes of `launcher/fonts/Inter-Regular.ttf`,
Inter 4.001 (SIL Open Font License 1.1, listed in `THIRD_PARTY_NOTICES.md`), the file the game's menus already embed.
It is on with the SDL3 backend and off for the native desktop one (`-DLAUNCHER_BUNDLED_FONT=ON|OFF`); `--self-test`
reports it. `render/font_freetype.cpp` opens it (`FT_New_Memory_Face`) when fontconfig is not there (Android has none: the
build defines `SA_LAUNCHER_NO_FONTCONFIG`) or can't start: a request for Inter or a generic family gets that one face, any
other family is "not installed" as on a desktop that lacks it (Pricedown stays optional). A desktop with fontconfig never
takes that path, so its pictures are unchanged. Android has no system FreeType either: `tools/android.py` clones it (tag
`VER-2-13-3`, FTL, `THIRD_PARTY_NOTICES.md`) and the launcher builds it from sources.

## Renderers

Three backends draw the same frame (`render/renderer.h`: init, wait, render, present, readback): one instanced draw of
the draw list with the one `render/d3d11/ui.hlsl`, the glyph atlas uploaded by its dirty rectangle. The renderer never
decides a size: `rendererRender(clear, width, height)` takes the window's pixels from `platform::window` every frame
(dp to px is the platform's `dpiScale`), so a resize, a rotation or a phone's size is a new swap chain at the next
frame, and the safe area is the UI's business (the background still runs under the notch). `--viewport` and `--touch`
screenshots are offscreen at exactly that size.

| Backend | Window handle (`platform::nativeHandle()`) | Notes |
|---|---|---|
| Direct3D 11 | the `HWND` | |
| Vulkan | Linux: a `NativeSurface` (X11 or Wayland). Android: the `ANativeWindow*` itself | `VK_KHR_android_surface`; opened at run time (`libvulkan.so`) |
| Metal | macOS: a `CAMetalLayer` or an `NSView`. iOS: a `UIView` (or its `CAMetalLayer`) | a view without one gets a layer of ours that fills it; its `contentsScale` is the view's scale |

On Android the surface comes and goes with the activity: `rendererSetNativeWindow(window)` drops the swapchain and the
surface when the window goes (null) and makes them again for the next one; frames are skipped meanwhile and the device,
pipeline and atlas stay. A lost surface at present or acquire is handled the same way (the platform is asked for the
window it has now); a device loss is a full rebuild as on the desktop. The swapchain asks for the identity
pre-transform, so the compositor does the rotating, and takes the surface's own extent; `VK_SUBOPTIMAL_KHR`, which
Android returns for as long as the display is rotated, only makes a new swapchain when that extent changed. A surface
that offers nothing but its current transform gets that one, with the extent swapped for 90 / 270 degrees (no
counter-rotation of the content: not done, identity is what the Android drivers offer).

On iOS the Metal renderer is the macOS one: the same MSL text of `ui.hlsl` (`tools/hlsl_msl.py`, MSL 3.0 = iOS 16, the
app's deployment target) is compiled by the device when the renderer starts, so there is no offline `metal` step and no
second set of shaders; `CAMetalLayer.displaySyncEnabled` does not exist on iOS and is left alone there (always synced).
`python3 tools/launcher_render_check.py` checks all of this on a Mac without a phone: the offscreen picture is
deterministic and drawn at any `--viewport`, `renderer_vulkan.cpp` compiles for arm64 Android with the NDK
(`-Werror`), `renderer_metal.mm` compiles for the iOS simulator and a device, and the `ui.hlsl` MSL compiles with
Apple's `metal` for both iOS targets.

## The game pack on a phone

A phone cannot compile the game, so its code arrives as one file made on a computer, `GTASARecompiled-pack.sapack`
(`docs/ANDROID.md` "The game pack"). `model/pack_status.{h,cpp}` is the launcher's side of it, in C++ for every platform:

- **Status** (`pack::inspect`): the pack folder (`<app files>/pack`; `SA_PACK_DIR` names another one for a test) holds
  `libsa_game.so` and `pack.json`. The status is *none* (no library), *ready*, *old* (the pack was built against another
  interface id `SA_PACK_ABI`, the processor baseline, the table layout, or below the app's minimum content revision: prepare it again) or *bad* (another game, another format, not made
  from the v1.03 executable, a library whose size is not `pack.json`'s, or, with the deep check, whose SHA-256 is not). The
  check is the size of two files; the deep check reads the library. An app that does not know its own id (a desktop run
  without `SA_PACK_ABI`) calls no pack old. A *ready* pack whose content id (`SA_PACK_CONTENT`; `docs/ANDROID.md` "The game pack")
  is not the app's, or that has none, plays and has `Status::newer`: "Works; a newer pack is available". The commit decides nothing.
- **Import** goes through a hook, `pack::PackImporter` (`importPack(source, packDir, expect)`), because how the bytes arrive is
  the platform's: a path, or a file descriptor the platform opened (a picked document). The portable `ArchiveImporter` reads
  the zip, checks `pack.json` and then the library's size, SHA-256 and ELF magic, and only then replaces the old library in
  place, read-only; a pack that fails a check changes nothing. Deflated entries need zlib (`SA_MODS_ZLIB`, as the mods
  installer) and are inflated as a stream, 64 KB in and out at a time, straight into the new library's file and its
  SHA-256: a pack of hundreds of MB is never held in memory, compressed or plain. Android's importer
  (`launcher/model/android_bridge.cpp`) is this one behind the hook: it asks Java for a descriptor of the picked document
  (`PackSource.fd`) and the archive is read where it is.
- **Screens**: Home has a *Game pack* card (status line; a tap opens the pack step), and when the disc is fine but no pack is
  ready the big button is *Continue setup* with the reason under it instead of *Play*. Setup on a phone is two steps, the disc
  and the pack ("Choose the pack" opens the system's file dialog; `SA_LAUNCHER_PICK_PACK=<file>` answers it without a
  dialog, in a hidden run too). Choosing a disc that checks out goes on to the pack step.
- **A phone that can't run the game**: when the device check says level 3 (`phone::deviceState()`, polled every few seconds and
  shared with Home's Play line), the pack step and the not-yet-started build screen show a red note with the check's own
  reason and fix, and the build button reads *Build anyway*. Nothing is blocked, and the note goes when a later check
  passes. A phone that passes on a known low-end GPU (Adreno 610-619, Mali-G31/G51/G52/G57: docs/ANDROID.md) gets an amber *probably very slow* note in the same places (demo 4 = level 2 on a Mali-G52 MC2). A computer has no device check; `SA_LAUNCHER_DEVICE_DEMO=0|1|2|3|4` fakes one for screenshots and tests
  (`python3 tools/readiness_check.py` covers the state), e.g.
  `SA_LAUNCHER_DEVICE_DEMO=3 GTASALauncher --caps mobile --touch --screenshot b.png --screen setup:pack --demo build:new --viewport 390x844`.
- **Try it**: `--demo pack:none|ok|old|bad` shows each state without reading files, with the disc as verified:

```sh
GTASALauncher --caps mobile --touch --screenshot home.png --screen home --demo pack:old --viewport 390x844 --safe-area 47,0,34,0
GTASALauncher --caps mobile --touch --screenshot pack.png --screen setup:pack --demo pack:bad --viewport 844x390 --safe-area 0,47,21,47
python3 tools/pack_status_check.py     # the status, import and refusals on generated packs, and the screens above
```


## How Play starts the game

`App::play` does the launcher's own work (the checks before, the mods boot log, the playing indicator and Stop game) and
builds one `GameLaunch` (program, disc, working folder, environment, log file, pack folder). A `GameLauncher`
(`model/game_launcher.h`) starts it:

| | `spawn` | `handover` |
|---|---|---|
| picked when | `spawnsGame` (the desktop) | not `spawnsGame` (a phone) |
| how | a child process of its own (`model/process.h`), output in `run/launcher_game.log`, the game outlives the launcher | the platform's hook `enter(GameLaunch)` takes control |
| iOS | | the same process: `enter` sets the launch's environment and ends the launcher's loop, and `ios_main.mm` goes on into the game (`embed.cpp`; tried in the simulator, not yet on a device) |
| Android | | `enter` is `LauncherBridge.startGame`: the device check, then `SAActivity` (its own process) with the disc and the launch's environment as the Intent's extras; `alive` asks Android whether that process runs (at most once a second), `close` asks the activity to finish, `kill` ends the process |
| ends | the launcher sees the exit code (`checkGameEnd`) | whatever the hooks report; without `alive`, never |

The desktop's behaviour is unchanged (the same process, environment and log). The hooks are set once at start-up with
`setHandoverHooks`; without them a handover refuses with "This device can't start the game from here yet" and Play says so.
`SA_LAUNCHER_GAME=spawn|handover` overrides the caps' choice (a desktop test of the phone's set that wants a real game, or none).
On a phone, Play also refuses while the game pack is not ready.


## Multiplayer

The **Multiplayer** button beside Play (under it on a phone held upright) opens a side panel (`screens/multiplayer.cpp`, what it starts:
`model/netplay.h`). It asks one thing at a time: **Host a game** or **Join a game**, and a host then where the friends are: **In the same place** (the
same network, a VPN counts) or **Somewhere else** (the internet). The second question, and everything else about the internet, is there only with a
[meeting point](MULTIPLAYER.md#join-with-the-code-alone). It is asked once (`net.who`); *Change* asks again. The page's one main button stays at the bottom, beside
the page in a low, wide window; *More options* and *It does not connect?* are folded. Escape goes one page back. The launcher opens no port: it starts the game with
orders for that one start, and the game does the rest ([MULTIPLAYER.md](MULTIPLAYER.md)).

| | The game gets |
|---|---|
| Start and host | `SA_NET_HOST=7777`, `SA_NET_PLAYERS=2..8`, `SA_NET_CODE`, `SA_NET_WAIT=1` |
| Start and join | `SA_NET_JOIN=ADDRESS:PORT[,ADDRESS:PORT...]` in the invite's order, `SA_NET_CODE`, `SA_NET_WAIT=1` |
| Start and join with a code alone | `SA_NET_JOIN=meet`, `SA_NET_CODE`, `SA_NET_WAIT=1`: the game shows whose game it is and asks. Only when there is a [meeting point](MULTIPLAYER.md#join-with-the-code-alone) |
| with "Free roam" (the usual choice) | also `SA_NET_FREEROAM=1`. "My story save" leaves it out; the choice is kept in `launcher.ini` (`mp_own_save`) |
| with "Start without mods" | also `SA_MODS=0`. The switch is kept in `launcher.ini` (`mp_without_mods`) and means nothing to Play |

- Play never carries any of it. A launcher that the game brought back has the game's environment, so `netplay::dropInherited()` removes these
  variables first thing.
- [sa fork] Without a meeting point (this fork) the host's page shows and copies our join code of 16 letters and digits (`joinCodeText`): the router's internet address, which
  `netplay::hostAddress()` asks for while the page is open (UPnP, NAT-PMP; no port is opened), else this computer's in a VPN or at home, and `net.code`. *Share...* sends the same.
  `SA_LAUNCHER_TEST_ROUTER=IP:PORT` or `asking` stands in for the router in a check.
- With one, the invite is the game's own text (`src/net/invite.h`): version, this computer's addresses (home network first, VPN last), the code. Code, number of
  players and the last address are the game's settings in `sa.ini` (`net.code`, `net.players`, `net.address`, `net.joincode`), so the launcher and F2 >
  Multiplayer show the same. They are not written while the game runs. A code for the internet is renewed after an hour (`net.codetime`; `codeSecondsLeft()` in
  `src/net/invite.h`), also on a page that stays open: what it shows is what the game gets.
- The join page has one field for whatever the friend sent. **Paste** takes the message with anything around it; `192.168.1.20 ABCD2345` can be typed, and a
  code alone: twelve letters are for the internet, eight for a game in the list above (the only one that asks for a code is chosen by itself). The line under the field
  says what was understood, and when the invite comes from another version.
- **Internet addresses:** the orange notice (`trustNotice`) is on the internet host's page, under a code of twelve letters on the join page, and on the page that comes once
  before the first game over the internet (`net.online=1` when it was read).
- **The dot** under that notice on the host's and the join page (`serverLine`, `netplay::askServer`): *Online play is ready*, *Checking...* or *The server does not answer*, always
  with the words. One GET of the meeting point's `/`, only while such a page is open, at most once a minute; *Try again* asks at once. Red stops nothing: the start button stays on.
  In a low window the host's page has the dot in its head, above the code.
- **Share...** (macOS, `model/text_share.h`) opens the system's share menu with the invite as plain text. AirDrop takes no plain text, so there it goes as a
  small file, deleted when it is sent. Windows and Linux have no such menu, and a phone's share hook takes files only: *Copy invite* there.
- Addresses are private. They are drawn here and go into the invite, never into a log. Every `--screenshot` shows made-up ones.

- **Join** lists the games in the home network while it is open (`netplay::lookForGames()`, the game's own `src/net/finder.h` in a thread). A full game or one of another
  version is shown and cannot be chosen; a chosen one asks only for its code. A VPN and other networks need the invite.
- **Check connection** (`src/net/reach.h`) (under *It does not connect?*) asks the invite's addresses once, only when pressed. What a player reads: [MULTIPLAYER.md](MULTIPLAYER.md#it-does-not-connect).
- **Host** on Windows reads the firewall's rules for the game (`src/net/firewall.h`), without admin rights, and never writes any. The button opens Windows' own page.
- **Windows' firewall question** comes before the game, not behind its full screen: when no rule exists yet, *Start and host* first runs `sa.exe --ask-firewall`, which only opens
  the port and ends when Windows has its answer (60 seconds at most), then the game. Once for each `sa.exe` (`asked_firewall` in `launcher.ini`); if anything fails, the game starts as ever.
  It changes no rule and needs no administrator. `SA_ASK_FIREWALL=0` (the launcher's environment) switches it off.

Pictures: `--screen sheet:multiplayer` (the first question), `-where`, `-agree`, `-host`, `-online`, `-more`, `-trouble`, `-join`, `-pasted`, `-version`, `-typing`, `-code`, `-near`, `-found`, `-chosen`, `-nobody`
(the internet's pages need `SA_NET_MEET=https://meet.example.com`; a picture asks only a stand-in at `http://127.0.0.1:PORT`, `SA_LAUNCHER_TEST_SERVER=0..2` sets the dot); `SA_LAUNCHER_TEST_REACH=N` and `SA_LAUNCHER_TEST_FIREWALL=N` set
the state of the check and the firewall. A picture sends nothing, unless `SA_NET_FIND_PORT` is set. `python3 tools/launcher_multiplayer_check.py` clicks through the panel with a
stand-in for the game (`SA_LAUNCHER_TEST_COPY`, `SA_LAUNCHER_TEST_SHARE`: files that get what would be copied or shared).

## In an app (iOS)

`cmake -DCMAKE_SYSTEM_NAME=iOS -DLAUNCHER_BACKEND=sdl3 -DLAUNCHER_PHONE_SET=ON` (from `launcher/`, or through the game's CMake in
`src/ios/ios.cmake`) builds the launcher as a static library, `sa_launcher`, instead of an app: the iOS game runs in the same
process, so the launcher is a function the app calls before the game (`embed.h`: `sa_launcher_run(host, result)`, plain C).
`embed.cpp` sets `Caps::ios` (`--caps ios`: the phone's set without pack import), runs `launcherMain`, and on Play (the handover
hook) sets the environment of the launch, keeps the disc, and ends the frame loop; the window and the Metal renderer are
released, SDL stays initialised for the game (`platform::sdl3::setEmbedded`). The host gives the library one thing, the
document picker (`platform::sdl3::setPickHook`: file or folder, by extension); an app without source (no `tools/`) keeps its
settings, `sa.ini` and logs in `SA_APP_DIR` (iOS: Documents) as the game does. The game and the launcher both have a
`platform::` and more, so the objects are joined with `ld -r` exporting only `sa_launcher_run` and `sa_ios_fix_sdl_view_frame` (the rest becomes local): the two
sets of names never meet at the app's link. docs/IOS.md has the iOS side and `tools/ios_launcher_check.py` the check.

## A smaller disc image

Settings > Your data > **Make the disc image smaller** (computers, while the chosen disc is an `.iso`; `App::startShrinkDisc`). `launcher/model/disc_shrink.cpp`
writes a `.chd` next to the `.iso`: the format chdman calls DVD, one sector (2 KB) to a block, zlib at its best, equal sectors kept once. It works on
all cores, asks for free space first, writes to `<name>.chd.part`, reads the whole file back through the game's reader (`src/disc/iso_image.h`) against
the `.iso`, and only then gives it its name and makes it the chosen disc. Stopping, an error or a difference removes the `.part` file. The `.iso` is only
read and never deleted; a `.chd` that is already there is not written over. What the format is and what else is read: [DISC.md](DISC.md).

It is offered once, as a dialog (`Dialog::ShrinkDisc`, `screens/overlays.cpp` `offerShrink`), after the first setup. A build that ends well where the
checks from before it found no game writes `disc_offer = due` to `launcher.ini`; an update of a built game does not. The dialog then comes up on Home or
Setup when Play is ready and nothing else is open or running, so a player who presses Play at once sees it after the game. It needs an `.iso`, room for the
copy, and no `.chd` of that name yet; until all that is so it waits. Being shown writes `disc_offer = done`, whatever the answer, as does starting it
from Settings. Never on phones, and never in a data folder RecompLauncher set up (its `recomplauncher-ready.txt`, or `RECOMPLAUNCHER=1`), because that takes
only the `.iso`.

## A cut-off disc image

`checkDisc` (`model/disc_check.cpp`) also compares the file's length with the one the disc's own header says (the primary volume
descriptor, sector 16, and the end of every file's extent). A copy that did not finish is code `truncated`: **This disc image is cut
off: 1.9 GB of 4.5 GB** (decimal gigabytes; the real image is 4,499,767,296 bytes), tag *CUT OFF*, never used by the automatic
search (`scanForDisc` shows it only when nothing better was found). Without this the front of the image, where the executable is,
passed the check and the game stopped with "error reading disk". The Disc step then offers **Delete this file** when the file is
the app's own (`App::discDeletable`: inside the data home, and on a phone its Documents or private storage; never a document
address, never anything else) and asks twice; outside that folder it says the file is not deleted from here. `GTASALauncher
--check-disc FILE` and `--delete-disc FILE --within DIR` print the verdict and the delete's refusal as JSON;
`python3 tools/launcher_disc_check.py` builds sparse fixtures, checks them and draws the card at phone and tablet sizes in English
and German.

## Delete build files

Settings > Your data shows **Build files** (what the compiler's build folders hold, 1 to 1.6 GB after a setup) and a **Delete build files**
button (desktop launcher only). It asks once, with the size, and warns that this only frees space, does not make the game faster, and that the next
update builds everything again (10 to 30 minutes or more). Then it deletes `release` and `pgo-gen` directly inside the build folder (the data home, or `build/` of a clone;
`launcher/model/build_clean.cpp`). Those are the CMake trees: object files, the link cache, the converter built for the recompile step.

Everything else stays: the game (`sa`, its DLLs, `sa.ini`, `build_info.json` sit at the top of the build folder, not in `release`), the launcher's
own build, `build-tools` (the downloaded compiler), `pgo` (the trained profile), the disc image, saves, settings, mods, packs, captures, logs.
A folder that is a link or junction, or resolves to a place outside the build folder, is refused and never followed; a link inside a build folder
is removed as a link. Both folders are first renamed to `<name>.deleting`: Windows refuses that while another program has a file of them open, and
then nothing is deleted and the launcher says so. When the delete itself stops half way, the rest keeps that name: no build uses it, the next one deletes it.
The button is off while a task, an update or the game runs. Nothing reads `release` to decide whether the game is built or
current (the doctor reads `build_info.json` and `sa`), so Setup still says "Press Play". The next build configures and compiles from nothing
(a clone without `deps/` downloads its libraries again); it also forgets a `--quick` choice, which lived in the cache of `release`.
RecompLauncher's prepare step deletes nothing by itself. `GTASALauncher --clean-build DIR [--dry-run]` prints the plan (or the result) as JSON;
`python3 tools/launcher_buildclean_check.py` checks that only the right folders go (links, look-alike names).

## The game's way back

A game started by a desktop launcher gets `SA_LAUNCHER_EXE` and `SA_LAUNCHER_PID` in its environment. The game's **Exit to launcher**
(docs/CONTROLS.md "Leaving a screen") then lets the launcher show itself again: one that is still running (minimized, or visible)
does so by itself when it sees the game end; one that quit when the game started (*After Play: Close*) is started again from the
path it gave.

## On Android

The Android app's launcher is this program: `cmake -S launcher` with the NDK toolchain builds `libsa_launcher.so` (the
SDL3 backend, `LAUNCHER_PHONE_SET`, the bundled font, `render/vulkan/renderer_vulkan.cpp` on the activity's
`ANativeWindow`, FreeType from sources), which `LauncherActivity` - an `SDLActivity` - loads; `SDL_main` is `launcherMain`,
which on Android sets the hooks and the phone's caps first (`launcher::android::install()`, `model/android_bridge.cpp`).
`python3 tools/android.py build` makes it with the app; `python3 tools/android.py launcher-check` makes only the library, to
prove it compiles and links without the game (no APK). The Java that remains is the shim `docs/ANDROID.md` "The launcher" lists:
file access that only Java has, the activity for the game, the device check's dialogs.

What the platform hooks are, as the shared code sees them (all in `launcher/model/` except the dialogs):

| Hook | The shared side | Android |
|---|---|---|
| `documents::Hooks` (`documents.h`) | `openable(path)`: a `content://` address becomes `/proc/self/fd/N`; `displayName`. `checkDisc` and the Setup card go through it, so a picked disc is read in place and `sa.ini`'s `iso=` is the address | `LauncherBridge.openFd` (`ContentResolver.openFileDescriptor`, detached) and `documentName` |
| `platform::sdl3::setDialogHook` | every `openFileDialog` / `openFolderDialog` of the screens | `LauncherBridge.pick`: a disc or a pack comes back as an address (the grant is kept); a mod's file or folder is copied into the cache first (size-capped) and comes back as a path |
| `pack::PackImporter` | the pack step of Setup and the Game pack card | the portable archive importer on the picked document's descriptor |
| `HandoverHooks` | Play | see "How Play starts the game" |
| `phone::DeviceHooks` (`phone_hooks.h`) | Settings > Device: the verdict, the GPU driver in use, buttons for the check's items, the driver chooser and the last problem; Setup's warning (`blocker`: the first failure's reason and fix) | `LauncherBridge.deviceSummary` ... `deviceAction`: the shared Java dialogs |

Without the hooks (every desktop run) each of these is a no-op: paths stay paths and Settings has no Device section.
`--self-test` checks the document hooks; `tools/pack_status_check.py` the importer and its streaming inflater. A pack
copied with `adb` into `Android/data/<app>/files/` is imported when the launcher starts.


## Languages

The Language tab (the globe in the title bar; on a phone, the Language button in Settings) picks the language of the launcher (the default follows the system's). English, Deutsch, Español, Français,
Português (Brasil) and Türkçe are built in, and Bahasa Indonesia, Italiano, Polski and Русский as betas (`@beta 1` in the file: the Language page marks them and
links the issue page for a correction; a text that is wrong is named there); the texts are `launcher/lang/<code>.lang` and `launcher/lang/README.md` says how to add
or fix a language (`tools/i18n.py extract|check|stats`; a file in `<data folder>/lang/` replaces a built-in one, `SA_LANG=<code>`
forces a language). The parser and file format are shared with the game's own menus (`src/util/langfile.h`; the game's texts are
`src/ui/lang/<code>.lang`, docs/SETTINGS.md "Menu language"); the game follows this tab's choice unless F2 > Interface > Menu language
says otherwise. A missing text shows in English. The launcher's fonts cover Latin, Cyrillic and Greek scripts; Chinese,
Japanese, Korean, Arabic, Hebrew and Indic scripts need font support that is not there yet. Messages the Python tools print (and the
mods boot log, which is meant for bug reports) stay in English.

## The Mods page

`tools/mods.py` installs into the folder the game reads (`SA_MODS_DIR`, else `mods_dir=` in `sa.ini`, else
`<data>/mods`) with the in-game installer's rules (`src/game/sa_modmgr.cpp`, `docs/MODS.md`): wrapper folders are
stripped, a `modloader/` folder holds one mod per sub folder, a pack whose sub folders each hold mod files becomes one mod
per part (`--one` keeps it together). Unpacking happens in `<mods>/.staging` first; zip entries with absolute paths,
`..`, drive letters or links are refused, with the same size limits as the game. `.7z` and `.rar` are unpacked on phones
and tablets by the launcher's own reader, on Windows, macOS and Linux with an unpacker that is already installed (`unar`, `7zz` /
`7z` / `7za`, `unrar`, `bsdtar`, `tar` on macOS / Windows; PATH plus `Program Files\7-Zip` and `WinRAR` on Windows;
`SA_MODS_EXTERNAL=0` turns it off), checked like a zip (entry count, sizes, unsafe names, links). With no unpacker, or none that can open the archive, the launcher's own
reader does it (`src/util/unarc.h`, docs/MODS.md "The built-in reader"), so an install with a `.7z` or `.rar` in it runs in the C++
installer (`launcher/model/mods_native.cpp`) on every system. The switches are written to `mods/modmanager.ini`, the
file the in-game manager (F5 > Mods) keeps; they apply at the next start or after R in the manager.

**Mods > Catalogue** (docs/MOD_PACKS.md, "The page"): a closed row per recipe in `launcher/data/mods/` and `launcher/data/mod_packs/`,
with **Get** or, once installed, its switch, and one for any other pack or PC game folder; a press, Enter or a dropped file opens one. Inside: the facts, *Details* (the parts and how much of each works,
credits), then download, choose, install. Install stays off without room on the disk. A part marked `choice` (RoSA in the big pack) has
a switch, on by default where the disk and the memory have room for it and it is not installed already; `SA_LAUNCHER_RAM_MB` and
`SA_MODS_FREE_BYTES` fake a small computer in a test. Pictures: `--screen mods:packs --demo mods` with `SA_LAUNCHER_PACKS_DEMO=closed|chosen|unknown|open|installed|result|error|progress`, and `:<recipe id>` after it for another card;
`GTASALauncher --modpacks-test [FILE...] [--downloads FOLDER]` prints how the recipes read and what a file is taken for
(`SA_MODS_DOWNLOADS` is the folder "Look in Downloads" looks in, for tests).

**Packs in the list.** On every width, in All mods, CLEO scripts and Conflicts, the mods of one install (`pack=` in their `mod.ini`, two
or more) are one row: the name, the version, "69 mods, 66 on, 3 off", the size, one chip and one switch. It is closed at first; a
press (or Tab and Enter) opens it, and what is open is kept in `launcher.ini` (`open_packs`). A search or a filter opens every pack
that has a hit, with only the parts that match; a pack closed by hand stays closed until the filter changes. Inside, the parts that
came from one folder of the pack stand under its name (*Bonus*: *HQ VC Fire*); the names are shortened on the screen only
(`src/core/mods/mod_pack.h`, the same in the game's menu). The mark is green while the parts that are on work (before the first start: when the
catalogue says so), a quiet "i" when one works in part, the amber triangle when one does not work or has its script access revoked, red only when
nothing in the pack works. Beside the list, a chosen pack shows its untested add-ons (a recipe's parts that are `leave_off` and `untested`,
with a yellow mark and a small switch each), the parts to look at and the parts that are off.
The switch turns the whole pack off (`mods.py disable A B ...`, one command); on again, the parts that were on come back: what was off
before, or left off by a recipe, is remembered in `<mods>/modpacks.ini` and is `left_off` in `mods.py list`.
`tools/launcher_mod_profiles_check.py` presses all of it.

The title bar's **Mods** tab opens a page of its own (not a side panel), the same on macOS, Windows and Linux:

- the two views, **My mods** and **Catalogue**, the search and the filter button as above; categories come from the mod's file
  names (`classifyFolder` in `src/core/mods/mod_meta.h`, kept for 30 s by `launcher/model/mod_category.*`; `category=` in a
  mod's `mod.ini` overrides it, docs/MODS.md "Categories");
- the list, in load order: one switch per mod, its mark, author, version, kind, size and the first sentences of its
  description; select a row for the card beside it: description, *Show the readme* (the installer's `readme_modbay.txt`, first
  6000 bytes), the reason when something is wrong, **Which one wins?** when a mod that is on replaces the same files (one switch for each
  such mod), **Settings** (the keys, docs/MODS.md "Changing a mod's keys"; *Allow* / *Revoke script access* on a
  mod with scripts, the `[allow]` line of `modmanager.ini`; folder, files, category and note) and *Remove* (asks twice; the mod moves to `mods-removed`). The marks show what the game found at its last start
  (docs/MODS.md "Does it work? The chip"). Read only here: the descriptions are written at install time and edited in the in-game
  Mod Bay (`launcher/model/mod_about.*`);
- the order by hand, for who wants it: with no filter and no search every row has a grip. Drag it, or reach it with Tab and press Enter,
  the arrow keys and Enter (Esc puts it back). A pack moves with all its mods. Not on the phone's layout, where *Which one wins?* does
  the job. Both write once, when you let go: `tools/mods.py order NAME...` puts the named mods in that order into the places they hold
  and gives every mod a priority of its own (10, 12, 14 ..., or 1, 2, 3 ... with more than 46 mods). Who wins is worked out in
  `launcher/model/mod_order.h`: only the two mods change sides; in a ring (A loses to B, B to C, and A shall win over C) A then wins
  over B too, and a message says so. Checks: `tools/mod_order_check.py`, `tools/launcher_mod_panel_check.py`;
- *Install files...*, *Install a folder...*, or drop any number of files on the window (one command installs them all);
  *Enable all* / *Disable all*; *Open mods folder* and *Open inbox folder* (put many zips there at once, then press
  *Install all*, or let the game unpack them at its next start);
- *Play* on the page and a line "N changes apply at the next start".

**Boot log.** Each time the launcher starts the game it writes `<build>/logs/mods/boot-YYYYMMDD-HHMMSS.log`: the date,
launcher and source version, the enabled mods in load order with their priorities, the mods that are off, the archives in
the inbox, then (when the game ends) its output lines about mods, scripts, faults and crashes from
`run/launcher_game.log` (repeated lines counted), its last 25 lines, the run time, the exit code and how it ended (a
crash report's name, "stopped from the launcher", ...). A run that was stopped after a minute is flagged as a possible
stall in mod loading. The newest 20 are kept. The page lists them, with *Copy* and *Export...*; the newest 5 are in the
Logs report zip (`mods-boot-logs/`). Home and user names are replaced by `~` and `<user>`. A screenshot of the page needs
no real mods folder: `--screen mods:log|cleo|conflicts|inbox|selected --demo mods`.


```sh
python3 tools/mods.py list | install PATH [--one] | enable NAME | disable NAME | remove NAME | where
```

## Update check

Once a day (and on "Check now" in Settings > Updates) the launcher asks GitHub for the list of releases: one plain `GET` of
`https://api.github.com/repos/<owner>/<repo>/releases?per_page=30`, a 4 second limit, started in the background after the window is up,
so it never delays the start or Play. The logic is shared C++ (`src/util/update_check.{h,cpp}`: semantic version compare, the
release JSON, the schedule, the banner rules) with tests on canned JSON (`python3 tools/update_check.py`); only the request itself
is the launcher's (it runs `curl`, which macOS, Windows 10+ and most Linux have; without it the check quietly does nothing).

- Newer than `VERSION` (and not a pre-release, unless "Include pre-releases" is on): Home shows a small pill,
  **Update vX.Y.Z**, at the right end of the line above the name. It takes no room of its own, so nothing on Home moves for it. A
  press opens the update panel below. **It stays until you have updated**: there is no "Not now" (a
  version dismissed in an old `update_check.json` is ignored); only Settings > Updates > Check for updates off silences it. With no
  connection (or a rate limit) it shows the last newer release saved in `update_check.json`, and it goes by itself once the installed
  version is that one or newer. It is on Home only; Play is never covered, moved or delayed.
  Where the launcher has no tools to run (the phone set) the press opens a small panel: the notes' "New in X.Y.Z:" sentence (else
  their first line), what the update means for the game pack, and **Get the update**, the release page in the browser
  (only `https://github.com/...` pages are opened). Settings > Updates shows the first lines of the notes.
- **Phone rule** (`Caps::apkUpdates`): the update is an APK, so the pill appears only when the notes' line `APK: X.Y.Z` names a
  version newer than the installed app (0.1.1 shipped the 0.1.0 APK: no line or no newer version shows nothing). With a game pack,
  the panel adds one line, and the pill's dot is amber when the pack has to be made again: "has to be made again (hours)" when the notes' `Pack interface:` id is not the pack's, "still works" when
  it is the same (and the notes' `Pack revision:`, if any, is not above the pack's); otherwise nothing is said. The pack's commit does not matter.
- **New in X.Y.Z**: on the first start after an update (not on a first install, not again for that version) Home shows one sentence
  from the file `NEWS` (next to `VERSION`: `X.Y.Z: sentence`; read from the source folder, else compiled into the Android app), in
  the place of the line under the name, until the next start. It works offline, on every platform whose build carries `NEWS` (iOS apps built without source: none yet).
  The state is `last_run` in `update_check.json`. The sentence is English, as the release notes are.
- Handled without a message: no network or a timeout (tried again after 6 hours), a rate limit (403 / 429), no release yet (404),
  drafts, pre-releases (ignored by default), an answer that is not the release JSON, a release with no readable version.
- Settings > Updates > "Check for updates" (default on) is `check_updates=` in `launcher.ini`; `SA_UPDATE_CHECK=0` also stops it
  (tests, CI). The owner and repository of the project are one constant (`update::kRepoOwner` / `kRepoName`);
  `SA_UPDATE_REPO=owner/repo` replaces them. [PRIVACY.md](PRIVACY.md) lists what is sent.
- The Android app runs the same check through the platform's HTTPS client (`phone::UpdateHooks`, `UpdateFetch.java`; docs/ANDROID.md,
  "Update check"); iOS has none yet (`Caps::ios` leaves it off; the same hook would add it). `--caps mobile --touch` shows the phone's
  banner on a computer (it uses curl there). An APK download and install is a later task; it would reuse `update_apply.h`.
  Screenshots: `--demo update | update-phone | update-pack | update-pack-keep | news | update-news`.

## Updating from GitHub

The project ships no game and no binaries of the game, so "update" means: **replace the source tree on this computer and
rebuild**. It is the desktop launcher's (it needs the tools that build); a phone is updated by installing a new APK.

**The panel.** A press on the pill opens a panel over Home: the full release notes (wrapped, capped at 6000
characters; "View on GitHub" has the rest), what exactly will happen, and the button. The button stays off while the game
runs, while this computer cannot build (the doctor's compiler check; the message says what is missing and the Build tools step
installs it), while the copy cannot be updated from here (below), and, when the release lists no checksum, until you tick
"Install without a checksum".

**Which way.** One of three, chosen by `update::chooseMethod` from facts read when the panel opens:

| The install | What Update does |
|---|---|
| a folder without `.git` (a release's source, a tarball, an earlier update) | the **tarball**: download, check, unpack, swap (below) |
| a git clone of this project (`origin` is the project's repository), no changes of yours, `git` installed | **git**: `git fetch origin tag vX.Y.Z` then `git merge --ff-only` (Latest main: `git pull --ff-only origin main`, on the `main` branch). No history is rewritten; nothing is swapped |
| a git clone with changes of yours, another `origin`, no `git`; a read-only folder; the app that carries its own source | **not offered**: the panel says why. A clone with local work is never overwritten; update it with git yourself. The app with its own source (`GTASALauncher.app`, `source/` next to the exe) is replaced by installing the app's new release. An AppImage is the exception, below |

**The tarball path** (`launcher/model/tasks_update_job.cpp` runs it; the rules are `src/util/update_apply.{h,cpp}`, tested
without a network by `tools/update_check.py` and end to end by `tools/update_job_check.py`):

1. *Download*: `https://api.github.com/repos/<owner>/<repo>/tarball/<tag>` with `curl`, https only, the repository pinned to
   `update::kRepoOwner` / `kRepoName`. Redirects are followed by hand and every hop is checked (`github.com`, `codeload.github.com`,
   `api.github.com`, `*.githubusercontent.com`; plain http and any other host are refused). A tag must be a plain name.
2. *Check*: SHA-256 of the download against the checksum the release lists (a `sha256:` line in the notes, or a `.sha256`
   asset: the format is in [RELEASING.md](RELEASING.md)). A mismatch is refused: the download is deleted and nothing changes.
   A release that lists none is installed only when you ticked "Install without a checksum".
3. *Unpack*: `tar -tzf` first. No absolute path, no `..`, one top folder, or the archive is refused. Then into a staging folder
   next to the install (`<install>.update`). The unpacked tree must look like this project (`VERSION`, `CMakeLists.txt`,
   `tools/build.py`, `launcher/CMakeLists.txt`, `start.sh`), carry the release's version, and hold no link that points outside it.
4. *Swap*: the old source entries are moved to `<install>.prev`, the new ones moved in, a journal written in `.prev`. Only
   source is swapped. **Never touched** (`update::protectedPath`): `build/`, `deps/`, `bundled/`, `python/`, `.git`, the launcher program itself
   (`GTASALauncher`, `.app`, `.exe`), `sa.ini`, `launcher.ini`, `mods/`, `logs/`, `crashes/`, `captures/`, `screenshots/`,
   `generated*/`, discs and packs and memory cards (`*.iso`, `*.sapack`, `mc0/`, `*.mcd` ...), signing keys, and
   `third_party/parallel-gs` (a git submodule that GitHub's tarballs omit: the copy from the first setup is kept, so a release that
   needs a newer one cannot be installed this way until the project bundles it). If anything fails half way, what was moved is moved
   back. If the launcher is closed or the power goes mid-swap, the journal says so and the next start puts the old source back.
5. *Hand-off*: the launcher cannot rebuild itself while it runs (Windows locks the exe), so it starts
   `tools/update_handoff.py` and closes. The helper waits for the launcher to end, runs `tools/build.py --launcher` (what
   `start.sh` does), and starts the new launcher. If that build **fails**, it puts `.prev` back, starts the old launcher and a
   note ("The new version didn't build, so the previous one was put back") is shown once. Home then offers **Update the build**
   as always: the game itself is rebuilt on the player's own say, with their disc.
6. *Afterwards*: `<install>.prev` stays. Settings > Updates names it and offers **Go back to the previous version** (press
   twice; the launcher restarts and rebuilds itself from the old source) and **Delete the old copy**. The next update replaces it.

**In an AppImage** the source that runs is the copy in `<data>/source`, so Update takes the tarball path on it. The new
launcher is built into that folder, and `AppRun` starts it instead of the image's own until a newer AppImage replaces the
source (`sync-source` writes `.sa-source-stamp` only then). An older AppImage never goes over a newer source. The compiler and
libraries are still the image's: a release that needs newer ones does not build, and the previous version comes back.
Check without an AppImage: `python3 tools/appimage_update_check.py`.

**What an update builds again.** Only what is different. The disc is converted again when the converter itself changed
(`pack_content.converter_id`: the recompiler's source, `game/sa`, the translation scripts; not comments, line endings, dates, paths or
scripts that only start programs) or the version has a fix in the converted code (`REVISION`, docs/ANDROID.md), and only the converted
files that came out different are replaced. Ninja goes by dates, and unpacking an update changes them all, so before a build
`tools/source_times.py` gives each source file whose content is the same its old time back and each changed one today's
(`build/source_times.json`). The first update from 0.1.1 has no such list: the released source's checksums
(`tools/released_sources.txt`) stand in for it; where those don't fit either (0.1.0, a changed source) everything is built once. Ninja also compiles a file again when its command changed, so what only our own sources need (an include folder, a definition) is
never given to the whole target `ps2EntryRunner` (`_sa_own` in `CMakeLists.txt`, `tools/generated_command_check.py`). Git clones and the AppImage (its own rule, `tools/sa_paths.py`) are left alone.

A staging folder or `.prev` is always a sibling of the install (the same drive, so the moves are renames), never inside it.
Cancel stops curl, tar or git and puts everything back.

**Channels.** Settings > Updates > "Updates from": **Releases** (default: published releases; "Include pre-releases" applies) or
**Latest main** (opt-in, for testers: the newest commit of `main`, no release needed. `GET /repos/<repo>/commits/main` with
`Accept: application/vnd.github.sha` answers the sha; the banner shows `main@abc1234`, the tarball is that exact commit, and since
there is no release there is no listed checksum, so the panel asks for "Install without a checksum"). `update_channel=releases|main`
in `launcher.ini`. Changing the channel asks again at once.

**The version stamp without git.** `VERSION` is the number. The commit shown beside it (title bar, bug reports, `SA_BUILD_COMMIT`
in the game) is `git describe` for a clone, else the commit an update wrote to `.sa-source-commit` in the tree, else the
`<owner>-<repo>-<sha>` folder name of a tarball unpacked by hand (`CMakeLists.txt`, "SA_BUILD_COMMIT"). So both ways work.

**Tests.** `python3 tools/update_check.py`: SHA-256 vectors, the hash line formats, URL and redirect rules, tar entry checks,
the protected list, the swap and its rollback on temp folders, the git-or-tarball choice, and the hand-off helper (rollback, a
failing build, a launcher that never closes). `python3 tools/update_job_check.py`: the real work (curl, tar, git, the swap) against
a loopback server that plays GitHub (`SA_UPDATE_API=http://127.0.0.1:PORT`, accepted for loopback only; used by tests, never set
by the launcher): a good update, hash from the notes and from an asset, mismatch, no hash, unsafe archives, redirects to other
hosts, a 404 and a rate limit, no compiler, Latest main, and a git fast-forward on a local repository. Screenshots of the panel:
`--screenshot F.png --screen home --demo updatepanel` (also `updatepanel-nohash`, `updatepanel-blocked`).

## Settings and profiles

**Interface size** (the top of Settings; 70 to 150 percent) makes the whole launcher smaller or larger at once. It is
saved as `ui_size` in `launcher.ini`. Touch targets stay finger sized at every step, and a window too small for the chosen
step gets the largest one that fits. `--ui-size N` sets it for a screenshot run.

The launcher's Settings sheet has a **Profiles** section: save the current settings (the game's `sa.ini`, the touch layout, the
launcher's options) as a named profile, use one, make one the default, export it as one file, import files, delete, restore the
newest backup. `launcher.ini` keeps every line it does not know when it is rewritten. A backup of the settings is made before a
newer launcher migrates them. Details and file formats: [SETTINGS.md](SETTINGS.md), "Profiles and updates".

## The data home

Everything of yours lives in one folder per user, apart from the program (`tools/sa_paths.py`; the game and the launcher
use the same rules, `src/util/sa_home.h`):

| | |
|---|---|
| macOS | `~/Library/Application Support/GTASARecompiled` |
| Windows | `%LOCALAPPDATA%\GTASARecompiled` |
| Linux | `$XDG_DATA_HOME/gta-sa-recompiled` (`~/.local/share/gta-sa-recompiled`) |

It holds the built game (`sa` / `sa.exe`, with `sa.ini`, `launcher.ini`, `logs/`, `crashes/`, `captures/`,
`screenshots/`), the CMake trees and the disc's extracted executable and overlays, `generated-sa/` (the recompiled
code), `data/` (the memory cards `mc0/` `mc1/`, `mods/`, `backups/`, `recordings/`, `cache/`), `android/` (the phone's
app and pack), `disc/` (only if you asked for a copy of your disc) and `source/` (the source the packaged app carries).
`sa-home.json` marks it; the game started from there finds it by itself.

Which folder: `SA_HOME`; else the place chosen in Settings (kept in `location.txt` in the default place); else the
default place once it is set up; else, in a source folder set up before the data home (a `build/` with a game, `sa.ini`
or CMake tree, or `.sa-build-dir`) and in any git clone used by hand, `build/` as before - nothing moves until you say
so; else the default place. `SA_BUILD_DIR` and `SA_DATA_DIR` still override the build folder and the data folder alone,
and `SA_HOME_LEGACY=1` makes the game use the old layout whatever else says.

"Move my data to the data home" (Settings, or `python3 tools/sa_paths.py migrate [--dry-run]`) COPIES `sa.ini`,
`launcher.ini`, the trainer's settings, logs, crashes, captures, screenshots, the built game, the recompiled code, the
game's data folder (saves, mods, backups) and a phone pack into it. It shows the size and the free space first and refuses
when the drive is too full or the target is inside a git work tree; files already there are kept; nothing is deleted or
moved - the old folders stay as they were, to remove yourself once the game runs from the data home. The disc is never
copied by it: it stays where it is, remembered by path.

Game files inside the source folder (an `.iso`, `SLUS_209.46`, `generated*/` - all kept out of git by `.gitignore`) are
named by the Folder check (`tools/sa_paths.py repo-check`): their place is the data home.

## A self-contained launcher

`python3 tools/build.py --launcher --bundle-source` puts the source (the git-tracked files, nothing ignored: no disc, no
generated code, no build output; not `examples/` or `tests/`) into `GTASALauncher.app/Contents/Resources/source`
(Windows / Linux: `build/launcher-dist/` with the exe and `source/` next to it, to zip). That app needs no clone: at its
first start it copies the source to `<data home>/source` and runs the tools there; the packaging guard checks the copy
too (no disc image, executable, generated code or card may be in it). About 32 MB.

What still has to be on the computer, because the game is compiled there from your disc (it can't be shipped):

| | |
|---|---|
| macOS | Apple's Command Line Tools (compiler, git, Python 3): the launcher opens Apple's installer (`xcode-select --install`). CMake and Ninja are downloaded by the build when missing; the shader compilers are built once |
| Windows | nothing: the release zip carries Python (`python\` next to the exe, python.org's build: `tools/bundle_python.py`), and from a clone or source zip `start-windows.bat` downloads the same into `python\` when the computer has no Python 3.8+ (`tools/get_python.cmd`). No git: the libraries come as GitHub tarballs (`tools/deps.py`). The compiler (llvm-mingw) and CMake / Ninja are downloaded by the first build (about 1 GB); the build folder must be short (the 260-character path limit: the build stops before downloading if it is too deep) |
| Windows | Python 3, which the release's Windows zip carries as `python/` (python.org's embeddable one; the launcher uses it before an installed one); the compiler (llvm-mingw) and CMake / Ninja are downloaded by the first build (about 1 GB); the build folder must be short (the 260-character path limit: the build stops before downloading if it is too deep) |
| Linux | the distribution's packages (compiler, CMake, Ninja, SDL's libraries): "Install packages" asks for your password (`build.py --install-deps`) |
| Android pack | JDK 17+ and the Android SDK command-line tools (or Android Studio); the launcher installs the NDK, CMake and platform with `sdkmanager` |

The Linux row has a way out: the **AppImage** ([LINUX.md](LINUX.md) "AppImage", `tools/package_appimage.py`) carries the
compiler, the sysroot, CMake, Ninja, Python, the source and the libraries' sources, so nothing is installed or downloaded (the
Steam Deck has no compiler and a read-only system). AppRun copies its source into `<data home>/source` (only files that
changed, with today's date, so an update rebuilds just them: `SA_SYNC_INCREMENTAL=1` in `tools/sa_paths.py sync-source`), puts
a link `<data home>/appimage-tools` to its tool folder (the build trees record that link, never the folder the image was
mounted or unpacked in) and runs the launcher or, for RecompLauncher, `prepare` / `play`. `tools/toolchain.py` takes the
bundled tools when `SA_BUNDLED_TOOLS` names that link.

The first build downloads the libraries the game uses (SDL3, Dear ImGui, zlib, FFmpeg) unless the source carries them
(`tools/deps.py`). A phone can't prepare anything itself: there is no compiler for the game on it, so "Prepare on this
phone" is not offered.

## Nothing from the game is packaged

The launcher is this project's own code. It builds the game from your disc on your computer and never carries anything
from it: no disc image, no `SLUS_209.46` or other disc file, no code recompiled from it, no saves. `model/release.h`
states that rule for a path (disc images and the disc's file types, `generated*/`, card folders, the built game);
`launcher/cmake/check_bundle.cmake` runs after every link and stops the build if the app bundle holds anything it matches, and
`--self-test` checks both the rule and the bundle. Screenshots of the game, generated code, the ISO and the ELF are also
kept out of git by `.gitignore`.

## Command line

These print into the terminal; the window never opens (except for no argument).

| Command | What it does |
|---|---|
| `GTASALauncher --self-test [--iso X]` | the launcher's own checks: repository, Python, the scripts it runs, `doctor.py --json`, the disc check (and your disc with `--iso`), the packaging guard, the Metal renderer and fonts offscreen. Exit code 0 when all pass |
| `GTASALauncher --check` | `tools/doctor.py`'s report |
| `GTASALauncher --prepare [--iso X] [--android] [--phone] [--dry-run]` | `tools/prepare.py`, the one button: data home, disc check, build tools (installed where the system allows), recompile, build; `--android` also the phone's game pack; `--phone` installs app + pack on the connected phone (`--dry-run`: prints the adb commands only). `--build` is the same |
| `GTASALauncher --clean-build DIR [--dry-run]` | what "Delete build files" would delete (or deletes) in the build folder DIR, as JSON: see "Delete build files" |
| `GTASALauncher --home` | where everything is and why (`tools/sa_paths.py`; another game's launcher: `tools/data_dir.py`) |
| `GTASALauncher --migrate [--dry-run]` | copy the data of a clone set up before the data home into it |
| `GTASALauncher --phone` | `tools/phone.py status`: Android tools, APK and pack (interface ids), phones |
| `GTASALauncher --compress-disc ISO --to FILE.chd` | a smaller copy of a disc image, compared with it sector for sector ("A smaller disc image") |
| `GTASALauncher --play [--iso X] [--stop-after S]` | starts the game and waits for it |
| `GTASALauncher --screenshot F.png [--screen S] [--demo D] [--theme light\|dark]` | renders the window offscreen into a PNG (docs, tests; screens: `setup:disc`, `home`, `task`, `sheet:mods`, `sheet:saves`, `sheet:settings`, `sheet:logs, mods[:cleo|conflicts|inbox|log]`, `sheet:mobile`, `sheet:multiplayer`, `dialog:report`, `dialog:crashed`, `dialog:shrink`, `gallery`...) |
| `GTASALauncher --native-mods ...` | the Mods page without Python (`SA_LAUNCHER_NATIVE_MODS=1` too): see "Capabilities" |
| `GTASALauncher --mobile-fixture F.json` / `--mobile-flow F.json` | the Mobile page's answers from a file (a screenshot) / the guided flow and both platforms' steps worked out as JSON: see "Mobile"; `--state` and `--fake-task SCRIPT [--fake-kind K]` (a screenshot run) say where the window is and show a page coming back from a task |
| `GTASALauncher --caps mobile ...` | any of the above with the phone's feature set (`desktop` by default; `SA_LAUNCHER_CAPS` too): see "Capabilities" |
| `GTASALauncher --touch ...` | the mouse is a finger and the layout is the phone's (`SA_LAUNCHER_TOUCH=1` too), with `--safe-area T,R,B,L`, `--viewport WxH`, `--keyboard-height N` (dp), and in a screenshot `--touch-script "d:X,Y@T;m:X,Y@T;u:X,Y@T"` (`t:TEXT@T` types into the focused field, `k:VK@T` presses one key by its Windows number; a held row or finger is photographed with `--frames N`, not `--wait`): see "Touch" |
| `GTASALauncher --screenshot F.png --hits FILE ...` | with the picture, every widget of that frame that takes a click: `path<TAB>label<TAB>x y w h<TAB>on` in dp, so a test finds a button by its label (`tools/launcher_hits.py`); in a screenshot run Export... / Import... of the Mods page take `SA_LAUNCHER_PICK_FILE` instead of opening a file panel |
| `GTASALauncher --hidden --quit-after S` | the real frame loop, never shown; prints the frames drawn and the CPU used |

(`GTASALauncher.app/Contents/MacOS/GTASALauncher` is the binary inside the app.)

## Status

- The launcher has been run on macOS, Windows, Linux, Android, iPhone and iPad; the Mac has had the most testing.
- Automated: `--self-test` and offscreen screenshots of every screen on a Mac; compile and link checks for the phones
  (`tools/android.py launcher-check`, `tools/ios_launcher_check.py`).
- The launcher's build uses the profile in the source. Training an own one is for developers (`tools/build.py --opt pgo --train`).
- Packaging: `--bundle-source` makes an app that needs no clone (macOS checked: a copy moved elsewhere passes
  `--self-test` with its source in a scratch data home); `tools/package_mac.py` makes the .dmg (signed with a Developer ID when one is given, ad hoc otherwise; notarization is
  written but has not been run); no self-update from the phone set (an APK update is a later task, see "Update check"). Dropping a disc onto the Dock icon is not supported (the window takes
  drops; the app declares no document types). Windows / Linux packages are a
  zip of `build/launcher-dist/` (`docs/RELEASING.md`).

## Credits

The launcher is adapted from the native launcher of **gta-vcs-recomp** by gothamor (its design by uppies), as extended
in GTA Stories Recompiled; both are GPL-3.0, as this repository is (`THIRD_PARTY_NOTICES.md`). This version is modified:
San Andreas' flow and tools, the Mods / Saves / Logs sheets, the disc and packaging checks, the palette, Home's scene and
the icon are new.

# Settings menu (F2)

The game's settings live here and nowhere else (the desktop launcher has no page for them). They are kept in `sa.ini`:
the data home's when there is one (`docs/LAUNCHER.md` "The data home"; `SA_HOME`, or a `sa-home.json` next to the game),
else next to the game; `SA_SETTINGS_INI` names another file. Out of the box every setting has its default below; the
launcher only builds the optimised (ThinLTO) game and passes nothing that changes a setting or turns the run log off.

A keyboard and mouse panel on the left of the screen, in the same style as the F5 trainer. The game keeps running and drawing behind it; while the panel is open it takes the keyboard and the mouse (the game gets no input), and the cursor is free for clicking.

| Input | Does |
|---|---|
| F2 (the menu key) | open / close |
| Up / Down | move the highlight (wraps; holding repeats), PageUp / PageDown jump a page |
| Enter | open a page, flip a switch, step a choice to its next value, press a button (Apply, Reset), start binding a key |
| Left / Right | change the highlighted value; on a key binding with two slots, pick the slot |
| Backspace | back one level; from the page list it closes the menu. Esc closes it from anywhere |
| Delete | clear the highlighted key binding (optional bindings only) |
| Mouse | hovering highlights; a click on a highlighted action, page or key binding does what Enter does; a choice or number changes only from its left / right arrow buttons, a switch only from the switch; right click goes back (or clears a key binding); the wheel or a drag scrolls; the header's back / X buttons (or anywhere on the title bar) go back / close |
| Touch | a drag scrolls (never changes anything); a tap selects a row; the row's arrows / switch change it; a page opens with one tap; an action runs on a second tap or its Go button; the header has back and X. Bigger rows on a phone or tablet (*Interface > Menus > Touch-friendly menus*; docs/CONTROLS.md "Touch in the menus") |
| Gamepad | D-pad, A (Enter), B (back), Start (close), LB / RB (page up / down) |

The page list ends with a *Session* group (not settings: nothing in sa.ini): **Edit layout** (phones and tablets only: the touch controls' layout editor, also a row of *Controls > Touch layout*; a computer finds it in *Controls > Touch layout*) and **Exit to launcher** / **Quit the game** (asks for a second Enter or tap; docs/CONTROLS.md "Leaving a screen"). The first level lists the nine categories (below); the second shows the category's settings, in sub-categories. The help block under the rows says what the highlighted setting does and why it is locked when it is. A row marked `*` applies the next time the game starts. Every change shows a short popup at the right edge, the same popups the trainer uses.

## Categories (the menu's pages, 2026-11-30)

The first level of F2 is nine fixed categories, most used first. Inside a category the settings are in sub-categories; when a category
has more than one, its sub-categories are folded rows (Enter, a tap or Right opens one, Left closes it; all start closed),
and rare, technical or testing settings sit in a folded **Advanced** row that starts closed. Every setting is in exactly one place.
This changes where a setting is listed and what the row is called, nothing else: keys, `sa.ini` names, defaults, ranges and what a
setting does are as before, so a saved `sa.ini` loads the same. *Reset this page to defaults* restores every setting of the category,
folded ones too (it asks for a second press).

| Category | Sub-categories (Advanced holds the rare rows) |
|---|---|
| Display | Window (screen mode, picture shape, HUD position, show HUD, when unfocused), Frame rate (V-sync, game frame rate, FPS counter), Upscaling, Frame generation |
| Graphics | Look, Effects (motion blur, heat haze, glow, film grain), Quality (render scale, edge smoothing, texture detail, Mac colour), Filters (CRT filter and its strength), Draw distance (with model memory), Lights, Performance, Advanced (video card, model memory growth) |
| Audio | Volume, cutscene volume, speaker layout |
| Controls | Movement keys, Action keys, Vehicle keys, Turn signal keys, Mouse, Gyro aiming (mode, sensitivity, invert), Gamepad (layout, controller mode, co-op, button prompts), Players (which controller), Pad buttons, Pad shoulders and D-pad, Touch, Touch camera, Touch layout, Menu keys, Tool keys |
| Gameplay | Population, Aiming, Vehicles, Advanced (the trainer's frozen weather / clock) |
| Interface | Menus (size, layout, help panel, touch-friendly menus, trainer beep), Advanced (bottom sheet, tuning categories, old settings layout) |
| Language | Game language |
| Profiles | Profiles (select, load, save, new, default), Advanced (delete, export, import, restore backup) |
| System | Start-up, Memory and limits (game memory, pool limits), Recording, Advanced (recording split and encoder, capacity in use, bug capture, reports, debug, restore every default, environment overrides) |

Where the old pages went: Image is Graphics (its Upscaling rows are Display > Upscaling); Sound is Audio (the trainer beep is
Interface); Game is split between Gameplay (population, vehicle features), System (launch options, limits, capacity) and Language;
Keyboard & mouse and Controllers and Touch controls are Controls (the aiming rows are Gameplay > Aiming); Recording and Expert and
Overrides are System. Other documents still name the old pages (`Game > Limits`, `Image > Distance`, `Expert > Reports`): this table
and the old -> new list in docs/UX_MENUS.md say where they are now. The control channel's `menu <page>` takes either name.
The menu has no search: it has no text entry that works on a keyboard, a pad and a touch screen alike; the fixed categories and the
folded sub-categories keep every page short instead.

## Menu size (Interface > Menus)

`ui.scale` in sa.ini: 50, 60, 70, 80, 90, **100** (default), 110, 125, 150, 175, 200, 250 or 300 %. It sizes the text of every
overlay menu (this menu, the trainer, the Mod Bay, the keyboard map, the report page and the popups) and changes at once.
Change it here, in F5 > Settings > *Menu size*, with the **A-** and **A+** buttons in a menu's header (mouse or touch), or with
**L3 / R3** on a pad while a menu is open (in the Mod Bay: the R3 list).

100 % follows the screen: on a phone or tablet a line of menu text is about 2.25 mm tall (more on a big tablet, 1/60 of its
height); on a computer it is 1/58 of the window's height, at least 15 points. The menus always keep room for a few rows, and
on a phone they stay inside the safe area (notch, rounded corners). Touch targets do not shrink with the text. A value that
is not in the list counts as 100 %.

The text is Inter (SIL Open Font License, THIRD_PARTY_NOTICES.md), drawn at the screen's own pixels at every size.
`python3 tools/ui_theme_check.py` checks the size rule on the desktop. For tests, `SA_UI_SCALE` sets the setting,
`SA_UI_DPI` (UI coordinates per inch), `SA_UI_TOUCH=1` and `SA_UI_INSETS=l,t,r,b` stand in for a phone's screen.
`SA_UI_DPI` counts the window's own UI coordinates: a 390x844 window on a Mac is in points, so a phone is about
160 there (`SA_UI_DPI=420` with it makes a screen under an inch wide); 400-450 is for a window sized in a phone's pixels
(1080x2400).

## Menu layout and the bottom sheet (Interface > Menus)

*Menu rows* (`ui.menu_fit`, `SA_MENU_FIT`): **Compact** (2, default) has short rows and little padding; **Roomy** (1) has tall
rows. Both make a menu as wide as its rows, with a two-line help. `ui.menu_sheet` (`SA_MENU_SHEET`, default on): on a touch
screen held upright the menus are a bottom sheet under the game picture.
docs/UX_MENUS.md has the layouts and the key map.

## Trainer menu (Interface > Menus)

`ui.trainer_menu` (default on, `SA_TRAINER_MENU=0`): off, the player cannot open the trainer menu (F5 or its rebound key, Insert, the pad chord, the
touch button), so neither its Mods, CLEO and Tools pages: mods and CLEO scripts are managed from the launcher. F2 and everything else keeps working.
A pad's chord (Select + Start) opens F2 instead, so a pad can still switch it back on. It takes effect at once, in both directions, and closes an open menu. No-clip and the free camera end; other cheats stay on (docs/TRAINER.md).

## Achievement pop-ups (F2 > Achievements > Account, F5 > Achievements > Account)

`ui.achievement_popups` (default on, `SA_ACH_POPUPS=0`) and `audio.achievement_sound` (default on, `SA_ACH_SOUND=0`): the cards of
docs/UX_MENUS.md "Achievement pop-ups" and their sound. The two switches are on the Achievements page (F2 first page, F5 tab), Account chip; the keys are saved in sa.ini. The page itself: docs/ACHIEVEMENTS.md "The page and the in-game sign-in".

## Help panel (Interface > Menus)

`ui.help_panel` (default off since 2026-11-29, `SA_UI_HELP_PANEL=1`; docs/UX_MENUS.md: one place for the help): a card beside the settings menu and the trainer's ABOUT panel that names the highlighted row in full and
explains it in more words (the value now, the default and the range for a setting; the settings a page holds for a page).
It sits right of the menu when the window is wide enough, below it on a narrow window, and is left out when there is no
room; the one-line help under the rows is always there, for every row of the settings and of the trainer. A text that does
not fit its place is cut with an ellipsis, and the card shows the whole name.
`python3 tools/ui_audit.py` (hidden runs, several window sizes and Menu sizes) checks that no text is cut and that every row
has a help text.

## Look (Graphics > Look)

`Look` is the first row of F2 > Graphics, and the same choice is in the launcher under *Settings > Look* (there it applies at the
next start). It sets the effects and the detail of the picture in one step:

- **PS2**: the console's screen effects and distances.
- **PC-like**: no screen effects, sharper textures, a longer view. It is not a copy of the PC version (that one has a heat haze
  too, and its own colours).
- **My own**: your values. The row shows it by itself as soon as a setting below differs from both looks; choosing it brings your
  last own values back.

| Setting | PS2 | PC-like | First install (computer / phone) |
|---|---|---|---|
| Motion blur | PS2 (as the game) | Off | Off |
| Heat haze | On | Off | On |
| Glow | On | Off | On |
| Film grain | On | Off | On |
| Texture detail | Bilinear | at least Anisotropic 8x (phones 2x) | Anisotropic 8x / Bilinear |
| Edge smoothing (MSAA) | Off | at least 4x with a separate graphics card, else as you have it | Off |
| Detail distance | 100% | at least 125% | 125% / 100% |
| View distance | 100% | at least 125% | 125% / 100% |
| Foliage distance | 100% | as you have it | 100% |
| Light distance | 100% | at least 300% | 300% |
| Distant lights | Off | as you have them | Off |

"At least": a higher value of your own stays. **Not part of a look**: picture shape, HUD, resolution and upscaling, frame rate,
V-sync, Mac colour, sound, controls, camera, traffic. So PS2 in a wide window keeps the wide picture. Model memory, the number
of distant lights and the car features of mods (lights, indicators) are left out too: the first is a memory budget, the second only
matters with Distant lights on, and the third changes cars, not the picture.

The switch writes the ordinary settings, there is nothing behind them: every row shows what is in force. Your own values are kept in
`sa.ini` as `look.own` (and `look.card`: whether the last choice was made for a separate graphics card). A setting an environment
variable holds for this run is neither changed nor judged. Updating changes no look: an existing `sa.ini` shows the look it
matches, else My own. Two things do change the picture when you update to 0.1.2: **Distant lights** are now off unless you switch
them on (Graphics > Lights), and above 1x render scale the picture is sharper, because the PS2's colour layer now sits in place. A new install starts with the values of the last column, which is My own; that start is one constant
(`kDefaultLook`, `src/settings/look.h`). A Performance button (Graphics > Performance) pressed later may change distances and texture
detail: the last press wins and the row then shows My own. The first start on a phone, which picks a Performance level by itself,
leaves a look that was already chosen in the launcher alone.

The table and the rules are one file for the game and the launcher (`src/settings/look.cpp`). `python3 tools/look_check.py
[--exe build/sa]` checks them. Control channel: `setting graphics.look 0|1|2` (My own, PS2, PC-like).

The two older preset buttons (Original (PS2) look, Balanced look) are gone from the menu. `setting presets.authentic` and `setting
presets.balanced` still do what they did: picture shape, HUD position, render scale, edge smoothing, texture detail and V-sync.

## Mac colour (Graphics > Quality)

`Mac colour` (macOS only, default **Vivid**): the console's picture goes to the screen either as it is (Vivid, no colour space on the layer, what the PCSX2 emulator does) or tagged sRGB and converted to the screen's profile. On a wide-gamut screen (every current MacBook Pro / Air, Studio Display) Vivid shows the original's colours richer: the same teal sky or orange wall is about 15 % less saturated and slightly bluer when converted from sRGB. Choose sRGB for colours that are correct for an sRGB monitor. Switch: `SA_DISPLAY_COLOUR=0|1` (0 = sRGB, the earlier behaviour). Other platforms are not affected.

## First-install defaults

A new install starts with `Picture shape` Match window, `HUD` Screen edges, `Realistic spawning` off and free aim (`Auto lock-on` Off; On on Android and iOS). On a computer (Windows, macOS, Linux) it also starts with `Game frame rate` Match display with V-sync on (the monitor's refresh rate; it was Unlimited before 0.1.3, and a player who picked Unlimited keeps it), `Render scale` chosen for the screen (below), `Texture detail` anisotropic 8x, `Detail distance` and `View distance` 125 %, `Game memory` 256 MB on a computer with 8 GB of RAM or more (else 128 MB, which is also what phones and tablets start with; System > Memory and limits; 256 MB gives the heap ~247 MB and Model memory up to +160 MB, 128 MB ~119 MB and +80 MB; the memory is used only when the game fills it), `Raise model memory when needed` on (Model memory stays +24 MB) and `Skip splash videos` on. Edge smoothing, motion blur and the frame counter stay off. A phone or tablet differs only in the graphics set: 1x, bilinear, 100 % distances, V-sync as before, `Game frame rate` 60 fps (not Match display: heat), splash videos skipped on Android only.

GTA Stories starts the same way since 2026-12-22: Match window, HUD at the screen edges, the display's frame rate (`display.fps` -1, up to 240) with V-sync on, anisotropic 8x and the `Render scale` of the table below, one row down (its picture costs the graphics chip about twice as much: an M5 Pro ran Liberty City at about 100 fps at 2x, 55 at 3x and 35 at 4x in a hidden window), on a computer, even frame pacing off. A phone or tablet gets its level's values at the first start (Battery 30 fps, 1x; Balanced 30 fps, 2x, anisotropic 2x; High 60 fps, 2x, anisotropic 4x). Until then: 4:3, 1x, bilinear, 60 fps with even pacing on. A settings file holds only what the player changed, so players who changed nothing get the new values; what is in the file stays, and a file with the Authentic preset's timing keeps the whole PS2 picture. `defaults.first_pick` in the file: the pick was made (`src/core/display/first_start.h`).

The first window (when not full screen) is three quarters of the screen's width, 16:10, in all games; a file that still says the old 640x448 gets it too.

The first start of a new install on a computer chooses the `Render scale` from the graphics chip and from the window's or its screen's pixels, whichever has more (`startScale`, `src/core/display/gpu_pick.cpp`; one `[profile] first start on ...` line in the log): a 2x picture stretched over a big window looks blurred.

| Graphics chip | Render scale |
|---|---|
| A card with 10 GB of its own memory or more | Match window up to 4096x2400, 4x above it |
| A card with 6 GB or more, Apple M Pro / Max / Ultra | Match window up to 2560x1600, 4x above it |
| A card with 2 GB or more, another Apple M | Match window up to 1920x1200, 3x above it |
| A chip in the processor, a Steam Deck, an unknown name | 2x |

It is chosen once and saved like a choice of the player's. A player with an sa.ini keeps theirs, and so do phones and tablets (their own profile pick). Hidden test runs keep 2x (`SA_START_SCALE=1`: choose there too).

A player who already has an sa.ini keeps what the game did before: the first start with an existing file that is older than the current `defaults.version` (3) writes the old values for the settings that were never chosen, and the version line itself (the decision is made once per run, so reloading the settings after a profile load neither hands the old values back over a value changed in the menu nor loses them before the first save). The old values are 4:3, Keep 4:3, realistic spawning on and Auto lock-on (file without a version line), and 30 fps, Game memory 64 MB, 1x, bilinear, 100 % distances, splash videos shown and, on Windows and Linux, V-sync off (file without a version line or with `defaults.version=2`). A sa.ini that exists but is completely empty, or holds only the disc's `iso=` line, counts as a new install: nothing in it shows that an older version made it. Whatever writes a first setting into such a file by hand (the launcher's game language and Renderer choices) writes `defaults.version` with it (`profiles::needsDefaultsMark`), so the choice does not turn the install into an old one. Choosing a value in the menu works as before; the Original preset sets the console's own values (4:3, Keep 4:3, 1x, MSAA off, bilinear, V-sync at the platform default), the Balanced preset its own list, a page reset the current defaults.

## Aspect ratio and the HUD

`Aspect ratio` picks the picture's shape: 4:3 is the original; 16:10, 16:9, 21:9, 32:9 add to the sides; 5:4, 1:1 and 3:4 add above and below. **Match window** follows the window's shape while it is resized, moved to another monitor or switched to full screen (between 3:4 and 32:9).

The 3D view widens with the picture: wider than 4:3 it keeps the 4:3 view's height and shows more to the sides, narrower it keeps the width and shows more above and below, so cars and people keep their shape at every aspect ratio. The game's own widescreen switch (its menu setting) only matters at 4:3, where it gives its squeezed 16:9 view as on the PS2. `SA_HORPLUS=0` (control command `horplus 0`): the game's 4:3 view stretched to the picture, as before.

`HUD` decides what the HUD, text and menus do in a picture wider than 4:3: Keep 4:3 (in the middle), Screen edges (each element goes to the screen edge or corner it is near: the radar bottom left, money and clock top right ...; menus stay centred) or Stretch. At 4:3 there is nothing to move, so the row is greyed; choose Match window (or a widescreen ratio) first. A window that is almost 4:3 shows almost no difference. `Corners at the picture's edges` (Display > HUD, default **On**): the corner you choose for the minimap or another block (`Minimap position`, `Weapon position`, `Health bars position`, `Clock position`, `Money position`, `Wanted level position`) is a corner of the whole picture (the safe area on a phone is respected), also while `HUD` is Keep 4:3 and the picture is wider (or narrower) than 4:3: a bottom right minimap sits in the real bottom right corner of a 16:9 or 21:9 window instead of in the corner of the 4:3 area in the middle. Blocks left on `From the layout` stay where the HUD mode puts them; at 4:3 nothing changes; with HUD Screen edges or Stretch the corners were at the picture's edges already. Off: a chosen corner is a corner of the 4:3 area while HUD is Keep 4:3, as before. Switch: `SA_HUD_CORNER_EDGES=0|1` for a run; the control command `hud corneredges [0|1]` sets it live.

`Tutorial text position` and `Stats box position` (Display > HUD, `display.hud_help` / `display.hud_stats`, `SA_HUD_HELP_POS` / `SA_HUD_STATS_POS`, default **From the layout**): the corner, or the top centre, for the game's help box ("Press ... to ...") and for the stats box (Respect, Stamina, ...). The symbols of buttons in a help text move with it. Both keep clear of the minimap, the other HUD blocks and the touch controls, so on a phone `Top left` can be a little below the minimap. Subtitles, and with them the instructions of the driving, flight, boat and bike schools, stay at the bottom. `Reset` puts both back too.

In the two-player mode player 2's weapon icon, ammo and health / armour bars stay under player 1's in the top-right corner (all aspect ratios and HUD modes).

The pause menu, loading screens and other pictures without 3D are shown at 4:3 inside the window; the game's own menu switches at once (after three frames of it), so the black box with a line of text the game draws for a frame or two while a teleport or a door loads the scene stays at the game's shape instead of snapping to 4:3 and back (`PS2X_HW_MENU_FRAMES=1`: the switch at the first menu frame, as before).

Above 1x (`Resolution`) the screen effects that copy the picture (the colour grade, the copy into the shown buffer) cover the whole picture up to its top and left edges; before, every copy left the first pixels of the top row and the left column unwritten, which showed as a thin grey or flickering line along the top and the left edge (`PS2X_HW_RT_SNAP=0`: as before). The game's own full-screen fills (fades to black, the cinematic bars) reach the top and left edge at every Render scale too: a fill whose left or top edge lies within one console pixel of the picture's edge is extended to the real edge (before, a strip of about 2 window pixels at 1080p, 4 at 4K showed the 3D picture beside the bars; text, icons and every other 2D draw are untouched; `PS2X_HW_2D_SNAP=0`: as before). The bottom and right edges are clean too when the picture is drawn smaller than the window and enlarged to it: before, the last half line of the picture was mixed with what lies below it in the frame buffer (black, or an older picture), a dark or flickering line along the bottom (`PS2X_HW_SHOW_CLAMP=0`: as before). The colour grade reaches the last column and row as well; before, it missed the right edge at 2x in 16:9 (`SA_GRADE_EDGE=0`: as before).

`Render scale` also has **0.75x** and **0.5x** (`display.scale` 75 / 50, `PS2X_HW_SCALE=75|50`), for a weak graphics chip: the 3D picture, with the HUD and text that are drawn into it, is drawn at 480x336 or 320x224 (widened with the picture shape like the other scales) and enlarged to the window (bilinear, or the Upscaler). Measured on an Apple M5 Pro in a 1920x1080 window, no mods, quick build: GPU time per frame about 10 ms at 1x, 4.5-5 ms at 0.75x, 1.7-2.5 ms at 0.5x; the game's own processor time (`game_ms` 3-7 ms) did not change beyond the noise of a shared machine, so **a weak processor gains nothing**, only a weak graphics chip does. The picture is soft and the HUD digits and menu text are readable but blocky at 0.5x; 0.75x is the milder step. Not measured on a phone.

## Second screen (Display, only with a second display)

`display.second_screen` (`SA_SECOND_SCREEN_MODE`): 0 Auto (menus and the HUD, on a handheld's own second screen; a TV or a
monitor is left alone), 1 Off, 2 Menus, 3 Menus and HUD (2 and 3 on any second display). Android with Vulkan. The row is hidden without a
second display. `SA_SECOND_SCREEN=WxH[@dpi]` pretends there is one (tests). docs/ANDROID.md "A second screen".

## Motion blur (Graphics > Effects)

`Motion blur` (default **Off**): the original game blends the previous picture over each new one, which smears the picture when you drive fast or turn the camera quickly. The PC version has none, so Off is the default. **PS2 (as the game)** draws it as the original does; **Strong** triples its strength. Only that blend changes: the night and sunset colours and the glow around lights are separate effects and look the same in all three. Takes effect at once. Switch: `SA_MOTION_BLUR=0|1|2` for a run; the control command `motionblur [0|1|2]` shows or sets it live.

## Heat haze (Graphics > Effects)

`Heat haze` (default **On**): on hot afternoons (the extra sunny weathers, 10:00 to 19:00, fading in and out over 20 game minutes) the original game makes the whole picture shimmer: 120 squares of it, each copied slightly enlarged over itself and blended in at about a third, drifting up the screen. **On** draws it as the original does; **Off** leaves the picture still, as many PC players set it with a mod. Takes effect at once. The motion blur setting no longer changes it (before, Strong made the squares almost opaque and Off removed the haze). Switch: `SA_HEAT_HAZE=0|1` for a run; the control command `heathaze [0|1]` shows or sets it live.

`Colour filter` (default **Sharp**): the original game tints the picture by adding the frame over itself twice, once in place and once shifted half a PS2 pixel up and to the left, weighted towards red and green. At the PS2's resolution that half pixel is a slight softness; above 1x it became a sharp second copy of every edge, a pixel or more up-left and colour-fringed, so everything looked blurry with a silhouette around it. **Sharp** reads that second copy in place above 1x: the same colours, clean edges. **PS2 (soft)** draws it as the original does. At 1x both are the original. Takes effect at once. Switch: `SA_COLOUR_FILTER_SOFT=0|1` for a run; the control command `motionblur` reports how many copies were put in place (`colour_filter_aligned`).
## Glow (Graphics > Effects)

`Glow` (default **On**): the original game copies each picture at a quarter of its size, keeps the bright part and adds it back
blown up: lamps, lit windows, the sky's edge and bright walls get a soft light around them. **Off** leaves that step out. The lamps' own light discs (coronas) and the colours of the time of day are other steps and stay. Takes effect at once. Switch:
`SA_GLOW=0|1` for a run; the control command `screenfx [glow 0|1]` shows or sets it live.

## Film grain (Graphics > Effects)

`Film grain` (default **On**): when it rains the original game lays a fine, changing speckle over the whole picture, stronger in
heavier rain. **Off** leaves it out; the rain itself stays. The night vision and thermal goggles have a grain of their own, which
belongs to their picture and is not touched. Takes effect at once. Switch: `SA_FILM_GRAIN=0|1` for a run; the control command
`screenfx [grain 0|1]`.

The colours of the time of day (the game's colour grade) have no switch: a picture without that step is neither the PS2's nor the PC's. The PS2 draws its second layer half a pixel off, which softens the picture; above 1x that layer is drawn in place, so the detail stays (`SA_GRADE_ALIGN=0`: as the PS2).

## CRT filter (Graphics > Filters)

`CRT filter` (default **Off**) shows the finished game picture, with its HUD, as an old TV would. The menus, the touch controls and
the FPS text are drawn after it and stay sharp. Screenshots and recordings have it too. A Look does not change it.

| Choice | Shows |
|---|---|
| Off | the picture as it is; the filter costs nothing |
| Scan lines | 224 dark lines, as many as a TV drew for the PS2 at a time; the picture between them stays sharp |
| Flat TV | scan lines, red / green / blue stripes, colours that run a little to the side, light that spreads around bright places |
| Curved TV | Flat TV on bent glass, with dark, round corners |

`Filter strength` (0 to 100 %, default 100) sets how strong all of it is; 0 % looks like Off and does not run. It is greyed while the
filter is Off. The number of lines is the same at every render scale and window size. In a very low window (below about 580 pixels)
lines and stripes fade out, because they would make wavy patterns. Switches for a run: `SA_CRT_FILTER=0|1|2|3`, `SA_FILTER_STRENGTH=0..100`; the
control command `crt [time 0|1]` shows the state, and the filter's GPU time after `time 1`. Check: `tools/crt_check.py`.

## Upscaling (Display > Upscaling)

`Upscaler` (default **Off**): how the picture is enlarged to the window when it is drawn smaller than its place there (Render scale 1x-4x in a large window, or `Render resolution` below 100 %). Off is the smooth (bilinear) stretch as before. **FSR 1** enlarges along edges and sharpens (AMD FSR 1's method, own shaders; every computer). **MetalFX** is Apple's spatial scaler (Mac only; falls back to FSR 1 where the system has none). **MetalFX temporal** (Mac only) builds each output picture from several frames: the 3D is drawn at a sub-pixel offset that changes every frame and the renderer makes motion vectors and a depth copy for it; sharp on still scenes, may leave faint trails behind fast objects and particles; needs anti-aliasing (MSAA) off, else FSR 1 runs. The menus are drawn after the upscale at the window's resolution; the game's HUD is part of the picture and is enlarged with it. `Upscaler sharpness` (default 80 %) is the sharpening after either upscaler (0 % none). `Render resolution` (default 100 %, only with Render scale "Match window") draws the picture at that share of the window's resolution: 77 / 67 / 59 / 50 % are FSR's ultra quality / quality / balanced / performance ratios. Switches for a run: `SA_UPSCALE=0|1|2|3`, `SA_MV_ZBIAS` (motion pass depth offset), `SA_UPSCALE_SHARP=0..100`, `SA_RENDER_PCT=50..100`; the control command `upscale` shows and sets them live ([UPSCALING.md](UPSCALING.md)).

## Draw distance (Graphics > Draw distance)

`Draw distance` is the one row most players need. It sets the three distances below together:

| Draw distance | View distance | Detail distance | Foliage distance |
|---|---|---|---|
| Original (PS2), the default on phones | 100% | 100% | 100% |
| Normal, the default on computers | 125% | 125% | 100% |
| Far | 200% | 200% | 100% |
| Very far | 300% | 300% | 100% |

Foliage distance is a share of the detail distance, so 100% means that trees reach as far as buildings. The three rows are under Graphics > Advanced > Draw distance. When they hold anything else, the row shows *Custom* and your values stay as they are until you choose a step. The row keeps no value of its own in `sa.ini`. Control channel: `setting graphics.draw_distance 100|125|200|300`.

`Detail distance` (50-300%, 100% = the PS2) moves out the distance at which buildings, trees and objects keep their full model before they switch to their low-detail version, and how far small objects are drawn at all. It is the game's own LOD distance scale (the PC version's draw distance slider), unused on the PS2. Traffic still comes and goes at `Spawn distance`; people on foot follow this distance (see below).

People on foot are drawn as far out as the detail distance says (60 units on the PS2, 120 at Far, 180 at Very far), but the game took them away long before that. With Far and Very far they now stay and appear further out too, about 109 and 163 units instead of 68. They come on top of the people around you, so the streets near you are not emptier for it. Far out they fade in and out over about two and a half seconds (`SA_PED_FAR_FADE=0`: as quickly as the ones near you). Original and Normal are unchanged, and so are interiors and multiplayer. The police are the exception: there are never more of them on foot than your stars allow, near and far together, and from three stars on they come and go at `Spawn distance` (`SA_PED_COP_LIMIT=0`: the far ones are not counted, and a crowd of them gathers around you). `SA_PED_RANGE=0`: people only follow `Spawn distance`, as before. Nobody new appears in view close to you (under about 68 units) while there are enough people around; they come from further down the street, or from where you are not looking. When the street gets empty, the game fills it as before (`SA_PED_NEAR_OUT=0`: always as before).

Cars do the same. With Far and Very far, traffic appears about 150 and 200 units ahead instead of 137, stays until about 160 and 215, is drawn to about 200 and 270, and fades in and out over a second and a half. Where no road can be seen that far out, they appear at the old distance. Behind you cars come and go close by as on the PS2, because you do not see it. Cars far away do not take the place of those near you, and the game still decides what drives where, so the roads stay as busy as they were. Original and Normal are unchanged, and so are missions (no new cars far away), interiors, multiplayer and police cars at two stars or more. `SA_CAR_RANGE=0`: cars only follow `Spawn distance`, as before.

The game has a second limit: whatever the slider says, it never draws a full model that is further than about 300 units away, so above roughly 100 to 200% buildings gained nothing. Since 0.1.3 that limit moves out with the slider: a building that wants 299 units keeps its full model up to 374 units at 125%, about 600 at 200% and about 900 at 300%. It costs frame time at the high settings (Los Santos seen from above at 300%: from no difference to 17% fewer frames per second, depending on the place). `SA_DETAIL_FAR=0` or the control command `foliage detail off` gives the old limit.

`View distance` (50-300%) multiplies the far clip the time of day and weather set; the fog still begins where it did and now thins out over the longer range, so the far edge stays hidden. The open sea beyond the map's edge is drawn in blocks of 500 units, of which the game draws at most 70; with the longer far clip the view covers more, and the sea out to the horizon broke up into sharp rectangles with the fog colour between them. All of them are drawn now (up to 400 blocks): `SA_WATER_BLOCKS=0` keeps the game's 70, `SA_WATER_BLOCKS_MAX` sets the number, the control command `water` reports the counts (`water off|on` live).

Both cost frame time (more draws) and model memory. The PS2's model memory is small and already full in the city at 100%: when the game cannot free a model any more it drops the models behind the camera (they stream in again when you turn round). When that happens with the detail distance above 100%, the detail distance is pulled back towards 100% for a few seconds and let out again slowly. The render lists the game never bounds (visible entities, LOD list) drop extra entries instead of overflowing, and the list of transparent objects (foliage, fences, glass) holds 1000 entries instead of 200.

With a long detail distance the game keeps more models built at once than its list of built models holds (1000), so it deletes the oldest whenever another is built. The game has a bug there that the PS2's distances rarely reach: when a street object (lamp post, fence, bin) is swapped between its placeholder and the real object, the one being deleted could be the model being handed over, and a little later the game froze for good (seen while driving through Los Santos at 300% with the large model memory). The model being handed over is now never the one deleted, and RenderWare's list of moved objects is checked every frame so that a loop in it is repaired and logged instead of freezing the game (`SA_RW_SHARED_GUARD=0` / `SA_RW_LOOP_GUARD=0`: the game's own code).

`Model memory` (Graphics > Advanced; Original, +2 ... +28 MB; default +24 MB, 37.2 MB in all, 2.8 times the PS2's) is how much the game may fill with streamed buildings, trees and cars. The PS2's budget (13.2 MB) is a little less than the models around Grove Street need (about 14.9 MB), so every turn of the camera drops models that are out of view and streams them in again when they come back (trees and buildings pop or fade in). +2 MB or more keeps them; more lets a higher detail distance keep its models. Above +6 MB needs System > Memory and limits > Game memory at 64 MB (the ceilings: 64 MB +28, 128 MB +80, 256 MB +160) (with 32 MB the setting is held at +6). When memory runs short the game still frees models as before.

The row shows the value you chose, and its help line says what is really in force: *Asked +80 MB, using +28 MB: Game memory holds it at +28 MB (choose System > Memory and limits > Game memory 128 MB and restart)* when the RAM mode is the limit (32 MB holds +6, 64 MB holds +28, 128 MB holds +80), the heap's 4 MB headroom when the heap is the limit, or the budget and what is in use otherwise. The same line is in the log at start (`[sa-drawdist] model memory: ...`).

`Raise model memory when needed` (default on): when the budget is full and the game keeps dropping models that are in view and asking for them again (the pop-in of a long draw distance), it adds 4 MB at a time, up to what Game memory allows, and says so in the log. It never lowers the number you chose and starts again from it at the next start. When the heap has no more room it logs *streaming is memory-bound* and names the remedy (Game memory 128 MB). `SA_MODEL_MEM_AUTO=0` turns it off.

Switches: `SA_MODEL_MEM` (MB), `SA_LOD_DIST` / `SA_VIEW_DIST` (percent) set them for a run, `SA_DRAWDIST_GUARD=0` turns the pull-back off, `SA_STREAM_HEADROOM=<MB>` sets the heap kept free (default 24 with a heap of 96 MB or more, else 4; 0 = the budget may fill the heap), `SA_STREAM_CAP=0` goes back to the old 4 MB headroom without the heap formula (the budget never exceeds (heap - 13 MB - headroom) / 1.04: at Game memory 128 MB that is ~79 MB streamed in all, +66 MB of Model memory, whatever the setting; 256 MB gives +160; the help line of Model memory, `limits` and `drawdist` show it), `SA_ALPHA_LIST=200` keeps the game's transparent list size, `SA_HEAPGUARD=<n>` ends the run with a crash report when one frame goes through the heap-exhausted handler more than n times (default 150; 0 = the game's endless retry, a freeze), `SA_HEAPFREE=0` turns off the extra model removal when the allocators keep failing, `SA_HEAPTRACE=0` the 30 s heap line in the log, `SA_HEAPCHECK=<frames>` walks the game heap that often and logs the first corrupt block (`[sa-heap]`), `SA_DRAWDIST=0` hooks nothing (the PS2 behaviour exactly). The control command `drawdist` reports the multipliers (and, for the streamer: `mm=` setting / auto raise / RAM-mode cap / in force in MB, `sreq=` requests new / loaded / dropped, `lat=` request-to-loaded latency in frames and ms, `pend=` pending and the oldest's age in frames, `res_veh` / `res_ped` / `res_mdl` / `res_txd` loaded+pending counts), far clip, render list use, model memory and the pull-back's state (`drawdist reset` clears the maxima).

`Grass` (default on) is the grass that grows on the ground. Off: none is drawn; trees, bushes and other plants stay. (`SA_GRASS=0`, `plants hide`). Simple draws it in one go instead of two: easier on a weak graphics chip, and a thick wheat field looks a little softer. The Battery profile uses it. (`SA_GRASS=2`, `plants simple`, back with `plants full`).

`Foliage distance` (50-300%, default 100%) is how far trees, palms, bushes, cacti and the small procedural plants (tall grass, flowers, scrub) are drawn, as a percentage of the detail distance. The game culls every object beyond about 300 units when its draw distance times the detail distance is more than 300 (the PS2 never scaled the detail distance, so only LOD models with draw distances of 600 and 2000 ever met this): with the detail distance at 300% the trees stopped at 300 units, whatever the setting. Vegetation is now measured against its own draw distance times detail distance times this setting (a fir with a draw distance of 299 at 300% / 100% reaches the far clip, a bush of 59 reaches 177 units), so the detail distance reaches the forest. The game also only looks for anything that is not a low-detail model within 300 units of the camera (the world is searched in squares of 50 units, so in practice 300 to about 450): beyond that it never even considered a tree, and with any setting the forest still ended there. The squares in view between 300 units and the reach (300 x detail distance x this setting, at most the far clip) are now searched as well, for vegetation only: 300% / 100% reaches 900 units (with the view distance at 300%), 200% / 300% the far clip. The transparent list keeps room for the rest of the picture, so in a dense forest the farthest trees are the ones left out. The game fades trees and street objects in over the last stretch of their distance. Until 0.1.3 that was lost as soon as the detail distance was not 100%, and they appeared at once; now the fade works at every setting (`SA_FOLIAGE_FADE=0` or `foliage fade off`: as before). It costs a few percent more draws in forests (about 5-8% measured).

There are three kinds of small green, and since 0.1.3 they end together at every step of Draw distance (about 230 units at Very far, 155 at Far, 95 at Normal):

- The grass blades on the ground. They used to be see-through beyond 60 units whatever the setting said. Now they reach as far as the setting says and fade in from far away, thin at first and fuller as you come closer. Up close the grass is the game's own, so in a wheat field CJ still disappears in the wheat, as on the PS2. It also grows right after you arrive somewhere new; before, the ground could stay bare for 200 units around.
- Tall grass, flowers and scrub that the game scatters around you, and
- small bushes that stand on the map. Bushes with a short distance of their own came in much later than the others; now they come in with them. Large trees still reach much further.

In a car at high speed the detail distance is pulled in a little, and the grass follows it. Original (PS2) is the PS2's grass: gone at 60 units. `SA_PLANTS_FADE=0` (`plants fade off`) gives the old ground grass, `SA_FOLIAGE_EVEN=0` (`foliage even off`) the old distances of the small bushes, `SA_PLANTS=0` (`plants off`) the game's own reach; `SA_PLANT_THIN` sets how fast the grass gets thinner with the distance (default 2.5). `plants pop reset`, later `plants pop`, counts plants whose opacity jumps by more than 5% in one frame.

Switch: `SA_FOLIAGE_DIST` (percent) sets it for a run, `SA_FOLIAGE=0` leaves the game's own culling (the PS2's exactly), `SA_FOLIAGE_SCAN=0` keeps the game's 300-unit search (`foliage scan off|on` live; `foliage scan` reports the reach, squares, trees added per frame and the host time); `SA_FOLIAGE_DEFER=0` lets an EE checkpoint end or skip the far pass, as before, which made far trees blink for a frame; `SA_FOLIAGE_FINISH=0` (`foliage scan finish off`) lets a streaming request inside the game's scan end the far pass for that frame, as before (far trees blinking while the camera moves); `foliage scan log FILE FRAMES` writes one line per far pass). The control command `foliage` reports the state (`foliage off` / `foliage on` switch it live, `foliage track FILE FRAMES` writes every visibility decision of the next frames for analysis).

## Distant lights (Graphics > Lights)

`Light distance` (100-400%, default 300%; 100% = the PS2) is how far street lamps, neon, traffic signals and car lights stay lit as coronas. The PS2 drops a corona once it is further away than its own range (most lamps 100 m, car lights 150 m); within the setting's range the coronas the game would drop are drawn as distant glows instead. The game's 64 corona slots stay for the near lights, as on the PS2.

`Distant lights` (default **Off** since 0.1.2, when the far lamps were bright balls with no lamp post under them): when on, at night, lamps whose lamp post or building the game does not draw at the moment (too far away) glow anyway, out to the view distance, and cars with their lights on that are too far to be drawn show head or tail light glows (by which end faces the camera). The lamps are learned: a model's lights are read while the model is streamed in (they come with the model file) and kept in `cache/lodlights.bin` in the data folder, so a street seen once at any time of day has its far lamps from then on, also in later sessions. Only steady lights are used this way (traffic signals and other flashing lights show only as the game's own coronas, whose state the game knows). A far lamp is a small point: where its lamp post is not drawn it shrinks faster than the distance alone would make it, down to a pixel or two, and then loses brightness instead. It fades with the fog as the ground under it does, so no light stands beyond the last visible land, and buildings and hills hide it. Where the lamp post is drawn the light keeps its halo, and the dark ring between the game's own lamps and the far ones is filled. Lamps go on and off a little apart from each other at dusk and dawn. With more lamps in view than the count below allows they thin out with the distance.

`Distant light count` (32-192, default 128) is the most glows drawn at once, nearest first. Measured in Idlewood at 23:00 (about 250 lamps in range): 128, 160 and 192 glows cost no measurable frame time (11.3 ms of game work per frame, as with the setting off); about 250 made the frame four times slower (44 ms), so the list stops at 192.

Switches: `SA_LIGHT_DIST` (percent), `SA_DISTANT_LIGHTS=0|1`, `SA_DISTANT_LIGHT_MAX` (count) set them for a run, `SA_LODLIGHTS_LOOK=old` (live: `lodlights look old`, `lodlights look new`) draws the glows of `Distant lights` as 0.1.2 did, `SA_LODLIGHTS=0` hooks nothing (the PS2's coronas exactly). The control command `lodlights` reports the night factor, the glows drawn / wanted and where they came from (kept coronas, lamps, cars), the learned models, and the host time spent (`lodlights reset` clears the counters, `lodlights probe` lists the corona table use and learned models).

## Faster frames (Graphics > Performance)

`Faster frames` (`graphics.draw_ahead`, env `SA_PARDRAW`, default **On** on computers, takes effect at the next start): one frame is drawn on a second processor
thread while the game works on the next one. It is for a processor that cannot keep up with your `Frame cap`. While the game reaches the cap by itself nothing is
drawn ahead; when it does not, a short trial of a few seconds decides. The line under the setting says what it is doing now: at work, resting, or off and why.

It stays off with fewer than 4 logical processors, with less than 6 GB of memory (it needs two more copies of the game's memory) and on handhelds such as the Steam
Deck (not tried there). Where there is little to draw (the desert, the sea) it brings nothing: then it rests and tries again every minute. It stops until the next start when a frame
had to be thrown away. Each of these writes a `[sa-pardraw]` line in the log. In multiplayer, in cutscenes, for photos, for a few script menus and while a water cannon is spraying the game draws the old way.

Not for phones and tablets. `SA_PARDRAW=0` turns it off for a run, `SA_PARDRAW=1` draws every frame ahead that can be (for tests). `SA_PARDRAW_BUILD=0 python3
tools/build.py` builds without it. Numbers: docs/PERFORMANCE.md.

## Frame cap and the sky

The PS2 game moves parts of its sky by a fixed amount each frame: the low cloud ring turns by the wind each frame and each star picks a new random brightness each frame. At 30 fps that is the original look; with `Frame cap` at 60, 144 or unlimited it ran 2 to 15 times faster (clouds turning, stars shimmering instead of twinkling). Above 30 fps these steps are now scaled to the frame's time and the stars change brightness once per 30 fps frame of game time, so the sky moves as on the PS2 at any frame cap. The moon, the sky colours and the clock already followed game time. `SA_TIMING_SKY=0` restores the per-frame behaviour; the control command `timing sky [0|1|reset]` switches it live and reports the measured rates.

## Menu language (Interface > Menus)

`Menu language` (`ui.language` in sa.ini, default **As in the launcher**): the language of the game's own menus, notices and hints
(F2, F5, toasts, hint lines; not the game's text, that is `Game language`). *As in the launcher* follows `language=` of `launcher.ini`
(the launcher's Language tab; the system's language when it is not set), *English* or another entry fixes it. It changes at once, no
restart. `SA_MENU_LANG=<code>` forces one for a run (tests, pictures; `auto` for the default). English, Deutsch, Español, Français,
Português (Brasil) and Türkçe are built in. A missing text shows in English.

The English text in the code is the key: the shared widgets (`ui/theme`, `ui/prompts`, `ui/help_card`, the F2 and F5 menus, the
toasts) look a text up where they draw or measure it (`ui/gametext.h`), so labels, helps and rows are plain English string
literals and need no `tr()`. Composed texts with values use `{0}` patterns: `gametext::trf("Render scale: {0}", {v})` for a text
that is drawn at once, `gametext::tagged(...)` for a toast or notice (it logs and beeps in English, and shows in the menu language).
Not translated: texts from mods, file names, key names, control channel answers, logs and reports. Code that compares a label compares
the English one; a search matches both with `gametext::matches(english, needleLower)`.

Add a text: write it as the usual literal in a row, registry or table; `python3 tools/i18n.py extract-game` refreshes
`src/ui/lang/en.lang` and `python3 tools/i18n.py check-game` lists what a language lacks (it fails on a missing text, a wrong `{0}` /
`%d` or a line without a tab; the game shows a missing text in English). A text that the extractor cannot see, such as a table of plain
strings, is listed in `TABLES` of `tools/i18n_game.py`; `tools/f2_layout_check.py` fails when a setting's text is in neither. Add a language: copy `en.lang` to `src/ui/lang/<code>.lang`, set `@code` and
`@name`, translate (CMake embeds every file in the binary on every platform; a file in `<settings folder>/lang/` replaces or adds one
without a rebuild). The control command `i18n` (`lang CODE`, `trace on`, `misses`, `tr TEXT`) shows what a screen asked for and
found no line for.

## Game language (Language)

`Game language` (`game.language` in sa.ini, default **Auto**): the language of the game's own text. The game has five language
slots (American, French, German, Italian, Spanish; the value is 0 Auto, 1 American, 2 French, 3 German, 4 Italian, 5 Spanish). What each
slot can show depends on the text table it is given: the USA disc has the American table only, the European discs have all five, and any
other table comes from a file you supply (below).
The PS2 game keeps its language in its menu options (Menu > Language), which a save overwrites when it is loaded, so on its
own it would change with the save. **Auto** hooks nothing and leaves exactly that behaviour. A chosen language is written into
the game's language variable at every place the game reads it (the text table loader, the mission table loader and the one
helper that picks the font's set), so the table, the font and the text mods follow it (a mod's `.gxt` / `.fxt` text is merged
into the language that is active; docs/MODS.md "Text"); the game's own Menu > Language is overridden for as long as a language
is chosen here. The row applies at the next start (marked `*`).

**The disc must have the table.** The USA disc (SLUS_209.46) carries only `TEXT/AMERICAN.GXT`; the European discs carry all five.
Asking the game for a table the disc lacks leaves it retrying the missing file at the loading screen for good, so at start the
disc is checked: a language whose GXT is not on it is not applied, the log says `[sa-language] this disc has no TEXT/...`
and the game keeps its own language (the same when the disc cannot be read as an image). On the USA disc only American takes
effect (it also forces American over a save made on another disc). Text mods can still add or change strings per language,
but cannot make a table the disc lacks load.

**Using the text of your own European disc.** If you own a European copy of the game, you can extract `TEXT/FRENCH.GXT`,
`GERMAN.GXT`, `ITALIAN.GXT` or `SPANISH.GXT` from that disc and put the file(s) in the `languages` folder of the data home
(next to `mods`; also accepted in `languages/TEXT/`; `SA_LANGUAGES_DIR` names another folder). At start the game then treats
the file as that disc's file: the table loader opens the very same bytes the PS2 game would read, so the language works like
on a European disc. A file of the disc's own is never replaced, a file that is not a GXT text table is ignored (log line
`[sa-mods] languages: ...`), and nothing is included with the game or downloaded. `SA_LANGUAGES=0` ignores the folder (the
USA disc's behaviour above). The folder needs the mods layer (`SA_MODS=0` turns both off). The launcher's language panel
shows which languages the disc or the folder provide and the folder to use.

**Using the files from the PC game.** If you have San Andreas on PC, look in its `text` folder. `french.gxt`, `german.gxt`,
`italian.gxt` and `spanish.gxt` all work here, under the same names. On Steam you get to the folder with a right-click on the game,
then Manage > Browse local files. It has to be the old San Andreas: the Definitive Edition doesn't have these files.

The PC files are written for a keyboard and mouse, so the game fixes them up as it loads them. Button prompts are swapped for the
PS2 ones (or your own key if you play on a keyboard), and about 30 lines the PC never had, mostly about the memory card, show up in
English. A few lines still talk about the mouse. Your file itself isn't changed. `SA_LANGUAGES_PC=0` turns the fixing off, and
`python3 tools/gxt_check.py french.gxt` tells you if a file is fine without starting the game.

**Adding a language from the launcher.** The panel's "Add a language" part takes a `.gxt` text table (a file, or a folder that holds
exactly one), checks that it is a GXT v4 table and copies it into the `languages` folder as the file of the slot you choose
(`FRENCH.GXT` ... `SPANISH.GXT`; the slot of a table the disc itself has is never offered). The panel says where the file is in the PC
and the PS2 version, and a file named `french.gxt` picks the French slot by itself. The name you type is kept in
`languages/names.ini` (`FRENCH=Name`, one line per slot) and replaces the slot's own name in the launcher's list and on Home; leave it
empty for the slot's name. Each slot has its own letters in the console font (Spanish `ñ ¿`, French `é ç`, German `ä ß`, Italian `à ù`,
docs/LANGUAGES.md), so a language goes in the slot whose accents it needs. A "Remove" button deletes the slot's file and name again.
The in-game F2 row only lists the five slot names (it does not read `names.ini`). On Android and iPad the file or folder is picked with
the system's document picker, like a mod or the disc. The tables of the community pack in docs/MODS_COMPAT.md were used to check
this: each is an ordinary `american.gxt`-style table, installed in the slot of its own language.

The launcher shows the same setting: a button on its Language page (the language's own name: English, Français,
Deutsch, Italiano, Español; "Automatic" for Auto) opens a panel with the five and Automatic. It writes `game.language`
into the data home's sa.ini (a new install gets the file's `defaults.version` mark with it), so the F2 row, the launcher and a
settings profile always agree; it is disabled while the game runs. The launcher's own language (Language tab) is a separate
choice and the two never follow each other. A "follow the launcher" entry would only map German, French and Spanish
launchers onto a game language (English, Portuguese and Turkish would all fall back to American, Italian is never reached),
so there is none: the game's language is always the one shown beside Play.

Switches: `SA_LANGUAGE=0..5` sets it for a run (overrides sa.ini, shown read-only in F2; `0` = Auto = the game's own
behaviour exactly). The control command `language` reports the active choice, the setting, the game's variable and how often
it was overridden.

## Traffic and pedestrians (Gameplay > Population)

`Traffic density` and `Pedestrian density` (25-300%, 100% = the PS2) multiply the game's own car and ped density. The game multiplies its caps by the same numbers (about 12 ambient cars and up to 25 people on foot in town at 100%), so they raise how many there can be as well as how quickly the streets fill. Missions still set their own densities (many clear the streets); the setting multiplies whatever the mission asked for, so a mission's 0 stays 0. The game itself never has more than 30 random cars. For people the setting also raises each area's own numbers per group of people (the zone and hour tables the game picks a new person's group from): without that the game stopped at the area's numbers and 300% looked like 100% (`SA_PED_ZONES=0`: only the game's multiplier, as before). Defaults: traffic 175%, pedestrians 150%.

Indoors the number of people is always the original game's, whatever `Pedestrian density` and `Spawn distance` say: every interior has its own number of people, and the shops, bars and casinos are built for it (`SA_PED_INDOOR_PS2=0`: the settings count indoors too, as before).

`Spawn distance` (100-200%, default 125%) moves out the distance at which cars and people appear and are taken away again (the parked cars of the map too), and with it the distances at which vehicles switch to their low-detail model and fade out, so less pops in close to the camera.

`Realistic spawning` (default off for a new install; on for a player whose sa.ini existed before that default changed, `SA_REALISTIC_SPAWN=0` for the game's own rules) keeps cars and people from being created or removed where the player can see it: a new car is dropped when it would appear inside the camera's view, close to the player or on top of another vehicle, a car out of view is kept at any distance, and a car or person in view (or that was a moment ago, so a quick turn of the camera does not change the answer) is not removed until it is out of sight. Off: the game's own tests, which let cars pop in at the edge of the picture and vanish in view at the raised spawn and draw distances. A car the game creates close to you (35 to 45 units) is kept when it is behind or beside you, out of the camera's view, so streets fill in quickly; one that would appear in view is still dropped (`SA_SPAWN_CLOSE=0` turns the close-by rule off). Buildings, hills and other parts of the map count: a car or person inside the camera's view but hidden behind a building (the game's own line-of-sight test, from the camera to the body and the roof / head) is out of sight, so it may be created there and taken away there (`SA_SPAWN_OCCLUDE=0`: only the camera's view counts, as before). A person whose removal is put off is no longer faded out a moment later (`SA_PED_HOLD_FADE=0`: as before). People the game puts in your view far out (with Far and Very far) are taken away before you see them; closer to you, at about 60 units, they still fade in as on the PS2 (`SA_PED_TAKEBACK=2`: those go too, but then a wide open place is nearly empty; `0`: all stay).

The pools are read as they are (140 peds, car drivers and passengers included, and 140 vehicles with the raised limits; 74 / 70 with the PS2's). Even at 300% the streets stay well inside them (about 45 peds and 20 vehicles at the peak downtown): the game's own caps decide first. When fewer than 16 ped or 12 vehicle slots are free, no more ambient peds or cars are added, which leaves room for mission characters, the player's gang and spawned vehicles.

Switches: `SA_CAR_DENSITY`, `SA_PED_DENSITY`, `SA_SPAWN_DIST` (percent) set them for a run, `SA_POP_GUARD=0` turns the pool reserve off, `SA_POPULATION=0` hooks nothing (the PS2 behaviour exactly). The control command `density` reports the multipliers (setting x the game's), the pools' use and maxima, the ambient counts and how often the pool reserve held the generators back (`density reset` clears the maxima).

Test runs: `tools/gamectl.py menu PAGE` opens the menu (hidden runs have no keyboard focus), `menu state` tells where the highlight is, `menu click FX FY [right]` clicks at that point (fractions of the window, as the mouse: it selects the row first, so it runs actions and pages but changes a value only on an arrow or a switch), `setting KEY [VALUE]` reads or sets a setting.

## Limits (System > Memory and limits)

`Game memory` (32 MB (PS2), 64 MB, 128 MB, 256 MB; default 256 MB; applies at the next start): the PS2 has 32 MB of RAM, of which the game's
heap gets 23.3 MB for streamed models, people, cars, objects and AI tasks. In a full city about 1.6-2 MB of it is left
over. 64 MB gives the heap 32 MB more (55.3 MB); that is what lets `Model memory` go above +6 MB and the pools grow
without taking model memory. The PS2 development kit had 128 MB, so the game's code has nothing against it; nothing
else changes (the game still starts the same way, saves are the same). With 32 MB the game makes room for models by itself, as on
the PS2: nothing is dropped early to keep heap free (`SA_PS2_HEADROOM=1`: the rule before 0.1.2, which left holes in the road).

`Pool limits` (PS2 (original), Raised, High; default Raised, applies at the next start) sizes the game's fixed lists:

| Pool | PS2 | Raised | High |
|---|---|---|---|
| peds | 74 | 140 | 220 |
| vehicles | 70 | 140 | 220 |
| objects | 250 | 600 | 1200 |
| buildings | 12000 | 16000 | 24000 |
| dummies | 2300 | 4000 | 6000 |
| collision models | 10150 | 14000 | 20000 |
| pointer nodes (single / double) | 60000 / 2800 | 90000 / 6000 | 140000 / 12000 |
| entry info nodes | 500 | 1200 | 2500 |
| AI tasks / events | 450 / 200 | 2000 / 2800 | 3200 / 4300 |
| routes (point / patrol / node), task allocators | 64 / 32 / 64, 16 | x2 | x4 |

The disc's own map already fills 97% of the collision models and up to 90% of the pointer nodes and buildings, so a mod
that adds objects runs out on the PS2 sizes. Raised costs about 1.6 MB of heap, High about 4 MB. A save made with more
people or cars than the PS2 holds needs the same setting to load. Traffic and pedestrian density are not changed (the
game's own population limits decide those); the larger pools leave room for mods, scripts and trainer spawns.

When a pool is full the game cannot create one more (on the PS2 that usually crashes later without a hint): the log
says `[sa-limits] <pool> pool full (n of n in use)` with the caller, and a toast shows it. A heap below 1 MB free gives
a `game heap low` line and toast. `tools/gamectl.py limits` lists the RAM, the heap (free, largest block, lowest free
seen), the model memory in use, and every pool as in use / most seen / size (`limits reset` clears the most-seen counts).

The default is 256 MB on every device, phones included (before 0.1.2: 128 MB on a phone or a computer with less than 8 GB of RAM). An sa.ini keeps a stored 32, 64 or 256; one that has no `game.ram_mb` line (the file only stores values that differ from the default, so "128 by default" and "never chosen" look the same) follows the new default: choose 128 MB in System > Memory and limits to keep the smaller heap. If the system cannot give 256 MB (Windows: the commit of the RAM block fails; or under 1.5 GB of memory free) the game starts with 128 MB and logs `[sa-limits] game memory 256 MB: ... using 128 MB`; `SA_RAM_FALLBACK=0` skips that check. The game memory of the run is on the `[sa-limits] game heap` line and in `limits` (`ram=`, `streamcap=`). At 256 MB the heap holds about 202 MB of streamed models (Model memory up to +160 MB, the F2 row and `limits` show it).

Switches: `SA_RAM_MB=32|64|128|256` (256: the heap grows to ~247 MB and Graphics > Advanced > Model memory goes up to +160 MB, for big mod sets; the RAM block is 256 MB of address space, committed only when touched; `PS2X_RAM_LAZY=0` allocates it the old way; 128: the heap grows to ~119 MB and Graphics > Advanced > Model memory goes up to +80 MB; opt-in, restart; the RAM block is 128 MB of address space but only touched pages count), `SA_LIMITS=0|1|2`, `SA_LIMITS_REPORT=0` (no pool-full / heap checks). A build with
`-DPS2X_EE_RAM_MB=32` has the PS2's RAM size only.

## Quick saves and autosaves

F2 > Saves, and Gameplay > Saving: `Autosave` (`save.auto`, env `SA_AUTOSAVE`: 0 off, 5, 10, 15 minutes of play; 10), `Autosave after a
mission` (`save.mission`, env `SA_AUTOSAVE_MISSION`; on) and `Save before a mission` (`save.before`, env `SA_AUTOSAVE_BEFORE`; on). A hidden
test run makes none of these unless its setting is given. `SA_QUICKSAVE=0`
takes all of it out. What they do: [SAVES.md](SAVES.md#quick-saves-and-autosaves).

## Controllers (two players)

`Controller mode` (`controls.pad_roles`, env `SA_PAD_ROLES`): 3 Auto (default), 0 Shared, 1 Two players, 2 Swapped; what
each does is in docs/CONTROLS.md "Two players". The values 0-2 are the old "Gamepad plays" setting's (Controls >
Gamepad), so an sa.ini that has one keeps its choice. `Start co-op now` and `End co-op` are buttons (the same as the
trainer's Local 2 players page). The page's title bar shows the mode and what the pads play now. `SA_COOP_UI=0`: no
connection / marker messages and no Auto (Auto then acts as Shared).

Playing over the network has a page of its own, F2 > Multiplayer ([MULTIPLAYER.md](MULTIPLAYER.md)). It remembers your name, the number of
players, the join code and the last address. Switches without the page: `SA_NET_HOST`, `SA_NET_JOIN`, `SA_NET_CODE`, `SA_NET_PLAYERS`, `SA_NET_WAIT`, `SA_NET_FREEROAM`.

`Which controller` (`controls.pad_slot1` .. `controls.pad_slot4`, one row per connected controller: Auto / Player 1 /
Player 2 / Ignored; `controls.pad_forget` puts them all back to Auto): which controller plays player 1 and player 2 and
which is never read (a phone's virtual controller). The rows are not sa.ini values themselves (a row is a place in the
list of controllers connected now): the choices are kept by controller in the state line `controls.pad_choices`
(`1;<vendor:product name>=p1|p2|ignore;...`, version 1; an unknown version is not read). Details in docs/CONTROLS.md
"Which controller is which player".

## Weapons in vehicles (Controls > Mouse > Change weapon in vehicles)

`Change weapon in vehicles` (`controls.vehicle_weapon_keys`, env `SA_VEH_WEAPON_KEYS`): On (default) lets Shift + mouse wheel and the
keys `Previous weapon (vehicle)` / `Next weapon (vehicle)` (`controls.k_veh_weapon_prev` Z, `controls.k_veh_weapon_next` X, Keyboard &
mouse > Vehicles) step the weapon in hand in a car or on a bike between the drive-by weapons carried (pistol and SMG slots with ammo).
The wheel alone stays the radio. Off: only the aim button + wheel changes it (the earlier behaviour). Details in docs/CONTROLS.md "Mouse".
On a Mac, Shift + a notched mouse wheel arrives as a sideways scroll; the game takes it as the wheel while Shift is held
(`SA_WHEEL_SHIFT_X=0`: not). Touchpad swipes give one step per whole wheel notch of travel (`SA_WHEEL_ACCUM=0`: every scroll event a step, as before). At most two notches wait per direction, a notch the other way drops the waiting ones and one that waited over 0.3 s (a hitch) is dropped, so a flick stops changing the weapon / radio when your hand stops (`SA_WHEEL_QUEUE=0`: the old queue of 8). On the pause map one notch zooms by a tenth of the range (`SA_MAPMENU_WHEEL_STEP=percent`, 0 = the old short hold).

## Aiming (Gameplay > Aiming > Auto lock-on)

`Auto lock-on` (`controls.auto_lock`, env `SA_AUTO_LOCK`): 0 Off (free aim; the default of a new install on a computer), 1 On (always the game's lock-on; the default of a new install on Android and iOS), 2 Auto (the game's own lock-on while the last input was a
gamepad or touch, free aim with the mouse after keyboard / mouse input; what an existing sa.ini keeps).
Details in docs/CONTROLS.md "Mouse".

`Health bar on aimed ped` (`controls.aim_health_bar`, env `SA_AIM_HEALTHBAR`): On (the default of a new install; a player who already has an sa.ini keeps Off until they switch it on) draws a small health bar, with an armour bar above it when the ped has armour, over the ped under the crosshair while a firearm is aimed in free aim. It fades in and out in 150 ms, drains smoothly, stays for 0.3 s when the crosshair slips off and never shows for dead peds. With the game's lock-on the game's own marker is the indicator and nothing extra is drawn. Details in docs/CONTROLS.md "Health bar on the aimed ped".

`Aimed ped's health` (`controls.aim_bar_style`, env `SA_AIM_BAR_STYLE`, **Arrow** by default since 2026-12-22, also for players who never chose; an sa.ini that says `controls.aim_bar_style=0` keeps the bar): Bar is the health bar above; Arrow draws a small arrow over the aimed ped instead, coloured by its health (green, yellow, red: the colours of the game's own lock-on marker) and smaller for a ped farther away. Applies to free aim only (a lock-on always shows the game's own marker) and only while `Health bar on aimed ped` is on.

`Fair enemy aim on foot` (`game.fair_aim`, env `SA_FAIR_AIM=1`, default Off, as on the PS2): the game triples the range of a shot at the player (so the shot misses by a third as much) while he is in a car. It also does so after he got out, as long as that car still exists anywhere in the world, which makes enemies hit far more often. On counts a car only while the player really sits in it, for CJ, the second player in co-op and the other players in multiplayer. In a car nothing changes. Bikes never triple it, with or without the setting.

## Button prompts (Controls > Gamepad)

`Button prompts` (`controls.prompts`, env `SA_PROMPTS`): 0 Auto (default: the device used last, a gamepad's maker picks
the names), 1 PlayStation (the PS2 symbols), 2 Xbox, 3 Nintendo, 4 Keyboard & mouse (your key bindings for what CJ is
doing). It changes the game's help texts, tutorials and menu prompts (docs/CONTROLS.md "Button prompts") and the button
names in the footers of this menu and the trainer while a gamepad is the active device. `SA_GLYPHS=0`: the PS2 symbols
whatever the setting.

## Reports (Controls > Tool keys, System > Advanced > Reports)

`Report a problem page` (no key on a new install: F5 > Tools; the old default F10 stays in an sa.ini from before `defaults.version` 5) shows the plugin health table (docs/REPORTING.md). `Switch a plugin off after` (10 / 25 /
100 errors / never; default 25, env `SA_HEALTH_LIMIT`): a plugin that keeps failing (PC models, texture or sound mods,
CLEO, vehicle features) is switched off for the session instead of taking the game down. `Freeze report after` (off /
8 / 15 / 30 s; default 8, env `SA_FREEZE_S`): no new frame for that long outside a loading screen writes a report to
`crashes/`. `Ask to open the crash log after a crash` (on / off; default on, env `SA_CRASH_PROMPT`, `diag.crash_prompt`): after a crash,
ask whether to open the folder with the crash log; nothing is sent (docs/PRIVACY.md). Run log and safe mode have environment switches only (`SA_RUNLOG=0`, `SA_SAFE=1`).

## Bug capture (Controls > Tool keys, System > Advanced > Bug capture)

`Bug capture` (default F9; pressed as Ctrl+Shift+F9 with *Tool keys* = Chord, the new-install mode) saves the frames around the press and the game's state in `captures/` next to `sa.ini`
(docs/CONTROLS.md "Bug capture"). `Frames before the press` (off / 6 / 12 / 24; default 12, env `SA_BUGSHOT_BEFORE`):
the last frames are kept on the video card while playing (a small off-screen draw per frame, well under 0.3 ms); off
keeps nothing and saves only the frames after the key. `Frames after the press` (12 / 24 / 48; default 24, env
`SA_BUGSHOT_FRAMES`). `Picture width` (640 / 960 / 1280 / 1920; default 1280, env `SA_BUGSHOT_WIDTH`): the frames are
never wider than the window. `SA_BUGSHOT_DIR`: another folder for the captures; `SA_BUGSHOT_LOG=0`: no copy of the
terminal's log lines. `SA_BUGSHOT_ALL_PRESENTS=1` (diagnostics): every presented picture is kept, also the repeats of one
game frame (at 30 fps each game frame is presented twice; identical repeats are written as "same picture as").

## Recording (System > Recording, Controls > Tool keys)

`Record video` (default F12, Ctrl+Shift+F12 with *Tool keys* = Chord, `controls.record_key`) starts and stops a recording of the window and the sound into an
`.mp4` (docs/RECORDING.md). The Recording page: `Start / stop recording` (a button; its help line shows the time, size
and file while recording), `Recordings folder` (a button that opens it; the help line shows the folder in use and the
free space; another folder: `record.dir=<folder>` in sa.ini or `SA_RECORD_DIR`), `Frame rate` (`record.fps`: 30 / 60,
default 30, env `SA_RECORD_FPS`), `Resolution` (`record.size`: Window size / 1080p / 720p, default 1080p, never larger
than the window, env `SA_RECORD_SIZE`), `Quality` (`record.quality`: Small / Normal / High, default Normal, about 12
Mbit/s at 1080p 30 fps, env `SA_RECORD_QUALITY`), `Recording indicator` (`record.indicator`, on: the red dot and time
at the top, never in the video), `Split files after` (`record.max_minutes`: off / 10 / 30 / 60, default off, env
`SA_RECORD_MAX_MINUTES`) and `Encoder` (`record.encoder`: macOS System or ffmpeg; elsewhere ffmpeg; env
`SA_RECORD_ENCODER`). Recordings are never deleted by the game; under 5 GB free it warns, under 2 GB it stops.

## Profiles and updates (Profiles page)

Everything you make lives in the **data home**, outside the program, so a reinstall or an update never starts you over:

| What | File | Where |
|---|---|---|
| every setting, key binding and the trainer's choices | `sa.ini` | the data home (a clone set up before it: `build/`) |
| the touch controls and their layouts | `touch_controls.json` | the game's data folder (`<data home>/data`) |
| the launcher's own options | `launcher.ini` | the data home |
| mods, saves (the memory card), recordings | `mods/`, `mc0/`, `recordings/` | the game's data folder |
| profiles, backups, the update check's memory | `profiles/`, `backups/`, `update_check.json` | the data home |
| the source an update replaced | `<install>.prev` next to the source folder (docs/LAUNCHER.md) | beside the source, not in the data home |

On the phones the same files are in the app's own folder (Android `files/`, iOS Documents), which an update of the app
keeps; removing the app removes them, so export a profile first.

**Versioned settings.** The first start of a newer build (or of a settings schema that changed) copies the files above to
`backups/<time>-<reason>/` (the last 10 are kept), then migrates `sa.ini` as text: a renamed key moves to its new name, a
removed key stays in the file as a `# removed in schema N: key=value` comment, every other line (comments, keys this build does
not know, a newer build's keys) is kept as it is. Nothing is reset to its default silently. Settings written by a
*newer* build are not touched (the build only backs them up once). `SA_PROFILES=0` switches all of this off.

**Profiles** (F2 > Profiles, and the launcher's Settings > Profiles): a named snapshot of `sa.ini`, the touch layout,
`launcher.ini` and `trainer.ini`. Save the current settings as a new profile or into the selected one, load one (the previous settings
are backed up first), make one the default, delete one, restore the newest backup. A **default profile** refills the
settings when `sa.ini` is missing (a clean reinstall that kept the data home). A profile never holds saves or anything that
names you or this computer: the disc path (`iso=`), folders, `window.*` placement, any value that is an absolute path.
Loading a profile leaves those of your own as they are.

**Export / import** is one json file (`format: sa-recomp-profile`, with the files inside as text). Export writes
`<data home>/profile-exports/<name>.json`; import reads every `.json` in `<data home>/profile-imports/` (a name that is taken
gets a number). A file of a newer format, malformed JSON or another kind of file is refused; paths in a foreign file are dropped.
On a phone, copy files to and from those folders with `adb` or the Files app (no picker is needed).

Control channel: `profile list|save N|load N|rename N M|delete N|default N|export N [FILE]|import [FILE]|backups|restore [NAME]`
(hidden test runs change nothing unless `SA_PROFILES_ALLOW=1`). Tests: `python3 tools/profiles_check.py` (migration, backups,
round trip, unknown keys kept).

## Native drawing (always on)

The world, the vehicles and the pedestrians are drawn by the game's own native paths on every platform, from the first
frame: there is no setting for it in the game or in the launcher (an old `native_world`, `native_vehicles` or `native_peds`
line in `launcher.ini` is ignored). Debug switches only, in the environment of a test run: `SA_NATIVE_WORLD=0`,
`SA_NATIVE_VEHICLES=0` and `SA_NATIVE_PEDS=0` send that part back through the runtime's vector-unit path. The log says
`[sa-world] beforeMscal active (native world on)` and, with `SA_NATIVE_VEHICLES_LOG=1` or `SA_NATIVE_PEDS_LOG=1`, the
vehicle and ped batches it drew natively.

## Check for updates

The launcher (macOS, Windows, Linux) checks once a day whether a newer release exists: a plain `GET` of
`https://api.github.com/repos/<owner>/<repo>/releases?per_page=30` with a 4 second limit, in the background, never before the game
starts. The owner and repository are one constant (`src/util/update_check.h`); `SA_UPDATE_REPO=owner/repo` points a fork elsewhere.
When the release is newer than `VERSION` Home shows "Update available: vX.Y.Z" with the first lines of its notes and a button
with an Update button (docs/LAUNCHER.md, "Updating from GitHub": the new source is downloaded, checked and swapped in only when you press it; your data is never touched). `update_channel=releases|main` in `launcher.ini` picks published releases or the newest commit of `main`. Off: launcher Settings > Updates > Check for
updates (`check_updates=0` in `launcher.ini`) or `SA_UPDATE_CHECK=0`. Pre-releases are ignored unless "Include pre-releases"
is on. No network, a rate limit (403 / 429), no release yet (404) or an answer that is not the release JSON all end quietly (a
network failure is tried again after 6 hours). What is sent: see [PRIVACY.md](PRIVACY.md). Tests: `python3 tools/update_check.py`.


`Camera centres behind CJ` (`controls.camera_centre`, env `SA_CAMERA_CENTRE`, Off by default): on foot, a moment (0.7 s) after the mouse or a touch drag stops, the game's own follow camera takes over and swings behind CJ while he runs, as on the PS2. Off: the camera stays where you left it. A gamepad always uses the game's camera (it already centres); Steady camera wins over this setting; not while aiming. Touch: same as `Camera follows the player`.

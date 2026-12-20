# CLEO scripts

PC CLEO scripts (`.cs`, `.cs3`, `.cs4`) are compiled script bytecode: the same instruction encoding as the game's own `main.scm`, plus a
set of extra commands that the CLEO library adds to the PC game. This build runs them without a converter: drop the file
into a mod folder and it starts with the game.

## Where scripts go

Any `.cs`, `.csa`, `.cs3` or `.cs4` file anywhere inside an enabled mod folder (Mod Loader style: `mods/<mod>/whatever/x.cs`, or a
`cleo/` subfolder) starts once a game is running (new game or loaded save). `.cs3` and `.cs4` are the script files of CLEO 3 and
CLEO 4: the same bytecode as `.cs`, so they go through the same loader; `cleo list` and the log name the flavour (`[CLEO4 script]`,
`kind=CLEO4 script`). CLEO 3 / 4 scripts that use a command the CLEO layer here does not have stop at that command with the reason
(see "Commands CLEO 4 has that are not here" below), never a crash. `.cm` files are custom missions: they do not start with the game
(see "Custom missions"). `.csi` files start only when asked: from
the **CLEO** tab of the trainer menu (F5 > CLEO: a switch per script, plus *Reload all scripts* and *Stop all running scripts*; Up / Down, Enter starts or stops, Esc closes; gamepad D-pad, Cross, Circle), with
`cleo start MOD/FILE`, or from another script with `0A92`. The list shows the file name without its extension, with
`_` and `.` as spaces. When a mod ships the same script as `foo.cs` and `foo.csa`
(PC and mobile builds of one mod), only `foo.cs` runs; of `foo.cs3` / `foo.cs4` next to a `foo.cs` or each other, the
newest flavour runs (`.cs`, then `.cs4`, then `.cs3`). `mods report` lists each script as "CLEO script".

Scripts are reloaded when a script file of a mod changes, when mods are enabled or disabled, and after `mods reload`.

**Loading a saved game.** When a game is loaded (from the boot menu or the pause menu) or a new game starts after the scripts
were running, every CLEO script is stopped and started again from the beginning, its audio streams removed: the same as CLEO
on the PC, which starts its scripts again on every load. A load is noticed when the player disappears and comes back, or
when the game clock jumps (it moves at most 300 ms per frame; a load puts the clock of the saved game in its place, which
also catches a pause-menu load that brings the player back at the same address). Scripts are not saved with the game.
`SA_CLEO_RESTART_ON_LOAD=0` keeps them running instead (their handles of peds and vehicles are stale after a load).

## How they run

Each script is a thread kept by the host: its instruction pointer, 32 local variables plus `TIMERA` / `TIMERB`, the
GOSUB stack and the condition state. Once per game frame, on the game thread, every thread whose `WAIT` is over runs
until it waits again:

- A command of the game itself is executed by the game's own script engine
  (`CRunningScript::ProcessOneCommand`) on a copy of the thread: the result is exactly what the game's scripts get.
- CLEO's extra commands and the thread control CLEO adds run in the host.

The script is never copied into game memory and never joins the game's own script list, so it cannot disturb the
missions, the save game or the game's 96 script slots.

## Safety

- **Known commands only.** The operand list of every game command (`0000`-`0A49`) is read from the game's own code when
  scripts first start (about 0.1 s; `tools/cleo_arity.py` does the same from an ELF file): each command handler is run
  in a small MIPS interpreter that counts its operand reads and follows the values into handle and model lookups. The
  table `src/game/sa_cleo_opcodes.inc` adds names, details and refusals and lists CLEO's own commands. Commands whose
  handler moves the instruction pointer itself (value lists, jumps; 10 of them) must be in the table, and all 10 are.
  Three cutscene commands (`02E7`-`02E9`) cannot be read in a running game and have no row: `cleo log` names such commands at
  the start. Any other command
  stops that script, with one log line that names the mod, the file and the opcode (`cleo log`). The game keeps running.
- **Reading and writing more than 4 bytes.** `0A9D` / `0A9E` with a size above 4 read or write that many bytes from the
  variable on, as CLEO does (a DYOM mission file holds whole arrays of 100 numbers). The bytes must stay inside the
  variables; `SA_CLEO_FILE_BLOCKS=0` goes back to 4 bytes at most.
- **File names.** A name a script gives in 8-bit text (PC scripts often use Windows-1251, e.g. a Russian `.ini` name) is
  read as Windows-1251 when it looks like Cyrillic, else as Latin-1, and a `\` is a folder separator. A file system
  error inside a command stops only that script (`cleo log` names it); before, it could end the game on Windows.
- **Checks before a game command runs.** Ped / vehicle / object handles must be live (a stale handle is passed on only
  to the commands whose code checks the pool lookup for null, found by running each handler once more with every lookup
  failing: 173 commands), model ids must exist, special characters (`023C`) must be models of this game, the player
  number must be 0 or 1, local variables must be 0-33, array indices inside the array, jump targets inside the file,
  GOSUB depth at most 8. Weapon types that do not exist are skipped (logged).
- **After a game command** the number of operand bytes the game read is compared with the table: a mismatch stops the
  script (a table error can never make the thread run off into operand bytes).
- **Global variables.** A script may read the game's global variables (`$PLAYER_CHAR`, `$PLAYER_ACTOR` ...). Writing
  one is allowed for a mod's scripts unless the player revoked it for that mod ([MODS.md](MODS.md) "Script access");
  with `SA_MODS_ALLOW=0` it stops the script unless `mod.ini` says `permissions=cleo_globals` (or `SA_CLEO_GLOBALS=1`).
- **Instruction budget.** A thread runs at most 4000 instructions per frame (`SA_CLEO_STEPS`); a loop without `WAIT`
  is continued next frame instead of freezing the game (logged once). All CLEO threads together get 4 ms of a frame
  (`SA_CLEO_FRAME_MS`). At most 64 threads alive at once (`SA_CLEO_MAX_THREADS`); scripts that find no free
  thread wait and start when others end (ended threads do not count). Scripts of mods without models or textures (CLEO
  packs) start before scripts bundled with model packs. The log names the waiting scripts.
- **Peds, vehicles and objects.** The peds / vehicles / objects scripts create are counted. All CLEO scripts together
  may have about 2/7 of the ped pool (40 of 140), 1/7 of the vehicles (20) and 1/6 of the objects
  (`SA_CLEO_MAX_PEDS`, `_VEHICLES`, `_OBJECTS`), and a creation never takes the last free slots of a pool (20 peds,
  10 vehicles, 60 objects stay for the game). A creation command that would pass either stops its script with a log line
  and a toast instead: the game's own creation code would use the NULL of a full pool and stop the game thread.
  `SA_CLEO_ENTITY_GUARD=0` turns this off.
- **Cleanup.** When a script ends or is stopped, what it created and did not delete is marked as no longer needed (as a
  mission's cleanup does): it stays in the world and the game removes it later like its own peds and cars.
  `SA_CLEO_RELEASE=0` keeps it for ever (the old behaviour; a pack that spawns helpers again and again fills the pools).
- **Markers and coronas.** The game tells coronas and markers apart by the place of the command in the script. All CLEO scripts run
  from one copy, so each such command gets a place of its own there; without it two of them were one corona that jumped between
  the two spots (`SA_CLEO_PLACES=0`: old). The game has room for 16 red markers (`03BC`) and no check; a script that asks for one
  more is stopped instead.
- **The player is given back.** A script that is stopped by a fault, by hand, by a reload or because its mod was switched off
  cannot close its own menu any more. What it still holds is undone for it (`src/game/sa_cleo_holds.h`): menus it opened, locked
  controls and single buttons, a frozen player, black bars, a faded screen, stopped game time, a camera it moved,
  red markers (`03BC`), on-screen timers and counters. Each one is a
  line in `cleo log` ("gives back what it held of the player"). What another script gave back meanwhile is left alone, and a script
  that ends by itself (`004E` / `0A93`) keeps what it set, as on the PC. `SA_CLEO_UNDO_HOLDS=0`: off.
- **A PC script's own version test.** PC compilers write the endless loop `while true` (and `return_true`) as `0485 IS_PC_VERSION`.
  The console game answers false, so such a script left its main loop in the first frame and fell into whatever comes after it: a
  menu script opened its menu at once, others stopped with "RETURN without GOSUB". A PC script now gets true; a mobile script (`.csa`)
  and the game's own scripts get the game's answer. `SA_CLEO_PC_VERSION=0`: the old answer.
- **Fighting styles.** `07FE` with a style outside 4-16 froze the game; it is skipped and logged once.
  `SA_CLEO_MELEE_CHECK=0`: off.
- **Pads.** The console game has pads 0 and 1. A script that reads another pad (CLEO for Android uses pad 3 for its
  touch zones, e.g. the CALL PED scripts of CLEO Pack V2, "2+6") made the game read memory past its pads, so random
  memory could fire all such scripts at once. `IS_BUTTON_PRESSED` on such a pad is now false (logged once per script),
  `GET_PAD_STATE` / `GET_POSITION_OF_ANALOGUE_STICKS` stop the script. `SA_CLEO_PAD_CHECK=0`: off. Pad 3's buttons 1-9 (the Android touch zones) read the digit keys 1-9 here: hold `2` and `6` to fire the CALL PED scripts of
  CLEO Pack V2 ("2+6"); `SA_CLEO_PAD3_KEYS=0`: pad 3 stays false. Those scripts all share the one trigger, so install one at a time
  **Changing a key:** the player can give any key a script tests (`0AB0`, pad 3's digits, a `0ADC` word) another key or pad buttons, per script, in F5 > Mods > the mod > Keys (docs/MODS.md "Changing a mod's keys"); the script is not edited, this host answers the test with the player's key. A pad-3 zone and a `0AB0` test of the same digit share one change.
  (the CLEO tab has a switch per script): with all 38 on, "2+6" starts every one and the entity cap stops most of them.
- **Texture dictionaries.** `LOAD_TXD_DICTIONARY` (0390) of a `models\txd\<name>.txd` the disc does not have stops the script
  with a log line: the game's CD file open would wait for the file for ever and the game would hang on its first frame (PC
  CLEO mods bring their own PC .txd, which the console game cannot load anyway). `SA_CLEO_TXD_CHECK=0`: the command runs.
  Any other file a script or mod names that the disc lacks (a .txd through another command, a .dat / .ide / .img line ...)
  no longer hangs either: the game's file open fails with a `[sa-cdfile] ... is not on the disc` line (`SA_CD_MISSING_CHECK=0`: old).
- **Files.** File commands only reach files inside the mod folder (1 MB per file, 16 open files per script).

### PC memory compatibility

PC scripts often read the PC game's memory: `0A8D READ_MEMORY` at a PC address (`0xC81320` the weather, `0xB74494` the
vehicle pool, `0xB6F5F0` the player ped) or at a ped pointer from `0A96 GET_PED_POINTER` plus a PC structure offset
(`+0x540` health, `+0x484` "created by"). Those addresses do not exist in the console game. A small translation layer
(`src/game/sa_cleo_memshim.cpp`, on by default, `SA_CLEO_MEMSHIM=0` refuses these commands as before) maps them through
an explicit table:

- `0A96` / `0A97` / `0A98` give the console's own pointer of the ped / vehicle / object (0 for a handle that is not live);
  `0AEA` / `0AEB` / `0AEC` turn such a pointer back into a handle (-1 when it is not the start of a live entity).
- An address inside a live ped / vehicle / object is a field of it: the PC offset is looked up in the table and read at the
  console offset (CPed fields move by +0x38 / +0x40 on the console, CVehicle fields by +8). Tabled: position, matrix
  pointer, model, ped flags word, created-by, health, max health, armour, vehicle, weapon slots, active slot; vehicle
  colours, driver, passengers, health, door lock. The rows of an entity's matrix (read through `+0x14` first) and the
  pool structures (`objects`, `flags`, `size`) with their flag bytes read 1:1 (same layout).
- Known PC globals: the player ped pointers, money, the ped / vehicle / object pools, the weather types, the clock,
  `CTimer` time / step / scale / frame counter.
- `0AE1` / `0AE2` / `0AE3` (random ped / car / object in a sphere, "recursive") walk the console pools with a cursor per
  script: players are skipped, dead peds / wrecked vehicles when asked, the cursor starts over when nothing is left.
- A write (`0A8C`) into the PC program's code (0x401000 to 0x857FFF) patches PC machine code: there is nothing to patch here,
  so it is left out, logged once, and the script goes on. Reading code still stops the script. `SA_CLEO_CODE_PATCH=0`: such a
  write stops the script, as before.
- Writes (`0A8C`) only to whole fields of a short list, with a range check: ped health and armour (0-1000), vehicle health
  (0-10000), money, and an object's type byte (`CObject` +0x13C, console +0x138), where only the value 6 is taken: the game's own
  object creation stores that 6 for an object a script wants to keep. One entry of the PC's active cheats can be written too, 0 or 1:
  number 62, infinite oxygen (PC 0x96916E, console 0x88D73E; the same list in the same order, and the only code that reads the
  console's entry is the player's breath). The old and the new weather (`0xC81320`, `0xC8131C`, 0-22) and the colours of
  sand and mud skid marks (`0x8D5D7C`, `0x8D5D80`, the same table on both) may be written too. `0xB5F851` (a cutscene is
  loaded) reads the console's load state. Three numbers inside the PC's code, the sandstorm's colour (`0x72A835`,
  `0x72A83A`, `0x72A83F`), are kept by the host and handed to the console's sandstorm when it makes its particles
  (`SA_CLEO_PC_CODE=0`: not). Everything else is read-only.
- **Anything else stops the script**, with the address and the reason in `cleo log` (for example `0A8D READ_MEMORY refused:
  read of 0xC378D4 (4 bytes): PC address 0xC378D4 is not in the compatibility table`). Nothing outside the table is read or
  written, and native PC code (`0AA5`-`0AA8`, `0DDE`) is never called.
- **A script's own memory is its own**: labels, variables, the script structure and allocated blocks have addresses too
  (see "Addresses of a script's own memory" below).

`cleo memshim` lists what was translated and refused (counts), `cleo memshim table` the table. Tests:
`tools/cleo_memshim_check.py` (no game) and `tools/cleo_memshim_live.py` (hidden run, `tests/cleo/memshim.txt`).
Scripts that walk a pool with the PC entry size (`objects + i * 0x7C4`), read PC code or data the table does not have, or call
PC functions stay refused.

`permissions=cleo_any` (or `SA_CLEO_ANY=1`) lets game commands that are not in the table run without the checks above
(the game reads the operands itself). Use it for testing scripts: a stale handle in such a command can crash the game.

## Supported commands

Game commands (`0000`-`0A49`): every command in the table, among them waits, jumps, GOSUB, conditions (`00D6`), all
variable maths and comparisons, players, peds, vehicles, objects, models, weapons, health / armour, blips, groups, car
driving, text with the game's labels, time, weather, camera basics.

CLEO commands run by the host:

| Opcode | Command | Notes |
|---|---|---|
| 0A8E-0A91 | integer add / sub / mul / div | division by 0 gives 0 |
| 0A92 | start another script of the same mod | arguments go to its locals |
| 0A93, 004E | end this script | |
| 0A94 | start a custom mission (a `.cm` file) | see "Custom missions" |
| 0A95, 0A99 | save this script, set directory | accepted, no effect |
| 0A9A-0A9E | open / close / size / read / write file | inside the mod folder |
| 0AA0, 0AA1 | gosub / return if false | |
| 0AA9 | game version is original | true |
| 0AAB | file exists | inside the mod folder |
| 0AB0 | key pressed | Windows virtual-key codes, mapped to the keyboard / mouse |
| 0AB1, 0AB2 | CLEO call / return | own locals per call, return values, 32 levels |
| 0AB3, 0AB4 | shared variables | 1024, shared by all scripts |
| 0AB6 | coordinates of the marker on the map | x, y and 0 (the map has no height); false without a marker, and the variables stay as they are |
| 0ABA | end scripts by name | |
| 0ACA-0AD1 | print text / formatted text | shown as a toast at the screen edge |
| 0AD3 | format a string into a string variable | |
| 0AD4 | read values out of a text by a format | `%d %i %u %x %o`, `%f %e %g`, `%s`, `%[...]`, `%c`, `%*` (read and drop), widths. A text is cut to its variable. Gives how many were read; true when every variable got a value. `%n`, `%p` or more fields than variables stop the script |
| 0ADC | test cheat | the last letters / digits typed |
| 0ADE | the text of a key | labels of `0ADF` first, then the mods' texts and the game's in its language; cut to the variable (7 or 15 bytes), empty for an unknown key. String variables only |
| 0ADF, 0AE0 | add / remove a text label | the game's print commands show such labels as a toast |
| 0AEE, 0AEF | pow, log | |
| 0AAC-0AAF, 0AB9, 0ABB, 0ABC, 0AC0 | audio streams: load, play / pause / resume / stop, remove, length, state, volume, loop | `.mp3`, `.wav`, `.ogg` inside the mod folder (CLEO paths like `CLEO\x.mp3` are looked up next to the script and in the mod, ignoring case); mixed into the game's sound at the master volume |
| 0AC1-0AC5 | 3D audio streams at coordinates / an object / a ped / a vehicle | volume by distance to the player: full within 5 m, silent at 100 m |
| 00D8 | mission has finished | no effect on a CLEO script (logged once) |
| 0B10-0B1D | bit operations, modulo | |
| 0DD5-0DD7 | platform (2), game version (0), image base (0) | console / mobile CLEO commands |
| 0DD8, 0DD9 | read / write game memory | PS2 addresses, 32 MB bounds; writes need `permissions=cleo_memory` |
| 0DDC, 0DDD | mutex variables | |

Translated by the PC memory compatibility layer (see "PC memory compatibility" above): `0A8C`, `0A8D` (tabled addresses
only), `0A96`-`0A98`, `0AEA`-`0AEC`, `0AE1`-`0AE3`.
Refused (the script stops with the reason; these are the `Deny` rows of `src/game/sa_cleo_opcodes.inc`):

- PC memory: addresses outside that table (`0A8C`, `0A8D`), `0DD0`, `0AE9` POP_FLOAT.
- PC libraries and native calls: `0AA2`, `0AA3`, `0AA6`, `0AA8`, `0DDE`, and `0AA5` / `0AA7` with an address of the PC game.
- Game threads and missions: `004F`, `00D7`, `0417` (start), `0459` (terminate all scripts of a name); `0053` creates a second player.
- Not implemented: `0AB5`, `0AB7` / `0AB8` (gear count, current gear), `0AD2`, `0ADB` (vehicle model name), `0ADD` (spawn vehicle by
  cheating); `01C9` is a placeholder no compiler emits.

With `SA_CLEO_MEMSHIM=0` the translated commands (`0A8C`, `0A8D`, `0A96`-`0A98`, `0AE1`-`0AE3`, `0AEA`-`0AEC`) are refused too (the old behaviour).

### Addresses of a script's own memory

`0AC6` (label), `0AC7` (variable), `0A9F` / `0AAA` (script structure) and `0AC8` / `0AC9` (allocate, free) give a script a number
that stands for its own memory. `0A8C`, `0A8D`, `0D37`, `0D38`, `0D4E`, `0E28`, `0EE2`, `0EE3` and every command that takes a text
from a number variable understand it, also in another script of the same game (`src/game/sa_cleo_ptr.inc`). A label's bytes can be
written: each running script has its own copy of its file. Limits: 1 MB a block, 8 MB for all scripts. The blocks of a script that ends are freed.
An address outside the script's memory stops the script.

### Urbanize

The mod *Urbanize* (Junior_Djjr, MixMods) starts its scripts with a Windows library of its own, which cannot run here. This version does
that library's job itself (`src/game/sa_cleo_urbanize.cpp`): it reads the mod's lists (`CLEO/Urbanize/*.dat`, also the ones you add),
starts the script of a place, an object or a person when it is near, and answers the functions the scripts ask for (`0AA4`, `0AA5`,
`0AA7`). It was written from the mod's own lists and its author's page for modders. No other mod has code of its own here; this one
does nothing without its library. At most 48 scenes run at once, and no new people are made while half of the game's places for
people are taken by scripts. `SA_CLEO_URBANIZE=0` switches it off.

Street scenes (`NODE`, the two people who chat on a pavement) start a few metres behind a person walking 30-100 m away, where the
library would take a point of the paths for people; the ones that ask for a kind of zone (`SWEEP`) do not start.

Missing: things carried in a hand or worn (phones, cigarettes, bottles, umbrellas) are not drawn, leaning on
walls (`LEAN1`) does not start, the gas station and broken-down car scenes stop at `0E5B` / `0EF9` / `0EF8`, and scripts that need a command from the list below end at that command. Known to stop: the chauffeur and the car
repair scene (`0EF8`), basketball (`0E6F`, after the players have come), some taxis, the gang meeting and some of the beach (PC game functions and memory that have no stand-in here). With Game
memory at 64 MB the game hangs while it loads the 16,172 props; 256 MB, the default, is enough. A scene that stops by a fault
writes one line in `cleo log`; no message is shown.

### CLEO+ and plug-in commands

Many PC mods need commands that plain CLEO does not have: CLEO+ (`0Dxx` / `0Exx` / `0Fxx`), the ini plug-in (`0AF0`-`0AF5`) and the
game's own switch tables (`0871`). Those listed here run on the host (`src/game/sa_cleo_plus.cpp`, table
`src/game/sa_cleo_plus_opcodes.inc`, check `tools/cleo_plus_check.py`, over a fake script environment, and the hidden run
`tools/cleo_plus_live.py` with `tests/cleo/plus.txt`). Behaviour follows the public command lists, not any plug-in's code: names,
operand order and one-line descriptions from the Sanny Builder Library (`sa.json` of github.com/sannybuilder/library; the repository
states no licence, so nothing of it is copied or kept here: only ids, names and behaviour, written again) and the CLEO+ readme. Where
the lists say nothing (what a list does with a repeated value) the choice is written in the table.

| Opcode | Command | Here |
|---|---|---|
| 0871, 0872 | SWITCH_START / SWITCH_CONTINUED | the case value picks the label; no match: the default label, or the line after the table; 75 cases at most |
| 0AF0-0AF5 | read / write int, float, string in an ini file | file inside the mod folder (1 MB); section and key any case; a missing file or key: the test is false and the result is 0 (or ""); a write keeps the other lines |
| 0AE4, 0AE5, 0B00, 0B01, 0B04 | folder exists, make a folder, delete a file, delete a folder, copy a file (CLEO 4) | inside the script's own mod folder; the test says whether it worked; a copy replaces the file and is at most 16 MB; the mod folder itself is never deleted. `SA_CLEO_FOLDERS=0`: refused as before (and an ini write may then land in another mod that has the file) |
| 0E72-0E7D | lists: create, delete, add, remove value / index / range, size, value by index, reset, string entries | 64 lists a script, of 16384 entries at most; another script may use a list whose number it was given, until its maker ends; removing a value removes every copy; an index outside the list stops the script |
| 0EEA, 0EEB, 0EEC, 0EE4-0EE9 | LOCATE_xxx_DISTANCE_TO_xxx | true when the 3D distance of the two positions is at most the radius; an entity that is not live is false |
| 0EBE | LOCATE_CAMERA_DISTANCE_TO_COORDINATES | the camera matrix position |
| 0E3D | IS_KEY_JUST_PRESSED | true on the first check that sees the key down after a check that saw it up (a script that checks every few seconds sees a held key as new each time) |
| 0E40 | GET_CURRENT_HOUR | the game clock |
| 0E1D | IS_ON_MISSION | the main script's ONMISSION variable |
| 0E4D, 0EBC | RANDOM_PERCENT, random int with a seed | own generator; same seed gives the same value |
| 0A4A | GET_PC_MOUSE_MOVEMENT | 0, 0: there is no PC mouse look here |
| 0A4B | IS_PC_USING_JOYPAD | true when a gamepad or the touch controls were used last, false after the keyboard or mouse: many scripts pick their key or their pad button by it |
| 0EFE | GET_LOADED_LIBRARY | 0 and false: no PC plug-in (`.asi` / `.dll`) is ever loaded here. Two exceptions: `cleo+.cleo` (only its `GetCleoPlusVersion` can be called) and the library of Urbanize, for that mod |
| 0D37, 0D38, 0D4E, 0E28, 0EE2, 0EE3 | read / write structure fields | PC offsets, through the PC memory table above; the script's own memory directly |
| 0D2E, 0D2F | SET / GET_SCRIPT_VAR | variables 0-33 of a script by its structure |
| 0E14-0E19 | extended variables of people and cars | gone with the person or car |
| 0E0A, 0E0B, 0E08, 0E09 | is / becomes the script's own person, car | |
| 0EA7-0EA9, 0E13 | all people, cars, objects one by one; what an entity is | |
| 0E42, 0E43, 0E46, 0E47, 0E49, 0E4B, 0E4C, 0EAB, 0ECB | what a person is doing | by the PC's task numbers, which the console game shares |
| 0D39, 0EA4, 0EB1, 0EB5, 0EBA, 0EC8, 0EC9, 0EFA | health, fire, kind, last damage, model's kind, number for random choices, fear | 0EB5: the part of the body is always 3 and the strength 1 |
| 0E01, 0E32, 0EB4, 0D3A | object, positions without the game's extras, free line between two points | done by the game's own commands; 0D3A gives the end of the line as the point |
| 0E9C, 0F17, 0E12, 0E26, 0ABE | model by name, kind of car, fire weapon, engine on | |
| 0D59, 0E04, 0E06, 0E6C, 0E41 | weather, next weather, rain, day / night, minute | |
| 0E1F, 0E27, 0E45, 0EF3, 0EF7 | easing, angle, every Nth frame, in-between value, limit | |
| 0E2E-0E31, 0E37, 0F00-0F04 | things drawn on a person or object | accepted, **nothing is drawn** |
| 0E24, 0E44, 0E93, 0E97, 0EAC, 0E21, 0E2C, 0F0F, 0ED0, 0ED5 | small extras | accepted with a fixed answer, see the notes in the table's file |
| 0E25, 0EB7 | IS_ON_CUTSCENE, IS_ON_SCRIPTED_CUTSCENE | **always false**: this version does not read the cutscene state, so a script that waits for a cutscene to end does not wait |

Not here, on purpose, because they need the PC game's memory layout or call PC code: `0AA2`, `0AA3`, `0AA6`, `0AA8`, `0EF8` (model
info), `0E5B` (dummy positions). A script that reaches one stops with one log line. Not here for lack of time or of a verified game
address: `0D3C`, `0E33`, `0E6F`, `0E7F`, `0E84`, `0E9B`, `0E9E`, `0EFC`, `0F0A`, `0F16` and other rare ones.

**Before you install: which commands a script needs.** `python3 tools/cleo_opcodes.py FOLDER --library sa.json` lists, per script
and per mod, the commands the script needs that this build does not have, and the order in which adding them would make the most
scripts run completely (the game's own operand table is computed from your ELF; the tool says so loudly when it cannot find it,
because without it every script looks as if it stopped at its first command). `mods report` (and the Mods page) says the same for each
CLEO script in one line: "Needs commands this version does not have: NAME, NAME (the script stops at the first one it meets)".

### Commands CLEO 4 has that are not here

An opcode that is not in the table (checked against the tables: `0ABD`-`0ABF`, `0AD5`-`0ADA` string files and file seek,
`0AE6`-`0AE8` file search, `0AED`, `0AF6`-`0AFF`, `0B02`, `0B03`, `0B05`-`0B0F`, `0B1E` and up, plus CLEO 4.4 / 5 additions and most CLEO+ commands) stops that script
with one log line, for example `opcode 0AE6 is a CLEO command this build does not have (...): not supported`. The game keeps
running and the other scripts too. `tools/cleo_survey.py` lists such commands for a file before you install it.

### Scripts that cannot work here

Seen with the scripts of the 20th Anniversary pack; the reason is the same for any script that does this.

| Script | Why |
|---|---|
| Reload Mod | Loads a PC library (`0AA2`) and calls it. |
| RadarZoom | Reads and rewrites the PC game's radar code (0x586C9B and others). |
| Amazing Screenshot | Rewrites PC code (0x53BF8A) and calls Windows libraries. |
| Clever Trams | Rewrites PC code (0x6F7863) and calls PC functions. |
| Dynamic Tram Signs | Needs the PC layout of a running script (`0A9F`) and calls PC functions. |

### Custom missions

CLEO's `0A94` starts a custom mission, a `.cm` file (the same bytecode as `.cs`), by name (`0A94: "name"`) or number (`0A94: 1`),
with arguments that arrive in the mission's local variables like `0A92`'s. Here it works from a CLEO script (`.cs`, `.cs3`,
`.cs4`, `.csa`, `.csi`): the file `name.cm` is looked up next to the script, in the mod (`CLEO_Missions/name.cm`,
`cleo/CLEO_Missions/`) and then anywhere in the mod folder, case does not matter, and it runs as one more CLEO thread
(`cleo list`: `kind=custom_mission`). One custom mission runs at a time; a second `0A94` while one runs is logged and does
nothing. It is **not** a game mission: the game's mission state (`$ONMISSION`, the mission cleanup, the mission text, saving) is
not started, so a `.cm` that sets its own flags needs `permissions=cleo_globals` like any script that writes the main script's
globals; `00D8` (mission finished) has no effect, `004E` / `0A93` end the thread, and what it created is released like any CLEO
script's. `.cm` files are only started this way (or by hand with `cleo start MOD/FILE`). **Not supported**: `0A94` issued by a
`main.scm` thread (see below) and CLEO's mission launcher menu.

### CLEO commands in main.scm

A mod that replaces `main.scm` (DYOM, for one) can use CLEO commands in the game's own script threads. They run in the CLEO
layer, one at a time; every other command still runs in the game's script engine. `SA_SCM_CLEO=0` turns this off (such a
script then stops at its first CLEO command, as before). `cleo scm` on the control channel says how many commands ran and
failed; a command that fails is logged once and skipped.

- Memory: `0A9F`, `0A8C`, `0A8D`, `0AC8`, `0AC9` work on the thread's own script space, variables and allocated blocks
  (1 MB in all). Any other address goes through the "PC memory compatibility" layer.
- The marker on the map: `0AB6`, as for CLEO scripts.
- PC calls: only the string copy, `CHud::SetHelpMessage` and `CText::Get` (1.0 and 1.01 addresses) have stand-ins.
- Text and files: string-file and formatting commands, `0ADE` to `0AE0`, `0AD3`, `0AD4`, files inside the mod's folder.
- Refused: `004E`, `0A92`, `0A93`, `0A94`, `0AA0`, `0AA1`, `0AB1`, `0AB2`, `0ABA` (they would end or branch a game thread).
- Typing: keyboard reads (`0AB0`) work as for CLEO scripts. When the player last used a pad or the touch screen and the
  script waits for typed text or a number (it polls Enter and Backspace with the letters or digits), the game's on-screen
  text form opens and its answer is typed into the script. `SA_SCM_TEXTFORM=0`: keyboard only.

### DYOM (Design Your Own Mission)

DYOM is not part of this project; download it from its authors and add the zip in the launcher. The installer lays out
a PC "mission pack" folder (any folder with a `scr.scm` in it):

| In the download | In the mod folder |
|---|---|
| `scr.scm` | `data/script/main.scm` |
| `script.img` | `data/script/script.img` |
| `text.gxt` | `text/american.gxt` |

A pack of saved missions is added the same way, as a mod of its own: `DYOM1.dat` ... move to the mod's root (their sound,
`SD/`, is there already). A `main.scm`'s threads read a file that is not in their own mod from the other switched-on mods;
they write only to their own, so a mission saved in the game goes into the DYOM mod and the pack is not changed.

A replacement `main.scm` has its own memory card, so the story saves stay untouched.

## Commands

- `cleo owned`: every person, car and object the scripts made, with its place.
- `cleo list`: every thread, running / waiting / ended / stopped (and why), instruction counts.
- `cleo log [N]`: the last N log lines (loads, stops, refused commands).
- `cleo reload [MOD]`: restart all scripts, or the scripts of one mod.
- `cleo start MOD/FILE`: start a script file (`.csi` scripts and `.cm` missions are started this way).
- `cleo stop MOD[/FILE]`: stop scripts.
- `cleo shared`: the CLEO shared variables that are not zero.

`SA_CLEO=0` turns the CLEO layer off (`.cs` files are then reported as not loaded). `SA_CLEO_ARITY=0`: only the
hand-written table (no operand lists from the game's code); `SA_CLEO_AUDIO=0`: audio streams stay silent;
`SA_CLEO_MENU=0`: no CLEO tab.

## Tools

- `tools/cleo_survey.py DIR...` reads compiled scripts and reports, per file, the commands it uses and whether it would
  run. Its answer follows the game's rules: a write to a global variable is allowed (it is named, because you can forbid it per mod),
  and `0A8C` / `0A8D` are looked up in the memory layer's own table (`--opcodes` for a histogram, `--list` for the decoded instructions). Commands that are not in the table are
  skipped by guessing their operand count; the guess is printed.
- `tools/cleo_arity.py ELF OUT.txt` writes the operand table of the game's commands (what the game reads at start-up);
  `tools/cleo_survey.py --arity OUT.txt DIR` then decodes every game command as the game does.
- `tools/cleo_holds_live.py` runs two self-made scripts (`tests/cleo/menu.txt`, `holds.txt`) in a hidden game: a menu opens only with
  its key or button and closes again, and a stopped script leaves no menu and no locked player. `--old` runs it with both switches off.
- `tools/cleo_asm.py SOURCE OUT.cs` assembles a small text listing into bytecode (`--tone x.wav` writes a test sound);
  `tests/cleo/selftest.txt` is a self-test of the layer (results in `cleo shared`), `sandbox*.txt` check the refusals,
  `audio.txt` plays a sound file.

## Limits

- A special character (`023C`) must be a ped model of the disc or a new ped model that an enabled mod ships (an archive or a
  loose skinned `.dff`: it gets a console stand-in and the host drawer draws the PC model on it, [MODS_IDS.md](MODS_IDS.md)
  "Using a new ped"). Any other name stops the script at `023C` with a log line (the check is in `sa_cleo.cpp`).
- Many PC scripts write the main script's global variables (mission flags and the like). They may (see "Safety"), but the PS2 game's main script may use a global for something else than the PC's.
- No drawing commands of CLEO plug-ins (CLEO+ render objects, SAMPFUNCS ...); `.cm` custom missions run as CLEO threads, not as game missions (see
  "Custom missions"). 3D audio has distance only, no panning.
- Scripts are not saved with the game (CLEO's 0A95 is accepted and ignored); they start again after a load.

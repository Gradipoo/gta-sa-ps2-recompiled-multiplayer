# Mods: map mods and new objects

Status: PC map mods' IDE and text IPL files are rewritten to the PS2 model ids by model NAME, and PC mods that add NEW OBJECTS
(models the disc has no name for) are placed by their own IPL. Both on by default (`SA_MAPMODS=0` turns everything here off,
`SA_MAPMODS_OBJECTS=0` only the new objects). The switches and control commands are listed at the end.

## Why ids are rewritten

A PC map mod's IDE and IPL files use the PC game's model ids. The PS2 game numbers its models in its own order (LAe's
`laeskateparkLA` is 5390 on the PC and 5310 on the PS2), so a PC `inst` line would place another model. The model NAMES are the
same. The mods layer rewrites the id of every `objs` / `tobj` / `anim` / `2dfx` / `hier` IDE line and every text IPL `inst` line
by the name (`src/game/sa_mapmods.cpp`): a name the disc has gets the disc's id, so a mod IDE line changes that model's
draw distance and flags as the mod meant, and an IPL line places that model. A binary (`bnry`) IPL cannot be rewritten (no names) and is left out (see below).

## New objects

A mod IDE `objs` line for a name the disc does not have adds an object when the mod ships a model the game can load:

1. **Id.** The mod's own id when the disc leaves it free (below 15080), else the lowest free slot (the PS2 table has 394 free
   slots, the default build 6294 with its 5900 wide ids; ids a new vehicle took are kept; `SA_WIDE_IDS=0` or a build with `SA_ID_EXTRA=0` keeps to the disc's 394). The merged IDE and every IPL get the PS2 id. Log: `newids notes` ("object NAME (MOD):
   id 19200 -> slot 3136").
2. **Model file.** A `.dff` of the name, loose or in a mod archive (`.img`), PC or PS2 format, not a skinned (ped) model. A PC
   `.dff` gets a console **stand-in**: a one-atomic map object of the disc (donor `kmb_ramp.dff`, `SA_MAPMODS_OBJECT_DONOR=dff[:txd]`
   for another), mesh packets tagged with a hash of the new name, put into `MODELS/MODADD.IMG` under the new name. The host
   drawer draws the PC model wherever the game draws the stand-in, as a map object ("MODS.md" PC-format files, `worldobj list`).
3. **Dictionary.** The IDE line's texture dictionary must be on the disc, or a `.txd` of that name must be in the mod (loose or
   archive). A PC dictionary gets a console stand-in dictionary (the donor's) in `MODADD.IMG`; the PC dictionary itself is what the
   host drawer reads textures from (offered under each object's own name too, so the object's own dictionary comes first).
   A PC dictionary named like a disc dictionary is used by the host drawer only (the game keeps its dictionary).
4. **Store.** The game's model-info store for `objs` lines (`CModelInfo::AddAtomicModel` 0x28B9C0) holds 13980 entries and the
   disc's IDE files use 13899. Past 13980 the entries come from a block of the game heap (`kExtraAtomicModels` = `max(512, W + 512)`,
   `SA_NEWIDS_ATOMS_MAX` overrides), built with the game's constructor, as for new vehicles ("MODS_IDS.md").
5. **Name lookup.** Collision files bind to models by name (`CModelInfo::GetModelInfo(name)`); the game's precomputed name table
   (0x28B910) does not know new names, so the lookup falls back to the new vehicles' and new objects' names
   (`modelInfoByTableHook` in `sa_newids.cpp`). `newids objects` lists each new object's id and model info address.

**Damageable and timed objects.** The game's stores for them have no bound check either: 70 damageable objects and 169 timed ones
(`CModelInfo::AddDamageAtomicModel` 0x28BA40, `AddTimedModel` 0x28BAC0; the disc uses 69 and 160). A map pack that gives more of its `objs` / `tobj`
lines to them (Proper Fixes with the PC game's whole map) made the 71st call jump to address 0 and ended the game a few seconds after
start. Past the disc's entries they now come from a block of the game heap (512 each, as for objects); when that is full too, the model is
skipped and `mods report` ends with a line `limit: N damageable objects skipped, no room ...` (the same for objects, peds, vehicles).

**Dictionary files the game does not have.** A PC map pack's `txdp` lines give dictionaries of the disc a parent that is only in the
mod, as a PC `.txd` (`dynsigns, properf_dynamic`), and some of its `objs` lines move a disc model to such a dictionary. The game makes
an empty slot for the name and, when the area is loaded, asks the disc for it: archive 0, sector 0, no sectors. That read fails and is
tried again for ever, behind "Error reading the disc". Such names are taken out before the game sees the file: the dictionary keeps its
disc parent (or none), the model its disc dictionary (a new one gets `generic`), and `mods report` says `N lines use texture
dictionaries the game has no file for (...)` at the mod's file. Textures that are only in those PC parents are not shown.
Checks: `python3 tools/mods_txdfile_check.py` (no disc), `tools/mods_txdfile_live.py` (hidden game, a mod made from your disc's names).

Not supported: `tobj` (timed) and `anim` lines of new names (the game's stores for them have 9 and 16 free entries), skinned models
as objects, binary IPLs, ids above 15079 (they are remapped), more new models than there are free ids (6294 in a default build, 394 with `SA_ID_EXTRA=0`). A line that cannot be
added is left out of the IDE and its `inst` lines out of the IPL (the LOD indices of the lines after it are corrected).

## The mod's own data files

A mod's `.ide`, `.ipl` or `.col` that no disc file of that name matches (`Fr_kl.IDE`, `ProjectProps.ide`, a placement `.ipl`,
`cc_fr.col`) is served as a **new disc file** `DATA/MAPS/MODnnn.IDE` / `.IPL` / `.COL`, the way `MODADD.IMG` is, and the merged
`gta.dat` gets a line for it: `IDE` lines after the last IDE line (before the IPLs), `COLFILE 0` lines after them, `IPL` lines
after the last IPL line. COL3 / COL4 files become COL2 (`sa_modconv`); the ids of IDE and IPL lines are rewritten as above.
`.col` entries of a mod's own archive (Project Props' `Pp.col`) are served and loaded the same way.

Which files load follows the PC game's Mod Loader: a mod with a `gtadat.txt` or `loader.txt` (`IDE path`, `IPL path`,
`COLFILE 0 path`, `IMG path` lines) loads only the files it names (Project Props' optional `Graffiti.ipl` is commented out
there, so it stays off); a mod without such a list gets all its IDE, IPL and COL files. `mods report` lists them as Loaded.

## What the game's own loaders needed

- **COLFILE entry buffer.** `fileload.nm` 0x8923a0 (the `COLFILE` line) reads each collision entry's body into a static 32768-byte
  buffer (0x89BB80, address baked into the overlay code) with no bound check; the game heap follows it, so an entry over about 32 KB
  overwrote the heap and the load stopped at "Loading MODnnn.COL". The mods layer now hooks the loader's file read (0x233250, called from
  0x892434) and its collision parsers (0x3C7B20 COL2 / 0x3C7D70 COL1): an entry body larger than the static buffer is read into a 1 MB block
  of the game heap (operator new 0x101700, made once, logged `COLFILE big-entry buffer`) and the parser gets that address (it copies the
  data into its own allocations). Entries up to about 1 MB are kept (`SA_MAPMODS_COL_MAX=n`), so Franklin House's shell (parts up to
  about 160 KB) and the 22 big Project Props entries are solid. `SA_MAPMODS_COL_BIG=0` = the old behaviour: no hooks, entries over 32000
  bytes taken out of the file and listed in `newids notes`.
- **No collision model yet.** The same loader, for a model info without a collision model, allocates one but leaves the register
  that should hold it as the caller had it (the path in the `gta.dat` text): the entry's data went into the text buffer and the
  model stayed empty. A new object with an entry in a mod's `.col` gets an empty collision model when its model info is made
  (`addAtomicModelHook`: operator new 0x12BF50, constructor 0x12BE60, `SetColModel` 0x290420, as the loader does it), and the loader
  fills it.
- **Free ids.** New models take free slots from 612 up (below are peds, weapons and the vehicle range 400-611); the disc's IDE
  files leave 394 free slots, and the default build's wide ids 5900 more (6294 in all; 394 with `SA_ID_EXTRA=0`).
- **Pools.** A mod that replaces the city's text IPLs wholesale (LS Property Pack replaces LAn, LAn2, LAhills, LAe2 ... with about 2150 `inst`
  lines) puts every building and LOD of the area in the world at boot (the disc keeps them in stream IPLs); each entity takes a node of
  the sector lists it overlaps, a hill road or LOD dozens. The game's `CPtrNodeDouble` pool (6000 raised, 2800 on the PS2) was full
  (`[sa-limits] ptr nodes (double) pool full`, thousands of lines, then a crash). LAhills.IPL alone needs about 30000 nodes; the pack
  33600 in all (and the single pool grows from 48600 to 71600, with Franklin House 110300). The pools now get 48 double and 24 single
  nodes (16 bytes each) per mod `inst` line on top of the level's size (`sa_limits.cpp`; the pack: about 4 MB of the heap's 35 MB
  free). `SA_LIMITS_MODS=0` turns it off, `SA_LIMITS_PTR_DOUBLE=n` sets the double pool.
- **Binary IPLs.** A `bnry` IPL (the pack's 14 `*_stream*.ipl` laid over gta3.img / gta_int.img entries) carries PC model ids and no names:
  nothing can translate them to the PS2 ids, and over the disc's streams they place other models. They are left out (reported as
  "binary IPL, PC model ids", the disc's stream stays); the text IPLs and IDE / COL files of the pack are used. `SA_MAPMODS_BNRY=1`
  serves them as they are (old behaviour).

## Checked with real mods (hidden runs, quick build)

| Mod | Result |
|---|---|
| Stunt map in Los Santos (`LAe` / `LAn2` ide + IPL replacing the disc's) | 293 of 293 IDE and 377 of 377 IPL names are on the disc: ids rewritten by name, no new slots. The PC map's ramps stand where the mod put them (e.g. 1664,-1230,235); the control run has nothing there. Solidity not checked. |
| The lost island (6 IPLs + its own `gta.dat`) | The mod's IPLs are new disc files; its `gta.dat` lines for files the disc lacks are dropped (they made the game search `\DATA\THE LOST.IPL` forever at boot). 1519 placements, all names on the disc: the island (mesa, trailers, houses, windmill) is drawn near Santa Maria beach (about -100,-1800 to 50,-2200). Collision: see "Collision of placed disc models" (without it half the placements had none). |
| Project Props, Franklin House | see "New objects" above |
| Skatepark Remastered (PC dff / txd replacing disc models, `lae_5.col`) | boots, goes through the PC model replacement path; not visually verified (dark scene) |

## Collision of placed disc models

The game streams collision by area: the disc's `gta3.img` holds about 200 collision files, each a collision slot with a rectangle of
the world, and a slot is requested only while the player is inside its rectangle (rectangles come from a table made for the disc's own
placements). A map mod that places disc models where the disc does not (the lost island puts desert rocks, jetties and stairs off the
Santa Maria beach) was drawn, but the slots of those models stayed unloaded there: the player walked through half of it (hidden test,
1320 outdoor placements: the ground height differed from the run without the mod at 680, 52 %; models of always-loaded files had
collision, those of area files such as `countn2_11` 1 of 19, `sfxref` 0 of 22, `laxref` 1 of 19 did not).

While the player is within 120 m (plus a 150 m margin around the placements, grouped by 250 m cells) of an enabled mod's placements
(`src/game/sa_mapcol.cpp`), the slots of the placed models get one more reference, which makes the game's own per-frame loop request and
keep them; the reference is given back 4 s after the player is farther than 260 m. After: 1320 of 1320 placements differ, a stair that
gave the seabed (-61 m, CJ swam under it) now gives its top (25.9 m, CJ stands on it). About 55 more collision files are loaded near the
island (24 slots loaded at the spawn, 79 at the island, 21 back in Los Santos) and the streaming memory runs fuller there: a sweep of the
whole island raised the model memory setting by 8 MB (`drawdist` message) on a 128 MB game. `SA_MAPCOL=0` = the old behaviour, `mapcol`
(control command) lists the groups and which are held.

A mod's version of one of those files is served in the disc file's place and is often shorter (the shadow meshes are left out). The
loader reads zeros behind the last entry: 2 KB of them or more mean "not loaded yet" to it, so it read the file again every frame, with new
memory for every model each time, until the game's memory was full (Proper Fixes' `gen_int5_2` and `int_veg_1`, about 15 s after a casino's
door). The rest is now filled with one entry that belongs to no model (`SA_MODS_COLPAD=0`: zeros, as before), and a model that is read again
gives its old data back first (`SA_COL_RELOAD_FREE=0`: as before). `drawdist` shows `colparse=read/over old data/on`.

**Bounds before the model enters the world.** The game files every map entity into the world's 50 m sectors by its model's bounding
box, and tests collision only for what is filed where you are. While the level loads, a model whose collision is in an area file still
has the disc's box. A mod that gives a small disc model a large shape (The Dark Knight Begins turns `tiny_rock`, 1 m wide, into a
170 m cave) was therefore solid only around its origin. Now the box of the mod's own collision entry is put on such a model before the
entity is added (`SA_MAPCOL_BOUNDS=0`: as before; `mapcol` shows `bounds_set`). Hidden run, 3007 downward probes over that cave and the
manor: 1349 missed the mesh before, 1 after (at an edge).

## A mod IPL that replaces a disc IPL keeps the disc's order

The disc's stream IPLs name a building's LOD by its index in the area's text IPL (`LAE.IPL` ...). A PC copy of that file (a retexture such as
JeffersonRetextured ships `Data/LAe.IPL`) has other entries inserted, so the indices move and buildings were paired with other buildings'
LODs. When at least half of the disc's `inst` lines are in the mod's file (same name, within 0.5 m), the mod's file is written with the disc's
lines at the disc's indices and the mod's other lines after them (LOD indices of the mod's lines follow). An object the mod moved further
than that takes the place of the nearest unmatched disc line of the same name, up to 10 m away (before, it stood there twice: at the old
place and at the new one). `SA_MAPMODS_IPLALIGN=0` = as shipped.

## More IPL files than the disc has

The disc's `gta.dat` names 52 IPL files, 30 of them with `inst` lines, and two tables of the game's loader have room for little more.
`MODELS/CINFO.BIN` holds a list of small model fixes per file, taken by a running file number: for a mod's file the game read a range nobody
wrote and applied it through any pointer (Proper Fixes + Urbanize add 14 files: "guest fault ... JALR target 0x0" in the first game frame; six
more files happened to work). Files past the disc's 52 now get no such list. The table with the placed entities of each file has 40 places;
places past it are kept outside the game's memory, so a set of mods can add any number of IPL files with placements. `SA_IPL_FILES=0` = the
game's own code. Check: `tools/mods_iplfiles_live.py` (hidden game, 20 made-up IPL files).

## Saves and map mods

A save has the PS2 format with and without mods. It has no names for things of the map: a script's hidden or swapped building is its place
in the building table, a spray tag its running number, and both follow the order of the text IPL lines. So a map mod could shift them, and
one more tag was worse: the tags' block has one byte per tag, the game reads as many as the map has now, every later block then starts at
the wrong byte, and the game drops the save and starts a **new game without a word**. Proper Fixes did this with one tag lowered by 0.58 m,
counted twice (101 tags, a save has 100).

Now the disc's placements keep the disc's places, and the mods' own lines (marked while the mods' files are read) go to the far end of the
tables. A save made without a map mod loads with it on, and the other way round (`src/game/sa_mapsave.cpp`):

- Spray tags a mod adds are scenery: they cannot be sprayed and are not saved (one log line says so).
- The number of tags is read from the save itself, so a save with another number of them loads: what has no match is skipped, with one log
  line. Saves made up to 0.1.1 with such a mod on are matched tag by tag while the mod is on; with it off the tags are taken in order, so
  those after the added one are one off. Hidden and swapped buildings of such a save can be other buildings than before.
- A mod's file that is not the disc's file with changes (less than half of the disc's lines, or `SA_MAPMODS_IPLALIGN=0`) has all its lines
  at the far end; the disc's places stay empty, so what a save says about them does nothing.
- Not covered: a mod that changes the order or the number of the entrances (`enex`), garages (`grge`) or pickups in a disc file.

The log says what became of every save: `[mapsave] SAVE LOADED: all 28 blocks read`, or `[mapsave] SAVE REFUSED in block N of 28`.
`SA_MAPSAVE=0` = the old order (the two log lines stay). Checks: `tools/mods_mapsave_check.py` (the lines, no game),
`tools/mods_mapsave_live.py` (hidden game, a made-up mod with one tag lower).

## Switches

| Switch | Effect |
|---|---|
| `SA_MAPMODS=0` | no id rewrite, no new objects (the mods' files as they are) |
| `SA_MAPMODS_OBJECTS=0` | no new objects: new names get no slot (IDE lines and placements left out), a mod's own IDE / IPL / COL files are not served, the object store hook and the name fallback for objects are off |
| `SA_MAPMODS_COL_MAX=n` | largest collision entry (bytes, header included) kept in a COLFILE file (default 1040000, 32000 with `SA_MAPMODS_COL_BIG=0`) |
| `SA_MAPMODS_COL_BIG=0` | the loader's own 32 KB buffer: no big-entry hooks, entries over 32000 bytes left out |
| `SA_MAPMODS_IPLALIGN=0` | a mod's text IPL that replaces a disc IPL keeps the mod's own entry order (LOD indices of the disc's stream IPLs then point at other entries) |
| `SA_MODS_TXD_GUARD=0` | `txdp` / `objs` lines that name a dictionary the game has no file for stay as shipped (the game can stop on "Error reading the disc") |
| `SA_IPL_FILES=0` | the game's own tables for IPL files past the disc's (it can crash at the start with many of them) |
| `SA_MAPSAVE=0` | the mods' lines mix with the disc's in the game's tables (a save can be refused, or hide other buildings) |
| `SA_MAPMODS_BNRY=1` | serve a mod's binary stream IPLs over the disc's (PC ids: wrong models) |
| `SA_MAPCOL=0` | no extra collision slots near a map mod's placements (the old behaviour: models whose collision file is far away have none) |
| `SA_MAPCOL_BOUNDS=0` | a model keeps the disc's bounding box until its collision file is read (a mod's much larger shape is solid only near its origin) |
| `SA_MODS_COLPAD=0` | a shorter collision file of a mod is followed by zeros (the game can read it for ever and fill its memory) |
| `SA_COL_RELOAD_FREE=0` | a model's old collision data stays in memory when its file is read again |
| `SA_LIMITS_MODS=0` | no extra ptr node pool size for the mods' IPL lines |
| `SA_MAPMODS_OBJECT_DONOR=dff[:txd]` | the disc model that stands in for PC objects (default `kmb_ramp`, then four others) |

Control commands: `modplaces list` (the areas each map mod places things in, see TRAINER.md "Mod places"), `newids objects` (store use, each new object: id, mod id, donor, model info), `newids notes` (what the scan did), `mapcol` (the collision slots kept loaded near placements).

# white-infernus

A mod without a script and without keys: it gives the Infernus two colour pairs, white with white and white with black.

How it works: `data/carcols.dat` holds only the one line that changes. The game merges it with the disc's file by the vehicle's name, so all
other cars keep their colours, and a second mod that changes another car works beside this one
([Data files](../../../docs/MODS.md#data-files)). The numbers are places in the colour table at the top of the disc's `carcols.dat`
(0 is black, 1 is white). There is no `mod.ini`: a mod needs one only to change its options.

`carcols.dat` is read when the game starts, so restart the game after adding or removing the mod.

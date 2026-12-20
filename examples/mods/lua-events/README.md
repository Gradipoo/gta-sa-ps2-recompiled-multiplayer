# lua-events

Shows how a script hears about things instead of asking for them every frame. It has a handler for getting into and out of a vehicle,
changing weapon, a new wanted level, money won or spent, and the player's death. F8 shows where you are, your health, armour and weapon.

How it works: `events.on(name, handler)` for each event; the handlers get the vehicle, or the new value and the old one (for money: the
change). Getting into a vehicle and a new wanted level show a toast, the rest is written to the log, as is the game time every ten
seconds from a `thread`. Read it with `lua log lua-events`. The other events are in the
[API table](../../../docs/MODS.md#scripts).

Needs a running game with a loaded save. If F8 also takes a screenshot, set *Tool keys* to Chord
([Mod keys](../../../docs/MODS.md#mod-keys-f5--mods--mod-keys)).

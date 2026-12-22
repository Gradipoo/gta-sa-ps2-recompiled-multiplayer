# CJ Trash Talk (online co-op)

A goofy social mod for online co-op: friends' CJs talk trash, it escalates, and it ends in a fistfight with the street watching.
Funniest with 3 or 4 players. The mod is the folder [`examples/mods/trash-talk`](../examples/mods/trash-talk/README.md) of this repository; the
code is built into the game (`src/game/sa_trashtalk.cpp`, rules in `src/game/sa_trashtalk_core.h`) and does nothing until a
host switches the mod on.

## Playing

1. The game puts the mod folder into the mods folder by itself at start (`<data folder>/mods/trash-talk`, see
   [MODS.md](MODS.md#where); a copy of `examples/mods/trash-talk/mod.ini` built into the game, written only when the folder is
   missing, Enabled off). The host opens F5 > Mods > CJ Trash Talk > Settings and turns **Enabled** on (or the CJ Trash Talk switch at the top of F5 > Mods).
   Friends who join need nothing: the host's switch and settings count for the whole game, the way the host's time and
   weather do, friends already playing included ([the co-op mods list](mods/wingman.md#the-host-switches-the-co-op-mods-for-everyone)).
2. Walk up to another CJ (both on foot, within 8 m) and press **T** (Settings > Taunt key). Your CJ throws a gesture and a line
   of the game's own speech (the "I don't like your hair / clothes / smell / car" lines, insults, fight talk) at the nearest CJ.
3. They press T to fire back. Each comeback turns the heat up by 1; the same CJ taunting again and again does not. A third CJ
   who joins in adds 2. The gestures get ruder as the heat rises.
4. At **Taunts before the fight** (4 by default) it turns into a fistfight: everyone in the feud is put on fists (their weapon is
   given back after), the crowd forms a ring and pushes anyone who walks out back in.
5. Joining or hyping. A CJ who steps **into the ring** (within 10 m of its middle) and presses T at a fighter jumps into the
   fight. A CJ who stays **outside the ring** (up to 25 m away), or a fighter who is already out, presses T to **hype the crowd**
   instead: their CJ cheers, and each hype (up to 5) brings more people over and makes the crowd shout more often. The hype
   calms down a step every 6 seconds without one. The fighters see who is hyping.
6. A CJ is out after losing 40 health (or under 15), getting into a vehicle or running off; the last one standing wins. When
   **Longest fight** runs out, the CJ who lost the least health wins; a tie is a draw and the crowd boos.

Talk that nobody answers for 25 seconds fizzles out. Up to four feuds can run at once.

The people around: while the talk heats up a few stop, turn and look; once the fight starts they gather around the ring and
cheer (the game's boxing crowd lines), some hold up a camera to film it, and some run off in a panic. The crowd gets bigger
and shouts more often with every CJ in the fight. **Crowd** (Off, Small, Rowdy) sets how many join in.

## The switch, and what "off" means

The mod is off by default. It is on for a game only when the host has the mod folder, the mod is enabled in the Mod Manager and
its Enabled setting is on. Off (or the mod removed, or the host's game without it), the host sends nothing new, no taunt key is
read, no ped is touched, and every game is exactly as before. Switching it off mid-game tells the joiners, who let the crowd go
and give the fighters their weapons back. Offline (no co-op game) it does nothing.

Nothing is ever saved: no save data, no save format, no co-op profile. Nothing is spawned either: the crowd is the people who
are already there (at most 18 near a fight, each checked against the game's ped pool before every command), so a full ped pool
in a busy street such as Grove Street changes nothing.

## Staying in sync

One new co-op message type, **12** (`kTalk` in `src/game/sa_net.cpp`), with three kinds of body (`src/game/sa_trashtalk_core.h`):

| Body | Who sends it | What it holds |
|---|---|---|
| request | a joiner -> the host | "I taunt player N" (2 bytes) |
| taunt | the host -> everyone, three times (deduplicated by number) | who taunted whom, the heat, the line and the gesture; or a hype (who, how pumped the crowd is now) |
| status | the host -> everyone, twice a second while the mod is on | the host's settings and every feud: members, who is out, phase, heat, the middle, the crowd's seed, time left, the hype, the winner |

The protocol version stays 5: every existing message is unchanged, and a game that does not know type 12 drops it (the host
does not relay unknown types). The host is the referee: it alone decides whether a taunt counts, the heat, when the fight
starts, who is out and who won, from the positions, health and vehicles every game already sends. Every game then plays the
same thing on the same CJs (their own CJ, or the puppet of a friend).

Bystanders: each game moves only its own people (the shared world's rule: the streets belong to the lowest player id nearby,
`src/game/sa_networld.cpp`); everyone else sees them walk to the ring through the shared world. A bystander's part (cheer, film,
run, or none), its spot around the ring and its cheer are picked from the feud's seed and the owner and id the shared world
already gives that person, so the same person does the same thing on every screen.

The CJs' own lines (a taunt, the crowd hype, "fight!", the winner's gloat) play the same recording on every screen: the game
picks one of several recordings for a line with its `rand()`, and each game seeds it for that one line from what the host sent
(the taunt's number, who and which line; the brawl's id), then puts its own sequence back (`script::callSeeded`). Bystanders'
lines are each game's own pick. One thing is not exact: a punch's damage. Damage between players is not synced by co-op yet; each CJ's own game counts the punches it takes. When an
opponent swings at you up close (their pad, as sent with their state) and your game took no health for it, the mod takes 5
(`trashtalk punch off` turns this back-up off for testing).

## Testing

- `python3 tools/trashtalk_check.py`: the referee (heat, pile-on, the fight, who is out, who wins), the wire sizes and the picks,
  without the game.
- Control channel (`tools/gamectl.py`): `trashtalk` (status: the session's switch, the feuds, the managed bystanders),
  `trashtalk taunt ID` (as if T were pressed with that player nearest), `trashtalk hype` (as if T were pressed outside a fight's ring), `trashtalk force on|off|auto` (ignore the mod's
  setting: hidden runs without the mod folder), `trashtalk punch on|off`.
- With friends: host on, 3 or 4 players in Grove Street, then the checklist in the pull request.

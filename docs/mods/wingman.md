# Wingman (online co-op mod)

Two CJs hype each other up in front of someone on the street. The wingman calls hype moves on the beat, the star answers
with the matching pose, and the person reacts after every round. At the end they either follow the star as a fan or slap
you both. Its own mod, separate from the [emotes mod](emotes.md): it works with the emotes mod off, and ties in with it
when both are on.

The mod is the folder [`examples/mods/wingman`](../../examples/mods/wingman/README.md); the code is built into the game
(`src/game/sa_wingman.cpp`, rules in `src/game/sa_wingman_core.h`) and does nothing until a host switches it on.

## People follow you

Face somebody on the street (you on foot, they within 3 m) and press **Y** (Settings > Wingman key): they join your group and follow
you, as anybody recruited the game's own way: they keep up, get into your car and fight along. There is no minute on it: they stay until you
face them and press Y again, they die, or you leave them far behind. Up to seven at once. No other player is needed, so it works offline too.

- **Who comes:** civilians, bums and gang members, rivals included (they stop being hostile to you). A cop says "Move along"; medics,
  firemen and dealers are not interested, and neither is somebody who slapped a pair in the last two minutes.
- **Who is busy:** people a mission or script made, somebody in the middle of a combo, another CJ's fan, and another player's followers.
- Not during a mission. The mod going off sends everybody home.
- With a CJ and a person both in front of you, the key goes to the nearer one. A follower never stands in the way of a CJ or
  of somebody new: to send one off, have nobody else in front of you.

Online, a follower belongs to the game of the player they follow. Somebody of another player's streets becomes yours first, by the message
a recruited gang member already used (`kEventTaken`): the owner's game lets go of them, or says no when that player was first, and
then your copy goes again. Everybody sees them once, in your car too. No new message (`net::crowd::recruit` in `src/game/sa_net_crowd.cpp`).

## Playing with another CJ

1. The game puts the mod folder into the mods folder by itself at start (`<data folder>/mods/wingman`, written only when
   missing, Enabled off: `src/game/sa_coopmods_bundled.cpp`). The host turns it on: F5 >
   Mods > Wingman > Settings > **Enabled**, or the Wingman switch at the top of F5 > Mods. Friends need nothing installed.
2. Face another CJ (both on foot, within 3 m) and press **Y** (Settings > Wingman key). He gets "Player 1 wants to be
   your wingman: press Y" for 5 seconds. You are the **wingman**; he is the **star**, the one the person ends up following.
3. When he joins, your game picks the person: the nearest one on foot in front of the star within 6 m, else the nearest
   within 6 m of the pair. The star snaps to face them 1.5 m away, the wingman 0.8 m to his side, half turned to him; the
   person stops and listens. Nobody near: "Nobody here to impress".
4. Three rounds of four beats (100 a minute, about 7 seconds in all):

| Beat | Who | What |
|---|---|---|
| 1 | Wingman | calls a hype move with the move stick, on the beat (the top-left line says when) |
| 2 | Wingman | the call plays out (an animation and a line) |
| 3 | Star | answers with the same stick direction, on the beat |
| 4 | The person | loves it (laughs, claps), keeps watching, or shakes their head |

| Stick | Wingman's call | Star's answer |
|---|---|---|
| Up | Big up: points up and shouts | Flex: arms up |
| Left | Clap him up | Show a step: a dance step |
| Right | Shout-out: gang talk, "my man here..." | Cool nod and a greeting |
| Down | Present him: steps aside and beckons | Smooth wave and a hello |

**Points per round:** the call on the beat (within 150 ms) +1; the star's answer in the same direction on the beat +1;
the person's taste +1 for a call they love, -1 for one they hate (only for a call that landed). A late or missing call is
no call: the wingman fumbles and nothing else counts. Every person loves two calls and hates one (the same on every
screen); gang members lean toward Big up and Shout-out, civilians toward Clap and Present, bums love everything but
Present. Round 1 is a probe: their reaction shows how it landed.

**Endings** (the total of the three rounds):

| Total | Ending |
|---|---|
| 9 or more | they become the star's fan for a minute, and one more person of the same kind within 10 m comes too |
| 6 to 8 | they cheer and follow the star for a minute (only him) |
| 3 to 5 | a shrug, and they walk on |
| 2 or less | they walk up, slap the star, turn and slap the wingman |

A star with 3 fans already (the emotes mod's dance-challenge fans count too) gets the cheer and "your crew is full".

**The slap** takes 15 health from each CJ (the host's *Slap damage*). Over 25 health that is all it does, and it always
leaves at least 1. At 25 or less it has a 35 % chance (the host's *Knockout chance*) to knock the CJ out for good: wasted,
with the game's usual hospital trip. Each CJ's own game takes his health, as for any damage in co-op; the roll comes from
the combo and the player, and the CJ's game tells the others when he goes down. A person who slapped a pair listens to
nobody for two minutes.

**Trash Talk.** After a slap (and when neither CJ was knocked out) the star blames the wingman: his game sends the same
taunt request the Trash Talk key sends, so a new feud between the two starts at heat 1, or an existing one goes up a step.
From there it is plain [Trash Talk](../TRASH_TALK.md). It needs Trash Talk on at the host, both CJs on foot within 8 m;
the host's *A slap heats up Trash Talk* turns the link off.

**Leaving.** Sprint, aim, attack, getting into a car, dying or walking more than 4 m from your place ends the combo: the
other one is left hanging (a head shake and an insult) and the person laughs at the one who left. A mission or a cutscene
starting, the person dying or getting into a car, or a player going quiet for 3 s ends it with no verdict.

**Who listens:** civilians, gang members (Grove and rivals) and bums. Cops wave you off ("Move along"); dealers,
medics, firemen and mission people are never picked.

## With the emotes mod on too

- Other CJs within 8 m of the pair can **back up** with Cheer (7): +1 to the current round, at most 1 per round; or
  **heckle** with Point and laugh (5): -1, at most 2 per round. The pair sees "Player 3 backs you up / heckles you".
- A fan of the star nearby when the combo starts cheers along: +1 once.
- A slap by a rival gang member counts as one flip-off from the star at that member's group (Grove does not): the next one
  within 20 s is a brawl, and so on.
- A cop waving you off counts as a provocation in front of that cop: a second one within 30 s is a chase.

## Settings (the host's count for everyone)

In F5 > Mods > Wingman > Settings (the mod folder's `settings.ini`):

| Key | Default | |
|---|---|---|
| `enabled` | off | the whole mod; the host's switch counts for everyone in the game |
| `key` | Y | invite / join |
| `slaps` | on | bad combos end in a slap; off, a shrug |
| `slap_damage` | 15 | health a slap takes from each CJ, 0 to 30 |
| `slap_kill` | 35 | % a slap knocks out a CJ at 25 health or less, 0 to 100; 0: always leaves at least 1 |
| `heat` | on | a slap adds a Trash Talk heat step between the star and the wingman |

## The host switches the co-op mods for everyone

The host's switches for Emotes, CJ Trash Talk and Wingman count for the whole game (`src/game/sa_coopmods.h`): the host sends
the list once a second, and right away after a change, as co-op message type **15**. A joiner runs a mod exactly when the
host has it on, whatever its own switch says, and a change reaches players already in the game within about a second (a mod
that goes off ends what it was doing and lets its people go). The top of F5 > Add-ons > Mods lists the three, each with
the key that starts it ("Emotes (G)"): toggles while you host (or before you host), the host's choice while you are joined. The
Play online page has one "Co-op mods" row that shows which are on and leads there. A joiner of an older host that sends no list keeps the old
rules: Emotes follows its own switch, Trash Talk and Wingman stay off. Once a joiner has heard the list it keeps the host's
last choice until it leaves, even if the host goes quiet for a few seconds. A mod's `force` test command counts only offline or
on the host.

Each mod has a version number (`kVersions` in `sa_coopmods.h`), sent after the list. A joiner whose version of a mod differs from
the host's runs that mod off and shows "X is off here: the host has another version of it". Raise a mod's number whenever its
co-op messages or their meaning change. A host from before the numbers counts as version 1. Control channel: `coopmods`
(status, with `mismatch=` bits), `coopmods set emotes|trashtalk|wingman on|off`.

## Staying in sync

The same rule as the rest of co-op: a CJ's own game decides about its CJ, a ped's owner decides about the ped.

| Who | Decides |
|---|---|
| the wingman's game | the invite, the person, the start beat, and the timing and direction of his calls |
| the star's game | the timing and direction of his answers, what a slap does to him |
| the person's owner | listening or not, the taste, each round's score and reaction, the backup and heckles that landed, the verdict, the fan and the friend |
| every other game | plays what it is told on its versions of the two CJs and the person |

Lag never costs a point: each CJ's game judges his presses against its own beat and sends the result; the star sees the
call about 1.2 s before he answers; the owner only adds up what it is sent. Fans are the owner's people following the star;
everyone else sees them through the shared world.

One new co-op message type, **14** (`kWingType` in `src/game/sa_net.cpp`), relayed by the host only while the host has the
mod on. The protocol version stays 5; a game that does not know type 14 drops it. Bodies (`src/game/sa_wingman_core.h`):

| Body | Sent by | Holds |
|---|---|---|
| wing (24 bytes), 3 times, deduplicated by number | see the kinds | kind, wingman, star, combo id, the person (owner and id), round, value, direction, ms from the beat, seed |
| config (12 bytes) | the host, every 2 s | slaps, heat, damage, knockout chance |

Kinds: invite, join (pairing); ask, answer (the owner: listens, refuses, busy, a cop); start; call, reply; round (score and
reaction); help (backup or heckle); result (total, ending, the friend); leave; end (no verdict, and why); knockout.

## Safety

- Nothing is saved, nothing is spawned: the person, the friend and your followers are people already there.
- Off (or the mod folder removed, or the host's game without it), the game sends nothing new and does nothing different.
- Animation blocks (ON_LOOKERS, DANCING, GANGS, RIOT, RAPPING) are streamed when a combo starts and stay loaded: Emotes and
  CJ Trash Talk use the same blocks through the same script, so a release by Wingman would pull them from under their people. Nothing loads a code overlay or changes clothes; nothing starts during a mission or while a cutscene's
  overlay is loaded, and a running combo there ends.

## Testing

- `python3 tools/wingman_check.py`: the taste, round scores at the edges of the 150 ms window, totals and endings, the help
  caps, the slap and knockout roll, the places, the wire sizes. No game.
- `python3 tools/coopmods_bundled_check.py`: the built-in copies of the two mod.ini files match `examples/mods`, and a missing
  folder is written while one that is there is left alone (`--write` regenerates `src/game/sa_coopmods_bundled.inc` after a mod.ini edit).
- `python3 tools/coopmods_check.py`: the host's switch list and version bytes, a joiner following the host and keeping its choice
  while the host is quiet, an older host, a mod of another version sitting out. No game.
- `python3 -I tools/wingman_live.py -n 3`: hidden games on one computer: a person following the host, a joiner (from the host's streets) and being sent off, the host's switch reaching a player already in the
  game, a perfect combo (a fan and a friend), a bad combo (both slapped, health on each game), the knockout at 100 % and 0 %,
  the Trash Talk feud, leaving mid-combo, the mod off.
- Control channel: `wingman` (status), `wingman invite ID`, `wingman join`, `wingman press perfect|bad|auto` (this game's
  presses), `wingman leave`, `wingman taste`, `wingman health N`, `wingman force on|off|auto`.

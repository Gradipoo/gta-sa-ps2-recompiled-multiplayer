# Emotes NPCs react to (online co-op mod)

Friends goof around: every CJ can freestyle dance with the stick, wave, flip off a gang, point and laugh, put his hands up,
throw a fake punch, cheer, or chat while he walks; two or more CJs can do crew emotes together (Raise 'em up, Crew line, Hype
buddies, Handshake). The street reacts to it, it stacks up when several CJs do the same thing, people can be challenged to a
dance, and flipping off a gang group can end in a gang war. Every player sees the same thing on their own screen.

The mod is **off by default**. Turn it on in the settings file (`sa.ini`): `coop.emotes=1`, or F2 > Gameplay > Emotes >
*Emotes NPCs react to*, or the Emotes switch at the top of F5 > Mods. Offline it is your own switch. **Online, the host's
switch counts for everyone** ([the co-op mods list](wingman.md#the-host-switches-the-co-op-mods-for-everyone)): a joiner
runs the mod exactly when the host has it on, and a change on the host reaches players already in the game within about a
second. (A joiner of an older host that sends no list keeps its own switch.) Off, the game is exactly as on main: no key is
read, nothing is sent, messages of the mod that arrive are dropped, no ped is touched.

Code: `src/game/sa_emotes.cpp` (the game side: shared parts, one-shot emotes, the menu), `sa_emotes_dance.inc` (the freestyle
dance and its beat), `sa_emotes_crew.inc` (crew emotes), `sa_emotes_challenge.inc` (dance challenges, fans), `sa_emotes_stage.inc` (their camera and arrows),
`sa_emotes_war.inc` (gang wars), `src/game/sa_emotes_core.h` (the rules, the beat, slots, seeds and the wire format, no game
code; `python3 tools/emotes_check.py` tests them headless).

## Playing

| Key (F2 > Gameplay > Emotes) | Does |
|---|---|
| **G** (`coop.emote_menu_key`) | opens the emote list in the top-left corner; a number key fires one, G again repeats the last one, the list closes by itself after 4 s. G also answers the prompt shown there (join a crew emote, challenge someone, tag in) and claps while dancing |
| **N** (`coop.emote_talk_key`) | talk on / off: CJ chats with his hands and mouth while he walks or jogs, until N again |

| # | Emote | On foot | In a car |
|---|---|---|---|
| 1 | Dance | the freestyle (below) | sings along to the radio |
| 2 | Surrender | hands up, "don't shoot" | - (2 is the vehicle mission key in a car) |
| 3 | Wave | wave, "hey" | "hey" |
| 4 | Flip off | the finger / riot taunt, and an insult | the drive-by taunt line |
| 5 | Point and laugh | point, laugh, insult | insult |
| 6 | Fake punch | a jab that stops short | - |
| 7 | Cheer | riot cheer, boxing-crowd shout | cheer |
| 8 | Crew emotes... | the crew list: 1 Raise 'em up, 2 Crew line, 3 Hype buddies, 4 Handshake | - |
| N | Talk | upper-body chat gestures (the gang-talk partial animations) layered over walking, and street-chat lines every few seconds | - |

Emotes 2 to 7 play **one time** per press. Surrender puts the hands up once and keeps them up for four seconds. Only Dance and
Talk go on until you stop them. On a friend's screen an emote starts when your CJ has come to a stand there and the animation is
loaded (at most six seconds later), and is the same one of the variants that you see. Your own starts as soon as it is loaded.

### The freestyle dance

Dance starts a loop. While dancing, the **move stick picks the move**: released, the groove (one of the club dances, a different
one per CJ); up, down, left, right, the four steps of the game's own dance minigame (DANCING block); G claps. Every change falls
on the **next beat** (100 a minute). The first CJ to dance sets the beat, and any CJ who starts dancing within 10 m of a dancer
joins that beat, so three or four friends change moves together without practising. Sprint, jump, aim, attack, getting into a
car or getting hurt ends the dance.

### Crew emotes (two or more CJs)

Invite, join, lock: pick one from the crew list, your CJ waves the others over, and CJs in range get "Player 1 wants to Raise
'em up: press G to join" for 5 seconds (for a pair only the CJ you face gets it). Then your game locks who is in and where each
one stands; every game walks (or snaps) its own CJ to its slot, and everyone starts at the same moment.

| Emote | Players | What it looks like |
|---|---|---|
| Raise 'em up | 2 to 10, within 6 m | a huddle, arms (and whatever they hold, guns included) pumped overhead for four beats, then all step forward together |
| Crew line | 2 to 6, within 8 m | the starter in front, the others in a V behind; everyone does the starter's dance moves (the starter's stick) on the same beat for 16 beats; a member who presses the same direction on the beat gets a "Tight!" |
| Hype buddies | 2, within 2.5 m | shoulder to shoulder, bobbing and pumping a fist (RAP_B_Loop), a cheer |
| Handshake | 2, facing within 2.5 m | the game's two-person gang handshake, each CJ his half |

Leaving (the stick past half, sprint, jump, aim, attack, a car, a hit, walking off the slot) ends a pair at once and leaves the
other one **hanging**: arm still out, a head shake and an insult. A crew goes on with two or more; if the leader of a Crew
line leaves, the lowest player id still in takes over the moves. A crew whose leader's game goes quiet for 3 s ends.

Raise 'em up with a gun out: civilians within 20 m are shocked and about one in five runs; Grove members within 15 m join the
chant; aimed at a rival gang group it starts a gang war at once (below). A Crew line draws a bigger crowd than a dance.

### Dance challenges

Dance facing someone within 4 m for 2 seconds and the prompt offers a challenge on G (a rival gang member may also step up to
a dancing CJ by himself, about one in four). They take it or not by type: bums always, Grove 90 %, rival gangs 70 %, civilians
40 %, cops never (a wave-off). **Call and response**, three rounds of 3, 4 and 5 moves, one move every 1.2 seconds: they dance,
and each move stays on the screen as an arrow; "your turn in 2, 1"; then the arrows light up one after the other and you push
the stick (or press the movement key) that way at any time while one is lit. It turns green or red at once. A wrong direction can
be put right. **Camera shots** go with it, for the one who dances only: both of you as it opens, them while they dance, your CJ
while he does, then the winner. A shot with a wall or a car in the way is taken from another side; when no side is clear the
normal camera stays. Copy 60 % of the 12 (8 moves) and you win: they
become your **fan** for a minute (they follow you, dance when you dance, and fight beside you in a gang war; at most three per
CJ). Lose and they gloat while the crowd points and laughs. Between rounds another CJ within 3 m can press G to **tag in** for
the next round. The people around stand in a ring, split between the two sides the same way on every screen, and at the end
walk over to the winner.

### How the street reacts

Every reaction is the game's own animations and speech. Who reacts and how depends on the emote, the ped (civilian, bum, gang
member, Grove or rival, cop), the distance, and on **how many different CJs** did the same kind of thing near that ped lately:

| Emote | 1 CJ | 2 CJs | 3+ CJs |
|---|---|---|---|
| Dance | civilians stop and watch, some clap or film, about 10 % join | about 20 % join, people rate it ("you call that dancing?") | about 35 % join |
| (by type) | Grove: gang talk and cheers, half of them dance along; rival gangs point and laugh and insult (dancing in their face 10 s counts as a flip-off); cops watch a few seconds, then walk on; bums always dance along, on another groove; dealers, medics, firemen ignore it | | |
| Cheer | a glance | some cheer along | the crowd cheers, walks over, films |
| Wave | some wave back, "hi" | | |
| Flip off a gang **group** | one flip-off: they turn, point and insult back; two within 20 s: they walk up, shove, and it is a fistfight with the group; three: **gang war** | two CJs flipping off the same group within 4 s: **war at once** | |
| Flip off / point and laugh / fake punch at one ped | the target insults you, laughs along or runs off; a lone gang member squares up, a second time within 20 s he fights | | |
| Fake punch | people in front of you flinch and dodge | | |
| Surrender | people laugh at you or stare; gang members point and laugh; a cop orders you down | | 3 CJs with their hands up: the cop says he is surrounded |
| Talk | now and then a ped near you turns to you, gestures back and answers | | |

The crowd around a dance is at most 12 people (the host's *Crowd* setting: Off, Small 5, Rowdy 12), all of them people already
there: nothing is spawned. A ped reacts at most every 2.5 s, except that an escalation always goes through.

Cops: the first provocation in front of a cop gets a warning. The second one by the same CJ within 30 s and the cop gives chase:
that CJ gets a wanted level (one star; one more, up to three, if he is already wanted).

### Gang wars

A **group** is two or more on-foot members of one gang within 6 m of each other, the nearest of them in a 60° cone in front of
the CJ within 15 m. **Grove works like any other gang.** When the war starts, the group and every member of that gang the
owning game has within 80 m come for the CJs who flipped them off, shared out evenly between them (the same split on every
screen). **Fists by default; in 35 % of wars the gang has pistols** (the host's *Wars with guns* setting; one roll per war, so
every screen agrees). Your **fans** from dance challenges fight beside you, each going after the nearest gang member. A CJ who
punches a member joins the war. Bystanders within 30 m run.

It ends when every member is down or ran off, every CJ in it is down or far off (over 100 m, or 60 m in a car), after two
minutes, when a mission starts on the owning game, or when a CJ in it reaches four stars (the cops took over: the gang runs).
Then everyone gets the score line ("Grove 7, Ballas 4"), the pistols are taken back, and the copies snap back into place.
**Nothing is saved**: no territory, no respect, no stats. With the host's *Bigger wars* on, up to two waves of three more
members join (only when the ped pool has room).

## Settings

All in F2 > Gameplay > Emotes / Emote gang wars, saved in `sa.ini`. The keys are each player's own; **the rest are the
host's**: the on/off switch through the co-op mods list (once a second), the others every 2 s, and every game plays by them.

| Key | Default | |
|---|---|---|
| `coop.emotes` | off | the whole mod (env `SA_EMOTES`); online, the host's counts for everyone |
| `coop.emote_menu_key`, `coop.emote_talk_key` | G, N | |
| `coop.emote_dance` | on | the freestyle dance and its beat |
| `coop.emote_crew` | on | the four crew emotes |
| `coop.emote_challenges` | on | dance challenges |
| `coop.emote_crowd` | Rowdy | Off, Small, Rowdy |
| `coop.emote_gang_war` | War | how far flipping off a group can go: Insults, Brawl only, War |
| `coop.emote_war_gun_chance` | 35 % | 0 to 100 in steps of 5 |
| `coop.emote_bigger_war` | off | two waves of three reinforcements |
| `coop.emote_fans_fight` | on | fans fight beside their CJ |

## Design: three takes

**Take A - host-authoritative.** The host referees everything: emotes go to the host, the host decides every ped's reaction
and sends it to everyone. One source of truth, the same model as Trash Talk's referee. But the host does not own most of the
peds near a joiner (the shared world gives each street to the lowest player id nearby, `sa_networld.h`), so the host would
decide and then the owner would have to carry it out: an extra hop of latency for every reaction, and a host that has to know
the ped type and state of copies it only sees second-hand.

**Take B - every game runs the reactions itself from the same seed.** Each emote goes to everyone with a seed; each game picks
the reactions of the peds it sees from (seed, ped). No reaction messages at all. But the games do not see the same peds: copies
exist only within 200 m, appear late, stand a little elsewhere, and the "nearest ped" or "peds within 12 m" differ by a metre
from game to game. Movement (flee, walk over, brawl) can only be done by the game that owns the ped anyway. Small differences
would add up to different crowds on different screens.

**Take C - the owner decides (chosen).** Every emote goes to every game (the host relays it). Each game decides the reactions
of **its own** peds only, the ones it already moves and shares in the shared world, and sends what it decided as a small
reaction message: "my ped 0x1A07 cheers at player 2". Every other game plays the same animation and line on its copy of that
ped; movement comes along by itself because the owner moves the real ped and the shared world copies its position. The same
rule runs the newer features: **a CJ's own game** decides about its CJ (the dance moves and the beat, the crew roster it
starts, the judging of its challenge presses), and **a ped's owner** decides about the ped (accepting a challenge and its moves,
a fan, a war's roster and targets). Seeds make every pick the same everywhere: a lost packet repeats the same choice.

Why C: it is the shared world's own rule (whoever owns a ped moves it), so a reaction can never fight the world sync. Every ped
and every CJ has exactly one decider, so there is nothing to disagree about; it is as consistent as A without the extra hop, it
scales with players because the deciding is spread over the games, and the dancer's own game judging the dance challenge means
lag never costs a point. And it is the funniest robust one: the crowd that forms around three dancing CJs is real peds walking
over on the owner's game, and everyone sees them walk over.

**Gang wars, same orders on every screen.** The shared world's copy of a ped carries position, speed, health and type, but no
weapon, task or animation. So the owner of the group decides who fights whom, and every game gives that order to its own
version of each member: clear tasks, hate the player, kill-on-foot the target (the real CJ on the target's own game, the
target's puppet elsewhere), a pistol when the war rolled guns. A copy in the war is put on **hold** (one line in the shared
world's `steer()`: it skips the movement, the health sync keeps running), so the fight is not pulled back to the owner's
positions, and a kill on any screen is a kill on all of them. Each CJ is hurt only by the attackers on their own screen, as
everything else in co-op. The game's own territory war was rejected: it changes territory, which the save keeps.

What is not exact: which recording of a line plays, the exact frame an animation starts (network latency, 30-100 ms), and the
positions of fighting gang members during a war (each game's AI runs its own attack; they snap back after).

## Wire format

One new co-op message type, **13** (`kEmoteType` in `sa_net.cpp`; type 12 is Trash Talk's). The protocol version stays 5: every
existing message is unchanged, and a game that does not know type 13 drops it (an older host does not relay unknown types, so
with an older host emotes simply stay local). The first byte of a body names its kind; a game that does not know a kind, or
gets one of the wrong size, drops it. Bodies (`sa_emotes_core.h`), each with a sequence number (repeats are dropped):

| Body | Sent by | Holds |
|---|---|---|
| emote | the CJ's game, 3 times | emote, variant, in a car or not, position and facing, a seed |
| talk | the CJ's game, on a change and every 2 s while talking | on / off |
| react | a ped's owner, twice | up to 12 reactions: ped id (as the shared world shares it), reaction, the player it is about, variant |
| dance | the dancer's game: start, each move change, stop, and a heartbeat every second | on, move, ms into the beat, the dance's number, the Crew line it leads |
| crew | the starter's game (invite, start, a state twice a second, end); a joiner (join); a member (leave) | kind, emote, crew id, roster in slot order, leader, gun out, the starter's spot and heading, start delay |
| challenge | the dancer's game (ask, start, round scores, tag-in); the person's owner (answer, result) | kind, owner, dancer, ped id, round, value, seed, ms into the challenge |
| war | the group's owner (start, the roster twice a second, end with the score); a CJ's game (down, four stars) | kind, war id, seed, gang, guns, scores, then per member: ped id, target, flags (in, fan, reinforcement) |
| config | the host, every 2 s | the host's settings |

A game with the mod off sends none of these and ignores them.

## Safety

- No save data, no co-op profile, nothing written to disk. A war changes no territory.
- Reactions, crowds, challenges and wars use the peds that are there (looked up in the ped pool right before each script
  command). The only peds made are the *Bigger wars* reinforcements (off by default; only with 10 free ped slots; handed back to
  the game afterwards). The camera for filming and the war pistols are weapons given to a ped and taken back.
- Animation blocks (DANCING, RIOT, ON_LOOKERS, GANGS, RAPPING, LOWRIDER), the camera and the pistol model are streamed like any
  script's, each when something needs it, and released 30 s after their last use. Nothing loads a code overlay and nothing
  changes clothes; the mod does nothing at all while a cutscene's overlay is loaded, while the game is paused or the player is
  not in the game. Nothing new starts during a mission (your own, or the host's with *Story together*); a mission starting ends what this game's CJ is in and the wars this
  game runs.
- Hooks in shared code are kept small: two lines in the network layer's receive and one in its loop, four lookups in the shared
  world (`copyHandle`, `isCopy`, `copyKey`, `setHold`) and one line in its `steer()`, the settings rows. `puppet::scriptHandle`
  and the 16-byte animation-name operand of `sa_script.cpp` are the same lines as on the Trash Talk branch, plus one fix there:
  a name of exactly 8 characters ("dnce_M_a", "Laugh_01", "FightA_1") also goes as the 16-byte text, because the 8-byte label
  has no terminator and the animation commands misread it.

## Fit with Trash Talk

Trash Talk is CJ against CJ, refereed by the host; this mod is CJs with the street, decided by each ped's owner. They use
different message types (12 and 13) and different keys (T; G and N). Not done yet, for after both are merged: a flip-off aimed
at a CJ counting as a Trash Talk taunt, and skipping the peds Trash Talk has pulled into its crowd (until then a ped can be in
both).

## Testing

- `python3 tools/emotes_check.py`: the rules (stacking, crowd sizes by type and setting, group heat up to a war, the settings,
  Raise 'em up with guns, cops), the beat, the crew slots, the challenge's moves, acceptance and verdict, the war's targets and
  guns, the picks every game makes alike, the wire sizes.
- Control channel: `emotes` (status: dancers with their beat, crews, challenges, wars), `emotes do NAME|NUMBER`,
  `emotes crew raise|line|hype|shake`, `emotes key` (the G key), `emotes stick up|down|left|right|none|off`, `emotes stop`,
  `emotes copy perfect|miss|off` (a challenge judged as if copied), `emotes guns on|off|auto` (the next war),
  `emotes warend`, `emotes talk on|off`, `emotes force on|off|auto`, `emotes peds`, `emotes near`.
- `python3 -I tools/emotes_live.py -n 3|4 [--mod off]`: hidden games on this computer: connect, spam, the dance and its beat,
  the crew emotes, a challenge lost and won, a gang war with guns and a fan, the escalation, cops, emotes mid-chase and in a
  car, talk, fps with the mod on and off. Results are in the pull request.

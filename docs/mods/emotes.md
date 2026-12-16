# Emotes NPCs react to (online co-op mod)

Friends goof around: every CJ can dance, wave, grab his crotch at a gang, point and laugh, put his hands up, throw a fake
punch, cheer, or chat while he walks. The street reacts to it, it stacks up when several CJs do the same thing, and every
player sees the same thing on their own screen.

The mod is **off by default**. Turn it on in the settings file (`sa.ini`): `coop.emotes=1`, or F2 > Gameplay > Online co-op >
*Emotes NPCs react to*. Each player turns it on for themselves (it works offline too). Off, the game is exactly as on main:
no key is read, nothing is sent, messages of the mod that arrive are dropped, no ped is touched.

Code: `src/game/sa_emotes.cpp` (the game side), `src/game/sa_emotes_core.h` (the rules and the wire format, no game code;
`python3 tools/emotes_check.py` tests them headless).

## Playing

| Key (F2 > Gameplay > Online co-op) | Does |
|---|---|
| **G** (`coop.emote_menu_key`) | opens the emote list in the top-left corner; a number key fires one, G again repeats the last one, the list closes by itself after 4 s |
| **N** (`coop.emote_talk_key`) | talk on / off: CJ chats with his hands and mouth while he walks or jogs, until N again |

| # | Emote | On foot | In a car |
|---|---|---|---|
| 1 | Dance | one of the club dances (DANCING block), 6 s; next to someone it can start a dance-off (below) | sings along to the radio |
| 2 | Surrender | hands up, "don't shoot" | - (2 is the vehicle mission key in a car) |
| 3 | Wave | wave, "hey" | "hey" |
| 4 | Taunt | the crotch grab / the finger / "come on then", and an insult | the drive-by taunt line |
| 5 | Point and laugh | point, laugh, insult | insult |
| 6 | Fake punch | a jab that stops short | - |
| 7 | Cheer | riot cheer, boxing-crowd shout | cheer |
| N | Talk | upper-body chat gestures (the gang-talk partial animations) layered over walking, and street-chat lines every few seconds | - |

Moving cancels a full-body emote (dance, surrender, cheer...) the way any animation of the game is cancelled. Talk is a partial
(upper-body) animation, so the legs keep walking or jogging.

## How the street reacts

Every reaction is the game's own animations and speech. Who reacts and how depends on the emote, the ped (civilian man /
woman, gang member, cop), the distance, and on **how many different CJs** did the same kind of thing near that ped lately:

| Emote | 1 CJ | 2 CJs | 3+ CJs |
|---|---|---|---|
| Dance | a few glance | people stop, watch and rate it ("you call that dancing?"), gang members may join in | a crowd: people walk over, cheer, film it with a camera, dance along; gang members dance |
| Cheer | a glance | some cheer along | the crowd cheers |
| Wave | some wave back, "hi" | | |
| Taunt at a gang group | | two CJs flipping off three or more of one gang: a gang war (below) | |
| Taunt / point and laugh / fake punch (provocations) | the target insults you, laughs along or runs off; a gang member gets angry | a gang member squares up, his homies glare | a gang member provoked by 3 CJs (or 4 times) starts a brawl: he and up to 2 of his gang attack the last one who provoked them |
| Fake punch | people in front of you flinch and dodge | | |
| Surrender | people laugh at you or stare; gang members point and laugh; a cop orders you down ("you're under arrest") | | 3 CJs with their hands up: the cop says he is surrounded |
| Talk | now and then a ped near you turns to you, gestures back and answers (greeting, agreeing, "no", "how are you") | | |

**Dance-offs.** Dance (1) right next to someone (within 5 m) and they may step up to challenge you: a gang member
usually takes it, a civilian about half the time. They dance back every time you dance; dance three more times to finish it.
The verdict: with a friend's CJ dancing along you win it, alone it is a coin toss. The loser gets laughed at ("you call that
dancing?"); a gang member who loses is sore about it, and that counts toward a brawl. Stop dancing for 10 s and you lose.
One dance-off per CJ at a time; every player sees it (the challenger is a ped like any other: its owner runs the dance-off).

**Gang wars.** Flipping off (Taunt, 4) a single gang member works up to a brawl as above. Flipping off a **group** (three or
more of one gang within 12 m of you) is worse: when two different CJs do it within 15 s, or one CJ three times, it is a
gang war. Every member of that gang within 25 m (up to 8) comes for the CJs who flipped them off, shared out between them,
with whatever weapons they carry; it lasts up to 30 s per ped, or until their target is far away or down. Another gang
standing next to them stays out of it.

Cops: the first provocation in front of a cop gets a warning (he turns, eyes you, says so). The second one by the same CJ
within 30 s and the cop gives chase: that CJ gets a wanted level (one star; one more, up to three, if he is already wanted).

Reactions last a few seconds; then the ped goes back to what it was doing (runners keep running, brawlers fight up to 20 s
or until their target is far away or down). A ped reacts at most every 2.5 s, except that an escalation (brawl, chase) always
goes through.

## Design: three takes

**Take A - host-authoritative.** The host referees everything: emotes go to the host, the host decides every ped's reaction
and sends it to everyone. One source of truth, the same model as Trash Talk's referee. But the host does not own most of the
peds near a joiner (the shared world gives each street to the lowest player id nearby, `sa_networld.h`), so the host would
decide and then the owner would have to carry it out: an extra hop of latency for every reaction, and a host that has to know
the ped type and state of copies it only sees second-hand.

**Take B - every game runs the reactions itself from the same seed.** Each emote goes to everyone with a seed; each game picks
the reactions of the peds it sees from (seed, ped). No reaction messages at all. But the games do not see the same peds: copies
exist only within 200 m, appear late, stand a little elsewhere, and the "nearest ped" or "peds within 12 m" differ by a metre
from game to game. Movement (flee, walk over, brawl) can only be done by the game that owns the ped anyway (a copy that walks on
its own is pulled back by the owner's position). Small differences would add up to different crowds on different screens.

**Take C - the ped's owner decides (chosen).** Every emote goes to every game (the host relays it). Each game decides the
reactions of **its own** peds only, the ones it already moves and shares in the shared world, and sends what it decided as
a small reaction message: "my ped 0x1A07 cheers at player 2". Every other game plays the same animation and line on its copy of
that ped; movement (fleeing, gathering, brawling) comes along by itself because the owner moves the real ped and the shared
world copies its position. The escalation counters live with the owner too, per ped, fed by every player's emotes.

Why C: it is the shared world's own rule (whoever owns a ped moves it), so a reaction can never fight the world sync. Every ped
has exactly one decider, so there is nothing to disagree about; it is as consistent as A without the extra hop, and it scales
with players because the deciding is spread over the games that own streets. And it is the funniest robust one: the crowd that
forms around three dancing CJs is real peds walking over on the owner's game, and everyone sees them walk over. The cost is one
message per reaction (a few bytes, sent twice), well under the shared world's own traffic.

What is not exact: which recording of a line plays (the game picks one of several on each machine) and the exact frame an
animation starts (network latency, 30-100 ms). A brawling ped on a game that does not own it is a copy that follows the
owner's position and throws punches at its target when it is close; the punches a CJ takes are counted by that CJ's own game.

## Wire format

One new co-op message type, **13** (`kEmote` in `sa_net.cpp`; type 12 is Trash Talk's). The protocol version stays 5: every
existing message is unchanged, and a game that does not know type 13 drops it (an older host does not relay unknown types, so
with an older host emotes simply stay local). Bodies (`sa_emotes_core.h`):

| Body | Sent by | Holds |
|---|---|---|
| emote | the CJ's game, 3 times (deduplicated by sequence number) | emote, variant, in a car or not, position and facing, a seed |
| talk | the CJ's game, on a change and every 2 s while talking | talk on / off |
| react | a ped's owner, twice | up to 12 reactions: ped id (as the shared world shares it), reaction, the player it is about, variant |

A game with the mod off sends none of these and ignores them.

## Safety

- No save data, no co-op profile, nothing written to disk.
- Nothing is spawned: reactions use the peds that are there (looked up in the ped pool right before each script command). The
  camera for filming is a weapon given to a ped and taken back.
- Animation blocks (DANCING, RIOT, ON_LOOKERS, GANGS, RAPPING) and the camera model are streamed like any script's and released
  a minute after the last emote. Nothing loads a code overlay and nothing changes clothes; the mod does nothing at all while a
  cutscene's overlay is loaded, while the game is paused or the player is not in the game.
- Hooks in shared code are kept small: two lines in the network layer's receive and one in its loop, two lookups in the shared
  world (`copyHandle`, `isCopy`), the settings rows. `puppet::scriptHandle` and the 16-byte animation-name operand of
  `sa_script.cpp` are the same lines as on the Trash Talk branch, so the two branches merge without a conflict there.

## Testing

- `python3 tools/emotes_check.py`: the rules (stacking, escalation, brawl, gang war, dance-off rounds and verdicts, cops), the
  picks every game makes alike, the wire.
- Control channel: `emotes` (status, with `duel=PLAYER:PED:ROUND` for each dance-off), `emotes do NAME|NUMBER`, `emotes talk on|off`, `emotes force on|off|auto`, `emotes peds`
  (the peds reacting now).
- `python3 -I tools/emotes_live.py -n 3|4`: hidden games on this computer: connect, all players emote near the same peds, spam,
  emote mid-chase and in a car, fps with the mod on and off. Results are in the pull request.

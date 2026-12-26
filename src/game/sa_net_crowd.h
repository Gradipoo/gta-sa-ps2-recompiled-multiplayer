// [sa] Multiplayer: the same cars and people in the streets (docs/MULTIPLAYER.md "The streets").
//
// Every car and person belongs to the one game that made it: that game drives it, walks it and decides when it dies. It tells the others
// where it is (a Crowd message, about 15 a second), and they show a copy. Of players who are near each other only the one with the lowest
// number lets its game make new ones (makesOwn), so there is one traffic and not two on top of each other; who is alone has his own.
// What a player does to a copy - shoots it, gets into it - goes to the owner as an event: damage, or "I have taken it".
// Game thread, called by sa_net.cpp once a frame; makesOwn() from the game's own population code (sa_population.cpp).
#pragma once

#include "game/sa_net_touch.h"
#include "net/protocol.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gtasa::net::crowd
{
    constexpr uint32_t kOwnEvents = sa_net::kAnyOrderBelow; // event numbers below this are the game's own, a mod cannot send or see them
    enum : uint32_t { kEventHurt = 1, kEventTaken = 2, kEventMap = 3, kEventHit = 4, kEventKilled = 5, kEventShot = 6, kEventPush = 7, kEventThrown = 8, kEventBoom = 9, kEventPath = 10, kEventStuck = 11, kEventGone = 12, kEventHarm = 13, kEventRefused = 14, kEventBusted = 15 }; // value 0: the owner's number for it (hurt: value 1 how much); map: mapmods::mapSum(), value 1 the other mods' (modSum() in sa_net.cpp);
    // hurt with a value 2 of 1: not the car, who sits at its wheel. [sa fork] harm: people of the sender's game hit this player, value 0 how much, whole, value 1 (or none) how much their car lost (sa_net_harm.h)
    // [sa fork] taken with a value 1: to those whose it was not, value 1 is the player whose it was
    // hit: this player's own body lost value 0 and their car value 1 (kCarGone: it blew up); killed: to all, by player value 0
    // push: value 0 the owner's number for a car or kPlayersCar, then the twelve floats of a touch::Push
    // thrown, boom, path, stuck, gone: in the order of sa_net::things::Say (src/net/things.h)
    // shot: to all, the weapon and the three floats of where the bullet ended
    constexpr double kPassMs = 400.0; // so long the copy of a player who pushed something touches nothing: it does it again otherwise
    constexpr uint32_t kCarGone = 5000, kPlayersCar = 0xFFFFFFFFu;

    struct Around
    {
        int own;                           // this player's number
        bool connected;
        const sa_net::PlayerState &me;
        const bool *seen;                  // per player
        const sa_net::PlayerState *others; // per player
        const int32_t *ghosts;             // the script handles of the people and cars that stand for players
        size_t ghostCount;
        touch::Passing *passing;           // per player: their copy here
        const double *answerMs;            // per player
        const double *stateAge;            // [sa fork] per player: how long ago their last State came, below 0: none
        bool enterPressed;                 // the "enter a car" button went down
        double now;
        const std::string *names;          // [sa fork] per player, "": not known (yet)
    };
    // One frame: takes what arrived, shows it; `send`: this game's cars and people when it is time for them. Returns the events to send.
    std::vector<sa_net::ModEvent> update(const Around &at, const std::vector<sa_net::CrowdPart> &parts, const std::vector<sa_net::ModEvent> &events,
                                         std::vector<sa_net::CrowdOne> &send);
    // [sa fork] who a copy can be made of (also in a player's car, sa_net_riders.h)
    int shownModel(uint32_t ped);
    bool showablePerson(int model, uint8_t from);
    bool askForPerson(int model); // true: may be there, ask the game (kModelLoaded)
    void doneWithPerson(int model);
    int typeOfCopy(int type);
    bool isForeignCar(int32_t handle); // it stands for another game's, or a player's
    // [sa fork] player `p` got out of the car (the copy of it here) and somebody still sits in it: it stays, as the street's copy of that car as soon as
    // the player's game tells of it. Nobody tells of it: this game's own.
    void leaveBehind(int p, int32_t car, double now, bool empty = false); // empty: nobody does; the same car stays as well, but it goes when nobody tells of it
    int32_t takeBack(int p, int model, const float pos[3], double now); // the player gets in again: that car, no longer the street's; 0: none
    // [sa fork] Two players at one car, and this one does not get it: the player whose car it is, -1: nothing new. Told once
    int lostTo();
    void letGo(int32_t car); // this game's car stands where another player's same one does: this player out of it, and it goes
    bool keeps(int32_t car); // it was left behind and is another game's still
    void claim(int32_t car, double now); // this game's own from now on; its owner, if it has one, hears so
    void emptyStreets(bool on); // no traffic and nobody on foot here, ours or copies, until it is switched off (a race): what is there goes, nothing new comes
    bool emptied();
    uint8_t follows();    // [sa fork] PlayerState::follows of this player
    bool makesOwn();      // false: another player's game fills the streets here
    bool copiesLeft();          // copies are still in the world or being made
    // a car or person of the streets, ours or a copy: the player who looks after it << 16 | that player's number for it; false: none of them
    bool sharedName(uint32_t entity, int own, uint32_t &which);
    std::vector<sa_net::CrowdOne> stillCrowd(double now); // [sa fork] this game stands (the pause menu): what the others are told of its people meanwhile, for a moment
    bool provoked(int player, double now); // [sa fork] that player has hurt somebody of this game's a moment ago
    int policeCopies();                    // [sa fork] the others' policemen here: the game counts them as its own (sa_population.cpp)
    // [sa fork] the cars this game told of lately (address, number); the copies of the others' (owner << 16 | number, script handle)
    // the car this player drove and left, with another player near it: the game does not take it away, however far this player is
    bool besideFriend(uint32_t car);
    void eachOwnCar(const std::function<void(uint32_t car, uint32_t number)> &fn);
    void eachCopyCar(const std::function<void(uint32_t which, int32_t car)> &fn);
    // who sits beside and behind the driver of the streets' cars: what to tell the others, and what they told (sa_net_riders.h carries it)
    void tellRiders(std::vector<std::vector<uint8_t>> &out);
    void ridersHeard(int from, const std::vector<uint8_t> &b);
    int32_t copyCar(uint32_t which); // 0: no copy of it here
    uint32_t ownCar(uint32_t which); // the address of this game's car the others know by that number, 0: none
    // [sa fork] the trainer puts this player at the wheel of a car it found: may it be had (not a mission's, a locked one, a player's), and it is this game's now
bool mayTake(uint32_t car);
void take(uint32_t car, double now);
    // [sa fork] Wingman: somebody of the streets, ours or a copy, walks with this player from now on, as one the player recruited the game's own way
    // (follows, gets into the car, fights along). Not a script's people, players, or anybody in a car. Script handles, game thread.
    bool mayRecruit(int32_t ped);
    bool recruit(int32_t ped, double now, std::function<void(bool)> then); // false: may not. `then` hears whether they are in the group (not at all: no answer)
    void isRecruit(int32_t ped, std::function<void(bool)> then);
    void sendOff(int32_t ped); // out of the group, on their way
bool isCopyCar(uint32_t car);          // [sa fork] this car stands for another game's
    bool isPicture(uint32_t ped); // [sa fork] isCopy, and no co-op mod has it fight here (hold)
    bool isCopy(uint32_t ped); // [sa fork] this person stands for another game's
    // [sa fork] the copies (people or cars) farther than `beyond` metres from this player
    void eachFarCopy(bool cars, float beyond, const std::function<void(uint32_t)> &fn);
    uint32_t entityNamed(uint32_t which, int own); // its address here, 0: not (yet) there
    void worldGone();
    // [sa fork] a copy of another game's person (`which` as sharedName gives it) that the streets stop moving while on: a co-op mod
    // (Emotes, Wingman) has it fight or dance here. Game thread.
    void hold(uint32_t which, bool on);        // the world they stood in is gone
    // [sa fork] Which player hurt a car of this game's streets lately: when it blows up it is their doing (sa_net_harm.h blastFor).
    constexpr int kNobody = -1, kNotOurs = -2, kTold = -3;
    void hurtBy(uint32_t car, int player, bool nudge = false); // nudge: only touched it
    void hurtNear(const float at[3], int player); // every car around that place
    int whoHurt(uint32_t car, int own); // kNobody; kNotOurs: another game's, or no car; kTold: it blows up here because another player blew it up over there, and their game has told whom that hurt
    bool isStreetCar(uint32_t car);     // this game's own and not one that this player drives or has driven lately
    std::string report(); // for `net`: " streets=own|shared mine=N copies=N"
}

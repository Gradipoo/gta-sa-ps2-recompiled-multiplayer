// [sa fork] Cars that stand in a garage. The game keeps what stands in a safehouse's garage for its player and brings it back when the door opens;
// each player's game has its own. Told of as a car of the street, a friend could take it, and it was gone from its owner's garage for good; and two
// players' cars stood in each other. So nobody hears of a car in a garage while it is empty, and no clean-up takes it away.
// The places are read from the disc's text .ipl files (net/garages.h): every garage counts, whatever it is for. A garage that a map mod
// moves or adds is not known here.
#pragma once

#include <cstdint>

namespace gtasa
{
    class IsoImage;
}

namespace gtasa::net::garage
{
    void install(const IsoImage &disc); // once, before the game runs
    bool holds(const float pos[3]);
    bool sprays(const float pos[3]); // in a spray shop
    // a car in a garage, nobody in it. Not a script's (made by 2): a mission's has to be seen. `copies`: those as well, every copy is one.
    bool keeps(uint32_t car, bool copies = false);
}

// [sa fork] What the game's scripts have a player do: eat, use a vending machine, train at a gym machine, try clothes on, sit at the barber's. The others are told a
// number of this list, never a name, so nobody can make another game play an animation that is not in it. game/sa_net_acts.h shows it.
//
// No name here is backed by the repository: they are the ones the PC version's animation files are known to have, and the console's are
// taken to be the same. So the game that shows one first looks whether its own files have that block and that animation (has() there);
// a name that is wrong shows nothing.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <vector>

namespace sa_net::acts
{
    enum class How : uint8_t
    {
        Once, // plays through, then the person stands
        Stay, // keeps its last picture until the next one
        Loop
    };
    struct Act
    {
        const char *name, *block;
        How how;
    };
    inline constexpr Act kActs[] = { // the place is the number on the line: new ones go to the end
        {nullptr, nullptr, How::Once},
        {"EAT_Burger", "FOOD", How::Once}, {"EAT_Chicken", "FOOD", How::Once}, {"EAT_Pizza", "FOOD", How::Once}, {"EAT_Vomit_P", "FOOD", How::Once},
        {"VEND_Use", "VENDING", How::Stay}, {"VEND_Use_pt2", "VENDING", How::Stay}, {"VEND_Drink_P", "VENDING", How::Once}, {"VEND_Drink2_P", "VENDING", How::Once}, {"VEND_Eat_P", "VENDING", How::Once}, {"vend_eat1_P", "VENDING", How::Once},
        {"gym_tread_geton", "GYMNASIUM", How::Stay}, {"gym_tread_walk", "GYMNASIUM", How::Loop}, {"gym_tread_jog", "GYMNASIUM", How::Loop}, {"gym_tread_sprint", "GYMNASIUM", How::Loop}, {"gym_tread_tired", "GYMNASIUM", How::Loop},
        {"gym_tread_getoff", "GYMNASIUM", How::Once}, {"gym_tread_falloff", "GYMNASIUM", How::Once}, {"gym_walk_falloff", "GYMNASIUM", How::Once}, {"gym_jog_falloff", "GYMNASIUM", How::Once}, {"gym_tread_celebrate", "GYMNASIUM", How::Once},
        {"gym_bike_geton", "GYMNASIUM", How::Stay}, {"gym_bike_still", "GYMNASIUM", How::Loop}, {"gym_bike_slow", "GYMNASIUM", How::Loop}, {"gym_bike_pedal", "GYMNASIUM", How::Loop}, {"gym_bike_fast", "GYMNASIUM", How::Loop},
        {"gym_bike_faster", "GYMNASIUM", How::Loop}, {"gym_bike_getoff", "GYMNASIUM", How::Once}, {"gym_bike_celebrate", "GYMNASIUM", How::Once}, {"gym_shadowbox", "GYMNASIUM", How::Loop}, {"GYMshadowbox", "GYMNASIUM", How::Loop},
        {"gym_bp_geton", "BENCHPRESS", How::Stay}, {"gym_bp_up_A", "BENCHPRESS", How::Stay}, {"gym_bp_up_B", "BENCHPRESS", How::Stay}, {"gym_bp_up_smooth", "BENCHPRESS", How::Stay}, {"gym_bp_down", "BENCHPRESS", How::Stay},
        {"gym_bp_getoff", "BENCHPRESS", How::Once}, {"gym_bp_celebrate", "BENCHPRESS", How::Once},
        {"gym_free_pickup", "Freeweights", How::Stay}, {"gym_free_A", "Freeweights", How::Stay}, {"gym_free_B", "Freeweights", How::Stay}, {"gym_free_up_smooth", "Freeweights", How::Stay}, {"gym_free_down", "Freeweights", How::Stay},
        {"gym_free_loop", "Freeweights", How::Loop}, {"gym_free_putdown", "Freeweights", How::Once}, {"gym_free_celebrate", "Freeweights", How::Once}, {"gym_barbell", "Freeweights", How::Stay},
        {"CLO_Pose_In", "CLOTHES", How::Stay}, {"CLO_Pose_In_O", "CLOTHES", How::Stay}, {"CLO_Pose_Loop", "CLOTHES", How::Loop}, {"CLO_Pose_Torso", "CLOTHES", How::Stay}, {"CLO_Pose_Legs", "CLOTHES", How::Stay},
        {"CLO_Pose_Shoes", "CLOTHES", How::Stay}, {"CLO_Pose_Hat", "CLOTHES", How::Stay}, {"CLO_Pose_Watch", "CLOTHES", How::Stay}, {"CLO_Pose_Out", "CLOTHES", How::Once}, {"CLO_Pose_Out_O", "CLOTHES", How::Once},
        {"CLO_Buy", "CLOTHES", How::Once}, {"CLO_In", "CLOTHES", How::Once}, {"CLO_Out", "CLOTHES", How::Once},
        // the barber's chair and the tattoo shop: what the customer does (the barber and the tattooist are the shop's own people)
        {"BRB_Sit_In", "HAIRCUTS", How::Stay}, {"BRB_Sit_Loop", "HAIRCUTS", How::Loop}, {"BRB_Sit_Out", "HAIRCUTS", How::Once}, {"BRB_Hair_01", "HAIRCUTS", How::Stay}, {"BRB_Hair_02", "HAIRCUTS", How::Stay},
        {"BRB_Beard_01", "HAIRCUTS", How::Stay}, {"BRB_Buy", "HAIRCUTS", How::Once},
        {"TAT_Sit_In_P", "TATTOOS", How::Stay}, {"TAT_Sit_Loop_P", "TATTOOS", How::Loop}, {"TAT_Sit_Out_P", "TATTOOS", How::Once}, {"TAT_Back_Sit_In_P", "TATTOOS", How::Stay}, {"TAT_Back_Sit_Loop_P", "TATTOOS", How::Loop},
        {"TAT_Back_Sit_Out_P", "TATTOOS", How::Once}, {"TAT_ArmL_In_P", "TATTOOS", How::Stay}, {"TAT_ArmL_Pose_P", "TATTOOS", How::Loop}, {"TAT_ArmL_Out_P", "TATTOOS", How::Once}, {"TAT_ArmR_In_P", "TATTOOS", How::Stay},
        {"TAT_ArmR_Pose_P", "TATTOOS", How::Loop}, {"TAT_ArmR_Out_P", "TATTOOS", How::Once}, {"TAT_Back_In_P", "TATTOOS", How::Stay}, {"TAT_Back_Pose_P", "TATTOOS", How::Loop}, {"TAT_Back_Out_P", "TATTOOS", How::Once},
        {"TAT_Bel_In_P", "TATTOOS", How::Stay}, {"TAT_Bel_Pose_P", "TATTOOS", How::Loop}, {"TAT_Bel_Out_P", "TATTOOS", How::Once}, {"TAT_Che_In_P", "TATTOOS", How::Stay}, {"TAT_Che_Pose_P", "TATTOOS", How::Loop},
        {"TAT_Che_Out_P", "TATTOOS", How::Once},
        // dates, things picked up and put down, a bomb laid
        {"Playa_Kiss_01", "KISSING", How::Once}, {"Playa_Kiss_02", "KISSING", How::Once}, {"Playa_Kiss_03", "KISSING", How::Once}, {"gift_give", "KISSING", How::Once},
        {"liftup", "CARRY", How::Once}, {"liftup05", "CARRY", How::Once}, {"liftup105", "CARRY", How::Once}, {"putdwn", "CARRY", How::Once}, {"putdwn05", "CARRY", How::Once}, {"putdwn105", "CARRY", How::Once},
        {"BOM_Plant", "BOMBER", How::Once}, {"BOM_Plant_In", "BOMBER", How::Stay}, {"BOM_Plant_Loop", "BOMBER", How::Loop}, {"BOM_Plant_2Idle", "BOMBER", How::Once}};
    constexpr uint8_t kLastAct = static_cast<uint8_t>(std::size(kActs) - 1);
    constexpr size_t kLongestName = 23; // what the game's task keeps of one

    inline bool sameName(const char *x, const char *y) // whatever the case
    {
        const auto small = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
        for (; *x && small(*x) == small(*y); ++x, ++y)
            ;
        return small(*x) == small(*y);
    }
    // its number, 0: not in the list
    inline uint8_t numberOf(const char *name)
    {
        for (uint8_t k = 1; k <= kLastAct; ++k)
            if (sameName(name, kActs[k].name))
                return k;
        return 0;
    }

    struct Now // what somebody does; `count` goes on with every beginning, so that the same one twice is seen twice
    {
        uint8_t is = 0, count = 0;
        bool operator==(const Now &o) const { return is == o.is && count == o.count; }
    };
    // the body of the co-op message "gear": u8 bits (1: the phone is out), u8 number, u8 count
    inline std::vector<uint8_t> write(bool phone, Now a) { return {static_cast<uint8_t>(phone ? 1 : 0), a.is, a.count}; }
    inline bool read(const std::vector<uint8_t> &b, bool &phone, Now &a)
    {
        if (b.size() != 3 || b[0] > 1 || b[1] > kLastAct)
            return false;
        phone = b[0] != 0, a = {b[1], b[2]};
        return true;
    }
}

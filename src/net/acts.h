// [sa fork] What the game's scripts have a player do: eat, use a vending machine, train at a gym machine, try clothes on, sit at the barber's, gamble. And
// how a player gets into and out of a vehicle, which the game's own tasks do. The others are told a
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
        // getting into and out of a vehicle: the game's own tasks play these (kFirstRide to kLastRide)
        {"CAR_Lshuffle_RHS", "PED", How::Stay}, {"CAR_alignHI_LHS", "PED", How::Stay}, {"CAR_alignHI_RHS", "PED", How::Stay}, {"CAR_align_LHS", "PED", How::Stay}, {"CAR_align_RHS", "PED", How::Stay}, {"CAR_close_LHS", "PED", How::Stay}, {"CAR_close_RHS", "PED", How::Stay}, {"CAR_closedoorL_LHS", "PED", How::Stay}, {"CAR_closedoorL_RHS", "PED", How::Stay}, {"CAR_closedoor_LHS", "PED", How::Stay}, {"CAR_closedoor_RHS", "PED", How::Stay}, {"CAR_doorlocked_LHS", "PED", How::Stay}, {"CAR_doorlocked_RHS", "PED", How::Stay}, {"CAR_getinL_LHS", "PED", How::Stay}, {"CAR_getinL_RHS", "PED", How::Stay}, {"CAR_getin_LHS", "PED", How::Stay}, {"CAR_getin_RHS", "PED", How::Stay}, {"CAR_getoutL_LHS", "PED", How::Stay}, {"CAR_getoutL_RHS", "PED", How::Stay}, {"CAR_getout_LHS", "PED", How::Stay}, {"CAR_getout_RHS", "PED", How::Stay}, {"CAR_jackedLHS", "PED", How::Stay}, {"CAR_jackedRHS", "PED", How::Stay}, {"CAR_jumpin_LHS", "PED", How::Stay}, {"CAR_open_LHS", "PED", How::Stay}, {"CAR_open_RHS", "PED", How::Stay}, {"CAR_pulloutL_LHS", "PED", How::Stay}, {"CAR_pulloutL_RHS", "PED", How::Stay}, {"CAR_pullout_LHS", "PED", How::Stay}, {"CAR_pullout_RHS", "PED", How::Stay}, {"CAR_shuffle_RHS", "PED", How::Stay},
        {"TRUCK_ALIGN_LHS", "TRUCK", How::Stay}, {"TRUCK_ALIGN_RHS", "TRUCK", How::Stay}, {"TRUCK_Shuffle", "TRUCK", How::Stay}, {"TRUCK_close_LHS", "TRUCK", How::Stay}, {"TRUCK_close_RHS", "TRUCK", How::Stay}, {"TRUCK_closedoor_LHS", "TRUCK", How::Stay}, {"TRUCK_closedoor_RHS", "TRUCK", How::Stay}, {"TRUCK_getin_LHS", "TRUCK", How::Stay}, {"TRUCK_getin_RHS", "TRUCK", How::Stay}, {"TRUCK_getout_LHS", "TRUCK", How::Stay}, {"TRUCK_getout_RHS", "TRUCK", How::Stay}, {"TRUCK_jackedLHS", "TRUCK", How::Stay}, {"TRUCK_jackedRHS", "TRUCK", How::Stay}, {"TRUCK_open_LHS", "TRUCK", How::Stay}, {"TRUCK_open_RHS", "TRUCK", How::Stay}, {"TRUCK_pullout_LHS", "TRUCK", How::Stay}, {"TRUCK_pullout_RHS", "TRUCK", How::Stay},
        {"VAN_close_back_LHS", "VAN", How::Stay}, {"VAN_close_back_RHS", "VAN", How::Stay}, {"VAN_getin_Back_LHS", "VAN", How::Stay}, {"VAN_getin_Back_RHS", "VAN", How::Stay}, {"VAN_getout_back_LHS", "VAN", How::Stay}, {"VAN_getout_back_RHS", "VAN", How::Stay}, {"VAN_open_back_LHS", "VAN", How::Stay}, {"VAN_open_back_RHS", "VAN", How::Stay},
        {"BUS_close", "BUS", How::Stay}, {"BUS_getin_LHS", "BUS", How::Stay}, {"BUS_getin_RHS", "BUS", How::Stay}, {"BUS_getout_LHS", "BUS", How::Stay}, {"BUS_getout_RHS", "BUS", How::Stay}, {"BUS_jacked_LHS", "BUS", How::Stay}, {"BUS_open", "BUS", How::Stay}, {"BUS_open_RHS", "BUS", How::Stay}, {"BUS_pullout_LHS", "BUS", How::Stay},
        {"COACH_inL", "COACH", How::Stay}, {"COACH_inR", "COACH", How::Stay}, {"COACH_opnL", "COACH", How::Stay}, {"COACH_opnR", "COACH", How::Stay}, {"COACH_outL", "COACH", How::Stay}, {"COACH_outR", "COACH", How::Stay},
        {"TANK_align_LHS", "TANK", How::Stay}, {"TANK_close_LHS", "TANK", How::Stay}, {"TANK_doorlocked", "TANK", How::Stay}, {"TANK_getin_LHS", "TANK", How::Stay}, {"TANK_getout_LHS", "TANK", How::Stay}, {"TANK_open_LHS", "TANK", How::Stay},
        {"KART_getin_LHS", "KART", How::Stay}, {"KART_getin_RHS", "KART", How::Stay}, {"KART_getout_LHS", "KART", How::Stay}, {"KART_getout_RHS", "KART", How::Stay},
        {"QUAD_getoff_B", "QUAD", How::Stay}, {"QUAD_getoff_LHS", "QUAD", How::Stay}, {"QUAD_getoff_RHS", "QUAD", How::Stay}, {"QUAD_geton_LHS", "QUAD", How::Stay}, {"QUAD_geton_RHS", "QUAD", How::Stay},
        {"BIKEs_getoffBACK", "BIKES", How::Stay}, {"BIKEs_getoffLHS", "BIKES", How::Stay}, {"BIKEs_getoffRHS", "BIKES", How::Stay}, {"BIKEs_jumponL", "BIKES", How::Stay}, {"BIKEs_jumponR", "BIKES", How::Stay},
        {"BIKEv_getoffBACK", "BIKEV", How::Stay}, {"BIKEv_getoffLHS", "BIKEV", How::Stay}, {"BIKEv_getoffRHS", "BIKEV", How::Stay}, {"BIKEv_jumponL", "BIKEV", How::Stay}, {"BIKEv_jumponR", "BIKEV", How::Stay},
        {"BIKEh_getoffBACK", "BIKEH", How::Stay}, {"BIKEh_getoffLHS", "BIKEH", How::Stay}, {"BIKEh_getoffRHS", "BIKEH", How::Stay}, {"BIKEh_jumponL", "BIKEH", How::Stay}, {"BIKEh_jumponR", "BIKEH", How::Stay},
        {"BIKEd_getoffBACK", "BIKED", How::Stay}, {"BIKEd_getoffLHS", "BIKED", How::Stay}, {"BIKEd_getoffRHS", "BIKED", How::Stay}, {"BIKEd_jumponL", "BIKED", How::Stay}, {"BIKEd_jumponR", "BIKED", How::Stay},
        {"WF_getoffBACK", "WAYFARER", How::Stay}, {"WF_getoffLHS", "WAYFARER", How::Stay}, {"WF_getoffRHS", "WAYFARER", How::Stay}, {"WF_jumponL", "WAYFARER", How::Stay}, {"WF_jumponR", "WAYFARER", How::Stay},
        {"BMX_getoffBACK", "BMX", How::Stay}, {"BMX_getoffLHS", "BMX", How::Stay}, {"BMX_getoffRHS", "BMX", How::Stay}, {"BMX_jumponL", "BMX", How::Stay}, {"BMX_jumponR", "BMX", How::Stay},
        {"CHOPPA_getoffBACK", "CHOPPA", How::Stay}, {"CHOPPA_getoffLHS", "CHOPPA", How::Stay}, {"CHOPPA_getoffRHS", "CHOPPA", How::Stay}, {"CHOPPA_jumponL", "CHOPPA", How::Stay}, {"CHOPPA_jumponR", "CHOPPA", How::Stay},
        {"MTB_getoffBACK", "MTB", How::Stay}, {"MTB_getoffLHS", "MTB", How::Stay}, {"MTB_getoffRHS", "MTB", How::Stay}, {"MTB_jumponL", "MTB", How::Stay}, {"MTB_jumponR", "MTB", How::Stay},
        // 0.5.0 has the list up to here. The numbers travel, so new ones go to the end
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
        {"BOM_Plant", "BOMBER", How::Once}, {"BOM_Plant_In", "BOMBER", How::Stay}, {"BOM_Plant_Loop", "BOMBER", How::Loop}, {"BOM_Plant_2Idle", "BOMBER", How::Once},
        // at the casino's tables and machines (the dealers are the casino's own people)
        {"cards_in", "CASINO", How::Stay}, {"cards_loop", "CASINO", How::Loop}, {"cards_pick_01", "CASINO", How::Stay}, {"cards_pick_02", "CASINO", How::Stay}, {"cards_raise", "CASINO", How::Stay}, {"cards_win", "CASINO", How::Stay}, {"cards_lose", "CASINO", How::Stay}, {"cards_out", "CASINO", How::Once},
        {"Roulette_in", "CASINO", How::Stay}, {"Roulette_loop", "CASINO", How::Loop}, {"Roulette_bet", "CASINO", How::Stay}, {"Roulette_win", "CASINO", How::Stay}, {"Roulette_lose", "CASINO", How::Stay}, {"Roulette_out", "CASINO", How::Once},
        {"Slot_in", "CASINO", How::Stay}, {"Slot_bet_01", "CASINO", How::Stay}, {"Slot_bet_02", "CASINO", How::Stay}, {"Slot_Plyr", "CASINO", How::Stay}, {"Slot_wait", "CASINO", How::Loop}, {"Slot_win_out", "CASINO", How::Once}, {"Slot_lose_out", "CASINO", How::Once}, {"wof", "CASINO", How::Once}};
    static_assert(std::size(kActs) <= 256, "the number is one byte on the line");
    constexpr uint8_t kLastAct = static_cast<uint8_t>(std::size(kActs) - 1);
    constexpr uint8_t firstRide()
    {
        uint8_t k = 1;
        while (kActs[k].name[0] != 'C' || kActs[k].name[1] != 'A' || kActs[k].name[2] != 'R')
            ++k;
        return k;
    }
    constexpr uint8_t lastRide()
    {
        uint8_t k = firstRide();
        while (kActs[k + 1].name[0] != 'B' || kActs[k + 1].name[1] != 'R' || kActs[k + 1].name[2] != 'B')
            ++k;
        return k;
    }
    constexpr uint8_t kFirstRide = firstRide(), kLastRide = lastRide(); // a vehicle's door and seat
    constexpr bool rides(uint8_t act) { return act >= kFirstRide && act <= kLastRide; }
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

    // Who opens a taken car's door pulls the one inside out: the number of what that person does meanwhile, 0: `act` is not such a pull.
    // `right`: through the right door
    inline uint8_t pulledBy(uint8_t act, bool &right)
    {
        right = false;
        if (!rides(act) || !std::strstr(kActs[act].name, "_pullout"))
            return 0;
        right = std::strstr(kActs[act].name, "_RHS") != nullptr;
        const char *block = kActs[act].block;
        return numberOf(std::strcmp(block, "TRUCK") == 0 ? right ? "TRUCK_jackedRHS" : "TRUCK_jackedLHS" : std::strcmp(block, "BUS") == 0 ? "BUS_jacked_LHS" : right ? "CAR_jackedRHS" : "CAR_jackedLHS");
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

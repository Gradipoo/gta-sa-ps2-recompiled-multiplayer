// [sa fork] Multiplayer: what a player's CJ says ("Hit me then, fool") is heard by everybody near him. The game lets nobody but its own player talk
// with CJ's voice, and which recording it takes depends on that player's mood, stars and body: so the choice itself is told, and the copy of that
// player plays the same one. The bodies are of their own type (sa_coop_bridge.cpp kVoice). Game thread.
#pragma once

#include "game/sa_net_world.h"
#include "util/clock.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace gtasa::net::voice
{
    // A person's speech entity (disassembly 2026-12-26, CPed::Say 0x2EC030 and what it calls): 0..4 voice type, 2 is the player's
    constexpr uint32_t kSpeech = 0x2A4u, kType = 0x9Eu, kTalks = 0xA4u, kSound = 0xB0u, kBank = 0xB2u, kSlot = 0xB4u, kVolume = 0xB8u, kContext = 0xBCu;
    constexpr uint8_t kPlayersVoice = 2;
    constexpr uint32_t kFnFreeSlot = 0x00563170u; // the number of a free place for a recording, -1: none
    constexpr uint32_t kFnPlay = 0x00562E40u;     // (speech, delay): loads its bank into its place and plays its sound
    constexpr uint32_t kSounds = 400u, kBanks = 1024u; // more than any bank or the game has
    constexpr float kHeard = 40.0f; // metres: the game's own limit
    constexpr double kLateMs = 1500.0;
    constexpr float kLoud = -3.0f; // decibels: what the game gives its own player's lines

    struct Line
    {
        uint16_t sound = 0, bank = 0, context = 0;
    };
    inline uint32_t g_told = 0, g_heard = 0, g_played = 0;
    inline uint32_t rd16u(uint32_t at) { return sa_guest::rd16(at) & 0xFFFFu; }

    // this player's: a body when a line has just begun
    inline std::vector<uint8_t> tell(uint32_t ped)
    {
        static uint32_t was = 0; // the line that is on, 0: none
        const uint32_t speech = ped + kSpeech;
        if (!ped || sa_guest::rd8(speech + kType) != kPlayersVoice || !sa_guest::rd8(speech + kTalks))
            return was = 0, std::vector<uint8_t>{};
        const uint32_t sound = rd16u(speech + kSound), bank = rd16u(speech + kBank), context = rd16u(speech + kContext);
        const uint32_t is = (bank << 16 | sound) + 1u;
        if (is == was || sound >= kSounds || bank >= kBanks)
            return {};
        was = is, ++g_told;
        std::vector<uint8_t> b;
        for (const uint32_t v : {sound, bank, context})
            b.push_back(static_cast<uint8_t>(v)), b.push_back(static_cast<uint8_t>(v >> 8));
        return b;
    }

    // `ped`: that player's copy here
    inline void play(int32_t ped, const Line &line, double now)
    {
        trainer::postGuest([ped, line, now](uint32_t, uint32_t v0, int stage) {
            trainer::GuestStep step;
            const uint32_t who = world::pedOf(ped), speech = who + kSpeech;
            // somebody else's skin has another voice of its own, whose places are not kept for this
            if (stage > 1 || !who || sa_guest::rd16(who + world::a::kEntModelIndex) != 0 || sa_guest::rd8(speech + kTalks) || sa_clock::nowMsF() - now > kLateMs)
                return step;
            step.done = false;
            if (!stage)
                return step.addr = kFnFreeSlot, step;
            const int32_t slot = static_cast<int16_t>(v0);
            if (slot < 0 || slot > 4)
                return step.done = true, step;
            sa_guest::wr16(speech + kSound, line.sound), sa_guest::wr16(speech + kBank, line.bank), sa_guest::wr16(speech + kContext, line.context);
            sa_guest::wr16(speech + kSlot, static_cast<uint16_t>(slot)), world::wrf(speech + kVolume, kLoud), sa_guest::wr8(speech + kTalks, 1);
            step.addr = kFnPlay, step.a[0] = speech, step.a[1] = 0, ++g_played;
            return step;
        });
    }
    inline void heard(const std::vector<uint8_t> &b, int32_t ped, double now)
    {
        if (b.size() != 6)
            return;
        const Line line{static_cast<uint16_t>(b[0] | b[1] << 8), static_cast<uint16_t>(b[2] | b[3] << 8), static_cast<uint16_t>(b[4] | b[5] << 8)};
        const uint32_t who = world::pedOf(ped), me = sa_guest::rd32(world::a::kPlayersPed);
        ++g_heard;
        if (line.sound >= kSounds || line.bank >= kBanks || !who || !me)
            return;
        float at[3], mine[3];
        world::entityPosition(who, at), world::entityPosition(me, mine);
        if (std::hypot(at[0] - mine[0], at[1] - mine[1], at[2] - mine[2]) < kHeard)
            play(ped, line, now);
    }
    inline std::string report()
    {
        char t[64];
        std::snprintf(t, sizeof t, " voice=%u,%u,%u", g_told, g_heard, g_played); // lines told, heard, played on a copy
        return t;
    }
}

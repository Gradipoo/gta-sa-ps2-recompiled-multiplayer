// [sa] The multiplayer protocol (docs/MULTIPLAYER.md): THE one place that says what is on the wire. Header-only standard C++, no
// sockets, no game: tests/net/net_test.cpp includes it alone.
//
// UDP, one datagram = one message. All numbers are little endian, floats are IEEE 754 single, sizes are fixed: a datagram whose
// length is not exactly the length of its type is dropped. Every field is checked in decodeMessage(); a message is used whole or not at all.
//
//   header (12 bytes)   u32 magic "SAnt" | u16 kProtocol | u8 type | u8 0 | u32 token (0 until the host gave one)
//
//   type          from    bytes after the header
//   1 Hello       guest   u32 nonce, u32 gameVersion, u64 cookie (0 in the first one), zeros up to kHelloBytes
//   2 Challenge   host    u32 nonce, u64 cookie
//   3 Welcome     host    u32 nonce, u32 token, u8 playerId, u8 maxPlayers, u16 0
//   4 Refuse      host    u32 nonce, u8 reason, 3 x u8 0
//   5 Ping        both    u32 time (ms, the sender's clock), u8 players (host: bit n = player n is here), 3 x u8 0
//   6 Pong        both    u32 time (copied from the Ping), 4 x u8 0
//   7 State       both    PlayerState, see encodeState(); the host passes every guest's on to the other guests
//   8 Leave       both    u8 reason, 3 x u8 0
//
// Joining: Hello -> Challenge -> Hello with the cookie -> Welcome. The host keeps nothing about an address before the cookie came
// back, so a forged sender address costs it one small answer (smaller than the Hello). From the Welcome on, every datagram in both
// directions carries the guest's token and must come from the same address.
//
// Changing anything here: raise kProtocol. Two different protocol numbers never play together.
#pragma once

#include "util/bytes.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace sa_net
{
    constexpr uint32_t kMagic = 0x746E4153u; // "SAnt"
    constexpr uint16_t kProtocol = 1;
    constexpr int kMaxPlayers = 4; // player 0 is the host
    constexpr size_t kHeaderBytes = 12, kHelloBytes = 64, kStateBytes = kHeaderBytes + 64;
    constexpr size_t kMaxBytes = 128; // the receive buffer: more than any message, far below any network's packet limit

    enum class Type : uint8_t { Hello = 1, Challenge, Welcome, Refuse, Ping, Pong, State, Leave };
    enum class Reason : uint8_t { None = 0, Full, OtherProtocol, OtherGame, Bye, Timeout, Count };

    // what a player does; all of it is the sender's own business: nobody else simulates this player
    struct PlayerState
    {
        enum : uint16_t { Dead = 1, InAir = 2, InVehicle = 4, AllFlags = 7 };
        uint8_t id = 0;         // which player
        uint32_t seq = 0;       // +1 per State of this player; an older one than the last is dropped
        uint32_t time = 0;      // ms on the sender's clock: only differences mean something
        uint16_t flags = 0;
        uint8_t area = 0;       // the interior (0: outside); two players see each other only in the same one
        uint8_t weapon = 0;     // the game's weapon type, 0..46 (0: fist)
        uint8_t health = 0, armour = 0;
        float pos[3] = {};      // metres
        float vel[3] = {};      // metres per second
        float heading = 0;      // radians, -pi..pi, 0 = north
        // the vehicle (zeros unless InVehicle); pos / vel are the vehicle's then
        uint16_t model = 0;     // 400..611, the disc's ids
        uint16_t carHealth = 0; // 0..1000 and a little more
        uint8_t colour[2] = {};
        uint8_t seat = 0;       // 0 = driver (the only one sent today)
        float quat[4] = {0, 0, 0, 1}; // x, y, z, w; length 1
    };

    struct Message
    {
        Type type = Type::Ping;
        uint32_t token = 0;
        uint32_t nonce = 0, gameVersion = 0; // Hello / Challenge / Welcome / Refuse
        uint64_t cookie = 0;                 // Hello / Challenge
        uint32_t newToken = 0;               // Welcome
        uint8_t playerId = 0, maxPlayers = 0; // Welcome
        Reason reason = Reason::None;        // Refuse / Leave
        uint32_t time = 0;                   // Ping / Pong
        uint8_t players = 0;                 // Ping
        PlayerState state;                   // State
    };

    // the limits a State must keep to (the map is 6000 m wide; planes may leave it)
    constexpr float kMaxXY = 20000.0f, kMinZ = -1000.0f, kMaxZ = 5000.0f, kMaxSpeed = 400.0f, kPi = 3.14159265f;
    constexpr uint16_t kFirstVehicle = 400, kLastVehicle = 611;
    constexpr uint8_t kLastWeapon = 46;

    // the datagram length of a type; 0: no such type
    inline size_t messageBytes(Type t)
    {
        switch (t)
        {
        case Type::Hello: return kHelloBytes;
        case Type::Challenge: return kHeaderBytes + 12;
        case Type::Welcome: return kHeaderBytes + 12;
        case Type::Refuse: return kHeaderBytes + 8;
        case Type::Ping: return kHeaderBytes + 8;
        case Type::Pong: return kHeaderBytes + 8;
        case Type::State: return kStateBytes;
        case Type::Leave: return kHeaderBytes + 4;
        }
        return 0;
    }

    // a finite number in lo..hi (NaN and infinity are neither)
    inline bool inRange(float v, float lo, float hi) { return v >= lo && v <= hi; }

    // every field of a State that the game may act on is in its range
    inline bool validState(const PlayerState &s)
    {
        if (s.id >= kMaxPlayers || (s.flags & ~PlayerState::AllFlags) || s.weapon > kLastWeapon || !inRange(s.heading, -3.2f, 3.2f))
            return false;
        if (!inRange(s.pos[0], -kMaxXY, kMaxXY) || !inRange(s.pos[1], -kMaxXY, kMaxXY) || !inRange(s.pos[2], kMinZ, kMaxZ))
            return false;
        for (float v : s.vel)
            if (!inRange(v, -kMaxSpeed, kMaxSpeed))
                return false;
        if (!(s.flags & PlayerState::InVehicle))
            return true;
        float len = 0;
        for (float q : s.quat)
        {
            if (!inRange(q, -1.01f, 1.01f))
                return false;
            len += q * q;
        }
        return s.model >= kFirstVehicle && s.model <= kLastVehicle && s.carHealth <= 2000 && s.seat <= 8 && inRange(len, 0.9f, 1.1f);
    }

    namespace detail
    {
        inline float leF32(const uint8_t *p)
        {
            const uint32_t bits = sa_util::le32(p);
            float v;
            std::memcpy(&v, &bits, 4);
            return v;
        }
        // the 64 bytes of a State after the header
        inline void encodeState(std::vector<uint8_t> &o, const PlayerState &s)
        {
            o.push_back(s.id), o.push_back(s.area), o.push_back(s.weapon), o.push_back(s.seat);
            sa_util::putLe32(o, s.seq);
            sa_util::putLe32(o, s.time);
            sa_util::putLe16(o, s.flags);
            o.push_back(s.health), o.push_back(s.armour);
            for (float v : s.pos)
                sa_util::putLeF32(o, v);
            for (float v : s.vel)
                sa_util::putLeF32(o, v);
            sa_util::putLeF32(o, s.heading);
            sa_util::putLe16(o, s.model);
            sa_util::putLe16(o, s.carHealth);
            o.push_back(s.colour[0]), o.push_back(s.colour[1]);
            sa_util::putLe16(o, 0);
            for (float q : s.quat) // 16 bits each: 32767 = 1.0
                sa_util::putLe16(o, static_cast<uint16_t>(static_cast<int16_t>(std::lround(std::fmax(-1.0f, std::fmin(1.0f, q)) * 32767.0f))));
            sa_util::putLe32(o, 0);
        }
        inline void decodeState(const uint8_t *p, PlayerState &s)
        {
            s.id = p[0], s.area = p[1], s.weapon = p[2], s.seat = p[3];
            s.seq = sa_util::le32(p + 4), s.time = sa_util::le32(p + 8), s.flags = sa_util::le16(p + 12);
            s.health = p[14], s.armour = p[15];
            for (int i = 0; i < 3; ++i)
                s.pos[i] = leF32(p + 16 + 4 * i), s.vel[i] = leF32(p + 28 + 4 * i);
            s.heading = leF32(p + 40);
            s.model = sa_util::le16(p + 44), s.carHealth = sa_util::le16(p + 46);
            s.colour[0] = p[48], s.colour[1] = p[49];
            for (int i = 0; i < 4; ++i)
                s.quat[i] = static_cast<float>(static_cast<int16_t>(sa_util::le16(p + 52 + 2 * i))) / 32767.0f;
        }
    }

    // the datagram of `m`
    inline std::vector<uint8_t> encodeMessage(const Message &m)
    {
        std::vector<uint8_t> o;
        o.reserve(kMaxBytes);
        sa_util::putLe32(o, kMagic);
        sa_util::putLe16(o, kProtocol);
        o.push_back(static_cast<uint8_t>(m.type)), o.push_back(0);
        sa_util::putLe32(o, m.token);
        switch (m.type)
        {
        case Type::Hello:
            sa_util::putLe32(o, m.nonce), sa_util::putLe32(o, m.gameVersion), sa_util::putLe64(o, m.cookie);
            break;
        case Type::Challenge: sa_util::putLe32(o, m.nonce), sa_util::putLe64(o, m.cookie); break;
        case Type::Welcome:
            sa_util::putLe32(o, m.nonce), sa_util::putLe32(o, m.newToken);
            o.push_back(m.playerId), o.push_back(m.maxPlayers);
            break;
        case Type::Refuse:
            sa_util::putLe32(o, m.nonce);
            o.push_back(static_cast<uint8_t>(m.reason));
            break;
        case Type::Ping:
            sa_util::putLe32(o, m.time);
            o.push_back(m.players);
            break;
        case Type::Pong: sa_util::putLe32(o, m.time); break;
        case Type::State: detail::encodeState(o, m.state); break;
        case Type::Leave: o.push_back(static_cast<uint8_t>(m.reason)); break;
        }
        o.resize(messageBytes(m.type), 0);
        return o;
    }

    enum class Decoded { Ok, Bad, OtherProtocol }; // OtherProtocol: a Hello of another kProtocol (the host answers with a Refuse)

    // the message in `n` bytes at `p`; `out` is only complete when the answer is Ok (OtherProtocol: type and nonce)
    inline Decoded decodeMessage(const uint8_t *p, size_t n, Message &out)
    {
        out = Message{};
        if (!p || n < kHeaderBytes || n > kMaxBytes || sa_util::le32(p) != kMagic)
            return Decoded::Bad;
        out.type = static_cast<Type>(p[6]);
        out.token = sa_util::le32(p + 8);
        const uint8_t *b = p + kHeaderBytes;
        if (sa_util::le16(p + 4) != kProtocol)
        {
            // every version's Hello and Refuse start the same way, so the two sides can say why they do not fit
            if ((out.type != Type::Hello && out.type != Type::Refuse) || n < kHeaderBytes + 4)
                return Decoded::Bad;
            out.nonce = sa_util::le32(b);
            return Decoded::OtherProtocol;
        }
        if (messageBytes(out.type) == 0 || n != messageBytes(out.type))
            return Decoded::Bad;
        auto reason = [&](uint8_t v) {
            out.reason = static_cast<Reason>(v);
            return v < static_cast<uint8_t>(Reason::Count) ? Decoded::Ok : Decoded::Bad;
        };
        switch (out.type)
        {
        case Type::Hello: out.nonce = sa_util::le32(b), out.gameVersion = sa_util::le32(b + 4), out.cookie = sa_util::le64(b + 8); break;
        case Type::Challenge: out.nonce = sa_util::le32(b), out.cookie = sa_util::le64(b + 4); break;
        case Type::Welcome:
            out.nonce = sa_util::le32(b), out.newToken = sa_util::le32(b + 4), out.playerId = b[8], out.maxPlayers = b[9];
            if (!out.newToken || out.playerId == 0 || out.playerId >= kMaxPlayers || out.maxPlayers > kMaxPlayers)
                return Decoded::Bad;
            break;
        case Type::Refuse: out.nonce = sa_util::le32(b); return reason(b[4]);
        case Type::Ping: out.time = sa_util::le32(b), out.players = b[4]; break;
        case Type::Pong: out.time = sa_util::le32(b); break;
        case Type::State:
            detail::decodeState(b, out.state);
            return validState(out.state) ? Decoded::Ok : Decoded::Bad;
        case Type::Leave: return reason(b[0]);
        }
        return Decoded::Ok;
    }
}

// [sa fork] See sa_coop_bridge.h.
#include "game/sa_coop_bridge.h"

#include "game/sa_addr.h"
#include "game/sa_coopmods.h"
#include "game/sa_fork.h"
#include "game/sa_emotes.h"
#include "game/sa_guest.h"
#include "game/sa_net_crowd.h"
#include "game/sa_net_world.h"
#include "game/sa_networld.h"
#include "game/sa_puppet.h"
#include "game/sa_trashtalk.h"
#include "game/sa_wingman.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <utility>

namespace gtasa::net::coop
{
    namespace
    {
        namespace a = ::gtasa::addr;
        namespace n = ::gtasa::addr::net;
        constexpr uint8_t kTalk = 12, kEmotes = 13, kWingman = 14, kModList = 15; // our old message types
        constexpr size_t kPartBytes = 4 * (sa_net::kMaxEventValues - 2);         // 56
        constexpr size_t kMostBytes = 4096;                                       // a body longer than this is not ours

        Seat g_seats[sa_net::kMaxPlayers];
        int g_own = -1;
        bool g_in = false;
        uint16_t g_seq = 0;

        // the parts of a body from one player, as they come (in order: events keep it)
        struct Partial
        {
            uint16_t seq = 0;
            uint8_t next = 0, parts = 0;
            uint32_t bytes = 0;
            std::vector<uint8_t> body;
        };
        std::map<std::pair<int, uint8_t>, Partial> g_partial;

        void deliver(uint8_t type, int from, const std::vector<uint8_t> &body)
        {
            switch (type)
            {
            case kTalk: trashtalk::netReceived(from, body.data(), body.size()); break;
            case kEmotes: emotes::netReceived(from, body.data(), body.size()); break;
            case kWingman: wingman::netReceived(from, body.data(), body.size()); break;
            case kModList: coopmods::netReceived(from, body.data(), body.size()); break;
            default: break;
            }
        }
        void take(const sa_net::ModEvent &e)
        {
            if (e.count < 2 || e.from >= sa_net::kMaxPlayers || e.from == g_own)
                return;
            const uint8_t type = static_cast<uint8_t>(e.id - kEventBase);
            const uint16_t seq = static_cast<uint16_t>(e.value[0] >> 16);
            const uint8_t part = static_cast<uint8_t>(e.value[0] >> 8), parts = static_cast<uint8_t>(e.value[0]);
            const uint32_t bytes = e.value[1];
            if (!parts || part >= parts || bytes > kMostBytes || bytes > parts * kPartBytes)
                return;
            Partial &p = g_partial[{e.from, type}];
            if (part == 0)
                p = Partial{seq, 0, parts, bytes, {}};
            if (p.seq != seq || p.next != part || p.parts != parts || p.bytes != bytes)
                return; // a part of a body whose beginning was not seen (a game that joined in its middle)
            const size_t here = std::min(kPartBytes, static_cast<size_t>(bytes) - p.body.size());
            const size_t had = p.body.size();
            p.body.resize(had + here);
            std::memcpy(p.body.data() + had, &e.value[2], here);
            if (++p.next == parts)
            {
                deliver(type, e.from, p.body);
                p = Partial{};
            }
        }
        void put(uint8_t type, const std::vector<uint8_t> &body, uint8_t to, std::vector<sa_net::ModEvent> &send)
        {
            if (body.empty() || body.size() > kMostBytes)
                return;
            for (sa_net::ModEvent &e : split(type, g_seq++, body, to))
                send.push_back(e);
        }
    }
    int32_t ghostPedOf(int p) { return p >= 0 && p < sa_net::kMaxPlayers && p != g_own && g_seats[p].here ? g_seats[p].ped : 0; }
    const Seat &seatOf(int p)
    {
        static const Seat none;
        return p >= 0 && p < sa_net::kMaxPlayers && p != g_own ? g_seats[p] : none;
    }
    int ownId() { return g_in ? g_own : -1; }

    std::vector<sa_net::ModEvent> split(uint8_t type, uint16_t seq, const std::vector<uint8_t> &body, uint8_t to)
    {
        std::vector<sa_net::ModEvent> out;
        const size_t parts = std::max<size_t>(1, (body.size() + kPartBytes - 1) / kPartBytes);
        for (size_t k = 0; k < parts && parts <= 255; ++k)
        {
            sa_net::ModEvent e;
            e.id = kEventBase + type, e.to = to;
            const size_t from = k * kPartBytes, here = std::min(kPartBytes, body.size() - std::min(body.size(), from));
            e.count = static_cast<uint8_t>(2 + (here + 3) / 4);
            e.whole = static_cast<uint16_t>((1u << e.count) - 1u); // all whole numbers: no float check on the bytes
            e.value[0] = static_cast<uint32_t>(seq) << 16 | static_cast<uint32_t>(k) << 8 | static_cast<uint32_t>(parts);
            e.value[1] = static_cast<uint32_t>(body.size());
            if (here)
                std::memcpy(&e.value[2], body.data() + from, here);
            out.push_back(e);
        }
        return out;
    }

    void frame(bool in, int own, const Seat (&seats)[sa_net::kMaxPlayers], const std::vector<sa_net::ModEvent> &arrived, std::vector<sa_net::ModEvent> &send)
    {
        std::copy(std::begin(seats), std::end(seats), g_seats);
        if (!in)
        {
            if (g_in) // the game ended: the mods go back to playing alone
            {
                std::vector<trashtalk::Packet> a, b;
                const trashtalk::NetPlayer tnone[sa_net::kMaxPlayers] = {};
                trashtalk::netTick(false, false, -1, tnone, a, b);
                std::vector<coopmods::Packet> c;
                coopmods::netTick(false, false, -1, c);
                std::vector<emotes::Packet> d;
                const emotes::NetPlayer enone[sa_net::kMaxPlayers] = {};
                emotes::netTick(false, false, -1, enone, d);
                std::vector<wingman::Packet> w;
                const wingman::NetPlayer wnone[sa_net::kMaxPlayers] = {};
                wingman::netTick(false, false, -1, wnone, w);
            }
            g_in = false, g_own = -1;
            g_partial.clear();
            return;
        }
        g_in = true, g_own = own;
        const bool host = own == 0;
        for (const sa_net::ModEvent &e : arrived)
            take(e);
        const uint8_t toHost = 0, toAll = sa_net::kToAll;
        { // CJ Trash Talk: a guest's to the host (its referee), the host's to everybody
            trashtalk::NetPlayer tp[sa_net::kMaxPlayers];
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (const Seat &s = seats[p]; s.here)
                    tp[p] = {true, s.inVehicle, s.x, s.y, s.z, s.health, static_cast<uint16_t>(s.firing && !s.inVehicle ? puppet::kCircle : 0),
                             p == own ? -1 : (s.ped ? p : -1)};
            std::vector<trashtalk::Packet> up, down;
            trashtalk::netTick(true, host, own, tp, up, down);
            for (const auto &b : host ? down : up)
                put(kTalk, b, host ? toAll : toHost, send);
        }
        { // the host's co-op mod switches
            std::vector<coopmods::Packet> list;
            coopmods::netTick(true, host, own, list);
            if (host)
                for (const auto &b : list)
                    put(kModList, b, toAll, send);
        }
        { // Emotes and Wingman: to everybody (the host passes a guest's on)
            emotes::NetPlayer ep[sa_net::kMaxPlayers];
            wingman::NetPlayer wp[sa_net::kMaxPlayers];
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (const Seat &s = seats[p]; p != own && s.here)
                {
                    ep[p] = {true, s.inVehicle, s.x, s.y, s.z, s.ped ? p : -1};
                    wp[p] = {true, s.inVehicle, s.x, s.y, s.z, s.health, s.ped ? p : -1};
                }
            std::vector<emotes::Packet> eo;
            emotes::netTick(true, host, own, ep, eo);
            for (const auto &b : eo)
                put(kEmotes, b, toAll, send);
            std::vector<wingman::Packet> wo;
            wingman::netTick(true, host, own, wp, wo);
            for (const auto &b : wo)
                put(kWingman, b, toAll, send);
        }
    }
}

// ---- what our mods asked our old puppets and shared streets, answered from upstream's ghosts and streets ----
#if !SA_FORK_COOP // (with the old modules built, sa_puppet.cpp and sa_networld.cpp answer)
namespace gtasa::puppet
{
    uint32_t scriptHandle(int index) { return static_cast<uint32_t>(net::coop::ghostPedOf(index)); }
    bool isPlayerEntity(uint32_t ent)
    {
        if (!ent)
            return false;
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            if (const net::coop::Seat &s = net::coop::seatOf(p); s.ped || s.car)
                if (net::world::pedOf(s.ped) == ent || net::world::carOf(s.car) == ent)
                    return true;
        return false;
    }
}
namespace gtasa::networld
{
    namespace
    {
        namespace a = ::gtasa::addr;
        namespace n = ::gtasa::addr::net;
        constexpr uint32_t kPedHealth = 0x580u, kPedModel = 0x22u;
        bool emergencyPed(int m) { return m >= 274 && m <= 288; }
    }
    uint32_t copyHandle(int owner, uint16_t id)
    {
        const int own = net::coop::ownId();
        if (own < 0 || owner == own)
            return 0;
        const uint32_t ent = net::crowd::entityNamed(static_cast<uint32_t>(owner) << 16 | id, own);
        return ent ? static_cast<uint32_t>(net::world::scriptHandleOf(a::kPedPoolPtr, n::kPedPoolStride, ent)) : 0u;
    }
    bool isCopy(uint32_t ent)
    {
        const int own = net::coop::ownId();
        uint32_t which = 0;
        return own >= 0 && ent && net::crowd::sharedName(ent, own, which) && static_cast<int>(which >> 16) != own;
    }
    bool copyKey(uint32_t handle, int &owner, uint16_t &id)
    {
        const int own = net::coop::ownId();
        const uint32_t ent = net::world::pedOf(static_cast<int32_t>(handle));
        uint32_t which = 0;
        if (own < 0 || !ent || !net::crowd::sharedName(ent, own, which) || static_cast<int>(which >> 16) == own)
            return false;
        owner = static_cast<int>(which >> 16), id = static_cast<uint16_t>(which & 0xFFFFu);
        return true;
    }
    // upstream's streets have no hold yet: a copy an emote fight holds keeps following its owner (plan step 5, street rules)
    void setHold(int, uint16_t, bool) {}
    void peopleNear(float x, float y, float z, float radius, std::vector<Person> &out)
    {
        out.clear();
        const int own = net::coop::ownId();
        const uint32_t cj = sa_guest::rd32(a::kPlayersPed);
        if (own < 0 || !cj)
            return;
        net::world::eachOf(a::kPedPoolPtr, n::kPedPoolStride, [&](uint32_t ped, int32_t h) {
            if (ped == cj || net::world::vehicleOf(ped) || sa_guest::rdf(ped + kPedHealth) <= 0.0f ||
                emergencyPed(static_cast<int>(sa_guest::rd16(ped + kPedModel))) || puppet::isPlayerEntity(ped))
                return;
            float at[3];
            net::world::entityPosition(ped, at);
            Person p{};
            p.x = at[0], p.y = at[1], p.z = at[2];
            const float dx = p.x - x, dy = p.y - y, dz = p.z - z;
            p.d2 = dx * dx + dy * dy + dz * dz;
            if (p.d2 > radius * radius)
                return;
            const float mx = sa_guest::rdf(ped + 0x44u), my = sa_guest::rdf(ped + 0x48u);
            p.standing = mx * mx + my * my < 0.0004f; // under 1 m/s
            p.handle = static_cast<uint32_t>(h);
            uint32_t which = 0;
            if (!net::crowd::sharedName(ped, own, which))
                return; // a person the streets do not share (a mission's, a ghost's driver)
            p.owner = static_cast<int>(which >> 16), p.id = static_cast<uint16_t>(which & 0xFFFFu), p.own = p.owner == own;
            out.push_back(p);
        });
    }
}
#endif

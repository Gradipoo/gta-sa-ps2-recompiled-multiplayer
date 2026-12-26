// [sa fork] See sa_coop_bridge.h.
#include "game/sa_coop_bridge.h"

#include "game/sa_addr.h"
#include "game/sa_coopmods.h"
#include "game/sa_coopstory.h"
#include "game/sa_storyprops.h"
#include "game/sa_fork.h"
#include "game/sa_emotes.h"
#include "game/sa_guest.h"
#include "game/sa_net_radio.h"
#include "game/sa_net_acts.h"
#include "game/sa_net_boom.h"
#include "game/sa_net_carlook.h"
#include "game/sa_net_moves.h"
#include "game/sa_net_tow.h"
#include "game/sa_net_marks.h"
#include "game/sa_net_modnames.h"
#include "game/sa_net_riders.h"
#include "game/sa_net_sprayfee.h"
#include "game/sa_net_swing.h"
#include "game/sa_net_flinch.h"
#include "game/sa_net_train.h"
#include "game/sa_net_voice.h"
#include "game/sa_net_walk.h"
#include "util/clock.h"
#include "game/sa_net_crowd.h"
#include "game/sa_net_freeroam.h"
#include "game/sa_net.h" // [sa fork] missionsHeld
#include "game/sa_net_world.h"
#include "game/sa_overlays.h"
#include "game/sa_networld.h"
#include "game/sa_population.h"
#include "game/sa_puppet.h"
#include "game/sa_script.h"
#include "game/sa_trainer.h"
#include "game/sa_trashtalk.h"
#include "game/sa_wingman.h"

#include "core/guest/hook.h"
#include "settings/settings.h"
#include "util/settings_rows.h"
#include "ps2_runtime.h"

#include "util/env.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <atomic>
#include <set>
#include <cstdio>
#include <cstring>
#include <map>
#include <utility>

namespace gtasa::net::coop
{
    namespace
    {
        namespace a = ::gtasa::addr;
        namespace n = ::gtasa::addr::net;
        constexpr uint8_t kTalk = 12, kEmotes = 13, kWingman = 14, kModList = 15, kStory = 18, kGear = 19, kLook = 20, kHorn = 21, kDamage = 24, kCarLook = 25, kRiders = 26, kSwing = 27, kMark = 28, kModNames = 29, kDensity = 30, kFires = 31, kSong = 32, kCheats = 33, kVoice = 34, kTrain = 35; // our old message types (20: new, a player's look)
        constexpr size_t kPartBytes = 4 * (sa_net::kMaxEventValues - 2);         // 56
        constexpr size_t kMostBytes = 4096;                                       // a body longer than this is not ours

        Seat g_seats[sa_net::kMaxPlayers];
        int g_own = -1;
        bool g_in = false;
        uint16_t g_seq = 0;
        std::atomic<bool> g_storyOn{false}; // the host's switch, read on the game thread

        // ---- each player's own CJ: their look (clothes description with fat / muscle, starting character) on their ghost here ----
        struct Look
        {
            bool known = false;
            uint8_t clothes[puppet::kClothesDescSize] = {};
            int character = 0;
            uint32_t version = 0; // +1 per change heard
        };
        Look g_looks[sa_net::kMaxPlayers];
        double g_dressAgain[sa_net::kMaxPlayers] = {}; // when the look is tried again, 0: it is on
        int32_t g_dressedPed[sa_net::kMaxPlayers] = {};
        uint32_t g_dressedVersion[sa_net::kMaxPlayers] = {};
        // ---- a driver's visible car damage on its car's copies (tyres, doors, lights, panels: sa_puppet.h NetCar) ----
        using carlook::Damage; // sa_net_carlook.h: also the cars of the streets
        Damage g_damage[sa_net::kMaxPlayers], g_myDamage;
        carlook::Matching g_matching[sa_net::kMaxPlayers];
        double g_damageSentAt = -1e9;
        std::vector<uint8_t> damageBody(const Damage &d)
        {
            std::vector<uint8_t> b(18);
            std::memcpy(b.data(), d.wheels, 4), std::memcpy(b.data() + 4, d.doors, 6), std::memcpy(b.data() + 10, &d.lights, 4), std::memcpy(b.data() + 14, &d.panels, 4);
            return b;
        }
        void damageHeard(int from, const std::vector<uint8_t> &b)
        {
            if (b.size() < 18)
                return;
            Damage &d = g_damage[from];
            d.known = true;
            std::memcpy(d.wheels, b.data(), 4), std::memcpy(d.doors, b.data() + 4, 6), std::memcpy(&d.lights, b.data() + 10, 4), std::memcpy(&d.panels, b.data() + 14, 4);
        }

        // ---- a player's phone out (a script gave their CJ TASK_USE_MOBILE_PHONE 0729): their ghost here holds one too ----
        bool g_phone[sa_net::kMaxPlayers] = {}, g_myPhone = false;
        int32_t g_phonePed[sa_net::kMaxPlayers] = {};   // the ghost that was given the phone task (0: none)
        bool g_phoneOn[sa_net::kMaxPlayers] = {};
        double g_phoneSentAt = -1e9, g_phoneNext[sa_net::kMaxPlayers] = {};

        // ---- what else a script has a player do: sa_net_acts.h ----
        sa_net::acts::Now g_myAct;
        void gearHeard(int from, const std::vector<uint8_t> &b)
        {
            sa_net::acts::Now act;
            if (sa_net::acts::read(b, g_phone[from], act))
                acts::heard(from, act, sa_clock::nowMsF());
        }

        // ---- a driver's horn: while it is held, their car's copy here sounds (found on the PC: CVehicle +0x51C counts down the
        // horn's frames, +0x520 its pattern; the game counts it down, so it is written every frame) ----
        constexpr uint32_t kVehHornCounter = 0x51Cu, kVehHornPattern = 0x520u;
        bool g_horn[sa_net::kMaxPlayers] = {}, g_myHorn = false;
        double g_hornSentAt = -1e9;
        bool g_siren[sa_net::kMaxPlayers] = {}, g_mySiren = false; // in the horn's message, bit 1
        double g_sirenNext[sa_net::kMaxPlayers] = {};

        // ---- the game's hospital hints (script HELP, after CJ's first hospital stay) give the camera and the controls back when they
        // end (02EB, 01B4), whatever runs then: a story cutscene that began meanwhile loses its camera and never ends. That needs a
        // teleport in single player, but online a joiner is put beside the host when a mission starts. While online, hints that are
        // showing are held while a cutscene is loaded and end right after it (v1.03's script: the hint part of HELP; tested on the PC).
        // They take the camera when they BEGIN, too (015F, 0160): begun inside a cutscene that is already running they put its camera
        // on the hospital, and the game asks for "skip" and for the scene's end only with the scene's own camera: a grey, still picture
        // for good. So the whole of HELP waits while a cutscene is loaded, hint or not; one that begins in the first seconds after it is over at once as well (the mission goes on there).
        // `release`: leaving the game, a held hint goes on at once.
        bool g_hintsHeld = false;
        double g_sceneSeen = -1e9;
        void holdHospitalHints(bool release)
        {
            const bool scene = !release && sa_guest::rd32(::gtasa::addr::kCutsceneLoadStatus) != 0u;
            if (!scene && !g_hintsHeld)
                return;
            const double now = sa_clock::nowMsF();
            if (scene)
                g_sceneSeen = now;
            uint32_t at = sa_guest::rd32(::gtasa::addr::kActiveScripts);
            for (int n = 0; at && n < 256; ++n, at = sa_guest::rd32(at))
            {
                if (!sa_guest::inSpan(at, 0xD0))
                    break;
                char name[5] = {};
                for (int k = 0; k < 4; ++k)
                    name[k] = static_cast<char>(sa_guest::rd8(at + 8u + static_cast<uint32_t>(k)) | 0x20);
                if (std::strcmp(name, "help") || sa_guest::rd8(at + 12u))
                    continue;
                const uint32_t ip = sa_guest::rd32(at + 0x14u);
                const bool showing = (ip >= 0x6C90B8u && ip < 0x6C9110u) || (ip >= 0x6C9178u && ip < 0x6C91D0u);
                if (scene && !g_hintsHeld)
                    std::fprintf(stderr, "[sa-coop] the hospital hints wait while a cutscene is loaded%s\n", showing ? " (one is showing)" : "");
                sa_guest::wr32(at + 0xCCu, scene ? 0x7FFFFFFFu : 0u); // its WAIT: held, or over at once
                g_hintsHeld = scene || showing || now - g_sceneSeen < 3000.0; // after the scene: until the hints are through
                return;
            }
            g_hintsHeld = false; // no hint showing (any more)
        }

        Look g_myLook;
        double g_lookSentAt = -1e9;
        std::vector<uint8_t> lookBody(const Look &l)
        {
            std::vector<uint8_t> b(l.clothes, l.clothes + puppet::kClothesDescSize);
            b.push_back(1); // body version
            b.push_back(static_cast<uint8_t>(l.character));
            return b;
        }
        void lookHeard(int from, const std::vector<uint8_t> &b)
        {
            if (b.size() < puppet::kClothesDescSize + 2 || b[puppet::kClothesDescSize] != 1)
                return;
            Look &l = g_looks[from];
            const int character = b[puppet::kClothesDescSize + 1];
            if (l.known && l.character == character && !std::memcmp(l.clothes, b.data(), puppet::kClothesDescSize))
                return;
            std::memcpy(l.clothes, b.data(), puppet::kClothesDescSize);
            l.character = character, l.known = true, ++l.version;
        }
        std::atomic<bool> g_storyHosting{false}; // the host's missions are open and shared
        double g_sharedUntil = 0; // [sa fork] the host's last mission has ended: its end is still told

        // ---- the co-op memory card: online, saves go to a card of their own (first a copy of the normal one), so playing
        // the story together never writes over single player's saves; the normal card is back when the game ends.
        // SA_COOP_CARD=0: the normal card online too (upstream's way).
        namespace fs = std::filesystem;
        fs::path g_normalCard;
        bool g_onCoopCard = false;
        void useCoopCard(bool host)
        {
            if (g_onCoopCard || g_normalCard.empty() || sa_env::off("SA_COOP_CARD") || freeroam::freeroamChosen())
                return; // free roam has a card of its own already, and the next free roam starts from that one
            const std::string name = g_normalCard.filename().string();
            const fs::path card = g_normalCard.parent_path() / "coop" / ((host ? "card-host" : "card-guest") + (name == "mc0" ? std::string{} : "-" + name));
            std::error_code ec;
            if (!fs::exists(card, ec) && fs::exists(g_normalCard, ec))
            {
                fs::create_directories(card.parent_path(), ec);
                fs::copy(g_normalCard, card, fs::copy_options::recursive, ec);
            }
            fs::create_directories(card, ec);
            PS2Runtime::IoPaths paths = PS2Runtime::getIoPaths();
            paths.mcRoot = card;
            PS2Runtime::setIoPaths(paths);
            g_onCoopCard = true;
            std::fprintf(stderr, "[sa-coop] saves go to the co-op card %s while online\n", card.string().c_str());
        }
        void useNormalCard()
        {
            if (!g_onCoopCard)
                return;
            PS2Runtime::IoPaths paths = PS2Runtime::getIoPaths();
            paths.mcRoot = g_normalCard;
            PS2Runtime::setIoPaths(paths);
            g_onCoopCard = false;
            std::fprintf(stderr, "[sa-coop] saves go to the normal card again\n");
        }

        // ---- the host's traffic and pedestrian density count for everybody: u16 percent people, u16 cars, u8 u8 what its scripts set x 100 ----
        population::Density g_hostDensity;
        std::vector<uint8_t> g_densitySent;
        double g_densitySentAt = -1e9;
        void densityHeard(int from, const std::vector<uint8_t> &b)
        {
            const auto percent = [&b](size_t k) { return std::clamp(b[k] | b[k + 1] << 8, population::kMinDensity, population::kMaxDensity); };
            if (from == 0 && b.size() == 6)
                g_hostDensity = {percent(0), percent(2), std::min(b[4] / 100.0f, 1.0f), std::min(b[5] / 100.0f, 1.0f)};
        }
        void densityFrame(bool in, bool host, float metresToHost, double now, std::vector<uint8_t> &tell)
        {
            constexpr float kSameStreets = 400.0f; // farther away the host's mission does not clear a guest's streets
            if (!in || host)
                g_hostDensity = {};
            population::Density d = g_hostDensity;
            if (metresToHost > kSameStreets)
                d.pedBase = d.carBase = 1.0f;
            population::setHostDensity(d);
            if (!in || !host)
                return g_densitySent.clear();
            const population::Density own = population::ownDensity();
            const auto part = [](float base) { return static_cast<uint8_t>(std::lround(std::clamp(base, 0.0f, 1.0f) * 100.0f)); };
            const std::vector<uint8_t> b{static_cast<uint8_t>(own.ped), static_cast<uint8_t>(own.ped >> 8), static_cast<uint8_t>(own.car), static_cast<uint8_t>(own.car >> 8), part(own.pedBase), part(own.carBase)};
            if (b != g_densitySent || now - g_densitySentAt > 5000.0)
                tell = g_densitySent = b, g_densitySentAt = now;
        }

        // ---- the host's cheats count for everybody (sa_cheats_core.h): what is on, told on a change and every 5 s, and each one that is used once ----
        cheats::State g_cheatsSent;
        double g_cheatsSentAt = -1e9;
        void cheatsHeard(int from, const std::vector<uint8_t> &b)
        {
            if (from != 0 || g_own <= 0)
                return;
            cheats::State s;
            if (cheats::readState(b, s))
                trainer::hostCheats(&s);
            else if (const int id = cheats::readOnce(b); id >= 0)
                trainer::hostUsedCheat(id, g_own);
        }
        void cheatsFrame(bool in, bool host, double now, std::vector<std::vector<uint8_t>> &tell)
        {
            if (!in || host)
                trainer::hostCheats(nullptr);
            for (int id = trainer::takeCheat(); id >= 0; id = trainer::takeCheat())
                if (in && host)
                    tell.push_back(cheats::packOnce(id));
            if (!in || !host)
                return void(g_cheatsSentAt = -1e9);
            if (const cheats::State s = trainer::cheatState(); s != g_cheatsSent || now - g_cheatsSentAt > 5000.0)
                g_cheatsSent = s, g_cheatsSentAt = now, tell.push_back(cheats::packState(s));
        }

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
            case kStory: coopstory::netReceived(from, body.data(), body.size()); break;
            case kLook: lookHeard(from, body); break;
            case kDamage: damageHeard(from, body); break;
            case kCarLook:
                if (!body.empty() && body[0] == tow::kTow)
                    tow::heard(from, body, sa_clock::nowMsF());
                else if (!body.empty() && body[0] == moves::kMoves)
                    moves::heard(from, body, sa_clock::nowMsF());
                else
                    carlook::heard(from, body, g_seats[from].open);
                break;
            case kRiders: riders::heard(from, body); break;
            case kSwing: walk::heard(from, body), swing::heard(from, body, sa_clock::nowMsF()), flinch::heard(from, body, sa_clock::nowMsF()); break;
            case kMark: marks::heard(from, body); break;
            case kFires: boom::firesHeard(from, body, sa_clock::nowMsF()); break;
            case kDensity: densityHeard(from, body); break;
            case kCheats: cheatsHeard(from, body); break;
            case kModNames: modnames::heard(from, body); break;
            case kGear: gearHeard(from, body); break;
            case kVoice: voice::heard(body, g_seats[from].body, sa_clock::nowMsF()); break;
            case kTrain: train::heard(from, body, sa_clock::nowMsF()); break;
            case kSong: radio::songHeard(from, body, sa_clock::nowMsF()); break;
            case kHorn: if (!body.empty()) g_horn[from] = (body[0] & 1) != 0, g_siren[from] = (body[0] & 2) != 0; break;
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
        // nothing is heard of this player any more: without their dents or horn until they tell of them again. Their clothes stay until they leave (frame)
        void forgetPlayer(int p)
        {
            g_damage[p] = {}, g_matching[p] = {}, carlook::forget(p), tow::forget(p), moves::forget(p), riders::forget(p), radio::forget(p), modnames::g_theirs[p] = {};
            g_phone[p] = g_phoneOn[p] = false, g_phonePed[p] = 0, g_phoneNext[p] = 0, acts::forget(p);
            g_horn[p] = g_siren[p] = false, g_sirenNext[p] = 0, walk::g_theirs[p] = 0;
            std::erase_if(g_partial, [&](const auto &x) { return x.first.first == p; });
        }
        Seat g_lastOwn; // this player when last sendable (not in a train)
        void put(uint8_t type, const std::vector<uint8_t> &body, uint8_t to, std::vector<sa_net::ModEvent> &send)
        {
            if (body.empty() || body.size() > kMostBytes)
                return;
            for (sa_net::ModEvent &e : split(type, g_seq++, body, to))
                send.push_back(e);
        }
    }
    std::vector<sa_net::ModEvent> modNamesFor(uint8_t player) { return split(kModNames, g_seq++, modnames::body(), player); }
    int32_t ghostPedOf(int p) { return p >= 0 && p < sa_net::kMaxPlayers && p != g_own && g_seats[p].here ? g_seats[p].ped : 0; }
    const Seat &seatOf(int p)
    {
        static const Seat none;
        return p >= 0 && p < sa_net::kMaxPlayers && p != g_own ? g_seats[p] : none;
    }
    sa_net::Standing::Kind waits(const sa_net::ModEvent &e, bool &firstPart, uint16_t &sub)
    {
        firstPart = e.count > 0 && (e.value[0] >> 8 & 0xFFu) == 0;
        const uint32_t type = e.id - kEventBase;
        if (type == kCarLook) // one car each, and told again every few seconds; a tyre someone shot is told once
            return (e.value[0] & 0xFFu) == 1u && e.count > 2 && (e.value[2] & 0xFFu) == carlook::kTyre ? sa_net::Standing::Kind::Keep : sa_net::Standing::Kind::Stale;
        if (type == kSwing || type == kMark || type == kDensity || type == kSong)
            return sa_net::Standing::Kind::Stale;
        if (type == kCheats && e.count > 2) // one used once counts, of what is on only the newest
            return (e.value[2] & 0xFFu) == cheats::kSaysOnce ? sa_net::Standing::Kind::Keep : sa_net::Standing::Kind::Latest;
        if (firstPart && e.count > 2 && (type == kRiders || type == kStory)) // several kinds each, by the body's first byte
        {
            sub = e.value[2] & 0xFFu;
            if (type == kRiders && sub == 2) // street cars: each body has other ones
                return sa_net::Standing::Kind::Chat;
            if (type == kStory && sub == coopstory::props::kSubProps && !(e.value[2] >> 16 & 0xFFu)) // only what moved: not in place of the whole list
                sub |= 0x100u;
        }
        return type == kTalk || type == kEmotes || type == kWingman || (type == kStory && e.from != 0) ? sa_net::Standing::Kind::Chat : sa_net::Standing::Kind::Latest;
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
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            if (g_seats[p].here && !seats[p].here)
                forgetPlayer(p);
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            if (g_seats[p].member && !seats[p].member) // the marker and the clothes stay until they leave: whoever sits there next starts clean
                marks::forget(p), train::forget(p), g_looks[p] = {};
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
                std::vector<coopstory::Packet> st; // a joiner held by the host's cutscene gets its controls back
                coopstory::netTick(false, false, -1, {}, 0.0f, 0.0f, 0.0f, 0, st);
            }
            useNormalCard();
            std::vector<uint8_t> none;
            densityFrame(false, false, 0.0f, 0.0, none);
            std::vector<std::vector<uint8_t>> untold;
            cheatsFrame(false, false, 0.0, untold);
            if (g_hintsHeld) // left during a cutscene: held hints still wait for its end, then go on
                holdHospitalHints(false);
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                g_looks[p] = {}, g_dressedPed[p] = 0, g_dressedVersion[p] = 0, g_dressAgain[p] = 0;
            g_myLook = {}, g_lookSentAt = -1e9;
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                g_damage[p] = {}, g_matching[p] = {}, marks::forget(p), modnames::g_theirs[p] = {};
            carlook::forget(-1), tow::forget(-1), moves::forget(-1), riders::forget(-1), radio::forget(-1), train::forget(-1);
            g_myDamage = {}, g_damageSentAt = -1e9;
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                g_phone[p] = false, g_phonePed[p] = 0, g_phoneOn[p] = false, g_phoneNext[p] = 0, acts::forget(p);
            acts::tidy(sa_clock::nowMsF(), g_lastOwn.area != 0, true);
            g_myPhone = false, g_phoneSentAt = -1e9;
            std::fill(std::begin(g_horn), std::end(g_horn), false), g_myHorn = false, g_hornSentAt = -1e9;
            std::fill(std::begin(g_siren), std::end(g_siren), false), g_mySiren = false, g_lastOwn = {};
            g_in = false, g_own = -1, g_storyHosting = false, g_sharedUntil = 0;
            g_partial.clear();
            return;
        }
        const bool host = own == 0;
        if (own >= 0)
            useCoopCard(host); // once: nothing when already on it
        g_in = true, g_own = own;
        holdHospitalHints(false);
        // Free roam has no story to share. Without Story together a host can still have opened the game in the middle of a mission: that one is shared, then
        // the missions are locked.
        const double nowMs = sa_clock::nowMsF();
        g_storyHosting = host && !freeroam::noStory() && (g_storyOn.load(std::memory_order_relaxed) || (sa_guest::onMission() && !net::missionsHeld()));
        if (g_storyHosting)
            g_sharedUntil = nowMs + 5000.0;
        const bool tellsStory = host && !freeroam::noStory() && nowMs < g_sharedUntil;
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
        { // the story: the host's with Story together on (a host without it shares none: its missions are locked)
            std::set<int> players;
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (seats[p].here)
                    players.insert(p);
            if (own >= 0 && own < sa_net::kMaxPlayers && seats[own].here)
                g_lastOwn = seats[own];
            const Seat &me = g_lastOwn; // in a train: where it was before, not the middle of the map
            const bool share = !host || tellsStory;
            std::vector<coopstory::Packet> st;
            coopstory::netTick(share, host, share && me.here ? own : -1, players, me.x, me.y, me.z, me.area, st, !host && seats[0].still, me.down);
            for (const auto &b : st)
                put(kStory, b, host ? toAll : toHost, send);
        }
        { // each player's own CJ: this game's look to everybody (on a change, and every 5 s for who came later); theirs on their ghosts
            Look now;
            const double t = static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
            if (puppet::localLook(now.clothes, now.character))
            {
                const bool changed = !g_myLook.known || g_myLook.character != now.character || std::memcmp(g_myLook.clothes, now.clothes, puppet::kClothesDescSize);
                if (changed || t - g_lookSentAt > 5000.0)
                {
                    now.known = true;
                    g_myLook = now, g_lookSentAt = t;
                    put(kLook, lookBody(now), toAll, send);
                }
            }
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            {
                const int32_t ped = p == own ? 0 : seats[p].body;
                if (!ped || !g_looks[p].known)
                {
                    if (!ped && g_dressedPed[p] && !world::pedOf(g_dressedPed[p])) // one that lies there dead keeps its look until it goes
                        puppet::undressPed(g_dressedPed[p]), g_dressedPed[p] = 0;
                    continue;
                }
                if (g_dressedPed[p] == ped && g_dressedVersion[p] == g_looks[p].version && !(g_dressAgain[p] && t >= g_dressAgain[p]))
                    continue;
                g_dressedPed[p] = ped, g_dressedVersion[p] = g_looks[p].version, g_dressAgain[p] = 0;
                const auto done = [p, ped, t](bool ok) { // no: a skin, or a newer look came between
                    if (!ok && g_dressedPed[p] == ped)
                        g_dressAgain[p] = t + 2000.0;
                };
                if (!puppet::dressPed(ped, g_looks[p].clothes, g_looks[p].character, done))
                    done(false);
            }
        }
        { // car damage: a driver's (or of the car in which the game's own people drive this player) to everybody (on a change, and every 2 s while driving); the others' on their cars' copies here
            const double t = static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
            Damage d;
            if (const uint32_t car = carlook::ownRide(); car && carlook::hasTyres(car))
            {
                d = carlook::damageOf(car);
                if (!(d == g_myDamage) || t - g_damageSentAt > 2000.0)
                    g_myDamage = d, g_damageSentAt = t, put(kDamage, damageBody(d), toAll, send);
            }
            else
                g_myDamage = {};
            std::vector<carlook::Body> looks;
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (p != own)
                    carlook::shotDriven(p, seats[p].car, seats[p].open, g_damage[p], looks);
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (p != own && seats[p].car && g_damage[p].known)
                    carlook::match(g_matching[p], seats[p].car, g_damage[p], t);
            carlook::Theirs cars[sa_net::kMaxPlayers]; // colours, paint job and parts, and all of it for the cars of the streets
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                cars[p].car = p == own ? 0 : seats[p].car;
            carlook::frame(own, cars, t, looks);
            tow::tell(sa_clock::nowMsF(), looks), moves::tell(sa_clock::nowMsF(), looks);
            for (const auto &b : looks)
                put(kCarLook, b, toAll, send);
        }
        { // the game's own people in the players' cars
            const double t = static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
            int32_t bodies[sa_net::kMaxPlayers] = {}, cars[sa_net::kMaxPlayers] = {};
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (p != own)
                    bodies[p] = seats[p].body, cars[p] = seats[p].car;
            sprayfee::frame(sa_guest::rd32(a::kPlayersPed), cars);
            std::vector<riders::Body> in;
            riders::frame(own, bodies, cars, t, in);
            for (const auto &b : in)
                put(kRiders, b, toAll, send);
        }
        put(kSwing, flinch::tell(own >= 0 && seats[own].here && !seats[own].inVehicle && !seats[own].down ? sa_guest::rd32(a::kPlayersPed) : 0), toAll, send);
        put(kVoice, voice::tell(own >= 0 && seats[own].here ? sa_guest::rd32(a::kPlayersPed) : 0), toAll, send);
        {
            train::Player who[sa_net::kMaxPlayers];
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                who[p] = {seats[p].here, seats[p].still, {seats[p].x, seats[p].y, seats[p].z}, seats[p].area};
            std::vector<train::Body> trains;
            train::frame(own, who, sa_clock::nowMsF(), trains);
            for (const auto &b : trains)
                put(kTrain, b, toAll, send);
        }
        put(kSwing, swing::tell(), toAll, send), put(kSwing, walk::tell(sa_clock::nowMsF()), toAll, send);
        {
            std::vector<sa_net::things::Fire> others;
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (p != own && seats[p].here && seats[p].area == g_lastOwn.area)
                    others.push_back({seats[p].x, seats[p].y, seats[p].z});
            put(kFires, boom::tellFires(others, sa_clock::nowMsF()), toAll, send);
        }
        {
            std::vector<uint8_t> tell;
            const Seat &me = g_lastOwn, &him = seats[0];
            densityFrame(true, host, him.here ? std::hypot(me.x - him.x, me.y - him.y) : 0.0f, sa_clock::nowMsF(), tell);
            put(kDensity, tell, toAll, send);
            std::vector<std::vector<uint8_t>> said;
            cheatsFrame(true, host, sa_clock::nowMsF(), said);
            for (const auto &b : said)
                put(kCheats, b, toAll, send);
        }
        put(kSong, radio::tellSong(sa_clock::nowMsF(), static_cast<uint32_t>(std::fmod(sa_clock::nowMsF(), 4294967296.0))), toAll, send); // the clock of the States (Session::poll)
        put(kMark, marks::tell(sa_clock::nowMsF()), toAll, send);
        { // the horn: this game's driver's on a change (and every second while held), the others' on their cars' copies
            const double t = static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
            puppet::LocalState ls;
            const bool horn = puppet::localState(ls) && ls.inVehicle && ls.car.driver && (ls.in.buttons & puppet::kL3);
            const uint32_t mine = ls.inVehicle && ls.car.driver ? net::world::vehicleOf(sa_guest::rd32(a::kPlayersPed)) : 0;
            const bool siren = mine && net::world::sirenOn(mine);
            if (horn != g_myHorn || siren != g_mySiren || ((horn || siren) && t - g_hornSentAt > (horn ? 1000.0 : 3000.0)))
                g_myHorn = horn, g_mySiren = siren, g_hornSentAt = t, put(kHorn, std::vector<uint8_t>{static_cast<uint8_t>((horn ? 1 : 0) | (siren ? 2 : 0))}, toAll, send);
            for (int p = 0; p < sa_net::kMaxPlayers; ++p) // the siren and the flashing lights
                if (const uint32_t veh = p != own && seats[p].car ? net::world::carOf(seats[p].car) : 0; veh && net::world::sirenOn(veh) != g_siren[p] && t >= g_sirenNext[p])
                    g_sirenNext[p] = t + 1000.0, net::world::run(net::world::kSiren, {net::world::i(seats[p].car), net::world::i(g_siren[p])});
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
                if (p != own && g_horn[p] && seats[p].car)
                    if (const uint32_t veh = net::world::carOf(seats[p].car))
                        sa_guest::wr32(veh + kVehHornPattern, 2), sa_guest::wr32(veh + kVehHornCounter, 37);
        }
        { // the phone: this game's on a change (and every 3 s), the others' on their ghosts on foot
            const double t = static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
            puppet::LocalState ls;
            const bool phone = puppet::localState(ls) && ls.phone && !ls.inVehicle;
            const uint32_t me = sa_guest::rd32(a::kPlayersPed);
            const sa_net::acts::Now act = acts::own(me && own >= 0 && seats[own].here && !seats[own].inVehicle ? me : 0);
            if (phone != g_myPhone || !(act == g_myAct) || t - g_phoneSentAt > 3000.0)
                g_myPhone = phone, g_myAct = act, g_phoneSentAt = t, put(kGear, sa_net::acts::write(phone, act), toAll, send);
            acts::tidy(sa_clock::nowMsF(), g_lastOwn.area != 0 || act.is, false);
            for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            {
                const int32_t ped = p == own || seats[p].inVehicle ? 0 : seats[p].ped;
                if (ped != g_phonePed[p])
                    g_phonePed[p] = ped, g_phoneOn[p] = false; // a new ghost holds nothing yet
                if (!ped || g_phone[p] == g_phoneOn[p] || t < g_phoneNext[p])
                    continue;
                g_phoneNext[p] = t + 1000.0;
                const bool want = g_phone[p];
                if (script::call(0x0729, {script::Arg::integer(ped), script::Arg::integer(want ? 1 : 0)}, [](const script::Result &) {})) // TASK_USE_MOBILE_PHONE
                    g_phoneOn[p] = want;
            }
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

namespace gtasa::net::coop
{
    namespace
    {
        PS2Runtime::RecompiledFunction o_processOneCommand = nullptr;
        // CRunningScript::ProcessOneCommand: a command is about to run (sa_coopstory watches 0417, cutscenes, M_PASS)
        PS2_GUEST_CC void hProcessOneCommand(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == ::gtasa::addr::kFnProcessOneCommand)
            {
                const uint32_t script = getRegU32(ctx, 4);
                coopstory::observe(script); // offline too: a game may be opened in the middle of a mission
                puppet::observeScript(script); // CJ taking his phone out or putting it away (LocalState.phone)
            }
            o_processOneCommand(rdram, ctx, runtime);
        }
    }
    void registerSettings()
    {
        const settings::Rows rows{"Gameplay", "Online co-op"};
        rows.toggle("coop.story_together", "Story together",
                    "When you host: your story missions stay open and your friends play them with you (they are put beside you when one starts, "
                    "and skipping a cutscene is a vote). Off: no missions while connected, as in upstream's multiplayer. Takes effect at once.",
                    0, "SA_NET_STORY", [](int v) { g_storyOn = v != 0; }); // applyAll() calls it with the saved value
        rows.toggle("coop.watch_cutscenes", "Watch the host's cutscenes",
                    "When you play a friend's story missions. On: you see the mission's cutscenes through the host's camera and can walk about in them, where everybody sees "
                    "you; the camera button is your vote to skip. Off: you walk around without seeing them. Counts from the next cutscene.",
                    1, "SA_COOP_WATCH", [](int v) { coopstory::setWatch(v != 0); });
        // the look picker: the starting look (proportions, hair, body) the others see on this game's CJ; clothes stay the game's own
        std::vector<settings::Choice> looks;
        for (size_t k = 0; k < puppet::characters().size(); ++k)
            looks.push_back({puppet::characters()[k].name, static_cast<int>(k)});
        rows.choice("coop.character", "Your CJ", "The body and haircut your CJ starts with; the others see it, and your clothes, online. Clothes shops, "
                    "barbers and the gym change him as always.", looks, 0, "",
                    [](int v) {
                        static int last = 0; // at start-up the plain CJ needs no rebuild
                        if (v != last)
                            last = v, puppet::setSelfCharacter(v, nullptr);
                    });
    }
    void install(PS2Runtime &runtime)
    {
        g_normalCard = PS2Runtime::getIoPaths().mcRoot; // main.cpp set it (mc0, or a free roam / mod script card)
#if !SA_FORK_COOP // with the old modules built, sa_networld.cpp's hook does this
        core::hook::replace(runtime, ::gtasa::addr::kFnProcessOneCommand, &hProcessOneCommand, o_processOneCommand, "coopstory");
#else
        (void)runtime, (void)&hProcessOneCommand;
#endif
    }
    bool storyTogether() { return g_storyHosting.load(std::memory_order_relaxed); }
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
    // our puppets' parked-car takeover: upstream's ghosts make their own car copies (sa_net.cpp), puppets are not driven online
    uint32_t claimCar(int, float, float, float, const std::vector<uint32_t> &) { return 0; }
    void setHold(int owner, uint16_t id, bool on) { net::crowd::hold(static_cast<uint32_t>(owner) << 16 | id, on); }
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

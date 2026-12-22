// [sa] Online co-op: the co-op profile (see sa_coopprofile.h).
#include "game/sa_coopprofile.h"
#include "game/sa_addr.h"
#include "game/sa_puppet.h"
#include "game/sa_script.h"
#include "game/sa_trainer.h"

#include "ps2_runtime.h"
#include "runtime/ps2_control.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <functional>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace gtasa::coopprofile
{
    namespace
    {
        using puppet::kClothesDescSize;
        constexpr uint32_t kFloatStats = 0x00802160u; // CStats float stats: + 4 * id (id < 82); CStats::GetStatValue 0x2D2980
        constexpr uint32_t kIntStats = 0x008020D0u;   // CStats int stats: + 4 * id (id >= 120)
        // the player's own build and skills (not story progress): fat, stamina, muscle, max health, sex appeal, the eleven
        // weapon skills; driving, flying, lung capacity, bike, cycling
        const int kFloatIds[] = {21, 22, 23, 24, 25, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79};
        const int kIntIds[] = {160, 223, 225, 229, 230};
        constexpr uint32_t kPedWeapons = 0x5E0u, kWeaponSize = 0x1Cu, kWeaponAmmo = 0xCu; // 13 CWeapon slots; total ammo +0xC
        constexpr int kWeaponSlots = 13;
        constexpr uint32_t kPedFlags = 0x4A4u; // bit 0x100: in a vehicle
        constexpr int kAutosaveSeconds = 60;

        struct Profile
        {
            int character = 0;
            uint8_t clothes[kClothesDescSize] = {};
            int32_t money = 0;
            std::vector<std::pair<int, float>> floats;
            std::vector<std::pair<int, int32_t>> ints;
            std::vector<std::pair<int, int32_t>> weapons; // type, ammo
        };

        uint8_t *g_ram = nullptr;
        fs::path g_root, g_normalCard;
        std::mutex g_mu;
        std::atomic<bool> g_session{false};
        std::atomic<int> g_firstSaveIn{0}; // frames until the first save of a new profile (its starting look applied)
        std::chrono::steady_clock::time_point g_lastSave;
        Profile g_story; // the single-player CJ as he was before going online: put back on leaving
        bool g_storyValid = false;
        // [sa] the profile's look is on CJ (setSelfLook / setSelfCharacter answered). Until then a save keeps the look the profile
        // file has (g_loaded), or waits (a new profile): CJ may still wear the single-player look (a session started in a car,
        // a loading screen), and saving that lost the player's character on the next join.
        std::atomic<bool> g_lookApplied{false};
        Profile g_loaded;
        bool g_loadedValid = false; // g_mu

        uint32_t r32(uint32_t a)
        {
            uint32_t v = 0;
            if (g_ram && a < PS2_RAM_SIZE - 4)
                std::memcpy(&v, g_ram + a, 4);
            return v;
        }
        bool inRam(uint32_t a) { return a >= ::gtasa::addr::kGuestRamLow && a < PS2_RAM_SIZE - 0x100u; }

        fs::path profilePath() { return g_root / "profile.txt"; }

        // ---- the file: one "key value..." per line, so it can be read and fixed by hand ----
        std::string hex(const uint8_t *p, size_t n)
        {
            static const char *d = "0123456789abcdef";
            std::string s;
            for (size_t i = 0; i < n; ++i)
                s += d[p[i] >> 4], s += d[p[i] & 15];
            return s;
        }
        bool write(const Profile &p)
        {
            std::error_code ec;
            fs::create_directories(g_root, ec);
            const fs::path tmp = profilePath().string() + ".tmp";
            {
                std::ofstream f(tmp, std::ios::trunc);
                if (!f)
                    return false;
                f << "# GTA SA online co-op profile: your own character, used whoever hosts\n";
                f << "version 1\n";
                f << "character " << p.character << " " << puppet::characters()[(size_t)p.character].name << "\n";
                f << "money " << p.money << "\n";
                f << "clothes " << hex(p.clothes, kClothesDescSize) << "\n";
                for (auto &s : p.floats)
                    f << "stat " << s.first << " " << s.second << "\n";
                for (auto &s : p.ints)
                    f << "istat " << s.first << " " << s.second << "\n";
                for (auto &w : p.weapons)
                    f << "weapon " << w.first << " " << w.second << "\n";
            }
            fs::rename(tmp, profilePath(), ec); // whole or nothing
            return !ec;
        }
        bool read(Profile &p)
        {
            std::ifstream f(profilePath());
            if (!f)
                return false;
            std::string line;
            bool any = false;
            while (std::getline(f, line))
            {
                std::istringstream in(line);
                std::string k;
                in >> k;
                if (k == "character")
                    in >> p.character, any = true;
                else if (k == "money")
                    in >> p.money;
                else if (k == "clothes")
                {
                    std::string h;
                    in >> h;
                    for (size_t i = 0; i < kClothesDescSize && 2 * i + 1 < h.size(); ++i)
                        p.clothes[i] = (uint8_t)std::stoul(h.substr(2 * i, 2), nullptr, 16);
                }
                else if (k == "stat")
                {
                    int id;
                    float v;
                    if (in >> id >> v)
                        p.floats.push_back({id, v});
                }
                else if (k == "istat")
                {
                    int id;
                    int32_t v;
                    if (in >> id >> v)
                        p.ints.push_back({id, v});
                }
                else if (k == "weapon")
                {
                    int t;
                    int32_t a;
                    if (in >> t >> a)
                        p.weapons.push_back({t, a});
                }
            }
            if (p.character < 0 || p.character >= (int)puppet::characters().size())
                p.character = 0;
            return any;
        }

        // the local CJ as he is now (game thread)
        bool capture(Profile &p)
        {
            puppet::LocalState me;
            const uint32_t cj = r32(::gtasa::addr::kPlayersPed);
            if (!inRam(cj) || !puppet::localState(me))
                return false;
            p.character = me.character;
            std::memcpy(p.clothes, me.clothes, kClothesDescSize);
            p.money = (int32_t)r32(::gtasa::addr::kPlayerMoney);
            for (int id : kFloatIds)
            {
                float v;
                std::memcpy(&v, g_ram + kFloatStats + 4u * (uint32_t)id, 4);
                p.floats.push_back({id, v});
            }
            for (int id : kIntIds)
                p.ints.push_back({id, (int32_t)r32(kIntStats + 4u * (uint32_t)id)});
            for (int s = 0; s < kWeaponSlots; ++s)
            {
                const uint32_t w = cj + kPedWeapons + (uint32_t)s * kWeaponSize;
                const int32_t type = (int32_t)r32(w), ammo = (int32_t)r32(w + kWeaponAmmo);
                if (type > 0 && type < 47 && ammo > 0)
                    p.weapons.push_back({type, ammo});
            }
            return true;
        }

        bool saveNow()
        {
            Profile p;
            if (!capture(p))
                return false;
            std::lock_guard<std::mutex> lock(g_mu);
            if (!g_lookApplied.load())
            {
                if (!g_loadedValid)
                    return false; // a new profile whose starting look is not on CJ yet
                p.character = g_loaded.character;
                std::memcpy(p.clothes, g_loaded.clothes, kClothesDescSize);
            }
            g_lastSave = std::chrono::steady_clock::now();
            return write(p);
        }


        // the weapons: the ones CJ has now are removed (REMOVE_ALL_CHAR_WEAPONS), then each model is loaded and given
        void giveWeapons(std::vector<std::pair<int, int32_t>> weapons)
        {
            auto list = std::make_shared<std::vector<std::pair<int, int32_t>>>(std::move(weapons));
            script::call(0x01F5, {script::Arg::integer(0), script::Arg::out()}, [list](const script::Result &r) {
                if (!r.ok || r.out.empty())
                    return;
                script::call(0x048F, {script::Arg::integer(r.out[0].asInt())}, [list](const script::Result &) {
                    trainer::postGuest([list](uint32_t, uint32_t, int stage) {
                        trainer::GuestStep gs;
                        const size_t i = (size_t)stage / 3;
                        const uint32_t cj = r32(::gtasa::addr::kPlayersPed);
                        if (i >= list->size() || !inRam(cj))
                            return gs;
                        const int type = (*list)[i].first, model = trainer::weaponModel(type);
                        gs.done = false;
                        switch (stage % 3)
                        {
                        case 0:
                            gs.addr = ::gtasa::addr::kFnRequestModel, gs.a[0] = (uint32_t)model, gs.a[1] = 8u;
                            if (!model) // no model to load (fists, parachute ...): straight to the gift
                                gs.addr = ::gtasa::addr::kFnLoadAllRequestedModels, gs.a[0] = 0;
                            break;
                        case 1:
                            gs.addr = ::gtasa::addr::kFnLoadAllRequestedModels, gs.a[0] = 0;
                            break;
                        default:
                            gs.addr = ::gtasa::addr::kFnGiveWeapon, gs.a[0] = cj, gs.a[1] = (uint32_t)type;
                            gs.a[2] = (uint32_t)std::min<int32_t>((*list)[i].second, 99999), gs.a[3] = 1u;
                        }
                        return gs;
                    });
                });
            });
        }

        void apply(const Profile &p, std::function<void(bool)> lookDone = nullptr)
        {
            Profile copy = p;
            trainer::postGuest([copy](uint32_t, uint32_t, int) {
                trainer::GuestStep gs;
                std::memcpy(g_ram + ::gtasa::addr::kPlayerMoney, &copy.money, 4);
                std::memcpy(g_ram + ::gtasa::addr::kPlayerDisplayMoney, &copy.money, 4);
                for (auto &s : copy.floats)
                    if (s.first >= 0 && s.first < 82)
                        std::memcpy(g_ram + kFloatStats + 4u * (uint32_t)s.first, &s.second, 4);
                for (auto &s : copy.ints)
                    if (s.first >= 120 && s.first < 400)
                        std::memcpy(g_ram + kIntStats + 4u * (uint32_t)s.first, &s.second, 4);
                return gs;
            });
            puppet::setSelfLook(copy.clothes, copy.character, std::move(lookDone));
            giveWeapons(copy.weapons);
        }

        // the memory card while online: a co-op card of its own, first a copy of the normal one
        void useCard(const fs::path &card)
        {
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
        }
        void normalCard()
        {
            PS2Runtime::IoPaths paths = PS2Runtime::getIoPaths();
            if (paths.mcRoot == g_normalCard)
                return;
            paths.mcRoot = g_normalCard;
            PS2Runtime::setIoPaths(paths);
        }

        std::string money(int32_t m)
        {
            std::string s = std::to_string(m < 0 ? -m : m);
            for (int i = (int)s.size() - 3; i > 0; i -= 3)
                s.insert((size_t)i, ",");
            return (m < 0 ? "-$" : "$") + s;
        }
    }

    bool exists()
    {
        std::error_code ec;
        return fs::exists(profilePath(), ec);
    }

    std::string summary()
    {
        Profile p;
        if (!read(p))
            return "";
        return money(p.money) + ", " + std::to_string(p.weapons.size()) + " weapons, " + puppet::characters()[(size_t)p.character].name;
    }

    void beginSession(bool host, int startCharacter)
    {
        useCard(g_root / (host ? "card-host" : "card-guest"));
        trainer::postGuest([](uint32_t, uint32_t, int) { // queued before the profile is applied
            g_story = Profile{};
            g_storyValid = capture(g_story);
            return trainer::GuestStep{};
        });
        Profile p;
        g_lookApplied.store(false);
        auto applied = [](bool ok) {
            if (ok)
                g_lookApplied.store(true);
        };
        const bool have = read(p);
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_loaded = p, g_loadedValid = have;
        }
        if (have)
            apply(p, applied);
        else
        {
            puppet::setSelfCharacter(startCharacter, applied);
            g_firstSaveIn.store(150); // about five seconds after the starting look is on CJ
        }
        g_lastSave = std::chrono::steady_clock::now();
        g_session.store(true);
    }

    void endSession()
    {
        if (!g_session.exchange(false))
            return;
        // the last save on the game thread, then the normal card back
        if (!trainer::postGuest([](uint32_t, uint32_t, int) {
                saveNow();
                normalCard();
                if (g_storyValid) // the story CJ back: money, weapons, look and skills from before going online
                    apply(g_story);
                g_storyValid = false;
                return trainer::GuestStep{};
            }))
            normalCard();
    }

    void newCharacter()
    {
        std::error_code ec;
        if (!exists())
            return;
        char stamp[32];
        const std::time_t t = std::time(nullptr);
        std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", std::localtime(&t));
        fs::rename(profilePath(), g_root / ("profile-" + std::string(stamp) + ".txt"), ec);
    }

    void install(PS2Runtime &runtime)
    {
        g_ram = runtime.memory().getRDRAM();
        g_normalCard = PS2Runtime::getIoPaths().mcRoot;
        if (g_normalCard.empty())
            g_normalCard = fs::current_path() / "mc0";
        g_root = g_normalCard.parent_path() / "coop";
        // autosave while online (game thread)
        trainer::addFrameCallback([] {
            if (!g_session.load())
                return;
            const int first = g_firstSaveIn.load();
            if (first > 0 && !g_lookApplied.load())
                return; // the starting look is not on CJ yet (he is in a car, or loading): wait for it
            if (first > 0)
            {
                if (g_firstSaveIn.fetch_sub(1) == 1)
                    saveNow();
                return;
            }
            if (std::chrono::steady_clock::now() - g_lastSave > std::chrono::seconds(kAutosaveSeconds))
            {
                const uint32_t cj = r32(::gtasa::addr::kPlayersPed);
                if (inRam(cj) && !(r32(cj + kPedFlags) & 0x100u)) // on foot: weapons and look are settled
                    saveNow();
                else
                    g_lastSave = std::chrono::steady_clock::now() - std::chrono::seconds(kAutosaveSeconds - 5);
            }
        });
        // coopprofile show | save | load | path | new
        ps2control::addCommand("coopprofile", [](const std::string &args, ps2control::Reply reply) {
            char verb[16] = {};
            std::sscanf(args.c_str(), "%15s", verb);
            const std::string v = verb;
            if (v == "path")
                return reply("ok " + profilePath().string() + " card=" + PS2Runtime::getIoPaths().mcRoot.string());
            if (v == "save")
            {
                if (!trainer::postGuest([reply](uint32_t, uint32_t, int) {
                        reply(saveNow() ? "ok saved" : "error no player");
                        return trainer::GuestStep{};
                    }))
                    reply("error the game is not ready");
                return;
            }
            if (v == "load")
            {
                Profile p;
                if (!read(p))
                    return reply("error no profile");
                apply(p);
                return reply("ok loading");
            }
            if (v == "new")
            {
                newCharacter();
                return reply("ok");
            }
            if (!exists())
                return reply("ok none");
            std::ifstream f(profilePath());
            std::string all, line;
            while (std::getline(f, line))
                if (!line.empty() && line[0] != '#')
                    all += " | " + line;
            reply("ok " + summary() + all);
        });
    }
}

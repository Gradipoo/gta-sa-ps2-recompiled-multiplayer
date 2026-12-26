// [sa fork] The original cheats (sa_cheats_core.h): what a row of F5 > Cheats does, and a guest's game doing what the host has on. Included by
// sa_trainer.cpp inside its anonymous namespace. Game thread, but for what the menu reads (single bytes of the game's memory).

        cheats::Mirror g_cheatMirror;                       // a guest's: what came from the host
        std::array<std::atomic<bool>, cheats::kSlots> g_cheatHosts{}; // the same, for the menu
        std::deque<int> g_cheatNews;                        // used once here, for the others (takeCheat)
        std::atomic<bool> g_cheatsOfHost{false};            // hostCheats() has said what the host has on: this is a guest
        cheats::State g_cheatWant;
        bool g_driveByCheat = false;                        // byte 73 is the cheat's, not the aim button's (sa_controls.cpp driveBy)
        int g_speedPower = 0;                               // what the two speed cheats have made of the game's speed
        bool g_speedAsked = false, g_speedFromHost = false;
        double g_cheatBusyUntil = 0;                        // a switch is on its way

        bool cheatOn(int id) { return rd8(addr::kCheatsActive + static_cast<uint32_t>(id)) != 0; }
        std::string cheatName(int id)
        {
            const char *n = itemName(lists::cheats(), id);
            return n ? n : "?";
        }
        // Two players side by side would get their cars into each other: a guest's comes at another side of them than the host's (player 0) does.
        void placeCheatCar(uint32_t veh, int player)
        {
            const uint32_t ped = playerPed(), m = rdu(veh + 0x14u), pm = rdu(ped + 0x14u);
            if (!ped || !inRam(m, 0x40) || !inRam(pm, 0x40))
                return;
            wr8(veh + addr::kVehFlags432, static_cast<uint8_t>(rd8(veh + addr::kVehFlags432) | addr::kVehFlag432Taken)); // the player's own: no stars for getting in (as spawnVehicle)
            static constexpr float kTurn[4] = {0.0f, 3.14159265f, 1.57079633f, -1.57079633f};
            const float a = kTurn[player & 3], c = std::cos(a), s = std::sin(a);
            const float dx = rdf(m + 0x30u) - rdf(pm + 0x30u), dy = rdf(m + 0x34u) - rdf(pm + 0x34u);
            wrf(m + 0x30u, rdf(pm + 0x30u) + dx * c - dy * s);
            wrf(m + 0x34u, rdf(pm + 0x34u) + dx * s + dy * c);
        }
        // `player`: this one's number when the host's cheat is done here, -1: the player's own
        void runCheat(const cheats::Cheat &c, std::function<void()> then, ps2control::Reply reply = nullptr, int player = -1)
        {
            postSteps([c, then, player](Game &, uint32_t v0, int stage) {
                if (!playerPed())
                    return done(kNoPed);
                if (stage == 0 && c.run < 0)
                    wr8(addr::kCheatsActive + static_cast<uint32_t>(c.id), cheatOn(c.id) ? 0 : 1);
                else if (stage == 0)
                {
                    const uint32_t fn = rdu(addr::kCheatTable + 4u * static_cast<uint32_t>(c.run));
                    if (fn < addr::kGuestRamLow || fn >= addr::kCheatFnLimit)
                        return done("error no such cheat");
                    return call(fn);
                }
                if (c.kind == cheats::Kind::Car && c.id != 86 && inRam(v0, 0x800)) // the tanker's function answers with something else, and its trailer hangs on it already
                    placeCheatCar(v0, std::max(player, 0));
                if (then)
                    then();
                return done();
            }, std::move(reply));
        }
        void applyCheat(int id, ps2control::Reply reply = nullptr)
        {
            const cheats::Cheat *c = cheats::find(id);
            const bool sky = c && (c->kind == cheats::Kind::Sky || c->kind == cheats::Kind::Speed || id == 11 || id == 55 || id == 56);
            std::string no;
            if (!c)
                no = "error no such cheat";
            else if (g_cheatsOfHost && g_cheatHosts[static_cast<size_t>(id)])
                no = "error the host has it on", toast(gt::trs("The host has this cheat on for everybody"), true);
            else if (g_cheatsOfHost && sky)
                no = "error the host's", toast(gt::trs("The time, the weather and the speed are the host's"), true);
            if (!no.empty())
            {
                if (reply)
                    reply(no);
                return;
            }
            runCheat(*c, [c = *c] {
                if (c.kind == cheats::Kind::Switch)
                    toast(gt::tagged(cheatOn(c.id) ? "Cheat on: {0}" : "Cheat off: {0}", {cheatName(c.id)}));
                else
                    toast(gt::tagged("Cheat activated: {0}", {cheatName(c.id)}));
            }, std::move(reply));
        }

        // the game's speed: what the cheats have made of it, and a guest's as the host's
        void cheatSpeedTick()
        {
            int now = 0;
            const bool plain = cheats::powerOf(rdf(addr::kTimerTimeScale), now);
            if (g_speedAsked)
                g_speedAsked = false, g_speedPower = plain ? now : 0;
            else if (g_speedPower && !(plain && now == g_speedPower))
                g_speedPower = 0; // a scene, a mission or a death has put its own
            if (!g_cheatsOfHost && !g_speedFromHost)
                return;
            const int want = g_cheatsOfHost ? g_cheatWant.speed : 0;
            if (!plain || (!want && !g_speedFromHost))
                return;
            if (now != want)
                wrf(addr::kTimerTimeScale, cheats::speedOf(want));
            g_speedFromHost = want != 0;
        }
        // once a frame, after the host's rule has been kept (forbidCheats)
        void cheatTick()
        {
            if (!playerPed() || g_forbidden.load())
                return;
            if (!cheatOn(cheats::kDriveBy))
                g_driveByCheat = false;
            cheatSpeedTick();
            const double now = sa_clock::nowMsF();
            if ((!g_cheatsOfHost && !g_cheatMirror.any()) || now < g_cheatBusyUntil || rd8(addr::kMenuActive) || !(rdf(playerPed() + kPedHealth) > 0.0f))
                return;
            const cheats::State none;
            const int id = g_cheatMirror.next(g_cheatsOfHost ? g_cheatWant : none, [](int k) { return cheatOn(k); });
            for (int k = 0; k < cheats::kSlots; ++k)
                g_cheatHosts[static_cast<size_t>(k)] = g_cheatMirror.fromHost(k);
            const cheats::Cheat *c = cheats::find(id);
            if (!c)
                return;
            g_cheatBusyUntil = now + 3000.0; // when the command is lost
            const bool told = g_cheatsOfHost;
            runCheat(*c, [id, told] {
                g_cheatBusyUntil = 0;
                if (told)
                    toast(gt::tagged(cheatOn(id) ? "The host's cheat is on: {0}" : "The host's cheat is off: {0}", {cheatName(id)}), true);
            });
        }

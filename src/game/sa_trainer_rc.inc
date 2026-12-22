// [sa] The player in an RC vehicle from the trainer (RC Bandit, Baron, Raider, Goblin, Tiger, Cam). The game only ever drives these by
// remote control in missions, CJ standing nearby: they have no doors and no seat. Getting out the normal way looked for a door's
// frame, found none, and the game looped on it for ever (the freeze itself: sa_spawnguard.cpp). So here CJ is not drawn while he
// drives one, its doors are locked with him inside (the game then never starts its get-out), and the get-out button puts him next
// to it with the game's own script command. Included by sa_trainer.cpp after sa_trainer_player.inc. SA_TRAINER_RC=0: not done.

        // CPed flags byte +0x4AC, bit 1: CPed::Render (0x19B990) returns at once (bDontRender). SET_CHAR_VISIBLE (0337) does not do
        // here: the camera shows the player again every frame (0x21A338)
        constexpr uint32_t kRcPedDontDraw = 0x4ACu;
        constexpr uint8_t kRcDontDrawBit = 0x02u;
        constexpr uint32_t kRcDoorLock = 0x500u, kRcLockedInside = 4u, kRcUnlocked = 1u; // CVehicle::m_nDoorLock (020A LOCK_CAR_DOORS)
        constexpr uint32_t kRcPadTriangle = addr::kPad0 + 0x1Eu; // CPad NewState.ButtonTriangle, 16 bits (after kPadR2 and the D-pad)

        struct RcRide
        {
            uint32_t veh = 0;    // the RC vehicle the player sits in
            bool button = false; // the get-out button last frame
        } g_rc;

        bool rcModel(uint32_t model)
        {
            return model == 441u || model == 464u || model == 465u || model == 501u || model == 564u || model == 594u;
        }
        // game thread, every frame (tickPersistent)
        void rcTick()
        {
            static const bool off = sa_env::off("SA_TRAINER_RC");
            const uint32_t ped = playerPed();
            if (off || !ped)
            {
                g_rc = {};
                return;
            }
            uint32_t veh = 0;
            // not in a mission: the RC missions (Zero's) drive, show and get out their own way
            if (sa_guest::onMission() || !inVehicle(ped, veh) || rdu(veh + kPlVehDriver) != ped || !rcModel(rdu(veh + 0x20u) >> 16))
                veh = 0;
            if (veh != g_rc.veh)
            {
                if (g_rc.veh && inRam(g_rc.veh, kPlVehSize) && rdu(g_rc.veh + kRcDoorLock) == kRcLockedInside)
                    wr32(g_rc.veh + kRcDoorLock, kRcUnlocked);
                if (!veh)
                    wr8(ped + kRcPedDontDraw, static_cast<uint8_t>(rd8(ped + kRcPedDontDraw) & ~kRcDontDrawBit));
                g_rc = {};
                g_rc.veh = veh;
                g_rc.button = true; // the press that brought him in does not bring him out
            }
            if (!veh)
                return;
            wr32(veh + kRcDoorLock, kRcLockedInside);
            wr8(ped + kRcPedDontDraw, static_cast<uint8_t>(rd8(ped + kRcPedDontDraw) | kRcDontDrawBit));
            const bool down = (rdu(kRcPadTriangle & ~3u) >> 16) != 0;
            if (down && !g_rc.button)
                plEject(nullptr, "");
            g_rc.button = down;
        }

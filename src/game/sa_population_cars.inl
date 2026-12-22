// [sa] Far cars (SA_CAR_RANGE=0: off), included by sa_population.cpp. With a detail distance above the spawn distance (carRange) traffic is made
// and kept further out, and drawn there. The game looks for a road at that distance by walking from node to node, at most 180 units: not far
// enough (SA_SPAWN_BOOST starved on that), so its walk is made in two parts, the second one from the road the first one found. Cars behind the
// player are made as ever (38 units away, out of view), and so is everything during missions, at two stars or more, indoors, in multiplayer and
// with realistic spawning. Where no road is in view out there, and while enough cars are far away, cars come from the old distance. Those beyond it take
// no place in the cap (carCapFactor) and fade in and out slowly.
        bool g_carRangeOn = true, g_farCarCall = false;
        std::atomic<float> g_carRange{1.0f};
        std::atomic<int> g_farCars{0};
        std::atomic<uint32_t> g_farLooks{0}, g_farRoads{0};
        std::vector<Fade> g_carFades;
        std::vector<uint8_t> g_carSeenRef;
        int g_farMisses = 0; // looks for a far road that found none, in a row
        constexpr int kFarMisses = 5;
        constexpr int kFarCarReserve = 24; // no parked car far away with fewer free slots

        float carRangeNow()
        {
            const float plain = factor(g_distPct, kMinDistance, kMaxDistance);
            const float r = !g_carRangeOn || spawn::realistic() || rd32(::gtasa::addr::kCurrArea) != 0u || net::connected()
                                ? plain
                                : carRange(plain, static_cast<float>(drawdist::lodPercent()) / 100.0f);
            g_carRange.store(r);
            return r;
        }
        uint32_t placeOf(uint32_t e)
        {
            const uint32_t m = rd32(e + 0x14u) & sa_guest::kKsegMask;
            return m ? m + 0x30u : e + 4u;
        }
        float fromPlayer(uint32_t e)
        {
            const uint32_t pl = rd32(::gtasa::addr::worldrender::popspawn::kPlayerPed) & sa_guest::kKsegMask;
            return pl ? std::hypot(rdf(placeOf(e)) - rdf(placeOf(pl)), rdf(placeOf(e) + 4u) - rdf(placeOf(pl) + 4u)) : 0.0f;
        }

        // before GenerateOneRandomCar, the density applied: room for the far cars, and where this one is to be made
        void farCarsBegin()
        {
            const float plain = factor(g_distPct, kMinDistance, kMaxDistance), range = carRangeNow();
            g_farCarCall = false;
            g_farCars.store(0);
            if (range <= plain || g_checkpointUnwind)
                return;
            const uint32_t pool = rd32(kVehPoolPtr) & sa_guest::kKsegMask;
            const uint32_t objs = pool ? rd32(pool) & sa_guest::kKsegMask : 0u, flags = pool ? rd32(pool + 4u) & sa_guest::kKsegMask : 0u, n = pool ? rd32(pool + 8u) : 0u;
            if (!objs || n > 4096u || !inRam(flags, n) || !inRam(objs, n * kVehBytes))
                return;
            int far = 0;
            for (uint32_t i = 0; i < n; ++i)
                if (const uint32_t v = objs + i * kVehBytes; !(g_ram[flags + i] & 0x80u) && g_ram[v + kVehMadeBy] == 1u && fromPlayer(v) > 120.0f * g_gen.base * plain)
                    ++far;
            g_farCars.store(far);
            const float zone = rdf(kGp + 0x151Cu) + rdf(kGp + 0x1520u) + rdf(kGp + 0x1524u) + rdf(kGp + 0x1528u);
            const float cap = std::min(static_cast<float>(static_cast<int>(rd32(kMaxCars))), zone) * g_carDen.written;
            apply(g_carDen, factor(g_carPct, kMinDensity, kMaxDensity) * carCapFactor(far, cap));
            if (starsNow() >= kPoliceCarStars || sa_guest::onMission())
                return;
            if (static_cast<float>(far) >= kFarCarShare * cap)
                return; // enough of them: this one is for the streets near the player
            setGenValue(g_gen.base * range); // the game keeps a new car in view between 100 and 120 x this
            g_farCarCall = true;
        }

        // CCarCtrl::GenerateCarCreationCoors2 for a far car
        PS2_GUEST_CC void carCoorsHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (!g_farCarCall || g_checkpointUnwind)
                return g_origCoors(rdram, ctx, runtime);
            core::hook::CheckpointDefer defer(&runtime->eeScheduler()); // the kept nodes below must be put back
            const R5900Context in = *ctx;
            const uint32_t pos = GPR_U32(ctx, 4) & sa_guest::kKsegMask, out = GPR_U32(ctx, 6) & sa_guest::kKsegMask;
            const uint32_t ends[2] = {GPR_U32(ctx, 7) & sa_guest::kKsegMask, GPR_U32(ctx, 8) & sa_guest::kKsegMask}, share = GPR_U32(ctx, 9) & sa_guest::kKsegMask;
            const float x = rdf(pos), y = rdf(pos + 4u), far = ctx->f[15];
            const float first = 110.0f * g_gen.base * std::min(factor(g_distPct, kMinDistance, kMaxDistance), 1.25f);
            ctx->f[15] = first;
            g_origCoors(rdram, ctx, runtime);
            if (g_checkpointUnwind || !(GPR_U32(ctx, 2) & 0xFFu))
                return;
            const float d = std::hypot(rdf(out) - x, rdf(out + 4u) - y);
            if (d < 0.6f * first || d > 1.25f * first) // out of view close by, or a boat (the game looks 1.5 x as far for those)
                return;
            const R5900Context near = *ctx; // this road, for when there is none further out
            const uint32_t answer[6] = {out, out + 4u, out + 8u, ends[0], ends[1], share};
            uint32_t words[6];
            for (int i = 0; i < 6; ++i)
                words[i] = rd32(answer[i]);
            g_farLooks.fetch_add(1, std::memory_order_relaxed);
            uint32_t from = 0xFFFFu;
            float best = -1.0f;
            for (const uint32_t e : ends)
            {
                const uint32_t node = rd32(e), area = node & 0xFFFFu;
                const uint32_t nodes = area < 72u ? rd32(kPathNodes + 4u * area) & sa_guest::kKsegMask : 0u, at = nodes + (node >> 16) * kPathNodeBytes;
                if (!nodes || !inRam(at, kPathNodeBytes))
                    continue;
                const float nx = static_cast<int16_t>(rd32(at + 8u) & 0xFFFFu) / 8.0f, ny = static_cast<int16_t>(rd32(at + 8u) >> 16) / 8.0f;
                if (const float nd = std::hypot(nx - x, ny - y); nd > best)
                    best = nd, from = node;
            }
            SET_GPR_U32(ctx, 2, 0u);
            if (best < 0.0f)
                return;
            uint32_t kept[4];
            for (int i = 0; i < 4; ++i)
                kept[i] = rd32(kWalkStart[i]), sa_guest::store<uint32_t>(g_ram, kWalkStart[i], true, from);
            for (int look = 0; look < 3 && !g_checkpointUnwind; ++look)
            {
                *ctx = in;
                ctx->f[15] = far;
                g_origCoors(rdram, ctx, runtime);
                if (!(GPR_U32(ctx, 2) & 0xFFu))
                    continue;
                if (std::hypot(rdf(out) - x, rdf(out + 4u) - y) < 1.25f * far)
                {
                    g_farMisses = 0;
                    g_farRoads.fetch_add(1, std::memory_order_relaxed);
                    break;
                }
                SET_GPR_U32(ctx, 2, 0u);
            }
            for (int i = 0; i < 4; ++i)
                sa_guest::store<uint32_t>(g_ram, kWalkStart[i], true, kept[i]);
            if (g_checkpointUnwind || (GPR_U32(ctx, 2) & 0xFFu) || ++g_farMisses < kFarMisses)
                return;
            // no road in view out there (a dead end, a square, a hill): the old distance, so that the street ahead does not run empty
            setGenValue(g_gen.base * std::min(factor(g_distPct, kMinDistance, kMaxDistance), 1.25f));
            *ctx = near;
            for (int i = 0; i < 6; ++i)
                sa_guest::store<uint32_t>(g_ram, answer[i], true, words[i]);
        }

        // once a frame and car, before PossiblyRemoveVehicle: how far it is kept (x GenerationDistMultiplier), and its slow fade
        float carKeepNow(uint32_t car)
        {
            const float plain = factor(g_distPct, kMinDistance, kMaxDistance), range = carRangeNow();
            const uint32_t pool = rd32(kVehPoolPtr) & sa_guest::kKsegMask;
            const uint32_t objs = pool ? rd32(pool) & sa_guest::kKsegMask : 0u, n = pool ? rd32(pool + 8u) : 0u, i = (car - objs) / kVehBytes;
            if (range <= plain || !objs || car < objs || i >= n || n > 4096u || !inRam(car, kVehBytes))
                return plain;
            if (g_carFades.size() != n)
                g_carFades.assign(n, {}), g_carSeenRef.assign(n, 0xFFu);
            const uint8_t ref = g_ram[(rd32(pool + 4u) & sa_guest::kKsegMask) + i];
            const bool fresh = std::exchange(g_carSeenRef[i], ref) != ref, marked = g_ram[car + kVehFadeByte] & 4u;
            Fade &f = g_carFades[i];
            if (fresh)
                f.ped = 0;
            if (const uint32_t at = alphaAt(car))
            {
                const int alpha = static_cast<int>(rd32(at));
                if (!f.ped && (marked || (fresh && alpha <= 32)) && fromPlayer(car) > 120.0f * g_gen.base * plain)
                    f = {car, ref, marked, marked ? static_cast<float>(std::min(alpha + 8, 255)) : 0.0f};
                if (f.ped)
                {
                    f.out = marked;
                    const FadeStep s = farFade(f.level, f.out, static_cast<float>(spawn::stepMs()), kCarFadeMs);
                    f.level = s.level;
                    sa_guest::store<int32_t>(g_ram, at, true, s.write);
                    if (!f.out && f.level >= 255.0f)
                        f.ped = 0;
                }
            }
            return (g_ram[car + kVehPoliceByte] & 1u) && starsNow() > 0 ? plain : range; // police far away must not hold a place
        }

        // a parked car may stand out there: its place is in the picture and the pool has room
        bool parkedFarHere(uint32_t gen)
        {
            int used = 0, size = 0;
            if (!inRam(gen, 16u) || !poolUse(kVehPoolPtr, used, size) || size - used < kFarCarReserve)
                return false;
            const uint32_t xy = rd32(gen + 4u);
            const float at[3] = {static_cast<int16_t>(xy & 0xFFFFu) / 8.0f, static_cast<int16_t>(xy >> 16) / 8.0f, static_cast<int16_t>(rd32(gen + 8u) & 0xFFFFu) / 8.0f};
            return spawn::aboutInView(at);
        }

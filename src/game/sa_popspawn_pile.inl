// [sa] SA_CARPILE_LOG=FILE (measuring only, off by default): every car of the pool ten times per game second and in the frame a new one is
// placed, for tools/carpile_report.py: which cars stand in each other, in a wall, or have no ground under them. Included by sa_popspawn.cpp.
        FILE *g_pileFile = nullptr;
        double g_pileMs = 0, g_pileLast = -1e9;

        // the model's collision box (CBaseModelInfo +0x14 -> CColModel min / max, sa_dbgoverlay.cpp modelBox)
        bool pileBox(uint32_t model, float b[6])
        {
            const uint32_t mi = model < ::gtasa::wideids::kModelSlots ? rd32(::gtasa::wideids::kModelInfoPtrs + 4u * model) & 0x1FFFFFFFu : 0u;
            const uint32_t col = mi ? rd32(mi + 0x14u) & 0x1FFFFFFFu : 0u;
            for (uint32_t i = 0; i < 6; ++i)
                b[i] = col ? rdf(col + 4u * i) : 0.0f;
            return col != 0;
        }

        void pileLog()
        {
            if (!g_pileFile)
                return;
            const float step = rdf(kTimeStep);
            g_pileMs += (step > 0.0f && step <= 3.0f ? step : kRefStep) * 20.0;
            Pool pool;
            if (!poolOf(kVehPoolPtr, kVehSize, pool))
                return;
            const int n = std::min(pool.n, kMaxSlots);
            bool fresh = false;
            for (int i = 0; i < n; ++i)
                fresh |= g_veh[i].alive && !g_veh[i].pending && g_veh[i].spawnFrame == g_frames;
            if (!fresh && g_pileMs - g_pileLast < 100.0)
                return;
            static int turn = 0;
            const bool probe = ++turn % 10 == 0;
            g_pileLast = g_pileMs;
            std::fprintf(g_pileFile, "F %.0f %u %.1f %.1f %.1f\n", g_pileMs, g_frames, g_view.player[0], g_view.player[1], g_view.player[2]);
            for (int i = 0; i < n; ++i)
            {
                const Tracked &t = g_veh[i];
                if (!t.alive || t.pending || !slotUsed(pool, i))
                    continue;
                const uint32_t e = slotAddr(pool, i), m = rd32(e + 0x14u) & 0x1FFFFFFFu;
                if (!m || !inRam(m, 0x40))
                    continue;
                float v[12], b[6], d;
                for (uint32_t a = 0; a < 12; ++a)
                    v[a] = rdf(m + (a / 3u) * 0x10u + (a % 3u) * 4u); // right, forward, up, position
                pileBox(t.model, b);
                const bool isNew = t.spawnFrame == g_frames;
                int ground = -2, wall = -2; // ground: 0 = there is some from 1 above to 4 below; wall: 0 = the map cuts the car's length
                if ((isNew || probe) && g_line)
                {
                    const float up[3] = {v[9], v[10], v[11] + 1.0f}, dn[3] = {v[9], v[10], v[11] - 4.0f};
                    ground = g_line(up, dn);
                    const float f = std::max(0.0f, b[4] - 0.3f), r = std::min(0.0f, b[1] + 0.3f);
                    const float p[3] = {v[9] + v[3] * f + v[6] * 0.4f, v[10] + v[4] * f + v[7] * 0.4f, v[11] + v[5] * f + v[8] * 0.4f};
                    const float q[3] = {v[9] + v[3] * r + v[6] * 0.4f, v[10] + v[4] * r + v[7] * 0.4f, v[11] + v[5] * r + v[8] * 0.4f};
                    wall = std::min(g_line(p, q), g_line(q, p));
                }
                const float at[3] = {v[9], v[10], v[11]};
                std::fprintf(g_pileFile, "%c %d %u %u %u %u %02x %d %d %d %.2f %.2f %.2f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.2f %.2f %.2f %.2f %.2f %.2f\n",
                             isNew ? 'N' : 'C', i, t.ref, t.spawnFrame, t.source, t.model, g_ram[(e + 0x36u) & sa_guest::kKsegMask], inView(at, 2.0f, 0.0f, d, true) ? 1 : 0,
                             ground, wall, v[9], v[10], v[11], v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], b[0], b[1], b[2], b[3], b[4], b[5]);
            }
        }

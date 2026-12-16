// [sa] Emotes: gang wars from group emotes. Included by sa_emotes.cpp inside its anonymous namespace, last.
//
// Same orders on every screen: the game that owns a flipped-off gang group (the rules: sa_emotes_core.h, Rules::groupHeat)
// starts the war: the group and the gang's members it owns within kRangeWarCall, each after one of the CJs (spread evenly by
// the war's seed), the CJs' fans from dance challenges on their side, and pistols in a share of wars (the host's setting,
// rolled once from the seed). It sends War start and then the roster twice a second; every game gives the same orders to its
// version of each member: clear its tasks, hate the player, kill-on-foot its target (the real CJ on the target's own game,
// the puppet elsewhere). A copy is put on hold so the shared world stops pulling it to the owner's position (its health still
// goes both ways, so a kill anywhere is a kill everywhere). The owner ends it (everyone down or gone, every CJ down or far
// off, kWarMs, a mission on its game, or a CJ at four stars: then the gang runs); every game lets its versions go, takes the
// pistols back, and shows the score. Nothing is saved: no territory, no respect.

struct WarMember
{
    uint16_t id = 0;
    int target = -1;
    uint8_t flags = 1; // 1 in, 2 a fan (fights for `target`), 4 a reinforcement the owner made
    uint32_t handle = 0; // this game's version
    bool ordered = false, armed = false, held = false, counted = false;
    int64_t orderAt = 0;
    float health = -1;
};
struct War
{
    uint32_t warId = 0, seed = 0;
    int owner = -1, gang = -1;
    bool guns = false, cops = false;
    std::vector<WarMember> members;
    std::vector<int> players; // the owner's: the CJs in it
    int scoreCj = 0, scoreGang = 0, waves = 0;
    float cx = 0, cy = 0, cz = 0;
    int64_t startAt = 0, heardAt = 0, rosterAt = 0;
    bool toldMe = false, downSent = false, copsSent = false;
};
std::map<uint32_t, War> g_wars;
std::atomic<int> g_testGuns{-1}, g_testWarEnd{0};
uint32_t g_warCount = 0, g_warsStarted = 0, g_warsEnded = 0, g_warOrders = 0;
bool g_gunAsked = false, g_gunLoaded = false;
int64_t g_gunCheckAt = 0;
std::string g_lastScoreLine;

bool inWar(uint32_t h)
{
    if (!h || g_wars.empty())
        return false;
    for (const auto &w : g_wars)
        for (const WarMember &m : w.second.members)
            if (m.handle == h && (m.flags & 1))
                return true;
    return false;
}
bool myCjInWar(const Snapshot &s, const War &w)
{
    for (const WarMember &m : w.members)
        if ((m.flags & 1) && m.target == ownerId(s))
            return true;
    return std::find(w.players.begin(), w.players.end(), ownerId(s)) != w.players.end();
}

void wantGun(int64_t now)
{
    if (!g_gunAsked)
        g_gunAsked = true, job(kOpRequestModel, {Arg::integer(kWarGunModel)}, 0);
    if (!g_gunLoaded && now >= g_gunCheckAt)
        g_gunCheckAt = now + 400, job(kOpHasModelLoaded, {Arg::integer(kWarGunModel)}, 0, [](const script::Result &r) { g_gunLoaded = g_gunAsked && r.ok && r.cond == 1; });
}

Packet warPacket(const War &w, WarKind kind)
{
    WarHead h{};
    h.sub = kSubWar, h.kind = kind, h.gang = (uint8_t)w.gang, h.guns = (uint8_t)((w.guns ? 1 : 0) | (w.cops ? 2 : 0)), h.warId = w.warId, h.seed = w.seed;
    h.owner = (uint8_t)w.owner, h.scoreCj = (uint8_t)std::min(w.scoreCj, 255), h.scoreGang = (uint8_t)std::min(w.scoreGang, 255);
    std::vector<WarRec> recs;
    if (kind == wStart || kind == wRoster)
        for (const WarMember &m : w.members)
            if (recs.size() < (size_t)kWarMaxMembers + 3 * kMaxFans)
                recs.push_back({m.id, (uint8_t)(m.target < 0 ? 255 : m.target), m.flags});
    h.count = (uint8_t)recs.size();
    Packet p = bytes(h);
    for (const WarRec &r : recs)
    {
        const Packet b = bytes(r);
        p.insert(p.end(), b.begin(), b.end());
    }
    return p;
}

// the orders, on this game's version of a member
void orderMember(Snapshot &s, War &w, WarMember &m, int64_t now)
{
    const uint32_t h = m.handle;
    const uint32_t e = pedEntity(h);
    if (!e || healthOf(e) <= 0.0f)
        return;
    const bool own = w.owner == ownerId(s);
    if (!own && !m.held)
        networld::setHold(w.owner, m.id, true), m.held = true;
    if (!m.ordered)
    {
        if (!(m.flags & 2))
            g_managed.erase(h); // whatever it was doing for the emotes: the war comes first (a fan keeps its entry, paused)
        dropJobsOf(h);
        clearTasks(h);
        if (!(m.flags & 2))
            job(kOpSetRelationship, {Arg::integer((int32_t)h), Arg::integer(4), Arg::integer(0)}, h); // hates the player
        sayLine(h, (m.flags & 2) ? say::kGangbangYes : (mix(w.seed, m.id) % 2 ? say::kGangbang : say::kFight), say::kInsultMale, 200 + 150 * (m.id % 5));
        if (own)
            g_rules.setBusy(m.id, true, now);
    }
    // a pistol, when the war rolled guns (fans fight with what they have)
    if (w.guns && !m.armed && !(m.flags & 2))
    {
        wantGun(now);
        if (g_gunLoaded)
        {
            job(kOpGiveWeapon, {Arg::integer((int32_t)h), Arg::integer(kWarGun), Arg::integer(60)}, h);
            job(kOpSetCurrentWeapon, {Arg::integer((int32_t)h), Arg::integer(kWarGun)}, h);
            m.armed = true;
        }
    }
    uint32_t target = 0;
    if (m.flags & 2)
    {
        // a fan: the nearest gang member in the war
        float at[3], best = 1e9f;
        pedPos(e, at);
        for (const WarMember &o : w.members)
        {
            float p[3];
            if (!(o.flags & 1) || (o.flags & 2) || !o.handle || healthOf(pedEntity(o.handle)) <= 0.0f || !pedPos(pedEntity(o.handle), p))
                continue;
            const float d2 = dist2(p[0], p[1], at[0], at[1]);
            if (d2 < best)
                best = d2, target = o.handle;
        }
    }
    else
        target = playerPed(s, m.target);
    if (target && pedLive(target))
    {
        job(kOpKillCharOnFoot, {Arg::integer((int32_t)h), Arg::integer((int32_t)target)}, h);
        ++g_warOrders;
    }
    m.ordered = true, m.orderAt = now + (w.guns && !m.armed && !(m.flags & 2) ? 400 : 3000); // soon again while the pistol loads
}

void releaseMember(Snapshot &s, War &w, WarMember &m, int64_t now)
{
    const bool own = w.owner == ownerId(s);
    const uint32_t h = m.handle;
    if (m.held)
        networld::setHold(w.owner, m.id, false), m.held = false;
    if (own)
        g_rules.setBusy(m.id, false, now);
    if (!h || !pedLive(h))
        return;
    dropJobsOf(h);
    clearTasks(h);
    if (!(m.flags & 2))
        job(kOpClearRelationship, {Arg::integer((int32_t)h), Arg::integer(4), Arg::integer(0)}, h);
    if (m.armed)
        job(kOpRemoveWeapon, {Arg::integer((int32_t)h), Arg::integer(kWarGun)}, h), m.armed = false;
    if (w.cops && own && !(m.flags & 2)) // the cops took over: the gang runs
        job(kOpFleePoint, {Arg::integer((int32_t)h), Arg::real(w.cx), Arg::real(w.cy), Arg::real(w.cz), Arg::real(80.0f), Arg::integer(12000)}, h);
    if (own && (m.flags & 4))
        job(kOpNoLongerNeeded, {Arg::integer((int32_t)h)}, h); // a reinforcement: the game tidies it away
    if (auto it = g_managed.find(h); it != g_managed.end() && it->second.reaction == rFan)
        it->second.step = 0, it->second.nextAt = now; // a fan follows again
}

void endWarLocal(Snapshot &s, uint32_t warId, int64_t now, bool showScore)
{
    auto it = g_wars.find(warId);
    if (it == g_wars.end())
        return;
    War &w = it->second;
    for (WarMember &m : w.members)
        releaseMember(s, w, m, now);
    if (showScore)
    {
        const char *side = w.gang == kGrove ? "CJ's crew" : "Grove";
        g_lastScoreLine = sa_str::fmt<96>("%s %d, %s %d%s", side, w.scoreCj, gangName(w.gang), w.scoreGang, w.cops ? " (the cops took over)" : "");
        trainer::showToast("Gang war over: " + g_lastScoreLine, 5.0f);
    }
    ++g_warsEnded;
    g_wars.erase(it);
    if (g_wars.empty() && g_gunAsked)
        job(kOpReleaseModel, {Arg::integer(kWarGunModel)}, 0), g_gunAsked = g_gunLoaded = false;
}

// this game's wars end (the owner tells everyone)
void endOwnWars(Snapshot &s, int64_t now, bool cops)
{
    std::vector<uint32_t> ids;
    for (auto &w : g_wars)
        if (w.second.owner == ownerId(s))
            ids.push_back(w.first);
    for (uint32_t id : ids)
    {
        War &w = g_wars[id];
        w.cops |= cops;
        sendBody(s, warPacket(w, wEnd), kEmoteRepeats);
        endWarLocal(s, id, now, true);
    }
}
void endWars(Snapshot &s, int64_t now)
{
    endOwnWars(s, now, false);
    std::vector<uint32_t> ids;
    for (auto &w : g_wars)
        ids.push_back(w.first);
    for (uint32_t id : ids)
        endWarLocal(s, id, now, false);
}

void assignTargets(War &w)
{
    std::vector<uint32_t> keys;
    std::vector<size_t> idx;
    for (size_t i = 0; i < w.members.size(); ++i)
        if (!(w.members[i].flags & 2))
            keys.push_back(pedKey(w.owner, w.members[i].id)), idx.push_back(i);
    std::vector<int> players = w.players;
    std::sort(players.begin(), players.end());
    const std::vector<int> t = warTargets(w.seed, keys, players);
    for (size_t k = 0; k < idx.size(); ++k)
        if (w.members[idx[k]].target != t[k])
            w.members[idx[k]].target = t[k], w.members[idx[k]].orderAt = 0;
}

void startWar(const Snapshot &cs, const Calls &calls, float x, float y, int64_t now)
{
    Snapshot &s = const_cast<Snapshot &>(cs);
    if (g_cfg.gangWar < 2 || onMission() || calls.warPlayers.empty())
        return;
    const int me = ownerId(s);
    for (auto &kv : g_wars) // a war with this gang here already: the new CJs join it
        if (kv.second.owner == me && kv.second.gang == calls.warGang && dist2(kv.second.cx, kv.second.cy, x, y) < 40.0f * 40.0f)
        {
            for (int p : calls.warPlayers)
                if (std::find(kv.second.players.begin(), kv.second.players.end(), p) == kv.second.players.end())
                    kv.second.players.push_back(p);
            assignTargets(kv.second);
            return;
        }
    War w;
    w.owner = me, w.gang = calls.warGang, w.warId = (uint32_t)me << 24 | (++g_warCount & 0xFFFFFFu);
    w.seed = mix((uint32_t)now, w.warId);
    const int forced = g_testGuns.load();
    w.guns = forced >= 0 ? forced == 1 : warGuns(w.seed, g_cfg.gunChance);
    w.players = calls.warPlayers;
    w.cx = x, w.cy = y, w.startAt = now, w.heardAt = now;
    float z[3] = {x, y, 0};
    if (pedPos(myCj(), z))
        w.cz = z[2];
    // the group first, then the gang's others this game owns within kRangeWarCall
    std::vector<PedView> peds;
    ownPeds(x, y, peds, kRangeWarCall);
    std::sort(peds.begin(), peds.end(), [&](const PedView &a, const PedView &b) { return dist2(a.x, a.y, x, y) < dist2(b.x, b.y, x, y); });
    auto add = [&](uint16_t id, uint32_t handle) {
        for (const WarMember &m : w.members)
            if (m.id == id)
                return;
        if ((int)w.members.size() >= kWarMaxMembers)
            return;
        WarMember m;
        m.id = id, m.handle = handle, m.flags = 1;
        w.members.push_back(m);
    };
    for (uint16_t id : calls.warGroup)
        for (const PedView &p : peds)
            if (p.id == id)
                add(p.id, p.handle);
    for (const PedView &p : peds)
        if (p.kind == kGang && p.gang == calls.warGang && !g_rules.busy(p.id))
            add(p.id, p.handle);
    if (w.members.empty())
        return;
    assignTargets(w);
    // the CJs' fans (this game's) fight beside them
    if (g_cfg.fansFight)
        for (const auto &mm : g_managed)
            if (mm.second.own && mm.second.reaction == rFan && std::find(w.players.begin(), w.players.end(), mm.second.player) != w.players.end())
            {
                WarMember f;
                f.id = mm.second.id, f.handle = mm.first, f.flags = 1 | 2, f.target = mm.second.player;
                w.members.push_back(f);
            }
    // bystanders run
    for (const PedView &p : peds)
    {
        if (p.kind == kGang || p.kind == kCop || p.kind == kOther || g_rules.busy(p.id) || dist2(p.x, p.y, x, y) > kRangeWarFlee * kRangeWarFlee)
            continue;
        bool member = false;
        for (const WarMember &m : w.members)
            member |= m.id == p.id;
        if (!member && g_managed.find(p.handle) == g_managed.end())
            react(s, p.handle, rFlee, w.players[0], (uint8_t)(mix(w.seed, p.id) % 8u));
    }
    ++g_warsStarted;
    const uint32_t id = w.warId;
    g_wars[id] = w;
    sendBody(s, warPacket(g_wars[id], wStart), kEmoteRepeats);
    g_wars[id].rosterAt = now + kWarRosterEveryMs;
    if (myCjInWar(s, g_wars[id]))
        g_wars[id].toldMe = true, trainer::showToast(sa_str::fmt<96>("GANG WAR! The %s are coming for you (%s).", gangName(w.gang), w.guns ? "they have guns" : "fists"), 4.0f);
}

void onWar(Snapshot &s, int from, const WarHead &h, const std::vector<WarRec> &recs, int64_t at)
{
    const int me = ownerId(s);
    const int64_t now = msNow();
    (void)at;
    if (h.owner >= kMaxPlayers)
        return;
    if (h.kind == wDown || h.kind == wCops)
    {
        auto it = g_wars.find(h.warId);
        if (it == g_wars.end() || it->second.owner != me)
            return;
        if (h.kind == wDown)
            ++it->second.scoreGang;
        else
            it->second.cops = true;
        (void)from;
        return;
    }
    if (h.kind == wEnd)
    {
        auto it = g_wars.find(h.warId);
        if (it == g_wars.end())
            return;
        it->second.scoreCj = h.scoreCj, it->second.scoreGang = h.scoreGang, it->second.cops = (h.guns & 2) != 0;
        endWarLocal(s, h.warId, now, true);
        return;
    }
    if (h.owner == me)
        return;
    War &w = g_wars[h.warId];
    const bool fresh = w.warId == 0;
    w.warId = h.warId, w.owner = h.owner, w.gang = h.gang, w.guns = (h.guns & 1) != 0, w.seed = h.seed, w.heardAt = now;
    if (fresh)
        w.startAt = now;
    for (const WarRec &r : recs)
    {
        WarMember *m = nullptr;
        for (WarMember &x : w.members)
            if (x.id == r.ped)
                m = &x;
        if (!m)
        {
            if (!(r.flags & 1))
                continue;
            w.members.push_back(WarMember{});
            m = &w.members.back();
            m->id = r.ped;
        }
        const int target = r.target == 255 ? -1 : r.target;
        if (m->target != target)
            m->target = target, m->orderAt = 0;
        if ((m->flags & 1) && !(r.flags & 1))
        {
            m->flags = r.flags;
            releaseMember(s, w, *m, now);
            continue;
        }
        m->flags = r.flags;
    }
    if (!w.toldMe && myCjInWar(s, w))
        w.toldMe = true, trainer::showToast(sa_str::fmt<96>("GANG WAR! The %s are coming for you (%s).", gangName(w.gang), w.guns ? "they have guns" : "fists"), 4.0f);
}

void warFrame(Snapshot &s, int64_t now)
{
    const int me = ownerId(s);
    if (g_testWarEnd.exchange(0))
        endOwnWars(s, now, false);
    std::vector<uint32_t> over;
    for (auto &kv : g_wars)
    {
        War &w = kv.second;
        const bool own = w.owner == me;
        if (!own && now - w.heardAt > 3000)
        {
            over.push_back(kv.first);
            continue;
        }
        // this game's versions of the members: the orders, again every few seconds (a target that moved, a copy made late)
        for (WarMember &m : w.members)
        {
            if (!(m.flags & 1))
                continue;
            const uint32_t h = personHandle(s, w.owner, m.id);
            if (h != m.handle)
                m.handle = h, m.ordered = false, m.held = m.held && h;
            if (h && now >= m.orderAt)
                orderMember(s, w, m, now);
        }
        // this game's CJ in the war: down, or four stars (the cops take over)
        if (myCjInWar(s, w))
        {
            const float hp = healthOf(myCj());
            if (hp <= 0.0f && !w.downSent)
            {
                w.downSent = true;
                if (own)
                    ++w.scoreGang;
                else
                    sendBody(s, warPacket(w, wDown), kEmoteRepeats);
            }
            if (hp > 0.0f)
                w.downSent = false;
            if (wantedLevel() >= 4 && !w.copsSent)
            {
                w.copsSent = true;
                if (own)
                    w.cops = true;
                else
                    sendBody(s, warPacket(w, wCops), kEmoteRepeats);
            }
        }
        if (!own || now < w.rosterAt)
            continue;
        w.rosterAt = now + kWarRosterEveryMs;
        // the owner: who is still in, the score, the CJs, the end
        int gangIn = 0;
        for (WarMember &m : w.members)
        {
            if (!(m.flags & 1))
                continue;
            const uint32_t e = pedEntity(m.handle);
            float p[3];
            const float hp = healthOf(e);
            if (!e || hp <= 0.0f)
            {
                m.flags &= (uint8_t)~1u;
                if (!m.counted)
                    m.counted = true, (m.flags & 2) ? ++w.scoreGang : ++w.scoreCj;
                releaseMember(s, w, m, now);
                continue;
            }
            if (pedPos(e, p) && dist2(p[0], p[1], w.cx, w.cy) > 120.0f * 120.0f)
            {
                m.flags &= (uint8_t)~1u; // ran off
                releaseMember(s, w, m, now);
                continue;
            }
            // a CJ who punches a member joins the war
            if (m.health >= 0 && hp < m.health - 0.5f && !(m.flags & 2))
                for (int i = 0; i < kMaxPlayers; ++i)
                {
                    float q[3];
                    if (std::find(w.players.begin(), w.players.end(), i) == w.players.end() && playerHere(s, i) && playerPos(s, i, q) &&
                        dist2(q[0], q[1], p[0], p[1]) <= 16.0f)
                    {
                        w.players.push_back(i);
                        assignTargets(w);
                    }
                }
            m.health = hp;
            gangIn += !(m.flags & 2);
        }
        // the CJs still in it: here, alive, near (in a car: within 60 m)
        std::vector<int> still;
        for (int p : w.players)
        {
            float q[3];
            if (!playerHere(s, p) || !playerPos(s, p, q))
                continue;
            const float d2 = dist2(q[0], q[1], w.cx, w.cy);
            const uint32_t pe = pedEntity(playerPed(s, p));
            const bool down = pe && healthOf(pe) <= 0.0f;
            if (!down && d2 <= 100.0f * 100.0f && !(playerInCar(s, p) && d2 > 60.0f * 60.0f))
                still.push_back(p);
        }
        if (still.size() != w.players.size() && !still.empty())
        {
            w.players = still;
            assignTargets(w);
        }
        // reinforcements (the host's "bigger wars"): two waves of three, only with room in the ped pool
        if (g_cfg.biggerWar && w.waves < 2 && now - w.startAt > 20000 + 25000 * w.waves && pedPoolFree() >= 10)
        {
            ++w.waves;
            int model = -1;
            for (const WarMember &m : w.members)
                if (!(m.flags & 2) && pedEntity(m.handle))
                    model = sa_guest::rd16s(pedEntity(m.handle) + 0x22u);
            if (model > 0)
            {
                float c[3] = {w.cx, w.cy, w.cz};
                const float ang = (float)(mix(w.seed, (uint32_t)w.waves) % 360u) * 0.0174533f;
                const uint32_t warId = w.warId;
                const int gang = w.gang;
                job(kOpHasModelLoaded, {Arg::integer(model)}, 0, [warId, gang, model, c, ang](const script::Result &r) {
                    if (!r.ok || r.cond != 1)
                        return;
                    for (int k = 0; k < 3; ++k)
                    {
                        const float x = c[0] + std::cos(ang) * 25.0f + (float)k, y = c[1] + std::sin(ang) * 25.0f;
                        script::call(kOpCreateChar, {Arg::integer(gang), Arg::integer(model), Arg::real(x), Arg::real(y), Arg::real(c[2]), Arg::out()},
                                     [warId](const script::Result &cr) {
                                         auto it = g_wars.find(warId);
                                         if (!cr.ok || cr.out.empty() || it == g_wars.end())
                                             return;
                                         WarMember m;
                                         m.handle = (uint32_t)cr.out[0].asInt(), m.id = (uint16_t)m.handle, m.flags = 1 | 4;
                                         it->second.members.push_back(m);
                                         assignTargets(it->second);
                                     });
                    }
                });
            }
        }
        const bool timeUp = now - w.startAt >= kWarMs;
        if (gangIn == 0 || still.empty() || timeUp || w.cops)
        {
            sendBody(s, warPacket(w, wEnd), kEmoteRepeats);
            over.push_back(kv.first);
            continue;
        }
        sendBody(s, warPacket(w, wRoster), 1);
    }
    for (uint32_t id : over)
        endWarLocal(s, id, now, true);
}

std::string warStatus()
{
    std::string out;
    for (const auto &kv : g_wars)
    {
        const War &w = kv.second;
        int in = 0, fans = 0, armed = 0, held = 0;
        std::string targets;
        for (const WarMember &m : w.members)
        {
            in += (m.flags & 1) && !(m.flags & 2), fans += (m.flags & 3) == 3, armed += m.armed, held += m.held;
            if (m.flags & 1)
                targets += sa_str::fmt<24>("%s%04x>%d%s", targets.empty() ? "" : ",", m.id, m.target, (m.flags & 2) ? "f" : "");
        }
        out += sa_str::fmt<160>(" war=%08x:%d:%d:%d:%d:%d:%d:%d:%d-%d", kv.first, w.owner, w.gang, w.guns ? 1 : 0, in, fans, armed, held, w.scoreCj, w.scoreGang);
        out += " wt=" + targets;
        out += " wp=";
        for (size_t i = 0; i < w.players.size(); ++i)
            out += sa_str::fmt<8>(i ? ",%d" : "%d", w.players[i]);
    }
    out += sa_str::fmt<160>(" wars_started=%u wars_ended=%u war_orders=%u heat=%d:%d:%x", g_warsStarted, g_warsEnded, g_warOrders, g_rules.lastHeat,
                            g_rules.lastHeatGroup, g_rules.lastHeatWho);
    if (!g_lastScoreLine.empty())
    {
        std::string l = g_lastScoreLine;
        std::replace(l.begin(), l.end(), ' ', '_');
        out += " war_score=" + l;
    }
    return out;
}

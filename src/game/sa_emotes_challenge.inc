// [sa] Emotes: dance challenges with people, call and response. Included by sa_emotes.cpp inside its anonymous namespace,
// after the dance and the crews.
//
// Dance facing someone within kRangeChallenge for kChallengeFaceMs and the emote key challenges them (a rival gang member may
// also step up by himself). The person's owner decides: accept or refuse (bums always, Grove 90 %, rival gangs 70 %,
// civilians 40 %, cops never) and the moves (a seed). Three rounds on the dancer's beat: the person dances 4, 5, 6 moves,
// then the CJ copies them with the stick, each within kHitWindowMs of its beat. The dancer's own game judges (only it has the
// exact input timing) and sends each round's score, so lag never costs a point. Between rounds another CJ within 3 m can tag
// in. The owner gives the verdict: a win makes the person the CJ's fan for a minute (follows, dances along, fights beside
// them in a gang war); a loss, a gloat. The people around stand in a ring, split between the sides the same way on every
// screen, and walk to the winner (or laugh at the loser).

struct Challenge
{
    uint32_t cid = 0;
    int owner = -1, starter = -1;
    uint16_t ped = 0;
    uint32_t seed = 0;
    int phase = 0; // 1 asked (the asker's game waits), 2 running, 3 over
    int64_t beat0 = 0, askedAt = 0;
    int dancerOf[kChallengeRounds] = {-1, -1, -1};
    int score[kChallengeRounds] = {};
    bool scored[kChallengeRounds] = {};
    int64_t playedBeat = -100;
    int judged = -1;
    bool resultSent = false, forfeit = false;
    std::vector<std::pair<int, int64_t>> presses; // the judge's: (move, ms)
    int64_t hudBeat = -100;
};
std::map<uint32_t, Challenge> g_chal;
std::atomic<int> g_testCopy{-1};
uint32_t g_faceHandle = 0, g_promptPed = 0, g_tagCid = 0;
int64_t g_faceSince = 0;
uint32_t g_chalAsked = 0, g_chalStarted = 0, g_chalResults = 0, g_chalWins = 0, g_chalRefused = 0;
int g_lastScore = -1;

uint32_t challengeId(int starter, int owner, uint16_t ped) { return mix((uint32_t)starter + 1u, pedKey(owner, ped)); }

void onChallenge(Snapshot &s, int from, const ChallengeMsg &m, int64_t at);
void sendChal(Snapshot &s, ChallengeMsg m, int times)
{
    m.sub = kSubChallenge;
    sendBody(s, bytes(m), times);
    onChallenge(s, ownerId(s), m, msNow());
}
ChallengeMsg chalMsg(const Challenge &c, ChallengeKind kind)
{
    ChallengeMsg m{};
    m.sub = kSubChallenge, m.kind = kind, m.owner = (uint8_t)c.owner, m.dancer = (uint8_t)c.starter, m.ped = c.ped, m.seed = c.seed;
    return m;
}

// the person someone (this game's CJ) faces: any ped near in front, this game's or a copy, not a player
uint32_t facedPed(float range)
{
    const uint32_t cj = myCj();
    float me[3];
    if (!pedPos(cj, me))
        return 0;
    const float head = pedHeading(cj);
    const uint8_t *ram = trainer::guestRam();
    const uint32_t pool = sa_guest::rd32(::gtasa::addr::kPedPoolPtr), objs = sa_guest::rd32(pool), flags = sa_guest::rd32(pool + 4), n = sa_guest::rd32(pool + 8);
    if (!ram || !sa_guest::inRam(flags, 1) || n > 0x1000u)
        return 0;
    const uint32_t p2 = sa_guest::rd32(::gtasa::addr::kPlayersPed + 0x1BCu);
    uint32_t best = 0;
    float bestD = range * range;
    for (uint32_t slot = 0; slot < n; ++slot)
    {
        if (ram[flags + slot] & 0x80u)
            continue;
        const uint32_t ent = objs + slot * kPedSize;
        float p[3];
        if (ent == cj || ent == p2 || puppet::isPlayerEntity(ent) || inVehicle(ent) || healthOf(ent) <= 0.0f || !pedPos(ent, p) || kindOfEnt(ent) == kOther)
            continue;
        const float d2 = dist2(p[0], p[1], me[0], me[1]);
        if (d2 < bestD && inFront(me[0], me[1], head, p[0], p[1], range, 35.0f))
            bestD = d2, best = slot << 8 | ram[flags + slot];
    }
    return best;
}

void askChallenge(Snapshot &s, uint32_t handle, int64_t now)
{
    int owner = ownerId(s);
    uint16_t id = (uint16_t)handle;
    if (networld::isCopy(pedEntity(handle)) && !networld::copyKey(handle, owner, id))
        return;
    Challenge c;
    c.owner = owner, c.starter = ownerId(s), c.ped = id, c.seed = mix((uint32_t)now, handle), c.phase = 1, c.askedAt = now;
    c.cid = challengeId(c.starter, owner, id);
    if (g_chal.count(c.cid))
        return;
    g_chal[c.cid] = c;
    ++g_chalAsked;
    if (const uint32_t h = pedHandle(myCj()))
        sayLine(h, say::kDanceHigh, say::kEyeingPlayer, 0);
    trainer::showToast("You challenge them to a dance...");
    sendChal(s, chalMsg(c, hAsk), kEmoteRepeats);
}

// the owner's rival gang member steps up to a dancing CJ by himself
void personChallenges(const Snapshot &s, uint16_t ped, int player, int64_t now)
{
    const uint32_t h = ownHandle(ped);
    if (!h || g_rules.busy(ped) || !dancing(s, player))
        return;
    for (const auto &c : g_chal)
        if (c.second.starter == player || (c.second.owner == ownerId(s) && c.second.ped == ped))
            return;
    Challenge c;
    c.owner = ownerId(s), c.starter = player, c.ped = ped, c.seed = mix((uint32_t)now, h ^ 0x51DEu), c.phase = 1, c.askedAt = now;
    c.cid = challengeId(player, c.owner, ped);
    g_rules.setBusy(ped, true, now);
    ChallengeMsg m = chalMsg(c, hAnswer);
    m.value = 1;
    g_chal[c.cid] = c;
    sendChal(const_cast<Snapshot &>(s), m, kEmoteRepeats);
}

// the emote key: a crew invite first, then a challenge, then a tag-in (false: none of them: the key does its usual)
bool promptKey(Snapshot &s, int64_t now)
{
    if (joinInvite(s, now))
        return true;
    if (g_promptPed && now < g_promptUntil && pedLive(g_promptPed))
    {
        const uint32_t h = g_promptPed;
        g_promptPed = 0, g_faceHandle = 0;
        clearPrompt();
        askChallenge(s, h, now);
        return true;
    }
    if (g_tagCid && now < g_promptUntil)
    {
        auto it = g_chal.find(g_tagCid);
        g_tagCid = 0;
        clearPrompt();
        if (it == g_chal.end())
            return true;
        const Challenge &c = it->second;
        const int64_t b = beatAt(c.beat0, now);
        int next = 0;
        while (next < kChallengeRounds && b >= roundStartBeat(next) + challengeLen(next))
            ++next;
        if (next >= kChallengeRounds)
            return true;
        if (!g_dance.on)
            startDance(s, now);
        ChallengeMsg m = chalMsg(c, hTagIn);
        m.round = (uint8_t)next, m.value = (uint8_t)ownerId(s);
        sendChal(s, m, kEmoteRepeats);
        return true;
    }
    return false;
}

// a stick press of this game's dancer (sa_emotes_dance.inc): the challenges it dances in judge it
void notePress(int move, int64_t t)
{
    for (auto &c : g_chal)
        if (c.second.phase == 2 && c.second.presses.size() < 64)
            c.second.presses.push_back({move, t});
}

void ringPeople(Snapshot &s, const Challenge &c, int64_t now)
{
    // the people of this game's around the dancer stand in a ring (each game for its own; the side from the seed)
    float p[3];
    const int dancer = c.dancerOf[0];
    if (!playerPos(s, dancer, p))
        return;
    std::vector<PedView> peds;
    ownPeds(p[0], p[1], peds, 8.0f);
    int n = 0;
    for (const PedView &v : peds)
    {
        if (n >= g_cfg.crowdMax() || v.kind == kOther || v.kind == kCop || g_rules.busy(v.id) || (c.owner == ownerId(s) && v.id == c.ped))
            continue;
        react(s, v.handle, rRing, dancer, (uint8_t)(mix(c.seed, pedKey(ownerId(s), v.id)) % 8u));
        ++n;
    }
    (void)now;
}

void verdictCrowd(Snapshot &s, const Challenge &c, bool won, int dancer)
{
    for (auto &m : g_managed)
        if (m.second.own && m.second.reaction == rRing && m.second.player == c.dancerOf[0])
            react(s, m.first, won ? rGather : rLaugh, dancer, (uint8_t)(mix(c.seed, m.second.id) % 8u));
}

void onChallenge(Snapshot &s, int from, const ChallengeMsg &m, int64_t at)
{
    const int me = ownerId(s);
    const int64_t now = msNow();
    const uint32_t cid = challengeId(m.dancer, m.owner, m.ped);
    (void)from;
    switch (m.kind)
    {
    case hAsk:
    {
        if (m.owner != me)
            return;
        const uint32_t h = ownHandle(m.ped);
        const uint32_t e = pedEntity(h);
        ChallengeMsg a = m;
        a.kind = hAnswer, a.seed = mix(m.seed, 0xC0FFEEu ^ m.ped);
        bool ok = e && healthOf(e) > 0.0f && !inVehicle(e) && !g_rules.busy(m.ped) && !inWar(h);
        if (ok)
        {
            const Kind k = kindOfEnt(e);
            ok = Rules::accepts(k, k == kGang ? (int)sa_guest::rd32(e + kPedType) : -1, m.seed, m.ped);
        }
        a.value = ok ? 1 : 0;
        if (ok)
            g_rules.setBusy(m.ped, true, now);
        else if (h)
            react(s, h, rRefuse, m.dancer, 0);
        sendChal(s, a, kEmoteRepeats);
        return;
    }
    case hAnswer:
    {
        Challenge &c = g_chal[cid];
        c.cid = cid, c.owner = m.owner, c.starter = m.dancer, c.ped = m.ped, c.seed = m.seed;
        if (!m.value)
        {
            if (m.dancer == me)
                trainer::showToast("They turned you down.");
            ++g_chalRefused;
            g_chal.erase(cid);
            return;
        }
        if (c.phase < 1)
            c.phase = 1, c.askedAt = now;
        if (m.dancer == me && c.phase == 1)
        {
            if (!g_dance.on)
            {
                g_chal.erase(cid);
                return;
            }
            const uint32_t h = personHandle(s, m.owner, m.ped);
            if (h && m.owner != me)
            {
                // a rival who stepped up by himself (or an accepted challenge): say so
            }
            const int64_t beat0 = nextBeatMs(g_dancers[me].anchor, now + 300);
            ChallengeMsg st = m;
            st.kind = hStart, st.sinceStart = (uint32_t)(int32_t)(now - beat0);
            sendChal(s, st, kEmoteRepeats);
        }
        return;
    }
    case hStart:
    {
        Challenge &c = g_chal[cid];
        if (c.phase == 2 || c.phase == 3)
            return;
        c.cid = cid, c.owner = m.owner, c.starter = m.dancer, c.ped = m.ped, c.seed = m.seed, c.phase = 2;
        c.beat0 = at - (int64_t)(int32_t)m.sinceStart;
        for (int r = 0; r < kChallengeRounds; ++r)
            c.dancerOf[r] = m.dancer, c.score[r] = 0, c.scored[r] = false;
        c.playedBeat = -100, c.judged = -1, c.presses.clear();
        ++g_chalStarted;
        if (m.owner == me)
            g_rules.setBusy(m.ped, true, now);
        if (const uint32_t h = personHandle(s, m.owner, m.ped))
        {
            g_managed.erase(h);
            float a[3], b[3];
            if (pedPos(pedEntity(h), a) && playerPos(s, m.dancer, b))
                faceTo(h, a[0], a[1], b[0], b[1]);
            sayLine(h, say::kDanceLow, say::kEyeingPlayer, 200);
        }
        ringPeople(s, c, now);
        if (m.dancer == me)
            trainer::showToast("Dance challenge! Watch their moves, then copy them with the stick, on the beat.", 4.0f);
        return;
    }
    case hTagIn:
    {
        auto it = g_chal.find(cid);
        if (it == g_chal.end() || m.round >= kChallengeRounds || m.value >= kMaxPlayers)
            return;
        for (int r = m.round; r < kChallengeRounds; ++r)
            it->second.dancerOf[r] = m.value;
        if (m.value == me)
            trainer::showToast(sa_str::fmt<48>("You tagged in: round %d is yours", m.round + 1));
        else if (it->second.dancerOf[0] == me || from == me)
            trainer::showToast(sa_str::fmt<48>("Player %d tags in", m.value + 1));
        return;
    }
    case hScore:
    {
        auto it = g_chal.find(cid);
        if (it == g_chal.end() || m.round >= kChallengeRounds)
            return;
        it->second.score[m.round] = m.value, it->second.scored[m.round] = true;
        g_lastScore = m.value;
        return;
    }
    case hResult:
    {
        auto it = g_chal.find(cid);
        if (it == g_chal.end())
            return;
        Challenge &c = it->second;
        c.phase = 3;
        int last = c.dancerOf[kChallengeRounds - 1];
        if (m.value <= 1)
            verdictCrowd(s, c, m.value == 1, last);
        ++g_chalResults;
        g_chalWins += m.value == 1;
        if (m.owner == me)
        {
            const uint32_t h = ownHandle(m.ped);
            if (h && m.value == 1)
                react(s, h, fansOf(last, true) < kMaxFans ? rFan : rAngry, last, (uint8_t)(m.ped % 8u));
            else if (h && m.value == 0)
                react(s, h, rGloat, last, 0), g_rules.setBusy(m.ped, false, now);
            else
                g_rules.setBusy(m.ped, false, now);
        }
        for (int r = 0; r < kChallengeRounds; ++r)
            if (c.dancerOf[r] == me)
            {
                clearHud();
                break;
            }
        g_chal.erase(it);
        return;
    }
    default:
        return;
    }
}

void forfeitChallenges(Snapshot &s, int64_t now)
{
    const int me = ownerId(s);
    for (auto &kv : g_chal)
    {
        Challenge &c = kv.second;
        if (c.phase != 2 || c.forfeit)
            continue;
        const int64_t b = beatAt(c.beat0, now);
        bool mine = false;
        for (int r = 0; r < kChallengeRounds; ++r)
            if (c.dancerOf[r] == me && !c.scored[r] && r > c.judged && b < roundStartBeat(r) + roundBeats(r))
                mine = true;
        if (!mine)
            continue;
        c.forfeit = true;
        for (int r = std::max(0, c.judged + 1); r < kChallengeRounds; ++r)
            if (c.dancerOf[r] == me)
            {
                ChallengeMsg m = chalMsg(c, hScore);
                m.round = (uint8_t)r, m.value = 0;
                sendChal(s, m, kEmoteRepeats);
            }
        c.judged = kChallengeRounds;
        trainer::showToast("You walked off the dance challenge.");
    }
}

void endChallenges(Snapshot &s, int64_t now)
{
    for (auto &kv : g_chal)
        if (kv.second.owner == ownerId(s))
            g_rules.setBusy(kv.second.ped, false, now);
    if (!g_chal.empty())
        clearHud();
    g_chal.clear();
    g_promptPed = g_tagCid = g_faceHandle = 0;
}

void challengeFrame(Snapshot &s, int64_t now)
{
    const int me = ownerId(s);
    // the prompt: dancing, facing someone for a moment
    bool inOne = false;
    for (const auto &kv : g_chal)
        for (int r = 0; r < kChallengeRounds; ++r)
            inOne |= kv.second.dancerOf[r] == me || kv.second.starter == me;
    if (g_dance.on && g_cfg.challenges && !inOne && !myCrew(s))
    {
        const uint32_t f = facedPed(kRangeChallenge);
        if (f != g_faceHandle)
            g_faceHandle = f, g_faceSince = now;
        if (f && now - g_faceSince >= kChallengeFaceMs && !g_invite.id)
        {
            g_promptPed = f;
            setPrompt(sa_str::fmt<64>("%s: challenge them to a dance", platform::keyName(g_menuKey.load())), now + 700);
        }
        else if (g_promptPed && !f)
            g_promptPed = 0, clearPrompt();
    }
    else if (g_promptPed)
        g_promptPed = 0, g_faceHandle = 0;

    g_tagCid = 0;
    for (auto it = g_chal.begin(); it != g_chal.end();)
    {
        Challenge &c = it->second;
        const uint32_t cid = it->first;
        ++it;
        if (c.phase == 1)
        {
            if (now - c.askedAt > 4000)
            {
                if (c.starter == me)
                    trainer::showToast("No answer.");
                if (c.owner == me)
                    g_rules.setBusy(c.ped, false, now);
                g_chal.erase(cid);
            }
            continue;
        }
        if (c.phase != 2)
            continue;
        const int64_t b = beatAt(c.beat0, now);
        if (b > challengeBeats() + 16)
        {
            if (c.owner == me)
                g_rules.setBusy(c.ped, false, now);
            for (int r = 0; r < kChallengeRounds; ++r)
                if (c.dancerOf[r] == me)
                    clearHud();
            g_chal.erase(cid);
            continue;
        }
        // the person's moves, on the beat, on the person here (this game's own or its copy)
        const uint32_t ph = personHandle(s, c.owner, c.ped);
        int round = -1;
        for (int r = 0; r < kChallengeRounds; ++r)
            if (b >= roundStartBeat(r) && b < roundStartBeat(r) + roundBeats(r))
                round = r;
        if (ph && b != c.playedBeat && b >= 0)
        {
            if (round >= 0)
            {
                const int i = (int)(b - roundStartBeat(round)), n = challengeLen(round);
                if (i < n)
                {
                    dropJobsOf(ph);
                    playAnim(ph, moveAnim(challengeMove(c.seed, round, i), 0), false, 2 * kBeatMs);
                }
                else if (i == n)
                    playAnim(ph, kGrooves[c.ped % kGrooveCount], true, 60000); // the CJ's turn: he grooves
            }
            else if (b == 0)
                playAnim(ph, kGrooves[c.ped % kGrooveCount], true, 60000);
            c.playedBeat = b;
        }
        // the dancer here: the moves on the HUD, and the judging of their copies
        if (round >= 0 && c.dancerOf[round] == me && b != c.hudBeat)
        {
            c.hudBeat = b;
            const int i = (int)(b - roundStartBeat(round)), n = challengeLen(round);
            std::string them, you;
            for (int k = 0; k < n; ++k)
                them += std::string(k <= i ? moveArrow(challengeMove(c.seed, round, k)) : ".") + " ";
            for (int k = 0; k < n; ++k)
                you += std::string(k < i - n ? "+" : k == i - n ? "!" : ".") + " ";
            int total = 0;
            for (int r = 0; r < kChallengeRounds; ++r)
                total += c.scored[r] ? c.score[r] : 0;
            showHud(sa_str::fmt<256>("Dance challenge, round %d of %d %s\nThem: %s\nYou:  %s\nScore %d of %d (win at %d)", round + 1, kChallengeRounds,
                                     b % 2 ? "*" : "o", them.c_str(), i >= n ? you.c_str() : "watch...", total, challengeTotal(), (challengeTotal() * 6 + 9) / 10),
                    2 * kBeatMs);
        }
        // a round over: its dancer's game scores it
        for (int r = 0; r < kChallengeRounds; ++r)
        {
            const int n = challengeLen(r), end = roundStartBeat(r) + 2 * n;
            if (r <= c.judged || c.dancerOf[r] != me || b < end)
                continue;
            int score = 0;
            const int t = g_testCopy.load();
            if (t >= 0)
                score = t ? n : 0;
            else
            {
                std::vector<bool> used(c.presses.size(), false);
                for (int k = 0; k < n; ++k)
                {
                    const int64_t tb = c.beat0 + (int64_t)(roundStartBeat(r) + n + k) * kBeatMs;
                    const int want = challengeMove(c.seed, r, k);
                    for (size_t q = 0; q < c.presses.size(); ++q)
                        if (!used[q] && c.presses[q].first == want && std::llabs(c.presses[q].second - tb) <= kHitWindowMs)
                        {
                            used[q] = true, ++score;
                            break;
                        }
                }
            }
            c.judged = r, c.presses.clear();
            ChallengeMsg m = chalMsg(c, hScore);
            m.round = (uint8_t)r, m.value = (uint8_t)score;
            trainer::showToast(sa_str::fmt<48>("Round %d: %d of %d", r + 1, score, n), 2.0f);
            sendChal(s, m, kEmoteRepeats);
        }
        // the dancer here walked off
        if (round >= 0 && c.dancerOf[round] == me && !g_dance.on && !c.forfeit)
            forfeitChallenges(s, now);
        // a tag-in: another CJ within 3 m of the dancer, before the next round's copying starts
        if (round >= 0 && c.dancerOf[round] != me && g_cfg.challenges)
        {
            float mp[3], dp[3];
            const int dn = c.dancerOf[round];
            const bool between = b >= roundStartBeat(round) + 2 * challengeLen(round) || b < roundStartBeat(round) + challengeLen(round);
            if (between && pedPos(myCj(), mp) && playerPos(s, dn, dp) && dist2(mp[0], mp[1], dp[0], dp[1]) <= 9.0f && !g_invite.id)
            {
                g_tagCid = cid;
                setPrompt(sa_str::fmt<64>("%s: tag in for the next round", platform::keyName(g_menuKey.load())), now + 700);
            }
        }
        // the owner's verdict: every round scored (or the time is up)
        if (c.owner == me && !c.resultSent)
        {
            bool all = true;
            int total = 0;
            for (int r = 0; r < kChallengeRounds; ++r)
                all &= c.scored[r], total += c.score[r];
            const bool gone = !ph || healthOf(pedEntity(ph)) <= 0.0f;
            if (all || gone || b > challengeBeats() + 8)
            {
                c.resultSent = true;
                ChallengeMsg m = chalMsg(c, hResult);
                m.value = gone ? 2 : challengeWon(total) ? 1 : 0;
                sendChal(s, m, kEmoteRepeats);
            }
        }
    }
}

std::string challengeStatus()
{
    std::string out;
    for (const auto &kv : g_chal)
    {
        const Challenge &c = kv.second;
        out += sa_str::fmt<96>(" challenge=%08x:%d:%d:%04x:%d:%d,%d,%d:%d%d%d", kv.first, c.owner, c.starter, c.ped, c.phase, c.score[0], c.score[1], c.score[2],
                               c.scored[0], c.scored[1], c.scored[2]);
    }
    out += sa_str::fmt<128>(" chal_asked=%u chal_started=%u chal_results=%u chal_wins=%u chal_refused=%u last_score=%d", g_chalAsked, g_chalStarted, g_chalResults,
                            g_chalWins, g_chalRefused, g_lastScore);
    return out;
}

// [sa] Emotes: the freestyle dance and its beat. Included by sa_emotes.cpp inside its anonymous namespace (it uses the parts
// above the include: jobs, peds, animations, reactions, the HUD).
//
// Dance starts a loop; while dancing, the move stick picks the move (released: the groove; up, down, left, right: the four
// steps of the game's dance minigame) and the emote key claps. Every change falls on the next beat. The first CJ to dance sets
// the beat (an anchor and kBeatMs); a CJ who starts dancing within kRangeBeatLock of a dancer takes that dancer's anchor, so a
// group changes moves together. The dancer's own game sends the dance (start, each move change, a heartbeat every second,
// stop) with how far into the beat it is; every game plays the moves on its version of that CJ on the beat. Sprint, jump,
// aim, attack, entering a car or getting hurt ends it.

struct Dancer
{
    bool on = false;
    int64_t anchor = 0; // this game's ms of the dancer's beat 0
    int move = mGroove;
    uint32_t danceNo = 0; // the dancer's count: the people pick their reaction once per dance
    int64_t heardAt = 0;
    int crewLead = -1;    // the leader of the Crew line this dancer leads (-1: none)
    // what this game played on the dancer's ped
    int playedMove = -1;
    int64_t playedBeat = -100;
};
Dancer g_dancers[kMaxPlayers];
struct MyDance
{
    bool clapNext = false;
    int lastStick = mGroove;
    int64_t lastBeat = -100, sentAt = 0, heatAt = 0;
    uint32_t count = 0;
} g_myDance;
std::atomic<int> g_testStick{-1}, g_testStop{0}, g_testKey{0};
uint32_t g_moveChanges = 0;

void noteStick(int move, int64_t t); // sa_emotes_challenge.inc: a dance challenge judges this game's stick
void tightCheck(const Snapshot &s, int move, int64_t t); // sa_emotes_crew.inc: a Crew line member on the leader's move

// this game's CJ's dance (an alias that reads like the rest of the file)
struct MyDanceView
{
    bool on = false;
} g_dance;

bool dancing(const Snapshot &s, int player)
{
    (void)s;
    return player >= 0 && player < kMaxPlayers && g_dancers[player].on;
}
int dancersNear(const Snapshot &s, int who, const float (&p)[3])
{
    int n = 0;
    for (int i = 0; i < kMaxPlayers; ++i)
    {
        float q[3];
        if (g_dancers[i].on && (i == who || (playerPos(s, i, q) && dist2(q[0], q[1], p[0], p[1]) <= kRangeCrowd * kRangeCrowd)))
            ++n;
    }
    return std::max(n, 1);
}

void sendDance(const Snapshot &s, int64_t now, int times)
{
    const Dancer &d = g_dancers[ownerId(s)];
    DanceMsg m{};
    m.sub = kSubDance, m.on = d.on ? 1 : 0, m.move = (uint8_t)d.move, m.crewLead = (uint8_t)(d.crewLead + 1);
    m.sinceAnchor = (uint32_t)d.anchor, m.danceNo = d.danceNo; // the anchor's low bits: netTick makes it "ms since" as it sends
    (void)now;
    sendBody(s, bytes(m), times);
    g_myDance.sentAt = now;
}

// the people on this game react to a new dance of `who` (each game for its own people; the seed is the same everywhere)
void danceEvent(const Snapshot &s, int who, int64_t now)
{
    float p[3];
    if (!playerPos(s, who, p))
        return;
    Event ev;
    ev.player = who, ev.emote = kDance, ev.inCar = false, ev.x = p[0], ev.y = p[1], ev.z = p[2];
    const uint32_t e = pedEntity(playerPed(s, who));
    ev.heading = e ? pedHeading(e) : 0.0f;
    ev.seed = mix((uint32_t)who * 7919u + 1u, g_dancers[who].danceNo), ev.ms = now;
    decideAndApply(s, ev, dancersNear(s, who, p));
}

// Start dancing (this game's CJ). `anchor` >= 0: that beat (a Crew line's leader starts on the crew's beat).
void startDance(Snapshot &s, int64_t now, int64_t anchor = -1, int crewLead = -1)
{
    if (!g_cfg.dance)
    {
        trainer::showToast("Dancing is off in the host's settings.");
        return;
    }
    const int me = ownerId(s);
    Dancer &d = g_dancers[me];
    float p[3];
    if (d.on || !pedPos(myCj(), p))
        return;
    if (anchor < 0)
    {
        // join the beat of the nearest dancer within kRangeBeatLock
        anchor = now;
        float best = kRangeBeatLock * kRangeBeatLock;
        for (int i = 0; i < kMaxPlayers; ++i)
        {
            float q[3];
            if (i != me && g_dancers[i].on && playerPos(s, i, q) && dist2(q[0], q[1], p[0], p[1]) <= best)
                best = dist2(q[0], q[1], p[0], p[1]), anchor = g_dancers[i].anchor;
        }
    }
    d = Dancer{};
    d.on = true, d.anchor = anchor, d.move = mGroove, d.danceNo = ++g_myDance.count, d.heardAt = now, d.crewLead = crewLead;
    g_dance.on = true;
    g_myDance.clapNext = false, g_myDance.lastStick = mGroove, g_myDance.lastBeat = -100;
    ++g_fired;
    wantBlock("DANCING", now);
    sendDance(s, now, kEmoteRepeats);
    danceEvent(s, me, now);
    trainer::showToast("Dancing: the move stick picks the moves, G claps. Face someone to challenge them. Sprint or jump to stop.", 3.0f);
}

void stopDance(Snapshot &s, int64_t now, bool quiet)
{
    const int me = ownerId(s);
    Dancer &d = g_dancers[me];
    if (!d.on)
        return;
    d.on = false, d.crewLead = -1;
    g_dance.on = false;
    if (const uint32_t h = pedHandle(myCj()))
        dropJobsOf(h), clearTasks(h);
    sendDance(s, now, kEmoteRepeats);
    releaseDanceCrowd(me);
    if (!quiet)
        trainer::showToast("Stopped dancing");
}
void clap(int64_t) { g_myDance.clapNext = true; }

// a dance message from another game
void onDance(Snapshot &s, int from, const DanceMsg &m, int64_t at)
{
    if (from == ownerId(s) || from < 0 || from >= kMaxPlayers)
        return;
    Dancer &x = g_dancers[from];
    const bool was = x.on;
    x.heardAt = msNow();
    if (!m.on)
    {
        if (was)
        {
            x.on = false;
            if (const uint32_t ph = playerPed(s, from))
                dropJobsOf(ph), clearTasks(ph);
            releaseDanceCrowd(from);
        }
        return;
    }
    // each copy of the body arrives a little late, never early: the earliest anchor heard for this dance is the closest
    const int64_t anchor = at - (int64_t)(int32_t)m.sinceAnchor; // negative: a beat that starts soon (a Crew line's)
    const bool fresh = !was || m.danceNo != x.danceNo;
    x.on = true, x.move = m.move < mMoveCount ? m.move : mGroove, x.crewLead = (int)m.crewLead - 1;
    if (fresh || anchor < x.anchor)
        x.anchor = anchor;
    if (fresh)
    {
        x.danceNo = m.danceNo, x.playedMove = -1, x.playedBeat = -100;
        danceEvent(s, from, msNow());
    }
}

// the move `src` dances now, on the beat, on `ped`; `st` remembers what was played there (a step again every two beats
// while held; the groove loops). Not loaded yet: it begins on the first beat after that
void playBeat(uint32_t ped, int who, const Dancer &src, int &playedMove, int64_t &playedBeat, int64_t now)
{
    const int64_t b = beatAt(src.anchor, now);
    if (b == playedBeat || !ped)
        return;
    const bool step = src.move != mGroove;
    if (src.move == playedMove && !(step && b - playedBeat >= 2))
        return;
    const Anim a = moveAnim(src.move, who);
    if (!blockReady(a.block))
        return;
    dropJobsOf(ped);
    playAnim(ped, a, !step, step ? 2 * kBeatMs : kUntilCleared);
    playedMove = src.move, playedBeat = b;
}

void danceFrame(Snapshot &s, int64_t now)
{
    const int me = ownerId(s);
    Dancer &d = g_dancers[me];
    g_dance.on = d.on;
    if (g_testStop.load() && d.on)
        g_testStop.store(0), stopDance(s, now, false);
    if (d.on)
    {
        const uint32_t cj = myCj();
        const bool buttons = padWord(kPadCross) || padWord(kPadSquare) || padWord(kPadR1) || padWord(kPadCircle) || padWord(kPadTriangle);
        if (inVehicle(cj) || g_hit || buttons || healthOf(cj) <= 0.0f || !g_cfg.dance || onMission())
        {
            g_lastLeave = !g_cfg.dance ? "setting" : leaveWhy(inVehicle(cj), g_hit, healthOf(cj) <= 0.0f, onMission());
            if (buttons && !g_hit && !inVehicle(cj))
                g_lastLeave = padWord(kPadCross) ? "cross" : padWord(kPadSquare) ? "square" : padWord(kPadR1) ? "r1" : padWord(kPadCircle) ? "circle" : "triangle";
            stopDance(s, now, false);
        }
    }
    if (d.on)
    {
        const int t = g_testStick.load();
        const int want = t >= 0 ? t : stickMove(padWord(kPadLeftX), padWord(kPadLeftY));
        if (want != g_myDance.lastStick)
        {
            noteStick(want, now);
            if (want != mGroove)
                tightCheck(s, want, now);
            g_myDance.lastStick = want;
        }
        const int64_t b = beatAt(d.anchor, now);
        if (b != g_myDance.lastBeat)
        {
            g_myDance.lastBeat = b;
            const int m = g_myDance.clapNext ? mClap : want;
            g_myDance.clapNext = false;
            if (m != d.move)
            {
                d.move = m, ++g_moveChanges;
                sendDance(s, now, 2);
            }
        }
        if (now - g_myDance.sentAt >= 1000)
            sendDance(s, now, 1); // the heartbeat (a late joiner, a lost change)
    }
    // every dancer here (this game's CJ, the puppets): the move on the beat
    for (int i = 0; i < kMaxPlayers; ++i)
    {
        Dancer &x = g_dancers[i];
        if (!x.on)
            continue;
        if (i != me && (now - x.heardAt > 3000 || !playerHere(s, i)))
        {
            x.on = false; // its dance messages stopped
            if (const uint32_t ph = playerPed(s, i))
                clearTasks(ph);
            releaseDanceCrowd(i);
            continue;
        }
        if (playerInCar(s, i))
            continue;
        wantBlock("DANCING", now); // also keeps it loaded through a long dance
        keepLook(i, 300, 300);
        playBeat(playerPed(s, i), i, x, x.playedMove, x.playedBeat, now);
    }
    // dancing in a rival gang group's face: this game's people count it (once a second, for every dancer)
    if (now >= g_myDance.heatAt)
    {
        g_myDance.heatAt = now + 1000;
        for (int i = 0; i < kMaxPlayers; ++i)
        {
            float p[3];
            if (!g_dancers[i].on || !playerPos(s, i, p))
                continue;
            Event ev;
            ev.player = i, ev.emote = kDance, ev.x = p[0], ev.y = p[1], ev.z = p[2], ev.ms = now;
            const uint32_t e = pedEntity(playerPed(s, i));
            ev.heading = e ? pedHeading(e) : 0.0f;
            ev.seed = mix((uint32_t)now / 1000u, (uint32_t)i);
            std::vector<PedView> peds;
            ownPeds(p[0], p[1], peds, kRangeGroupFront + kRangeGroupSpread);
            std::vector<Decision> ds;
            Calls calls;
            g_rules.danceFace(ev, peds, ds, calls);
            applyDecisions(s, peds, ds);
            handleCalls(s, calls, ev, now);
        }
    }
}

std::string danceStatus()
{
    std::string out;
    for (int i = 0; i < kMaxPlayers; ++i)
        if (g_dancers[i].on)
            out += sa_str::fmt<80>(" dancer=%d:%d:%lld:%u", i, g_dancers[i].move, (long long)g_dancers[i].anchor, g_dancers[i].danceNo);
    out += sa_str::fmt<64>(" moves=%u left=%s", g_moveChanges, g_lastLeave);
    return out;
}

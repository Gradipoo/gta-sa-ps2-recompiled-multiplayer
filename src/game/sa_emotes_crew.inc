// [sa] Emotes: crew emotes (two or more CJs). Included by sa_emotes.cpp inside its anonymous namespace, after the dance.
//
// Invite, join, lock: the starter picks a crew emote and waves the others over; CJs in range get "press G to join" for
// kCrewInviteMs (a pair: only the CJ the starter faces). Then the starter's game sends Start: the roster in slot order, its
// spot and heading, and "in kCrewStartDelayMs". Each game moves only its own CJ to its slot (a snap when close, a short walk
// otherwise) and every game plays every member's part on its version of them (this game's CJ, the puppets) at the same
// moment. Raise 'em up: a huddle, arms up (a gun goes up with the hands), then all step forward. Crew line: a V behind the
// leader, everyone on the leader's dance moves (the leader's stick) for kCrewLineBeats. Hype buddies: shoulder to shoulder,
// bobbing. Handshake: the game's gang handshake, each CJ his half. Leaving (the stick, sprint, jump, aim, attack, a car, a hit,
// walking off the slot) ends a pair at once, with the one left hanging; a crew goes on with two or more, and if the leader
// leaves the lowest player id still in takes over.

struct Crew
{
    uint32_t id = 0;
    int emote = 0, starter = -1, leader = -1;
    int phase = 0; // 1 inviting (only on the starter's game), 2 running
    std::vector<int> roster; // slot order
    float x = 0, y = 0, z = 0, heading = 0; // the starter's spot; heading in the game's degrees
    bool armed = false;
    int64_t inviteUntil = 0, startAt = 0, endAt = 0, heardAt = 0, stateAt = 0;
    bool played = false, checked = false, mine = false, arrived = false; // arrived: this game's CJ has stood on its slot once
    float nearest = 99.0f;  // this game's CJ: the closest to its slot so far ...
    int64_t closerAt = 0;   // ... and when it last got closer (a CJ still closing in has not walked off)
    int playedMove[kCrewMax];
    int64_t playedBeat[kCrewMax];
};
std::map<uint32_t, Crew> g_crews;
struct Invite
{
    uint32_t id = 0;
    int emote = 0, starter = -1;
    int64_t until = 0;
} g_invite;
uint32_t g_crewCount = 0, g_crewStarts = 0, g_crewJoins = 0, g_crewLeaves = 0, g_hanging = 0, g_tights = 0;
int g_myWeapon = 0;
int64_t g_tightAt = 0;

int crewMs(int emote)
{
    switch (emote)
    {
    case kRaise: return 6000;
    case kCrewLine: return kCrewLineBeats * kBeatMs;
    case kHype: return 6000;
    case kHandshake: return 3200;
    default: return 3000;
    }
}
int slotOf(const Crew &c, int player)
{
    for (size_t i = 0; i < c.roster.size(); ++i)
        if (c.roster[i] == player)
            return (int)i;
    return -1;
}
// the crew this game's CJ is in (0: none)
uint32_t myCrew(const Snapshot &s)
{
    for (const auto &c : g_crews)
        if (slotOf(c.second, ownerId(s)) >= 0)
            return c.first;
    return 0;
}
// where slot `i` stands, and the heading it faces (degrees)
void slotSpot(const Crew &c, int i, float &x, float &y, float &deg)
{
    const Slot sl = crewSlot(c.emote, i, (int)c.roster.size());
    const float h = c.heading * 0.0174533f, fx = -std::sin(h), fy = std::cos(h), rx = std::cos(h), ry = std::sin(h);
    x = c.x + rx * sl.right + fx * sl.forward, y = c.y + ry * sl.right + fy * sl.forward;
    deg = c.heading + sl.turn;
    if (c.emote == kRaise && i > 0) // the huddle faces its middle
    {
        const float mx = c.x + fx * 1.2f, my = c.y + fy * 1.2f;
        deg = std::atan2(-(mx - x), my - y) * 57.29578f;
    }
    while (deg < 0)
        deg += 360.0f;
    while (deg >= 360.0f)
        deg -= 360.0f;
}

CrewMsg crewMsg(const Crew &c, CrewKind kind)
{
    CrewMsg m{};
    m.sub = kSubCrew, m.kind = kind, m.emote = (uint8_t)c.emote, m.starter = (uint8_t)c.starter, m.crewId = c.id;
    m.count = (uint8_t)c.roster.size(), m.leader = (uint8_t)(c.leader < 0 ? 255 : c.leader), m.armed = c.armed ? 1 : 0;
    std::memset(m.roster, 255, sizeof m.roster);
    for (size_t i = 0; i < c.roster.size() && i < (size_t)kCrewMax; ++i)
        m.roster[i] = (uint8_t)c.roster[i];
    m.delayMs = kCrewStartDelayMs;
    m.x = c.x, m.y = c.y, m.z = c.z, m.heading = c.heading;
    return m;
}
void onCrew(Snapshot &s, int from, const CrewMsg &m, int64_t at);
// to every game, this one included
void sendCrew(Snapshot &s, const CrewMsg &m, int times)
{
    sendBody(s, bytes(m), times);
    onCrew(s, ownerId(s), m, msNow());
}

void startCrew(Snapshot &s, int e, int64_t now)
{
    const int me = ownerId(s);
    const uint32_t cj = myCj(), h = pedHandle(cj);
    float p[3];
    if (!h || !pedPos(cj, p))
        return;
    if (!g_cfg.crew)
        return trainer::showToast("Crew emotes are off in the host's settings.");
    if (inVehicle(cj))
        return trainer::showToast(std::string(crewName(e)) + " needs you on foot.");
    if (onMission())
        return trainer::showToast("Not during a mission.");
    if (myCrew(s))
        return trainer::showToast("You are already in a crew emote.");
    const CrewSpec sp = crewSpec(e);
    const float head = pedHeading(cj);
    int near = 0;
    for (int i = 0; i < kMaxPlayers; ++i)
    {
        float q[3];
        if (i == me || !playerHere(s, i) || playerInCar(s, i) || !playerPos(s, i, q))
            continue;
        if (sp.pair ? inFront(p[0], p[1], head, q[0], q[1], sp.range + 0.5f, 50.0f) : dist2(q[0], q[1], p[0], p[1]) <= sp.range * sp.range)
            ++near;
    }
    if (!near)
        return trainer::showToast(sa_str::fmt<96>(sp.pair ? "Face another player within %.1f m to %s." : "Nobody within %.0f m to %s with.", sp.range, crewName(e)));
    if (g_dance.on)
        stopDance(s, now, true);
    Crew c;
    c.id = (uint32_t)me << 24 | (++g_crewCount & 0xFFFFFFu);
    c.emote = e, c.starter = me, c.leader = me, c.phase = 1, c.roster = {me}, c.mine = true;
    c.x = p[0], c.y = p[1], c.z = p[2], c.heading = headingDeg(head), c.inviteUntil = now + kCrewInviteMs, c.heardAt = now;
    // a gun out? (Raise 'em up with guns is a group emote at a rival gang, and scares people)
    g_myWeapon = 0;
    job(kOpCurrentWeapon, {Arg::integer((int32_t)h), Arg::out()}, h, [](const script::Result &r) {
        if (r.ok && !r.out.empty())
            g_myWeapon = r.out[0].asInt();
    });
    g_crews[c.id] = c;
    sendBody(s, bytes(crewMsg(c, cInvite)), kEmoteRepeats);
    playOnce(h, kBeckon);
    sayLine(h, say::kHiMale, -1, 200);
    trainer::showToast(sa_str::fmt<96>("%s: waiting for your crew to join (5 s)", crewName(e)), 3.0f);
}

void crewSendStart(Snapshot &s, Crew &c, int64_t now)
{
    c.armed = g_myWeapon >= 22 && g_myWeapon <= 38; // a gun (not a fist, a melee weapon, a camera)
    ++g_crewStarts;
    sendCrew(s, crewMsg(c, cStart), kEmoteRepeats);
    (void)now;
}

// join the crew emote this game's CJ was invited to (the emote key at the prompt)
bool joinInvite(Snapshot &s, int64_t now)
{
    if (!g_invite.id || now > g_invite.until)
        return false;
    CrewMsg m{};
    m.sub = kSubCrew, m.kind = cJoin, m.emote = (uint8_t)g_invite.emote, m.starter = (uint8_t)g_invite.starter, m.crewId = g_invite.id;
    sendBody(s, bytes(m), kEmoteRepeats);
    ++g_crewJoins;
    trainer::showToast(sa_str::fmt<64>("Joining: %s", crewName(g_invite.emote)));
    g_invite = Invite{};
    clearPrompt();
    return true;
}

// this game's CJ to its slot (the others' games move theirs)
// this game's CJ jogging to their slot: until when, and the crew whose part waits for the arrival
int64_t g_walkUntil = 0;
uint32_t g_partLate = 0;

void placeMe(const Snapshot &s, const Crew &c, int slot)
{
    g_walkUntil = 0;
    const uint32_t cj = myCj(), h = pedHandle(cj);
    float p[3], x, y, deg;
    if (!h || !pedPos(cj, p) || slot <= 0)
        return;
    slotSpot(c, slot, x, y, deg);
    const float d = std::sqrt(dist2(p[0], p[1], x, y));
    // a short way: a shuffle into place; further: a jog there, and the part starts on arrival
    if (d <= 3.0f)
        job(kOpSetCoords, {Arg::integer((int32_t)h), Arg::real(x), Arg::real(y), Arg::real(p[2] - 1.0f)}, h);
    else
    {
        const int ms = (int)(d * 300.0f) + 800;
        g_walkUntil = msNow() + ms, g_partLate = c.id;
        job(kOpGoStraight, {Arg::integer((int32_t)h), Arg::real(x), Arg::real(y), Arg::real(p[2]), Arg::integer(6), Arg::integer(ms + 1000)}, h);
    }
    if (d <= 3.0f)
        job(kOpSetHeading, {Arg::integer((int32_t)h), Arg::real(deg)}, h);
    (void)s;
}

// the animations a crew emote needs, asked for before it starts
const char *crewBlock(int e) { return e == kRaise ? "RIOT" : e == kCrewLine ? "DANCING" : e == kHype ? "LOWRIDER" : "GANGS"; }

// a member's part, on their ped here
void playPart(const Snapshot &s, const Crew &c, int slot, uint32_t ped, bool mine)
{
    static const Anim chant = {"riot_chant", "RIOT"}, punches = {"riot_punches", "RIOT"}, rap = {"RAP_B_Loop", "LOWRIDER"};
    static const Anim shakeA = {"hndshkca", "GANGS"}, shakeB = {"hndshkcb", "GANGS"}, talk = {"IDLE_chat", "ped"};
    if (!ped)
        return;
    dropJobsOf(ped);
    keepLook(c.roster[(size_t)slot], 800, crewMs(c.emote));
    switch (c.emote)
    {
    case kRaise:
    {
        playAnim(ped, chant, true, 4 * kBeatMs);
        playOnce(ped, punches, 4 * kBeatMs);
        sayLine(ped, slot == 0 ? say::kGangbang : say::kGangbangYes, say::kBoxingCheer, 300 + 250 * slot);
        if (mine) // all step forward together
        {
            const float h = c.heading * 0.0174533f, fx = -std::sin(h), fy = std::cos(h);
            float p[3];
            if (pedPos(pedEntity(ped), p))
                job(kOpGoStraight, {Arg::integer((int32_t)ped), Arg::real(p[0] + fx * 2.5f), Arg::real(p[1] + fy * 2.5f), Arg::real(p[2]), Arg::integer(4), Arg::integer(1800)},
                    ped, nullptr, 4 * kBeatMs + 1500);
        }
        break;
    }
    case kHype:
        playAnim(ped, rap, true, crewMs(kHype), 0, &talk);
        if (slot == 0)
            sayLine(ped, say::kBoxingCheer, say::kGangbangYes, 600);
        break;
    case kHandshake:
        playOnce(ped, slot == 0 ? shakeA : shakeB);
        sayLine(ped, say::kGreetMale, say::kHiMale, slot ? 900 : 200);
        break;
    default:
        break;
    }
    (void)s;
}

void endCrew(Snapshot &s, uint32_t id, bool hanging, int hangingWho)
{
    auto it = g_crews.find(id);
    if (it == g_crews.end())
        return;
    Crew &c = it->second;
    if (c.phase == 2)
        for (int p : c.roster)
        {
            const uint32_t ped = playerPed(s, p);
            if (hanging && p == hangingWho)
            {
                // left hanging: arm still out a moment, then a head shake and an insult. [sa fork] Counted on every game even
                // where the player's body is not there this moment (on upstream's network a ghost can be between two bodies)
                if (ped)
                    playOnce(ped, kBeckon, 500), sayLine(ped, say::kInsultMale, -1, 900);
                else
                    std::fprintf(stderr, "[emotes] left hanging: player %d has no body here\n", p);
                ++g_hanging;
                if (p == ownerId(s))
                    trainer::showToast("Left hanging...", 3.0f);
                continue;
            }
            if (!ped || (c.emote == kCrewLine && p == c.leader))
                continue; // the leader keeps dancing on his own
            dropJobsOf(ped), clearTasks(ped);
        }
    if (slotOf(c, ownerId(s)) >= 0 && c.emote == kCrewLine && g_dancers[ownerId(s)].on && g_dancers[ownerId(s)].crewLead >= 0)
    {
        g_dancers[ownerId(s)].crewLead = -1;
        sendDance(s, msNow(), 1);
    }
    g_crews.erase(it);
}

// this game's CJ leaves the crew emote it is in
void leaveCrew(Snapshot &s, int64_t now, bool quiet)
{
    if (g_invite.id)
        g_invite = Invite{}, clearPrompt();
    const uint32_t id = myCrew(s);
    if (!id)
        return;
    Crew &c = g_crews[id];
    ++g_crewLeaves;
    if (c.phase == 1)
    {
        g_crews.erase(id);
        return;
    }
    CrewMsg m = crewMsg(c, cLeave);
    if (const uint32_t h = pedHandle(myCj()))
        dropJobsOf(h), clearTasks(h);
    if (c.emote == kCrewLine && c.leader == ownerId(s))
        stopDance(s, now, true);
    sendCrew(s, m, kEmoteRepeats);
    if (!quiet)
        trainer::showToast("You left the crew emote");
}

void onCrew(Snapshot &s, int from, const CrewMsg &m, int64_t at)
{
    const int me = ownerId(s);
    if (!isCrew(m.emote) || from < 0 || from >= kMaxPlayers)
        return;
    const int64_t now = msNow();
    switch (m.kind)
    {
    case cInvite:
    {
        if (from == me || myCrew(s) || !g_cfg.crew)
            return;
        if (const uint32_t ph = playerPed(s, from))
            playOnce(ph, kBeckon), keepLook(from, 500, 2000); // the starter waves the others over
        const uint32_t cj = myCj();
        float p[3];
        const CrewSpec sp = crewSpec(m.emote);
        if (inVehicle(cj) || !pedPos(cj, p) || onMission())
            return;
        const bool near = sp.pair ? inFront(m.x, m.y, headingRad(m.heading), p[0], p[1], sp.range + 0.5f, 50.0f) : dist2(p[0], p[1], m.x, m.y) <= (sp.range + 1.0f) * (sp.range + 1.0f);
        if (!near)
            return;
        g_invite = Invite{m.crewId, m.emote, from, now + kCrewInviteMs};
        setPrompt(sa_str::fmt<96>("Player %d wants to %s: press %s to join", from + 1, crewName(m.emote), platform::keyName(g_menuKey.load())), g_invite.until);
        return;
    }
    case cJoin:
    {
        auto it = g_crews.find(m.crewId);
        if (it == g_crews.end() || it->second.starter != me || it->second.phase != 1)
            return;
        Crew &c = it->second;
        if (slotOf(c, from) < 0 && (int)c.roster.size() < crewSpec(c.emote).maxPlayers)
        {
            c.roster.push_back(from);
            trainer::showToast(sa_str::fmt<48>("Player %d joins", from + 1));
        }
        if ((int)c.roster.size() >= crewSpec(c.emote).maxPlayers)
            crewSendStart(s, c, now);
        return;
    }
    case cStart:
    case cState:
    {
        Crew &c = g_crews[m.crewId];
        const bool fresh = c.phase != 2;
        c.id = m.crewId, c.emote = m.emote, c.starter = m.starter, c.leader = m.leader == 255 ? m.starter : m.leader, c.armed = m.armed != 0;
        c.roster.clear();
        for (int i = 0; i < m.count && i < kCrewMax; ++i)
            if (m.roster[i] < kMaxPlayers)
                c.roster.push_back(m.roster[i]);
        c.x = m.x, c.y = m.y, c.z = m.z, c.heading = m.heading, c.heardAt = now, c.phase = 2;
        if (!fresh)
            return;
        // a crew (Start, or a state heard first: a late joiner of the game)
        for (int i = 0; i < kCrewMax; ++i)
            c.playedMove[i] = -1, c.playedBeat[i] = -100;
        c.startAt = (m.kind == cStart ? at : now) + m.delayMs, c.endAt = c.startAt + crewMs(c.emote), c.played = m.kind != cStart;
        const int slot = slotOf(c, me);
        if (slot >= 0)
        {
            g_invite = Invite{}, clearPrompt();
            if (g_dance.on && !(c.emote == kCrewLine && c.leader == me))
                stopDance(s, now, true);
            if (m.kind == cStart)
                placeMe(s, c, slot);
            if (c.emote == kCrewLine && c.leader == me)
            {
                if (!g_dancers[me].on)
                    startDance(s, now, c.startAt, me);
                else
                    g_dancers[me].crewLead = me;
            }
            if (m.kind == cStart)
                trainer::showToast(sa_str::fmt<64>("%s!", crewName(c.emote)));
        }
        if (m.kind == cStart)
        {
            // this game's people react to the crew (each game for its own)
            Event ev;
            ev.player = c.starter, ev.emote = (Emote)c.emote, ev.armed = c.armed, ev.x = c.x, ev.y = c.y, ev.z = c.z, ev.heading = headingRad(c.heading);
            ev.seed = mix(c.id, 0x5EEDu), ev.ms = now;
            if (c.emote == kRaise || c.emote == kCrewLine)
                decideAndApply(s, ev, (int)c.roster.size());
        }
        return;
    }
    case cLeave:
    {
        auto it = g_crews.find(m.crewId);
        if (it == g_crews.end())
            return;
        Crew &c = it->second;
        const int slot = slotOf(c, from);
        if (slot < 0)
            return;
        c.roster.erase(c.roster.begin() + slot);
        if (const uint32_t ph = from == me ? 0u : playerPed(s, from))
            dropJobsOf(ph), clearTasks(ph);
        if (crewSpec(c.emote).pair || (int)c.roster.size() < 2)
        {
            endCrew(s, m.crewId, crewSpec(c.emote).pair && c.roster.size() == 1, c.roster.empty() ? -1 : c.roster[0]);
            return;
        }
        if (from == c.leader) // the lowest player id still in takes over
        {
            c.leader = *std::min_element(c.roster.begin(), c.roster.end());
            if (c.emote == kCrewLine && c.leader == me)
            {
                if (!g_dancers[me].on)
                    startDance(s, now, g_dancers[from].on ? g_dancers[from].anchor : c.startAt, me);
                trainer::showToast("You lead the Crew line now: the stick picks the moves");
            }
        }
        return;
    }
    case cEnd:
        endCrew(s, m.crewId, false, -1);
        return;
    default:
        return;
    }
}

// a Crew line member who hits the leader's move on the beat: "Tight!"
void tightCheck(const Snapshot &s, int move, int64_t t)
{
    const uint32_t id = myCrew(s);
    if (!id)
        return;
    const Crew &c = g_crews[id];
    if (c.emote != kCrewLine || c.leader == ownerId(s) || c.leader < 0 || !g_dancers[c.leader].on)
        return;
    const Dancer &l = g_dancers[c.leader];
    if (l.move == move && std::abs(offBeatMs(l.anchor, t)) <= kHitWindowMs && t - g_tightAt > 1500)
    {
        g_tightAt = t, ++g_tights;
        trainer::showToast("Tight!", 1.0f);
    }
}

void crewFrame(Snapshot &s, int64_t now)
{
    const int me = ownerId(s);
    if (g_invite.id && now > g_invite.until)
        g_invite = Invite{};
    if (g_invite.id)
        wantBlock(crewBlock(g_invite.emote), now);
    if (g_testStop.load() && myCrew(s))
        g_testStop.store(0), leaveCrew(s, now, false);
    for (auto it = g_crews.begin(); it != g_crews.end();)
    {
        Crew &c = it->second;
        const uint32_t id = it->first;
        ++it; // (endCrew may erase c)
        wantBlock(crewBlock(c.emote), now);
        if (c.phase == 1)
        {
            if (c.starter != me)
                continue;
            if (now >= c.inviteUntil || (int)c.roster.size() >= crewSpec(c.emote).maxPlayers)
            {
                if ((int)c.roster.size() >= crewSpec(c.emote).minPlayers)
                    crewSendStart(s, c, now);
                else
                {
                    trainer::showToast("Nobody joined.");
                    g_crews.erase(id);
                }
            }
            continue;
        }
        const bool lead = c.leader == me;
        const int slot = slotOf(c, me);
        // this game's CJ still jogging to their slot?
        float sx = 0, sy = 0, sdeg = 0, mp[3];
        if (slot >= 0)
            slotSpot(c, slot, sx, sy, sdeg);
        const float off = slot >= 0 && pedPos(myCj(), mp) ? std::sqrt(dist2(mp[0], mp[1], sx, sy)) : 99.0f;
        const bool walking = slot >= 0 && g_partLate == id && now < g_walkUntil && off > 0.8f;
        // the parts, on every member here, at the start (this game's CJ once there)
        if (!c.played && now >= c.startAt)
        {
            c.played = true;
            for (size_t i = 0; i < c.roster.size(); ++i)
                if (c.emote != kCrewLine && !(c.roster[i] == me && walking))
                    playPart(s, c, (int)i, playerPed(s, c.roster[i]), c.roster[i] == me);
        }
        if (g_partLate == id && slot >= 0 && c.played && !walking)
        {
            g_partLate = 0;
            if (const uint32_t h = pedHandle(myCj()))
                job(kOpSetHeading, {Arg::integer((int32_t)h), Arg::real(sdeg)}, h);
            if (c.emote != kCrewLine)
                playPart(s, c, slot, playerPed(s, me), true);
        }
        // a Crew line: the members on the leader's moves, on the beat
        if (c.emote == kCrewLine && now >= c.startAt && c.leader >= 0)
        {
            const Dancer &l = g_dancers[c.leader];
            Dancer src = l;
            if (!l.on)
                src.anchor = c.startAt, src.move = mGroove;
            for (size_t i = 0; i < c.roster.size() && i < (size_t)kCrewMax; ++i)
                if (c.roster[i] != c.leader && !playerInCar(s, c.roster[i]) && !(c.roster[i] == me && walking))
                    keepLook(c.roster[i], 300, 300), playBeat(playerPed(s, c.roster[i]), c.roster[i], src, c.playedMove[i], c.playedBeat[i], now);
        }
        if (lead && now - c.stateAt >= 500)
            c.stateAt = now, sendBody(s, bytes(crewMsg(c, cState)), 1);
        if (!lead && now - c.heardAt > kCrewSilenceMs)
        {
            if (slot >= 0)
                if (const uint32_t h = pedHandle(myCj()))
                    clearTasks(h);
            endCrew(s, id, false, -1);
            continue;
        }
        if (now >= c.endAt)
        {
            if (lead)
                sendBody(s, bytes(crewMsg(c, cEnd)), kEmoteRepeats);
            endCrew(s, id, false, -1);
            continue;
        }
        // this game's CJ: leaving
        if (slot >= 0 && now >= c.startAt)
        {
            const uint32_t cj = myCj();
            float p[3], x, y, deg;
            slotSpot(c, slot, x, y, deg);
            const bool stick = c.emote != kCrewLine && (std::abs(padWord(kPadLeftX)) > 64 || std::abs(padWord(kPadLeftY)) > 64) && now > c.startAt + 800;
            const bool buttons = padWord(kPadCross) || padWord(kPadSquare) || padWord(kPadR1) || padWord(kPadCircle) || padWord(kPadTriangle);
            (void)p, (void)x, (void)y, (void)deg;
            const int64_t settle = std::max<int64_t>(c.startAt + kCrewDropMs, g_partLate == id ? g_walkUntil + 500 : 0);
            if (off <= crewSpec(c.emote).leaveAt)
                c.arrived = true;
            if (off < c.nearest - 0.3f || !c.closerAt)
                c.nearest = std::min(c.nearest, off), c.closerAt = now;
            // on a slow computer the walk to the slot outlasts the settling time: a CJ still getting closer has not walked off
            const bool closing = now - c.closerAt < 1500;
            const bool far = !walking && c.emote != kRaise && now > settle &&
                             ((c.arrived && off > crewSpec(c.emote).leaveAt) || (!c.checked && off > 3.0f && !closing));
            if (now > settle && (off <= 3.0f || !closing))
                c.checked = true;
            if (inVehicle(cj) || g_hit || stick || buttons || far || healthOf(cj) <= 0.0f || onMission())
            {
                g_lastLeave = stick ? "stick" : far ? "far" : leaveWhy(inVehicle(cj), g_hit, healthOf(cj) <= 0.0f, onMission());
                if (buttons && !stick && !far && !g_hit && !inVehicle(cj))
                    g_lastLeave = padWord(kPadCross) ? "cross" : padWord(kPadSquare) ? "square" : padWord(kPadR1) ? "r1" : padWord(kPadCircle) ? "circle" : "triangle";
                leaveCrew(s, now, false);
            }
        }
    }
}

std::string crewStatus()
{
    std::string out;
    for (const auto &c : g_crews)
    {
        out += sa_str::fmt<64>(" crew=%08x:%d:%d:%d:%d:", c.first, c.second.emote, c.second.phase, c.second.leader, c.second.armed ? 1 : 0);
        for (size_t i = 0; i < c.second.roster.size(); ++i)
            out += sa_str::fmt<8>(i ? ",%d" : "%d", c.second.roster[i]);
    }
    if (g_invite.id)
        out += sa_str::fmt<48>(" invite=%08x:%d", g_invite.id, g_invite.emote);
    out += sa_str::fmt<96>(" crew_starts=%u crew_joins=%u crew_leaves=%u hanging=%u tights=%u", g_crewStarts, g_crewJoins, g_crewLeaves, g_hanging, g_tights);
    return out;
}

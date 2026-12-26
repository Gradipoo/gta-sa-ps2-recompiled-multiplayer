// [sa] Emotes: what the player sees of a dance challenge. Included by sa_emotes_challenge.inc.
//
// Whoever dances the round (only they: the friends around keep their own view) gets the camera's shots (shotView in the core
// header): both dancers as it opens, the person while they show their moves, the own CJ while he copies them, then the winner.
// The game is asked beforehand which of the shots a wall or a car is in the way of; one with no clear place is left out and the
// game's own camera stays. On top of it the person's moves as arrows: each lights up as it is danced, stays to be read, and
// lights up again when it is this CJ's turn to dance it.

constexpr int64_t kResultMs = 4500, kViewStaleMs = 500;
struct Stage
{
    uint32_t cid = 0;       // the challenge on the screen (0: none, or its result)
    int64_t resultUntil = 0;
    bool won = false, fan = false;
    int score = 0;
    uint32_t ped = 0;       // the person, this game's handle
    Shot shot = Shot::Count;
    int64_t shotAt = 0, viewAt = 0;
    int way = 0;
    float me[3] = {}, them[3] = {}; // where the two stand: held still, so that the picture does not dance along
    bool stand = false;
    bool placed = false; // this shot has its place
    bool viewOn = false; // there is a picture to show
    ShotView view{};
    // what the game said about each shot from each place
    uint32_t asked = 0; // counts: an answer about places left since is dropped
    int waits[(int)Shot::Count][kShotWays] = {};
    bool blocked[(int)Shot::Count][kShotWays] = {};
} g_stage;

void stageOver()
{
    const uint32_t asked = g_stage.asked;
    g_stage = Stage{};
    g_stage.asked = asked + 1;
}

// asks the game for every shot whether something solid or a car stands between its camera and who it shows
void askShots()
{
    Stage &g = g_stage;
    const uint32_t asked = ++g.asked;
    for (int shot = 0; shot < (int)Shot::Count; ++shot)
        for (int way = 0; way < kShotWays; ++way)
        {
            g.waits[shot][way] = 0, g.blocked[shot][way] = false;
            for (const float t : {0.0f, 0.5f, 1.0f})
            {
                const ShotView v = shotView((Shot)shot, way, g.me, g.them, t);
                float to[3], l = 0;
                for (int k = 0; k < 3; ++k)
                    to[k] = v.pos[k] - v.at[k], l += to[k] * to[k];
                l = std::sqrt(l);
                for (int k = 0; k < 3; ++k)
                    to[k] = v.at[k] + to[k] * (l + 0.35f) / std::max(l, 0.1f); // a little behind the camera: its picture has a width
                ++g.waits[shot][way];
                job(kOpLineClear,
                    {Arg::real(v.at[0]), Arg::real(v.at[1]), Arg::real(v.at[2]), Arg::real(to[0]), Arg::real(to[1]), Arg::real(to[2]), Arg::integer(1), Arg::integer(1),
                     Arg::integer(0), Arg::integer(1), Arg::integer(0)},
                    0, [asked, shot, way](const script::Result &r) {
                        if (asked != g_stage.asked)
                            return;
                        --g_stage.waits[shot][way];
                        g_stage.blocked[shot][way] |= !r.ok || r.cond != 1;
                    });
            }
        }
}

void setShot(Shot shot, int64_t now)
{
    Stage &g = g_stage;
    if (g.shot != shot)
        g.shot = shot, g.placed = false;
    const int s = (int)shot;
    if (!g.placed) // a shot keeps the place it began from
    {
        bool waits = false;
        for (int k = 0; k < kShotWays && !g.placed; ++k)
        {
            const int way = g.way ^ k;
            waits |= g.waits[s][way] > 0;
            if (!g.waits[s][way] && !g.blocked[s][way])
                g.way = way, g.placed = true, g.shotAt = now;
        }
        if (!g.placed)
        {
            g.viewOn &= waits; // no answer yet: the picture before stays; none is clear: the game's own camera
            g.viewAt = g.viewOn ? now : 0;
            return;
        }
    }
    const float takes = shot == Shot::Me ? 10000.0f : shot == Shot::Them ? 6000.0f : 4000.0f;
    const float t = std::clamp((float)(now - g.shotAt) / takes, 0.0f, 1.0f);
    g.view = shotView(shot, g.way, g.me, g.them, t * t * (3.0f - 2.0f * t));
    g.viewAt = now, g.viewOn = true;
}

// ---- the picture on top (the script HUD's 640 x 448) ----
struct Paint
{
    uint8_t r, g, b, a;
};
constexpr Paint kInk{10, 10, 14, 190}, kGold{232, 190, 64, 255}, kWhite{255, 255, 255, 255}, kDim{150, 150, 160, 255}, kGood{96, 210, 110, 255}, kBad{226, 78, 66, 255};
void put(luahud::Item::Kind kind, float x, float y, float w, float h, const Paint &c, float size, float round, const std::string &text = {})
{
    if (!luahud::frame()) // the script HUD is switched off
        return;
    luahud::Item it;
    it.kind = kind, it.x = x, it.y = y, it.w = w, it.h = h, it.r = c.r, it.g = c.g, it.b = c.b, it.a = c.a, it.size = size, it.round = round, it.text = text;
    it.align = luahud::AlignCentre;
    luahud::scriptHudModel().submit(kStageName, luahud::frame(), std::move(it));
}
void putText(float y, float size, const Paint &c, const std::string &t) { put(luahud::Item::Text, luahud::kW * 0.5f, y, 0, 0, c, size, 0, t); }
void putBars()
{
    put(luahud::Item::Rect, -1000, -200, 2640, 226, {0, 0, 0, 255}, 0, 0);
    put(luahud::Item::Rect, -1000, 422, 2640, 226, {0, 0, 0, 255}, 0, 0);
}
void drawChallenge(const Challenge &c, const Place &at, int64_t now)
{
    const int n = challengeLen(at.round), turn = kChallengeStepMs;
    const int64_t left = turn - (now - c.beat0) % turn; // of this step (the opening's first may be longer)
    int total = 0;
    for (int r = 0; r < kChallengeRounds; ++r)
        total += c.scored[r] ? c.score[r] : 0;
    putBars();
    const bool pad = controls::padUsedLast();
    std::string head, sub;
    Paint colour = kWhite;
    switch (at.part)
    {
    case Part::Opening: head = "DANCE-OFF", sub = "They dance a few moves. Then you copy them.", colour = kGold; break;
    case Part::Watch: head = "WATCH THEM", sub = "No need to memorize: the arrows stay on the screen."; break;
    case Part::Ready:
        head = sa_str::fmt<32>("YOUR TURN IN %d", kReadySteps - at.i), colour = kGold;
        sub = pad ? "Push the move stick the way the lit arrow points." : "Press the movement key the lit arrow points to.";
        break;
    case Part::Copy: head = "YOUR TURN", sub = pad ? "Move stick: follow the lit arrow." : "Movement keys: follow the lit arrow.", colour = kGood; break;
    case Part::Score:
        head = sa_str::fmt<32>("%d OF %d RIGHT", c.score[at.round], n), colour = c.score[at.round] * 10 >= n * 6 ? kGood : kBad;
        sub = at.round + 1 < kChallengeRounds ? "Next round: one more move." : "That was the last round...";
        break;
    default: head = "AND THE WINNER IS...", colour = kGold; break;
    }
    putText(44, 34, colour, head);
    if (!sub.empty())
        putText(84, 16, kWhite, sub);
    if (at.part == Part::Opening || at.part == Part::Over)
        return;
    // the moves
    constexpr float kTile = 50, kGap = 10, kTop = 330;
    const float wide = (float)n * kTile + (float)(n - 1) * kGap, x0 = (luahud::kW - wide) * 0.5f;
    put(luahud::Item::Rect, x0 - 14, kTop - 26, wide + 28, kTile + 42, kInk, 0, 8);
    putText(kTop - 22, 13, kDim, sa_str::fmt<80>("Round %d of %d     %d right so far, %d to win", at.round + 1, kChallengeRounds, total, (challengeTotal() * 6 + 9) / 10));
    for (int k = 0; k < n; ++k)
    {
        const float x = x0 + (float)k * (kTile + kGap);
        const bool copying = at.part == Part::Copy, lit = (at.part == Part::Watch || copying) && k == at.i;
        const bool done = at.part == Part::Score || (copying && k < at.i), hit = (done || (copying && lit)) && copiedMove(c, at.round, k);
        if (at.part == Part::Watch && k > at.i)
        {
            put(luahud::Item::Rect, x, kTop, kTile, kTile, {90, 90, 100, 200}, 1, 6); // still to come
            continue;
        }
        const Paint &on = hit ? kGood : done ? kBad : lit ? kGold : kDim;
        if (lit || done)
            put(luahud::Item::Rect, x, kTop, kTile, kTile, {on.r, on.g, on.b, 70}, 0, 6);
        put(luahud::Item::Rect, x, kTop, kTile, kTile, on, lit ? 3.0f : 1.0f, 6);
        const float in = lit ? 8.0f : 13.0f;
        put(luahud::Item::Arrow, x + in, kTop + in, kTile - 2 * in, kTile - 2 * in, lit && !hit ? kWhite : on, (float)challengeMove(c.seed, at.round, k), 0);
        if (copying && lit && !hit) // how long this one still counts
            put(luahud::Item::Rect, x, kTop + kTile + 4, kTile * (float)left / (float)turn, 5, kGold, 0, 2);
    }
}

void stageResult(const Snapshot &s, const Challenge &c, bool won, int64_t now)
{
    if (!g_dance.on || c.forfeit)
        return;
    Stage &g = g_stage;
    g.resultUntil = now + kResultMs, g.won = won, g.cid = 0, g.score = 0;
    const auto person = g_managed.find(g.ped);
    g.fan = won && (c.owner != ownerId(s) || (person != g_managed.end() && person->second.reaction == rFan)); // (a CJ has three at most)
    for (int r = 0; r < kChallengeRounds; ++r)
        g.score += c.score[r];
}

// once a frame, after the challenges: which one is on the screen, its shot and its arrows
void stageFrame(Snapshot &s, int64_t now)
{
    const int me = ownerId(s);
    Stage &g = g_stage;
    const Challenge *on = nullptr;
    Place at;
    for (const auto &kv : g_chal)
        if (kv.second.phase == 2 && !kv.second.forfeit && g_dance.on)
            if (const Place p = placeAt(stepAt(kv.second.beat0, now)); kv.second.dancerOf[p.round] == me)
            {
                on = &kv.second, at = p;
                break;
            }
    const bool result = !on && now < g.resultUntil && g_dance.on;
    if (!on && !result)
    {
        if (g.cid || g.resultUntil)
            stageOver();
        return;
    }
    if (on)
    {
        if (g.cid != on->cid)
            stageOver(), g.cid = on->cid;
        g.ped = personHandle(s, on->owner, on->ped);
    }
    float a[3], b[3];
    if (const uint32_t e = pedEntity(g.ped); e && pedPos(myCj(), a) && pedPos(e, b) && dist2(a[0], a[1], b[0], b[1]) < 100.0f)
    {
        constexpr float kMoved = 0.6f * 0.6f;
        if (!g.stand || dist2(a[0], a[1], g.me[0], g.me[1]) > kMoved || (on && dist2(b[0], b[1], g.them[0], g.them[1]) > kMoved))
        {
            std::copy(std::begin(a), std::end(a), g.me), std::copy(std::begin(b), std::end(b), g.them);
            g.stand = true, g.placed = false;
            askShots();
        }
        setShot(result ? (g.won ? Shot::Won : Shot::Lost)
                : at.part == Part::Watch                               ? Shot::Them
                : at.part == Part::Opening || at.part == Part::Over ? Shot::Both
                                                                       : Shot::Me,
                now);
    }
    if (on)
        return drawChallenge(*on, at, now);
    putBars();
    putText(44, 40, g.won ? kGood : kBad, g.won ? "YOU WON" : "YOU LOST");
    putText(90, 16, kWhite,
            sa_str::fmt<96>("%d of %d moves right. ", g.score, challengeTotal()) + (g.fan ? "They're your fan now: they follow you for a minute." : g.won ? "They're not happy about it." : "Everyone is laughing."));
}

std::string stageStatus()
{
    const bool shows = msNow() - g_stage.viewAt < kViewStaleMs;
    return sa_str::fmt<64>(" stage=%d view=%d shot=%d way=%d", g_stage.cid ? 1 : g_stage.resultUntil ? 2 : 0, shows ? 1 : 0, (int)g_stage.shot, g_stage.way);
}

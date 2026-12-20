// When realistic spawning asks for the line of sight again (src/game/sa_popspawn_sight.h): tests per second and the longest age of
// an answer, old rule (frames) against new (time), at several frame rates. Run: python3 tools/popsight_check.py
#include "game/sa_popspawn_sight.h"

#include <algorithm>
#include <cstdio>
#include <vector>

namespace sight = gtasa::population::sight;

namespace
{
    int g_failed = 0;

    // dup-ok: a headless check's own assert, no shared test header
    void expect(bool ok, const char *what)
    {
        if (!ok)
        {
            std::printf("FAIL: %s\n", what);
            ++g_failed;
        }
    }

    struct Result
    {
        double perSecond = 0, longest = 0; // tests per second and entity; the oldest answer used (ms)
        int most = 0;                      // most tests in one frame, after the first second
    };

    // 40 entities that come into view in the same frame and stay for 60 s: what occludedCached / testSight do
    Result run(bool byTime, const std::vector<double> &steps)
    {
        constexpr int kEntities = 40;
        struct Entity
        {
            uint32_t frame = 0;
            double ms = 0;
            bool first = false;
        } e[kEntities];
        Result r;
        double now = 0;
        long tests = 0;
        for (uint32_t tick = 1; now < 60000.0; ++tick)
        {
            const double step = steps[tick % steps.size()];
            now += step;
            int here = 0;
            for (int i = 0; i < kEntities; ++i)
            {
                if (e[i].frame && !sight::answerDue(byTime, tick - e[i].frame, now - e[i].ms, step, i, e[i].first))
                {
                    r.longest = std::max(r.longest, now - e[i].ms);
                    continue;
                }
                e[i].first = !e[i].frame;
                e[i].frame = tick;
                e[i].ms = now;
                ++here;
            }
            tests += here;
            if (now > 1000.0)
                r.most = std::max(r.most, here);
        }
        r.perSecond = tests / (now / 1000.0) / kEntities;
        return r;
    }

    bool withinPart(double a, double b, double part) { return a > b * (1.0 - part) && a < b * (1.0 + part); }
}

int main()
{
    struct Rate
    {
        const char *name;
        std::vector<double> steps; // ms a frame
    };
    const Rate rates[] = {{"20 fps", {50.0}},
                          {"30 fps", {1000.0 / 30}},
                          {"30 fps, uneven", {32.0, 35.0, 33.0, 31.0, 34.0, 35.0}},
                          {"60 fps", {1000.0 / 60}},
                          {"120 fps", {1000.0 / 120}},
                          {"uneven 8-50 ms", {8.0, 9.0, 21.0, 8.0, 50.0, 12.0, 8.0, 33.0, 10.0}}};
    const Result ref = run(false, rates[1].steps);
    std::printf("%-16s %22s %22s %22s\n", "", "tests / s, entity", "longest answer ms", "most in a frame of 40");
    for (const Rate &rate : rates)
    {
        const Result a = run(false, rate.steps), b = run(true, rate.steps);
        std::printf("%-16s %10.2f -> %8.2f %10.0f -> %8.0f %10d -> %8d\n", rate.name, a.perSecond, b.perSecond, a.longest, b.longest, a.most, b.most);
        const double slowest = *std::max_element(rate.steps.begin(), rate.steps.end());
        expect(b.perSecond <= a.perSecond * 1.01, "never more tests than the old rule");
        expect(b.longest <= std::max(a.longest, sight::kReuseMs + slowest), "no answer older than at 30 fps, or than before");
        expect(b.most < a.most, "the tests are spread over the frames");
    }
    expect(withinPart(run(true, rates[1].steps).perSecond, ref.perSecond, 0.01), "30 fps: as before");
    expect(withinPart(run(true, rates[3].steps).perSecond, ref.perSecond, 0.01), "60 fps: as often as at 30");
    expect(withinPart(run(true, rates[4].steps).perSecond, ref.perSecond, 0.01), "120 fps: as often as at 30");

    // how long one seen in view is held back
    expect(sight::heldInView(false, 149, 1241) && !sight::heldInView(false, 150, 1250), "old hold: 150 frames, 1.25 s at 120 fps");
    expect(sight::heldInView(true, 150, 1250) && sight::heldInView(true, 599, 4992) && !sight::heldInView(true, 600, 5001), "new hold: 5 s at 120 fps");
    expect(sight::heldInView(true, 149, 7450) && !sight::heldInView(true, 150, 7500), "new hold: 150 frames at 20 fps, as before");

    // a car nearer than this cannot be removed for its distance
    expect(sight::carKeepDistance(false, 0.0f, 2.0f) == 40.0f, "off the game's screen: 45 units");
    expect(sight::carKeepDistance(true, 0.0f, 2.0f) == 235.0f, "on it: 120 x the multiplier");
    expect(sight::carKeepDistance(true, -0.95f, 2.0f) == 65.0f, "looking down: 70 units");

    std::printf(g_failed ? "popsight: %d failed\n" : "popsight: all checks passed\n", g_failed);
    return g_failed ? 1 : 0;
}

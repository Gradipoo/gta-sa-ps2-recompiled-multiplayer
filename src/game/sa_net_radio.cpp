// [sa] See sa_net_radio.h.
#include "game/sa_net_radio.h"

#include "core/guest/hook.h"
#include "game/sa_net_world.h"
#include "game/sa_trainer.h"
#include "util/clock.h"
#include "util/strfmt.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace gtasa::net::radio
{
    namespace
    {
        using namespace world;

        bool g_rides = false;
        PS2Runtime::RecompiledFunction g_next = nullptr, g_previous = nullptr;

        // "was the button for the next / previous station pressed?" Only the radio asks. Not while the driver chooses.
        template <PS2Runtime::RecompiledFunction &Orig>
        PS2_GUEST_CC void buttonHook(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (!g_rides)
                return Orig(rdram, ctx, runtime);
            SET_GPR_U32(ctx, 2, 0);
            ctx->pc = getRegU32(ctx, 31);
        }

        // [sa fork] ---- the song ----
        // What the radio plays (active) and what a tune asks for (requested), kSetBytes each: the five track numbers of the queue, the current
        // and the last one, the milliseconds played of the current one, its length, flags, the station, the bass setting and the tracks' kinds.
        // StartRadio(radio, station, bass, 0) fills the requested ones with a queue and a second of its own; the driver's are put in their place
        // before the radio looks at them. It ignores the station that plays already, so that one is wiped before the call.
        constexpr uint32_t kFnStartRadio = 0x00564FC0u, kRequested = 0x84u, kActive = 0xBCu, kSetBytes = 0x38u;
        constexpr uint32_t kSetCurrent = 0x14u, kSetPlayed = 0x1Cu, kSetLength = 0x20u, kSetStation = 0x25u, kSetBass = 0x26u;
        // The game begins a song only at a multiple of this and rounds down what it is asked for (measured on all stations). So a start is held back
        // until the driver's song comes past such a mark: then one start is right, where an exact second would be up to 4.8 s off.
        constexpr int kMarkMs = 4779, kAtMarkMs = 250, kInMarkMs = 150, kLastMs = 9000;
        constexpr int kSlackMs = 480, kTriesPerSong = 3; // closer than this is left alone: a new start is a gap in the music
        constexpr double kSettlesMs = 2400.0, kToldAgainMs = 3000.0, kOldMs = 10000.0, kSongComesMs = 700.0;
        struct Song
        {
            bool known = false;
            uint8_t set[kSetBytes] = {};
            uint32_t clock = 0; // when it was read, on the driver's clock
            double heard = 0;
            int32_t whole(uint32_t at) const { int32_t v; std::memcpy(&v, set + at, 4); return v; }
            bool sameSong(const Song &o) const { return set[kSetStation] == o.set[kSetStation] && whole(kSetCurrent) == o.whole(kSetCurrent); }
        };
        Song g_theirs[sa_net::kMaxPlayers], g_told;
        double g_toldAt = -1e9, g_startedAt = -1e9, g_busyUntil = 0;
        int g_leadMs = 180, g_expectMs = 0; // how late a start is heard, learned at every one of the song that plays
        constexpr int kOtherMs = 310; // another song begins at its mark or 0.64 s past it, by no rule found: aimed at the middle, both are close enough
        bool g_measure = false;
        int g_tries = 0, g_starts = 0, g_offMs = 0;
        int64_t g_triesFor = -1;

        Song playing()
        {
            Song s;
            for (uint32_t k = 0; k < kSetBytes; ++k)
                s.set[k] = static_cast<uint8_t>(sa_guest::rd8(n::kRadio + kActive + k));
            s.known = true;
            return s;
        }
        // numbers the radio may be given: those of its own tables
        bool sensible(const Song &s)
        {
            for (uint32_t k = 0; k <= kSetCurrent + 4u; k += 4)
                if (s.whole(k) < -1 || s.whole(k) > 4000)
                    return false;
            constexpr int32_t kLongest = 3600000;
            return s.set[kSetStation] >= 1 && s.set[kSetStation] < sa_net::kRadioOff && s.whole(kSetCurrent) >= 0 && s.whole(kSetPlayed) >= 0 && s.whole(kSetPlayed) < kLongest &&
                   s.whole(kSetLength) >= -1 && s.whole(kSetLength) < kLongest;
        }
        void start(const Song &song, int32_t mark, double now)
        {
            g_startedAt = now, g_busyUntil = now + 5000.0, ++g_starts;
            const bool queued = trainer::postGuest([song, mark](uint32_t, uint32_t, int stage) {
                trainer::GuestStep s;
                if (stage == 0)
                {
                    sa_guest::wr8(n::kRadio + kActive + kSetStation, 0xFFu);
                    s.done = false, s.addr = kFnStartRadio;
                    s.a[0] = n::kRadio, s.a[1] = song.set[kSetStation], s.a[2] = static_cast<uint32_t>(static_cast<int8_t>(sa_guest::rd8(n::kRadio + kActive + kSetBass))), s.a[3] = 0;
                    return s;
                }
                Song to = song;
                const int32_t played = mark + kInMarkMs;
                std::memcpy(to.set + kSetPlayed, &played, 4);
                to.set[kSetBass] = static_cast<uint8_t>(sa_guest::rd8(n::kRadio + kRequested + kSetBass)); // each player's own choice
                for (uint32_t k = 0; k < kSetBytes; ++k)
                    sa_guest::wr8(n::kRadio + kRequested + k, to.set[k]);
                g_busyUntil = 0;
                return s;
            });
            if (!queued)
                g_busyUntil = 0, g_startedAt = -1e9, g_measure = false;
        }
        // true: the driver's song is known and looked after here
        bool follow(uint8_t station, const Song &song, double now, double theirNow)
        {
            if (!song.known || station >= sa_net::kRadioOff || song.set[kSetStation] != station || now - song.heard > kOldMs || theirNow < 0)
                return false;
            if (now < g_busyUntil || now - g_startedAt < kSettlesMs)
                return true;
            const Song mine = playing();
            const int32_t age = static_cast<int32_t>(static_cast<uint32_t>(std::fmod(theirNow, 4294967296.0)) - song.clock);
            if (age < -2000 || age > static_cast<int32_t>(kOldMs) * 2)
                return true;
            const int32_t want = song.whole(kSetPlayed) + std::max(age, 0), have = mine.whole(kSetPlayed);
            const bool same = mine.sameSong(song);
            if (same && have < 0) // it has not begun
                return true;
            g_offMs = same ? have - want : 999999;
            const int32_t at = want + g_leadMs - (same ? 0 : kOtherMs), past = at % kMarkMs; // where the driver is when a start of now is heard
            if (song.whole(kSetLength) > 0 && at + kLastMs > song.whole(kSetLength)) // it ends soon, and the game would begin the one after it: the next word says how that one runs
                return true;
            if (same && g_measure && std::abs(g_offMs - g_expectMs) < 3000)
                g_leadMs = std::clamp(g_leadMs - (g_offMs - g_expectMs) / 3, 0, 4000);
            g_measure = false;
            // the count of what was played jumps to and fro by half a second as the music passes a mark
            static double nearAt = 0;
            if (!same || std::abs(g_offMs) <= kSlackMs)
                nearAt = now;
            if (same && now - nearAt < 800.0)
                return true;
            if (const int64_t id = static_cast<int64_t>(song.set[kSetStation]) << 32 | static_cast<uint32_t>(song.whole(kSetCurrent)); id != g_triesFor)
                g_triesFor = id, g_tries = 0;
            // a little off is better than one more gap. Far off (the driver has paused) or another song: again, less and less often
            if (g_tries >= kTriesPerSong && ((same && std::abs(g_offMs) < 1500) || now - g_startedAt < 10000.0 * (g_tries - kTriesPerSong + 1)))
                return true;
            // Another song and the next mark is far: the right song at once, a little behind, and once more at the mark. Else wait for the mark.
            if (past > kAtMarkMs && (same || g_tries > 0 || kMarkMs - past <= kSettlesMs))
                return true;
            ++g_tries, g_expectMs = -past, g_measure = same;
            start(song, at - past, now);
            return true;
        }
    }

    void install(PS2Runtime &runtime)
    {
        core::hook::replace(runtime, n::kFnRadioNext, &buttonHook<g_next>, g_next, "net");
        core::hook::replace(runtime, n::kFnRadioPrevious, &buttonHook<g_previous>, g_previous, "net");
    }

    uint8_t station()
    {
        const uint32_t car = rd32(a::kGp + n::kRadioCarOfs);
        if (!sa_guest::inRam(car, 0x18u) || sa_guest::rd8(car + n::kRadioKind) != 0)
            return 0;
        int s = sa_guest::rd8(n::kRadio + n::kRadioWanted);
        if (s < 1 || s > sa_net::kRadioOff)
            return 0;
        s += static_cast<int32_t>(rd32(n::kRadio + n::kRadioSteps)) % sa_net::kRadioOff; // the buttons were pressed, it is still being tuned
        return static_cast<uint8_t>(s < 1 ? s + sa_net::kRadioOff : s > sa_net::kRadioOff ? s - sa_net::kRadioOff : s);
    }

    std::vector<uint8_t> tellSong(double now, uint32_t clock)
    {
        const uint32_t ped = rd32(a::kPlayersPed), car = ped ? vehicleOf(ped) : 0;
        const uint8_t now_ = car && rd32(car + n::kVehDriver) == ped ? station() : uint8_t{0};
        if (!now_ || now_ >= sa_net::kRadioOff)
            return g_told = {}, std::vector<uint8_t>{};
        const Song s = playing();
        if (s.set[kSetStation] != now_ || !sensible(s)) // still being tuned, or it has not begun
            return {};
        // Only a song that runs: the next one stands ready for seconds before it begins, and in the pause menu it stands still.
        static Song seen;
        static double ranAt = -1e9;
        const bool ran = s.sameSong(seen) && s.whole(kSetPlayed) > seen.whole(kSetPlayed);
        ranAt = ran ? now : s.sameSong(seen) ? ranAt : -1e9;
        seen = s;
        if (now - ranAt > 150.0)
            return {};
        const double passed = now - g_toldAt;
        // the same song goes on as it was told: said again now and then. Another one, or another second of it (a pause, a save): at once
        const bool goesOn = g_told.known && s.sameSong(g_told) && std::fabs(s.whole(kSetPlayed) - g_told.whole(kSetPlayed) - passed) < 300.0;
        if (passed < (goesOn ? kToldAgainMs : 300.0) && passed >= 0)
            return {};
        g_told = s, g_toldAt = now;
        std::vector<uint8_t> b(4 + kSetBytes);
        std::memcpy(b.data(), &clock, 4), std::memcpy(b.data() + 4, s.set, kSetBytes);
        return b;
    }
    void songHeard(int from, const std::vector<uint8_t> &b, double now)
    {
        Song s;
        if (from < 0 || from >= sa_net::kMaxPlayers || b.size() != 4 + kSetBytes)
            return;
        std::memcpy(&s.clock, b.data(), 4), std::memcpy(s.set, b.data() + 4, kSetBytes);
        if (sensible(s))
            s.known = true, s.heard = now, g_theirs[from] = s;
    }
    void forget(int player)
    {
        for (int p = 0; p < sa_net::kMaxPlayers; ++p)
            if (player < 0 || p == player)
                g_theirs[p] = {};
    }
    std::string report()
    {
        const Song s = playing();
        return sa_str::fmt<128>(" song=%d,%d,%d off=%d,%d,%d", static_cast<int>(static_cast<int8_t>(s.set[kSetStation])), s.whole(kSetCurrent), s.whole(kSetPlayed), g_offMs, g_starts, g_leadMs);
    }

    void hearDriver(uint8_t driver, double now, int player, double theirNow)
    {
        static double next = 0, forgetUntil = 0, otherSince = 0;
        g_rides = driver != 0;
        if (g_rides)
            forgetUntil = now + 2000.0;
        // The game goes on with the last station when the player changes cars within a minute. A friend's is not this player's own.
        if (now < forgetUntil)
            sa_guest::wr32(n::kRadio + n::kRadioLast, 0xFFFFFFFFu);
        const uint8_t here = g_rides ? station() : uint8_t{0};
        if (here && player >= 0 && player < sa_net::kMaxPlayers && follow(driver, g_theirs[player], now, theirNow)) // [sa fork]
            return void(otherSince = 0);
        if (!here || here == driver)
            otherSince = now;
        else if (driver < sa_net::kRadioOff && player >= 0 && now - otherSince < kSongComesMs) // [sa fork] their song is on its way
            return;
        if (!here || here == driver || now < next || static_cast<int32_t>(rd32(n::kRadio + n::kRadioAsked)) >= 0)
            return;
        next = now + 500.0;
        run(kSetRadio, {i(driver - 1)}); // the command counts from 0
    }
}

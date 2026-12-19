// [sa] Online co-op story missions: see sa_coopstory.h.
#include "game/sa_coopstory.h"
#include "game/sa_coopstory_core.h"

#include "game/sa_addr.h"
#include "game/sa_guest.h"
#include "game/sa_script.h"
#include "game/sa_trainer.h"

#include "runtime/ps2_control.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace gtasa::coopstory
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        constexpr int kEveryMs = 500, kHostQuietMs = 3000, kSkipPulse = 8, kEndQuietFrames = 20;
        constexpr uint32_t kOffScriptIp = 0x14, kScriptIsMission = 0xDC;
        constexpr uint16_t kOpLaunchMission = 0x0417, kOpLoadCutscene = 0x02E4, kOpStartCutscene = 0x02E7, kOpClearCutscene = 0x02EA;

        const uint8_t *ram() { return trainer::guestRam(); }
        bool span(uint32_t a, uint32_t n) { return ram() && sa_guest::inSpan(a, n); }
        uint32_t r32(uint32_t a) { return span(a, 4) ? sa_guest::load<uint32_t>(ram(), a, true) : 0u; }
        uint16_t r16(uint32_t a)
        {
            uint16_t v = 0;
            if (span(a, 2))
                std::memcpy(&v, ram() + a, 2);
            return v;
        }

        std::mutex g_mu;
        std::atomic<bool> g_onlineA{false}, g_joinedA{false};
        // the session (net thread)
        bool g_online = false, g_host = false;
        int g_myId = -1;
        std::set<int> g_players;
        float g_pos[3] = {};
        // this game's own story (game thread, g_mu)
        struct Local
        {
            int16_t mission = -1;
            uint32_t missionSeq = 0, cutSeq = 0;
            bool inCut = false, sawThread = false;
            uint8_t ended = 0;
            char cutName[9] = {};
            int quiet = 0; // frames with no mission thread and ONMISSION clear
        } L;
        SkipVote g_vote; // the host's
        bool g_dirty = false;
        uint32_t g_skipCut = 0; // the host's game: the cutscene its vote passed for; Cross is pulsed until it ends (game thread)
        int g_skipTick = 0;
        Edge g_cross;
        std::atomic<bool> g_voteRequest{false}; // `coopstory vote`
        // a joiner: the host's last state, and what this game did about it
        StateMsg H{};
        bool g_heard = false;
        Clock::time_point g_heardAt{};
        uint32_t g_myVoteCut = 0;
        struct Applied
        {
            uint32_t missionSeq = 0, frozenCut = 0;
            uint8_t ended = 0, votes = 0xFF;
            bool first = true;
        } A;
        uint8_t g_hostShownVotes = 0xFF;
        Clock::time_point g_sentAt{};
        uint32_t g_sent = 0, g_received = 0, g_votesIn = 0;

        bool missionThread()
        {
            uint32_t s = r32(addr::kActiveScripts);
            for (int i = 0; i < 100 && span(s, 0xE0); ++i, s = r32(s))
                if (ram()[s + kScriptIsMission])
                    return true;
            return false;
        }
        bool onMissionVar()
        {
            const uint32_t ofs = r32(addr::kOnMissionOfsVar);
            return ofs > 8 && ofs < 0x20000 && r32(addr::kScriptSpace + ofs) != 0;
        }
        int playersLocked() { return (int)g_players.size(); }
        bool sharedCutLocked()
        {
            if (!g_online)
                return false;
            if (g_host)
                return L.inCut && playersLocked() > 1;
            return g_heard && (H.flags & kInCutscene) && Clock::now() - g_heardAt < std::chrono::milliseconds(kHostQuietMs);
        }
        std::string cutLabel(const char *name) { return name[0] ? std::string(name) : std::string("the cutscene"); }

        // this game's CJ to (x, y, z) (game thread jobs)
        void teleport(float x, float y, float z)
        {
            script::call(0x01F5, {script::Arg::integer(0), script::Arg::out()}, [=](const script::Result &r) {
                if (!r.ok || r.out.empty())
                    return;
                script::call(0x00A1, {script::Arg::integer(r.out[0].asInt()), script::Arg::real(x), script::Arg::real(y), script::Arg::real(z)},
                             [](const script::Result &) {});
            });
        }
        void control(bool on)
        {
            script::call(0x01B4, {script::Arg::integer(0), script::Arg::integer(on ? 1 : 0)}, [](const script::Result &) {});
        }
        void besideHostLocked()
        {
            float x = H.x, y = H.y;
            besideHost(g_myId, H.x, H.y, x, y);
            teleport(x, y, H.z + 0.5f);
        }

        // once per game frame (game thread)
        void frame()
        {
            std::lock_guard<std::mutex> lock(g_mu);
            if (!g_online && !A.frozenCut && L.mission < 0)
                return;
            // this game's own mission: over once its thread is gone and ONMISSION is clear for a moment
            if (L.mission >= 0)
            {
                const bool thread = missionThread();
                L.sawThread |= thread;
                L.quiet = (!thread && !onMissionVar() && L.sawThread) ? L.quiet + 1 : 0;
                if (L.quiet >= kEndQuietFrames)
                {
                    std::fprintf(stderr, "[coopstory] mission %d ended\n", L.mission);
                    L.mission = -1, L.sawThread = false, L.quiet = 0, ++L.ended, g_dirty = true;
                    if (L.inCut)
                        L.inCut = false;
                }
            }
            if (g_online && g_host)
            {
                if (L.inCut && playersLocked() > 1)
                {
                    g_vote.keepOnly(g_players);
                    if (g_vote.passNow(playersLocked()))
                    {
                        g_skipCut = L.cutSeq, g_skipTick = 0, g_dirty = true;
                        std::fprintf(stderr, "[coopstory] skip vote passed (%d/%d): skipping %s\n", g_vote.votes(), votesNeeded(playersLocked()), L.cutName);
                        trainer::showToast("Skip vote passed: skipping the cutscene");
                    }
                    else if (g_vote.votes() != g_hostShownVotes && g_vote.votes() > 0 && !g_vote.passed())
                        trainer::showToast("Skip " + cutLabel(L.cutName) + "? " + std::to_string(g_vote.votes()) + "/" +
                                               std::to_string(votesNeeded(playersLocked())) + " voted. Cross: vote to skip",
                                           4.0f);
                    g_hostShownVotes = (uint8_t)g_vote.votes();
                }
                else
                    g_hostShownVotes = 0xFF;
                return;
            }
            // a joiner: follow the host's story
            const bool hostThere = g_online && g_heard && Clock::now() - g_heardAt < std::chrono::milliseconds(kHostQuietMs);
            if (!hostThere)
            {
                if (A.frozenCut)
                {
                    control(true);
                    A.frozenCut = 0;
                    std::fprintf(stderr, "[coopstory] the host is gone: control back\n");
                }
                if (!g_online)
                    A = Applied{}, g_heard = false;
                return;
            }
            if (A.first) // what the host did before this game joined (its offline opening missions too) is not news
                A.missionSeq = H.missionSeq, A.ended = H.ended;
            if (H.missionSeq != A.missionSeq)
            {
                A.missionSeq = H.missionSeq;
                if ((H.flags & kOnMission) && H.mission >= 0)
                {
                    std::fprintf(stderr, "[coopstory] the host started mission %d: beside the host\n", H.mission);
                    trainer::showToast("The host started a story mission: you play it together", 5.0f);
                    besideHostLocked();
                }
            }
            A.first = false;
            if (H.ended != A.ended)
            {
                A.ended = H.ended;
                trainer::showToast("The host's mission is over", 4.0f);
            }
            if ((H.flags & kInCutscene) && H.cutSeq != A.frozenCut)
            {
                char name[9] = {};
                std::memcpy(name, H.cutName, 8);
                std::fprintf(stderr, "[coopstory] the host's cutscene %s (#%u): controls held\n", name, H.cutSeq);
                if (!A.frozenCut)
                    control(false);
                A.frozenCut = H.cutSeq, A.votes = 0xFF;
                trainer::showToast("The host's cutscene is playing. Cross: vote to skip", 5.0f);
            }
            else if (!(H.flags & kInCutscene) && A.frozenCut)
            {
                std::fprintf(stderr, "[coopstory] the host's cutscene ended: control back, beside the host\n");
                control(true);
                A.frozenCut = 0;
                besideHostLocked();
            }
            if (A.frozenCut && H.votes != A.votes)
            {
                A.votes = H.votes;
                if (H.votes > 0)
                    trainer::showToast("Skip the cutscene? " + std::to_string(H.votes) + "/" + std::to_string(H.needed) + " voted" +
                                           (g_myVoteCut == H.cutSeq ? "" : ". Cross: vote to skip"),
                                       4.0f);
            }
        }

        std::string describe()
        {
            std::lock_guard<std::mutex> lock(g_mu);
            char b[512];
            std::snprintf(b, sizeof b,
                          "ok online=%d host=%d me=%d players=%d mission=%d missionSeq=%u inCut=%d cut=%s cutSeq=%u votes=%d/%d passed=%d "
                          "ended=%u | hostState=%d hostMission=%d hostFlags=%u hostCut=%u hostVotes=%u/%u myVote=%u frozen=%u | sent=%u received=%u votesIn=%u",
                          g_online, g_host, g_myId, playersLocked(), L.mission, L.missionSeq, L.inCut, L.cutName[0] ? L.cutName : "-", L.cutSeq,
                          g_vote.votes(), votesNeeded(playersLocked()), g_vote.passed(), L.ended, g_heard, H.mission, H.flags, H.cutSeq, H.votes,
                          H.needed, g_myVoteCut, A.frozenCut, g_sent, g_received, g_votesIn);
            return b;
        }
    }

    void observe(uint32_t script)
    {
        if (!ram() || !span(script, 0xE0))
            return;
        const uint32_t ip = r32(script + kOffScriptIp);
        if (!span(ip, 24))
            return;
        const uint16_t op = r16(ip) & 0x7FFFu;
        if (op != kOpLaunchMission && op != kOpLoadCutscene && op != kOpStartCutscene && op != kOpClearCutscene)
            return;
        std::lock_guard<std::mutex> lock(g_mu);
        const uint8_t *p = ram() + ip + 2;
        switch (op)
        {
        case kOpLaunchMission:
        {
            int32_t idx = -1;
            size_t len = 0;
            if (!intOperand(p, 20, idx, len))
                return;
            L.mission = (int16_t)idx, L.sawThread = false, L.quiet = 0, ++L.missionSeq, g_dirty = true;
            std::fprintf(stderr, "[coopstory] mission %d starts (%s)\n", idx, g_online ? (g_host ? "host: shared" : "joined: own story") : "offline");
            break;
        }
        case kOpLoadCutscene:
            cutsceneName(p, 20, L.cutName);
            break;
        case kOpStartCutscene:
            L.inCut = true, ++L.cutSeq, g_dirty = true;
            g_vote.begin(L.cutSeq);
            std::fprintf(stderr, "[coopstory] cutscene %s starts (#%u)%s\n", L.cutName[0] ? L.cutName : "?", L.cutSeq,
                         g_online && g_host && playersLocked() > 1 ? ": skipping is a vote" : "");
            break;
        case kOpClearCutscene:
            if (L.inCut)
                std::fprintf(stderr, "[coopstory] cutscene %s ends (#%u)\n", L.cutName[0] ? L.cutName : "?", L.cutSeq);
            L.inCut = false, g_dirty = true;
            break;
        default:
            break;
        }
    }

    void padFilter(uint16_t &btns, uint16_t crossMask)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_skipCut && (!L.inCut || L.cutSeq != g_skipCut))
            g_skipCut = 0; // that cutscene is over
        if (g_skipCut)
        {
            // the host's skip: Cross pressed and released again and again until the cutscene ends (a press too early in a
            // cutscene is ignored by the game, seen live: INTRO1B played its whole 80 s after one press)
            if (g_skipTick++ % (2 * kSkipPulse) < kSkipPulse)
                btns &= (uint16_t)~crossMask;
            else
                btns |= crossMask;
            g_cross.down = true;
            return;
        }
        const bool asked = g_voteRequest.exchange(false);
        if (!sharedCutLocked())
        {
            g_cross.press(btns, crossMask);
            return;
        }
        if (g_cross.press(btns, crossMask) || asked)
        {
            if (g_host)
            {
                if (g_vote.add(g_myId, L.cutSeq))
                    g_dirty = true, std::fprintf(stderr, "[coopstory] the host votes to skip (%d)\n", g_vote.votes());
            }
            else if (g_myVoteCut != H.cutSeq)
            {
                g_myVoteCut = H.cutSeq;
                std::fprintf(stderr, "[coopstory] this player votes to skip the host's cutscene #%u\n", H.cutSeq);
                trainer::showToast("You voted to skip", 3.0f);
            }
        }
        btns |= crossMask; // the game does not see it: a vote, not a skip
    }

    bool holdOwnStory() { return g_joinedA.load(std::memory_order_relaxed); }

    void netTick(bool online, bool host, int myId, const std::set<int> &players, float x, float y, float z, std::vector<Packet> &out)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (online != g_online || host != g_host)
            g_myVoteCut = 0, g_heard = false;
        g_online = online, g_host = host, g_myId = myId, g_players = players;
        g_onlineA.store(online && myId >= 0, std::memory_order_relaxed);
        g_joinedA.store(online && !host && myId >= 0, std::memory_order_relaxed);
        g_pos[0] = x, g_pos[1] = y, g_pos[2] = z;
        if (!online || myId < 0)
            return;
        const auto now = Clock::now();
        const bool due = now - g_sentAt >= std::chrono::milliseconds(kEveryMs);
        if (host)
        {
            if (!due && !g_dirty)
                return;
            StateMsg s{};
            s.sub = kSubState;
            s.flags = (uint8_t)((L.mission >= 0 ? kOnMission : 0) | (L.inCut ? kInCutscene : 0) | (g_skipCut || g_vote.passed() ? kSkipping : 0));
            s.mission = L.mission, s.missionSeq = L.missionSeq, s.cutSeq = L.cutSeq;
            s.votes = (uint8_t)g_vote.votes(), s.needed = (uint8_t)votesNeeded((int)players.size()), s.ended = L.ended;
            s.x = x, s.y = y, s.z = z;
            std::memcpy(s.cutName, L.cutName, 8);
            Packet p(sizeof s);
            std::memcpy(p.data(), &s, sizeof s);
            out.push_back(std::move(p));
            g_dirty = false, g_sentAt = now, ++g_sent;
            return;
        }
        // a joiner: its vote, again and again while the cutscene runs (a lost one is sent again)
        if (due && g_heard && (H.flags & kInCutscene) && g_myVoteCut == H.cutSeq && g_myVoteCut)
        {
            VoteMsg v{};
            v.sub = kSubVote, v.cutSeq = g_myVoteCut;
            Packet p(sizeof v);
            std::memcpy(p.data(), &v, sizeof v);
            out.push_back(std::move(p));
            g_sentAt = now, ++g_sent;
        }
    }

    void netReceived(int from, const uint8_t *body, size_t n)
    {
        if (n < 1)
            return;
        std::lock_guard<std::mutex> lock(g_mu);
        ++g_received;
        if (g_host && body[0] == kSubVote && n >= sizeof(VoteMsg))
        {
            VoteMsg v;
            std::memcpy(&v, body, sizeof v);
            if (g_vote.add(from, v.cutSeq))
            {
                ++g_votesIn, g_dirty = true;
                std::fprintf(stderr, "[coopstory] player %d votes to skip (%d/%d)\n", from, g_vote.votes(), votesNeeded(playersLocked()));
            }
            return;
        }
        if (!g_host && from == 0 && body[0] == kSubState && n >= sizeof(StateMsg))
        {
            std::memcpy(&H, body, sizeof H);
            g_heard = true, g_heardAt = Clock::now();
        }
    }

    void install()
    {
        trainer::addFrameCallback(frame);
        ps2control::addCommand("coopstory", [](const std::string &args, ps2control::Reply reply) {
            if (args == "vote")
            {
                g_voteRequest.store(true);
                return reply("ok vote asked (counted at the next pad poll while a shared cutscene runs)");
            }
            reply(describe());
        });
    }
}

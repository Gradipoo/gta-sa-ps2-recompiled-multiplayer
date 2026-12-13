// [sa] Unit test of the CLEO+ commands (src/game/sa_cleo_plus.cpp) over a fake Env: no game, no disc.
// Built and run by tools/cleo_plus_check.py.
#include "game/sa_addr.h"
#include "game/sa_cleo_holds.h"
#include "game/sa_cleo_plus.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

using namespace gtasa::cleo::plus;
namespace fs = std::filesystem;

namespace
{
    int g_fails = 0, g_checks = 0;
    void check(bool ok, const char *what, const std::string &detail = {})
    {
        ++g_checks;
        std::printf("%s %s%s%s\n", ok ? "ok  " : "FAIL", what, detail.empty() ? "" : ": ", detail.c_str());
        if (!ok)
            ++g_fails;
    }
    uint32_t floatBits(float f) { uint32_t v; std::memcpy(&v, &f, 4); return v; }
    float flt(uint32_t v) { float f; std::memcpy(&f, &v, 4); return f; }

    // operands are plain values: numbers go in `in`, outputs land in `out`; texts in `txt`
    struct Fake : Env
    {
        std::vector<uint32_t> in;
        std::vector<std::string> txt;
        std::map<size_t, uint32_t> out;
        std::map<size_t, std::string> outTxt;
        std::map<uint32_t, uint32_t> mem;
        std::map<std::pair<char, uint32_t>, std::array<float, 3>> ents;
        std::vector<uint32_t> labels;
        std::map<uint32_t, std::vector<uint32_t>> tail; // offset -> SWITCH_CONTINUED operand values
        fs::path dir;
        bool condSet = false, condVal = false, down = false, pad = false;
        int64_t jumpedTo = -1;
        uint32_t nextOff = 100;
        uint64_t fr = 1;
        size_t count() const override { return in.size(); }
        bool num(size_t i, uint32_t &v) override { if (i >= in.size()) return err = "no operand", false; v = in[i]; return true; }
        bool text(size_t i, std::string &t) override { if (i >= txt.size()) return err = "no text", false; t = txt[i]; return true; }
        bool store(size_t i, uint32_t v) override { out[i] = v; return true; }
        bool storeText(size_t i, const std::string &t) override { outTxt[i] = t; return true; }
        uint32_t label(size_t i) override { return i < labels.size() ? labels[i] : 0; }
        void cond(bool r) override { condSet = true; condVal = r; }
        bool jump(uint32_t off) override { jumpedTo = off; return true; }
        uint32_t next() const override { return nextOff; }
        bool operandsAt(uint32_t off, uint16_t, std::vector<uint32_t> &vals, uint32_t &len) override
        {
            auto it = tail.find(off);
            if (it == tail.end())
                return false;
            vals = it->second;
            len = 50;
            return true;
        }
        bool resolve(const std::string &rel, bool, fs::path &o) override { if (rel.find("..") != std::string::npos) return false; o = dir / rel; return true; }
        bool keyDown(uint32_t) override { return down; }
        bool padInUse() override { return pad; }
        uint64_t frame() const override { return fr; }
        bool entityPos(char k, uint32_t h, float p[3]) override
        {
            auto it = ents.find({k, h});
            if (it == ents.end())
                return false;
            for (int i = 0; i < 3; ++i)
                p[i] = it->second[i];
            return true;
        }
        uint32_t rd32(uint32_t a) override { auto it = mem.find(a); return it == mem.end() ? 0 : it->second; }
        void reset() { in.clear(); txt.clear(); out.clear(); outTxt.clear(); labels.clear(); condSet = false; condVal = false; jumpedTo = -1; err.clear(); }
    };

    // what a stopped script gives back (src/game/sa_cleo_holds.h)
    void testHolds()
    {
        using namespace gtasa::cleo::holds;
        constexpr uint32_t kPlayer = 1, kNone = ~0u;
        const auto ids = [](Held h) {
            std::string t;
            for (const Undo &u : h.release())
            {
                char b[16];
                std::snprintf(b, sizeof b, "%04X", u.id);
                t += (t.empty() ? "" : " ") + std::string(b);
                for (uint32_t a : u.args)
                    t += "," + std::to_string(static_cast<int32_t>(a));
            }
            return t;
        };
        const auto did = [&](Held &h, uint16_t id, std::vector<uint32_t> v, uint32_t out = kNone) { h.note(changeOf(id, v, out, kPlayer)); };
        Held h;
        did(h, 0x08D4, {0, 0, 0, 1, 1, 1, 1}, 1);
        did(h, 0x01B4, {0, 0});
        check(ids(h) == "01B4,0,1 08DA,1", "an open menu and locked controls are given back, the newest first", ids(h));
        did(h, 0x08DA, {1});
        did(h, 0x01B4, {0, 1});
        check(ids(h).empty(), "what the script gave back itself is not undone again", ids(h));
        did(h, 0x04D7, {kPlayer, 1});
        did(h, 0x04D7, {9, 1});
        check(ids(h) == "04D7,1,0", "a frozen player is freed, another ped is left as it is", ids(h));
        did(h, 0x0575, {kPlayer, 0});
        check(ids(h).empty(), "the other form of the command frees the same player", ids(h));
        did(h, 0x02A3, {1});
        did(h, 0x016A, {500, 0});
        did(h, 0x015D, {0});
        did(h, 0x015F, {0, 0, 0, 0, 0, 0});
        did(h, 0x0160, {0, 0, 0, 2});
        check(ids(h) == "02EB 015D,1065353216 016A,500,1 02A3,0", "camera (once), stopped time, faded screen, black bars", ids(h));
        did(h, 0x015A, {});
        did(h, 0x015D, {floatBits(0.5f)});
        did(h, 0x016A, {0, 1});
        did(h, 0x02A3, {0});
        check(ids(h).empty(), "restored camera, slow motion, faded in: nothing held", ids(h));
        did(h, 0x08D4, {}, kNone);
        check(ids(h).empty(), "a menu that was not made is not held", ids(h));
        did(h, 0x01B4, {0, 0});
        h.givenBack(changeOf(0x01B4, {0, 1}, kNone, kPlayer)); // another script
        check(ids(h).empty(), "controls another script gave back are not held any more", ids(h));
        check(!about(0x00E1) && about(0x08D4), "a button test is no such command");
    }
}

int main()
{
    Fake f;
    State st;
    f.dir = fs::temp_directory_path() / "cleo_plus_test";
    fs::remove_all(f.dir);
    fs::create_directories(f.dir);

    // ---- switch: 3 cases in the first line, 9 in a continuation, 75 maximum
    auto sw = [&](int32_t value, uint32_t count, bool def) {
        f.reset();
        f.in = {static_cast<uint32_t>(value), count, def ? 1u : 0u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        f.labels.assign(18, 0);
        f.labels[3] = 900; // default
        const uint32_t cv[] = {10, 20, 30, 40, 50, 60, 70};
        for (int k = 0; k < 7; ++k)
        {
            f.in[4 + 2 * k] = k < static_cast<int>(count) ? cv[k] : static_cast<uint32_t>(-1);
            f.labels[5 + 2 * k] = 1000 + 10 * k;
        }
        f.tail.clear();
        std::vector<uint32_t> t;
        for (int k = 0; k < 9; ++k) { t.push_back(100 + 10 * k); t.push_back(static_cast<uint32_t>(-(2000 + 10 * k))); }
        f.tail[100] = t;
        f.nextOff = 100;
        return run(f, st, 0x0871);
    };
    check(sw(20, 3, true) == Res::Jumped && f.jumpedTo == 1010, "switch: second case", std::to_string(f.jumpedTo));
    check(sw(99, 3, true) == Res::Jumped && f.jumpedTo == 900, "switch: default label", std::to_string(f.jumpedTo));
    check(sw(99, 3, false) == Res::Jumped && f.jumpedTo == 100, "switch: no match, no default: after the table", std::to_string(f.jumpedTo));
    check(sw(120, 12, true) == Res::Jumped && f.jumpedTo == 2020, "switch: case in the SWITCH_CONTINUED line (negative label)", std::to_string(f.jumpedTo));
    check(sw(99, 12, false) == Res::Jumped && f.jumpedTo == 150, "switch: no match skips the continuation line", std::to_string(f.jumpedTo));
    check(sw(0, 76, true) == Res::Fail, "switch: 76 cases refused");
    check(sw(0, 12, true) == Res::Jumped, "switch: reads one continuation");
    f.tail.clear();
    check(sw(1, 3, true) == Res::Jumped, "switch: 3 cases need no continuation");
    f.reset();
    f.tail.clear();
    f.in.assign(18, 0); f.in[1] = 12; f.labels.assign(18, 0);
    check(run(f, st, 0x0871) == Res::Fail, "switch: continuation missing: stops", f.err);

    // ---- ini
    auto rd = [&](uint16_t id, const std::string &path, const std::string &sec, const std::string &key) {
        f.reset();
        f.txt = {path, sec, key};
        return run(f, st, id);
    };
    auto wr = [&](uint16_t id, uint32_t v, const std::string &path, const std::string &sec, const std::string &key, const std::string &sv = "") {
        f.reset();
        f.in = {v};
        f.txt = {sv, path, sec, key};
        if (id != 0x0AF5)
            f.txt = {"", path, sec, key};
        else
            f.txt = {sv, path, sec, key};
        return run(f, st, id);
    };
    check(wr(0x0AF1, 77, "a.ini", "Menu", "Speed") == Res::Ok && f.condVal, "ini: write int creates the file");
    check(rd(0x0AF0, "a.ini", "menu", "speed") == Res::Ok && f.condVal && f.out[3] == 77, "ini: read int back (section / key any case)");
    check(wr(0x0AF3, floatBits(2.5f), "a.ini", "Menu", "Scale") == Res::Ok, "ini: write float");
    check(rd(0x0AF2, "a.ini", "Menu", "Scale") == Res::Ok && flt(f.out[3]) == 2.5f, "ini: read float");
    check(wr(0x0AF5, 0, "a.ini", "Other", "Name", "hello") == Res::Ok, "ini: write string in a new section");
    check(rd(0x0AF4, "a.ini", "Other", "Name") == Res::Ok && f.outTxt[3] == "hello" && f.condVal, "ini: read string");
    check(wr(0x0AF1, 5, "a.ini", "Menu", "Speed") == Res::Ok && rd(0x0AF0, "a.ini", "Menu", "Speed") == Res::Ok && f.out[3] == 5, "ini: overwrite");
    {
        std::ifstream in(f.dir / "a.ini");
        std::stringstream ss;
        ss << in.rdbuf();
        check(ss.str().find("[Menu]") != std::string::npos && ss.str().find("[Other]") != std::string::npos && ss.str().find("Speed=5") != std::string::npos,
              "ini: file text keeps both sections", ss.str());
    }
    check(rd(0x0AF0, "a.ini", "Menu", "Nope") == Res::Ok && !f.condVal && f.out[3] == 0, "ini: missing key: false, value 0");
    check(rd(0x0AF0, "missing.ini", "Menu", "Speed") == Res::Ok && !f.condVal, "ini: missing file: false");
    check(rd(0x0AF0, "../x.ini", "Menu", "Speed") == Res::Ok && !f.condVal, "ini: path outside the folder: false");

    // ---- lists
    f.reset(); f.in = {0, 0};
    check(run(f, st, 0x0E72) == Res::Ok && f.out[1] == 1, "list: create gives handle 1");
    const uint32_t H = 1;
    for (uint32_t v : {5u, 6u, 7u, 6u})
    {
        f.reset(); f.in = {H, v};
        run(f, st, 0x0E74);
    }
    f.reset(); f.in = {H, 0};
    run(f, st, 0x0E77);
    check(f.out[1] == 4, "list: size 4");
    f.reset(); f.in = {H, 2, 0};
    run(f, st, 0x0E78);
    check(f.out[2] == 7, "list: value by index");
    f.reset(); f.in = {H, 4, 0};
    check(run(f, st, 0x0E78) == Res::Fail, "list: index past the end stops");
    f.reset(); f.in = {H, 6};
    run(f, st, 0x0E75);
    f.reset(); f.in = {H, 0};
    run(f, st, 0x0E77);
    check(f.out[1] == 2, "list: remove value removes every copy", std::to_string(f.out[1]));
    f.reset(); f.in = {H, 0};
    check(run(f, st, 0x0E76) == Res::Ok, "list: remove index");
    f.reset(); f.in = {H};
    run(f, st, 0x0E79);
    f.reset(); f.in = {H, 0};
    run(f, st, 0x0E77);
    check(f.out[1] == 0, "list: reset empties it");
    f.reset(); f.in = {H}; f.txt = {"", "abc"};
    run(f, st, 0x0E7B);
    f.reset(); f.in = {H, 0}; run(f, st, 0x0E7A);
    check(f.outTxt[2] == "abc", "list: string entry");
    f.reset(); f.in = {H};
    run(f, st, 0x0E73);
    f.reset(); f.in = {H, 0};
    check(run(f, st, 0x0E77) == Res::Fail, "list: deleted handle is refused");
    f.reset(); f.in = {99, 0};
    check(run(f, st, 0x0E77) == Res::Fail, "list: unknown handle is refused");
    for (int i = 0; i < 70; ++i)
    {
        f.reset(); f.in = {0, 0};
        if (run(f, st, 0x0E72) == Res::Fail)
        {
            check(i == 64, "list: 64 lists at most", std::to_string(i));
            break;
        }
    }

    // ---- distances
    f.ents[{'c', 1}] = {0, 0, 0};
    f.ents[{'v', 2}] = {3, 4, 0};
    f.ents[{'j', 3}] = {0, 0, 10};
    auto loc = [&](uint16_t id, std::vector<uint32_t> in) { f.reset(); f.in = in; run(f, st, id); return f.condVal; };
    check(loc(0x0EEA, {1, floatBits(3), floatBits(4), floatBits(0), floatBits(5)}), "locate char to coords: inside (5.0 <= 5.0)");
    check(!loc(0x0EEA, {1, floatBits(3), floatBits(4), floatBits(0), floatBits(4.9f)}), "locate char to coords: outside");
    check(!loc(0x0EEA, {7, 0, 0, 0, floatBits(50)}), "locate char to coords: not a live ped is false");
    check(loc(0x0EEB, {2, floatBits(3), floatBits(4), floatBits(1), floatBits(1.5f)}), "locate car to coords");
    check(loc(0x0EE5, {1, 2, floatBits(5)}), "locate char to car");
    check(!loc(0x0EE5, {1, 2, floatBits(4.9f)}), "locate char to car outside");
    check(loc(0x0EE6, {1, 3, floatBits(10)}), "locate char to object");
    check(loc(0x0EE7, {2, 3, floatBits(11.7f)}) && !loc(0x0EE7, {2, 3, floatBits(11.0f)}), "locate car to object");
    check(loc(0x0EE9, {3, 3, floatBits(0)}), "locate object to object (itself)");
    check(!loc(0x0EE4, {1, 9, floatBits(100)}), "locate char to char: second not live");
    for (int i = 0; i < 3; ++i)
        f.mem[gtasa::addr::kCameraMatrix + 0x30u + 4u * i] = floatBits(i == 0 ? 10.0f : 0.0f);
    check(loc(0x0EBE, {floatBits(10), floatBits(0), floatBits(0), floatBits(1)}) && !loc(0x0EBE, {floatBits(20), floatBits(0), floatBits(0), floatBits(1)}), "locate camera");

    // ---- state reads
    f.mem[gtasa::addr::kClockHours] = 0x1234u;
    f.reset(); f.in = {0}; run(f, st, 0x0E40);
    check(f.out[0] == 0x34, "current hour is the clock byte", std::to_string(f.out[0]));
    f.mem[gtasa::addr::kOnMissionOfsVar] = 0x40;
    f.mem[gtasa::addr::kScriptSpace + 0x40] = 0;
    check(!loc(0x0E1D, {}), "is on mission: 0 is false");
    f.mem[gtasa::addr::kScriptSpace + 0x40] = 1;
    check(loc(0x0E1D, {}), "is on mission: 1 is true");
    check(!loc(0x0E25, {}) && !loc(0x0EB7, {}), "cutscene tests answer false");
    f.pad = false;
    check(!loc(0x0A4B, {}), "using a joypad: false after the keyboard / mouse");
    f.pad = true;
    check(loc(0x0A4B, {}), "using a joypad: true after the gamepad");
    f.reset(); f.in = {0, 77}; f.txt = {"SomePlugin.asi", ""}; run(f, st, 0x0EFE);
    check(!f.condVal && f.out[1] == 0, "a loaded PC library: none, false and 0");
    testHolds();
    int hits = 0;
    for (int i = 0; i < 2000; ++i)
        hits += loc(0x0E4D, {30}) ? 1 : 0;
    check(hits > 450 && hits < 750, "random percent 30 hits about 30 %", std::to_string(hits));
    check(!loc(0x0E4D, {0}) && loc(0x0E4D, {100}), "random percent 0 never, 100 always");
    f.reset(); f.in = {7, 10, 20, 0}; run(f, st, 0x0EBC);
    const uint32_t r1 = f.out[3];
    f.reset(); f.in = {7, 10, 20, 0}; run(f, st, 0x0EBC);
    check(f.out[3] == r1 && r1 >= 10 && r1 < 20, "random with seed: same seed, same value, inside the range", std::to_string(r1));

    // ---- key edge: a key held over frames is "just pressed" once
    f.down = false; f.fr = 10;
    check(!loc(0x0E3D, {0x41}), "key: up");
    f.down = true; f.fr = 11;
    check(loc(0x0E3D, {0x41}), "key: pressed this frame");
    check(loc(0x0E3D, {0x41}), "key: same frame, same answer");
    f.fr = 12;
    check(!loc(0x0E3D, {0x41}), "key: still held next frame is not new");
    f.down = false; f.fr = 13; loc(0x0E3D, {0x41});
    f.down = true; f.fr = 14;
    check(loc(0x0E3D, {0x41}), "key: pressed again");
    f.reset();
    check(run(f, st, 0x0FFF) == Res::NotMine, "unknown id is not mine");

    fs::remove_all(f.dir);
    std::printf("%d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

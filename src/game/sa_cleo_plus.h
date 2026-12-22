// [sa] CLEO+ and plug-in commands run by the host (sa_cleo_plus_opcodes.inc; and CLEO's SCAN_STRING): switch tables, ini files, lists, distance tests,
// a few game-state reads. Kept out of sa_cleo.cpp: that file hands each command to run() through an Env (its operands, its
// variables, its mod folder); this file knows nothing about threads. Docs: docs/CLEO.md "CLEO+ and plug-in commands".
// Nothing here calls PC code; files stay inside the mod folder (Env::resolve), 1 MB each. The commands about people, cars, tasks and
// memory are in sa_cleo_ext.cpp (runExt); memory means the script's own blocks and the table of sa_cleo_memshim.h, nothing else.
#pragma once

#include "game/sa_cleo_memshim.h"
#include "game/sa_wideids.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace gtasa::cleo::plus
{
    constexpr size_t kMaxFileBytes = 0x7FFFFFFFu; // the biggest file a script may load, read or write: a script's file positions are signed 32-bit numbers
    // what one command of a script can see and do (implemented in sa_cleo.cpp over a thread and its decoded operands)
    class Env
    {
    public:
        virtual ~Env() = default;
        std::string err; // set by a failing call here or in run()
        virtual size_t count() const = 0;                          // operands
        virtual bool num(size_t i, uint32_t &v) = 0;               // a number operand (an int or the bits of a float)
        virtual bool text(size_t i, std::string &t) = 0;           // a text operand (literal or string variable)
        virtual bool store(size_t i, uint32_t v) = 0;              // an output variable
        virtual bool storeText(size_t i, const std::string &t) = 0;
        virtual uint32_t label(size_t i) = 0;                      // a label operand as a file offset
        virtual void cond(bool r) = 0;                             // the command's condition result (the NOT flag is applied)
        virtual bool jump(uint32_t offset) = 0;                    // continue at offset (inside the script file)
        virtual uint32_t next() const = 0;                         // offset after this command
        virtual bool operandsAt(uint32_t offset, uint16_t id, std::vector<uint32_t> &vals, uint32_t &len) = 0; // numbers of the command there
        // file inside the mod folder (never outside); forWrite: it may not exist yet
        virtual bool resolve(const std::string &rel, bool forWrite, std::filesystem::path &out) = 0;
        virtual bool keyDown(uint32_t vk) = 0;
        virtual bool padInUse() = 0;                               // the player used a gamepad or the touch pad last, not the keyboard / mouse
        virtual uint64_t frame() const = 0;
        virtual bool entityPos(char kind, uint32_t handle, float p[3]) = 0; // false: not a live entity
        virtual uint32_t rd32(uint32_t guestAddr) = 0;             // 0 outside guest RAM
        virtual memshim::Guest guest() { return {}; }              // the game's memory (sa_cleo_ext.cpp)
        virtual bool memory(uint32_t, uint32_t, uint32_t, uint32_t &, bool) { return err = "no memory here", false; } // base, offset, size, value, write
        virtual uint64_t serial() const { return 0; }              // the script's number
        virtual bool library(const std::string &, uint32_t &h) { h = 0; return false; } // GET_LOADED_LIBRARY: the parts this build stands in for

        // What the game has to do for a command (Res::Call): one script command, or a function of the game (fn). Then, `then`.
        struct Forward
        {
            enum Then { Nothing, Blocked, Keep, Needed } then = Nothing; // Blocked: 0D3A's answer; Keep: the new object outlives a mission;
                                                                         // Needed: the script owns `handle` of `kind` now
            uint16_t id = 0;
            uint32_t fn = 0;
            std::vector<uint32_t> args;
            int out = -1;       // the operand that takes the command's result
            char kind = 0;      // Needed, and what a creation makes
            uint32_t handle = 0;
        } forward;
    };

    struct List
    {
        std::vector<uint32_t> nums;
        std::vector<std::string> strs;
    };
    struct Lists // of all scripts: one script may hand its list to another (a handle in a variable)
    {
        struct Slot
        {
            List list;
            uint64_t owner = 0; // the script that made it, 0 = free
        };
        std::vector<Slot> slots; // handle = index + 1
        void release(uint64_t owner); // the script ended
    };
    struct State // one per script thread
    {
        std::shared_ptr<Lists> lists = std::make_shared<Lists>();
        uint64_t owner = 1;
        uint32_t rng = 0x2545F491u;
        uint64_t keyFrame[256] = {};
        bool keyPrev[256] = {}, keyNow[256] = {};
    };

    enum class Res
    {
        Ok,     // done, continue after the command
        Jumped, // done, Env::jump was called
        Fail,   // the script stops with Env::err
        Call,   // the game does Env::forward, then the script goes on after the command
        NotMine // the id is not a command of this file
    };
    inline float bitsF(uint32_t v) { float f; std::memcpy(&f, &v, 4); return f; }
    inline uint32_t fBits(float f) { uint32_t v; std::memcpy(&v, &f, 4); return v; }
    Res run(Env &e, State &st, uint16_t id);
    Res runExt(Env &e, State &st, uint16_t id); // sa_cleo_ext.cpp; run() asks it last
    void forgetAll();                           // a game was loaded: the numbers scripts kept for people and cars mean nothing now
    inline uint32_t modelRecord(const memshim::Guest &g, uint32_t id) { return id < wideids::kModelSlots ? g.get<uint32_t>(wideids::kModelInfoPtrs + 4 * id) : 0; } // the game's record of a model, 0 none
    void gangStrengths(const memshim::Guest &g, const float at[3], uint8_t *out); // 17 bytes: the ten gangs' strengths in the zone there, then the zone's dealers and so on
    uint32_t modelByName(const memshim::Guest &g, const std::string &name); // the id of a model the game knows, ~0 none
}

// [sa] CLEO+ and plug-in commands run by the host (sa_cleo_plus_opcodes.inc): switch tables, ini files, lists, distance tests,
// a few game-state reads. Kept out of sa_cleo.cpp: that file hands each command to run() through an Env (its operands, its
// variables, its mod folder); this file knows nothing about threads. Docs: docs/CLEO.md "CLEO+ and plug-in commands".
// Nothing here reads PC memory or calls PC code; files stay inside the mod folder (Env::resolve), 1 MB each.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace gtasa::cleo::plus
{
    constexpr size_t kMaxFileBytes = 1u << 20; // the biggest file a script may load, read or write (scripts, their files, ini files)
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
    };

    struct List
    {
        std::vector<uint32_t> nums;
        std::vector<std::string> strs;
    };
    struct State // one per script thread
    {
        std::vector<List> lists; // handle = index + 1; slot freed by DELETE_LIST (kept empty)
        std::vector<bool> used;
        uint32_t rng = 0x2545F491u;
        uint64_t keyFrame[256] = {};
        bool keyPrev[256] = {}, keyNow[256] = {};
    };

    enum class Res
    {
        Ok,     // done, continue after the command
        Jumped, // done, Env::jump was called
        Fail,   // the script stops with Env::err
        NotMine // the id is not a command of this file
    };
    Res run(Env &e, State &st, uint16_t id);
}

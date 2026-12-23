// The guest RAM a host hook works on. One copy of guest RAM exists, except in the experiment SA_PARDRAW (sa_pardraw.cpp):
// its drawing thread runs guest code, and with it our hooks, on a copy. A hook that keeps the RAM's address in a variable
// declares it as RamPtr: on the drawing thread it then means that copy, everywhere else the game's RAM.
#pragma once

#include <cstdint>

namespace gtasa
{
    inline thread_local uint8_t *t_ramView = nullptr; // null: the game's RAM

    class RamPtr
    {
    public:
        RamPtr &operator=(uint8_t *p)
        {
            m_p = p;
            return *this;
        }
        operator uint8_t *() const { return t_ramView ? t_ramView : m_p; }

    private:
        uint8_t *m_p = nullptr;
    };
}

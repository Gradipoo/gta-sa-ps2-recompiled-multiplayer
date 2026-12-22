// [sa] Mod manager: what the running install (sa_modmgr.cpp) reports to the pages and to `mods status`.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

namespace gtasa::modmgr
{
    struct Progress
    {
        std::atomic<bool> running{false};
        std::atomic<uint64_t> done{0}, total{0}; // bytes unpacked, then mods placed
        std::atomic<int> files{0}, skipped{0};
        std::atomic<bool> cancel{false};
        std::mutex mutex;
        std::string phase, current, source;
        void set(const std::string &p, const std::string &c = {})
        {
            std::lock_guard<std::mutex> lock(mutex);
            phase = p;
            current = c;
        }
        void get(std::string &p, std::string &c, std::string &s)
        {
            std::lock_guard<std::mutex> lock(mutex);
            p = phase;
            c = current;
            s = source;
        }
    };
    Progress &progress();
}

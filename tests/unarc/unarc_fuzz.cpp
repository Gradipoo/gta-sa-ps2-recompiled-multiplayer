// Broken archives against the built-in reader (src/util/unarc.h), for tools/unarc_check.py --fuzz N; built with the address and
// undefined-behaviour checks and SA_UNARC_FUZZ (header checksums not checked).
//   unarc_fuzz RUNS SEED SCRATCH_FILE ARCHIVE...     changes a few bytes of one archive, lists and unpacks it, RUNS times
// A crash or an error of the checks ends it; so does a run that gives an entry more bytes than its size, or takes over 20 s.
#include "util/unarc.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <random>

namespace ua = sa_util::unarc;

int main(int argc, char **argv)
{
    if (argc < 5)
        return 2;
    const long runs = std::atol(argv[1]);
    std::mt19937_64 rnd(std::strtoull(argv[2], nullptr, 10));
    const std::string scratch = argv[3];
    std::vector<std::string> seeds;
    for (int i = 4; i < argc; ++i)
    {
        std::ifstream in(argv[i], std::ios::binary);
        seeds.emplace_back(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    const auto below = [&](size_t n) { return static_cast<size_t>(rnd() % (n ? n : 1)); };
    std::map<int, long> codes;
    for (long r = 0; r < runs; ++r)
    {
        const size_t which = below(seeds.size());
        std::string s = seeds[which];
        const int changes = rnd() & 1 ? 1 : 1 + static_cast<int>(below(6));
        for (int k = 0; k < changes; ++k)
        {
            // near the front or the end (the headers) more often than not
            const size_t span = rnd() & 1 ? s.size() : std::min<size_t>(s.size(), 300);
            size_t at = below(span);
            if (rnd() & 1)
                at = s.size() - 1 - at;
            switch (below(7))
            {
            case 0: s[at] = static_cast<char>(rnd()); break;
            case 1: s[at] ^= static_cast<char>(1u << below(8)); break;
            case 2: s[at] = static_cast<char>(0xFF); break;
            case 3: s[at] = 0; break;
            case 4: s.resize(std::max<size_t>(8, rnd() % 8 ? s.size() - below(std::min<size_t>(s.size(), 40)) : at)); break;
            case 5: s.insert(at, 1 + below(4), static_cast<char>(rnd())); break;
            default:
            {
                const size_t from = below(s.size()), n = std::min({below(64), s.size() - from, s.size() - at});
                s.replace(at, n, s.substr(from, n));
            }
            }
        }
        {
            std::ofstream out(scratch, std::ios::binary | std::ios::trunc);
            out.write(s.data(), static_cast<std::streamsize>(s.size()));
        }
        const auto start = std::chrono::steady_clock::now();
        ua::Archive a;
        ua::Options o;
        o.maxMemory = 32u << 20;
        o.maxEntries = 5000;
        ua::Status st = a.open(scratch, o);
        if (st.ok())
        {
            std::vector<uint64_t> got(a.entries().size());
            uint64_t all = 0;
            const uint64_t skip = rnd() % 4 == 0 ? rnd() : 0; // some entries not wanted
            ua::Archive::Sink k;
            k.want = [&](size_t i) { return !((skip >> (i & 63)) & 1); };
            k.data = [&](size_t i, const uint8_t *p, size_t n) {
                got[i] += n;
                all += n;
                volatile uint8_t x = p[0];
                x = p[n - 1];
                (void)x;
                if (got[i] > a.entries()[i].size)
                {
                    std::fprintf(stderr, "run %ld: more bytes than its size\n", r);
                    std::abort();
                }
                return all < (16u << 20);
            };
            k.done = [&](size_t i) {
                if (got[i] != a.entries()[i].size)
                {
                    std::fprintf(stderr, "run %ld: done with %llu bytes\n", r, static_cast<unsigned long long>(got[i]));
                    std::abort();
                }
                return true;
            };
            st = a.extract(k);
        }
        ++codes[static_cast<int>(st.code)];
        if (!st.ok() && st.text.empty())
            std::abort();
        if (std::chrono::steady_clock::now() - start > std::chrono::seconds(20))
        {
            std::fprintf(stderr, "run %ld (archive %zu): took too long\n", r, which);
            return 1;
        }
    }
    std::printf("%ld broken archives:", runs);
    static const char *names[] = {"read anyway", "damaged", "password", "parts", "unsupported", "memory", "too many", "stopped", "file"};
    for (const auto &[c, n] : codes)
        std::printf(" %s %ld", names[c], n);
    std::printf("\n");
    return 0;
}

// A small RAR writer for tools/unarc_check.py: no program on a free computer writes .rar, so the check makes its own archives and
// lets other readers (7-Zip, unar, when they are installed) confirm that they are right. Not a good packer: a plain greedy matcher.
//
//   make_rar OUT key=value ... -- FILE [NAME] FILE [NAME] ...      (NAME inside the archive)
//     rar=4|5  solid=1  ppmd=1 order=8 memory=2 (MB)  store=1  filter=e8|e9|delta|arm|rgb|audio|e8delta  channels=4
//     block=N (symbols in a block)  password=1  parts=1  headerpassword=1  unicode=1 (RAR 3 names)  version=N  dict=N (RAR 5: 128 KB << N)
//     size=N (the first file says this size)  badcrc=1  link=1 (the first file is a link)  oddfilter=1 (an unknown filter program)
#define private public // the PPMd model is packed with the very model that unpacks
#include "util/unarc_rar.h"
#undef private

#include <cstdio>
#include <map>
#include <queue>

using namespace sa_util;
using namespace sa_util::unarc;
using Buf = std::vector<uint8_t>;

static std::map<std::string, std::string> g_opt;
static int numberOf(const char *k, int d = 0) { return g_opt.count(k) ? std::atoi(g_opt[k].c_str()) : d; }

struct BitOut
{
    Buf out;
    unsigned used = 8; // bits used in the last byte
    void put(uint32_t v, unsigned n)
    {
        while (n--)
        {
            if (used == 8)
            {
                out.push_back(0);
                used = 0;
            }
            out.back() |= static_cast<uint8_t>(((v >> n) & 1) << (7 - used++));
        }
    }
    void align() { used = 8; }
};

// code lengths (at most 15) for the counts, then the codes
struct CodeSet
{
    std::vector<uint8_t> len;
    std::vector<uint32_t> code;
    void build(std::vector<uint32_t> n)
    {
        size_t used = 0;
        for (uint32_t v : n)
            used += v != 0;
        for (size_t i = 0; used < 2 && i < n.size(); ++i) // a complete code has two; 7-Zip takes no empty one
            if (!n[i])
            {
                n[i] = 1;
                ++used;
            }
        for (;;)
        {
            len.assign(n.size(), 0);
            struct Node { uint64_t w; int a, b; };
            std::vector<Node> t;
            std::priority_queue<std::pair<uint64_t, int>, std::vector<std::pair<uint64_t, int>>, std::greater<>> q;
            std::vector<int> sym;
            for (size_t i = 0; i < n.size(); ++i)
                if (n[i])
                {
                    q.push({n[i], static_cast<int>(t.size())});
                    t.push_back({n[i], -1, static_cast<int>(i)});
                }
            if (t.empty())
                break;
            while (q.size() > 1)
            {
                const auto a = q.top(); q.pop();
                const auto b = q.top(); q.pop();
                q.push({a.first + b.first, static_cast<int>(t.size())});
                t.push_back({a.first + b.first, a.second, b.second});
            }
            unsigned most = 0;
            std::vector<std::pair<int, unsigned>> walk = {{static_cast<int>(t.size()) - 1, 0}};
            while (!walk.empty())
            {
                const auto [i, d] = walk.back();
                walk.pop_back();
                if (t[static_cast<size_t>(i)].a < 0)
                {
                    len[static_cast<size_t>(t[static_cast<size_t>(i)].b)] = static_cast<uint8_t>(d);
                    most = std::max(most, d);
                    continue;
                }
                walk.push_back({t[static_cast<size_t>(i)].a, d + 1});
                walk.push_back({t[static_cast<size_t>(i)].b, d + 1});
            }
            if (most <= 15)
                break;
            for (uint32_t &v : n)
                v = v ? v / 2 + 1 : 0;
        }
        code.assign(n.size(), 0);
        uint32_t c = 0;
        for (unsigned l = 1; l <= 15; ++l, c <<= 1)
            for (size_t i = 0; i < n.size(); ++i)
                if (len[i] == l)
                    code[i] = c++;
    }
    void put(BitOut &o, size_t s) const { o.put(code[s], len[s]); }
};

// a symbol of one of the four tables, with bits behind it
struct Op
{
    int table; // 0 main, 1 distance, 2 low, 3 repeat; -1: only bits
    uint32_t sym, bits, nbits;
};

struct Filter
{
    size_t start, size;
    std::string kind;
    uint32_t channels = 0, offset = 0;
};

// ---- the other way round of runRarFilter ----
static void undoLater(const Filter &f, Buf &d, uint32_t pos, bool five)
{
    const size_t n = d.size();
    Buf out;
    if (f.kind == "e8" || f.kind == "e9")
    {
        for (size_t i = 0; i + 5 <= n; ++i)
            if (d[i] == 0xE8 || (f.kind == "e9" && d[i] == 0xE9))
            {
                const uint32_t v = le32(&d[i + 1]);
                uint32_t here = pos + static_cast<uint32_t>(i) + 1;
                if (five)
                    here &= 0xFFFFFF;
                if (const uint32_t to = v + here; to < (1u << 24)) // [-here, 16 MB - here) -> [0, 16 MB)
                    setLe32(&d[i + 1], to);
                else if (v < (1u << 24) && v >= (1u << 24) - here) // ... and what that would have become
                    setLe32(&d[i + 1], v - (1u << 24));
                i += 4;
            }
        return;
    }
    if (f.kind == "arm")
    {
        for (size_t i = 0; i + 4 <= n; i += 4)
            if (d[i + 3] == 0xEB)
                setLe32(&d[i], 0xEB000000u | ((le32(&d[i]) + (pos + static_cast<uint32_t>(i)) / 4) & 0xFFFFFF));
        return;
    }
    if (f.kind == "delta")
    {
        for (size_t c = 0; c < f.channels; ++c)
        {
            uint8_t last = 0;
            for (size_t i = c; i < n; i += f.channels)
            {
                out.push_back(static_cast<uint8_t>(last - d[i]));
                last = d[i];
            }
        }
        d = out;
        return;
    }
    if (f.kind == "rgb")
    {
        for (size_t i = f.offset; i + 2 < n; i += 3)
        {
            d[i] = static_cast<uint8_t>(d[i] - d[i + 1]);
            d[i + 2] = static_cast<uint8_t>(d[i + 2] - d[i + 1]);
        }
        for (size_t c = 0; c < 3; ++c)
            for (size_t i = c; i < n; i += 3)
            {
                const int left = i >= 3 ? d[i - 3] : 0;
                int guess = left;
                if (i >= f.channels)
                {
                    const int up = d[i - f.channels + 3], corner = d[i - f.channels];
                    const int p = left + up - corner, pa = std::abs(p - left), pb = std::abs(p - up), pc = std::abs(p - corner);
                    guess = pa <= pb && pa <= pc ? left : pb <= pc ? up : corner;
                }
                out.push_back(static_cast<uint8_t>(guess - d[i]));
            }
        d = out;
        return;
    }
    // audio: the decoder knows only bytes already done, so ask it: try the byte that gives the right one
    RarBlock b;
    b.kind = RarFilter::Audio;
    b.channels = 1;
    for (size_t c = 0; c < f.channels; ++c)
    {
        Buf want, have, tmp;
        for (size_t i = c; i < n; i += f.channels)
            want.push_back(d[i]);
        for (size_t i = 0; i < want.size(); ++i) // slow, small test files only
        {
            Buf probe = have;
            probe.push_back(0);
            runRarFilter(b, probe, tmp, 0);
            have.push_back(static_cast<uint8_t>(probe.back() - want[i]));
        }
        out.insert(out.end(), have.begin(), have.end());
    }
    d = out;
}

// ---- the filter programs of RAR 3 ----
// Readers know them by size and checksum; this makes bytes with the same two (and a right first byte), not the programs themselves.
static Buf filterProgram(const std::string &kind)
{
    static const std::map<std::string, std::pair<size_t, uint32_t>> known = {
        {"e8", {53, 0xAD576887u}}, {"e9", {57, 0x3CD7E57Eu}}, {"delta", {29, 0x0E06077Du}}, {"rgb", {149, 0x1C2C5DC8u}}, {"audio", {216, 0xBC85E701u}}, {"odd", {40, 0x12345678u}}};
    const auto [size, crc] = known.at(kind);
    uint32_t table[256];
    for (uint32_t i = 0; i < 256; ++i)
    {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k)
            c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        table[i] = c;
    }
    for (uint32_t seed = 0;; ++seed)
    {
        Buf p(size);
        for (size_t i = 0; i + 4 < size; ++i)
            p[i] = static_cast<uint8_t>(seed >> (8 * (i & 3))) ^ static_cast<uint8_t>(i * 29);
        // the last four bytes bring the checksum to the wanted one: backwards through the table
        uint32_t state = ~crc;
        for (int k = 0; k < 4; ++k)
            for (uint32_t i = 0; i < 256; ++i)
                if ((table[i] >> 24) == (state >> 24))
                {
                    state = ((state ^ table[i]) << 8) | i;
                    break;
                }
        setLe32(&p[size - 4], state ^ ~crc32(p.data(), size - 4));
        uint8_t x = 0;
        for (size_t i = 1; i < size; ++i)
            x ^= p[i];
        if (x == p[0] && crc32(p.data(), size) == crc)
            return p;
    }
}

static void number3(BitOut &o, uint32_t v)
{
    if (v < 16)
    {
        o.put(0, 2);
        o.put(v, 4);
    }
    else if (v < 256)
    {
        o.put(1, 2);
        o.put(v, 8);
    }
    else if (v < 65536)
    {
        o.put(2, 2);
        o.put(v, 16);
    }
    else
    {
        o.put(3, 2);
        o.put(v, 32);
    }
}
// a filter's description in RAR 3: flags, size, bytes
static Buf describe3(const Filter &f, size_t at, std::vector<std::string> &programs, const std::string &kind)
{
    BitOut b;
    const size_t which = static_cast<size_t>(std::find(programs.begin(), programs.end(), kind) - programs.begin());
    uint32_t flags = 0x80 | 0x20 | 0x10;
    uint32_t start = static_cast<uint32_t>(f.start - at);
    number3(b, which == 0 && programs.empty() ? 0 : static_cast<uint32_t>(which) + 1);
    if (start >= 258)
    {
        flags |= 0x40;
        start -= 258;
    }
    number3(b, start);
    number3(b, static_cast<uint32_t>(f.size));
    b.put(3, 7); // registers 0 and 1
    number3(b, f.channels);
    number3(b, f.offset);
    if (which == programs.size())
    {
        const Buf p = filterProgram(kind);
        number3(b, static_cast<uint32_t>(p.size()));
        for (uint8_t x : p)
            b.put(x, 8);
        programs.push_back(kind);
    }
    Buf out;
    const size_t n = b.out.size();
    if (n <= 6)
        out.push_back(static_cast<uint8_t>(flags | (n - 1)));
    else if (n < 7 + 256)
    {
        out.push_back(static_cast<uint8_t>(flags | 6));
        out.push_back(static_cast<uint8_t>(n - 7));
    }
    else
    {
        out.push_back(static_cast<uint8_t>(flags | 7));
        out.push_back(static_cast<uint8_t>(n >> 8));
        out.push_back(static_cast<uint8_t>(n));
    }
    out.insert(out.end(), b.out.begin(), b.out.end());
    return out;
}

// ---- PPMd, packing ----
struct RangeOut
{
    Buf &out;
    uint32_t low = 0, range = 0xFFFFFFFFu;
    void take(uint32_t start, uint32_t size, uint32_t total)
    {
        range /= total;
        low += start * range;
        range *= size;
        while (true)
        {
            if ((low ^ (low + range)) >= (1u << 24))
            {
                if (range >= (1u << 15))
                    break;
                range = (0u - low) & ((1u << 15) - 1);
            }
            out.push_back(static_cast<uint8_t>(low >> 24));
            range <<= 8;
            low <<= 8;
        }
    }
    void flush()
    {
        for (int i = 0; i < 4; ++i, low <<= 8)
            out.push_back(static_cast<uint8_t>(low >> 24));
    }
};
// The reader's symbol() asks "where in 0..total is the code?" and tells what it took. This answers for a chosen byte: it looks into
// the model for the byte's place.
struct Teller
{
    PpmdModel &m;
    RangeOut &r;
    uint8_t want;
    uint32_t total = 0;
    std::vector<bool> gone = std::vector<bool>(256);
    uint32_t threshold(uint32_t t)
    {
        total = t;
        const uint32_t n = m.numStats(m.m_min), s = m.stats(m.m_min, n);
        uint32_t at = 0;
        bool here = false;
        uint32_t place = 0;
        for (uint32_t i = 0; i < n; ++i)
        {
            const uint8_t c = m.sy(s + i * 6);
            if (gone[c])
                continue;
            if (c == want)
            {
                here = true;
                place = at;
            }
            at += m.freq(s + i * 6);
        }
        if (here)
            return place;
        for (uint32_t i = 0; i < n; ++i)
            gone[m.sy(s + i * 6)] = true;
        return at; // the escape
    }
    void take(uint32_t start, uint32_t size) { r.take(start, size, total); }
    unsigned bit(uint32_t size0, uint32_t t)
    {
        const uint8_t c = m.sy(m.oneState(m.m_min));
        const unsigned b = c != want;
        gone[c] = true;
        b ? r.take(size0, t - size0, t) : r.take(0, size0, t);
        return b;
    }
};

// ---- packing a file ----
struct Packer
{
    bool five;
    Buf history; // all files of a solid archive
    std::vector<int64_t> head = std::vector<int64_t>(1 << 16, -1);
    uint64_t old[4] = {}, lastDist = 0;
    uint32_t lastLen = 0;
    std::vector<uint8_t> lens; // RAR 3 sends differences
    std::vector<std::string> programs;
    PpmdModel model;
    Budget budget{1ull << 32};
    bool modelReady = false;

    void remember(uint64_t d, unsigned k)
    {
        for (; k; --k)
            old[k] = old[k - 1];
        old[0] = d;
    }
    static size_t hash(const uint8_t *p) { return ((p[0] | (p[1] << 8) | (p[2] << 16)) * 2654435761u) >> 16; }

    // the next match at `at`, or length 0
    std::pair<uint64_t, uint32_t> match(size_t at, uint32_t most)
    {
        std::pair<uint64_t, uint32_t> best = {0, 0};
        const uint64_t window = five ? uint64_t(1) << (17 + numberOf("dict")) : 1u << 22;
        const auto try1 = [&](uint64_t d, uint32_t least) {
            if (!d || d > at || d > window)
                return;
            uint32_t n = 0;
            while (n < most && at + n < history.size() && history[at + n] == history[at + n - d])
                ++n;
            if (n >= least && n > best.second)
                best = {d, n};
        };
        for (uint64_t d : old)
            try1(d, 2);
        if (at + 3 <= history.size())
        {
            const size_t h = hash(&history[at]);
            if (head[h] >= 0)
            {
                const uint64_t d = at - static_cast<size_t>(head[h]);
                try1(d, d >= 0x40000 ? 6 : d >= 0x2000 ? 5 : 4);
            }
        }
        for (uint64_t d = 1; best.second < 2 && d <= 3; ++d) // the short form
            try1(d, 2);
        if (best.second == 2 && best.first > 256 && best.first != old[0] && best.first != old[1] && best.first != old[2] && best.first != old[3])
            best.second = 0;
        return best;
    }
    void index(size_t from, size_t to)
    {
        for (size_t i = from; i < to && i + 3 <= history.size(); ++i)
            head[hash(&history[i])] = static_cast<int64_t>(i);
    }

    Buf pack(Buf data, std::vector<Filter> filters, bool solid)
    {
        if (!solid)
        {
            history.clear();
            std::fill(head.begin(), head.end(), -1);
            std::fill(old, old + 4, 0);
            lastDist = lastLen = 0;
            programs.clear();
        }
        for (const Filter &f : filters)
        {
            Buf part(data.begin() + static_cast<long>(f.start), data.begin() + static_cast<long>(f.start + f.size));
            if (f.kind == "e8delta") // two filters on one block: undone in the order they are named
            {
                Filter one = f;
                one.kind = "delta"; // packed last first
                undoLater({f.start, f.size, "delta", f.channels}, part, 0, five);
                undoLater({f.start, f.size, "e8"}, part, static_cast<uint32_t>(f.start), five);
            }
            else if (f.kind != "odd")
                undoLater(f, part, static_cast<uint32_t>(f.start), five);
            std::copy(part.begin(), part.end(), data.begin() + static_cast<long>(f.start));
        }
        const size_t base = history.size();
        history.insert(history.end(), data.begin(), data.end());
        for (Filter &f : filters)
            f.start += base;
        return !five && numberOf("ppmd") ? ppmd(base, filters) : lz(base, filters, solid);
    }

    // which filters are told at `at`: each one a little before its block
    static bool due(const std::vector<Filter> &fs, size_t next, size_t at) { return next < fs.size() && fs[next].start <= at + 1000; }

    void filterOps(std::vector<Op> &ops, const Filter &f, size_t at)
    {
        if (!five)
        {
            std::vector<std::string> kinds = {f.kind};
            if (f.kind == "e8delta")
                kinds = {"e8", "delta"};
            for (const std::string &k : kinds)
            {
                ops.push_back({0, 257, 0, 0});
                for (uint8_t b : describe3(f, at, programs, k))
                    ops.push_back({-1, 0, b, 8});
            }
            return;
        }
        ops.push_back({0, 256, 0, 0});
        for (uint32_t v : {static_cast<uint32_t>(f.start - at), static_cast<uint32_t>(f.size)})
        {
            ops.push_back({-1, 0, 3, 2});
            for (int i = 0; i < 4; ++i)
                ops.push_back({-1, 0, (v >> (8 * i)) & 0xFF, 8});
        }
        const uint32_t kind = f.kind == "delta" ? 0 : f.kind == "e8" ? 1 : f.kind == "e9" ? 2 : 3;
        ops.push_back({-1, 0, kind, 3});
        if (!kind)
            ops.push_back({-1, 0, f.channels - 1, 5});
    }
    static std::pair<uint32_t, Op> lengthSlot(uint32_t v) // slot, bits: the same steps in RAR 3 and 5
    {
        if (v < 8)
            return {v, {-1, 0, 0, 0}};
        unsigned bits = 0;
        while ((v >> bits) >= 8)
            ++bits;
        return {(bits + 1) * 4 + ((v >> bits) & 3), {-1, 0, v & ((1u << bits) - 1), bits}};
    }
    void matchOps(std::vector<Op> &ops, uint64_t dist, uint32_t len)
    {
        if (len == lastLen && dist == (five ? old[0] : lastDist))
        {
            ops.push_back({0, five ? 257u : 258u, 0, 0});
            return;
        }
        for (unsigned k = 0; k < 4; ++k)
            if (dist == old[k])
            {
                const auto [slot, bits] = lengthSlot(len - 2);
                ops.push_back({0, (five ? 258 : 259) + k, 0, 0});
                ops.push_back({3, slot, bits.bits, bits.nbits});
                remember(dist, k);
                lastDist = dist;
                lastLen = len;
                return;
            }
        lastDist = dist;
        lastLen = len;
        remember(dist, 3);
        if (!five && len == 2)
        {
            static const uint8_t base[8] = {0, 4, 8, 16, 32, 64, 128, 192}, extra[8] = {2, 2, 3, 4, 5, 6, 6, 6};
            unsigned s = 7;
            while (base[s] > dist - 1)
                --s;
            ops.push_back({0, 263 + s, static_cast<uint32_t>(dist - 1) - base[s], extra[s]});
            return;
        }
        if (five)
            len -= (dist > 0x100) + (dist > 0x2000) + (dist > 0x40000);
        else
            len -= (dist >= 0x2000) + (dist >= 0x40000);
        const auto [slot, bits] = lengthSlot(len - (five ? 2 : 3));
        ops.push_back({0, slot + (five ? 262 : 271), bits.bits, bits.nbits});
        const uint32_t v = static_cast<uint32_t>(dist - 1);
        if (v < 4)
        {
            ops.push_back({1, v, 0, 0});
            return;
        }
        unsigned top = 31;
        while (!(v >> top))
            --top;
        unsigned n = top - 1;
        uint32_t s = top * 2 + ((v >> n) & 1), rest = v & ((1u << n) - 1);
        if (!five && v >= (1u << 18)) // RAR 3: from here on steps of one size
        {
            n = v < (1u << 20) ? 16 : 18;
            s = v < (1u << 20) ? 32 + (v >> 16) : 44 + (v >> 18);
            rest = v & ((1u << n) - 1);
        }
        if (n < 4)
            ops.push_back({1, s, rest, n});
        else
        {
            ops.push_back({1, s, rest >> 4, n - 4});
            ops.push_back({2, rest & 15, 0, 0});
        }
    }

    Buf lz(size_t base, const std::vector<Filter> &filters, bool solid)
    {
        BitOut o;
        const size_t perBlock = static_cast<size_t>(numberOf("block", 20000));
        size_t at = base, next = 0;
        bool first = true, done = false;
        if (!solid)
            lens.assign(404, 0);
        while (!done)
        {
            std::vector<Op> ops;
            while (ops.size() < perBlock && at < history.size())
            {
                for (; due(filters, next, at); ++next)
                    filterOps(ops, filters[next], at);
                uint32_t most = five ? 4000 : 250;
                if (next < filters.size()) // a filter is told before its block begins
                    most = std::min<uint32_t>(most, static_cast<uint32_t>(filters[next].start - at));
                const auto [dist, len] = match(at, most);
                if (!len)
                {
                    ops.push_back({0, history[at], 0, 0});
                    index(at, at + 1);
                    ++at;
                    continue;
                }
                matchOps(ops, dist, len);
                index(at, at + len);
                at += len;
            }
            done = at >= history.size();
            if (!five)
                ops.push_back({0, 256, done ? 1u : 1u, done ? 2u : 1u}); // the end: 0 1 = the file ends, new tables next; 1 = new tables
            const size_t sizes[4] = {five ? 306u : 299u, five ? 64u : 60u, five ? 16u : 17u, five ? 44u : 28u};
            CodeSet codes[4];
            std::vector<uint8_t> all;
            for (int t = 0; t < 4; ++t)
            {
                std::vector<uint32_t> count(sizes[t]);
                for (const Op &x : ops)
                    if (x.table == t)
                        ++count[x.sym];
                codes[t].build(count);
                all.insert(all.end(), codes[t].len.begin(), codes[t].len.end());
            }
            BitOut b;
            if (!five)
            {
                o.align();
                o.put(first && !solid ? 0 : 1, 2); // LZ; keep the old lengths after the first block
                if (first && !solid)
                    std::fill(lens.begin(), lens.end(), 0);
            }
            BitOut &w = five ? b : o;
            // the 20 lengths in front: 12 of 4 bits, 8 of 5 bits
            for (int i = 0; i < 20; ++i)
                w.put(i < 12 ? 4 : 5, 4);
            const auto pre = [&w](uint32_t s) { s < 12 ? w.put(s, 4) : w.put(24 + s - 12, 5); };
            for (size_t i = 0; i < all.size();)
            {
                const uint32_t v = five ? all[i] : (all[i] + 16u - lens[i]) & 15u;
                size_t run = 1;
                while (i + run < all.size() && all[i + run] == all[i] && run < 138)
                    ++run;
                if (!all[i] && run >= 3)
                {
                    run >= 11 ? (pre(19), w.put(static_cast<uint32_t>(run) - 11, 7)) : (pre(18), w.put(static_cast<uint32_t>(run) - 3, 3));
                    i += run;
                }
                else if (i && all[i] == all[i - 1] && run >= 3)
                {
                    run >= 11 ? (pre(17), w.put(static_cast<uint32_t>(run) - 11, 7)) : (pre(16), w.put(static_cast<uint32_t>(run) - 3, 3));
                    i += run;
                }
                else
                {
                    pre(v);
                    ++i;
                }
            }
            if (!five)
                lens = all;
            for (const Op &x : ops)
            {
                if (x.table >= 0)
                    codes[x.table].put(w, x.sym);
                w.put(x.bits, x.nbits);
            }
            if (five)
            {
                const uint32_t n = static_cast<uint32_t>(b.out.size());
                uint8_t flags = static_cast<uint8_t>(0x80 | (done ? 0x40 : 0) | ((n < 256 ? 0 : n < 65536 ? 1 : 2) << 3) | (b.used - 1));
                uint8_t sum = 0x5A ^ flags;
                Buf s;
                for (uint32_t v = n; v || s.empty(); v >>= 8)
                    s.push_back(static_cast<uint8_t>(v));
                for (uint8_t x : s)
                    sum ^= x;
                o.out.push_back(flags);
                o.out.push_back(sum);
                o.out.insert(o.out.end(), s.begin(), s.end());
                o.out.insert(o.out.end(), b.out.begin(), b.out.end());
            }
            first = false;
        }
        return o.out;
    }

    Buf ppmd(size_t base, const std::vector<Filter> &filters)
    {
        Buf out;
        const size_t perBlock = static_cast<size_t>(numberOf("block", 200000));
        const int memory = numberOf("memory", 2), order = numberOf("order", 8);
        size_t at = base, next = 0;
        do
        {
            const bool fresh = !modelReady;
            out.push_back(static_cast<uint8_t>(0x80 | (fresh ? 0x20 : 0) | 0x40 | (fresh ? (order <= 16 ? order - 1 : 15 + (order - 16) / 3) : 0)));
            if (fresh)
                out.push_back(static_cast<uint8_t>(memory - 1));
            out.push_back(7); // the escape byte
            if (fresh)
            {
                model.alloc(budget, static_cast<uint32_t>(memory) << 20);
                model.start(static_cast<unsigned>(order));
                modelReady = true;
            }
            RangeOut r{out};
            const auto put = [&](uint32_t b) {
                Teller t{model, r, static_cast<uint8_t>(b)};
                if (model.symbol(t) != static_cast<int>(b & 0xFF))
                    std::abort();
            };
            for (size_t n = 0; n < perBlock && at < history.size(); ++n)
            {
                for (; due(filters, next, at); ++next)
                {
                    put(7);
                    put(3);
                    for (uint8_t b : describe3(filters[next], at, programs, filters[next].kind))
                        put(b);
                }
                const auto [dist, len] = match(at, 250);
                if (len >= 40 && dist >= 2)
                {
                    for (uint32_t b : {7u, 4u, uint32_t(dist - 2) >> 16, uint32_t(dist - 2) >> 8, uint32_t(dist - 2), len - 32})
                        put(b & 0xFF);
                    index(at, at + len);
                    at += len;
                    continue;
                }
                if (len >= 8 && dist == 1)
                {
                    for (uint32_t b : {7u, 5u, len - 4})
                        put(b);
                    at += len;
                    continue;
                }
                put(history[at]);
                if (history[at] == 7)
                    put(1);
                index(at, at + 1);
                ++at;
            }
            put(7);
            put(at < history.size() ? 0 : 2);
            r.flush();
        } while (at < history.size());
        return out;
    }
};

// ---- the containers ----
static void le(Buf &b, uint64_t v, int n)
{
    for (int i = 0; i < n; ++i)
        b.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
static void vint(Buf &b, uint64_t v)
{
    for (; v >= 128; v >>= 7)
        b.push_back(static_cast<uint8_t>(v | 128));
    b.push_back(static_cast<uint8_t>(v));
}
static void block4(Buf &out, uint8_t type, uint16_t flags, const Buf &body, const Buf &data = {})
{
    Buf h = {type};
    le(h, flags, 2);
    le(h, 7 + body.size(), 2);
    h.insert(h.end(), body.begin(), body.end());
    le(out, crc32(h.data(), h.size()) & 0xFFFF, 2);
    out.insert(out.end(), h.begin(), h.end());
    out.insert(out.end(), data.begin(), data.end());
}
static void block5(Buf &out, uint8_t type, uint32_t flags, const Buf &body, const Buf &extra = {}, const Buf &data = {})
{
    Buf h;
    vint(h, type);
    const bool file = type == 2; // has a data size even when that is 0
    vint(h, flags | (extra.empty() ? 0 : 1) | (file ? 2 : 0));
    if (!extra.empty())
        vint(h, extra.size());
    if (file)
        vint(h, data.size());
    h.insert(h.end(), body.begin(), body.end());
    h.insert(h.end(), extra.begin(), extra.end());
    Buf s;
    vint(s, h.size());
    s.insert(s.end(), h.begin(), h.end());
    le(out, crc32(s.data(), s.size()), 4);
    out.insert(out.end(), s.begin(), s.end());
    out.insert(out.end(), data.begin(), data.end());
}
// RAR 3's Unicode names: every character in full, behind a plain name
static Buf name4(const std::string &name)
{
    Buf out;
    std::vector<uint16_t> u;
    for (size_t i = 0; i < name.size();)
    {
        const uint8_t c = static_cast<uint8_t>(name[i]);
        const int n = c < 0x80 ? 1 : c < 0xE0 ? 2 : 3;
        uint32_t v = n == 1 ? c : c & (n == 2 ? 31 : 15);
        for (int k = 1; k < n; ++k)
            v = (v << 6) | (static_cast<uint8_t>(name[i + static_cast<size_t>(k)]) & 63);
        u.push_back(static_cast<uint16_t>(v));
        out.push_back(v < 0x80 ? static_cast<uint8_t>(v) : '_');
        i += static_cast<size_t>(n);
    }
    out.push_back(0);
    const uint8_t high = 1; // the page of the Turkish letters
    out.push_back(high);
    for (size_t i = 0; i < u.size();)
    {
        const size_t at = out.size();
        out.push_back(0);
        for (int k = 0; k < 4 && i < u.size(); ++k)
        {
            size_t same = 0;
            while (i + same < u.size() && u[i + same] < 0x80 && same < 100)
                ++same;
            unsigned op;
            if (same >= 2)
            {
                op = 3;
                out.push_back(static_cast<uint8_t>(same - 2));
                i += same;
            }
            else
            {
                op = u[i] < 256 ? 0 : (u[i] >> 8) == high ? 1 : 2;
                out.push_back(static_cast<uint8_t>(u[i]));
                if (op == 2)
                    out.push_back(static_cast<uint8_t>(u[i] >> 8));
                ++i;
            }
            out[at] |= static_cast<uint8_t>(op << (6 - 2 * k));
        }
    }
    return out;
}

int main(int argc, char **argv)
{
    int i = 2;
    for (; i < argc && std::string(argv[i]) != "--"; ++i)
    {
        const std::string s = argv[i];
        g_opt[s.substr(0, s.find('='))] = s.substr(s.find('=') + 1);
    }
    const bool five = numberOf("rar", 5) == 5, solid = numberOf("solid") != 0, store = numberOf("store") != 0;
    Buf out = five ? Buf{'R', 'a', 'r', '!', 0x1A, 7, 1, 0} : Buf{'R', 'a', 'r', '!', 0x1A, 7, 0};
    if (five)
    {
        if (numberOf("headerpassword"))
            block5(out, 4, 0, {0, 0, 15});
        block5(out, 1, 0, {static_cast<uint8_t>((numberOf("parts") ? 1 : 0) | (solid ? 4 : 0))});
    }
    else
        block4(out, 0x73, static_cast<uint16_t>((numberOf("parts") ? 1 : 0) | (solid ? 8 : 0) | (numberOf("headerpassword") ? 0x80 : 0)), Buf(6));
    Packer packer;
    packer.five = five;
    bool first = true;
    for (i = i + 1; i + 1 < argc; i += 2, first = false)
    {
        Buf data;
        if (std::FILE *f = std::fopen(argv[i], "rb"))
        {
            data.resize(1u << 26);
            data.resize(std::fread(data.data(), 1, data.size(), f));
            std::fclose(f);
        }
        else
            return std::fprintf(stderr, "cannot read %s\n", argv[i]), 1;
        std::vector<Filter> filters;
        if (const std::string kind = numberOf("oddfilter") ? "odd" : g_opt["filter"]; !kind.empty())
        {
            const size_t size = kind == "audio" ? 3000 : kind == "rgb" ? 60000 : 100000; // blocks with gaps between them
            for (size_t at = 500; at + size <= data.size() && filters.size() < 40; at += size + (filters.size() & 1 ? 0 : 777))
            {
                Filter f{at, size, kind};
                f.channels = kind == "rgb" ? 300 : kind.find("delta") != std::string::npos || kind == "audio" ? static_cast<uint32_t>(numberOf("channels", 4)) : 0;
                filters.push_back(f);
            }
        }
        const bool empty = data.empty(), goesOn = solid && !first && !store;
        const bool stored = store || empty;
        packer.modelReady = packer.modelReady && goesOn;
        const Buf packed = stored ? data : packer.pack(data, filters, goesOn);
        const uint32_t crc = crc32(data.data(), data.size()) ^ (numberOf("badcrc") ? 1u : 0u);
        const uint64_t size = first && g_opt.count("size") ? std::strtoull(g_opt["size"].c_str(), nullptr, 10) : data.size();
        std::string name = argv[i + 1];
        if (!five) // RAR 3 has Windows' own separator
            std::replace(name.begin(), name.end(), '/', '\\');
        if (five)
        {
            Buf b, extra;
            vint(b, 4);
            vint(b, size);
            vint(b, 0x20);
            le(b, crc, 4);
            vint(b, static_cast<uint64_t>(numberOf("version")) | (goesOn ? 0x40u : 0u) | ((stored ? 0u : 3u) << 7) | (static_cast<uint64_t>(stored ? 0 : numberOf("dict")) << 10));
            vint(b, 0);
            vint(b, name.size());
            b.insert(b.end(), name.begin(), name.end());
            if (numberOf("password"))
                extra = {2, 1, 0};
            if (numberOf("link") && first)
                extra = {7, 5, 1, 0, 3, 'a', '/', 'b'};
            block5(out, 2, 0, b, extra, packed);
            continue;
        }
        const Buf n = numberOf("unicode") ? name4(name) : Buf(name.begin(), name.end());
        Buf b;
        le(b, packed.size(), 4);
        le(b, size, 4);
        b.push_back(numberOf("link") && first ? 3 : 2);
        le(b, crc, 4);
        le(b, 0x3A21, 4);
        b.push_back(static_cast<uint8_t>(numberOf("version", 29)));
        b.push_back(stored ? 0x30 : 0x33);
        le(b, n.size(), 2);
        le(b, numberOf("link") && first ? 0xA1FF : 0x20, 4);
        b.insert(b.end(), n.begin(), n.end());
        block4(out, 0x74, static_cast<uint16_t>(0x8000 | (6 << 5) | (goesOn ? 0x10 : 0) | (numberOf("password") ? 4 : 0) | (numberOf("unicode") ? 0x200 : 0)), b, packed);
    }
    five ? block5(out, 5, 0, {0}) : block4(out, 0x7B, 0x4000, {});
    std::FILE *f = std::fopen(argv[1], "wb");
    return f && std::fwrite(out.data(), 1, out.size(), f) == out.size() && std::fclose(f) == 0 ? 0 : 1;
}

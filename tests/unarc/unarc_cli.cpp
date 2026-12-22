// The built-in .7z / .rar reader (src/util/unarc.h) as a command line, for tools/unarc_check.py:
//   unarc_cli list FILE                 "size crc name" a line (folders and links marked)
//   unarc_cli test FILE [MEMORY_MB]     unpacks everything to nowhere; prints files and bytes
//   unarc_cli extract FILE FOLDER       into an empty folder (names are checked by the caller of the real thing; here only "..")
//   unarc_cli one FILE INDEX            entry INDEX to standard output
// Exit 0, or 10 + the Code with the sentence on standard error.
#include "util/unarc.h"
#include "util/u8path.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace ua = sa_util::unarc;
namespace fs = std::filesystem;

static int exitWith(const ua::Status &s)
{
    std::fprintf(stderr, "%s\n", s.text.c_str());
    return 10 + static_cast<int>(s.code);
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return 2;
    const std::string cmd = argv[1];
    ua::Options opt;
    opt.maxMemory = 2048ull << 20;
    if (cmd == "test" && argc > 3)
        opt.maxMemory = std::strtoull(argv[3], nullptr, 10) << 20;
    ua::Archive a;
    if (const ua::Status s = a.open(argv[2], opt); !s.ok())
        return exitWith(s);
    const std::vector<ua::Entry> &e = a.entries();
    if (cmd == "list")
    {
        for (const ua::Entry &x : e)
            std::printf("%llu %08x %s%s\n", static_cast<unsigned long long>(x.size), x.hasCrc ? x.crc : 0, x.name.c_str(), x.folder ? " [folder]" : x.link ? " [link]" : "");
        return 0;
    }
    ua::Archive::Sink sink;
    std::ofstream out;
    size_t files = 0;
    unsigned long long bytes = 0;
    const size_t one = cmd == "one" && argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 0;
    sink.want = [&](size_t i) { return cmd != "one" || i == one; };
    size_t open = ~size_t(0);
    const auto start = [&](size_t i) {
        if (cmd != "extract" || open == i)
            return true;
        open = i;
        const fs::path to = fs::path(argv[3]) / sa_util::pathOf(e[i].name);
        if (e[i].name.find("..") != std::string::npos || e[i].name[0] == '/')
            return false;
        fs::create_directories(to.parent_path());
        out.close();
        out.open(to, std::ios::binary | std::ios::trunc);
        return out.good();
    };
    sink.data = [&](size_t i, const uint8_t *p, size_t n) {
        bytes += n;
        if (cmd == "one")
            return std::fwrite(p, 1, n, stdout) == n;
        if (cmd != "extract")
            return true;
        return start(i) && out.write(reinterpret_cast<const char *>(p), static_cast<std::streamsize>(n)).good();
    };
    sink.done = [&](size_t i) {
        ++files;
        return start(i);
    };
    if (const ua::Status s = a.extract(sink); !s.ok())
        return exitWith(s);
    if (cmd == "test")
        std::printf("%zu files %llu bytes\n", files, bytes);
    return 0;
}

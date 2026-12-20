// [sa] Texture mods: see sa_texmod.h.
#include "game/sa_texmod.h"
#include "util/u8path.h" // sa_util::u8 / pathOf
#include "util/str.h" // sa_util string helpers
#include "util/clock.h" // sa_clock: the one steady clock
#include "util/env.h" // environment switches: the one parser (docs/HELPERS.md)
#include "game/sa_diag.h" // [sa] plugin health (docs/REPORTING.md)
#include "game/sa_fontfill.h"
#include "settings/settings.h"

#include "game/sa_mod_formats.h"
#include "game/sa_mods.h"
#include "game/sa_rwpc.h"
#include "game/sa_modmgr_catalog.h"
#include "game/sa_imgtxd.h" // [sa] dictionaries inside a mod's .img archive
#include "game/sa_teximage.h"
#include "game/sa_trainer.h"
#include "rhi/rhi.h" // cardMemoryBytes
#include "runtime/gs/ps2_gs_memory.h"
#include "runtime/gs/gs_hw_host.h"
#include "runtime/ps2_control.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if defined(__APPLE__)
#include <sys/sysctl.h>
#include <sys/types.h>
#if defined(SA_IOS) && __has_include(<os/proc.h>)
#include <os/proc.h>
#define SA_TEXMOD_HAS_OS_PROC 1
#endif
#elif defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace sa::texmod
{
    namespace
    {
        namespace fs = std::filesystem;
        using gtasa::mods::ModDisc;

        constexpr uint64_t kFullTag = 0xF2F4ull << 48, kFitTag = 0xF2F5ull << 48;

        using sa_clock::nowMs; // util/clock.h
        using sa_util::lower; // util/str.h
        using sa_util::endsWith; // util/str.h
        using sa_util::u8; // util/u8path.h: a path as UTF-8 text
        bool isImageExt(const std::string &ext) { return ext == ".png" || ext == ".dds" || ext == ".tga"; }
        // textures the game writes itself (per car) or reads on the CPU: never replaced
        bool excluded(const std::string &name) { return name == "carplate" || name == "carpback" || name == "platecharset"; }

        bool readFile(const fs::path &p, std::vector<uint8_t> &out, uint64_t limit, size_t maxBytes = 0)
        {
            std::ifstream in(p, std::ios::binary);
            if (!in)
                return false;
            in.seekg(0, std::ios::end);
            const auto n = static_cast<uint64_t>(in.tellg());
            if (n > limit)
                return false;
            in.seekg(0);
            out.resize(static_cast<size_t>(maxBytes ? std::min<uint64_t>(n, maxBytes) : n));
            in.read(reinterpret_cast<char *>(out.data()), static_cast<std::streamsize>(out.size()));
            return static_cast<bool>(in) || in.gcount() == static_cast<std::streamsize>(out.size());
        }

        // a loose image's dictionary scope: the folder it is in when that is named "<dictionary>.txd"
        std::string scopeOf(const std::string &rel)
        {
            const fs::path p = fs::u8path(rel);
            const std::string parent = lower(u8(p.parent_path().filename()));
            return endsWith(parent, ".txd") ? parent.substr(0, parent.size() - 4) : std::string();
        }

        // [sa] A mod's documentation images are not textures: CLEO Pack V2 ships 265 pictures for its HTML help (tool/img/weapon/
        // fist.png, tool/img/tatoo/4weed.png ...) whose names are texture names of the game, so the HUD fist became an opaque
        // white square and CJ's tattoos the help's pictures. An image is documentation when a folder on its way (inside the mod)
        // is a documentation / web folder, when its folder holds a web page, or when its name is a preview / screenshot name.
        // A folder named <dictionary>.txd always means textures. SA_TEXMOD_DOCS=1: images are textures wherever they are (old).
        bool docImage(const fs::path &file, const std::string &rel, std::string &why)
        {
            static const bool keepAll = sa_env::is1("SA_TEXMOD_DOCS");
            if (keepAll || !scopeOf(rel).empty())
                return false;
            static const std::set<std::string> kDocDirs = {"help", "doc", "docs", "documentation", "manual", "readme", "img", "image",
                                                           "images", "pics", "pictures", "screens", "screenshot", "screenshots", "preview",
                                                           "previews", "tool", "tools", "web", "html", "site", "website", "install",
                                                           "installation", "credits", "media", "gallery", "assets_readme"};
            const fs::path rp = fs::u8path(rel);
            for (const fs::path &part : rp.parent_path())
                if (kDocDirs.count(lower(u8(part))))
                {
                    why = "in the documentation folder '" + u8(part) + "'";
                    return true;
                }
            const std::string stem = lower(u8(rp.stem()));
            for (const char *n : {"preview", "screenshot", "screen", "readme", "logo", "banner", "cover", "thumbnail", "thumb", "poster"})
                if (stem.rfind(n, 0) == 0)
                {
                    why = "a preview / documentation picture by its name";
                    return true;
                }
            std::error_code ec;
            for (fs::directory_iterator it(file.parent_path(), fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
                 it.increment(ec))
            {
                const std::string e = lower(u8(it->path().extension()));
                if (e == ".html" || e == ".htm")
                {
                    why = "next to a web page (" + u8(it->path().filename()) + ")";
                    return true;
                }
            }
            return false;
        }

        // ---- the index of the disc's texture dictionaries ----
        struct IndexTex
        {
            std::string txd, name;
            uint16_t w = 0, h = 0;
            uint8_t psm = 0;
            uint64_t pixP = 0, pixI = 0, clutP = 0, clutI = 0; // gsHwUploadHashes of the level-0 pixels / the palette
            uint8_t clearPct = 0; // % of level-0 texels that are see-through (alpha < 1/2; 32-bit and 4/8-bit with a 32-bit palette)
        };

        // Share of see-through texels of a disc texture (alpha below half of the PS2's 0x80): 32-bit pixels, or 4 / 8-bit
        // indices through a 32-bit palette (8-bit palettes are stored CSM1-swizzled: index bits 3 and 4 swapped). The order
        // of the pixels does not matter for a share, so swizzled uploads count the same. Other formats: 0 (unknown).
        uint8_t clearPercent(const uint8_t *d, const teximage::Ps2Texture &t)
        {
            const uint8_t *px = d + t.pixelOffset;
            uint64_t clear = 0, total = 0;
            if (t.depth == 32 && !t.clutBytes)
            {
                for (size_t i = 3; i < t.pixelBytes; i += 4, ++total)
                    clear += px[i] < 0x40u;
            }
            else if ((t.depth == 8 && t.clutBytes >= 1024) || (t.depth == 4 && t.clutBytes >= 64))
            {
                const uint8_t *clut = d + t.clutOffset;
                bool seeThrough[256] = {};
                const uint32_t entries = t.depth == 8 ? 256u : 16u;
                for (uint32_t i = 0; i < entries; ++i)
                {
                    const uint32_t slot = t.depth == 8 ? ((i & ~0x18u) | ((i & 0x08u) << 1) | ((i & 0x10u) >> 1)) : i;
                    seeThrough[i] = clut[slot * 4u + 3u] < 0x40u;
                }
                for (size_t i = 0; i < t.pixelBytes; ++i)
                {
                    if (t.depth == 8)
                        clear += seeThrough[px[i]], ++total;
                    else
                        clear += seeThrough[px[i] & 0x0Fu] + seeThrough[px[i] >> 4], total += 2;
                }
            }
            return total ? static_cast<uint8_t>(clear * 100u / total) : 0u;
        }
        // [sa] a loose image with no see-through pixel is not used for a disc texture that has them (more than this %):
        // such images are not texture replacements but pictures that happen to share a texture's name (a CLEO pack's tool
        // icons fist.png / m4icon.png drew opaque white squares behind the HUD weapon icons). SA_TEXMOD_ALPHA_CHECK=0: used.
        constexpr uint8_t kClearPctMin = 2;
        const bool g_alphaCheck = sa_env::defaultOn("SA_TEXMOD_ALPHA_CHECK");
        struct Index
        {
            std::vector<IndexTex> tex;
            std::unordered_map<uint64_t, uint32_t> byHash; // either kind of pixel hash -> tex
            std::unordered_map<std::string, std::string> discParent; // [sa] dictionary -> its parent in the disc's own `txdp` lines
            size_t dictionaries = 0, unreadable = 0;
            int64_t ms = 0;
            uint64_t bytes = 0;
        };

        std::shared_ptr<const Index> buildIndex(const ModDisc &disc, std::string &log)
        {
            const int64_t t0 = nowMs();
            auto idx = std::make_shared<Index>();
            std::vector<uint8_t> bytes;
            auto add = [&](const std::string &txdName) {
                std::vector<teximage::Ps2Texture> list;
                if (!teximage::listPs2Txd(bytes.data(), bytes.size(), list))
                {
                    ++idx->unreadable;
                    return;
                }
                ++idx->dictionaries;
                idx->bytes += bytes.size();
                for (const teximage::Ps2Texture &t : list)
                {
                    IndexTex e;
                    e.txd = txdName;
                    e.name = t.name;
                    e.w = static_cast<uint16_t>(t.width);
                    e.h = static_cast<uint16_t>(t.height);
                    e.psm = static_cast<uint8_t>(t.psm);
                    gsHwUploadHashes(bytes.data() + t.pixelOffset, static_cast<uint32_t>(t.pixelBytes), e.pixP, e.pixI);
                    e.clearPct = clearPercent(bytes.data(), t);
                    if (t.clutBytes)
                        gsHwUploadHashes(bytes.data() + t.clutOffset, static_cast<uint32_t>(t.clutBytes), e.clutP, e.clutI);
                    const uint32_t i = static_cast<uint32_t>(idx->tex.size());
                    idx->byHash.emplace(e.pixP, i);
                    idx->byHash.emplace(e.pixI, i);
                    idx->tex.push_back(std::move(e));
                }
            };
            for (const std::string &name : disc.discImgNames(".txd"))
                if (disc.discImgEntry(name, bytes))
                    add(name.substr(0, name.size() - 4));
            // [sa] the interiors' dictionaries (gta_int.img): SA_TEXMOD_INTERIORS=0 = not indexed, as before
            if (sa_env::defaultOn("SA_TEXMOD_INTERIORS"))
                for (const std::string &name : disc.discInteriorNames(".txd"))
                    if (disc.discImgEntry(name, bytes, true))
                        add(name.substr(0, name.size() - 4));
            for (const std::string &path : disc.discLooseFiles(".txd"))
                if (disc.discLooseFile(path, bytes))
                {
                    std::string leaf = lower(path.substr(path.find_last_of('/') + 1));
                    add(leaf.substr(0, leaf.size() - 4));
                }
            std::vector<std::pair<std::string, std::string>> parents;
            for (const std::string &path : disc.discLooseFiles(".ide"))
                if (disc.discLooseFile(path, bytes))
                    sa::imgtxd::takeTxdParents(bytes, [](const std::string &) { return true; }, parents);
            for (auto &[child, parent] : parents)
                idx->discParent[child] = parent;
            idx->ms = nowMs() - t0;
            char line[200];
            std::snprintf(line, sizeof(line), "[sa-texmod] index: %zu dictionaries (%.1f MB), %zu textures, %zu unreadable, %lld ms\n",
                          idx->dictionaries, idx->bytes / 1048576.0, idx->tex.size(), idx->unreadable, (long long)idx->ms);
            log += line;
            return idx;
        }

        // ---- replacements ----
        struct Source
        {
            std::string scope, name; // lowercase; scope "" = every dictionary
            std::string mod, rel;    // where it comes from (rel: path inside the mod)
            fs::path path;
            std::string pcName; // non-empty: a texture of a PC .txd
            int64_t stamp = 0;
            uint64_t bytes = 0;
            uint64_t serial = 0; // its host texture keys (kept while the file is unchanged)
            uint64_t offset = 0, length = 0; // a dictionary inside an .img archive (ModDisc::PcFile); 0: the whole file
            std::string file() const { return u8(path) + (length ? "@" + std::to_string(offset) : std::string()); }
        };
        struct Rep // one replacement id: a source at one original size
        {
            uint32_t source = 0;
            uint16_t w = 0, h = 0;
            uint64_t fullKey = 0, fitKey = 0;
            std::vector<uint32_t> tex; // index textures it covers
        };
        struct Table
        {
            std::vector<Source> sources;
            std::vector<Rep> reps;
            uint64_t modsGen = 0;
            size_t ignoredPc = 0;
            std::shared_ptr<const GSHwTexReplaceTable> gs;
        };
        struct Decoded // per serial
        {
            int state = 0; // 0 not yet, 1 registered, 2 failed
            std::string err, format;
            uint32_t w = 0, h = 0;
            uint64_t bytes = 0;
            std::map<uint64_t, uint64_t> keys; // host keys registered (full + fitted) -> their bytes
            bool has(uint64_t key) const { return keys.count(key) && !gsHwHostTextureLost(key); }
            void releaseTo(std::vector<uint64_t> &out) const
            {
                for (const auto &k : keys)
                    out.push_back(k.first);
            }
            int64_t lastUse = 0, decodeMs = 0;
        };

        std::atomic<uint64_t> g_tableGen{0}; // tableGeneration()
        std::mutex g_mutex; // everything below
        std::map<std::string, std::set<std::string>> g_spare; // mod -> spareImages()
        std::shared_ptr<const Index> g_index;
        std::shared_ptr<const Table> g_table;
        std::map<std::string, uint64_t> g_serialOf; // source identity -> serial
        uint64_t g_nextSerial = 1;
        std::unordered_map<uint64_t, Decoded> g_decoded;
        std::deque<std::pair<uint64_t, uint32_t>> g_requests; // (table modsGen, rep id)
        std::unordered_map<uint32_t, uint64_t> g_hits;         // rep id -> binds since `texmod hits`
        std::unordered_map<uint32_t, uint64_t> g_hitsAll;      // rep id -> binds
        uint64_t g_requestCount = 0, g_decodes = 0, g_failures = 0, g_evictions = 0, g_registeredBytes = 0;
        std::string g_lastLog;
        bool g_forceRebuild = false, g_wantIndex = false;
        std::condition_variable g_cv;
        std::atomic<bool> g_enabled{true};
        // [sa] 0 = no limit (default): a replacement is never dropped for memory. SA_TEXMOD_BUDGET_MB=N is an opt-in cap that drops
        // replacements not drawn for a while (the old behaviour, was 1024 MB by default). Memory pressure is handled by the estimate and
        // the warning below, the size cap SA_TEXMOD_MAX_DIM, and failures that keep the game's texture.
        int64_t g_budget = 0;
        // [sa] a pack that would not fit if all of it were drawn (a whole-map pack out of .img archives: 25 000 textures, 45 GB) gets a
        // cap of its own, three quarters of what the device can take: textures not drawn for 10 s are dropped, oldest first, and read
        // again when they are drawn. Packs that fit are never dropped, as before. SA_TEXMOD_AUTOCAP=0: no cap. 0 = not needed
        std::atomic<int64_t> g_autoCap{0};
        int64_t budgetBytes() { return g_budget > 0 ? g_budget : g_autoCap.load(); }
        uint32_t g_maxDim = 0; // SA_TEXMOD_MAX_DIM: 0 = off; else the longest side of a replacement when it is loaded
        bool g_retryFailed = false;

        void requestHook(uint32_t id) // GS stage thread
        {
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                g_requests.push_back({g_table ? g_table->modsGen : 0, id});
                ++g_requestCount;
            }
            g_cv.notify_one();
        }

        std::string identity(const Source &s)
        {
            return s.file() + "|" + s.pcName + "|" + std::to_string(s.stamp) + "|" + std::to_string(s.bytes);
        }

        // ---- memory: what the replacements cost, what the device can take ----
        uint64_t physicalRam()
        {
#if defined(__APPLE__)
            uint64_t mem = 0;
            size_t n = sizeof(mem);
            if (sysctlbyname("hw.memsize", &mem, &n, nullptr, 0) == 0)
                return mem;
            return 0;
#elif defined(_WIN32)
            MEMORYSTATUSEX st{};
            st.dwLength = sizeof(st);
            return GlobalMemoryStatusEx(&st) ? static_cast<uint64_t>(st.ullTotalPhys) : 0;
#else
            const long pages = sysconf(_SC_PHYS_PAGES), size = sysconf(_SC_PAGE_SIZE);
            return pages > 0 && size > 0 ? uint64_t(pages) * uint64_t(size) : 0;
#endif
        }
        // [sa] What the replacements may take before the warning: a conservative share of what the system gives the app.
        // iOS: 60 % of os_proc_available_memory (the app's own limit); Android: 25 % of the RAM (the app's heap class is
        // not known here, the system ends apps that use much more than that); desktop: 40 % of the RAM, and 6 GB of it are left alone. At least 512 MB.
        // A graphics card with its own memory holds the textures there: at most 60 % of it (the picture, its effects and the game's
        // own textures need the rest). SA_TEXMOD_CARD_MB=N stands in for the card's size (tests).
        // SA_TEXMOD_DEVICE_MB=N overrides it all (tests, or a player who knows better). 0 / no RAM figure: 2048 MB.
        uint64_t deviceLimitBytes(std::string *how = nullptr)
        {
            if (const long long e = sa_env::int64Or("SA_TEXMOD_DEVICE_MB", 0); e > 0)
            {
                if (how)
                    *how = "SA_TEXMOD_DEVICE_MB";
                return uint64_t(e) << 20;
            }
            constexpr uint64_t kMin = 512ull << 20;
            uint64_t v = 0;
            std::string h;
#if defined(SA_TEXMOD_HAS_OS_PROC)
            if (const size_t avail = os_proc_available_memory(); avail > 0)
                v = uint64_t(avail) / 10 * 6, h = "60% of the memory iOS lets the app use";
#endif
            if (!v)
            {
                const uint64_t ram = physicalRam();
#if defined(__ANDROID__) || defined(SA_IOS)
                v = ram / 4, h = "25% of the device's memory";
#else
                // a small computer keeps 6 GB for the game itself (about 3 GB) and the system: 8 GB of memory leaves 2 GB, not 3.2
                constexpr uint64_t kRest = 6ull << 30;
                v = ram / 10 * 4, h = "40% of the computer's memory";
                if (const uint64_t left = ram > kRest ? ram - kRest : 0; left < v)
                    v = left, h = "the computer's memory less 6 GB for the game and the system";
#endif
                if (!ram)
                    v = 2048ull << 20, h = "a default (memory size unknown)";
            }
            const long long cardMb = sa_env::int64Or("SA_TEXMOD_CARD_MB", 0);
            const uint64_t card = cardMb > 0 ? uint64_t(cardMb) << 20 : rhi::cardMemoryBytes();
            if (card && card / 10 * 6 < v)
                v = card / 10 * 6, h = "60% of the graphics card's memory";
            if (how)
                *how = h;
            return std::max(v, kMin);
        }

        // texmod memory estimate (per mod), set by the worker after each rebuild; read by the Mod Bay and `texmod`
        struct ModMem
        {
            std::string mod;
            size_t files = 0, unmeasured = 0;
            uint64_t bytes = 0;
            uint32_t maxDim = 0;
        };
        struct Estimate
        {
            std::vector<ModMem> mods; // biggest first
            uint64_t total = 0, device = 0;
            size_t files = 0;
            std::string deviceHow;
            bool over = false;
        };
        std::mutex g_estMutex;
        Estimate g_est;
        std::string g_lastWarning;

        std::string mbText(uint64_t b)
        {
            char t[48];
            std::snprintf(t, sizeof(t), b >= (10ull << 20) ? "%.0f MB" : "%.1f MB", b / 1048576.0);
            return t;
        }
        // GS-side memory of one replacement as it is registered here: RGBA + its mip chain (a third more)
        uint64_t texBytes(uint64_t w, uint64_t h, uint32_t maxDim)
        {
            if (maxDim && std::max(w, h) > maxDim)
            {
                const double k = double(maxDim) / double(std::max(w, h));
                w = std::max<uint64_t>(1, uint64_t(w * k));
                h = std::max<uint64_t>(1, uint64_t(h * k));
            }
            return w * h * 16 / 3;
        }

        // A human reason for a file that could not be read
        std::string readFailReason(const fs::path &p)
        {
            std::error_code ec;
            if (!fs::exists(p, ec))
                return "the file is gone (removed after the scan)";
            const auto n = fs::file_size(p, ec);
            if (!ec && n > (256ull << 20))
                return "the file is over 256 MB (" + mbText(n) + "): too big to load";
            return "the file cannot be read (permissions, or it is in use)";
        }

        // [sa] PC weapon packs keep the weapon's HUD icon (<weapon>icon, 256x256) and the sniper crosshair inside the model's own txd;
        // the console draws them from the same txd by the same names, so those textures are replaced although the dictionary has a
        // PC model. SA_TEXMOD_WEAPONICONS=0: the whole model dictionary is left to the host drawer (the old behaviour).
        bool weaponIcons()
        {
            static const bool on = sa_env::defaultOn("SA_TEXMOD_WEAPONICONS");
            return on;
        }
        bool weaponHudName(const std::string &txd, const std::string &name)
        {
            return name == txd + "icon" || name == txd + "crosshair";
        }

        // the sources of the enabled mods, later (higher priority) wins; loose images over PC dictionaries
        // [sa] mods.fonts off: a mod's letters are left out, the rest of the mod stays
        bool modFonts() { return settings::value("mods.fonts") != 0; }

        // [sa] Ground grass: the PC game has eight pictures in models/grass/plant1.txd (txgrass0_0 .. txgrass1_3), the disc two sheets in
        // particle.txd (txgrassbig0 / 1) with the four pictures of a kind one above the other. The sheets a plant1.txd has all four
        // pictures for. SA_TEXMOD_GRASS=0: none, as before
        std::string grassPart(const std::string &sheet, int i) { return "txgrass" + sheet.substr(10) + "_" + std::to_string(i); }
        std::vector<std::string> grassSheets(const std::vector<std::string> &names)
        {
            std::vector<std::string> out;
            if (sa_env::defaultOn("SA_TEXMOD_GRASS"))
                for (const char *sheet : {"txgrassbig0", "txgrassbig1"})
                {
                    int have = 0;
                    for (int i = 0; i < 4; ++i)
                        have += std::any_of(names.begin(), names.end(), [&](const std::string &n) { return lower(n) == grassPart(sheet, i); });
                    if (have == 4)
                        out.push_back(sheet);
                }
            return out;
        }
        // ... and one of them made: the pictures at the size of the largest, one above the other
        bool stackGrass(const std::vector<sa::rwpc::Texture> &dictionary, const std::string &sheet, teximage::Image &img)
        {
            teximage::Image part[4];
            uint32_t w = 0, h = 0;
            for (int i = 0; i < 4; ++i)
                for (const sa::rwpc::Texture &t : dictionary)
                    if (lower(t.name) == grassPart(sheet, i) && t.width && t.rgba.size() == size_t(t.width) * t.height)
                    {
                        part[i].width = t.width, part[i].height = t.height, part[i].rgba = t.rgba, part[i].hasAlpha = t.hasAlpha;
                        w = std::max(w, t.width), h = std::max(h, t.height);
                        break;
                    }
            img = teximage::Image{};
            for (teximage::Image &p : part)
            {
                if (p.rgba.empty())
                    return false;
                if (p.width != w || p.height != h)
                {
                    teximage::Image sized;
                    teximage::resample(p, w, h, sized);
                    sized.hasAlpha = p.hasAlpha;
                    p = std::move(sized);
                }
                img.rgba.insert(img.rgba.end(), p.rgba.begin(), p.rgba.end());
                img.hasAlpha = img.hasAlpha || p.hasAlpha;
            }
            img.width = w, img.height = h * 4;
            return true;
        }

        std::vector<Source> collectSources(const ModDisc &disc, size_t &ignoredPc, std::string &log)
        {
            std::map<std::string, Source> byKey; // "scope|name"
            const std::vector<ModDisc::ModReport> mods = disc.reports();
            std::unordered_set<std::string> pcModels;
            for (const auto &[leaf, pf] : disc.pcFiles())
                if (endsWith(leaf, ".dff"))
                    pcModels.insert(leaf.substr(0, leaf.size() - 4));
            // PC dictionaries (the scan's winners)
            for (const auto &[leaf, pf] : disc.pcFiles())
            {
                if (!endsWith(leaf, ".txd"))
                    continue;
                const std::string base = leaf.substr(0, leaf.size() - 4);
                if (base == "fonts" && !modFonts())
                    continue;
                const bool modelTxd = pcModels.count(base) != 0; // the host drawer's model dictionary
                if (modelTxd)
                {
                    ++ignoredPc;
                    if (!weaponIcons())
                        continue;
                }
                std::vector<uint8_t> bytes;
                std::vector<std::string> names;
                // [sa] inside an .img archive: the chunk headers only (a pack's archives hold gigabytes)
                if (pf.length ? !sa::imgtxd::textureNames(pf.path, pf.offset, pf.length, names)
                              : !readFile(pf.path, bytes, 256ull << 20) || !sa::rwpc::listTxdNames(bytes.data(), bytes.size(), names))
                {
                    log += "[sa-texmod] unreadable PC dictionary " + u8(pf.path) + "\n";
                    continue;
                }
                if (base == "plant1") // no dictionary of the disc: only its grass is used
                {
                    Source s;
                    s.scope = "particle";
                    s.mod = pf.mod;
                    s.path = pf.path;
                    s.rel = leaf;
                    s.stamp = pf.stamp;
                    s.bytes = pf.bytes;
                    s.offset = pf.offset;
                    s.length = pf.length;
                    for (const std::string &sheet : grassSheets(names))
                        if (!byKey.count("particle|" + sheet)) // a mod's own particle.txd wins
                        {
                            s.name = s.pcName = sheet;
                            byKey["particle|" + sheet] = s;
                        }
                    continue;
                }
                for (const std::string &n : names)
                {
                    // [sa] A model dictionary stays with the host drawer, except the weapon's HUD picture: the console draws it from
                    // <weapon>.txd / <weapon>icon (and the sniper scope's crosshair), the PC pack carries the same names inside the model's txd
                    if (modelTxd && !weaponHudName(base, lower(n)))
                        continue;
                    Source s;
                    s.scope = base;
                    s.name = lower(n);
                    s.mod = pf.mod;
                    s.path = pf.path;
                    s.rel = leaf;
                    s.pcName = s.name;
                    s.stamp = pf.stamp;
                    s.bytes = pf.bytes;
                    s.offset = pf.offset;
                    s.length = pf.length;
                    byKey[s.scope + "|" + s.name] = std::move(s);
                }
            }
            for (const ModDisc::ModReport &m : mods)
            {
                if (!m.enabled)
                    continue;
                for (const ModDisc::FileReport &f : m.entries)
                {
                    if (f.status != ModDisc::FileStatus::Loaded || !isImageExt(f.ext))
                        continue;
                    Source s;
                    s.path = m.dir / fs::u8path(f.rel);
                    s.name = lower(u8(s.path.stem()));
                    s.scope = scopeOf(f.rel);
                    if (s.scope == "fonts" && !modFonts())
                        continue;
                    s.mod = m.name;
                    s.rel = f.rel;
                    s.bytes = f.bytes;
                    std::error_code ec;
                    const auto t = fs::last_write_time(s.path, ec);
                    if (!ec)
                        s.stamp = static_cast<int64_t>(t.time_since_epoch().count());
                    byKey[s.scope + "|" + s.name] = std::move(s);
                }
            }
            std::vector<Source> out;
            for (auto &[k, s] : byKey)
                out.push_back(std::move(s));
            return out;
        }

        // The memory the replacements of the enabled mods would take if every one were drawn (the upper bound: a texture is only
        // decoded when the game draws it): loose images from their header (width x height x 4 + mip chain, after SA_TEXMOD_MAX_DIM),
        // textures of PC dictionaries from the file size (compressed DXT is 4-8 times smaller than what is held). Worker.
        void estimateMemory(const std::vector<Source> &sources, std::string &log)
        {
            Estimate e;
            e.device = deviceLimitBytes(&e.deviceHow);
            std::map<std::string, ModMem> byMod;
            std::map<std::string, size_t> perPc; // PC dictionary path -> its textures taken
            for (const Source &s : sources)
                if (!s.pcName.empty())
                    ++perPc[s.file()];
            for (const Source &s : sources)
            {
                ModMem &m = byMod[s.mod];
                m.mod = s.mod;
                ++m.files;
                uint64_t b = 0;
                uint32_t dim = 0;
                if (!s.pcName.empty())
                    b = s.bytes * 6 / std::max<size_t>(1, perPc[s.file()]);
                else
                {
                    std::vector<uint8_t> head;
                    uint32_t w = 0, h = 0;
                    std::string format, err;
                    if (readFile(s.path, head, 256ull << 20, 4096) && teximage::probe(head.data(), head.size(), u8(s.path), w, h, format, err) && w && h)
                    {
                        b = texBytes(w, h, g_maxDim);
                        dim = std::max(w, h);
                    }
                    else
                    {
                        ++m.unmeasured; // unreadable: it fails with its reason when drawn; count its file size as a guess
                        b = s.bytes * 4;
                    }
                }
                m.bytes += b;
                m.maxDim = std::max(m.maxDim, dim);
                e.total += b;
                ++e.files;
            }
            for (auto &[k, m] : byMod)
                e.mods.push_back(std::move(m));
            std::sort(e.mods.begin(), e.mods.end(), [](const ModMem &a, const ModMem &b) { return a.bytes > b.bytes; });
            e.over = e.total > e.device;
            const bool capped = e.over && g_budget <= 0 && sa_env::defaultOn("SA_TEXMOD_AUTOCAP");
            g_autoCap = capped ? int64_t(e.device / 4 * 3) : 0;
            std::string warn;
            if (e.files)
            {
                char line[320];
                std::snprintf(line, sizeof(line), "[sa-texmod] memory: %zu replacements would take about %s if all were drawn (the device can take about %s: %s)\n",
                              e.files, mbText(e.total).c_str(), mbText(e.device).c_str(), e.deviceHow.c_str());
                log += line;
                if (capped)
                {
                    char cap[200];
                    std::snprintf(cap, sizeof(cap), "[sa-texmod] memory: more than the device can take: at most %s are kept, textures not drawn for a while are dropped and read again\n",
                                  mbText(uint64_t(g_autoCap.load())).c_str());
                    log += cap;
                }
                else if (e.over)
                {
                    warn = "Texture mods need about " + mbText(e.total) + " of memory (" + std::to_string(e.files) + " replacements) but this device can take about " +
                           mbText(e.device) + ". ";
                    if (!e.mods.empty())
                    {
                        warn += "Biggest: ";
                        for (size_t i = 0; i < e.mods.size() && i < 3; ++i)
                            warn += (i ? ", " : "") + e.mods[i].mod + " (" + mbText(e.mods[i].bytes) + ", " + std::to_string(e.mods[i].files) + " textures)";
                        warn += ". ";
                    }
                    warn += "The game may be ended by the system when it runs out. Switch off the biggest mod in the Mod Bay, or use a smaller texture pack";
                    warn += g_maxDim ? " (textures are already limited to " + std::to_string(g_maxDim) + " px)."
                                     : ", or start with SA_TEXMOD_MAX_DIM=2048 to shrink textures larger than that when they are loaded.";
                }
            }
            {
                std::lock_guard<std::mutex> lock(g_estMutex);
                g_est = std::move(e);
                const bool fresh = warn != g_lastWarning;
                g_lastWarning = warn;
                if (!warn.empty() && fresh)
                {
                    log += "[sa-texmod] WARNING: " + warn + "\n";
                    gtasa::diag::health::note("texmod", "memory: " + warn);
                    gtasa::trainer::showToast(warn, 12.0f);
                }
            }
        }

        // [sa] Tells whether two sources hold the same picture without decoding them: a hash of the native texture's size, its format
        // fields and 4 KB from its middle (a loose image: the file's). Worker
        class Fingerprints
        {
        public:
            uint64_t of(const Source &s)
            {
                auto [file, fresh] = m_files.try_emplace(s.file());
                if (fresh && !s.pcName.empty())
                    sa::imgtxd::eachTexture(s.path, s.offset, s.length, [&](const std::string &name, std::ifstream &in, uint64_t at, uint64_t bytes) {
                        file->second[name] = sample(in, at + 72, bytes > 72 ? bytes - 72 : 0); // behind the platform, the filter and the two names
                    });
                else if (fresh)
                {
                    std::ifstream in(s.path, std::ios::binary);
                    file->second[s.pcName] = sample(in, 0, s.bytes);
                }
                const auto t = file->second.find(s.pcName);
                return t != file->second.end() && t->second ? t->second : s.serial; // unreadable: only like itself
            }

        private:
            static uint64_t sample(std::ifstream &in, uint64_t at, uint64_t bytes)
            {
                std::vector<uint8_t> head, middle;
                const uint64_t n = std::min<uint64_t>(bytes, 4096);
                if (!n || !sa::imgtxd::readRange(in, at, std::min<uint64_t>(bytes, 16), head) ||
                    !sa::imgtxd::readRange(in, at + (bytes - n) / 2, n, middle))
                    return 0;
                for (int i = 0; i < 8; ++i)
                    head.push_back(static_cast<uint8_t>(bytes >> (8 * i)));
                head.insert(head.end(), middle.begin(), middle.end());
                uint64_t plain = 0, interned = 0;
                gsHwUploadHashes(head.data(), static_cast<uint32_t>(head.size()), plain, interned);
                return plain;
            }
            std::unordered_map<std::string, std::unordered_map<std::string, uint64_t>> m_files;
        };

        // [sa] Pictures a mod gives to the children of a disc dictionary. The PC game keeps a road's textures in each dictionary that
        // uses them, the console keeps one copy in their parent (genroads_sfse is empty, its textures are in sanfranroads): a mod that
        // ships genroads_sfse.txd never reached them. Such a parent's texture takes the picture most of its children's dictionaries
        // in the mods have, when
        //  - the child has no texture of that name on the disc,
        //  - the child's mod has pictures for at least half of the parent's children (a pack for the region: the single house of a
        //    small mod must not spread to every building that shares the parent),
        //  - the parent's texture has no picture of its own from the same mod or one of higher priority.
        // No picture held by more than half of those children: left alone. SA_TEXMOD_PARENT=0: never, as before
        class ParentPictures
        {
        public:
            ParentPictures(const Index &index, const std::vector<Source> &sources, const std::unordered_map<std::string, uint32_t> &srcOf,
                           const ModDisc &disc, Fingerprints &prints)
                : m_sources(sources), m_srcOf(srcOf), m_prints(prints)
            {
                if (!sa_env::defaultOn("SA_TEXMOD_PARENT") || sources.empty())
                    return;
                int order = 0;
                for (const ModDisc::ModReport &m : disc.reports())
                    m_order[m.name] = ++order;
                std::map<std::string, std::set<std::string>> modsOf; // dictionary -> the mods with a picture for it
                for (const Source &s : sources)
                    modsOf[s.scope].insert(s.mod);
                for (const auto &[child, parent] : index.discParent)
                {
                    m_children[parent].push_back(child);
                    if (const auto m = modsOf.find(child); m != modsOf.end())
                        for (const std::string &mod : m->second)
                            ++m_covered[parent][mod];
                }
                for (auto &[parent, children] : m_children)
                    std::sort(children.begin(), children.end());
                for (const IndexTex &t : index.tex)
                    if (index.discParent.count(t.txd))
                        m_childHas.insert(t.txd + "|" + t.name);
            }
            // the source for texture `t`, whose own source is `own` (-1: none); -1: no better one
            int64_t pick(const IndexTex &t, int64_t own)
            {
                const auto kids = m_children.find(t.txd);
                if (kids == m_children.end())
                    return -1;
                std::vector<std::pair<uint64_t, uint32_t>> found; // picture, source
                for (const std::string &child : kids->second)
                {
                    const auto s = m_srcOf.find(child + "|" + t.name);
                    if (s == m_srcOf.end() || m_childHas.count(child + "|" + t.name))
                        continue;
                    const std::string &mod = m_sources[s->second].mod;
                    if (m_covered[t.txd][mod] * 2 >= kids->second.size() && (own < 0 || m_order[mod] > m_order[m_sources[size_t(own)].mod]))
                        found.push_back({m_prints.of(m_sources[s->second]), s->second});
                }
                for (const auto &f : found)
                    if (size_t(std::count_if(found.begin(), found.end(), [&](const auto &o) { return o.first == f.first; })) * 2 > found.size())
                    {
                        ++taken;
                        return f.second;
                    }
                return -1;
            }
            size_t taken = 0;

        private:
            const std::vector<Source> &m_sources;
            const std::unordered_map<std::string, uint32_t> &m_srcOf;
            Fingerprints &m_prints;
            std::unordered_map<std::string, int> m_order;                                   // mod -> its place in the load order
            std::unordered_map<std::string, std::vector<std::string>> m_children;           // parent -> children, by name
            std::unordered_map<std::string, std::unordered_map<std::string, size_t>> m_covered; // parent -> mod -> children it has pictures for
            std::unordered_set<std::string> m_childHas; // "child|texture" on the disc
        };

        // the table for the current mods (worker)
        void rebuild(ModDisc &disc, uint64_t gen)
        {
            std::string log;
            auto table = std::make_shared<Table>();
            table->modsGen = gen;
            table->sources = collectSources(disc, table->ignoredPc, log);
            estimateMemory(table->sources, log);
            std::shared_ptr<const Index> index;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                index = g_index;
            }
            if (!table->sources.empty() && !index)
            {
                index = buildIndex(disc, log);
                std::lock_guard<std::mutex> lock(g_mutex);
                g_index = index;
            }
            std::vector<uint64_t> release;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                // serials: the same file (path, texture, time, size) keeps its keys and its decoded copy
                std::set<uint64_t> live;
                for (Source &s : table->sources)
                {
                    uint64_t &serial = g_serialOf[identity(s)];
                    if (!serial)
                        serial = g_nextSerial++;
                    s.serial = serial;
                    live.insert(serial);
                }
                for (auto it = g_serialOf.begin(); it != g_serialOf.end();)
                    it = live.count(it->second) ? std::next(it) : g_serialOf.erase(it);
                for (auto it = g_decoded.begin(); it != g_decoded.end();)
                {
                    if (g_retryFailed && it->second.state == 2) // `texmod reload`: failures are tried again
                    {
                        it = g_decoded.erase(it);
                        continue;
                    }
                    if (live.count(it->first))
                    {
                        ++it;
                        continue;
                    }
                    it->second.releaseTo(release);
                    g_registeredBytes -= std::min(g_registeredBytes, it->second.bytes);
                    it = g_decoded.erase(it);
                }
                g_retryFailed = false;
            }
            if (!release.empty())
                gsHwReleaseHost(release, {});
            // which disc textures each source replaces
            std::unordered_map<std::string, uint32_t> srcOf;
            for (uint32_t i = 0; i < table->sources.size(); ++i)
                srcOf[table->sources[i].scope + "|" + table->sources[i].name] = i;
            const std::unordered_map<std::string, std::string> parents = disc.txdParents();
            std::map<std::tuple<uint32_t, uint16_t, uint16_t>, uint32_t> repOf;
            auto gs = std::make_shared<GSHwTexReplaceTable>();
            Fingerprints prints;
            std::unique_ptr<ParentPictures> parentPictures;
            if (index)
                parentPictures = std::make_unique<ParentPictures>(*index, table->sources, srcOf, disc, prints);
            if (index)
                for (uint32_t ti = 0; ti < index->tex.size(); ++ti)
                {
                    const IndexTex &t = index->tex[ti];
                    if (excluded(t.name))
                        continue;
                    auto s = srcOf.find(t.txd + "|" + t.name);
                    // [sa] not in the mods' dictionary of that name: in the parent their `txdp` lines give it, as the PC game looks
                    if (s == srcOf.end() && !parents.empty())
                    {
                        std::string d = t.txd;
                        for (int up = 0; up < 4 && s == srcOf.end(); ++up)
                        {
                            const auto p = parents.find(d);
                            if (p == parents.end())
                                break;
                            d = p->second;
                            s = srcOf.find(d + "|" + t.name);
                        }
                    }
                    if (s == srcOf.end())
                        s = srcOf.find("|" + t.name);
                    const int64_t own = s == srcOf.end() ? -1 : int64_t(s->second), shared = parentPictures->pick(t, own);
                    if (own < 0 && shared < 0)
                        continue;
                    const uint32_t source = uint32_t(shared >= 0 ? shared : own);
                    const auto key = std::make_tuple(source, t.w, t.h);
                    auto r = repOf.find(key);
                    if (r == repOf.end())
                    {
                        Rep rep;
                        rep.source = source;
                        rep.w = t.w, rep.h = t.h;
                        const uint64_t serial = table->sources[source].serial;
                        rep.fullKey = kFullTag | (serial & 0xFFFFFFFFFFFFull);
                        rep.fitKey = kFitTag | ((serial & 0xFFFFFFull) << 24) | (uint64_t((t.w - 1u) & 0xFFFu) << 12) | ((t.h - 1u) & 0xFFFu);
                        r = repOf.emplace(key, static_cast<uint32_t>(table->reps.size())).first;
                        table->reps.push_back(std::move(rep));
                    }
                    table->reps[r->second].tex.push_back(ti);
                }
            // a source already decoded at the original's size draws one texture for both variants
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                for (Rep &rep : table->reps)
                {
                    const auto d = g_decoded.find(table->sources[rep.source].serial);
                    if (d != g_decoded.end() && d->second.state == 1 && d->second.w == rep.w && d->second.h == rep.h)
                        rep.fitKey = rep.fullKey;
                }
            }
            for (uint32_t id = 0; id < table->reps.size(); ++id)
                for (uint32_t ti : table->reps[id].tex)
                {
                    const IndexTex &t = index->tex[ti];
                    const Rep &rep = table->reps[id];
                    gs->byUpload[t.pixP].push_back({id, rep.fullKey, rep.fitKey, t.clutP});
                    if (t.pixI != t.pixP)
                        gs->byUpload[t.pixI].push_back({id, rep.fullKey, rep.fitKey, t.clutI});
                }
            // [sa] Disc textures with equal pixels and an equal palette in several dictionaries, for which the mods have different
            // pictures: the renderer cannot tell them apart, the first entry is drawn for all. The picture most of those dictionaries
            // have goes first; as many of each: the first on the disc, as before. SA_TEXMOD_VOTE=0: always the first on the disc
            if (sa_env::defaultOn("SA_TEXMOD_VOTE"))
            {
                const int64_t t0 = nowMs();
                size_t moved = 0;
                for (auto &[hash, v] : gs->byUpload)
                    for (size_t i = 0; i + 2 < v.size(); ++i) // two entries are no majority
                    {
                        const uint64_t clut = v[i].clutHash;
                        if (std::any_of(v.begin(), v.begin() + long(i), [&](const GSHwTexReplacement &r) { return r.clutHash == clut; }))
                            continue; // that palette is done
                        if (std::none_of(v.begin() + long(i), v.end(), [&](const GSHwTexReplacement &r) { return r.clutHash == clut && r.id != v[i].id; }))
                            continue;
                        std::vector<std::tuple<uint64_t, size_t, size_t>> count; // picture, votes, first entry
                        for (size_t k = i; k < v.size(); ++k)
                        {
                            if (v[k].clutHash != clut)
                                continue;
                            const uint64_t p = prints.of(table->sources[table->reps[v[k].id].source]);
                            const auto c = std::find_if(count.begin(), count.end(), [&](const auto &x) { return std::get<0>(x) == p; });
                            if (c == count.end())
                                count.push_back({p, 1, k});
                            else
                                ++std::get<1>(*c);
                        }
                        size_t best = 0;
                        for (size_t k = 1; k < count.size(); ++k)
                            if (std::get<1>(count[k]) > std::get<1>(count[best]))
                                best = k;
                        if (best)
                            std::swap(v[i], v[std::get<2>(count[best])]), ++moved;
                    }
                if (moved)
                {
                    char line[160];
                    std::snprintf(line, sizeof(line), "[sa-texmod] %zu shared textures take the picture most of their dictionaries have (%lld ms)\n", moved, (long long)(nowMs() - t0));
                    log += line;
                }
            }
            // [sa] Disc textures that are not replaced but have the same index data as a replaced one (paletted textures that
            // differ only by their palette: small or plain ones in other dictionaries) were drawn with the replacement too: the
            // one-replacement shortcut below dropped the CLUT test, and a CLUT matching no entry took the first one. Such a
            // texture now gets an entry without keys for its CLUT (its own look), and the shortcut only applies when no other
            // disc texture shares the data. SA_TEXMOD_CLUT_GUARD=0: old matching.
            static const bool clutGuard = sa_env::defaultOn("SA_TEXMOD_CLUT_GUARD");
            size_t sharedHashes = 0, keptTextures = 0;
            std::unordered_map<uint64_t, std::vector<uint64_t>> otherCluts; // upload hash -> CLUT hashes of unreplaced textures
            std::unordered_map<uint64_t, std::vector<uint32_t>> otherTex;   // the same, their index textures (for the log)
            if (clutGuard && index)
            {
                std::vector<uint8_t> replaced(index->tex.size(), 0);
                for (const Rep &rep : table->reps)
                    for (uint32_t ti : rep.tex)
                        replaced[ti] = 1;
                for (uint32_t ti = 0; ti < index->tex.size(); ++ti)
                {
                    if (replaced[ti])
                        continue;
                    const IndexTex &t = index->tex[ti];
                    if (gs->byUpload.count(t.pixP))
                    {
                        otherCluts[t.pixP].push_back(t.clutP);
                        otherTex[t.pixP].push_back(ti);
                    }
                    if (t.pixI != t.pixP && gs->byUpload.count(t.pixI))
                    {
                        otherCluts[t.pixI].push_back(t.clutI);
                        otherTex[t.pixI].push_back(ti);
                    }
                }
            }
            std::string sharedNames;
            for (auto &[hash, v] : gs->byUpload) // one replacement for that content: no CLUT test
            {
                const auto o = otherCluts.find(hash);
                if (o != otherCluts.end())
                {
                    ++sharedHashes;
                    if (sharedNames.size() < 600 && !v.empty() && v.front().id < table->reps.size())
                    {
                        const Rep &rep = table->reps[v.front().id];
                        if (!rep.tex.empty())
                            sharedNames += " " + index->tex[rep.tex.front()].txd + "/" + index->tex[rep.tex.front()].name + " ~";
                        for (uint32_t ti : otherTex[hash])
                            sharedNames += " " + index->tex[ti].txd + "/" + index->tex[ti].name;
                        sharedNames += ";";
                    }
                    for (uint64_t c : o->second)
                    {
                        // the same palette as a replaced texture: the same picture, it may take the replacement
                        if (!c || std::any_of(v.begin(), v.end(), [&](const GSHwTexReplacement &r) { return r.clutHash == c; }))
                            continue;
                        GSHwTexReplacement keep;
                        keep.id = 0xFFFFFFFFu;
                        keep.clutHash = c;
                        v.push_back(keep);
                        ++keptTextures;
                    }
                    continue;
                }
                const bool same = std::all_of(v.begin(), v.end(), [&](const GSHwTexReplacement &r) { return r.id == v.front().id; });
                if (same)
                {
                    v.resize(1);
                    v.front().clutHash = 0;
                }
            }
            if (sharedHashes)
            {
                char kept[200];
                std::snprintf(kept, sizeof(kept), "[sa-texmod] %zu replaced textures share their data with textures that are not replaced: %zu of those keep their own look by their palette:",
                              sharedHashes, keptTextures);
                log += kept + sharedNames + "\n";
            }
            if (parentPictures && parentPictures->taken)
                log += "[sa-texmod] " + std::to_string(parentPictures->taken) + " textures of shared dictionaries take the picture their users' dictionaries have in the mods\n";
            table->gs = gs;
            size_t covered = 0;
            std::vector<bool> used(table->sources.size());
            for (const Rep &r : table->reps)
            {
                covered += r.tex.size();
                used[r.source] = used[r.source] || !r.tex.empty();
            }
            std::map<std::string, std::set<std::string>> spare;
            for (size_t i = 0; i < used.size(); ++i)
                if (const Source &s = table->sources[i]; !used[i] && s.pcName.empty())
                    spare[s.mod].insert(lower(s.rel));
            char line[240];
            std::snprintf(line, sizeof(line), "[sa-texmod] table: %zu replacement files/textures, %zu disc textures matched (%zu variants), %zu PC model dictionaries left to the drawer\n",
                          table->sources.size(), covered, table->reps.size(), table->ignoredPc);
            log += line;
            std::fputs(log.c_str(), stderr);
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                g_table = table;
                g_spare = std::move(spare);
                ++g_tableGen;
                g_lastLog = log;
                g_requests.clear();
                g_hits.clear(); // counted per id of the old table
                g_hitsAll.clear();
            }
            gsHwSetTextureReplacements(gs->byUpload.empty() ? nullptr : gs);
        }

        // PS2 alpha (0..128) and the full variant's mip chain
        std::shared_ptr<std::vector<uint32_t>> toPs2(const std::vector<uint32_t> &rgba)
        {
            auto out = std::make_shared<std::vector<uint32_t>>(rgba.size());
            for (size_t i = 0; i < rgba.size(); ++i)
            {
                const uint32_t a = rgba[i] >> 24;
                (*out)[i] = (rgba[i] & 0x00FFFFFFu) | (((a * 128u + 127u) / 255u) << 24);
            }
            return out;
        }

        // the PC dictionary parsed last (its textures are asked for one after another when a car first shows): path + stamp
        std::string g_pcCacheId;
        std::vector<sa::rwpc::Texture> g_pcCache;
        int64_t g_pcCacheUsed = 0;

        // [sa] FONTSTAR: the wanted stars are the character ']'. The PC game takes it from its second font sheet (a star there), the
        // console from the first, where a PC sheet has a plain bracket: with a PC font mod the stars were brackets. The star of the
        // mod's own second sheet goes into that cell (16 columns, rows of 5/64 of the height). Only when the first sheet's glyph is
        // narrow and the second's is wide, so a sheet made for the console keeps its own. SA_FONT_STAR=0: as before
        void fontStar(sa::rwpc::Texture &font1, const sa::rwpc::Texture &font2)
        {
            static const bool on = sa_env::defaultOn("SA_FONT_STAR");
            struct Cell
            {
                uint32_t x, y, w, h;
                explicit Cell(const sa::rwpc::Texture &t) : x(t.width * 13 / 16), y(t.height * 15 / 64), w(t.width / 16), h(t.height * 5 / 64) {}
            };
            const auto inkWidth = [](const sa::rwpc::Texture &t, const Cell &c) { // of the cell, 0..1
                uint32_t lo = c.w, hi = 0;
                for (uint32_t j = 0; j < c.h; ++j)
                    for (uint32_t i = 0; i < c.w; ++i)
                        if ((t.rgba[size_t(c.y + j) * t.width + c.x + i] >> 24) > 128)
                            lo = std::min(lo, i), hi = std::max(hi, i + 1);
                return hi > lo ? float(hi - lo) / float(c.w) : 0.0f;
            };
            for (const sa::rwpc::Texture *t : {static_cast<const sa::rwpc::Texture *>(&font1), &font2})
                if (!on || t->width < 64 || t->height < 64 || t->rgba.size() != size_t(t->width) * t->height || !t->hasAlpha)
                    return;
            const Cell to(font1), from(font2);
            if (inkWidth(font1, to) > 0.5f || inkWidth(font2, from) < 0.6f)
                return;
            for (uint32_t j = 0; j < to.h; ++j)
                for (uint32_t i = 0; i < to.w; ++i)
                    font1.rgba[size_t(to.y + j) * font1.width + to.x + i] =
                        font2.rgba[size_t(from.y + j * from.h / to.h) * font2.width + from.x + i * from.w / to.w];
        }
        void fontStar(std::vector<sa::rwpc::Texture> &dictionary)
        {
            const auto named = [&](const char *name) {
                return std::find_if(dictionary.begin(), dictionary.end(), [&](const sa::rwpc::Texture &t) { return t.name == name; });
            };
            if (const auto a = named("font1"), b = named("font2"); a != dictionary.end() && b != dictionary.end())
                fontStar(*a, *b);
        }

        bool decodeSource(const Source &s, teximage::Image &img, std::string &format, std::string &err)
        {
            if (!s.pcName.empty())
            {
                // [sa] a big dictionary many others share (an archive's la_gene.txd, 44 MB) is asked for in between others: only the
                // wanted texture is decoded, instead of all of them each time
                if (s.length && s.bytes > (8ull << 20) && s.pcName != "font1" && s.rel != "plant1.txd") // font1 wants font2 as well (fontStar)
                {
                    std::vector<uint8_t> bytes;
                    if (!sa::imgtxd::readFileOrRange(s.path, s.offset, s.length, 256ull << 20, bytes))
                        return err = readFailReason(s.path), false;
                    std::vector<sa::rwpc::Texture> one;
                    const std::unordered_set<std::string> only{s.pcName};
                    if (!sa::rwpc::parseTxd(bytes.data(), bytes.size(), one, err, nullptr, &only) || one.empty())
                        return err = err.empty() ? "texture not readable in the PC dictionary (format not supported)" : err, false;
                    img.width = one[0].width, img.height = one[0].height;
                    img.hasAlpha = one[0].hasAlpha;
                    format = "PC txd " + one[0].format;
                    img.rgba = std::move(one[0].rgba);
                    return img.rgba.size() == size_t(img.width) * img.height && img.width && img.height;
                }
                const std::string id = s.file() + "|" + std::to_string(s.stamp);
                if (id != g_pcCacheId)
                {
                    g_pcCacheId.clear();
                    g_pcCache.clear();
                    std::vector<uint8_t> bytes;
                    if (!sa::imgtxd::readFileOrRange(s.path, s.offset, s.length, 256ull << 20, bytes))
                        return err = readFailReason(s.path), false;
                    std::vector<std::string> skipped;
                    if (!sa::rwpc::parseTxd(bytes.data(), bytes.size(), g_pcCache, err, &skipped))
                    {
                        if (err.empty())
                            err = "not a readable PC texture dictionary";
                        return false;
                    }
                    fontStar(g_pcCache);
                    g_pcCacheId = id;
                }
                g_pcCacheUsed = nowMs();
                if (s.rel == "plant1.txd")
                {
                    format = "PC txd grass";
                    return stackGrass(g_pcCache, s.pcName, img) || (err = "grass pictures not readable in the PC dictionary", false);
                }
                for (const sa::rwpc::Texture &t : g_pcCache)
                    if (t.name == s.pcName)
                    {
                        img.width = t.width, img.height = t.height;
                        img.rgba = t.rgba;
                        img.hasAlpha = t.hasAlpha;
                        format = "PC txd " + t.format;
                        return img.rgba.size() == size_t(img.width) * img.height && img.width && img.height;
                    }
                return err = "texture not readable in the PC dictionary (format not supported)", false;
            }
            std::vector<uint8_t> bytes;
            if (!readFile(s.path, bytes, 256ull << 20))
                return err = readFailReason(s.path), false;
            std::string ignored;
            uint32_t w = 0, h = 0;
            teximage::probe(bytes.data(), bytes.size(), u8(s.path), w, h, format, ignored);
            if (std::max(w, h) > 16384)
                return err = "image is " + std::to_string(w) + "x" + std::to_string(h) + " px: over the 16384 px limit, too big to load", false;
            if (!teximage::decode(bytes.data(), bytes.size(), u8(s.path), img, err))
            {
                if (err.empty())
                    err = "the image data is damaged or in a format that is not supported";
                return false;
            }
            return true;
        }

        // decodeSource that never throws: a failed allocation is a reason, not a crash (the game's texture stays)
        bool decodeGuarded(const Source &s, teximage::Image &img, std::string &format, std::string &err)
        {
            try
            {
                const bool ok = decodeSource(s, img, format, err);
                // [sa] SA_TEXMOD_MAX_DIM: the longest side of a replacement is capped (aspect kept)
                if (ok && g_maxDim && std::max(img.width, img.height) > g_maxDim)
                {
                    const double k = double(g_maxDim) / double(std::max(img.width, img.height));
                    teximage::Image small;
                    teximage::resample(img, std::max(1u, uint32_t(img.width * k)), std::max(1u, uint32_t(img.height * k)), small);
                    format += " (" + std::to_string(img.width) + "x" + std::to_string(img.height) + " shrunk by SA_TEXMOD_MAX_DIM=" + std::to_string(g_maxDim) + ")";
                    img = std::move(small);
                }
                return ok;
            }
            catch (const std::bad_alloc &)
            {
                img = teximage::Image{};
                err = "out of memory while loading it: the system has no room left for this texture (use a smaller pack, or SA_TEXMOD_MAX_DIM=2048)";
                return false;
            }
            catch (const std::exception &x)
            {
                img = teximage::Image{};
                err = std::string("loading it failed: ") + x.what();
                return false;
            }
        }

        // [sa] FONTFILL: the disc's own font sheet as the game shows it. models/fonts.txd stores font1 / font2 as 4-bit 512x512
        // swizzled for the GS: the payload goes up as 16-bit 256x256 and is read back as 4-bit; the palette is white + alpha.
        bool discFontSheet(const ModDisc &disc, const std::string &name, teximage::Image &out)
        {
            std::vector<uint8_t> bytes;
            for (const std::string &path : disc.discLooseFiles(".txd"))
                if (endsWith(lower(path), "/fonts.txd") && disc.discLooseFile(path, bytes))
                    break;
            std::vector<teximage::Ps2Texture> list;
            if (!teximage::listPs2Txd(bytes.data(), bytes.size(), list))
                return false;
            for (const teximage::Ps2Texture &t : list)
            {
                if (t.name != name || t.width != 512 || t.height != 512 || t.depth != 4 || t.pixelBytes != 256 * 256 * 2 || t.clutBytes < 64)
                    continue;
                std::vector<uint8_t> vram(GSMem::MEMORY_SIZE);
                const uint8_t *px = bytes.data() + t.pixelOffset, *clut = bytes.data() + t.clutOffset;
                for (uint32_t y = 0; y < 256; ++y)
                    for (uint32_t x = 0; x < 256; ++x)
                        GSMem::WriteCT16(vram.data(), 0, 4, x, y, px[(y * 256 + x) * 2] | (px[(y * 256 + x) * 2 + 1] << 8));
                out.width = t.width, out.height = t.height, out.hasAlpha = true;
                out.rgba.resize(size_t(t.width) * t.height);
                for (uint32_t y = 0; y < t.height; ++y)
                    for (uint32_t x = 0; x < t.width; ++x)
                    {
                        const uint8_t *c = clut + GSMem::ReadP4(vram.data(), 0, 8, x, y) * 4u;
                        const uint32_t a = std::min(255u, (c[3] * 255u + 64u) / 128u);
                        out.rgba[size_t(y) * t.width + x] = c[0] | (c[1] << 8) | (c[2] << 16) | (a << 24);
                    }
                return true;
            }
            return false;
        }

        // [sa] FONTFILL: a mod's font sheet with blank cells takes the game's glyphs there (sa_fontfill.h). Once, when the
        // sheet is decoded. SA_FONT_FILL=0: the sheet as the mod has it
        void fontFill(const std::string &name, teximage::Image &img, std::string &format)
        {
            static const bool on = sa_env::defaultOn("SA_FONT_FILL"), star = sa_env::defaultOn("SA_FONT_STAR");
            const ModDisc *disc = gtasa::mods::current();
            teximage::Image game, sized;
            if (!on || !disc || !img.hasAlpha || !discFontSheet(*disc, name, game))
                return;
            teximage::resample(game, img.width, img.height, sized);
            if (const uint32_t n = sa::fontfill::fillBlankCells(img.rgba, sized.rgba, img.width, img.height, star && name == "font1"))
            {
                format += ", " + std::to_string(n) + " glyphs from the game's sheet";
                std::fprintf(stderr, "[sa-texmod] %s: %u blank glyph cells filled with the game's own\n", name.c_str(), unsigned(n));
            }
        }

        // decode what the GS stage asked for (worker)
        void serve(std::vector<uint32_t> ids)
        {
            std::shared_ptr<const Table> table;
            std::shared_ptr<const Index> index;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                table = g_table;
                index = g_index;
            }
            if (!table)
                return;
            std::sort(ids.begin(), ids.end(), [&](uint32_t a, uint32_t b) {
                return a < table->reps.size() && b < table->reps.size() ? table->reps[a].source < table->reps[b].source : a < b;
            });
            ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
            uint32_t loadedSource = ~0u;
            teximage::Image img;
            std::string format, err;
            bool ok = false;
            int64_t ms = 0;
            for (uint32_t id : ids)
            {
                if (id >= table->reps.size())
                    continue;
                const Rep &rep = table->reps[id];
                const Source &src = table->sources[rep.source];
                {
                    std::lock_guard<std::mutex> lock(g_mutex);
                    const auto d = g_decoded.find(src.serial);
                    if (d != g_decoded.end() && (d->second.state == 2 || (d->second.has(rep.fullKey) && d->second.has(rep.fitKey))))
                        continue; // failed before, or both variants are there
                }
                if (loadedSource != rep.source)
                {
                    loadedSource = rep.source;
                    img = teximage::Image{};
                    err.clear();
                    format.clear();
                    const int64_t t0 = nowMs();
                    ok = decodeGuarded(src, img, format, err);
                    if (ok && index && !rep.tex.empty())
                        if (const IndexTex &t = index->tex[rep.tex.front()]; t.txd == "fonts" && (t.name == "font1" || t.name == "font2"))
                            fontFill(t.name, img, format);
                    ms = nowMs() - t0;
                }
                // (every disc texture the image would replace, so that all its variants go the same way)
                if (ok && g_alphaCheck && src.pcName.empty() && !img.hasAlpha && index)
                    for (const Rep &other : table->reps)
                    {
                        if (other.source != rep.source || !ok)
                            continue;
                        for (uint32_t ti : other.tex)
                            if (ti < index->tex.size() && index->tex[ti].clearPct > kClearPctMin)
                            {
                                char why[200];
                                std::snprintf(why, sizeof(why), "opaque image for %s/%s, which is %u%% see-through: not taken as its replacement (SA_TEXMOD_ALPHA_CHECK=0 takes it)",
                                              index->tex[ti].txd.c_str(), index->tex[ti].name.c_str(), unsigned(index->tex[ti].clearPct));
                                err = why;
                                ok = false;
                                break;
                            }
                    }
                std::vector<uint64_t> made;
                std::map<uint64_t, uint64_t> madeBytes;
                if (ok)
                {
                    bool haveFull;
                    {
                        std::lock_guard<std::mutex> lock(g_mutex);
                        const auto d = g_decoded.find(src.serial);
                        haveFull = d != g_decoded.end() && d->second.has(rep.fullKey);
                    }
                    try
                    {
                        if (!haveFull)
                        {
                            auto px = toPs2(img.rgba);
                            auto mips = std::make_shared<std::vector<uint32_t>>();
                            gsHwBuildMipChain(*px, img.width, img.height, *mips);
                            madeBytes[rep.fullKey] = (px->size() + mips->size()) * 4u;
                            gsHwRegisterHostTextureMips(rep.fullKey, img.width, img.height, px, mips, true);
                            made.push_back(rep.fullKey);
                        }
                        if (rep.fitKey != rep.fullKey)
                        {
                            teximage::Image fit;
                            teximage::resample(img, rep.w, rep.h, fit);
                            auto px = toPs2(fit.rgba);
                            madeBytes[rep.fitKey] = px->size() * 4u;
                            gsHwRegisterHostTextureReloadable(rep.fitKey, rep.w, rep.h, px);
                            made.push_back(rep.fitKey);
                        }
                    }
                    catch (const std::exception &x)
                    {
                        // out of memory while making the host copies: undo the partial work, the game's texture stays
                        if (!made.empty())
                            gsHwReleaseHost(made, {});
                        made.clear();
                        madeBytes.clear();
                        ok = false;
                        err = dynamic_cast<const std::bad_alloc *>(&x)
                                  ? "out of memory while preparing it for drawing: the system has no room left (use a smaller pack, or SA_TEXMOD_MAX_DIM=2048)"
                                  : std::string("preparing it for drawing failed: ") + x.what();
                    }
                }
                std::lock_guard<std::mutex> lock(g_mutex);
                Decoded &d = g_decoded[src.serial];
                d.lastUse = nowMs();
                if (!ok)
                {
                    if (d.state != 2)
                    {
                        ++g_failures;
                        std::fprintf(stderr, "[sa-texmod] %s/%s: %s (the game's texture stays)\n", src.mod.c_str(), src.rel.c_str(), err.c_str());
                        gtasa::diag::health::error("texmod", src.mod + "/" + src.rel + ": " + err);
                    }
                    d.state = 2;
                    d.err = err;
                    continue;
                }
                if (d.state != 1)
                    ++g_decodes;
                d.state = 1;
                d.w = img.width, d.h = img.height;
                d.format = format;
                d.decodeMs = ms;
                for (const auto &[key, b] : madeBytes) // a key made again (its GPU copy was lost) is counted once
                {
                    uint64_t &held = d.keys[key];
                    d.bytes += b - held;
                    g_registeredBytes += b - held;
                    held = b;
                }
            }
        }

        // hits (which replacements are drawn) and the memory budget (worker, once a second)
        void housekeeping()
        {
            if (!g_pcCacheId.empty() && nowMs() - g_pcCacheUsed > 5000) // worker only
            {
                g_pcCacheId.clear();
                g_pcCache = {};
            }
            uint64_t total = 0;
            const auto hits = gsHwTextureReplaceHits(true, total);
            std::vector<uint64_t> release;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                const int64_t now = nowMs();
                for (const auto &[id, n] : hits)
                {
                    g_hits[id] += n;
                    g_hitsAll[id] += n;
                    if (g_table && id < g_table->reps.size())
                    {
                        const auto d = g_decoded.find(g_table->sources[g_table->reps[id].source].serial);
                        if (d != g_decoded.end())
                            d->second.lastUse = now;
                    }
                }
                // [sa] what is held now passes what the device can take: once per rebuild, in words (nothing is dropped)
                static uint64_t warnedGen = ~0ull;
                const uint64_t gen = g_table ? g_table->modsGen : 0;
                const uint64_t device = deviceLimitBytes();
                if (g_registeredBytes > device && warnedGen != gen)
                {
                    warnedGen = gen;
                    const std::string w = "Texture mods now hold " + mbText(g_registeredBytes) + " of memory (the device can take about " + mbText(device) +
                                          "): the game may be ended by the system. Switch off the biggest texture mod in the Mod Bay, or start with SA_TEXMOD_MAX_DIM=2048.";
                    std::fprintf(stderr, "[sa-texmod] WARNING: %s\n", w.c_str());
                    gtasa::diag::health::note("texmod", "memory: " + w);
                    gtasa::trainer::showToast(w, 12.0f);
                }
                const int64_t budget = budgetBytes();
                if (budget <= 0 || int64_t(g_registeredBytes) <= budget) // no cap for packs that fit: nothing is dropped
                    return;
                std::vector<std::pair<int64_t, uint64_t>> byAge; // drop what was not drawn for longest (not in the last 10 s)
                for (const auto &[serial, d] : g_decoded)
                    if (d.state == 1 && now - d.lastUse > 10000)
                        byAge.push_back({d.lastUse, serial});
                std::sort(byAge.begin(), byAge.end());
                for (const auto &[t, serial] : byAge)
                {
                    if (int64_t(g_registeredBytes) <= budget * 3 / 4)
                        break;
                    Decoded &d = g_decoded[serial];
                    d.releaseTo(release);
                    g_registeredBytes -= std::min(g_registeredBytes, d.bytes);
                    ++g_evictions;
                    g_decoded.erase(serial);
                }
            }
            if (!release.empty())
            {
                gsHwReleaseHost(release, {});
                std::shared_ptr<const Table> table;
                {
                    std::lock_guard<std::mutex> lock(g_mutex);
                    table = g_table;
                }
                if (table && table->gs) // the same table again: the GS stage asks for dropped ones when they are drawn again
                    gsHwSetTextureReplacements(table->gs);
            }
        }

        void workerMain()
        {
            uint64_t builtGen = 0;
            int64_t lastHouse = nowMs();
            for (;;)
            {
                std::vector<uint32_t> ids;
                bool force = false, wantIndex = false;
                {
                    std::unique_lock<std::mutex> lock(g_mutex);
                    g_cv.wait_for(lock, std::chrono::milliseconds(250), [] { return !g_requests.empty() || g_forceRebuild || g_wantIndex; });
                    const uint64_t cur = g_table ? g_table->modsGen : 0;
                    for (const auto &[gen, id] : g_requests)
                        if (gen == cur)
                            ids.push_back(id);
                    g_requests.clear();
                    force = g_forceRebuild;
                    g_forceRebuild = false;
                    wantIndex = g_wantIndex && !g_index;
                    g_wantIndex = false;
                }
                ModDisc *disc = gtasa::mods::current();
                if (!disc)
                    continue;
                if (wantIndex)
                {
                    std::string log;
                    auto idx = buildIndex(*disc, log);
                    std::fputs(log.c_str(), stderr);
                    std::lock_guard<std::mutex> lock(g_mutex);
                    g_index = idx;
                }
                const uint64_t gen = disc->generation();
                if (gen != builtGen || force)
                {
                    builtGen = gen;
                    rebuild(*disc, gen);
                    continue; // requests of the old table are void
                }
                if (!ids.empty())
                    serve(std::move(ids));
                if (nowMs() - lastHouse > 1000)
                {
                    lastHouse = nowMs();
                    housekeeping();
                }
            }
        }

        std::string describe(const IndexTex &t)
        {
            char b[160];
            std::snprintf(b, sizeof(b), "%s.txd/%s %ux%u psm %u", t.txd.c_str(), t.name.c_str(), t.w, t.h, t.psm);
            return b;
        }

        void command(const std::string &args, ps2control::Reply reply)
        {
            if (args == "on" || args == "off")
            {
                g_enabled = args == "on";
                gsHwSetTextureReplaceEnabled(g_enabled);
                return reply(std::string("ok texmod ") + args);
            }
            if (args == "reload")
            {
                {
                    std::lock_guard<std::mutex> lock(g_mutex);
                    g_forceRebuild = true;
                    g_retryFailed = true;
                }
                g_cv.notify_one();
                return reply("ok rebuilding (texmod shows the result)");
            }
            // [sa] pick [on|off]: how textures with the same index data were told apart since the last `texmod pick`; off = the old picker
            if (args == "pick" || args == "pick on" || args == "pick off")
            {
                const GSHwTexPickStats s = gsHwTexturePickTake();
                if (args != "pick")
                    gsHwSetTexturePick(args == "pick on");
                char line[240];
                std::snprintf(line, sizeof(line), "ok lookups=%llu remembered=%llu unmatched=%llu flips=%llu textures=%zu flipping=%zu", (unsigned long long)s.lookups,
                              (unsigned long long)s.remembered, (unsigned long long)s.unmatched, (unsigned long long)s.flips, s.textures, s.flipping);
                return reply(line);
            }
            if (args == "mem") // what the replacements of the enabled mods would take, per mod, against the device
            {
                std::lock_guard<std::mutex> elock(g_estMutex);
                std::string out = "ok estimate=" + mbText(g_est.total) + " files=" + std::to_string(g_est.files) + " device_limit=" + mbText(g_est.device) +
                                  " (" + g_est.deviceHow + ") over=" + (g_est.over ? "yes" : "no") + " held_now=" + mbText(g_registeredBytes) +
                                  " max_dim=" + std::to_string(g_maxDim) + " budget=" + (budgetBytes() > 0 ? mbText(uint64_t(budgetBytes())) : std::string("none"));
                for (const ModMem &m : g_est.mods)
                    out += " ;; " + m.mod + ": " + mbText(m.bytes) + ", " + std::to_string(m.files) + " textures, largest side " + std::to_string(m.maxDim) +
                           " px" + (m.unmeasured ? ", " + std::to_string(m.unmeasured) + " unreadable" : std::string());
                return reply(out);
            }
            if (args == "probe on" || args == "probe off")
            {
                gsHwTextureProbe(args == "probe on");
                if (args == "probe on")
                {
                    std::lock_guard<std::mutex> lock(g_mutex);
                    g_wantIndex = true;
                }
                g_cv.notify_one();
                return reply("ok probe " + args.substr(6));
            }
            std::lock_guard<std::mutex> lock(g_mutex);
            const std::shared_ptr<const Table> table = g_table;
            const std::shared_ptr<const Index> index = g_index;
            if (args.rfind("probe ", 0) == 0 && index) // probe DICT: the textures of that dictionary seen since the last probe
            {
                const std::string dict = lower(args.substr(6));
                std::string out = "ok";
                for (uint64_t h : gsHwTextureProbeTake())
                    if (const auto it = index->byHash.find(h); it != index->byHash.end() && index->tex[it->second].txd == dict)
                        out += " ;; " + describe(index->tex[it->second]);
                return reply(out);
            }
            if (args == "probe")
            {
                if (!index)
                    return reply("err no index yet (texmod probe on builds it)");
                size_t others = 0;
                uint64_t keyedBinds = 0, otherBinds = 0;
                const std::vector<uint64_t> seen = gsHwTextureProbeTake(&others, &keyedBinds, &otherBinds);
                size_t known = 0;
                std::map<std::string, size_t> byTxd;
                for (uint64_t h : seen)
                    if (const auto it = index->byHash.find(h); it != index->byHash.end())
                    {
                        ++known;
                        ++byTxd[index->tex[it->second].txd];
                    }
                std::vector<std::pair<size_t, std::string>> top;
                for (const auto &[t, n] : byTxd)
                    top.push_back({n, t});
                std::sort(top.rbegin(), top.rend());
                std::string out = "ok content-keyed textures seen=" + std::to_string(seen.size()) + " in_index=" + std::to_string(known) +
                                  " dictionaries=" + std::to_string(byTxd.size()) + " not_content_keyed=" + std::to_string(others) +
                                  " draws_content_keyed=" + std::to_string(keyedBinds) + " draws_other=" + std::to_string(otherBinds);
                for (size_t i = 0; i < top.size() && i < 25; ++i)
                    out += " ;; " + top[i].second + ".txd " + std::to_string(top[i].first);
                return reply(out);
            }
            if (args.rfind("find ", 0) == 0)
            {
                if (!index)
                    return reply("err no index yet (built when a texture mod is there, or by texmod probe on)");
                const std::string name = lower(args.substr(5));
                std::string out = "ok";
                size_t n = 0;
                for (const IndexTex &t : index->tex)
                    if (t.name == name || t.txd == name)
                    {
                        if (++n <= 60)
                            out += " ;; " + describe(t);
                    }
                return reply(out + " ;; " + std::to_string(n) + " found");
            }
            if (args == "list")
            {
                std::string out = "ok";
                if (!table)
                    return reply("ok no table yet");
                std::vector<size_t> perSource(table->sources.size(), 0);
                std::vector<uint64_t> hitsPerSource(table->sources.size(), 0);
                for (uint32_t id = 0; id < table->reps.size(); ++id)
                {
                    perSource[table->reps[id].source] += table->reps[id].tex.size();
                    if (const auto h = g_hitsAll.find(id); h != g_hitsAll.end())
                        hitsPerSource[table->reps[id].source] += h->second;
                }
                for (size_t i = 0; i < table->sources.size(); ++i)
                {
                    const Source &s = table->sources[i];
                    std::string state = "waiting (not drawn yet)";
                    if (const auto d = g_decoded.find(s.serial); d != g_decoded.end())
                        state = d->second.state == 1 ? std::to_string(d->second.w) + "x" + std::to_string(d->second.h) + " " + d->second.format + " " +
                                                           std::to_string(d->second.decodeMs) + " ms"
                              : d->second.state == 2 ? "FAILED: " + d->second.err
                                                     : state;
                    out += " ;; " + (s.scope.empty() ? std::string("*") : s.scope) + ".txd/" + s.name + " <- " + s.mod + "/" + s.rel +
                           (s.pcName.empty() ? "" : " (PC txd)") + " matches=" + std::to_string(perSource[i]) + " drawn=" +
                           std::to_string(hitsPerSource[i]) + " " + state;
                }
                return reply(out);
            }
            if (args == "hits")
            {
                std::string out = "ok";
                if (table)
                    for (const auto &[id, n] : g_hits)
                        if (id < table->reps.size())
                        {
                            const Rep &r = table->reps[id];
                            const Source &s = table->sources[r.source];
                            std::string where;
                            for (size_t k = 0; k < r.tex.size() && k < 4 && index; ++k)
                                where += (k ? "," : "") + index->tex[r.tex[k]].txd;
                            if (r.tex.size() > 4)
                                where += ",+" + std::to_string(r.tex.size() - 4);
                            out += " ;; " + s.name + " " + std::to_string(r.w) + "x" + std::to_string(r.h) + " in " + where + ": " +
                                   std::to_string(n) + " binds (" + s.mod + ")";
                        }
                g_hits.clear();
                return reply(out);
            }
            size_t covered = 0;
            if (table)
                for (const Rep &r : table->reps)
                    covered += r.tex.size();
            size_t ready = 0, failed = 0;
            for (const auto &[serial, d] : g_decoded)
                ready += d.state == 1, failed += d.state == 2;
            uint64_t drawn = 0;
            for (const auto &[id, n] : g_hitsAll)
                drawn += n;
            double estMb = 0, deviceMb = 0;
            {
                std::lock_guard<std::mutex> elock(g_estMutex);
                estMb = g_est.total / 1048576.0, deviceMb = g_est.device / 1048576.0;
            }
            char buf[800];
            std::snprintf(buf, sizeof(buf),
                          "ok %s sources=%zu matched=%zu variants=%zu decoded=%zu failed=%zu mb=%.1f est_all_mb=%.0f device_mb=%.0f max_dim=%u "
                          "budget_mb=%lld(0=none) requests=%llu decodes=%llu "
                          "evictions=%llu binds=%llu index=%s dictionaries=%zu textures=%zu index_ms=%lld pc_model_txds=%zu gen=%llu",
                          g_enabled ? "on" : "off", table ? table->sources.size() : 0, covered, table ? table->reps.size() : 0, ready, failed,
                          g_registeredBytes / 1048576.0, estMb, deviceMb, unsigned(g_maxDim), (long long)(budgetBytes() >> 20), (unsigned long long)g_requestCount,
                          (unsigned long long)g_decodes, (unsigned long long)g_evictions, (unsigned long long)drawn, index ? "yes" : "no",
                          index ? index->dictionaries : 0, index ? index->tex.size() : 0, (long long)(index ? index->ms : 0),
                          table ? table->ignoredPc : 0, (unsigned long long)(table ? table->modsGen : 0));
            reply(buf);
        }
    }

    std::set<std::string> spareImages(const std::string &mod)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const auto it = g_spare.find(mod);
        return it == g_spare.end() ? std::set<std::string>() : it->second;
    }
    uint64_t tableGeneration() { return g_tableGen.load(); }

    void registerSettings()
    {
        settings::Spec s;
        s.key = "mods.fonts";
        s.page = "Game";
        s.section = "Mods";
        s.label = "Mod fonts";
        s.help = "Use the letters a mod brings. Off: the game's own text; the rest of the mod stays.";
        s.defaultValue = 1;
        s.apply = settings::Apply::Restart;
        s.env = "SA_MODS_FONTS";
        settings::add(std::move(s));
    }

    void registerFormats()
    {
        if (sa_env::off("SA_TEXMOD"))
            return;
        namespace formats = gtasa::mods::formats;
        for (const char *ext : {".png", ".tga", ".dds"})
        {
            const formats::Handler *old = formats::find(ext);
            if (!old)
                continue;
            formats::Handler h = *old;
            h.planned.clear();
            h.acceptLoose = [](const formats::HostFile &f, std::string &note) {
                if (std::string why; docImage(f.path, f.rel, why))
                {
                    note = "documentation picture, not a texture: " + why + " (a folder <dictionary>.txd makes it a texture)";
                    return false;
                }
                std::vector<uint8_t> head;
                uint32_t w = 0, hgt = 0;
                std::string format, err;
                if (!readFile(f.path, head, 256ull << 20, 4096) ||
                    !teximage::probe(head.data(), head.size(), u8(f.path), w, hgt, format, err))
                {
                    note = "texture image not readable: " + (err.empty() ? std::string("unreadable or over 256 MB") : err);
                    return false;
                }
                const std::string scope = scopeOf(f.rel);
                note = "texture " + lower(u8(f.path.stem())) + " (" + std::to_string(w) + "x" + std::to_string(hgt) + " " + format +
                       "): replaces the texture of that name " + (scope.empty() ? "in every dictionary" : "in " + scope + ".txd") +
                       " (texmod list)";
                return true;
            };
            formats::registerHandler(h);
        }
        // a PC dictionary named after a disc one replaces its textures by name; with the host drawer off nobody else takes it
        if (const formats::Handler *txd = formats::find(".txd"); txd && !txd->acceptPc)
        {
            formats::Handler h = *txd;
            h.hostDrawable = true;
            h.acceptPc = [](const formats::HostFile &f, std::string &note) {
                std::vector<std::string> names;
                if (!f.data || !sa::rwpc::listTxdNames(f.data->data(), f.data->size(), names))
                {
                    note = "not readable";
                    return false;
                }
                note = std::to_string(names.size()) + " textures, replacing those of the same names";
                return true;
            };
            formats::registerHandler(h);
        }
    }

    void install()
    {
        const bool off = sa_env::off("SA_TEXMOD");
        gtasa::diag::health::add("texmod", "loose .png / .dds / .tga textures by name (SA_TEXMOD=0: off)", !off && gtasa::mods::current(), [] {
            g_enabled = false;
            gsHwSetTextureReplaceEnabled(false);
        });
        if (off)
            return;
        if (!gtasa::mods::current())
            return;
        if (const int e = sa_env::intOr("SA_TEXMOD_BUDGET_MB", 0); e > 0) // opt-in cap (default: none)
            g_budget = int64_t(e) << 20;
        if (const int e = sa_env::intOr("SA_TEXMOD_MAX_DIM", 0); e > 0) // opt-in size cap (default: off)
            g_maxDim = std::max<uint32_t>(16u, uint32_t(e));
        // the Mod Bay's detail page: the memory the mod's replacements cost, in the "What it changes" text
        gtasa::modmgr::registerCardNote([](const std::string &modName) -> std::string {
            std::lock_guard<std::mutex> lock(g_estMutex);
            for (const ModMem &m : g_est.mods)
                if (m.mod == modName)
                {
                    std::string t = "Texture memory: " + std::to_string(m.files) + " replacement textures, about " + mbText(m.bytes) +
                                    " if all are drawn (an estimate; the device can take about " + mbText(g_est.device) + " in all, these mods together need " +
                                    mbText(g_est.total) + ").";
                    if (m.unmeasured)
                        t += " " + std::to_string(m.unmeasured) + " could not be read (listed as failed in `texmod list`; the game's textures stay).";
                    if (g_est.over && g_autoCap.load() > 0)
                        t += " Only the textures in use are kept, at most " + mbText(uint64_t(g_autoCap.load())) + ".";
                    else if (g_est.over)
                        t += " WARNING: too much for this device. Switch off the biggest texture mod (" + g_est.mods.front().mod +
                             "), use a smaller pack" + (g_maxDim ? std::string(".") : ", or start with SA_TEXMOD_MAX_DIM=2048 to shrink big textures.");
                    return t;
                }
            return {};
        });
        gsHwSetTextureReplaceRequest(&requestHook);
        std::thread(workerMain).detach();
        // texmod [list|hits|find NAME|on|off|reload|probe on|off|probe]
        ps2control::addCommand("texmod", [](const std::string &args, ps2control::Reply reply) { command(args, std::move(reply)); });
    }
}

// [sa] Headless check of the IPL side of "Saves and map mods" (docs/MODS_MAPS.md): Remapper::alignIplToDisc with an object the mod
// moved, and markSaveOrder (src/game/sa_mapmods.cpp). Made-up names only. tools/mods_mapsave_check.py builds and runs it.
#include "game/sa_mapmods.h"

#include <cstdio>

static int g_fail = 0;
#define CHECK(c, what) do { const bool ok = (c); std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); g_fail += !ok; } while (0)

int main()
{
    namespace mm = gtasa::mapmods;
    using Bytes = std::vector<uint8_t>;
    auto bytes = [](const std::string &s) { return Bytes(s.begin(), s.end()); };
    auto text = [](const Bytes &b) { return std::string(b.begin(), b.end()); };
    const std::string tail = ", 0, 0, 0, 1, -1\n";
    const std::string house = "10, house, 0, 1, 1, 1" + tail, tag = "11, tag_one, 256, 50, 50, 15.1" + tail, lamp = "12, lamp, 0, 9, 9, 1" + tail;
    const std::string lowered = "11, tag_one, 256, 50, 50, 14.5" + tail, added = "13, tree, 0, 3, 3, 1" + tail;
    auto file = [](const std::string &lines) { return "inst\n" + lines + "end\n"; };
    const Bytes disc = bytes(file(house + tag + lamp));

    size_t kept = 0, moved = 0;
    const std::string aligned = text(mm::Remapper::alignIplToDisc(bytes(file(added + house + lowered + lamp)), disc, kept, moved));
    CHECK(aligned == file(house + lowered + lamp + added), "align: a moved object takes the disc's place once, the mod's own line comes last");
    const std::string far = text(mm::Remapper::alignIplToDisc(bytes(file(house + "11, tag_one, 256, 90, 50, 15.1" + tail + lamp)), disc, kept, moved));
    CHECK(far.find(tag) != std::string::npos && far.find("90, 50") != std::string::npos, "align: the same model far away is another object");

    auto area = [](uint32_t v) { return std::to_string(v); };
    mm::SaveOrder order;
    const std::string marked = text(mm::markSaveOrder(bytes(aligned), &disc, order));
    CHECK(marked == file(house + "11, tag_one, " + area(256u | mm::kMarkMoved) + ", 50, 50, 14.5" + tail + lamp + "13, tree, " + area(mm::kMarkNew) + ", 3, 3, 1" + tail),
          "marks: the moved line and the new one");
    CHECK(order.newLines == 1 && order.gaps.empty(), "marks: one new line counted, no gap");
    CHECK(text(mm::markSaveOrder(disc, &disc, order)) == text(disc) && order.newLines == 1, "marks: the disc's own file stays byte for byte");

    const std::string other = text(mm::markSaveOrder(bytes(file(added + lamp)), &disc, order));
    const uint32_t isNew = mm::kMarkNew | mm::kMarkKeepTag;
    CHECK(other == file("13, tree, " + area(isNew | mm::kMarkGap) + ", 3, 3, 1" + tail + "12, lamp, " + area(isNew) + ", 9, 9, 1" + tail),
          "marks: a file that is not the disc's is all new");
    CHECK(order.gaps.size() == 1 && order.gaps[0] == std::vector<int>({10, 11, 12}), "marks: it leaves the disc's three places free");
    mm::SaveOrder own;
    mm::markSaveOrder(bytes(file(added)), nullptr, own);
    CHECK(own.newLines == 1 && own.gaps.empty(), "marks: a file the disc does not have is new and leaves nothing free");
    std::printf(g_fail ? "%d failed\n" : "all ok\n", g_fail);
    return g_fail != 0;
}

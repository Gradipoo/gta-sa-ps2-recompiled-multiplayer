// [sa] The tables this build moved (tools/relocate_tables.py, src/game/sa_wideids.h), as the ONE table the achievements read
// callback translates by: an address an achievement names in an ORIGINAL table range is read from the moved table when the
// element layout is the same. docs/ACHIEVEMENTS.md "The memory map" lists the same rows. Header-only, standard C++ (the
// headless check includes it).
//
// What can NOT be translated by an address offset is listed here too (translatable = false) so the stage that reads the real set
// can warn about an achievement that uses it:
//   cargrp (CPopulation::m_CarGroups): 23 members of 2 bytes per group (46 B) became 64 (128 B) - a changed stride;
//   ids themselves: the TXD / COL / IPL / ... streaming kinds start W ids higher (SA_ID_EXTRA ...), so a VALUE that is such an id
//     (a CStreamingInfo link, a model's TXD id) is not the PS2's number; model ids 0..15079 are unchanged;
//   CVehicleModelInfo upgrade slots 18.. (a host side table, not guest memory), the loaded-vehicle ring (8 slots became 64: the
//     wrap point of the ring index differs).
// Nothing else the build moved is in guest tables: globals, stats, mission flags and script variables keep their PS2 addresses.
#pragma once

#include "core/achievements/client.h"
#include "game/sa_wideids.h"

#include <cstdint>
#include <string>
#include <vector>

namespace gtasa::ach
{
    using namespace ::core::ach; // the shared module (src/core/achievements/client.h)

    // Where the build put each table, and the id shifts. fromBuild() reads sa_wideids.h (the CMake values); a test builds its own.
    struct TableConfig
    {
        uint32_t modelPtrs, stream, cargen, img, objdat, carcols, darkel, vislist, lodlist, invlist, scratchlod, loadedveh,
            cargrp, cargrpcnt, pedgrp, pedgrpcnt;
        uint32_t carGrpMembers;                          // 23 = the PS2's layout, 64 = widened (stride 128)
        uint32_t idExtra, txdExtra, colExtra, iplExtra; // the stream kind shifts

        static TableConfig fromBuild()
        {
            namespace w = ::gtasa::wideids;
            return {w::kModelInfoPtrs, w::kStreamingInfo, w::kCarGenerators, w::kImageTable, w::kObjectDat, w::kCarCols, w::kDarkel,
                    w::kVisList, w::kLodList, w::kInvList, w::kScratchLod, w::kLoadedVeh, w::kCarGrp, w::kCarGrpCnt, w::kPedGrp,
                    w::kPedGrpCnt, w::kCarGrpMembers, w::kIdExtra, w::kTxdExtra, w::kColExtra, w::kIplExtra};
        }
        // The relocation pass's default layout (what the committed constants say: the tables in the block at 0x09F00000, the
        // 5900 / 2390 / 145 / 0 id extras, car groups widened)
        static TableConfig relocatedDefaults()
        {
            namespace w = ::gtasa::wideids;
            return {w::kBlockBase, 0x09F20000u, w::kCarGenRelocBase, w::kImageRelocBase, w::kObjectDatRelocBase, w::kCarColsRelocBase,
                    w::kDarkelRelocBase, w::kVisListRelocBase, w::kLodListRelocBase, w::kInvListRelocBase, w::kScratchLodRelocBase,
                    w::kLoadedVehRelocBase, w::kCarGrpRelocBase, w::kCarGrpCntRelocBase, w::kPedGrpRelocBase, w::kPedGrpCntRelocBase,
                    w::kCarGrpRelocMembers, 5900u, 2390u, 145u, 0u};
        }
    };

    struct TableRow
    {
        const char *name;
        uint32_t original;     // the PS2's address (RA space: the scratchpad table as 0x0200xxxx)
        uint32_t bytes;        // the original table's size in bytes
        uint32_t current;      // where this build keeps it (guest RAM address)
        bool translatable;     // same element layout: an address in `original` is read at the same element of `current`
        const char *note;
    };

    // The original streaming-info kind bases (CStreaming ids): models 0.., TXD, COL, IPL, DAT, IFP, RRR, script; end 0x4DD3
    constexpr uint32_t kStreamKindBase[8] = {0u, 0x3AE8u, 0x4902u, 0x4A01u, 0x4B01u, 0x4B41u, 0x4BF5u, 0x4DD0u};
    constexpr uint32_t kStreamKindEnd = 0x4DD3u;
    constexpr uint32_t kStreamEntryBytes = 12u;

    inline std::vector<TableRow> tableRows(const TableConfig &c)
    {
        namespace w = ::gtasa::wideids;
        constexpr uint32_t kScratchRa = kRaScratchBase + (::gtasa::wideids::kOriginalScratchLod - 0x70000000u);
        const bool carGrpSame = c.carGrpMembers == 23u;
        return {
            {"modelinfo-ptrs", w::kOriginalModelInfoPtrs, 15080u * 4u, c.modelPtrs, true, "CModelInfo::ms_modelInfoPtrs; model ids 0..15079 unchanged; the pointers are heap addresses and stay valid"},
            {"streaming-info", w::kOriginalStreamingInfo, kStreamKindEnd * kStreamEntryBytes, c.stream, true,
             "CStreamingInfo[ids 0..0x4DD2], 12 B: translated per kind (each kind's base moved by the id extras); the id-valued fields inside (next / prev links) hold the NEW ids; the spare entries and list heads after 0x4DD2 are not translated"},
            {"cargen", w::kOriginalCarGenerators, 400u * 0x20u, c.cargen, true, "CTheCarGenerators::CarGeneratorArray[400] of 0x20 B (1000 slots now)"},
            {"image-table", w::kOriginalImageTable, 8u * 0x24u, c.img, true, "CStreaming::ms_files[8] of 0x24 B (120 slots now)"},
            {"object-dat", w::kOriginalObjectDat, 160u * 0x50u, c.objdat, true, "CObjectData::ms_aObjectInfo[160] of 0x50 B (500 slots now)"},
            {"car-colours", w::kOriginalCarCols, 128u * 4u, c.carcols, true, "CVehicleModelInfo::ms_vehicleColourTable[128] RGBA (400 slots now)"},
            {"darkel-kills", w::kOriginalDarkel, 800u * 4u, c.darkel, true, "CDarkel::RegisteredKills[800][2] int16 (one per model id now)"},
            {"visible-list", w::kOriginalVisList, 1000u * 4u, c.vislist, true, "CRenderer::ms_aVisibleEntityPtrs[1000] (3000 now); changes every frame"},
            {"visible-lod-list", w::kOriginalLodList, 1000u * 4u, c.lodlist, true, "CRenderer::ms_aVisibleLodPtrs[1000] (3000 now); changes every frame"},
            {"invisible-list", w::kOriginalInvList, 149u * 4u, c.invlist, true, "CRenderer::ms_aInVisibleEntityPtrs[149] (300 now); changes every frame"},
            {"scratchpad-lod-list", kScratchRa, 1019u * 8u, c.scratchlod, true, "AddToLodRenderList's list in the scratchpad (RA 0x02000018..), now in guest RAM (4096 slots)"},
            {"loaded-peds", w::kOriginalLoadedVeh, 8u * 4u, c.loadedveh, true, "CStreaming::ms_pedsLoaded[8], the loaded pedestrian models (64 slots now: a set sees the first 8)"},
            {"car-groups", w::kOriginalCarGrp, 34u * 23u * 2u, c.cargrp, carGrpSame, "CPopulation::m_CarGroups[34][23] u16 (46 B per group): widened to [64][64] (128 B per group), a changed stride: NOT translated"},
            {"car-group-counts", w::kOriginalCarGrpCnt, 34u * 2u, c.cargrpcnt, true, "CPopulation::m_nNumCarsInGroup[34] u16 (64 now)"},
            {"ped-groups", w::kOriginalPedGrp, 57u * 21u * 2u, c.pedgrp, true, "CPopulation::m_PedGroups[57][21] u16 (42 B per group, 64 groups now)"},
            {"ped-group-counts", w::kOriginalPedGrpCnt, 57u * 2u, c.pedgrpcnt, true, "CPopulation::m_nNumPedsInGroup[57] u16 (64 now)"},
        };
    }

    // The ranges the read callback translates for this build: every translatable table that is not where the PS2 had it.
    inline std::vector<MovedRange> movedRanges(const TableConfig &c)
    {
        namespace w = ::gtasa::wideids;
        std::vector<MovedRange> out;
        for (const TableRow &r : tableRows(c))
        {
            if (!r.translatable || r.current == r.original)
                continue;
            if (std::string(r.name) == "streaming-info")
                continue; // by kind below
            out.push_back({r.original, r.bytes, r.current, r.name});
        }
        const uint32_t shift[8] = {0u, c.idExtra, c.idExtra + c.txdExtra, c.idExtra + c.txdExtra + c.colExtra,
                                   c.idExtra + c.txdExtra + c.colExtra + c.iplExtra, c.idExtra + c.txdExtra + c.colExtra + c.iplExtra,
                                   c.idExtra + c.txdExtra + c.colExtra + c.iplExtra, c.idExtra + c.txdExtra + c.colExtra + c.iplExtra};
        for (int k = 0; k < 8; ++k)
        {
            const uint32_t b = kStreamKindBase[k], e = k == 7 ? kStreamKindEnd : kStreamKindBase[k + 1];
            const uint32_t from = w::kOriginalStreamingInfo + b * kStreamEntryBytes, to = c.stream + (b + shift[k]) * kStreamEntryBytes;
            if (from != to)
                out.push_back({from, (e - b) * kStreamEntryBytes, to, "streaming-info"});
        }
        return out;
    }
}

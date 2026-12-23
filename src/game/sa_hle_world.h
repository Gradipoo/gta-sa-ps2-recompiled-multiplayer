// [sa] Native building renderer for CCustomBuildingDNPipeline (0xd806)
#pragma once

namespace sa::hleworld
{
    void install();
    // 0 / 1 / 2 (both, compared) / -1 = as SA_WORLD_QUICK_KEY says: how a world batch's content key is made
    void setQuickKey(int mode);
}

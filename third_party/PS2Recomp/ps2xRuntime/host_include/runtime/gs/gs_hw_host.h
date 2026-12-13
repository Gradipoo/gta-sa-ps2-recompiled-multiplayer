// [sa] More of the GS renderer's interface, for the app's own code only. Not in include/runtime/gs/gs_hw.h: every file below include/ is
// part of the game pack's interface id (CMakeLists.txt, SA_PACK_ABI), and a new declaration there would make the app refuse every pack
// players have made. What the recompiled code does not see goes here (tools/pack_abi_check.py).
#pragma once

#include "runtime/gs/gs_hw.h"

// The five-argument gsHwRegisterHostTextureMips with `reloadable` (a texture replacement whose owner can read its file again): the CPU
// copy is dropped once the GPU has the texture, so it is held once, not twice (SA_HOST_TEX_DROP=0 keeps it). Any thread.
void gsHwRegisterHostTextureMips(uint64_t key, uint32_t width, uint32_t height, std::shared_ptr<const std::vector<uint32_t>> pixels,
                                 std::shared_ptr<const std::vector<uint32_t>> mips, bool reloadable);
// True: the GPU's copy went too (the anisotropy was changed): the renderer asked for the replacement again and it must be registered
// again. Any thread.
bool gsHwHostTextureLost(uint64_t key);

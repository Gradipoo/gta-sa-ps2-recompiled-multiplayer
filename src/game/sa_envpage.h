// [sa] F2 > Overrides for San Andreas: the switches that matter to its players (memory, texture arena, mod drawing, menu); the page is
// core/settings/env_page.h (docs/ENV_OVERRIDES.md).
#pragma once

#include "core/settings/env_page.h"

#include <filesystem>

namespace gtasa::envpage
{
    // After platform::applyEnvFile, with the file's path. Registers the page's rows (transient: they live in env.txt, not in sa.ini).
    void registerSettings(const std::filesystem::path &envFile);
}

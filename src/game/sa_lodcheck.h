// [sa] `lodcheck`: which drawn buildings have no ground under them in the picture (sa_lodcheck.cpp).
#pragma once

namespace gtasa::lodcheck
{
    // Main thread: adds the `lodcheck` control command (a diagnostic, nothing is hooked).
    void install();
    // Game thread, once per ConstructRenderList after the game's own: answers a waiting `lodcheck` from the finished lists.
    void frame();
}

#!/usr/bin/env python3
"""The F5 menu under a real mouse (tests/tab_menu/tab_menu_mouse_check.cpp): builds the shared tab menu (src/ui/tab_menu.cpp and what it
draws with) with this computer's C++ compiler and Dear ImGui, gives it made-up pages, and moves, clicks, holds and turns the wheel of a
simulated mouse. No SDL, no game, no window. A hidden run of the game has no mouse, so this is the check of the mouse.

    python3 tools/tab_menu_mouse_check.py

Dear ImGui comes from deps/imgui (tools/deps.py) or the folder SA_IMGUI names; neither there: exit 77 (could not run).
Exits non-zero on a failure.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

UI = ("tab_menu", "menu_touch", "menu_touch_draw", "unified_menu_draw", "unified_nav", "list_scroll", "help_card", "theme", "theme_size", "menu_fit",
      "menu_fit_draw", "prompts", "prompts_core", "prompts_menus", "overlay_exit", "pad_nav", "gametext", "achievement_card_core")


def main():
    imgui = os.environ.get("SA_IMGUI") or os.path.join(headless.ROOT, "deps", "imgui")
    if not os.path.exists(os.path.join(imgui, "imgui.cpp")):
        print("tab_menu_mouse_check: no Dear ImGui: deps/imgui is not in this tree (python tools/deps.py fetches it) and SA_IMGUI is not set")
        sys.exit(77)
    sources = ["tests/tab_menu/tab_menu_mouse_check.cpp"] + ["src/ui/%s.cpp" % n for n in UI]
    sources += [os.path.join(imgui, n + ".cpp") for n in ("imgui", "imgui_draw", "imgui_tables", "imgui_widgets")]
    headless.run_check(__doc__, "tab_menu_mouse_check", sources, label="tab-menu-mouse-check", deps=["src/ui/*.h"], flags=("-std=c++20", "-O1"),
                       includes=(imgui, "third_party/PS2Recomp/ps2xRuntime/include"))


if __name__ == "__main__":
    main()

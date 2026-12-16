#!/usr/bin/env python3
"""The converted code is compiled with the same command as in the last release, or every player's update compiles all of it again.

Ninja compiles a file again when its command changed. The converted code and our own sources share the target ps2EntryRunner, so an
include folder, a definition or an option added to that target (or PUBLIC to a library it links) is in the converted code's command
too. CMakeLists.txt gives such things to our own sources alone (`_sa_own`). This check reads a configured build (compile_commands.json or
build.ninja) and compares the command's shape, paths and table numbers left out, with tools/generated_command.txt.

    python3 tools/generated_command_check.py [BUILD_TREE]     default build/release; exit 2 when there is none
    python3 tools/generated_command_check.py --write TREE     a change that is worth it: the new shape (say it in the release notes)
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import toolchain as tc  # noqa: E402

KNOWN = os.path.join(tc.ROOT, "tools", "generated_command.txt")


def shape(tree):
    """The definitions and include folders (from the project's or the build's root) of a converted file, sorted: what this project
    adds. Compiler, optimisation and system folders are the player's own and the same from one update to the next."""
    with open(os.path.join(tree, "build.ninja"), encoding="utf-8") as f:
        text = f.read()
    block = re.search(r"^build [^\n]*register_functions\.cpp\.o(?:bj)?:[^\n]*\n((?:  [^\n]*\n)+)", text, re.M)
    if not block:
        return None
    words = [w.replace("\\", "/") for w in re.findall(r"^  (?:DEFINES|INCLUDES) = (.*)$", block.group(1), re.M) for w in w.split()]
    out = set()
    for word in words:
        if word.startswith(("-D", "/D")):
            out.add("define " + word[2:].split("=")[0])
        elif word.startswith(("-I", "/I")):
            place = re.search(r"/(third_party/|deps/|src$|ThirdParty/|_deps/|ee$).*", word)
            out.add("folder " + (re.sub(r"^_?deps/(\w+)-src", r"deps/\1", place.group(0)[1:]) if place else "other"))
    return sorted(out)


def main():
    args = [a for a in sys.argv[1:] if a != "--write"]
    tree = args[0] if args else os.path.join(tc.BUILD, "release")
    if sys.platform != "darwin":
        print("generated_command_check: NOT RUN: the list is a Mac build's (the other systems have other SA_HAVE_ and SSE2NEON_ words)")
        return 2
    now = shape(tree) if os.path.isfile(os.path.join(tree, "build.ninja")) else None
    if now is None:
        print("generated_command_check: NOT RUN: no configured game build in %s" % tree)
        return 2
    if "--write" in sys.argv:
        with open(KNOWN, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(now) + "\n")
    with open(KNOWN, encoding="utf-8") as f:
        known = f.read().split("\n")[:-1]
    for line in sorted(set(now) - set(known)):
        print("FAIL new in the converted code's command: %s (CMakeLists.txt _sa_own: give it to our own sources alone)" % line)
    for line in sorted(set(known) - set(now)):
        print("FAIL gone from the converted code's command: %s" % line)
    print("generated_command_check: " + ("ok (%d words)" % len(now) if now == known else "FAILED: the next update would compile all converted code again"))
    return 0 if now == known else 1


if __name__ == "__main__":
    sys.exit(main())

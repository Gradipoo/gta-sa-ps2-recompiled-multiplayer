#!/usr/bin/env python3
"""The hosts the project downloads from or talks to, in code and in docs/PRIVACY.md, must be the same list (about a second, no network).

    python3 tools/privacy_hosts_check.py

Reads the hosts out of the places that start a download: the launcher's list of fetches (launcher/model/offline_data.h), the
tool downloads (tools/deps.py, toolchain.py, android_env.py, ios.py, linux_packages.py, phonebuild/termux_fetch.py), the phone
build's package host (launcher/model/phone_build.h), the update's allowed hosts (src/util/update_apply.cpp), the achievements' server (src/game/sa_achievements_net.h) and the Gradle
repositories the Android build uses (android/settings.gradle: google(), mavenCentral(), gradlePluginPortal()). The list in
docs/PRIVACY.md (between <!-- hosts:begin --> and <!-- hosts:end -->) must name every one of them, and name nothing the code does
not. A link in a hint or a help text (git-scm.com, developer.android.com ...) is not a download: IGNORED says which.
Exits non-zero on a difference.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCES = ["launcher/model/offline_data.h", "launcher/model/phone_build.h", "tools/deps.py", "tools/toolchain.py", "tools/android_env.py",
           "tools/ios.py", "tools/linux_packages.py", "tools/phonebuild/termux_fetch.py", "tools/gen_offline_setup.py",
           "src/util/update_check.cpp", "src/util/update_apply.cpp", "src/game/sa_achievements_net.h", "src/net/meet_address.h",
           "launcher/model/mod_packs.h"]
# links shown to the player or tests' fake servers, never fetched by the code
IGNORED = {"git-scm.com", "developer.android.com", "developer.apple.com", "cmake.org", "python.org", "example.com", "evil.example",
           "localhost", "127.0.0.1", "www.w3.org"}
# what a Gradle repository call means (android/settings.gradle)
GRADLE_REPOS = {"google()": "dl.google.com", "mavenCentral()": "repo.maven.apache.org", "gradlePluginPortal()": "plugins.gradle.org"}


def code_hosts():
    found = {}

    def add(host, where):
        host = host.lower().rstrip(".")
        if host not in IGNORED:
            found.setdefault(host, where)

    for f in SOURCES:
        path = os.path.join(ROOT, f)
        if not os.path.isfile(path):
            continue
        text = open(path, encoding="utf-8", errors="replace").read()
        for m in re.finditer(r"https?://([A-Za-z0-9][A-Za-z0-9.-]*\.[A-Za-z]{2,})", text):
            add(m.group(1), f)
        for m in re.finditer(r'\bk\w*Host\s*=\s*"([a-z0-9-]+(?:\.[a-z0-9-]+)+)"', text):  # kApiHost = "retroachievements.org"
            add(m.group(1), f)
        if f.endswith("update_apply.cpp"):  # host == "x" tests and the suffix GitHub's forwards end in
            for m in re.finditer(r'"([a-z0-9-]+(?:\.[a-z0-9-]+)+)"', text):
                if m.group(1).endswith(".github.com") or m.group(1) == "github.com":
                    add(m.group(1), f)
            if '".githubusercontent.com"' in text:
                add("*.githubusercontent.com", f)
    gradle = os.path.join(ROOT, "android", "settings.gradle")
    if os.path.isfile(gradle):
        text = open(gradle).read()
        for call, host in GRADLE_REPOS.items():
            if call in text:
                add(host, "android/settings.gradle (" + call + ")")
    return found


def doc_hosts():
    text = open(os.path.join(ROOT, "docs", "PRIVACY.md"), encoding="utf-8").read()
    m = re.search(r"<!-- hosts:begin -->(.*?)<!-- hosts:end -->", text, re.S)
    if not m:
        return None
    return set(h.lower() for h in re.findall(r"^- `([^`]+)`", m.group(1), re.M))


def main():
    code, doc = code_hosts(), doc_hosts()
    if doc is None:
        print("FAIL  docs/PRIVACY.md has no <!-- hosts:begin --> ... <!-- hosts:end --> list")
        return 1
    bad = 0
    for host in sorted(set(code) - doc):
        print("FAIL  %s is fetched (%s) and not named in docs/PRIVACY.md" % (host, code[host]))
        bad += 1
    for host in sorted(doc - set(code)):
        print("FAIL  docs/PRIVACY.md names %s and no code fetches from it" % host)
        bad += 1
    print("privacy hosts: %s (%d in code, %d in docs/PRIVACY.md)" % ("%d difference(s)" % bad if bad else "all passed", len(code), len(doc)))
    return 1 if bad else 0


if __name__ == "__main__":
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter).parse_args()
    sys.exit(main())

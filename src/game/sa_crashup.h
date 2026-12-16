// [sa] Crash upload (docs/PRIVACY.md, docs/REPORTING.md): friends never send crash logs by hand. A crash writes its bundle
// (crashes/crash-<time>/, sa_diag) as before; at the next start a background thread turns each new bundle into a short,
// scrubbed JSON report (crashes/upload/<bundle>.json: build, system, time, what happened, the host stack, the netcode
// role and player count, the log's last 200 lines; no names, home folder, disc path, IP addresses or join codes) and
// POSTs it with a short timeout. A sent report is deleted; at most 3 wait. It never blocks the start, joining or play.
//
// Off: Expert > Reports > Send crash reports (diag.crash_upload=0 in sa.ini) or SA_CRASH_UPLOAD=0: nothing is queued or
// sent. Hidden test runs send only with SA_CRASH_UPLOAD_HIDDEN=1. SA_CRASH_UPLOAD_URL: where to (default: the project's
// endpoint, SA_CRASH_UPLOAD_DEFAULT_URL at configure). SA_CRASH_UPLOAD_KEY or crash_upload.key next to sa.ini: the
// endpoint's key when it wants one (never in the repository or the binary). macOS and desktop Linux (curl); Windows,
// Android and iOS: not yet (no crash bundle there yet either).
#pragma once

#include <string>
#include <vector>

namespace gtasa::crashup
{
    void registerSettings(); // Expert > Reports
    void start();            // diag::startRunLog's end: the background queue + upload (returns at once)

    // Pure parts (tests/crashup):
    // the extra scrubbing on top of sa_debug::scrub: IPv4 / IPv6 addresses -> <ip>, join codes -> <code>
    std::string scrubNet(const std::string &text);
    // the JSON report from a bundle's crash.txt and log.txt (already scrubbed), its folder name and its time (UTC, ISO)
    std::string reportJson(const std::string &bundle, const std::string &timeUtc, const std::string &crashTxt,
                           const std::string &logTxt, size_t logLines);
}

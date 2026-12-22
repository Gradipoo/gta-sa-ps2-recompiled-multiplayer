// [sa] BGFREEZE: macOS App Nap off while the game runs (platform_sdl3.cpp init).
// A window another window covers whole lets macOS nap the process: its timers are put off and its threads slowed, so
// the host loop (and the game's frames with it) and the co-op network thread ran in bursts. Online that froze this
// player for the others and sent everyone out of sync until the window was clicked again. A user-initiated,
// latency-critical activity for the process's lifetime keeps it at full speed; it still lets the display and the Mac
// sleep (AllowingIdleSystemSleep). SA_APP_NAP=1: macOS may nap the game again (the old behaviour).
#import <Foundation/Foundation.h>

#include "util/env.h"

#include <cstdio>

namespace platform
{
    void macKeepAwake()
    {
        static id<NSObject> activity = nil; // held for the process's lifetime
        if (activity || sa_env::is1("SA_APP_NAP"))
            return;
        activity = [[NSProcessInfo processInfo]
            beginActivityWithOptions:(NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical)
                              reason:@"Game running (online co-op keeps in step while the window is in the background)"];
        std::fprintf(stderr, "[platform] macOS App Nap %s\n", activity ? "off while the game runs" : "could not be turned off");
    }
}

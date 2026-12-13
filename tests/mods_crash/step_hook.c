// Stops a program at its N-th change of the files below one folder, for tools/mods_crash_check.py: loaded into the native mods
// command line (tests/mods_native) with DYLD_INSERT_LIBRARIES (macOS) or LD_PRELOAD (Linux).
//   STEP_UNDER=DIR   only paths that hold this text count        STEP_AT=N   the step (1 = the first)
//   STEP_HOW=kill    the process ends before the step            STEP_HOW=fail   the step fails once with "permission denied"
//   STEP_MARK=FILE   made when the step was reached (no file: the program has fewer steps)
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_count = 0;
static int g_busy = 0;

// 1: this step must fail
static int stop_here(const char *path)
{
    const char *under = getenv("STEP_UNDER"), *at = getenv("STEP_AT"), *how = getenv("STEP_HOW"), *mark = getenv("STEP_MARK");
    if (g_busy || !under || !at || !how || !path || !strstr(path, under) || ++g_count != atoi(at))
        return 0;
    g_busy = 1;
    if (mark)
        close(open(mark, O_CREAT | O_WRONLY, 0600));
    g_busy = 0;
    if (strcmp(how, "kill") == 0)
        _exit(9);
    errno = EACCES;
    return 1;
}

#ifdef __APPLE__
#define HOOK(name) hook_##name
#define REAL(name) name
#define INTERPOSE(name)                                                                                       \
    __attribute__((used, section("__DATA,__interpose"))) static struct { const void *a, *b; } ip_##name = {   \
        (const void *)(unsigned long)&hook_##name, (const void *)(unsigned long)&name}
#else
#define HOOK(name) name
#define REAL(name) ((__typeof__(&name))dlsym(RTLD_NEXT, #name))
#define INTERPOSE(name) extern int no_interpose_##name
#endif

int HOOK(rename)(const char *a, const char *b) { return stop_here(a) ? -1 : REAL(rename)(a, b); }
INTERPOSE(rename);
int HOOK(remove)(const char *a) { return stop_here(a) ? -1 : REAL(remove)(a); }
INTERPOSE(remove);
int HOOK(unlink)(const char *a) { return stop_here(a) ? -1 : REAL(unlink)(a); }
INTERPOSE(unlink);
int HOOK(rmdir)(const char *a) { return stop_here(a) ? -1 : REAL(rmdir)(a); }
INTERPOSE(rmdir);
int HOOK(mkdir)(const char *a, mode_t m) { return stop_here(a) ? -1 : REAL(mkdir)(a, m); }
INTERPOSE(mkdir);
// remove_all works with names relative to an open folder: every one of them is a step
int HOOK(unlinkat)(int fd, const char *a, int f) { return stop_here(getenv("STEP_UNDER")) ? -1 : REAL(unlinkat)(fd, a, f); }
INTERPOSE(unlinkat);
FILE *HOOK(fopen)(const char *a, const char *m) { return m && (m[0] == 'w' || m[0] == 'a') && stop_here(a) ? NULL : REAL(fopen)(a, m); }
INTERPOSE(fopen);

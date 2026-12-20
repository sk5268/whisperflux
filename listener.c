// flowlite listener: the only part that stays resident. Watches Fn and forwards presses to
// flowlite-worker, which does everything else and is started on demand.
// Plain C on purpose: loading Foundation/AudioToolbox here would cost several MB for good.
#include <ApplicationServices/ApplicationServices.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

// Must match FnEvent in flowlite.swift.
typedef struct { uint64_t ns; uint64_t down; } FnEvent;

static char workerPath[PATH_MAX];
static CFMachPortRef tapRef;
static bool fnIsDown;
static int sock = -1;
static dispatch_source_t src;
static uint64_t sent;  // events sent to the current worker

static pid_t spawnWorker(char *const argv[], int fd) {
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    if (fd >= 0) posix_spawn_file_actions_adddup2(&fa, fd, 0);
    else posix_spawn_file_actions_addinherit_np(&fa, 0);
    posix_spawn_file_actions_addinherit_np(&fa, 1);
    posix_spawn_file_actions_addinherit_np(&fa, 2);
    posix_spawnattr_t at;
    posix_spawnattr_init(&at);
    sigset_t def;
    sigemptyset(&def);
    sigaddset(&def, SIGCHLD);  // ignored here; the worker must start with the default
    posix_spawnattr_setsigdefault(&at, &def);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSIGDEF);
    pid_t pid = -1;
    int e = posix_spawn(&pid, workerPath, &fa, &at, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    if (e) { printf("cannot start worker: %s\n", strerror(e)); return -1; }
    return pid;
}

// Closing our end is what tells the worker to exit.
static void dropWorker(void) {
    if (sock < 0) return;
    int fd = sock;
    sock = -1;
    dispatch_source_set_cancel_handler(src, ^{ close(fd); });
    dispatch_source_cancel(src);
    dispatch_release(src);
    src = NULL;
}

static void onWorkerData(void *ctx) {
    // The worker sends the number of events it has seen when it has been idle long enough.
    // If we have sent more since, a press is in flight: keep the worker.
    uint64_t seen;
    ssize_t n = recv(sock, &seen, sizeof seen, 0);
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (n != sizeof seen || seen == sent) dropWorker();
}

static bool startWorker(void) {
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv)) return false;
    char *argv[] = { workerPath, "--worker", NULL };
    pid_t pid = spawnWorker(argv, sv[1]);
    close(sv[1]);
    if (pid < 0) { close(sv[0]); return false; }
    fcntl(sv[0], F_SETFL, O_NONBLOCK);
    int on = 1;
    setsockopt(sv[0], SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
    sock = sv[0];
    sent = 0;
    src = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, (uintptr_t)sock, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler_f(src, onWorkerData);
    dispatch_resume(src);
    return true;
}

static bool sendEvent(const FnEvent *e) {
    if (send(sock, e, sizeof *e, 0) != sizeof *e) { dropWorker(); return false; }
    sent++;
    return true;
}

static void onFn(bool down) {
    FnEvent e = { clock_gettime_nsec_np(CLOCK_UPTIME_RAW), down };
    if (sock >= 0 && sendEvent(&e)) return;
    // No worker, or it died. Only a press is worth starting one for.
    if (down && startWorker()) sendEvent(&e);
}

static CGEventRef onTap(CGEventTapProxy p, CGEventType type, CGEventRef ev, void *ctx) {
    if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) {
        if (tapRef) CGEventTapEnable(tapRef, true);
    } else {
        bool d = (CGEventGetFlags(ev) & kCGEventFlagMaskSecondaryFn) != 0;
        if (d != fnIsDown) { fnIsDown = d; onFn(d); }
    }
    return ev;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    char exe[PATH_MAX], real[PATH_MAX];
    uint32_t len = sizeof exe;
    if (_NSGetExecutablePath(exe, &len) || !realpath(exe, real) ||
        snprintf(workerPath, sizeof workerPath, "%s-worker", real) >= (int)sizeof workerPath) return 1;

    // CLI modes (--transcribe, --type) belong to the worker.
    if (argc > 1 && (!strcmp(argv[1], "--transcribe") || !strcmp(argv[1], "--type"))) {
        argv[0] = workerPath;
        execv(workerPath, argv);
        perror(workerPath);
        return 1;
    }

    // Fail at launch, not on the first press, if the worker or the API key is missing.
    // This also asks for permissions there: those checks would cost about 0.7 MB for good here.
    char *check[] = { workerPath, "--check", NULL };
    int st = 0;
    pid_t pid = spawnWorker(check, -1);
    if (pid < 0 || waitpid(pid, &st, 0) != pid || st != 0) return 1;
    signal(SIGCHLD, SIG_IGN);  // auto-reap workers

    tapRef = CGEventTapCreate(kCGSessionEventTap, kCGHeadInsertEventTap, kCGEventTapOptionListenOnly,
                              CGEventMaskBit(kCGEventFlagsChanged), onTap, NULL);
    if (!tapRef) {
        printf("Cannot create event tap. Grant Input Monitoring + Accessibility to FlowLite.app and relaunch.\n");
        return 1;
    }
    CFRunLoopSourceRef rs = CFMachPortCreateRunLoopSource(NULL, tapRef, 0);
    CFRunLoopAddSource(CFRunLoopGetMain(), rs, kCFRunLoopCommonModes);
    CFRelease(rs);
    CGEventTapEnable(tapRef, true);
    printf("flowlite ready\n");
    CFRunLoopRun();
}

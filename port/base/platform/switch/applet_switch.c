#include "host.h"
#include "memory_switch.h"

#include <stdio.h>
#include <switch.h>

enum { STACK = 64 << 10, LOOK_NS = 1000000, STOPPED_NS = 100000000, WATCHED_NS = 2000000000 };

static uint32_t stops, movies, held;
static uint64_t left_at, seen_at;
static bool away, unstopped, resumed;
static Mutex mode_lock;

static void tell(const char *what) {
    char text[96];
    host_log(text, (size_t)snprintf(text, sizeof text, "console: %s\n", what));
}

static void focus_changed(void) {
    bool left = !host_focused();
    left_at = seen_at = left ? host_now() : 0;
    resumed = false;
    tell(left ? "the game is not in front" : "the game is in front");
}

static void changed(AppletHookType what, void *unused) {
    if (what == AppletHookType_OnOperationMode) tell(host_docked() ? "put into the dock" : "taken from the dock");
    if (what == AppletHookType_OnFocusState) focus_changed();
    if (what == AppletHookType_OnResume) resumed = true, __atomic_fetch_add(&stops, 1, __ATOMIC_RELEASE), tell("the game goes on after the HOME menu or sleep");
}

static void left_watch(void) {
    uint64_t now = host_now();
    bool stopped = now - seen_at >= STOPPED_NS;
    if (!stopped && now - left_at < WATCHED_NS) {
        seen_at = now;
        return;
    }
    char text[96];
    host_log(text, (size_t)snprintf(text, sizeof text, "console: the game ran %llu ms more without the screen%s\n", (unsigned long long)(seen_at - left_at) / 1000000, stopped ? "" : " and was not stopped"));
    left_at = 0;
}

static void ask(const char *what, Result result) {
    char text[96];
    if (R_FAILED(result)) host_log(text, (size_t)snprintf(text, sizeof text, "console: %s was refused, %#x\n", what, result));
}

static void mode_ask(void) {
    bool wanted = movies && !away;
    if (wanted == unstopped) return;
    unstopped = wanted;
    ask("being stopped later for a movie", appletSetFocusHandlingMode(wanted ? AppletFocusHandlingMode_NoSuspend : AppletFocusHandlingMode_SuspendHomeSleepNotify));
}

static void away_set(bool gone) {
    mutexLock(&mode_lock);
    away = gone;
    mode_ask();
    mutexUnlock(&mode_lock);
}

void switch_movie_counted(bool opened) {
    mutexLock(&mode_lock);
    movies += opened ? 1 : -1;
    mode_ask();
    mutexUnlock(&mode_lock);
}

void switch_movies_wait(void) {
    while (__atomic_load_n(&held, __ATOMIC_ACQUIRE)) host_wait(&held, 1, HOST_FOREVER);
}

static void movies_stand(void) {
    uint64_t told = host_now();
    __atomic_store_n(&held, 1, __ATOMIC_RELEASE);
    bool stood = switch_movies_hold();
    seen_at = host_now();
    char text[96];
    host_log(text, (size_t)snprintf(text, sizeof text, "console: the movie %s after %llu ms, the game may be stopped\n", stood ? "stands" : "does not stand", (unsigned long long)(seen_at - told) / 1000000));
    switch_journal_write();
    seen_at = host_now();
}

static void movies_go_on(void) {
    if (!held) return;
    switch_movies_go();
    __atomic_store_n(&held, 0, __ATOMIC_RELEASE);
    host_wake(&held, true);
    tell("the movie goes on");
}

static void place_look(void) {
    bool gone = appletGetFocusState() == AppletFocusState_Background && !resumed;
    if (gone == away) return;
    if (gone && __atomic_load_n(&movies, __ATOMIC_ACQUIRE)) movies_stand();
    away_set(gone);
    if (!gone) movies_go_on();
}

static void listen(void *unused) {
    for (;;) {
        bool came = R_SUCCEEDED(eventWait(appletGetMessageEvent(), left_at ? LOOK_NS : UINT64_MAX));
        if (left_at) left_watch();
        else if (!came) break;
        if (!came) continue;
        appletMainLoop();
        place_look();
    }
    tell("its messages do not come any more");
}

void switch_applet_start(void) {
    static AppletHookCookie hook;
    appletHook(&hook, changed, NULL);
    ask("telling who is in front", appletSetFocusHandlingMode(AppletFocusHandlingMode_SuspendHomeSleepNotify));
    ask("telling that the game goes on", appletSetRestartMessageEnabled(true));
    host_thread_start(listen, NULL, STACK, "console", HOST_PRIORITY_GPU, HOST_ANY_CORE);
}

bool host_docked(void) { return appletGetOperationMode() == AppletOperationMode_Console; }
bool host_focused(void) { return appletGetFocusState() == AppletFocusState_InFocus; }
uint32_t host_stops(void) { return __atomic_load_n(&stops, __ATOMIC_ACQUIRE); }

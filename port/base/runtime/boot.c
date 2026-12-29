#include "heard.h"
#include "ready.h"
#include "stacks.h"

#include <stdio.h>
#include <string.h>

#include "image_start.h"
#include "late.h"
#include "measure.h"
#include "regions.h"
#include "tables.h"

#if HOST_MAC
#define IMAGE_FILE "generated/image.bin"
#else
#define IMAGE_FILE "romfs:/image.bin"
#endif

enum { ARGUMENTS = 16, THREADS_SHOWN = 96 };

extern u8 guest_image[];
void gpu_print(void);
void gpu_stuck(void);
u64 video_flips(void);
void settings_print(void);
static u64 begun;

void say(const char *format, ...) {
    char text[2048];
    u64 now = host_now() - begun;
    int length = snprintf(text, sizeof text, "[%4llu.%03llu] ", now / 1000000000, now / 1000000 % 1000);
    va_list list;
    va_start(list, format);
    length += vsnprintf(text + length, sizeof text - (size_t)length - 1, format, list);
    va_end(list);
    size_t size = (size_t)length < sizeof text - 1 ? (size_t)length : sizeof text - 2;
    text[size++] = '\n';
    host_log(text, size);
}

void say_once(bool *said, const char *format, ...) {
    if (__atomic_exchange_n(said, true, __ATOMIC_RELAXED)) return;
    char text[1024];
    va_list list;
    va_start(list, format);
    vsnprintf(text, sizeof text, format, list);
    va_end(list);
    say("%s", text);
}

static void print_frames(u64 pc, u64 link, u64 frame) {
    const char *name;
    u64 offset = host_symbol(pc, &name);
    say("  %s+%#llx", name, offset);
    offset = host_symbol(link, &name);
    say("  %s+%#llx (link)", name, offset);
    for (int k = 0; k < 24 && frame && !(frame & 15); ++k) {
        u64 next = ((u64 *)frame)[0], back = ((u64 *)frame)[1];
        if (!back || next <= frame) break;
        offset = host_symbol(back, &name);
        say("  %s+%#llx", name, offset);
        frame = next;
    }
}

void place_print(const char *title, const HostPlace *place) {
    char text[2048];
    int used = 0;
    for (u32 n = 0; n < place->count; ++n) {
        const char *name;
        u64 offset = host_symbol(place->at[n], &name);
        used += snprintf(text + used, sizeof text - (size_t)used, "%s%.60s+%#llx", n ? " < " : "", name, offset);
    }
    say("  %s%s: %s", title, place->name, text);
}

static void threads_where(void) {
    static HostPlace places[THREADS_SHOWN];
    u32 count = host_threads_where(places, THREADS_SHOWN);
    for (u32 k = 0; k < count; ++k) place_print("", &places[k]);
}

static void report(u64 pc, u64 address, const u64 *registers) {
    GuestThread *thread = thread_current();
    say("CRASH: signal %llu at address %#llx in thread %s", registers[32], address, thread ? thread->name : "?");
    for (int k = 0; k < 28; k += 4) say("  x%-2d %016llx %016llx %016llx %016llx", k, registers[k], registers[k + 1], registers[k + 2], registers[k + 3]);
    if (address >= (u64)guest_image && address < (u64)guest_image + GUEST_IMAGE_SIZE) say("  address is image+%#llx", address - (u64)guest_image);
    print_frames(pc, registers[30], registers[29]);
    for (int k = 0; k < 29; ++k) {
        u64 at = registers[k] & ~31ull;
        if (at < 1 << 20 || !host_readable(at) || !host_readable(at + 95)) continue;
        const u64 *words = (const u64 *)at;
        say("  x%d %#llx: %016llx %016llx %016llx %016llx | %016llx %016llx %016llx %016llx | %016llx %016llx %016llx %016llx", k, registers[k], words[0], words[1], words[2], words[3], words[4], words[5], words[6], words[7],
            words[8], words[9], words[10], words[11]);
    }
}

_Noreturn void stop(const char *format, ...) {
    char text[1024];
    va_list list;
    va_start(list, format);
    vsnprintf(text, sizeof text, format, list);
    va_end(list);
    say("STOP: %s", text);
    print_frames((u64)__builtin_return_address(0), (u64)__builtin_return_address(0), (u64)__builtin_frame_address(0));
    memory_print();
    threads_print();
    threads_where();
    game_report();
    host_abort();
}

Ret guest_stub(const char *name, u64 a, u64 b, u64 c, u64 d) {
    static const char *seen[1024];
    static u32 count, guard;
    lock_take(&guard);
    bool known = false;
    for (u32 k = 0; k < count && !known; ++k) known = seen[k] == name;
    if (!known && count < 1024) seen[count++] = name;
    lock_give(&guard);
    if (!known) say("NOT WRITTEN: %s(%#llx, %#llx, %#llx, %#llx) returns 0", name, a, b, c, d);
    return (Ret){0};
}

static void load_image(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file || fread(guest_image + GUEST_IMAGE_START, 1, GUEST_IMAGE_BYTES, file) != GUEST_IMAGE_BYTES) stop("cannot read %s", path);
    fclose(file);
    for (u32 k = 0; k < guest_data_count; ++k) *(u64p *)(guest_image + guest_data[k].at) = (u64)guest_image + guest_data[k].value;
    for (u32 k = 0; k < guest_code_count; ++k) *(u64p *)(guest_image + guest_code[k].at) = (u64)guest_code[k].function;
    for (u32 k = 0; k < guest_import_count; ++k) *(u64p *)(guest_image + guest_imports[k].at) = (u64)guest_imports[k].value;
    say("image: %u MB, %u code pointers, %u imports", GUEST_IMAGE_SIZE >> 20, guest_code_count, guest_import_count);
}

static void on_exit_of_game(void) { say("exit handler called"); }

static void run_game(void *unused) {
    thread_adopt("main", option(SET_MAIN_STACK_KB) << 10);
    static struct {
        i32 count, pad;
        const char *arguments[ARGUMENTS + 1];
    } parameters = {1, 0, {"eboot.bin"}};
    const char *text = option_text(SET_ARGUMENTS);
    for (char *word = text ? strtok(strdup(text), " ") : NULL; word; word = strtok(NULL, " ")) {
        if (parameters.count == ARGUMENTS) stop("the command line of the game is longer than %d words", ARGUMENTS);
        parameters.arguments[parameters.count++] = word;
    }
    guest_call(guest_entry, (u64)&parameters, (u64)on_exit_of_game, 0, 0);
    stop("the entry point returned");
}

static void flips_watch(void) {
    static u64 before;
    static bool told;
    u64 flips = video_flips();
    bool still = flips && flips == before;
    say("flips: %llu", flips);
    if (still) gpu_stuck();
    if (still && !told) threads_where();
    told = still;
    before = flips;
}

static void clocks_print(void) {
    static HostClocks before;
    HostClocks now;
    if (!host_clocks(&now) || !memcmp(&now, &before, sizeof now)) return;
    before = now;
    say("clocks: processor %u MHz, video %u MHz, memory %u MHz", now.processor, now.video, now.memory);
}

static void *heartbeat(u64 seconds) {
    for (;;) {
        host_sleep(seconds * 1000000000ull);
        memory_print();
        stacks_print();
        gpu_print();
        clocks_print();
        heard_print();
        ready_print();
        late_waits_print();
        flips_watch();
    }
}

int main(int count, char **arguments) {
    host_start();
    begun = host_now();
    host_install_crash_report(report);
    settings_print();
    measure_start();
    const char *image = count > 1 ? arguments[1] : IMAGE_FILE;
    clock_start();
    memory_start();
    files_start();
    load_image(image);
    game_patch(guest_image);
    video_start();
    input_start();
    graphics_start();
    if (!host_thread_start(run_game, NULL, 4 << 20, "main", HOST_PRIORITY_WORKER, 1)) stop("cannot start the main thread");
    heartbeat(option(SET_HEARTBEAT_SECONDS));
    return 0;
}

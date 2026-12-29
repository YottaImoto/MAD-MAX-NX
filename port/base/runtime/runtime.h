#pragma once

#include <stdarg.h>
#include <stddef.h>

#include "guest.h"
#include "host.h"
#include "settings.h"

#define FREE_AREAS (1ull << 30)

#define IMPORT(name) imp_##name
#define SCE_ERROR(number) ((i32)(0x80020000u | (number)))

enum {
    GUEST_EPERM = 1, GUEST_ENOENT = 2, GUEST_ESRCH = 3, GUEST_EINTR = 4, GUEST_EIO = 5, GUEST_EBADF = 9, GUEST_EDEADLK = 11,
    GUEST_ENOMEM = 12, GUEST_EACCES = 13, GUEST_EFAULT = 14, GUEST_EBUSY = 16, GUEST_EEXIST = 17, GUEST_ENOTDIR = 20,
    GUEST_EISDIR = 21, GUEST_EINVAL = 22, GUEST_EMFILE = 24, GUEST_ENOSPC = 28, GUEST_EAGAIN = 35, GUEST_ENETDOWN = 50,
    GUEST_ETIMEDOUT = 60, GUEST_ENOTEMPTY = 66,
};

typedef struct GuestThread {
    Thread main;
    u8 *tls;
    u8 *stack;
    u64 stack_size;
    struct Host *fibers;
    GuestFn *entry;
    u64 argument, result;
    u32 id, finished, detached, priority;
    u64 affinity;
    i32 error;
    u32 to_wake;
    bool suspending;
    u8 drawing;
    u32 layer;
    void *pass;
    char name[32];
    u64 pthread_keys[256];
    u64 jmp_env[8];
    u64 jmp_bufs[8][32];
    u32 jmp_next;
    struct Stack *own;
    struct GuestThread *next;
} GuestThread;

typedef struct {
    u64 id;
    i16 filter;
    u16 flags;
    u32 fflags;
    i64 data;
    u64 user;
} GuestEvent;

typedef struct Queue Queue;

enum { FILTER_USER = -11, FILTER_VIDEO = -13, FILTER_GRAPHICS = -14 };

void say(const char *format, ...) __attribute__((format(printf, 1, 2)));
void say_once(bool *said, const char *format, ...) __attribute__((format(printf, 2, 3)));
_Noreturn void stop(const char *format, ...) __attribute__((format(printf, 1, 2)));
void place_print(const char *title, const HostPlace *place);

GuestThread *thread_current(void);
GuestThread *thread_adopt(const char *name, u64 stack);
Ret guest_call(GuestFn *function, u64 a, u64 b, u64 c, u64 d);
Ret guest_call_at(u64 rsp, Thread *context, GuestFn *function, u64 a, u64 b, u64 c, u64 d);
void threads_print(void);

void lock_take(u32 *word);
void guest_work(bool one);
void guest_stay_awake(bool on);
void lock_give(u32 *word);

Queue *queue_create(const char *name);
void queue_add(Queue *queue, u64 id, i16 filter, u64 user);
void queue_remove(Queue *queue, u64 id, i16 filter);
void queue_trigger(Queue *queue, u64 id, i16 filter, i64 data, const u64 *user);

i32 system_language(void);
bool buttons_by_letter(void);
bool input_turned(float *left, float *up);
void game_patch(u8 *image);
const u8 *game_image(void);
void game_report(void);
void game_memory_print(void);
u32 game_layers(u64 address, u32 pitch);
void memory_start(void);
void files_start(void);
void clock_start(void);
void video_start(void);
void input_start(void);
void input_event(const char *name);
void input_part(const char *name);
u64 video_flips(void);
void graphics_start(void);
void saves_start(void);
u64 saves_sum(void);
bool save_path(const char *path, char *out, size_t size);
bool save_changes(const char *path);
bool guest_path(const char *path, char *out, size_t size);
size_t text_format(char *out, size_t size, const char *format, u64 list);
i32 *guest_error(void);
void memory_print(void);
void memory_written(u64 at);
void movie_pictures_forget(void);
void movie_picture_begins(const u8 *luma);
void movie_picture_ends(const u8 *luma, const u8 *chroma, u32 pitch, u32 width, u32 height, u64 number);
bool movie_still(u64 picture);

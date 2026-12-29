#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { SWITCH_CHUNK = 2 << 20 };

typedef struct {
    uint64_t base, size;
} SwitchSpace;

void switch_applet_start(void);
uint64_t switch_pad_pressed(void);
void switch_movie_counted(bool opened);
bool switch_movies_hold(void);
void switch_movies_go(void);
void switch_movies_wait(void);
uint64_t switch_journal_size(void);
void switch_journal_start(void);
void switch_journal_background(void);
void switch_journal_write(void);
void switch_journal_finish(void);
void switch_memory_start(void);
void switch_memory_thread(void);
SwitchSpace switch_game_space(void);
bool switch_memory_commit(uint64_t at);
bool switch_memory_committed(uint64_t at);
uint32_t switch_memory_changes(void);
bool switch_memory_spare(uint64_t size);
void *switch_memory_place(uint64_t size, bool grow);
uint64_t switch_memory_borrow(uint64_t size);
void switch_memory_borrowed(uint64_t from, uint64_t size);
void switch_code_move(void);
const char *switch_shader_file(void);
const char *switch_library_file(void);
const char *switch_frames_folder(void);
const char *switch_trace_file(void);
const char *switch_record_file(bool before);
void switch_monitor_frame(uint32_t width, uint32_t height);
void switch_profile_finish(void);

typedef struct {
    uint32_t handle;
    char name[32];
} SwitchThread;

uint32_t switch_threads(SwitchThread *out, uint32_t room);
void switch_profile_start(uint32_t seconds);
void switch_memory_describe(char *out, size_t size);

#ifdef __cplusplus
}
#endif

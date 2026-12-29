#pragma once

#include <libavutil/buffer.h>
#include <libavutil/frame.h>

typedef struct MovieUnit {
    AVBufferRef *device;
    struct MovieUnit *next;
} MovieUnit;

int movie_unit_open(MovieUnit *unit);
void movie_unit_close(MovieUnit *unit);
int movie_unit_copy(AVFrame *to, const AVFrame *from);
void movie_unit_enter(void);
void movie_unit_leave(void);

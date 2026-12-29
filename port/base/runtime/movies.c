#include "runtime.h"

#include "avc.h"
#include "host_video.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { FAILED = 0x80C10000, SMALL_BUFFER = 0x80C1000B, WRITES = 251, PICTURES = 64, USUAL_OVER = 600 };

typedef struct {
    u64 size;
    u32 codec, profile, level;
    i32 width, height, held;
    u64 flags;
} MovieConfig;

typedef struct {
    u64 size, cpu_size, cpu, shared_size, shared, frame_size;
    u32 frame_align;
} MovieNeeds;

typedef struct {
    HostVideo *video;
    AvcOrder order;
} Movie;

typedef struct {
    u64 size;
    Movie *movie;
    u64 version;
} MovieHandle;

typedef struct {
    u64 size;
    u8 *data;
    u64 room;
} MovieBuffer;

typedef struct {
    u64 size;
    u32 valid, codec, width, pitch, height, broken;
    u64 time, tag;
    u32 ticks, scale;
    u8 fixed, aspect;
    u16 aspect_width, aspect_height;
    u8 colours, transfer, matrix, full_range;
    u32 crop_left, crop_right, crop_top, crop_bottom;
    u8 spare[28];
} MoviePicture;

typedef struct {
    u64 size;
    const u8 *data;
    u64 length, time, decode_time, tag;
} MovieInput;

typedef struct {
    MovieBuffer *buffer;
    MoviePicture *out;
    bool small;
} Request;

static struct {
    u64 at;
    u32 count;
} writes[WRITES];
static struct {
    u64 number;
    float size, usual;
} pictures[PICTURES];

_Static_assert(sizeof(MovieConfig) == 40 && sizeof(MovieNeeds) == 56 && sizeof(MoviePicture) == 112 && sizeof(MovieInput) == 48, "movie layouts");

void memory_written(u64 at) {
    static u32 count;
    u32 slot = (u32)((at >> 12) % WRITES);
    __atomic_store_n(&writes[slot].at, at, __ATOMIC_RELAXED);
    __atomic_store_n(&writes[slot].count, ++count, __ATOMIC_RELEASE);
}
u32 memory_writes(u64 at) {
    u32 slot = (u32)((at >> 12) % WRITES), count = __atomic_load_n(&writes[slot].count, __ATOMIC_ACQUIRE);
    return __atomic_load_n(&writes[slot].at, __ATOMIC_RELAXED) == at ? count : 0;
}

static void picture_seen(u64 number, u64 size) {
    static float usual;
    usual = number ? usual + ((float)size - usual) / USUAL_OVER : (float)size;
    pictures[number % PICTURES].size = (float)size;
    pictures[number % PICTURES].usual = usual;
    __atomic_store_n(&pictures[number % PICTURES].number, number, __ATOMIC_RELEASE);
}

static float picture_size(u64 number) { return __atomic_load_n(&pictures[number % PICTURES].number, __ATOMIC_ACQUIRE) == number ? pictures[number % PICTURES].size : INFINITY; }
bool movie_still(u64 picture) { return picture_size(picture + 1) + picture_size(picture + 2) < 1.4f * pictures[picture % PICTURES].usual; }

static u32 above(u32 value, u32 step) { return (value + step - 1) & ~(step - 1); }

i32 IMPORT(sceVideodecQueryResourceInfo)(const MovieConfig *config, MovieNeeds *out) {
    u32 width = config->width > 0 ? (u32)config->width : 1920, height = config->height > 0 ? (u32)config->height : 1080, held = config->held > 0 ? (u32)config->held : 8;
    u64 frame = (u64)above(width, 256) * above(height, 16) * 3 / 2 + 0x4000;
    out->cpu = out->shared = 0;
    out->cpu_size = 1 << 20;
    out->shared_size = 1 << 20;
    out->frame_size = frame;
    out->frame_align = 256;
    say("movie decoder for %ux%u, %u frames held", width, height, held);
    return 0;
}
i32 IMPORT(sceVideodecCreateDecoder)(const MovieConfig *config, const MovieNeeds *needs, MovieHandle *out) {
    Movie *movie = calloc(1, sizeof *movie);
    input_event("movie");
    movie->video = host_video_open(config->width > 0 ? (u32)config->width : 1920, config->height > 0 ? (u32)config->height : 1080);
    *out = (MovieHandle){sizeof *out, movie, 1};
    return 0;
}
i32 IMPORT(sceVideodecDeleteDecoder)(MovieHandle *handle) {
    host_video_close(handle->movie->video);
    movie_pictures_forget();
    free(handle->movie);
    handle->movie = NULL;
    return 0;
}
i32 IMPORT(sceVideodecReset)(MovieHandle *handle) { return host_video_reset(handle->movie->video), 0; }

static void deliver(const HostPicture *picture, void *context) {
    Request *request = context;
    u32 pitch = above(picture->width, 64), rows = above(picture->height, 16);
    request->small = (u64)pitch * rows * 3 / 2 > request->buffer->room;
    if (request->small) return;
    u8 *luma = request->buffer->data, *chroma = luma + (u64)pitch * rows;
    movie_picture_begins(luma);
    for (u32 y = 0; y < rows; ++y) memcpy(luma + (u64)y * pitch, picture->luma + (y < picture->height ? y : picture->height - 1) * picture->luma_pitch, picture->width);
    for (u32 y = 0; y < rows / 2; ++y)
        memcpy(chroma + (u64)y * pitch, picture->chroma + (y < picture->height / 2 ? y : picture->height / 2 - 1) * picture->chroma_pitch, picture->width);
    memory_written((u64)luma);
    memory_written((u64)chroma);
    movie_picture_ends(luma, chroma, pitch, picture->width, picture->height, picture->tag);
    MoviePicture *out = request->out;
    memset(&out->valid, 0, sizeof *out - sizeof out->size);
    out->valid = 1;
    out->width = above(picture->width, 16);
    out->pitch = pitch;
    out->height = rows;
    out->time = ~0ull;
    out->tag = picture->tag;
    out->colours = out->transfer = out->matrix = 1;
    out->crop_right = pitch - picture->width;
    out->crop_bottom = rows - picture->height;
}

static i32 receive(MovieHandle *handle, bool rest, MovieBuffer *buffer, MoviePicture *out) {
    Request request = {buffer, out, false};
    out->valid = 0;
    host_video_pull(handle->movie->video, rest, deliver, &request);
    return request.small ? (i32)SMALL_BUFFER : 0;
}

i32 IMPORT(sceVideodecDecode)(MovieHandle *handle, const MovieInput *input, MovieBuffer *buffer, MoviePicture *out) {
    picture_seen(input->tag, input->length);
    u64 order = avc_order(&handle->movie->order, input->data, input->length);
    if (!host_video_push(handle->movie->video, input->data, input->length, order, input->tag)) return (i32)FAILED;
    return receive(handle, false, buffer, out);
}
i32 IMPORT(sceVideodecFlush)(MovieHandle *handle, MovieBuffer *buffer, MoviePicture *out) { return receive(handle, true, buffer, out); }

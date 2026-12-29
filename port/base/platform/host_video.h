#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct HostVideo HostVideo;

typedef struct {
    uint32_t width, height;
    const uint8_t *luma, *chroma;
    size_t luma_pitch, chroma_pitch;
    uint64_t time, tag;
} HostPicture;

HostVideo *host_video_open(uint32_t width, uint32_t height);
void host_video_close(HostVideo *video);
void host_video_reset(HostVideo *video);
bool host_video_push(HostVideo *video, const uint8_t *data, size_t size, uint64_t time, uint64_t tag);
bool host_video_pull(HostVideo *video, bool rest, void (*take)(const HostPicture *picture, void *context), void *context);

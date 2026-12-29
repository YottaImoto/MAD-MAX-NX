#include "host_video.h"

#include <VideoToolbox/VideoToolbox.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

enum { WAITING = 32, REORDER = 4 };

typedef struct {
    CVImageBufferRef image;
    uint64_t time, tag;
} Frame;

struct HostVideo {
    VTDecompressionSessionRef session;
    CMVideoFormatDescriptionRef format;
    uint8_t *sets[2];
    size_t sizes[2];
    Frame frames[WAITING];
    uint32_t count;
    pthread_mutex_t guard;
};

typedef struct {
    uint64_t time, tag;
} Stamp;

static void decoded(void *context, void *source, OSStatus status, VTDecodeInfoFlags flags, CVImageBufferRef image, CMTime shown, CMTime length) {
    HostVideo *video = context;
    Stamp *stamp = source;
    pthread_mutex_lock(&video->guard);
    if (!status && image && video->count < WAITING) {
        uint32_t at = video->count++;
        for (; at && video->frames[at - 1].time > stamp->time; --at) video->frames[at] = video->frames[at - 1];
        video->frames[at] = (Frame){CVPixelBufferRetain(image), stamp->time, stamp->tag};
    }
    pthread_mutex_unlock(&video->guard);
    free(stamp);
}

static void session_end(HostVideo *video) {
    if (video->session) {
        VTDecompressionSessionWaitForAsynchronousFrames(video->session);
        VTDecompressionSessionInvalidate(video->session);
        CFRelease(video->session);
    }
    if (video->format) CFRelease(video->format);
    video->session = NULL;
    video->format = NULL;
}

static bool session_start(HostVideo *video) {
    session_end(video);
    const uint8_t *const sets[2] = {video->sets[0], video->sets[1]};
    if (CMVideoFormatDescriptionCreateFromH264ParameterSets(NULL, 2, sets, video->sizes, 4, &video->format)) return false;
    int32_t kind = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
    CFNumberRef number = CFNumberCreate(NULL, kCFNumberSInt32Type, &kind);
    CFDictionaryRef wanted = CFDictionaryCreate(NULL, (const void *[]){kCVPixelBufferPixelFormatTypeKey}, (const void *[]){number}, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    VTDecompressionOutputCallbackRecord callback = {decoded, video};
    OSStatus status = VTDecompressionSessionCreate(NULL, video->format, NULL, wanted, &callback, &video->session);
    CFRelease(wanted);
    CFRelease(number);
    return !status;
}

HostVideo *host_video_open(uint32_t width, uint32_t height) {
    (void)width;
    (void)height;
    HostVideo *video = calloc(1, sizeof *video);
    pthread_mutex_init(&video->guard, NULL);
    return video;
}

void host_video_reset(HostVideo *video) {
    if (video->session) VTDecompressionSessionWaitForAsynchronousFrames(video->session);
    pthread_mutex_lock(&video->guard);
    while (video->count) CVPixelBufferRelease(video->frames[--video->count].image);
    pthread_mutex_unlock(&video->guard);
}

void host_video_close(HostVideo *video) {
    session_end(video);
    host_video_reset(video);
    free(video->sets[0]);
    free(video->sets[1]);
    pthread_mutex_destroy(&video->guard);
    free(video);
}

static const uint8_t *next_unit(const uint8_t *at, const uint8_t *end) {
    for (; at + 3 <= end; ++at)
        if (!at[0] && !at[1] && at[2] == 1) return at + 3;
    return end;
}

static bool set_changed(HostVideo *video, uint32_t which, const uint8_t *data, size_t size) {
    if (video->sizes[which] == size && !memcmp(video->sets[which], data, size)) return false;
    free(video->sets[which]);
    video->sets[which] = malloc(size);
    memcpy(video->sets[which], data, size);
    video->sizes[which] = size;
    return true;
}

bool host_video_push(HostVideo *video, const uint8_t *data, size_t size, uint64_t time, uint64_t tag) {
    const uint8_t *end = data + size;
    uint8_t *packed = malloc(size + size / 2 + 64);
    size_t used = 0;
    bool changed = false;
    for (const uint8_t *unit = next_unit(data, end); unit < end;) {
        const uint8_t *next = next_unit(unit, end), *stop = next < end ? next - 3 : end;
        while (stop > unit && !stop[-1]) --stop;
        uint32_t kind = unit[0] & 31, length = (uint32_t)(stop - unit);
        if (kind == 7) changed |= set_changed(video, 0, unit, length);
        else if (kind == 8) changed |= set_changed(video, 1, unit, length);
        else if (kind != 9 && length) {
            uint32_t big = __builtin_bswap32(length);
            memcpy(packed + used, &big, 4);
            memcpy(packed + used + 4, unit, length);
            used += 4 + length;
        }
        unit = next;
    }
    bool good = video->sets[0] && video->sets[1] && (!(changed || !video->session) || session_start(video));
    if (good && used) {
        CMBlockBufferRef block = NULL;
        CMSampleBufferRef sample = NULL;
        CMBlockBufferCreateWithMemoryBlock(NULL, NULL, used, NULL, NULL, 0, used, kCMBlockBufferAssureMemoryNowFlag, &block);
        CMBlockBufferReplaceDataBytes(packed, block, 0, used);
        CMSampleBufferCreateReady(NULL, block, video->format, 1, 0, NULL, 1, &used, &sample);
        Stamp *stamp = malloc(sizeof *stamp);
        *stamp = (Stamp){time, tag};
        good = !VTDecompressionSessionDecodeFrame(video->session, sample, 0, stamp, NULL);
        CFRelease(sample);
        CFRelease(block);
    }
    free(packed);
    return good;
}

bool host_video_pull(HostVideo *video, bool rest, void (*take)(const HostPicture *picture, void *context), void *context) {
    if (rest && video->session) VTDecompressionSessionWaitForAsynchronousFrames(video->session);
    pthread_mutex_lock(&video->guard);
    bool ready = video->count > (rest ? 0 : REORDER);
    Frame frame = video->frames[0];
    if (ready) memmove(&video->frames[0], &video->frames[1], --video->count * sizeof(Frame));
    pthread_mutex_unlock(&video->guard);
    if (!ready) return false;
    CVPixelBufferLockBaseAddress(frame.image, kCVPixelBufferLock_ReadOnly);
    HostPicture picture = {
        .width = (uint32_t)CVPixelBufferGetWidth(frame.image), .height = (uint32_t)CVPixelBufferGetHeight(frame.image),
        .luma = CVPixelBufferGetBaseAddressOfPlane(frame.image, 0), .chroma = CVPixelBufferGetBaseAddressOfPlane(frame.image, 1),
        .luma_pitch = CVPixelBufferGetBytesPerRowOfPlane(frame.image, 0), .chroma_pitch = CVPixelBufferGetBytesPerRowOfPlane(frame.image, 1),
        .time = frame.time, .tag = frame.tag,
    };
    take(&picture, context);
    CVPixelBufferUnlockBaseAddress(frame.image, kCVPixelBufferLock_ReadOnly);
    CVPixelBufferRelease(frame.image);
    return true;
}

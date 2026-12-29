#include "runtime.h"

#include <stdlib.h>
#include <string.h>

enum { SLOTS = 32 };

typedef struct {
    GuestEvent event;
    bool used, ready;
} Slot;

struct Queue {
    u32 lock, sequence, waiters;
    Slot slots[SLOTS];
    char name[32];
};

Queue *queue_create(const char *name) {
    Queue *queue = calloc(1, sizeof *queue);
    strlcpy(queue->name, name ? name : "", sizeof queue->name);
    return queue;
}

static Slot *find(Queue *queue, u64 id, i16 filter) {
    for (int k = 0; k < SLOTS; ++k)
        if (queue->slots[k].used && queue->slots[k].event.id == id && queue->slots[k].event.filter == filter) return &queue->slots[k];
    return NULL;
}

void queue_add(Queue *queue, u64 id, i16 filter, u64 user) {
    lock_take(&queue->lock);
    Slot *slot = find(queue, id, filter);
    for (int k = 0; !slot && k < SLOTS; ++k)
        if (!queue->slots[k].used) slot = &queue->slots[k];
    if (!slot) stop("event queue %s is full", queue->name);
    *slot = (Slot){{.id = id, .filter = filter, .flags = 0x20, .user = user}, true, false};
    lock_give(&queue->lock);
}

void queue_remove(Queue *queue, u64 id, i16 filter) {
    lock_take(&queue->lock);
    Slot *slot = find(queue, id, filter);
    if (slot) slot->used = false;
    lock_give(&queue->lock);
}

void queue_trigger(Queue *queue, u64 id, i16 filter, i64 data, const u64 *user) {
    lock_take(&queue->lock);
    Slot *slot = find(queue, id, filter);
    if (slot) {
        slot->ready = true;
        slot->event.data = data;
        slot->event.fflags++;
        if (user) slot->event.user = *user;
        __atomic_add_fetch(&queue->sequence, 1, __ATOMIC_SEQ_CST);
    }
    lock_give(&queue->lock);
    if (slot && __atomic_load_n(&queue->waiters, __ATOMIC_SEQ_CST)) host_wake(&queue->sequence, true);
}

static i32 collect(Queue *queue, GuestEvent *events, i32 count) {
    i32 found = 0;
    lock_take(&queue->lock);
    for (int k = 0; k < SLOTS && found < count; ++k) {
        Slot *slot = &queue->slots[k];
        if (!slot->used || !slot->ready) continue;
        events[found++] = slot->event;
        slot->ready = false;
        slot->event.fflags = 0;
    }
    lock_give(&queue->lock);
    return found;
}

i32 IMPORT(sceKernelCreateEqueue)(Queue **out, const char *name) { return *out = queue_create(name), 0; }
i32 IMPORT(sceKernelDeleteEqueue)(Queue *queue) { return free(queue), 0; }
i32 IMPORT(sceKernelAddUserEvent)(Queue *queue, i32 id) { return queue_add(queue, (u64)id, FILTER_USER, 0), 0; }
i32 IMPORT(sceKernelDeleteUserEvent)(Queue *queue, i32 id) { return queue_remove(queue, (u64)id, FILTER_USER), 0; }
i32 IMPORT(sceKernelTriggerUserEvent)(Queue *queue, i32 id, u64 user) { return queue_trigger(queue, (u64)id, FILTER_USER, 0, &user), 0; }

i32 IMPORT(sceKernelWaitEqueue)(Queue *queue, GuestEvent *events, i32 count, i32 *out, const u32 *us) {
    u64 end = us ? host_now() + *us * 1000ull : 0;
    for (;;) {
        u32 sequence = __atomic_load_n(&queue->sequence, __ATOMIC_SEQ_CST);
        i32 found = collect(queue, events, count);
        if (out) *out = found;
        if (found) return 0;
        u64 now = host_now();
        if (us && now >= end) return SCE_ERROR(GUEST_ETIMEDOUT);
        __atomic_add_fetch(&queue->waiters, 1, __ATOMIC_SEQ_CST);
        if (__atomic_load_n(&queue->sequence, __ATOMIC_SEQ_CST) == sequence) host_wait(&queue->sequence, sequence, us ? end - now : HOST_FOREVER);
        __atomic_sub_fetch(&queue->waiters, 1, __ATOMIC_SEQ_CST);
    }
}
i32 IMPORT(sceKernelGetEventId)(const GuestEvent *event) { return (i32)event->id; }
i32 IMPORT(sceKernelGetEventFilter)(const GuestEvent *event) { return event->filter; }
i64 IMPORT(sceKernelGetEventData)(const GuestEvent *event) { return event->data; }
u64 IMPORT(sceKernelGetEventUserData)(const GuestEvent *event) { return event->user; }

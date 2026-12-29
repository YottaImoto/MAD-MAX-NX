#pragma once

#include <deko3d.h>

#include <new>
#include <type_traits>

#include "../pm4/numbers.h"

struct Record {
    void (*run)(void *data, DkCmdBuf commands);
    u32 size, call;
};

struct StreamCounts {
    u64 bytes, waits, wakes, behind;
};

void *stream_room(u32 size);
void stream_publish(void);
void stream_flush(void);
void stream_start(bool second_thread, void (*after_call)(DkCmdBuf commands, u32 number));
void stream_target(DkCmdBuf commands);
StreamCounts stream_counts(void);

template <typename Work>
void put(Work work, u32 call = 0) {
    static_assert(std::is_trivially_copyable_v<Work> && alignof(Work) <= 16);
    Record *record = (Record *)stream_room(sizeof(Record) + ((sizeof(Work) + 15) & ~15ull));
    record->run = [](void *data, DkCmdBuf commands) { (*(Work *)data)(commands); };
    record->call = call;
    new (record + 1) Work(work);
    stream_publish();
}

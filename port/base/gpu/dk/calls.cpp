#include "stopped.h"

#include <algorithm>
#include <stdio.h>
#include <string>

#include "memory_switch.h"
#include "sent.h"
#include "system.h"

namespace {

constexpr u32 CALLS = 16384, SHOWN = 48, BEFORE = 20;
constexpr u64 PAST = 300;
constexpr u32 BROKEN_LIST = 32;

Call calls[CALLS];
u32 made, marked;
bool computed;
CallWait waited;
DkGpuAddr mark_at;

bool armed, begun, by_hand;
u64 stopped_frame;
u32 stopped_notice;
std::vector<u64> suspects;

bool stepping, stopping;
DkGpuAddr step_mark;

Call &call_of(u32 index) { return calls[index % CALLS]; }

void step(DkCmdBuf to, u32 number) {
    if (!stepping) return;
    dkCmdBufBarrier(to, DkBarrier_Full, 0);
    dkCmdBufReportValue(to, number, step_mark);
    dkCmdBufBarrier(to, DkBarrier_Primitives, 0);
}

void steps_switch(bool on) {
    begun = on;
    put([=](DkCmdBuf to) {
        stepping = on;
        dkCmdBufBarrier(to, DkBarrier_Full, 0);
    });
}

u64 key_of(const Call &call) { return call.kind <= CALL_DRAW ? (call.hash * 0x9E3779B97F4A7C15ull ^ call.other) * 8 + call.kind : call.kind; }
bool suspected(const Call &call) { return by_hand || std::find(suspects.begin(), suspects.end(), key_of(call)) != suspects.end(); }

bool trace_take(void) {
    FILE *file = fopen(switch_trace_file(), "r");
    if (!file) return false;
    u64 build = 0, key;
    bool whole = fscanf(file, "build %llx frame %llu notice %u", &build, &stopped_frame, &stopped_notice) == 3;
    while (whole && fscanf(file, " %llx", &key) == 1) suspects.push_back(key);
    fclose(file);
    bool taken = !remove(switch_trace_file()), ours = whole && build == system_build();
    say("GPU steps: a trace of the last stop %s; %s", taken ? "was taken off the card" : "could not be taken off the card", ours ? "this start uses it" : "it belongs to another build, this start is an ordinary one");
    return ours;
}

void trace_leave(u32 from, u32 end) {
    FILE *file = fopen(switch_trace_file(), "w");
    if (!file) return say("no trace of the stop on the card, the next start will be an ordinary one");
    fprintf(file, "build %016llx frame %llu notice %u\n", (u64)system_build(), frame_number, system_gpu_notice());
    for (u32 k = from; k != end; ++k) fprintf(file, "%016llx\n", key_of(call_of(k)));
    fclose(file);
}

std::string describe(const Call &call) {
    char text[200];
    const char *fast = call.fast ? ", fast code" : "";
    switch (call.kind) {
    case CALL_COMPUTE:
        if (call.arguments) snprintf(text, sizeof text, "compute %016llx, groups from %#llx%s", call.hash, call.arguments, fast);
        else snprintf(text, sizeof text, "compute %016llx, groups %ux%ux%u%s", call.hash, call.count, call.width, call.height, fast);
        break;
    case CALL_DRAW:
        if (call.arguments) snprintf(text, sizeof text, "draw %016llx, vertex shader %016llx, %u times from %#llx, %ux%u%s", call.hash, call.other, call.count, call.arguments, call.width, call.height, fast);
        else snprintf(text, sizeof text, "draw %016llx, vertex shader %016llx, count %u, %ux%u%s", call.hash, call.other, call.count, call.width, call.height, fast);
        break;
    case CALL_PASS: snprintf(text, sizeof text, "pass with %u clears, %ux%u", call.count, call.width, call.height); break;
    case CALL_COPY: snprintf(text, sizeof text, "copy of %u bytes from %#llx to %#llx for the GPU", call.count, call.other, call.hash); break;
    case CALL_PICTURE: snprintf(text, sizeof text, "copy of the picture at %#llx, %ux%u", call.hash, call.width, call.height); break;
    case CALL_SCREEN: snprintf(text, sizeof text, "picture to the screen, %ux%u", call.width, call.height); break;
    }
    return text;
}

u32 suspects_begin(const CallRange &range) {
    u32 begin = range.passed;
    if (call_of(begin).alone) return begin;
    while (begin != range.first && call_of(begin - 1).kind == CALL_COMPUTE && call_of(begin).wait == WAIT_NONE) --begin;
    return begin;
}

u32 suspects_end(const CallRange &range) {
    if (call_of(range.passed).alone) return range.passed + 1;
    u32 end = range.passed + 1;
    while (end != range.last && !call_of(end).marked) ++end;
    return end;
}

void list_print(const CallRange &range, u32 begin, u32 end) {
    static const char *const waits[] = {"", ", after a light wait", ", after a full wait"};
    std::string all;
    u32 from = range.passed - std::min(range.passed - range.first, BEFORE);
    for (u32 k = from; k != range.last && k - from < SHOWN; ++k) {
        const char *sign = k - begin >= end - begin ? "  " : k - range.first < range.passed - range.first ? "? " : "> ";
        all += sign + ("call " + std::to_string(k - range.first)) + ": " + describe(call_of(k)) + waits[call_of(k).wait] + "\n";
    }
    host_log(all.data(), all.size());
}

}

CallHook calls_start(void) {
    record_start();
    by_hand = option(SET_GPU_STEPS);
    bool traced = trace_take();
    armed = by_hand || (traced && stopped_notice != BROKEN_LIST);
    sent_start(by_hand || traced || option(SET_GPU_LISTS));
    if (by_hand) say("GPU steps: every call waits for the one before, as the settings say");
    else if (armed) say("GPU steps: the GPU stopped at frame %llu of the last run; from the first use of its %zu suspects every call waits for the one before", stopped_frame, suspects.size());
    return armed ? step : nullptr;
}

u32 calls_begin(DkGpuAddr mark) {
    marked = made;
    computed = false;
    waited = WAIT_FULL;
    mark_at = mark;
    if (armed) put([=](DkCmdBuf) { step_mark = mark; });
    return made;
}

u32 calls_end(void) { return made; }

u32 call_add(const Call &call) {
    if (armed && !begun && suspected(call)) steps_switch(true), say("GPU steps: began at frame %llu", frame_number);
    Call &kept = call_of(made);
    kept = call;
    kept.alone = begun;
    kept.wait = waited;
    waited = WAIT_NONE;
    bool renders = call.kind == CALL_DRAW || call.kind == CALL_PASS, runs = renders || call.kind == CALL_COMPUTE;
    if (runs && (computed == renders || (renders && made != marked))) {
        put([number = made, at = mark_at](DkCmdBuf to) { dkCmdBufReportValue(to, number, at); });
        marked = made;
        computed = !renders;
        kept.marked = true;
    }
    return ++made;
}

void calls_wait(CallWait wait) { waited = std::max(waited, wait); }

void call_waited(u32 number) {
    Call &call = call_of(number - 1);
    call.wait = std::max(call.wait, waited);
    waited = WAIT_NONE;
}

void calls_frame(void) {
    if (!begun || by_hand || frame_number < stopped_frame + PAST) return;
    say("GPU steps: call by call the game went %llu frames past frame %llu, where the GPU stopped before. Either the stop does not come every time, or it needs calls that run side by side, and a wait is missing. The waits are off now, only the marks stay", PAST, stopped_frame);
    steps_switch(false);
    armed = false;
}

bool calls_alone(void) { return begun; }
bool calls_stopping(void) { return __atomic_load_n(&stopping, __ATOMIC_ACQUIRE); }

void calls_stopped(Stopped &stopped) {
    const CallRange &range = stopped.range;
    __atomic_store_n(&stopping, true, __ATOMIC_RELEASE);
    stopped_known(stopped);
    char text[256];
    system_gpu_problem(text, sizeof text);
    u32 begin = suspects_begin(range), end = suspects_end(range);
    bool alone = call_of(range.passed).alone;
    say("the GPU stopped: %s; frame %llu, batch %llu, %u of %u calls %s", text, frame_number, range.batch, range.passed - range.first, range.last - range.first, alone ? "finished" : "let the last mark through");
    if (alone) say("GPU steps were on: the call below stopped it, or the commands that set it up");
    else say("only marks, no waits: one of the calls with > stopped it%s", begin == range.passed ? "" : ", or one of those with ?, compute that no wait held back and that a mark does not wait for");
    list_print(range, begin, end);
    sent_print(stopped.first_sent);
    if (stopped.seen.size) sent_seen(range.batch, stopped.first_sent, sent_now(), stopped.seen);
    trace_leave(begin, end);
    std::vector<Call> list;
    for (u32 k = range.first; k != range.last; ++k) list.push_back(call_of(k));
    stopped.suspects_end = end;
    stopped.why = text;
    stopped.calls = list.data();
    say(record_write(stopped) ? "the commands and what they read are in gpu-stop.bin" : "gpu-stop.bin was not written");
    stop("the GPU stopped in batch %llu", range.batch);
}

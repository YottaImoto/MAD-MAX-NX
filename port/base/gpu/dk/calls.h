#pragma once

#include "dk.h"

enum CallKind : u32 { CALL_COMPUTE, CALL_DRAW, CALL_PASS, CALL_COPY, CALL_PICTURE, CALL_SCREEN };

enum CallWait : u32 { WAIT_NONE, WAIT_LIGHT, WAIT_FULL };

struct Call {
    CallKind kind;
    u32 count, width, height;
    u64 hash, other, arguments;
    CallWait wait;
    bool fast, marked, alone;
};

struct Stopped;

struct CallRange {
    u64 batch;
    u32 first, passed, last;
};

typedef void (*CallHook)(DkCmdBuf commands, u32 number);

CallHook calls_start(void);
u32 calls_begin(DkGpuAddr mark);
u32 calls_end(void);
u32 call_add(const Call &call);
void calls_wait(CallWait wait);
void call_waited(u32 number);
void calls_frame(void);
bool calls_alone(void);
bool calls_stopping(void);
_Noreturn void calls_stopped(Stopped &stopped);

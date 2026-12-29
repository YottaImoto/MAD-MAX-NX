#!/usr/bin/env python3
import argparse
import json
import multiprocessing
import random
import struct
import subprocess
import sys
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from game import ROOT, load

sys.path.insert(0, str(ROOT / "base" / "recomp"))

from iced_x86 import FlowControl, OpAccess, OpKind

import emit
import flow
import image as images
import test_translator as single
from generate import addresses
from world import WRITES, World

STATES = 12
AREAS = 8
AREA = 1024
MEMORY = AREAS * AREA
STATE = 16 * 8 + 32 * 16 + 16 + MEMORY
LONGEST = 2500
IMAGE_AT = 0x7100000000
MEMORY_AT = 0x7000000000
STACK_AT = 0x7300000000
STACK = 1 << 20
RESULT_AT = {"rax": (0, 8), "rdx": (16, 8), "x0": (128, 16), "x1": (144, 16)}
FORBIDDEN = {"INT", "INT3", "UD2", "RDTSC", "PAUSE", "VLDMXCSR", "VSTMXCSR", "PUSHFQ", "POPFQ", "HLT"}


def simple(world: World, start: int) -> set[int] | None:
    if world.functions[start] > LONGEST * 5:
        return None
    calls = set()
    function = flow.discover(world.memory, start, start + world.functions[start], world.endless)
    if len(function.code) > LONGEST:
        return None
    for ins in function.code.values():
        name = emit.NAME[ins.mnemonic]
        kind = ins.flow_control
        if name in FORBIDDEN or kind == FlowControl.INDIRECT_CALL:
            return None
        if kind == FlowControl.CALL:
            if ins.near_branch_target not in world.functions:
                return None
            calls.add(ins.near_branch_target)
            continue
        if kind == FlowControl.INDIRECT_BRANCH and ins.ip not in function.tables:
            return None
        if kind in flow.BRANCHES and ins.near_branch_target not in function.code:
            if ins.near_branch_target not in world.functions:
                return None
            calls.add(ins.near_branch_target)
        if ins.memory_segment in emit.SEGMENTS and any(ins.op_kind(k) == OpKind.MEMORY for k in range(ins.op_count)):
            return None
        if ins.is_ip_rel_memory_operand:
            if any(m.access in WRITES for m in world.info.info(ins).used_memory()) and name != "LEA":
                return None
    return calls


def look(part: list[int]) -> dict[int, list[int]]:
    found = {}
    for start in part:
        calls = simple(shared, start)
        if calls is not None:
            found[start] = sorted(calls)
    return found


def suitable(world: World) -> list[list[int]]:
    global shared
    shared = world
    starts = sorted(world.functions)
    with multiprocessing.get_context("fork").Pool(4) as pool:
        calls = {start: targets for part in pool.imap_unordered(look, [starts[k::64] for k in range(64)]) for start, targets in part.items()}
    while broken := [start for start, targets in calls.items() if any(target not in calls for target in targets)]:
        for start in broken:
            del calls[start]
    return [sorted(calls), sorted(start for start, targets in calls.items() if targets)]


def random_state(rng: random.Random) -> bytes:
    general = []
    for _ in range(16):
        choice = rng.random()
        general.append((1 << 62) | rng.randrange(AREAS) if choice < 0.75 else rng.randint(0, 40))
    vectors = b"".join(struct.pack("<4I", *(single.random_float(rng) for _ in range(4))) for _ in range(32))
    style = rng.random()
    if style < 0.5:
        memory = b"".join(struct.pack("<I", single.random_float(rng)) for _ in range(MEMORY // 4))
    elif style < 0.8:
        memory = b"".join(struct.pack("<I", rng.randint(0, 60)) for _ in range(MEMORY // 4))
    else:
        memory = b"".join(struct.pack("<Q", (1 << 62) | rng.randrange(AREAS) if rng.random() < 0.6 else rng.randint(0, 9)) for _ in range(MEMORY // 8))
    return struct.pack("<16Q", *general) + vectors + struct.pack("<2Q", 0x202, 0) + memory


MAIN = """
#include <setjmp.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <unistd.h>
static State state __attribute__((aligned(64)));
static unsigned char *memory;
static sigjmp_buf escape;
static void on_signal(int number) { siglongjmp(escape, number); }
static unsigned long long place(unsigned long long v) { return v >> 62 == 1 && (v & 0xFFFFFFFFFFFFull) < AREAS ? (unsigned long long)memory + (v & 15) * AREA + AREA / 4 : v; }
int main(int argc, char **argv) {
    FILE *in = fopen(argv[1], "rb"), *out = fopen(argv[2], "ab");
    int first = atoi(argv[4]);
    fseeko(in, (off_t)first * STATES * sizeof state, SEEK_SET);
    prepare(argv[3]);
    memory = mmap((void *)MEMORY_AT, MEMORY + 0x10000, PROT_NONE, MAP_ANON | MAP_PRIVATE | MAP_FIXED, -1, 0);
    if (memory == MAP_FAILED) return 2;
    memory += 0x8000;
    mprotect(memory, MEMORY, PROT_READ | PROT_WRITE);
    unsigned long long *stack_words = mmap((void *)STACK_AT, STACK, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE | MAP_FIXED, -1, 0);
    if (stack_words == MAP_FAILED) return 2;
    stack_t stack = {.ss_sp = malloc(1 << 20), .ss_size = 1 << 20};
    sigaltstack(&stack, 0);
    struct sigaction action = {.sa_handler = on_signal, .sa_flags = SA_ONSTACK | SA_NODEFER};
    int numbers[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP, SIGVTALRM, SIGABRT};
    struct itimerval limit = {{0, 0}, {0, 20000}}, none = {{0, 0}, {0, 0}};
    for (int k = 0; k < 7; ++k) sigaction(numbers[k], &action, 0);
    for (int t = first; t < TESTS; ++t) {
        int dead = 0;
        for (int k = 0; k < STATES; ++k) {
            if (fread(&state, sizeof state, 1, in) != 1) return 1;
            for (int g = 0; g < 16; ++g) state.g[g] = place(state.g[g]);
            for (int m = 0; m < MEMORY / 8; ++m) ((unsigned long long *)state.m)[m] = place(((unsigned long long *)state.m)[m]);
            memcpy(memory, state.m, MEMORY);
            for (int k = 0; k < 4096; ++k) stack_words[STACK / 16 - 3072 + k] = k < 3072 ? 0 : ((unsigned long long *)state.m)[k - 3072 & 1023];
            unsigned long long given = state.g[0];
            int problem = dead ? 99 : sigsetjmp(escape, 1);
            if (!problem) {
                setitimer(ITIMER_VIRTUAL, &limit, 0);
                RUN(t);
                setitimer(ITIMER_VIRTUAL, &none, 0);
            } else {
                setitimer(ITIMER_VIRTUAL, &none, 0);
                dead |= problem == SIGVTALRM;
                memset(&state, 0, sizeof state);
            }
            if (!problem) {
                memcpy(state.m, memory, MEMORY);
                for (int g = 0; g < 16; ++g) state.g[g] = OUTSIDE(state.g[g]);
                for (int m = 0; m < MEMORY / 8; ++m) ((unsigned long long *)state.m)[m] = OUTSIDE(((unsigned long long *)state.m)[m]);
            }
            state.pad = problem ? 1000 + problem : 0;
            state.f = given;
            fwrite(&state, sizeof state, 1, out);
        }
        fflush(out);
    }
    return fclose(out);
}
"""


def run(command: list, output: Path, count: int, env: dict | None = None) -> list[int]:
    output.write_bytes(b"")
    stuck = []
    while (done := output.stat().st_size // (STATE * STATES)) < count:
        process = subprocess.Popen([*command, str(done)], env=env)
        size = -1
        while process.poll() is None and size != output.stat().st_size:
            size = output.stat().st_size
            try:
                process.wait(2.5)
            except subprocess.TimeoutExpired:
                pass
        process.kill()
        process.wait()
        done = output.stat().st_size // (STATE * STATES)
        if done < count:
            stuck.append(done)
            empty = bytearray(STATE)
            struct.pack_into("<Q", empty, 648, 1098)
            with output.open("r+b") as file:
                file.truncate(done * STATE * STATES)
                file.seek(0, 2)
                file.write(bytes(empty) * STATES)
    return stuck


def close(a: float, b: float, loose: float) -> bool:
    return a == b or (a != a and b != b) or abs(a - b) <= loose * max(abs(a), abs(b)) or max(abs(a), abs(b)) < 1.2e-38


def compare(ours: bytes, theirs: bytes, loose: float) -> str | None:
    for name, at in (("rax", 0), ("rdx", 16)):
        if name == "rax" and any(theirs[k:8] == theirs[640 + k:648] and ours[:k] == theirs[:k] for k in (0, 1, 2)):
            continue
        value = int.from_bytes(theirs[at:at + 8], "little")
        if IMAGE_AT <= value < IMAGE_AT + (1 << 28) or STACK_AT <= value < STACK_AT + STACK:
            continue
        if ours[at:at + 8] != theirs[at:at + 8]:
            low = [struct.unpack("<2f", data[at:at + 8]) for data in (ours, theirs)]
            if loose and all(close(x, y, loose) for x, y in zip(*low)):
                continue
            return f"{name} x86 {theirs[at:at + 8][::-1].hex()} ours {ours[at:at + 8][::-1].hex()}"
    for number in range(2):
        at = 128 + 16 * number
        for x, y in zip(struct.unpack("<4f", ours[at:at + 16]), struct.unpack("<4f", theirs[at:at + 16])):
            if not close(x, y, loose):
                return f"xmm{number} x86 {struct.unpack('<4f', theirs[at:at + 16])} ours {struct.unpack('<4f', ours[at:at + 16])}"
    if ours[656:] != theirs[656:]:
        for at in range(656, STATE, 4):
            if ours[at:at + 4] != theirs[at:at + 4]:
                x, y = (struct.unpack("<f", data[at:at + 4])[0] for data in (ours, theirs))
                if not close(x, y, loose):
                    return f"memory +{at - 656:#x} x86 {y:g} ({theirs[at:at + 4][::-1].hex()}) ours {x:g} ({ours[at:at + 4][::-1].hex()})"
    return None


def without(ours: bytes, theirs: bytes, unread: list[str]) -> bytes:
    kept = bytearray(ours)
    for name in unread:
        at, size = RESULT_AT[name]
        kept[at:at + size] = theirs[at:at + size]
    return bytes(kept)


def main() -> int:
    game = load()
    parser = argparse.ArgumentParser()
    parser.add_argument("executable", type=Path, nargs="?", default=game.executable)
    parser.add_argument("--count", type=int, default=600)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--callers", action="store_true")
    parser.add_argument("--range", type=lambda text: int(text, 16), nargs=2)
    parser.add_argument("--only", type=lambda text: int(text, 16))
    parser.add_argument("--work", type=Path, default=ROOT / "out" / "function_test")
    args = parser.parse_args()
    picks = args.work / "suitable.json"
    args.work = args.work / f"seed{args.seed}"
    args.work.mkdir(parents=True, exist_ok=True)
    report = json.loads((ROOT / "generated" / "report.json").read_text())
    world = World(images.load(args.executable, game.folder / "config" / "patches.txt"), ROOT / "base" / "runtime" / "names.txt", [int(text, 16) for text in report["loose"]])
    if not picks.exists():
        picks.write_text(json.dumps(suitable(world)))
    rng = random.Random(args.seed)
    leaves, callers = json.loads(picks.read_text())
    every = callers if args.callers else leaves
    if args.range:
        every = [start for start in every if args.range[0] <= start < args.range[1]]
    chosen = [args.only] if args.only else sorted(rng.sample(every, min(args.count, len(every))))
    estimates = {}
    for start in chosen:
        code = flow.discover(world.memory, start, start + world.functions[start], world.endless).code.values()
        estimates[start] = args.callers or any(emit.NAME[ins.mnemonic] in single.ESTIMATES for ins in code)
    (args.work / "in.bin").write_bytes(b"".join(random_state(rng) for _ in range(len(chosen) * STATES)))
    memory = bytearray(world.memory)
    for at, value in world.image.relative:
        struct.pack_into("<Q", memory, at, IMAGE_AT + value)
    (args.work / "image.bin").write_bytes(memory)
    head = (f"#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n#define TESTS {len(chosen)}\n#define STATES {STATES}\n"
            f"#define AREAS {AREAS}\n#define AREA {AREA}\n#define MEMORY {MEMORY}\n#define MEMORY_AT {MEMORY_AT:#x}\n#define STACK_AT {STACK_AT:#x}\n#define STACK {STACK}\n")
    layout = "typedef struct { unsigned long long g[16]; State_vector v[32]; unsigned long long f, pad; unsigned char m[MEMORY]; } State;\n"
    arm = head + '#include "runtime.h"\n#include "regions.h"\ntypedef V State_vector;\n' + layout
    arm += "".join(f"GuestFn {world.name(start)};\n" for start in chosen) + "static GuestFn *const all[] = {" + ", ".join(world.name(s) for s in chosen) + "};\n"
    arm += f"#define OUTSIDE(v) ((v) - (u64)guest_image < GUEST_IMAGE_SIZE ? (v) - (u64)guest_image + {IMAGE_AT:#x}ull : (v))\n"
    arm += """extern u8 guest_image[];
static Thread thread = {.mxcsr = 0x1F80};
static void prepare(const char *path) { FILE *f = fopen(path, "rb"); fread(guest_image, 1, GUEST_IMAGE_SIZE, f); fclose(f); }
#define RUN(t) { u64 *g = state.g; V *v = state.v; Ret r = all[t](g[7], g[6], g[2], g[1], g[8], g[9], STACK_AT + STACK / 2 - 8, &thread, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]); g[0] = r.rax; g[2] = r.rdx; v[0] = r.x0; v[1] = r.x1; }
_Noreturn void stop(const char *format, ...) { abort(); }
void guest_int(Thread *c, u64 at, int number) { abort(); }
_Noreturn void guest_trap(Thread *c, u64 at) { abort(); }
_Noreturn void guest_missing(Thread *c, u64 at, const char *what) { abort(); }
void guest_pause(Thread *c) {}
void guest_idle(Thread *c) {}
u64 guest_tsc(void) { return 0; }
void guest_set_mxcsr(Thread *c, u32 value) {}
Ret guest_stub(const char *name, u64 a, u64 b, u64 c, u64 d) { return (Ret){0}; }
"""
    (args.work / "arm.c").write_text(arm + MAIN)
    loads = "".join(f'"vmovups {128 + 16 * k}(%rax), %xmm{k}\\n"\n' for k in range(16))
    stores = "".join(f'"vmovups %xmm{k}, {128 + 16 * k}(%rax)\\n"\n' for k in range(16))
    x86 = head + "typedef struct { float f[4]; } State_vector;\n" + layout + single.X86_RUN.replace("LOADS", loads).replace("STORES", stores).replace('"call *_code(%rip)\\n"', f'"mov %rsp, _old(%rip)\\nmovabs ${STACK_AT + STACK // 2:#x}, %rsp\\ncall *_code(%rip)\\nmov _old(%rip), %rsp\\n"').replace('".zerofill __DATA,__bss,_saved,8,3\\n', '".zerofill __DATA,__bss,_old,8,3\\n.zerofill __DATA,__bss,_saved,8,3\\n')
    x86 += "void run_x86(State *, const void *);\n#include <sys/mman.h>\n"
    x86 += f"""static void prepare(const char *path) {{
    char *at = mmap((void *){IMAGE_AT:#x}, {len(memory):#x}, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_ANON | MAP_PRIVATE | MAP_FIXED, -1, 0);
    if (at == MAP_FAILED) {{ perror("image"); exit(1); }}
    FILE *f = fopen(path, "rb"); fread(at, 1, {len(memory):#x}, f); fclose(f);
}}
"""
    x86 += "#define OUTSIDE(v) (v)\n"
    x86 += "static const unsigned all[] = {" + ", ".join(hex(s) for s in chosen) + "};\n"
    x86 += f"#define RUN(t) run_x86(&state, (const void *)({IMAGE_AT:#x} + all[t]))\n" + MAIN
    (args.work / "x86.c").write_text(x86)
    generated = sorted((ROOT / "out" / "mac" / "obj" / "generated").glob("code_*.o")) + [ROOT / "out" / "mac" / "obj" / "generated" / name for name in ("image.S.o", "stubs.c.o")]
    includes = [f"-I{ROOT / folder}" for folder in ("base/recomp", "base/runtime", "base/platform", "generated")]
    replaced = [world.name(start) for start in addresses(game.folder / "config" / "replaced.txt")]
    aliases = [f"-Wl,-alias,_{name}_original,_{name}" for name in sorted(replaced)]
    jobs = [subprocess.Popen(["clang", "-O1", "-std=gnu11", "-w", "-DHOST_MAC=1", *includes, "-Xclang", "-no-enable-noundef-analysis", "-Wl,-dead_strip", *aliases,
                              "-o", args.work / "arm", args.work / "arm.c", *generated]),
            subprocess.Popen(["clang", "-arch", "x86_64", "-O1", "-w", "-o", args.work / "x86", args.work / "x86.c"])]
    if any(job.wait() for job in jobs):
        return 1
    source, image = args.work / "in.bin", args.work / "image.bin"
    with ThreadPoolExecutor(2) as pool:
        ours_run = pool.submit(run, [args.work / "arm", source, args.work / "arm.bin", image], args.work / "arm.bin", len(chosen))
        theirs_run = pool.submit(run, ["arch", "-x86_64", args.work / "x86", source, args.work / "x86.bin", image], args.work / "x86.bin", len(chosen),
                                 {"ROSETTA_ADVERTISE_AVX": "1"})
        stuck = [ours_run.result(), theirs_run.result()]
    ours, theirs = ((args.work / name).read_bytes() for name in ("arm.bin", "x86.bin"))
    outcome, problems = Counter(), []
    for number, start in enumerate(chosen):
        good = 0
        for state in range(STATES):
            at = (number * STATES + state) * STATE
            a, b = ours[at:at + STATE], theirs[at:at + STATE]
            endings = [struct.unpack_from("<Q", data, 648)[0] for data in (a, b)]
            if endings[1]:
                outcome["stopped on x86"] += 1
                continue
            if endings[0]:
                problems.append(f"{start:#x} [{state}] ours stopped with {endings[0]}, x86 did not")
                break
            problem = compare(without(a, b, report["unread"].get(hex(start), "").split()), b, 2e-3 if estimates[start] else 0)
            if problem:
                problems.append(f"{start:#x} [{state}] {problem}")
                if args.only:
                    continue
                break
            good += 1
        outcome["functions checked" if good else "functions without a finished run"] += 1
        outcome["runs equal"] += good
    print(f"{len(every)} suitable functions, {len(chosen)} tried: {dict(outcome)}; {len(problems)} differ")
    print("\n".join(problems[:40]))
    print("stuck: ours", [hex(chosen[k]) for k in stuck[0]], "x86", [hex(chosen[k]) for k in stuck[1]])
    if not args.only:
        for name in ("in.bin", "arm.bin", "x86.bin", "image.bin"):
            (args.work / name).unlink()
    return bool(problems)


if __name__ == "__main__":
    sys.exit(main())

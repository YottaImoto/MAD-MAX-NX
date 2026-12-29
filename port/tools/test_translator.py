#!/usr/bin/env python3
import argparse
import json
import random
import struct
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

from game import ROOT, load

sys.path.insert(0, str(ROOT / "base" / "recomp"))

from iced_x86 import Decoder, Encoder, FlowControl, Instruction, MemorySizeExt, OpKind, Register, RflagsBits

import emit
import flags as fl
import flow
from registers import GENERAL, HIGH, NAMES, owner
from world import World
import image as images

STATES = 24
BUFFER = 256
SKIP = {"PUSH", "POP", "LEAVE", "INT", "INT1", "INT3", "UD2", "RDTSC", "PAUSE", "VLDMXCSR", "VSTMXCSR", "PUSHFQ", "POPFQ", "HLT",
        "LODSD", "CLD"} | emit.NOTHING | set(emit.FENCES)
TINY = 1.2e-38
FLAGS_READ = {"CMPXCHG": "z", "VPTEST": "zc"}
READ_ONLY = {"CMP", "TEST", "BT", "VUCOMISS", "VUCOMISD", "VPTEST", "DIV", "IDIV", "MUL"}
ROTATES = {"ROL", "ROR", "SHLD", "SHRD"}
ESTIMATES = {"VRCPPS", "VRCPSS", "VRSQRTPS", "VRSQRTSS"}
DOUBLES = ("PD", "SD", "SD2SI", "2SD", "SD2SS")
FLAG_ORDER = (("c", RflagsBits.CF, 0), ("p", RflagsBits.PF, 2), ("z", RflagsBits.ZF, 6), ("s", RflagsBits.SF, 7), ("o", RflagsBits.OF, 11))


def pick(world: World, each: int) -> list[Instruction]:
    chosen = defaultdict(dict)
    for start in sorted(world.functions):
        for ins in flow.discover(world.memory, start, start + world.functions[start], world.endless).code.values():
            name = emit.NAME[ins.mnemonic]
            if ins.flow_control != FlowControl.NEXT or name in SKIP or name == "LEA" and (ins.is_ip_rel_memory_operand or ins.memory_base == Register.RSP):
                continue
            registers = [ins.op_register(k) for k in range(ins.op_count) if ins.op_kind(k) == OpKind.REGISTER]
            if any(r in GENERAL and GENERAL[r][0] == "rsp" for r in registers) or ins.memory_segment in emit.SEGMENTS and ins.memory_base == Register.NONE:
                continue
            immediate = next((ins.immediate(k) for k in range(ins.op_count) if ins.op_kind(k) in emit.IMMEDIATES), None)
            shape = (immediate, len(set(registers)), ins.has_lock_prefix, ins.has_rep_prefix)
            group = chosen[ins.code]
            if shape not in group and len(group) < each:
                group[shape] = ins
    return [ins for code in sorted(chosen) for ins in chosen[code].values()]


def remembered(world: World, each: int, path: Path) -> list[Instruction]:
    if path.exists():
        places = json.loads(path.read_text())
    else:
        places = [ins.ip for ins in pick(world, each)]
        path.write_text(json.dumps(places))
    return [next(iter(Decoder(64, world.memory[at:at + 16], ip=at))) for at in places]


def relocated(ins: Instruction) -> Instruction:
    result = ins.copy()
    if emit.NAME[ins.mnemonic] != "LEA" and any(result.op_kind(k) == OpKind.MEMORY for k in range(result.op_count)):
        used = {GENERAL[result.op_register(k)][0] for k in range(result.op_count)
                if result.op_kind(k) == OpKind.REGISTER and result.op_register(k) in GENERAL}
        used |= {HIGH[result.op_register(k)] for k in range(result.op_count)
                 if result.op_kind(k) == OpKind.REGISTER and result.op_register(k) in HIGH}
        free = [r for r, n in ((Register.RSI, "rsi"), (Register.RDI, "rdi"), (Register.RBX, "rbx"), (Register.RDX, "rdx"))
                if n not in used and not (emit.NAME[ins.mnemonic] in ("MUL", "IMUL", "DIV", "IDIV", "CMPXCHG16B") and n in ("rbx", "rdx"))]
        result.memory_base = free[0]
        result.memory_index = Register.NONE
        result.memory_index_scale = 1
        result.memory_displacement = 0x40
        result.memory_displ_size = 1
        result.segment_prefix = Register.NONE
    return result


def encode(ins: Instruction) -> bytes:
    encoder = Encoder(64)
    encoder.encode(ins, 0x1000)
    return encoder.take_buffer()


def c_function(number: int, ins: Instruction, world: World) -> tuple[str, int]:
    function = flow.Function(ins.ip, ins.next_ip, {ins.ip: ins}, [ins.ip], {ins.ip}, {}, {ins.ip: []})
    world.setters = {}
    e = emit.Emitter(function, world)
    e.uses_upper = set(range(16))
    e.defined = {ins.ip: frozenset(NAMES) | {f"x{i}" for i in range(16)}}
    known = "" if emit.NAME[ins.mnemonic] in ROTATES else fl.letters(ins.rflags_modified & ~ins.rflags_undefined)
    if known:
        e.plan.stored[ins.ip] = set(known)
    lines = e.translate(ins)
    if ins.op_count and ins.op0_kind == OpKind.REGISTER and emit.NAME[ins.mnemonic] not in READ_ONLY:
        target = owner(ins.op0_register)
        if target and target not in world.written(ins):
            raise AssertionError(f"{ins} is not seen as a write of {target}")
    head = [f"static void t_{number}(State *s) {{", "Thread *c = &thread; (void)c;"]
    head += [f"u64 {name} = s->g[{k}];" for k, name in enumerate(NAMES)]
    head += [f"V x{k} = s->v[{k}], y{k} = s->v[{16 + k}];" for k in range(16)]
    head += [f"bool {name}f = s->f >> {bit} & 1;" for name, _, bit in FLAG_ORDER]
    head += [f"{kind} {name};" for name, kind in e.locals.items() if not (len(name) == 2 and name[1] == "f")]
    tail = [f"s->g[{k}] = {name};" for k, name in enumerate(NAMES)]
    tail += [f"s->v[{k}] = x{k}; s->v[{16 + k}] = y{k};" for k in range(16)]
    tail.append("s->f = " + " | ".join(f"(u64){name}f << {bit}" for name, _, bit in FLAG_ORDER) + "; }")
    read = FLAGS_READ.get(emit.NAME[ins.mnemonic], known)
    kept = sum(1 << bit for name, _, bit in FLAG_ORDER if name in known and name in read)
    return "\n".join(head + lines + tail), kept


COMMON = f"""
#define BUFFER {BUFFER}
typedef struct {{ unsigned long long g[16]; State_vector v[32]; unsigned long long f; unsigned char m[BUFFER]; }} State;
"""

C_MAIN = """
static State state __attribute__((aligned(64)));
static unsigned char buffer[BUFFER] __attribute__((aligned(64)));
int main(int argc, char **argv) {
    FILE *in = fopen(argv[1], "rb"), *out = fopen(argv[2], "wb");
    for (int t = 0; t < TESTS; ++t)
        for (int k = 0; k < STATES; ++k) {
            if (fread(&state, sizeof state, 1, in) != 1) return 1;
            for (int g = 0; g < 16; ++g)
                if (bases[t] >> g & 1) state.g[g] = (unsigned long long)buffer;
            memcpy(buffer, state.m, BUFFER);
            RUN(t);
            memcpy(state.m, buffer, BUFFER);
            for (int g = 0; g < 16; ++g)
                if (bases[t] >> g & 1) state.g[g] -= (unsigned long long)buffer;
            fwrite(&state, sizeof state, 1, out);
        }
    return fclose(out);
}
"""

X86_RUN = """
__asm__(
".text\\n.globl _run_x86\\n_run_x86:\\n"
"push %rbx\\npush %rbp\\npush %r12\\npush %r13\\npush %r14\\npush %r15\\nsub $24, %rsp\\n"
"mov %rdi, _saved(%rip)\\nmov %rsi, _code(%rip)\\n"
"mov %rdi, %rax\\n"
LOADS
"push 640(%rax)\\npopfq\\n"
"mov 8(%rax), %rcx\\nmov 16(%rax), %rdx\\nmov 24(%rax), %rbx\\nmov 40(%rax), %rbp\\nmov 48(%rax), %rsi\\nmov 56(%rax), %rdi\\n"
"mov 64(%rax), %r8\\nmov 72(%rax), %r9\\nmov 80(%rax), %r10\\nmov 88(%rax), %r11\\nmov 96(%rax), %r12\\nmov 104(%rax), %r13\\n"
"mov 112(%rax), %r14\\nmov 120(%rax), %r15\\nmov 0(%rax), %rax\\n"
"call *_code(%rip)\\n"
"mov %rax, _spare(%rip)\\npushfq\\npop %rax\\nmov %rax, _flags(%rip)\\nmov _saved(%rip), %rax\\n"
"mov %rcx, 8(%rax)\\nmov %rdx, 16(%rax)\\nmov %rbx, 24(%rax)\\nmov %rbp, 40(%rax)\\nmov %rsi, 48(%rax)\\nmov %rdi, 56(%rax)\\n"
"mov %r8, 64(%rax)\\nmov %r9, 72(%rax)\\nmov %r10, 80(%rax)\\nmov %r11, 88(%rax)\\nmov %r12, 96(%rax)\\nmov %r13, 104(%rax)\\n"
"mov %r14, 112(%rax)\\nmov %r15, 120(%rax)\\nmov _spare(%rip), %rcx\\nmov %rcx, 0(%rax)\\nmov _flags(%rip), %rcx\\nmov %rcx, 640(%rax)\\n"
STORES
"add $24, %rsp\\npop %r15\\npop %r14\\npop %r13\\npop %r12\\npop %rbp\\npop %rbx\\nret\\n"
".zerofill __DATA,__bss,_saved,8,3\\n.zerofill __DATA,__bss,_code,8,3\\n.zerofill __DATA,__bss,_spare,8,3\\n.zerofill __DATA,__bss,_flags,8,3\\n");
"""


def random_float(rng: random.Random) -> int:
    choice = rng.random()
    if choice < 0.7:
        return struct.unpack("<I", struct.pack("<f", rng.choice((-1, 1)) * rng.uniform(0, 1) * 10 ** rng.randint(-3, 9)))[0]
    if choice < 0.8:
        return struct.unpack("<I", struct.pack("<f", rng.randint(-5, 5) + rng.choice((0, 0.5))))[0]
    return rng.choice((0, 0x80000000, 0x3F800000, 0xBF800000, 0x7F800000, 0xFF800000, 0x7FC00000, 0x4F000000, 0xCF000000, 0x7F7FFFFF))


def random_double(rng: random.Random) -> int:
    if rng.random() < 0.8:
        return struct.unpack("<Q", struct.pack("<d", rng.choice((-1, 1)) * rng.uniform(0, 1) * 10 ** rng.randint(-3, 20)))[0]
    return rng.choice((0, 1 << 63, 0x3FF0000000000000, 0x7FF0000000000000, 0xFFF0000000000000, 0x7FF8000000000000, 0x41E0000000000000,
                       0xC1E0000000000000))


def random_integer(rng: random.Random) -> int:
    choice = rng.random()
    if choice < 0.4:
        return rng.getrandbits(64)
    if choice < 0.6:
        return rng.getrandbits(32)
    if choice < 0.8:
        return rng.randint(-40, 40) & (1 << 64) - 1
    return rng.choice((0, 1, 0xFFFFFFFF, 0x80000000, 0x7FFFFFFF, 1 << 63, (1 << 63) - 1, (1 << 64) - 1, 0xFF, 0x80, 0x8000))


def random_state(rng: random.Random, ins: Instruction) -> bytes:
    name = emit.NAME[ins.mnemonic]
    general = [random_integer(rng) for _ in range(16)]
    if name in ("DIV", "IDIV"):
        width = GENERAL[ins.op0_register][1] if ins.op0_kind == OpKind.REGISTER else MemorySizeExt.size(ins.memory_size) * 8
        dividend = rng.getrandbits(rng.randint(1, width - 1))
        general = [rng.randint(1, 1 << 6) + (dividend >> rng.randint(0, 6)) | 1 for _ in range(16)]
        general[0], general[2] = dividend, 0
        if width == 8:
            general[0] = rng.randint(0, 127)
    if ins.has_rep_prefix:
        general[1] = rng.randint(0, 6)
    if name in ("CMPXCHG", "CMPXCHG16B") and rng.random() < 0.5:
        general[0] = general[2] = 0
    wide = any(part in name for part in DOUBLES)
    integers = name.startswith("VP") and not name.startswith("VPERMIL")

    def lane() -> bytes:
        if integers and rng.random() < 0.8:
            return struct.pack("<2Q", random_integer(rng), random_integer(rng))
        if wide:
            return struct.pack("<2Q", random_double(rng), random_double(rng))
        return struct.pack("<4I", *(random_float(rng) for _ in range(4)))

    vectors = b"".join(lane() for _ in range(32))
    memory = b"".join(lane() for _ in range(BUFFER // 16)) if name[0] == "V" else \
        b"".join(struct.pack("<Q", random_integer(rng)) for _ in range(BUFFER // 8))
    if name in ("DIV", "IDIV"):
        memory = struct.pack("<Q", rng.randint(1, 1 << 6) + (general[0] >> rng.randint(0, 6)) | 1) * (BUFFER // 8)
    if name in ("CMPXCHG", "CMPXCHG16B") and rng.random() < 0.5:
        memory = bytes(BUFFER)
    flags = 0x202 | sum(1 << bit for _, _, bit in FLAG_ORDER if rng.random() < 0.5)
    return struct.pack("<16Q", *general) + vectors + struct.pack("<2Q", flags, 0) + memory


def same_lane(a: bytes, b: bytes, estimate: bool, wide: bool) -> bool:
    if a == b:
        return True
    if wide:
        for x, y in zip(struct.unpack("<2d", a), struct.unpack("<2d", b)):
            if x != y and not (x != x and y != y):
                break
        else:
            return True
    for x, y in zip(struct.unpack("<4f", a), struct.unpack("<4f", b)):
        if x == y or x != x and y != y or estimate and abs(x) < TINY and abs(y) < TINY:
            continue
        if estimate and abs(x - y) <= 2 ** -10 * abs(x):
            continue
        return False
    return True


def difference(ins: Instruction, kept: int, x86: bytes, arm: bytes) -> str | None:
    name = emit.NAME[ins.mnemonic]
    for k in range(16):
        if k != 4 and x86[k * 8:k * 8 + 8] != arm[k * 8:k * 8 + 8]:
            return f"{NAMES[k]} x86 {x86[k * 8:k * 8 + 8][::-1].hex()} ours {arm[k * 8:k * 8 + 8][::-1].hex()}"
    wide = any(part in name for part in DOUBLES)
    for k in range(32):
        at = 128 + 16 * k
        if not same_lane(x86[at:at + 16], arm[at:at + 16], name in ESTIMATES, wide):
            return f"{'xy'[k // 16]}{k % 16} x86 {struct.unpack('<4f', x86[at:at + 16])} ours {struct.unpack('<4f', arm[at:at + 16])}"
    theirs, ours = (struct.unpack_from("<Q", data, 640)[0] & kept for data in (x86, arm))
    if theirs != ours:
        return f"flags x86 {theirs:#x} ours {ours:#x}"
    for at in range(656, 656 + BUFFER, 16):
        if not same_lane(x86[at:at + 16], arm[at:at + 16], name in ESTIMATES, wide):
            return f"memory +{at - 656:#x} x86 {x86[at:at + 16].hex()} ours {arm[at:at + 16].hex()}"
    return None


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("executable", type=Path, nargs="?", default=load().executable)
    parser.add_argument("--each", type=int, default=8)
    parser.add_argument("--work", type=Path, default=ROOT / "out" / "translator_test")
    args = parser.parse_args()
    world = World(images.load(args.executable), ROOT / "base" / "runtime" / "names.txt")
    args.work.mkdir(parents=True, exist_ok=True)
    tests, bodies, blobs, bases, kept = [], [], [], [], []
    for ins in remembered(world, args.each, args.work / f"picks_{args.each}.json"):
        moved = relocated(ins)
        data = encode(moved)
        again = next(iter(Decoder(64, data, ip=0x1000)))
        text, mask = c_function(len(tests), again, world)
        base = 0
        if emit.NAME[again.mnemonic] != "LEA" and any(again.op_kind(k) == OpKind.MEMORY for k in range(again.op_count)):
            base = 1 << NAMES.index(GENERAL[again.memory_base][0])
        if emit.NAME[again.mnemonic][:4] in ("MOVS", "STOS") and "X" not in emit.NAME[again.mnemonic]:
            base = 1 << 7 | (1 << 6 if emit.NAME[again.mnemonic].startswith("MOVS") else 0)
        tests.append(again), bodies.append(text), blobs.append(data), bases.append(base), kept.append(mask)
    rng = random.Random(1)
    (args.work / "in.bin").write_bytes(b"".join(random_state(rng, ins)
                                                for ins in tests for _ in range(STATES)))
    base_table = f"static const unsigned bases[] = {{{', '.join(map(str, bases))}}};\n"
    head = f"#include <stdio.h>\n#include <string.h>\n#define TESTS {len(tests)}\n#define STATES {STATES}\n"
    runtime = ("static Thread thread;\nvoid guest_int(Thread *c, u64 a, int n) {}\n_Noreturn void guest_trap(Thread *c, u64 a) { __builtin_trap(); }\n"
               "_Noreturn void guest_missing(Thread *c, u64 a, const char *w) { __builtin_trap(); }\nvoid guest_pause(Thread *c) {}\n"
               "u64 guest_tsc(void) { return 0; }\nvoid guest_set_mxcsr(Thread *c, u32 v) {}\n")
    layout = COMMON.replace("unsigned char m", "unsigned long long pad; unsigned char m")
    arm = head + '#include "guest.h"\n#include "regions.h"\ntypedef V State_vector;\n' + layout + runtime + "\n".join(bodies)
    arm += "\nstatic void (*const all[])(State *) = {" + ", ".join(f"t_{k}" for k in range(len(tests))) + "};\n" + base_table
    arm += "#define RUN(t) all[t](&state)\n" + C_MAIN
    (args.work / "arm.c").write_text(arm)
    loads = "".join(f'"vmovups {128 + 16 * (16 + k)}(%rax), %xmm0\\nvmovups {128 + 16 * k}(%rax), %xmm{k}\\n'
                    f'vinsertf128 $1, {128 + 16 * (16 + k)}(%rax), %ymm{k}, %ymm{k}\\n"\n' for k in range(16))
    loads += '"vmovups 128(%rax), %xmm0\\nvinsertf128 $1, 384(%rax), %ymm0, %ymm0\\n"\n'
    stores = "".join(f'"vmovups %xmm{k}, {128 + 16 * k}(%rax)\\nvextractf128 $1, %ymm{k}, {128 + 16 * (16 + k)}(%rax)\\n"\n' for k in range(16))
    x86 = head + "typedef struct { float f[4]; } State_vector;\n" + layout + X86_RUN.replace("LOADS", loads).replace("STORES", stores)
    x86 += "void run_x86(State *, const void *);\n__asm__(\".text\\n"
    x86 += "\\n".join(f"_b_{k}: .byte {', '.join(map(str, data))}\\nret" for k, data in enumerate(blobs)) + "\\n\");\n"
    x86 += "".join(f"extern const char b_{k}[];\n" for k in range(len(tests)))
    x86 += "static const char *const all[] = {" + ", ".join(f"b_{k}" for k in range(len(tests))) + "};\n" + base_table
    x86 += "#define RUN(t) run_x86(&state, all[t])\n" + C_MAIN
    (args.work / "x86.c").write_text(x86)
    jobs = [subprocess.Popen(["clang", "-O2", "-std=gnu11", "-ffp-contract=off", "-fno-strict-aliasing", "-fwrapv", "-Wno-everything",
                              f"-I{ROOT / 'base' / 'recomp'}", f"-I{ROOT / 'generated'}", "-o", args.work / "arm", args.work / "arm.c",
                              ROOT / "generated" / "image.S"]),
            subprocess.Popen(["clang", "-arch", "x86_64", "-O1", "-w", "-o", args.work / "x86", args.work / "x86.c"])]
    if any(job.wait() for job in jobs):
        return 1
    subprocess.run([args.work / "arm", args.work / "in.bin", args.work / "arm.bin"], check=True)
    subprocess.run(["arch", "-x86_64", args.work / "x86", args.work / "in.bin", args.work / "x86.bin"], check=True,
                   env={"ROSETTA_ADVERTISE_AVX": "1"})
    ours, theirs = (args.work / "arm.bin").read_bytes(), (args.work / "x86.bin").read_bytes()
    size = 656 + BUFFER
    failed = defaultdict(list)
    for number, ins in enumerate(tests):
        for state in range(STATES):
            at = (number * STATES + state) * size
            problem = difference(ins, kept[number], theirs[at:at + size], ours[at:at + size])
            if problem:
                failed[emit.NAME[ins.mnemonic]].append(f"{ins} [{state}] {problem}")
                break
    print(f"{len(tests)} instruction forms, {STATES} states each: {sum(map(len, failed.values()))} differ")
    for name, problems in failed.items():
        print(f"  {name}: {len(problems)}, first: {problems[0]}")
    return bool(failed)


if __name__ == "__main__":
    sys.exit(main())

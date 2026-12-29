from collections.abc import Callable

from iced_x86 import ConditionCode, FlowControl, Instruction, MemorySizeExt, Mnemonic, OpKind, Register

import flags as fl
from flow import Function, awaited, stops
from registers import ARGUMENTS, CALLER_SAVED, GENERAL, HIGH, NAMES, PASSED, RESULTS, UPPERS, VECTORS, XMM, YMM, owner

NAME = {getattr(Mnemonic, key): key for key in dir(Mnemonic) if key.isupper()}
IMMEDIATES = {getattr(OpKind, key) for key in dir(OpKind) if key.startswith("IMMEDIATE")}
SEGMENTS = (Register.FS, Register.GS)
ZERO = "(V){0}"

PACKED = {
    "VADDPS": "({a} + {b})", "VSUBPS": "({a} - {b})", "VMULPS": "({a} * {b})", "VDIVPS": "({a} / {b})",
    "VADDPD": "(V)((VD){a} + (VD){b})", "VSUBPD": "(V)((VD){a} - (VD){b})", "VMULPD": "(V)((VD){a} * (VD){b})",
    "VDIVPD": "(V)((VD){a} / (VD){b})",
    "VMAXPS": "v_max({a}, {b})", "VMINPS": "v_min({a}, {b})",
    "VMAXPD": "(V)v_maxd((VD){a}, (VD){b})", "VMINPD": "(V)v_mind((VD){a}, (VD){b})",
    "VANDPS": "(V)((VU){a} & (VU){b})", "VORPS": "(V)((VU){a} | (VU){b})", "VXORPS": "(V)((VU){a} ^ (VU){b})",
    "VANDNPS": "(V)(~(VU){a} & (VU){b})",
    "VPADDB": "(V)((VB){a} + (VB){b})", "VPADDW": "(V)((VH){a} + (VH){b})", "VPADDD": "(V)((VU){a} + (VU){b})",
    "VPADDQ": "(V)((VQ){a} + (VQ){b})", "VPSUBB": "(V)((VB){a} - (VB){b})", "VPSUBW": "(V)((VH){a} - (VH){b})",
    "VPSUBD": "(V)((VU){a} - (VU){b})", "VPSUBQ": "(V)((VQ){a} - (VQ){b})",
    "VPMULLD": "(V)((VU){a} * (VU){b})", "VPMULLW": "(V)((VH){a} * (VH){b})", "VPMULUDQ": "v_muleven({a}, {b})",
    "VPCMPEQB": "(V)((VB){a} == (VB){b})", "VPCMPEQW": "(V)((VH){a} == (VH){b})", "VPCMPEQD": "(V)((VU){a} == (VU){b})",
    "VPCMPEQQ": "(V)((VQ){a} == (VQ){b})", "VPCMPGTB": "(V)((VSB){a} > (VSB){b})", "VPCMPGTW": "(V)((VSH){a} > (VSH){b})",
    "VPCMPGTD": "(V)((VI){a} > (VI){b})", "VPCMPGTQ": "(V)((VSQ){a} > (VSQ){b})",
    "VPMAXSD": "v_select((VU)((VI){a} > (VI){b}), {a}, {b})", "VPMINSD": "v_select((VU)((VI){a} < (VI){b}), {a}, {b})",
    "VPMAXUD": "v_select((VU)((VU){a} > (VU){b}), {a}, {b})", "VPMINUD": "v_select((VU)((VU){a} < (VU){b}), {a}, {b})",
    "VPMAXUW": "v_select((VU)((VH){a} > (VH){b}), {a}, {b})", "VPMINUW": "v_select((VU)((VH){a} < (VH){b}), {a}, {b})",
    "VPMAXSW": "v_select((VU)((VSH){a} > (VSH){b}), {a}, {b})", "VPMINSW": "v_select((VU)((VSH){a} < (VSH){b}), {a}, {b})",
    "VPMAXUB": "v_select((VU)((VB){a} > (VB){b}), {a}, {b})", "VPMINUB": "v_select((VU)((VB){a} < (VB){b}), {a}, {b})",
    "VUNPCKLPS": "SHUFFLE({a}, {b}, 0, 4, 1, 5)", "VUNPCKHPS": "SHUFFLE({a}, {b}, 2, 6, 3, 7)",
    "VUNPCKLPD": "SHUFFLE({a}, {b}, 0, 1, 4, 5)", "VUNPCKHPD": "SHUFFLE({a}, {b}, 2, 3, 6, 7)",
    "VPUNPCKLDQ": "SHUFFLE({a}, {b}, 0, 4, 1, 5)", "VPUNPCKHDQ": "SHUFFLE({a}, {b}, 2, 6, 3, 7)",
    "VPUNPCKLQDQ": "SHUFFLE({a}, {b}, 0, 1, 4, 5)", "VPUNPCKHQDQ": "SHUFFLE({a}, {b}, 2, 3, 6, 7)",
    "VPUNPCKLBW": "(V)SHUFFLE((VB){a}, (VB){b}, 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23)",
    "VPUNPCKHBW": "(V)SHUFFLE((VB){a}, (VB){b}, 8, 24, 9, 25, 10, 26, 11, 27, 12, 28, 13, 29, 14, 30, 15, 31)",
    "VPUNPCKLWD": "(V)SHUFFLE((VH){a}, (VH){b}, 0, 8, 1, 9, 2, 10, 3, 11)",
    "VPUNPCKHWD": "(V)SHUFFLE((VH){a}, (VH){b}, 4, 12, 5, 13, 6, 14, 7, 15)",
    "VHADDPS": "v_hadd({a}, {b})", "VHSUBPS": "(SHUFFLE({a}, {b}, 0, 2, 4, 6) - SHUFFLE({a}, {b}, 1, 3, 5, 7))",
    "VHADDPD": "(V)((VD)SHUFFLE({a}, {b}, 0, 1, 4, 5) + (VD)SHUFFLE({a}, {b}, 2, 3, 6, 7))",
    "VPHADDD": "(V)((VU)SHUFFLE({a}, {b}, 0, 2, 4, 6) + (VU)SHUFFLE({a}, {b}, 1, 3, 5, 7))",
    "VADDSUBPS": "SHUFFLE({a} - {b}, {a} + {b}, 0, 5, 2, 7)",
    "VPACKUSWB": "v_packuswb({a}, {b})", "VPACKSSWB": "v_packsswb({a}, {b})", "VPACKSSDW": "v_packssdw({a}, {b})",
    "VPACKUSDW": "v_packusdw({a}, {b})", "VPMADDWD": "v_madd16({a}, {b})", "VPMADDUBSW": "v_maddubs({a}, {b})",
    "VPMULHRSW": "v_mulhrs({a}, {b})", "VPMULHW": "v_mulh16({a}, {b})", "VPSADBW": "v_sad({a}, {b})",
    "VPSIGNW": "v_sign16({a}, {b})", "VPSHUFB": "v_pshufb({a}, {b})",
    "VPAVGB": "(V)vrhaddq_u8((uint8x16_t){a}, (uint8x16_t){b})",
    "VPAVGW": "(V)vrhaddq_u16((uint16x8_t){a}, (uint16x8_t){b})",
}
for _wide, _base in (("VANDPD", "VANDPS"), ("VORPD", "VORPS"), ("VXORPD", "VXORPS"), ("VANDNPD", "VANDNPS"),
                     ("VPAND", "VANDPS"), ("VPOR", "VORPS"), ("VPXOR", "VXORPS"), ("VPANDN", "VANDNPS")):
    PACKED[_wide] = PACKED[_base]

LANE = "(VD){0}"
UNARY = {
    "VSQRTPS": "(V)vsqrtq_f32((float32x4_t){a})", "VSQRTPD": "(V)vsqrtq_f64((float64x2_t){a})",
    "VRCPPS": "v_rcp({a})", "VRSQRTPS": "v_rsqrt({a})",
    "VCVTDQ2PS": "__builtin_convertvector((VI){a}, V)", "VCVTPS2DQ": "v_cvt_i32((V)vrndnq_f32((float32x4_t){a}))",
    "VCVTTPS2DQ": "v_cvt_i32({a})", "VMOVSHDUP": "SHUFFLE({a}, {a}, 1, 1, 3, 3)",
    "VMOVSLDUP": "SHUFFLE({a}, {a}, 0, 0, 2, 2)", "VPABSD": "(V)vabsq_s32((int32x4_t){a})",
}
SCALAR = {"ADD": "{a} + {b}", "SUB": "{a} - {b}", "MUL": "{a} * {b}", "DIV": "{a} / {b}",
          "MAX": "{a} > {b} ? {a} : {b}", "MIN": "{a} < {b} ? {a} : {b}"}
COMPARES = {
    0: "({a} == {b})", 1: "({a} < {b})", 2: "({a} <= {b})", 3: "~(({a} == {a}) & ({b} == {b}))", 4: "~({a} == {b})",
    5: "~({a} < {b})", 6: "~({a} <= {b})", 7: "(({a} == {a}) & ({b} == {b}))", 8: "~(({a} < {b}) | ({a} > {b}))",
    9: "~({a} >= {b})", 10: "~({a} > {b})", 11: "({a} != {a}) & 0", 12: "(({a} < {b}) | ({a} > {b}))",
    13: "({a} >= {b})", 14: "({a} > {b})", 15: "({a} == {a}) | -1",
}
EXTENDS = {
    "VPMOVZXBW": ("VB", "VH", 8), "VPMOVZXBD": ("VB", "VU", 4), "VPMOVZXBQ": ("VB", "VQ", 2), "VPMOVZXWD": ("VH", "VU", 4),
    "VPMOVZXWQ": ("VH", "VQ", 2), "VPMOVZXDQ": ("VU", "VQ", 2), "VPMOVSXBW": ("VSB", "VSH", 8), "VPMOVSXBD": ("VSB", "VI", 4),
    "VPMOVSXBQ": ("VSB", "VSQ", 2), "VPMOVSXWD": ("VSH", "VI", 4), "VPMOVSXWQ": ("VSH", "VSQ", 2), "VPMOVSXDQ": ("VI", "VSQ", 2),
}
SHIFTS = {
    "VPSLLW": "v_shl16", "VPSLLD": "v_shl32", "VPSLLQ": "v_shl64", "VPSRLW": "v_shr16", "VPSRLD": "v_shr32",
    "VPSRLQ": "v_shr64", "VPSRAW": "v_sar16", "VPSRAD": "v_sar32",
}
PLAIN_MOVES = {"VMOVUPS", "VMOVAPS", "VMOVUPD", "VMOVAPD", "VMOVDQU", "VMOVDQA", "VLDDQU", "VMOVNTPS", "VMOVNTDQ", "VMOVNTPD", "VMOVNTDQA"}
FENCES = {"MFENCE": "__atomic_thread_fence(__ATOMIC_SEQ_CST);", "SFENCE": "GUEST_SFENCE();", "LFENCE": "GUEST_LFENCE();"}
FETCHES = {"PREFETCHNTA": "0, 0", "PREFETCHT0": "0, 3", "PREFETCHT1": "0, 2", "PREFETCHT2": "0, 1", "PREFETCHW": "1, 3"}
NOTHING = {"NOP", "CLD", "EMMS", "VZEROUPPER", "ENDBR64", "WAIT"}


class Unsupported(Exception):
    pass


def lanes(count: int, start: int) -> str:
    return ", ".join(str(start + k) for k in range(count))


class Emitter:
    def __init__(self, function: Function, world: "World"):
        self.function = function
        self.world = world
        self.code = function.code
        self.lines: list[str] = []
        self.uses_upper = {YMM[ins.op_register(k)] for ins in self.code.values() for k in range(ins.op_count)
                           if ins.op_kind(k) == OpKind.REGISTER and ins.op_register(k) in YMM}
        self.weak = {ip for ip, ins in self.code.items() if self.is_weak(ins)}
        self.plan = fl.plan(function.order, self.code, function.following, self.weak)
        self.defined = self.find_defined(frozenset(PASSED))
        given = world.given.get(function.start, frozenset(PASSED))
        self.passed = self.defined if len(given) == len(PASSED) else self.find_defined(given)
        self.awaited = awaited(function, world.written, world.stores)
        self.locals: dict[str, str] = {}
        self.used: set[str] = set()
        self.zeroed: set[str] = set()

    @staticmethod
    def is_weak(ins: Instruction) -> bool:
        return NAME[ins.mnemonic] in ("SHL", "SHR", "SAR", "ROL", "ROR", "SAL") and ins.op1_kind == OpKind.REGISTER \
            or ins.has_rep_prefix or ins.has_repne_prefix

    def is_call(self, ins: Instruction) -> bool:
        return ins.flow_control in fl.CALLS

    def written(self, ins: Instruction) -> set[str]:
        return self.world.written(ins)

    def find_defined(self, given: frozenset[str]) -> dict[int, frozenset[str]]:
        entry = given | {"rsp", "rax"}
        lost = frozenset(CALLER_SAVED) | set(VECTORS)
        state = {self.function.start: entry}
        work = [self.function.start]
        while work:
            ip = work.pop()
            ins = self.code[ip]
            now = state[ip]
            now = (now - lost) | set(RESULTS) if self.is_call(ins) else now | self.written(ins)
            for target in self.function.following[ip]:
                known = state.get(target)
                merged = now if known is None else known | now
                if merged != known:
                    state[target] = merged
                    work.append(target)
        return state

    def local(self, name: str, kind: str) -> str:
        self.locals[name] = kind
        return name

    def register(self, name: str, ip: int | None = None) -> str:
        self.used.add(name)
        if ip is not None and name[0] != "y" and name not in self.defined.get(ip, ()):
            self.zeroed.add(name)
        return name

    def address(self, ins: Instruction) -> str:
        if ins.is_ip_rel_memory_operand:
            return self.world.data_address(ins.ip_rel_memory_address)
        parts = []
        if ins.memory_base != Register.NONE:
            if ins.memory_base not in GENERAL or GENERAL[ins.memory_base][1] != 64:
                raise Unsupported("32-bit address")
            parts.append(self.register(GENERAL[ins.memory_base][0], ins.ip))
        if ins.memory_index != Register.NONE:
            index = self.register(GENERAL[ins.memory_index][0], ins.ip)
            parts.append(index if ins.memory_index_scale == 1 else f"{index} * {ins.memory_index_scale}")
        displacement = ins.memory_displacement
        if displacement >= 1 << 63:
            displacement -= 1 << 64
        if displacement or not parts:
            parts.append(f"{displacement:#x}ull" if displacement >= 0 else f"-{-displacement:#x}ull")
        if ins.segment_prefix in SEGMENTS or ins.memory_segment in SEGMENTS:
            parts.insert(0, "c->fs")
        return " + ".join(parts).replace("+ -", "- ")

    def private(self, ins: Instruction) -> bool:
        return ins.memory_base in (Register.RSP, Register.RBP) and ins.memory_segment not in SEGMENTS

    def load(self, ins: Instruction, width: int, offset: int = 0) -> str:
        if ins.memory_segment in SEGMENTS and ins.memory_base == Register.NONE and ins.memory_index == Register.NONE \
                and ins.memory_displacement == 0 and width == 64:
            return "c->fs"
        at = self.address(ins) + (f" + {offset}" if offset else "")
        kind = {8: "8", 16: "16", 32: "32", 64: "64", 128: "V"}[width]
        order = "" if width == 128 else self.awaited.get(ins.ip, "S" if self.private(ins) else "")
        return f"L{order}{kind}({at})"

    def store(self, ins: Instruction, width: int, value: str, offset: int = 0) -> str:
        at = self.address(ins) + (f" + {offset}" if offset else "")
        kind = {8: "8", 16: "16", 32: "32", 64: "64", 128: "V"}[width]
        return f"S{'S' if self.private(ins) else ''}{kind}({at}, {value});"

    def width(self, ins: Instruction, k: int) -> int:
        kind = ins.op_kind(k)
        if kind == OpKind.REGISTER:
            register = ins.op_register(k)
            if register in GENERAL:
                return GENERAL[register][1]
            if register in HIGH:
                return 8
            return 128 if register in XMM else 256
        if kind == OpKind.MEMORY:
            return MemorySizeExt.size(ins.memory_size) * 8
        return 0

    def read(self, ins: Instruction, k: int, width: int = 0) -> str:
        kind = ins.op_kind(k)
        if kind == OpKind.REGISTER:
            register = ins.op_register(k)
            if register in HIGH:
                return f"(u8)({self.register(HIGH[register], ins.ip)} >> 8)"
            if register not in GENERAL:
                raise Unsupported("register")
            name, own = GENERAL[register]
            name = self.register(name, ins.ip)
            return name if own == 64 else f"(u{own}){name}"
        if kind == OpKind.MEMORY:
            return self.load(ins, width or self.width(ins, k))
        value = ins.immediate(k)
        bits = width or self.width(ins, 0)
        return f"{value & (1 << bits) - 1:#x}{'ull' if bits == 64 else 'u'}"

    def write(self, ins: Instruction, k: int, value: str) -> str:
        if ins.op_kind(k) == OpKind.MEMORY:
            return self.store(ins, self.width(ins, k), value)
        register = ins.op_register(k)
        if register in HIGH:
            name = self.register(HIGH[register], ins.ip)
            return f"{name} = ({name} & ~0xff00ull) | (u64)(u8)({value}) << 8;"
        name, width = GENERAL[register]
        if width == 64:
            return f"{self.register(name)} = {value};"
        if width == 32:
            return f"{self.register(name)} = (u32)({value});"
        name = self.register(name, ins.ip)
        return f"{name} = ({name} & ~{(1 << width) - 1:#x}ull) | (u{width})({value});"

    def vector(self, ins: Instruction, k: int, half: int = 0) -> str:
        if ins.op_kind(k) == OpKind.MEMORY:
            return self.load(ins, 128, 16 * half)
        register = ins.op_register(k)
        if register in XMM:
            return self.register(f"x{XMM[register]}", ins.ip)
        if register in YMM:
            return self.register(f"{'xy'[half]}{YMM[register]}", ins.ip)
        raise Unsupported("vector operand")

    def write_vector(self, ins: Instruction, k: int, value: str, half: int = 0) -> list[str]:
        if ins.op_kind(k) == OpKind.MEMORY:
            return [self.store(ins, 128, value, 16 * half)]
        register = ins.op_register(k)
        if register in YMM:
            return [f"{self.register('xy'[half] + str(YMM[register]))} = {value};"]
        number = XMM[register]
        lines = [f"{self.register(f'x{number}')} = {value};"]
        if number in self.uses_upper:
            lines.append(f"{self.register(f'y{number}')} = {ZERO};")
        return lines

    def halves(self, ins: Instruction) -> range:
        return range(2 if any(self.width(ins, k) == 256 for k in range(ins.op_count)) else 1)

    def scalar(self, ins: Instruction, k: int, double: bool) -> str:
        if ins.op_kind(k) == OpKind.MEMORY:
            return f"f64({self.load(ins, 64)})" if double else f"f32({self.load(ins, 32)})"
        name = self.vector(ins, k)
        return f"((VD){name})[0]" if double else f"{name}[0]"

    def same(self, ins: Instruction, i: int, k: int) -> bool:
        return ins.op_kind(i) == OpKind.REGISTER == ins.op_kind(k) and ins.op_register(i) == ins.op_register(k)

    def set_flags(self, ins: Instruction, setter: fl.Setter) -> list[str]:
        self.world.setters[ins.ip] = setter
        return [f"{self.local(name + 'f', 'bool')} = {setter.flags.get(name, '0')};" for name in sorted(self.plan.stored.get(ins.ip, ()))]

    def wants_flags(self, ins: Instruction) -> bool:
        return ins.ip in self.plan.captured or ins.ip in self.plan.stored

    def condition(self, ins: Instruction) -> str:
        source = self.plan.direct.get(ins.ip)
        if source is not None:
            return self.world.setters[source].condition(ins.condition_code)
        needed = fl.NEEDS[ins.condition_code]
        return fl.combine(ins.condition_code, {name: self.local(name + "f", "bool") for name in needed})

    def capture(self, ins: Instruction, prefix: str, kind: str, value: str) -> tuple[str, str]:
        name = self.local(f"{prefix}_{ins.ip:x}", kind)
        return name, f"{name} = {value};"

    def result_flags(self, r: str, width: int) -> dict[str, str]:
        return {"z": f"{r} == 0", "s": f"(i{width}){r} < 0", "p": f"PARITY({r})"}

    def subtract_setter(self, ins: Instruction, a: str, b: str, width: int) -> fl.Setter:
        r = f"(u{width})({a} - {b})"
        flags = {"c": f"{a} < {b}", "z": f"{a} == {b}", "s": f"(i{width}){r} < 0", "p": f"PARITY({r})",
                 "o": f"((({a} ^ {b}) & ({a} ^ {r})) >> {width - 1}) & 1"}
        conditions = {ConditionCode.BE: f"{a} <= {b}", ConditionCode.A: f"{a} > {b}", ConditionCode.AE: f"{a} >= {b}",
                      ConditionCode.L: f"(i{width}){a} < (i{width}){b}", ConditionCode.LE: f"(i{width}){a} <= (i{width}){b}",
                      ConditionCode.GE: f"(i{width}){a} >= (i{width}){b}", ConditionCode.G: f"(i{width}){a} > (i{width}){b}",
                      ConditionCode.NE: f"{a} != {b}"}
        return fl.Setter(ins.ip, flags, conditions)

    def add_setter(self, ins: Instruction, a: str, b: str, r: str, width: int) -> fl.Setter:
        flags = {"c": f"{r} < {a}", "o": f"((~({a} ^ {b}) & ({a} ^ {r})) >> {width - 1}) & 1"} | self.result_flags(r, width)
        return fl.Setter(ins.ip, flags)

    def logic_setter(self, ins: Instruction, r: str, width: int) -> fl.Setter:
        flags = {"c": "0", "o": "0"} | self.result_flags(r, width)
        conditions = {ConditionCode.L: f"(i{width}){r} < 0", ConditionCode.LE: f"(i{width}){r} <= 0",
                      ConditionCode.BE: f"{r} == 0"}
        return fl.Setter(ins.ip, flags, conditions)

    def arguments(self, ins: Instruction, rsp: str) -> str:
        target = self.direct_target(ins)
        known = self.passed.get(ins.ip, frozenset()) & self.world.needs.get(target, frozenset(PASSED))
        uses = self.world.uses.get(target, frozenset())
        general = [self.register(name) if name in known else "0" if name in uses else "U" for name in ARGUMENTS]
        vectors = [self.register(f"x{i}") if f"x{i}" in known else "UV" for i in range(8)]
        return ", ".join([*general, rsp, "c", *vectors])

    @staticmethod
    def direct_target(ins: Instruction) -> int | None:
        return None if ins.op0_kind in (OpKind.REGISTER, OpKind.MEMORY) else ins.near_branch_target

    def target(self, ins: Instruction) -> str:
        target = self.direct_target(ins)
        return f"((GuestFn *){self.read(ins, 0, 64)})" if target is None else self.world.callee(target)

    def call(self, ins: Instruction) -> list[str]:
        self.register("rsp")
        name = self.target(ins)
        lines = [f"r = {name}({self.arguments(ins, 'rsp - 8')});"]
        self.local("r", "Ret")
        if stops(ins, self.world.endless):
            return lines + ["__builtin_unreachable();"]
        return lines + [f"{self.register(part)} = r.{part};" for part in RESULTS]

    def tail(self, ins: Instruction) -> list[str]:
        self.register("rsp")
        return [f"{{ GUEST_NEAR(); __attribute__((musttail)) return {self.target(ins)}({self.arguments(ins, 'rsp')}); }}"]

    def leave(self, ip: int) -> list[str]:
        known = self.defined.get(ip, frozenset()) & self.world.answers.get(self.function.start, frozenset(RESULTS))
        parts = [f"q.{part} = {self.register(part)};" for part in RESULTS if part in known]
        return ["{ GUEST_NEAR(); Ret q; " + " ".join(parts) + " return q; }"]

    def translate(self, ins: Instruction) -> list[str]:
        kind = ins.flow_control
        name = NAME[ins.mnemonic]
        if kind == FlowControl.RETURN:
            if name != "RET" or ins.op_count:
                raise Unsupported(name)
            return self.leave(ins.ip)
        if kind in fl.CALLS:
            return self.call(ins)
        if kind == FlowControl.UNCONDITIONAL_BRANCH:
            target = ins.near_branch_target
            return [f"goto L_{target:x};"] if target in self.code else self.tail(ins)
        if kind == FlowControl.CONDITIONAL_BRANCH:
            target = ins.near_branch_target
            jump = f"goto L_{target:x};" if target in self.code else self.tail(ins)[0]
            return [f"if ({self.condition(ins)}) {jump}"]
        if kind == FlowControl.INDIRECT_BRANCH:
            table = self.function.tables.get(ins.ip)
            if table is None:
                return self.tail(ins)
            index = f"t_{table.load:x}"
            cases = " ".join(f"case {k}: goto L_{target:x};" for k, target in enumerate(table.targets))
            return [f"switch ({index}) {{ {cases} default: guest_trap(c, {ins.ip:#x}); }}"]
        if name in NOTHING:
            return []
        if name in FENCES:
            return [FENCES[name]]
        handler = HANDLERS.get(name)
        if handler:
            return handler(self, ins, name)
        if name.startswith("CMOV"):
            return conditional_move(self, ins, name)
        if name.startswith("SET"):
            return [self.write(ins, 0, f"({self.condition(ins)}) ? 1 : 0")]
        raise Unsupported(name)

    def run(self) -> str:
        function = self.function
        loads = {table.load: table for table in function.tables.values()}
        for ip in sorted(self.plan.captured):
            if ip in self.defined:
                try:
                    self.translate(self.code[ip])
                except Unsupported:
                    self.world.setters[ip] = fl.Setter(ip, dict.fromkeys("czsop", "0"))
        body = []
        for position, ip in enumerate(function.order):
            ins = self.code[ip]
            if ip in function.leaders:
                body.append(f"L_{ip:x}:;")
            if ip not in self.defined:
                continue
            if ip in loads:
                body.append(f"{self.local(f't_{ip:x}', 'u64')} = {self.register(loads[ip].index, ip)};")
            try:
                body.extend(self.translate(ins))
            except Unsupported as problem:
                self.world.unsupported[f"{problem}"].append(ip)
                body.append(f'guest_missing(c, {ip:#x}, "{problem}");')
            if not stops(ins, self.world.endless):
                following = ins.next_ip
                if following not in self.code:
                    body.append(f"guest_trap(c, {ip:#x});")
                elif position + 1 == len(function.order) or function.order[position + 1] != following:
                    body.append(f"goto L_{following:x};")
                    function.leaders.add(following)
        return self.wrap(body)

    def wrap(self, body: list[str]) -> str:
        arguments = [f"u64 {name}" for name in ARGUMENTS] + ["u64 rsp", "Thread *c"] + [f"V x{i}" for i in range(8)]
        head = [f"GUEST Ret {self.world.definition(self.function.start)}({', '.join(arguments)}) {{", "u64 U; V UV;"]
        own = set(ARGUMENTS) | {"rsp"} | {f"x{i}" for i in range(8)}
        for name in (*NAMES, *VECTORS, *UPPERS):
            if name not in self.used or name in own:
                continue
            start = " = 8" if name == "rax" else ""
            if name in self.zeroed and name != "rax":
                start = " = 0" if name in NAMES else f" = {ZERO}"
            head.append(f"{'u64' if name in NAMES else 'V'} {name}{start};")
        head.extend(f"{kind} {name};" for name, kind in sorted(self.locals.items()))
        head.append("GUEST_NEAR();")
        return "\n".join([*head, *body, "}"]) + "\n"


def conditional_move(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    other = f"(u32){e.register(GENERAL[ins.op0_register][0], ins.ip)}" if width == 32 else e.read(ins, 0)
    if ins.op1_kind == OpKind.MEMORY:
        return [f"{{ u{width} m = {e.read(ins, 1)}; {e.write(ins, 0, f'({e.condition(ins)}) ? m : {other}')} }}"]
    return [e.write(ins, 0, f"({e.condition(ins)}) ? {e.read(ins, 1)} : {other}")]


def move(e: Emitter, ins: Instruction, name: str) -> list[str]:
    return [e.write(ins, 0, e.read(ins, 1, e.width(ins, 0)))]


def swap_move(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    return [e.write(ins, 0, f"__builtin_bswap{width}({e.read(ins, 1)})")]


def zero_extend(e: Emitter, ins: Instruction, name: str) -> list[str]:
    return [e.write(ins, 0, e.read(ins, 1))]


def sign_extend(e: Emitter, ins: Instruction, name: str) -> list[str]:
    source, target = e.width(ins, 1), e.width(ins, 0)
    return [e.write(ins, 0, f"(u{target})(i{target})(i{source})({e.read(ins, 1)})")]


def address_of(e: Emitter, ins: Instruction, name: str) -> list[str]:
    if ins.is_ip_rel_memory_operand:
        return [e.write(ins, 0, e.world.address(ins.ip_rel_memory_address))]
    return [e.write(ins, 0, e.address(ins))]


def fetch(e: Emitter, ins: Instruction, name: str) -> list[str]:
    return [f"__builtin_prefetch((const void *)({e.address(ins)}), {FETCHES[name]});"]


def push(e: Emitter, ins: Instruction, name: str) -> list[str]:
    if ins.op0_kind == OpKind.REGISTER:
        value = e.register(GENERAL[ins.op0_register][0])
    elif ins.op0_kind == OpKind.MEMORY:
        value = e.read(ins, 0, 64)
    else:
        value = f"{ins.immediate(0) & (1 << 64) - 1:#x}ull"
    e.register("rsp")
    return [f"{{ u64 p = {value}; rsp -= 8; SS64(rsp, p); }}"]


def pop(e: Emitter, ins: Instruction, name: str) -> list[str]:
    e.register("rsp")
    if ins.op0_kind != OpKind.REGISTER:
        raise Unsupported("pop to memory")
    target = e.register(GENERAL[ins.op0_register][0])
    if target == "rsp":
        return ["rsp = LS64(rsp);"]
    return [f"{target} = LS64(rsp); rsp += 8;"]


def leave(e: Emitter, ins: Instruction, name: str) -> list[str]:
    e.register("rsp"), e.register("rbp", ins.ip)
    return ["rsp = rbp + 8; rbp = LS64(rsp - 8);"]


def arithmetic(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    sign = {"ADD": "+", "SUB": "-", "CMP": "-", "AND": "&", "TEST": "&", "OR": "|", "XOR": "^"}[name]
    store = name not in ("CMP", "TEST")
    if name in ("XOR", "SUB") and e.same(ins, 0, 1):
        setter = fl.Setter(ins.ip, {"c": "0", "z": "1", "s": "0", "o": "0", "p": "1"})
        return [e.write(ins, 0, "0"), *e.set_flags(ins, setter)]
    if ins.has_lock_prefix:
        return locked(e, ins, name, width)
    left, right = e.read(ins, 0), e.read(ins, 1, width)
    if not e.wants_flags(ins):
        return [e.write(ins, 0, f"{left} {sign} {right}")] if store else []
    kind = f"u{width}"
    lines = []
    if name in ("SUB", "CMP"):
        a, first = e.capture(ins, "a", kind, left)
        b, second = e.capture(ins, "b", kind, right)
        lines += [first, second]
        setter = e.subtract_setter(ins, a, b, width)
        if store:
            lines.append(e.write(ins, 0, f"{a} - {b}"))
    elif name == "ADD":
        a, first = e.capture(ins, "a", kind, left)
        b, second = e.capture(ins, "b", kind, right)
        r, third = e.capture(ins, "r", kind, f"{a} + {b}")
        lines += [first, second, third, e.write(ins, 0, r)]
        setter = e.add_setter(ins, a, b, r, width)
    else:
        r, first = e.capture(ins, "r", kind, left if name == "TEST" and e.same(ins, 0, 1) else f"{left} {sign} {right}")
        lines.append(first)
        setter = e.logic_setter(ins, r, width)
        if store:
            lines.append(e.write(ins, 0, r))
    return lines + e.set_flags(ins, setter)


def locked(e: Emitter, ins: Instruction, name: str, width: int) -> list[str]:
    kind = f"u{width}"
    value = "1" if name in ("INC", "DEC") else e.read(ins, 1, width)
    operation = {"ADD": "add", "INC": "add", "SUB": "sub", "DEC": "sub", "AND": "and", "OR": "or", "XOR": "xor"}[name]
    a, first = e.capture(ins, "a", kind, f"__atomic_fetch_{operation}(({kind} *)({e.address(ins)}), ({kind}){value}, __ATOMIC_SEQ_CST)")
    if not e.wants_flags(ins):
        return [first]
    b, second = e.capture(ins, "b", kind, value)
    sign = {"add": "+", "sub": "-", "and": "&", "or": "|", "xor": "^"}[operation]
    r, third = e.capture(ins, "r", kind, f"{a} {sign} {b}")
    if operation == "sub":
        setter = e.subtract_setter(ins, a, b, width)
    elif operation == "add":
        setter = e.add_setter(ins, a, b, r, width)
    else:
        setter = e.logic_setter(ins, r, width)
    if name in ("INC", "DEC"):
        setter.flags.pop("c")
        setter.conditions = {code: text for code, text in setter.conditions.items() if "c" not in fl.NEEDS[code]}
    return [first, second, third, *e.set_flags(ins, setter)]


def step(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    if ins.has_lock_prefix:
        return locked(e, ins, name, width)
    sign = "+" if name == "INC" else "-"
    if not e.wants_flags(ins):
        return [e.write(ins, 0, f"{e.read(ins, 0)} {sign} 1")]
    r, first = e.capture(ins, "r", f"u{width}", f"{e.read(ins, 0)} {sign} 1")
    limit = 1 << width - 1 if name == "INC" else (1 << width - 1) - 1
    setter = fl.Setter(ins.ip, {"o": f"{r} == {limit:#x}{'ull' if width == 64 else 'u'}"} | e.result_flags(r, width))
    return [first, e.write(ins, 0, r), *e.set_flags(ins, setter)]


def with_carry(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    kind = f"u{width}"
    carry = e.local("cf", "bool")
    if name == "SBB" and e.same(ins, 0, 1):
        r, first = e.capture(ins, "r", kind, f"({kind})0 - {carry}")
        setter = fl.Setter(ins.ip, {"c": r + " != 0", "o": "0"} | e.result_flags(r, width))
        return [first, e.write(ins, 0, r), *(e.set_flags(ins, setter) if e.wants_flags(ins) else [])]
    a, first = e.capture(ins, "a", kind, e.read(ins, 0))
    b, second = e.capture(ins, "b", kind, e.read(ins, 1, width))
    k, third = e.capture(ins, "k", "bool", carry)
    sign = "+" if name == "ADC" else "-"
    r, fourth = e.capture(ins, "r", kind, f"{a} {sign} {b} {sign} {k}")
    if name == "ADC":
        flags = {"c": f"{r} < {a} || ({k} && {r} == {a})", "o": f"((~({a} ^ {b}) & ({a} ^ {r})) >> {width - 1}) & 1"}
    else:
        flags = {"c": f"{a} < {b} || ({k} && {a} == {b})", "o": f"((({a} ^ {b}) & ({a} ^ {r})) >> {width - 1}) & 1"}
    setter = fl.Setter(ins.ip, flags | e.result_flags(r, width))
    return [first, second, third, fourth, e.write(ins, 0, r), *(e.set_flags(ins, setter) if e.wants_flags(ins) else [])]


def negate(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    if name == "NOT":
        return [e.write(ins, 0, f"~{e.read(ins, 0)}")]
    if not e.wants_flags(ins):
        return [e.write(ins, 0, f"0 - {e.read(ins, 0)}")]
    b, first = e.capture(ins, "b", f"u{width}", e.read(ins, 0))
    setter = e.subtract_setter(ins, f"(u{width})0", b, width)
    return [first, e.write(ins, 0, f"0 - {b}"), *e.set_flags(ins, setter)]


def shift(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    mask = 63 if width == 64 else 31
    kind = f"u{width}"
    if ins.op1_kind in IMMEDIATES:
        count = ins.immediate(1) & mask
        if count == 0:
            return [e.write(ins, 0, e.read(ins, 0))]
        n = str(count)
    else:
        n = f"({e.register('rcx', ins.ip)} & {mask})"
    wide = "u64" if width == 64 else "u32"
    left = e.read(ins, 0)
    if name in ("SHL", "SAL"):
        value = f"({wide}){left} << {n}"
    elif name == "SHR":
        value = f"({wide}){left} >> {n}"
    else:
        value = f"({kind})((i{max(width, 32)})(i{width}){left} >> {n})"
    if not e.wants_flags(ins):
        return [e.write(ins, 0, value)]
    a, first = e.capture(ins, "a", kind, left)
    k, second = e.capture(ins, "n", "u32", n)
    r, third = e.capture(ins, "r", kind, value.replace(left, a, 1))
    lines = [first, second, third, e.write(ins, 0, r)]
    if name in ("SHL", "SAL"):
        carry = f"{k} <= {width} && ({a} >> ({width} - {k})) & 1"
        overflow = f"((i{width}){r} < 0) != ({carry})"
    elif name == "SHR":
        carry, overflow = f"(({wide}){a} >> ({k} - 1)) & 1", f"(i{width}){a} < 0"
    else:
        carry, overflow = f"((i{max(width, 32)})(i{width}){a} >> ({k} - 1)) & 1", "0"
    setter = fl.Setter(ins.ip, {"c": carry, "o": overflow} | e.result_flags(r, width))
    stored = e.set_flags(ins, setter)
    if ins.ip in e.weak and stored:
        return lines + [f"if ({k}) {{ {' '.join(stored)} }}"]
    return lines + stored


def rotate(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    if e.wants_flags(ins):
        raise Unsupported(f"{name} flags")
    if ins.op1_kind in IMMEDIATES:
        n = str(ins.immediate(1) % width)
    else:
        n = f"({e.register('rcx', ins.ip)} & {width - 1})"
    left = e.read(ins, 0)
    there, back = ("<<", ">>") if name == "ROL" else (">>", "<<")
    return [e.write(ins, 0, f"(u{width})({left} {there} {n}) | (u{width})({left} {back} (({width} - {n}) & {width - 1}))")]


def double_shift(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    if e.wants_flags(ins) or width < 32:
        raise Unsupported(f"{name} flags")
    n = str(ins.immediate(2) & width - 1) if ins.op2_kind in IMMEDIATES else f"({e.register('rcx', ins.ip)} & {width - 1})"
    pair = "u128" if width == 64 else "u64"
    a, b = e.read(ins, 0), e.read(ins, 1)
    if name == "SHLD":
        return [e.write(ins, 0, f"(u{width})(((({pair}){a} << {width} | {b}) << {n}) >> {width})")]
    return [e.write(ins, 0, f"(u{width})((({pair}){b} << {width} | {a}) >> {n})")]


def multiply(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    signed = name == "IMUL"
    if ins.op_count == 1:
        a, d = e.register("rax", ins.ip), e.register("rdx")
        value = e.read(ins, 0)
        if width == 64:
            kind = "i128" if signed else "u128"
            product = f"({kind})({'i64' if signed else 'u64'}){a} * ({'i64' if signed else 'u64'}){value}"
            p, first = e.capture(ins, "p", kind, product)
            lines = [first, f"{a} = (u64){p};", f"{d} = (u64)((u128){p} >> 64);"]
            carry = f"{p} != (i128)(i64){p}" if signed else f"({p} >> 64) != 0"
        elif width == 32:
            kind = "i64" if signed else "u64"
            p, first = e.capture(ins, "p", kind, f"({kind})({'i' if signed else 'u'}32){a} * ({'i' if signed else 'u'}32){value}")
            lines = [first, f"{a} = (u32){p};", f"{d} = (u32)((u64){p} >> 32);"]
            carry = f"{p} != (i32){p}" if signed else f"({p} >> 32) != 0"
        elif width == 8:
            kind = "i16" if signed else "u16"
            p, first = e.capture(ins, "p", kind, f"({kind})({kind[0]}8){a} * ({kind[0]}8){value}")
            lines = [first, f"{a} = ({a} & ~0xffffull) | (u16){p};"]
            carry = f"{p} != (i8){p}" if signed else f"({p} >> 8) != 0"
        else:
            raise Unsupported(f"{name} {width}")
    else:
        left, right = (e.read(ins, 1), e.read(ins, 2, width)) if ins.op_count == 3 else (e.read(ins, 0), e.read(ins, 1))
        if not e.wants_flags(ins):
            return [e.write(ins, 0, f"{left} * {right}" if width >= 32 else f"(u32){left} * (u32){right}")]
        wide = {64: "i128", 32: "i64", 16: "i32"}[width]
        p, first = e.capture(ins, "p", wide, f"({wide})(i{width}){left} * (i{width}){right}")
        lines = [first, e.write(ins, 0, f"(u{width}){p}")]
        carry = f"{p} != (i{width}){p}"
    setter = fl.Setter(ins.ip, {"c": carry, "o": carry})
    return lines + (e.set_flags(ins, setter) if e.wants_flags(ins) else [])


def divide(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    value = e.read(ins, 0)
    a, d = e.register("rax", ins.ip), e.register("rdx", ins.ip) if width > 8 else ""
    if width == 64:
        return [f"idiv64(&{a}, &{d}, (i64){value});" if name == "IDIV" else f"div64(&{a}, &{d}, {value});"]
    kind = "i" if name == "IDIV" else "u"
    if width == 32:
        return [f"{{ {kind}64 n = ({kind}64)({d} << 32 | (u32){a}), m = ({kind}32){value}; "
                f"{a} = (u32)(n / m); {d} = (u32)(n % m); }}"]
    if width == 8:
        return [f"{{ {kind}32 n = ({kind}16){a}, m = ({kind}8){value}; "
                f"{a} = ({a} & ~0xffffull) | (u8)(n / m) | (u16)((u8)(n % m) << 8); }}"]
    return [f"{{ {kind}32 n = ({kind}32)((u32){d} << 16 | (u16){a}), m = ({kind}16){value}; "
            f"{a} = ({a} & ~0xffffull) | (u16)(n / m); {d} = ({d} & ~0xffffull) | (u16)(n % m); }}"]


def widen(e: Emitter, ins: Instruction, name: str) -> list[str]:
    a = e.register("rax", ins.ip)
    if name == "CDQ":
        return [f"{e.register('rdx')} = (u32)((i32){a} >> 31);"]
    if name == "CQO":
        return [f"{e.register('rdx')} = (u64)((i64){a} >> 63);"]
    if name == "CDQE":
        return [f"{a} = (u64)(i64)(i32){a};"]
    if name == "CWDE":
        return [f"{a} = (u32)(i32)(i16){a};"]
    if name == "CBW":
        return [f"{a} = ({a} & ~0xffffull) | (u16)(i16)(i8){a};"]
    d = e.register("rdx", ins.ip)
    return [f"{d} = ({d} & ~0xffffull) | (u16)((i16){a} >> 15);"]


def exchange(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    kind = f"u{width}"
    memory = next((k for k in range(2) if ins.op_kind(k) == OpKind.MEMORY), None)
    if memory is None:
        return [f"{{ {kind} m = {e.read(ins, 0)}, n = {e.read(ins, 1)}; {e.write(ins, 0, 'n')} {e.write(ins, 1, 'm')} }}"]
    other = 1 - memory
    return [f"{{ {kind} m = __atomic_exchange_n(({kind} *)({e.address(ins)}), {e.read(ins, other)}, __ATOMIC_SEQ_CST); "
            f"{e.write(ins, other, 'm')} }}"]


def exchange_add(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    kind = f"u{width}"
    b, first = e.capture(ins, "b", kind, e.read(ins, 1))
    if ins.op0_kind == OpKind.MEMORY and ins.has_lock_prefix:
        a, second = e.capture(ins, "a", kind, f"__atomic_fetch_add(({kind} *)({e.address(ins)}), {b}, __ATOMIC_SEQ_CST)")
        lines = [first, second]
    else:
        a, second = e.capture(ins, "a", kind, e.read(ins, 0))
        lines = [first, second, e.write(ins, 0, f"{a} + {b}")]
    lines.append(e.write(ins, 1, a))
    if e.wants_flags(ins):
        r, third = e.capture(ins, "r", kind, f"{a} + {b}")
        lines += [third, *e.set_flags(ins, e.add_setter(ins, a, b, r, width))]
    return lines


def compare_exchange(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    kind = f"u{width}"
    accumulator = e.register("rax", ins.ip)
    a, first = e.capture(ins, "a", kind, f"({kind}){accumulator}")
    b, second = e.capture(ins, "b", kind, a)
    value = e.read(ins, 1)
    if ins.op0_kind != OpKind.MEMORY:
        raise Unsupported("cmpxchg register")
    lines = [first, second, f"__atomic_compare_exchange_n(({kind} *)({e.address(ins)}), &{b}, {value}, false, "
                            "__ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);"]
    if width == 64:
        lines.append(f"{accumulator} = {b};")
    elif width == 32:
        lines.append(f"if ({a} != {b}) {accumulator} = {b};")
    else:
        lines.append(f"{accumulator} = ({accumulator} & ~{(1 << width) - 1:#x}ull) | {b};")
    if e.wants_flags(ins):
        lines += e.set_flags(ins, e.subtract_setter(ins, a, b, width))
    return lines


def compare_exchange_pair(e: Emitter, ins: Instruction, name: str) -> list[str]:
    registers = [e.register(n, ins.ip) for n in ("rax", "rdx", "rbx", "rcx")]
    z, first = e.capture(ins, "z", "bool", f"cas128({e.address(ins)}, &{registers[0]}, &{registers[1]}, {registers[2]}, {registers[3]})")
    return [first, *(e.set_flags(ins, fl.Setter(ins.ip, {"z": z})) if e.wants_flags(ins) else [])]


def bit_test(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    if ins.op0_kind == OpKind.MEMORY and ins.op1_kind == OpKind.REGISTER:
        raise Unsupported(f"{name} memory")
    a, first = e.capture(ins, "a", f"u{width}", e.read(ins, 0))
    n = str(ins.immediate(1) % width) if ins.op1_kind in IMMEDIATES else f"({e.read(ins, 1)} & {width - 1})"
    c, second = e.capture(ins, "c", "bool", f"({a} >> {n}) & 1")
    lines = [first, second]
    one = f"((u{max(width, 32)})1 << {n})"
    if name != "BT":
        lines.append(e.write(ins, 0, {"BTS": f"{a} | {one}", "BTR": f"{a} & ~{one}", "BTC": f"{a} ^ {one}"}[name]))
    return lines + (e.set_flags(ins, fl.Setter(ins.ip, {"c": c})) if e.wants_flags(ins) else [])


def bit_extract(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    kind = f"u{width}"
    a, first = e.capture(ins, "a", kind, e.read(ins, 1))
    lines = [first]
    if name == "ANDN":
        r, line = e.capture(ins, "r", kind, f"~{a} & {e.read(ins, 2)}")
        flags = {"c": "0", "o": "0"} | e.result_flags(r, width)
    elif name == "BEXTR":
        k, control = e.capture(ins, "k", "u32", f"(u32){e.read(ins, 2)}")
        lines.append(control)
        start, size = f"({k} & 0xff)", f"(({k} >> 8) & 0xff)"
        r, line = e.capture(ins, "r", kind, f"({start} < {width} ? {a} >> {start} : 0) & ({size} < {width} ? (({kind})1 << {size}) - 1 : ~({kind})0)")
        flags = {"c": "0", "o": "0"} | e.result_flags(r, width)
    else:
        text = {"BLSI": f"{a} & (0 - {a})", "BLSR": f"{a} & ({a} - 1)", "BLSMSK": f"{a} ^ ({a} - 1)"}[name]
        r, line = e.capture(ins, "r", kind, text)
        flags = {"c": f"{a} != 0" if name == "BLSI" else f"{a} == 0", "o": "0"} | e.result_flags(r, width)
    lines += [line, e.write(ins, 0, r)]
    return lines + (e.set_flags(ins, fl.Setter(ins.ip, flags)) if e.wants_flags(ins) else [])


def bit_count(e: Emitter, ins: Instruction, name: str) -> list[str]:
    width = e.width(ins, 0)
    if width == 16:
        a, first = e.capture(ins, "a", "u16", e.read(ins, 1))
        if name == "LZCNT":
            r, second = e.capture(ins, "r", "u32", f"{a} ? __builtin_clz({a}) - 16 : 16")
            setter = fl.Setter(ins.ip, {"z": f"{r} == 0", "c": f"{a} == 0"})
        elif name == "POPCNT":
            r, second = e.capture(ins, "r", "u32", f"__builtin_popcount({a})")
            setter = fl.Setter(ins.ip, {"z": f"{a} == 0", "c": "0", "s": "0", "o": "0", "p": "0"})
        else:
            raise Unsupported(f"{name} 16")
        lines = [first, second, e.write(ins, 0, r)]
        return lines + (e.set_flags(ins, setter) if e.wants_flags(ins) else [])
    long = "ll" if width == 64 else ""
    a, first = e.capture(ins, "a", f"u{width}", e.read(ins, 1))
    if name == "POPCNT":
        r, second = e.capture(ins, "r", "u32", f"__builtin_popcount{long}({a})")
        flags = {"z": f"{a} == 0", "c": "0", "s": "0", "o": "0", "p": "0"}
    elif name in ("LZCNT", "TZCNT"):
        r, second = e.capture(ins, "r", "u32", f"{a} ? __builtin_{'clz' if name == 'LZCNT' else 'ctz'}{long}({a}) : {width}")
        flags = {"z": f"{r} == 0", "c": f"{a} == 0"}
    else:
        r, second = e.capture(ins, "r", "u32", f"__builtin_ctz{long}({a})" if name == "BSF" else f"{width - 1} - __builtin_clz{long}({a})")
        flags = {"z": f"{a} == 0"}
        lines = [first, f"if ({a}) {{ {second} {e.write(ins, 0, r)} }}"]
        return lines + (e.set_flags(ins, fl.Setter(ins.ip, flags)) if e.wants_flags(ins) else [])
    lines = [first, second, e.write(ins, 0, r)]
    return lines + (e.set_flags(ins, fl.Setter(ins.ip, flags)) if e.wants_flags(ins) else [])


def byte_swap(e: Emitter, ins: Instruction, name: str) -> list[str]:
    return [e.write(ins, 0, f"__builtin_bswap{e.width(ins, 0)}({e.read(ins, 0)})")]


def carry_flag(e: Emitter, ins: Instruction, name: str) -> list[str]:
    if not e.wants_flags(ins):
        return []
    return e.set_flags(ins, fl.Setter(ins.ip, {"c": {"STC": "1", "CLC": "0", "CMC": "!cf"}[name]}))


PACKED_FLAGS = {"c": 0, "p": 2, "z": 6, "s": 7, "o": 11}


def flag_word(e: Emitter, ins: Instruction, name: str) -> list[str]:
    kept = [flag for flag in PACKED_FLAGS if name in ("PUSHFQ", "POPFQ") or flag != "o"]
    word = " | ".join(f"(u64){e.local(flag + 'f', 'bool')} << {PACKED_FLAGS[flag]}" for flag in kept)
    if name == "PUSHFQ":
        e.register("rsp")
        return [f"rsp -= 8; SS64(rsp, 2 | {word});"]
    if name == "LAHF":
        a = e.register("rax", ins.ip)
        return [f"{a} = ({a} & ~0xff00ull) | (2 | {word}) << 8;"]
    source = "LS64(rsp)" if name == "POPFQ" else f"({e.register('rax', ins.ip)} >> 8)"
    w, first = e.capture(ins, "w", "u64", source)
    setter = fl.Setter(ins.ip, {flag: f"({w} >> {PACKED_FLAGS[flag]}) & 1" for flag in kept})
    after = [f"{e.register('rsp')} += 8;"] if name == "POPFQ" else []
    return [first, *after, *(e.set_flags(ins, setter) if e.wants_flags(ins) else [])]


def strings(e: Emitter, ins: Instruction, name: str) -> list[str]:
    size = {"B": 1, "W": 2, "D": 4, "Q": 8}[name[-1]]
    kind = f"u{size * 8}p"
    if name.startswith("LODS"):
        source = e.register("rsi", ins.ip)
        value = f"*(const {kind} *){source}"
        a = e.register("rax", ins.ip)
        keep = f"({a} & ~{(1 << size * 8) - 1:#x}ull) | {value}" if size < 4 else value
        return [f"{a} = {keep}; {source} += {size};"]
    target = e.register("rdi", ins.ip)
    if name.startswith("MOVS"):
        source = e.register("rsi", ins.ip)
        one = f"*({kind} *){target} = *(const {kind} *){source}; {target} += {size}; {source} += {size};"
    else:
        one = f"*({kind} *){target} = (u{size * 8}){e.register('rax', ins.ip)}; {target} += {size};"
    if ins.has_rep_prefix:
        count = e.register("rcx", ins.ip)
        return [f"for (; {count}; --{count}) {{ {one} }}"]
    return [one]


def interrupt(e: Emitter, ins: Instruction, name: str) -> list[str]:
    if name == "UD2":
        return [f"guest_trap(c, {ins.ip:#x});"]
    return [f"guest_int(c, {ins.ip:#x}, {ins.immediate(0) if name == 'INT' else 3});"]


def clock(e: Emitter, ins: Instruction, name: str) -> list[str]:
    extra = f" {e.register('rcx')} = 0;" if name == "RDTSCP" else ""
    return [f"{{ u64 t = guest_tsc(); {e.register('rax')} = (u32)t; {e.register('rdx')} = t >> 32;{extra} }}"]


def packed(e: Emitter, ins: Instruction, name: str) -> list[str]:
    lines = []
    for half in e.halves(ins):
        if e.same(ins, 1, 2) and name in ("VXORPS", "VXORPD", "VPXOR"):
            lines += e.write_vector(ins, 0, ZERO, half)
            continue
        a, b = e.vector(ins, 1, half), e.vector(ins, 2, half)
        if ins.op2_kind == OpKind.MEMORY:
            values = e.write_vector(ins, 0, PACKED[name].format(a=a, b="m"), half)
            lines.append(f"{{ V m = {b}; {' '.join(values)} }}")
        else:
            lines += e.write_vector(ins, 0, PACKED[name].format(a=a, b=b), half)
    return lines


def unary(e: Emitter, ins: Instruction, name: str) -> list[str]:
    lines = []
    for half in e.halves(ins):
        values = e.write_vector(ins, 0, UNARY[name].format(a="m"), half)
        lines.append(f"{{ V m = {e.vector(ins, 1, half)}; {' '.join(values)} }}")
    return lines


def scalar_operation(e: Emitter, ins: Instruction, name: str) -> list[str]:
    double = name.endswith("SD")
    kind = "double" if double else "float"
    text = SCALAR[name[1:4]].format(a="a", b="b")
    values = e.write_vector(ins, 0, f"v_{'d' if double else 'f'}({e.vector(ins, 1)}, {text})")
    return [f"{{ {kind} a = {e.scalar(ins, 1, double)}, b = {e.scalar(ins, 2, double)}; {' '.join(values)} }}"]


def scalar_unary(e: Emitter, ins: Instruction, name: str) -> list[str]:
    double = name.endswith("SD")
    text = {"VSQRTSS": "__builtin_sqrtf(b)", "VSQRTSD": "__builtin_sqrt(b)", "VRCPSS": "s_rcp(b)", "VRSQRTSS": "s_rsqrt(b)"}.get(name)
    if text is None:
        mode = ins.immediate(3) & 7
        suffix = "" if double else "f"
        text = {0: f"__builtin_roundeven{suffix}(b)", 1: f"__builtin_floor{suffix}(b)", 2: f"__builtin_ceil{suffix}(b)",
                3: f"__builtin_trunc{suffix}(b)"}.get(mode, f"__builtin_nearbyint{suffix}(b)")
    values = e.write_vector(ins, 0, f"v_{'d' if double else 'f'}({e.vector(ins, 1)}, {text})")
    return [f"{{ {'double' if double else 'float'} b = {e.scalar(ins, 2, double)}; {' '.join(values)} }}"]


def round_packed(e: Emitter, ins: Instruction, name: str) -> list[str]:
    function = {0: "vrndnq", 1: "vrndmq", 2: "vrndpq", 3: "vrndq"}.get(ins.immediate(2) & 7, "vrndiq")
    wide = name.endswith("PD")
    lines = []
    for half in e.halves(ins):
        kind, suffix = ("float64x2_t", "f64") if wide else ("float32x4_t", "f32")
        lines += e.write_vector(ins, 0, f"(V){function}_{suffix}(({kind}){e.vector(ins, 1, half)})", half)
    return lines


def compare_scalars(e: Emitter, ins: Instruction, name: str) -> list[str]:
    if not e.wants_flags(ins):
        return []
    double = name.endswith("SD")
    kind = "double" if double else "float"
    a, first = e.capture(ins, "a", kind, e.scalar(ins, 0, double))
    b, second = e.capture(ins, "b", kind, e.scalar(ins, 1, double))
    flags = {"z": f"!({a} < {b} || {a} > {b})", "p": f"{a} != {a} || {b} != {b}", "c": f"!({a} >= {b})", "o": "0", "s": "0"}
    conditions = {ConditionCode.A: f"{a} > {b}", ConditionCode.AE: f"{a} >= {b}", ConditionCode.BE: f"!({a} > {b})",
                  ConditionCode.NE: f"({a} < {b} || {a} > {b})"}
    return [first, second, *e.set_flags(ins, fl.Setter(ins.ip, flags, conditions))]


def compare_packed(e: Emitter, ins: Instruction, name: str) -> list[str]:
    code = ins.immediate(3) & 15
    kind = "VD" if name.endswith("PD") else "V"
    lines = []
    for half in e.halves(ins):
        text = COMPARES[code].format(a="a", b="b")
        values = e.write_vector(ins, 0, f"(V)({text})", half)
        lines.append(f"{{ {kind} a = ({kind}){e.vector(ins, 1, half)}, b = ({kind}){e.vector(ins, 2, half)}; {' '.join(values)} }}")
    return lines


def compare_lane(e: Emitter, ins: Instruction, name: str) -> list[str]:
    code = ins.immediate(3) & 15
    double = name.endswith("SD")
    kind = "double" if double else "float"
    text = {0: "a == b", 1: "a < b", 2: "a <= b", 3: "a != a || b != b", 4: "a != b", 5: "!(a < b)", 6: "!(a <= b)",
            7: "a == a && b == b", 8: "!(a < b || a > b)", 9: "!(a >= b)", 10: "!(a > b)", 11: "0", 12: "a < b || a > b",
            13: "a >= b", 14: "a > b", 15: "1"}[code]
    value = f"f64(({text}) ? ~0ull : 0)" if double else f"f32(({text}) ? ~0u : 0)"
    values = e.write_vector(ins, 0, f"v_{'d' if double else 'f'}({e.vector(ins, 1)}, {value})")
    return [f"{{ {kind} a = {e.scalar(ins, 1, double)}, b = {e.scalar(ins, 2, double)}; {' '.join(values)} }}"]


def to_integer(e: Emitter, ins: Instruction, name: str) -> list[str]:
    double = "SD2" in name
    width = e.width(ins, 0)
    value = e.scalar(ins, 1, double)
    if not name.startswith("VCVTT"):
        value = f"__builtin_roundeven{'' if double else 'f'}({value})"
    return [e.write(ins, 0, f"cvt{'d' if double else ''}_i{width}({value})")]


def from_integer(e: Emitter, ins: Instruction, name: str) -> list[str]:
    double = name == "VCVTSI2SD"
    width = e.width(ins, 2)
    value = f"({'double' if double else 'float'})(i{width}){e.read(ins, 2)}"
    return e.write_vector(ins, 0, f"v_{'d' if double else 'f'}({e.vector(ins, 1)}, {value})")


def change_precision(e: Emitter, ins: Instruction, name: str) -> list[str]:
    if name == "VCVTSS2SD":
        return e.write_vector(ins, 0, f"v_d({e.vector(ins, 1)}, (double){e.scalar(ins, 2, False)})")
    return e.write_vector(ins, 0, f"v_f({e.vector(ins, 1)}, (float){e.scalar(ins, 2, True)})")


def packed_precision(e: Emitter, ins: Instruction, name: str) -> list[str]:
    if name == "VCVTTPD2DQ":
        if e.width(ins, 1) == 256:
            text = "(V)(VU){cvtd_i32(m[0]), cvtd_i32(m[1]), cvtd_i32(n[0]), cvtd_i32(n[1])}"
            return [f"{{ VD m = (VD){e.vector(ins, 1, 0)}, n = (VD){e.vector(ins, 1, 1)}; {' '.join(e.write_vector(ins, 0, text))} }}"]
        return e.write_vector(ins, 0, f"v_cvtd_i32({e.vector(ins, 1)})")
    if name == "VCVTPD2PS":
        halves = (e.vector(ins, 1, 0), e.vector(ins, 1, 1) if e.width(ins, 1) == 256 else ZERO)
        text = "(V){(float)m[0], (float)m[1], (float)n[0], (float)n[1]}"
        return [f"{{ VD m = (VD){halves[0]}, n = (VD){halves[1]}; {' '.join(e.write_vector(ins, 0, text))} }}"]
    if e.width(ins, 0) == 256:
        if name != "VCVTPH2PS":
            raise Unsupported(f"{name} 256")
        lines = e.write_vector(ins, 0, "v_half(m)", 0) + e.write_vector(ins, 0, "v_half(SHUFFLE(m, m, 2, 3, 2, 3))", 1)
        return [f"{{ V m = {e.vector(ins, 1)}; {' '.join(lines)} }}"]
    source = f"v_low64({e.load(ins, 64)})" if ins.op1_kind == OpKind.MEMORY else e.vector(ins, 1)
    if name == "VCVTPS2PD":
        return [f"{{ V m = {source}; {' '.join(e.write_vector(ins, 0, '(V)(VD){m[0], m[1]}'))} }}"]
    if name == "VCVTDQ2PD":
        return [f"{{ VI m = (VI){source}; {' '.join(e.write_vector(ins, 0, '(V)(VD){m[0], m[1]}'))} }}"]
    return e.write_vector(ins, 0, f"v_half({source})")


def move_vector(e: Emitter, ins: Instruction, name: str) -> list[str]:
    lines = []
    for half in e.halves(ins):
        lines += e.write_vector(ins, 0, e.vector(ins, 1, half), half)
    return lines


def move_scalar(e: Emitter, ins: Instruction, name: str) -> list[str]:
    double = name == "VMOVSD"
    bits = 64 if double else 32
    if ins.op0_kind == OpKind.MEMORY:
        source = e.vector(ins, 1)
        return [e.store(ins, bits, f"((VQ){source})[0]" if double else f"((VU){source})[0]")]
    if ins.op1_kind == OpKind.MEMORY:
        return e.write_vector(ins, 0, f"v_low{bits}({e.load(ins, bits)})")
    a, b = e.vector(ins, 1), e.vector(ins, 2)
    return e.write_vector(ins, 0, f"SHUFFLE({b}, {a}, 0, {'1, 6, 7' if double else '5, 6, 7'})")


def move_general(e: Emitter, ins: Instruction, name: str) -> list[str]:
    bits = 64 if name == "VMOVQ" else 32
    kind = "VQ" if bits == 64 else "VU"
    if ins.op0_kind == OpKind.REGISTER and ins.op0_register in XMM:
        if ins.op1_kind == OpKind.REGISTER and ins.op1_register in XMM:
            return e.write_vector(ins, 0, f"v_low64(((VQ){e.vector(ins, 1)})[0])")
        return e.write_vector(ins, 0, f"v_low{e.width(ins, 1)}({e.read(ins, 1)})")
    width = e.width(ins, 0)
    kind = "VQ" if width == 64 else "VU"
    return [e.write(ins, 0, f"(({kind}){e.vector(ins, 1)})[0]")]


def move_half(e: Emitter, ins: Instruction, name: str) -> list[str]:
    high = "H" in name[4:6]
    if name == "VMOVHLPS":
        return e.write_vector(ins, 0, f"SHUFFLE({e.vector(ins, 2)}, {e.vector(ins, 1)}, 2, 3, 6, 7)")
    if name == "VMOVLHPS":
        return e.write_vector(ins, 0, f"SHUFFLE({e.vector(ins, 1)}, {e.vector(ins, 2)}, 0, 1, 4, 5)")
    if ins.op0_kind == OpKind.MEMORY:
        return [e.store(ins, 64, f"((VQ){e.vector(ins, 1)})[{int(high)}]")]
    a, value = e.vector(ins, 1), f"v_low64({e.load(ins, 64)})"
    return e.write_vector(ins, 0, f"SHUFFLE({a}, {value}, 0, 1, 4, 5)" if high else f"SHUFFLE({value}, {a}, 0, 1, 6, 7)")


def duplicate(e: Emitter, ins: Instruction, name: str) -> list[str]:
    if name == "VMOVDDUP":
        if e.width(ins, 0) == 256:
            return [line for half in (0, 1) for line in
                    e.write_vector(ins, 0, f"SHUFFLE({e.vector(ins, 1, half)}, {e.vector(ins, 1, half)}, 0, 1, 0, 1)", half)]
        source = f"v_low64({e.load(ins, 64)})" if ins.op1_kind == OpKind.MEMORY else e.vector(ins, 1)
        return e.write_vector(ins, 0, f"SHUFFLE({source}, {source}, 0, 1, 0, 1)")
    if name == "VBROADCASTF128":
        return [f"{{ V m = {e.load(ins, 128)}; {' '.join(e.write_vector(ins, 0, 'm', 0) + e.write_vector(ins, 0, 'm', 1))} }}"]
    if name == "VBROADCASTSD":
        value, kind = f"{e.load(ins, 64)}", "(V)(VQ){m, m}"
        width = "u64"
    else:
        value, kind = f"{e.load(ins, 32)}", "(V)(VU){m, m, m, m}"
        width = "u32"
    lines = [line for half in e.halves(ins) for line in e.write_vector(ins, 0, kind, half)]
    return [f"{{ {width} m = {value}; {' '.join(lines)} }}"]


def shuffle(e: Emitter, ins: Instruction, name: str) -> list[str]:
    lines = []
    three = ins.op_count == 4
    control = ins.op_count - 1
    if ins.op_kind(control) not in IMMEDIATES:
        function = "v_permild" if name == "VPERMILPD" else "v_permil"
        for half in e.halves(ins):
            lines += e.write_vector(ins, 0, f"{function}({e.vector(ins, 1, half)}, {e.vector(ins, 2, half)})", half)
        return lines
    value = ins.immediate(control)
    for half in e.halves(ins):
        a = e.vector(ins, 1, half)
        b = e.vector(ins, 2, half) if three else "m"
        if name in ("VPERMILPD", "VSHUFPD"):
            low, high = value >> 2 * half & 1, value >> 2 * half + 1 & 1
            start = 4 if three else 0
            order = f"{2 * low}, {2 * low + 1}, {start + 2 * high}, {start + 2 * high + 1}"
        else:
            start = 4 if three else 0
            picks = [value >> 2 * k & 3 for k in range(4)]
            order = f"{picks[0]}, {picks[1]}, {start + picks[2]}, {start + picks[3]}"
        if three:
            lines += e.write_vector(ins, 0, f"SHUFFLE({a}, {b}, {order})", half)
        else:
            lines.append(f"{{ V m = {a}; {' '.join(e.write_vector(ins, 0, f'SHUFFLE(m, m, {order})', half))} }}")
    return lines


def shuffle_words(e: Emitter, ins: Instruction, name: str) -> list[str]:
    value = ins.immediate(2)
    picks = [value >> 2 * k & 3 for k in range(4)]
    order = picks + [4, 5, 6, 7] if name == "VPSHUFLW" else [0, 1, 2, 3] + [4 + p for p in picks]
    text = f"(V)SHUFFLE(m, m, {', '.join(map(str, order))})"
    return [f"{{ VH m = (VH){e.vector(ins, 1)}; {' '.join(e.write_vector(ins, 0, text))} }}"]


def blend(e: Emitter, ins: Instruction, name: str) -> list[str]:
    value = ins.immediate(3)
    lines = []
    for half in e.halves(ins):
        a, b = e.vector(ins, 1, half), e.vector(ins, 2, half)
        if name == "VPBLENDW":
            order = ", ".join(str(k + 8 * (value >> k & 1)) for k in range(8))
            lines += e.write_vector(ins, 0, f"(V)SHUFFLE((VH){a}, (VH){b}, {order})", half)
            continue
        if name == "VBLENDPD":
            part = value >> 2 * half
            bits = [part & 1, part & 1, part >> 1 & 1, part >> 1 & 1]
        else:
            bits = [value >> 4 * half + k & 1 for k in range(4)]
        order = ", ".join(str(k + 4 * bit) for k, bit in enumerate(bits))
        lines += e.write_vector(ins, 0, f"SHUFFLE({a}, {b}, {order})", half)
    return lines


def blend_variable(e: Emitter, ins: Instruction, name: str) -> list[str]:
    function = {"VBLENDVPS": "v_signs", "VBLENDVPD": "v_signsd", "VPBLENDVB": "v_signsb"}[name]
    lines = []
    for half in e.halves(ins):
        lines += e.write_vector(ins, 0, f"{function}({e.vector(ins, 3, half)}, {e.vector(ins, 2, half)}, {e.vector(ins, 1, half)})", half)
    return lines


def insert_lane(e: Emitter, ins: Instruction, name: str) -> list[str]:
    value = ins.immediate(3)
    if name == "VINSERTPS":
        lane = value >> 4 & 3
        source = f"f32({e.load(ins, 32)})" if ins.op2_kind == OpKind.MEMORY else f"{e.vector(ins, 2)}[{value >> 6}]"
        lines = [f"V m = {e.vector(ins, 1)};", f"m[{lane}] = {source};"]
        lines += [f"m[{k}] = 0;" for k in range(4) if value >> k & 1]
        return ["{ " + " ".join(lines + e.write_vector(ins, 0, "m")) + " }"]
    kind, count, bits = {"VPINSRB": ("VB", 16, 8), "VPINSRW": ("VH", 8, 16), "VPINSRD": ("VU", 4, 32), "VPINSRQ": ("VQ", 2, 64)}[name]
    source = e.read(ins, 2, bits)
    return [f"{{ {kind} m = ({kind}){e.vector(ins, 1)}; m[{value % count}] = (u{bits}){source}; {' '.join(e.write_vector(ins, 0, '(V)m'))} }}"]


def extract_lane(e: Emitter, ins: Instruction, name: str) -> list[str]:
    value = ins.immediate(2)
    kind, count = {"VPEXTRB": ("VB", 16), "VPEXTRW": ("VH", 8), "VPEXTRD": ("VU", 4), "VPEXTRQ": ("VQ", 2), "VEXTRACTPS": ("VU", 4)}[name]
    return [e.write(ins, 0, f"(({kind}){e.vector(ins, 1)})[{value % count}]")]


def halves_move(e: Emitter, ins: Instruction, name: str) -> list[str]:
    if name in ("VINSERTF128", "VINSERTI128"):
        high = ins.immediate(3) & 1
        value = e.vector(ins, 2)
        low_part, high_part = e.vector(ins, 1, 0), e.vector(ins, 1, 1)
        first = f"V m = {value}, n = {low_part if high else high_part};"
        parts = ("n", "m") if high else ("m", "n")
        return ["{ " + first + " " + " ".join(e.write_vector(ins, 0, parts[0], 0) + e.write_vector(ins, 0, parts[1], 1)) + " }"]
    if name in ("VEXTRACTF128", "VEXTRACTI128"):
        return e.write_vector(ins, 0, e.vector(ins, 1, ins.immediate(2) & 1))
    value = ins.immediate(3)

    def pick(control: int) -> str:
        return ZERO if control & 8 else e.vector(ins, 1 + (control >> 1 & 1), control & 1)

    lines = e.write_vector(ins, 0, "m", 0) + e.write_vector(ins, 0, "n", 1)
    return [f"{{ V m = {pick(value)}, n = {pick(value >> 4)}; {' '.join(lines)} }}"]


def dot(e: Emitter, ins: Instruction, name: str) -> list[str]:
    fn = "v_dotd" if name == "VDPPD" else "v_dot"
    lines = []
    for half in e.halves(ins):
        lines += e.write_vector(ins, 0, f"{fn}({e.vector(ins, 1, half)}, {e.vector(ins, 2, half)}, {ins.immediate(3)})", half)
    return lines


def mask_bits(e: Emitter, ins: Instruction, name: str) -> list[str]:
    function = {"VMOVMSKPS": "v_mask32", "VMOVMSKPD": "v_mask64", "VPMOVMSKB": "v_mask8"}[name]
    parts = [f"{function}({e.vector(ins, 1, half)})" for half in e.halves(ins)]
    if len(parts) == 2:
        shift = {"VMOVMSKPS": 4, "VMOVMSKPD": 2, "VPMOVMSKB": 16}[name]
        parts[1] += f" << {shift}"
    return [e.write(ins, 0, " | ".join(parts))]


def vector_shift(e: Emitter, ins: Instruction, name: str) -> list[str]:
    if ins.op2_kind in IMMEDIATES:
        n = str(ins.immediate(2))
    else:
        n = f"((VQ){e.vector(ins, 2)})[0]"
    return e.write_vector(ins, 0, f"{SHIFTS[name]}({e.vector(ins, 1)}, {n})")


def byte_shift(e: Emitter, ins: Instruction, name: str) -> list[str]:
    count = min(ins.immediate(ins.op_count - 1), 32 if name == "VPALIGNR" else 16)
    if name == "VPSLLDQ":
        return e.write_vector(ins, 0, f"(V)SHUFFLE((VB){ZERO}, (VB){e.vector(ins, 1)}, {lanes(16, 16 - count)})")
    if name == "VPSRLDQ":
        return e.write_vector(ins, 0, f"(V)SHUFFLE((VB){e.vector(ins, 1)}, (VB){ZERO}, {lanes(16, count)})")
    if count > 16:
        raise Unsupported("VPALIGNR far")
    return e.write_vector(ins, 0, f"(V)SHUFFLE((VB){e.vector(ins, 2)}, (VB){e.vector(ins, 1)}, {lanes(16, count)})")


def extend_lanes(e: Emitter, ins: Instruction, name: str) -> list[str]:
    source, target, count = EXTENDS[name]
    if ins.op1_kind == OpKind.MEMORY:
        bits = MemorySizeExt.size(ins.memory_size) * 8
        value = f"v_low64({e.load(ins, bits)})" if bits == 64 else f"v_low32({e.load(ins, bits)})"
    else:
        value = e.vector(ins, 1)
    text = f"(V)({target}){{{', '.join(f'm[{k}]' for k in range(count))}}}"
    return [f"{{ {source} m = ({source}){value}; {' '.join(e.write_vector(ins, 0, text))} }}"]


def test_vector(e: Emitter, ins: Instruction, name: str) -> list[str]:
    if not e.wants_flags(ins):
        return []
    zero, carry = [], []
    for half in e.halves(ins):
        a, b = e.vector(ins, 0, half), e.vector(ins, 1, half)
        zero.append(f"v_zero((V)((VU){a} & (VU){b}))")
        carry.append(f"v_zero((V)(~(VU){a} & (VU){b}))")
    z, first = e.capture(ins, "z", "bool", " && ".join(zero))
    c, second = e.capture(ins, "c", "bool", " && ".join(carry))
    return [first, second, *e.set_flags(ins, fl.Setter(ins.ip, {"z": z, "c": c, "s": "0", "o": "0", "p": "0"}))]


def control_word(e: Emitter, ins: Instruction, name: str) -> list[str]:
    if name == "VLDMXCSR":
        return [f"guest_set_mxcsr(c, {e.load(ins, 32)});"]
    return [e.store(ins, 32, "c->mxcsr")]


def x87_fpu(e: Emitter, ins: Instruction, name: str) -> list[str]:
    def st(k: int) -> str:
        return f"FPU_ST(c, {ins.op_register(k) - Register.ST0})"

    def load_fp() -> str:
        sz = MemorySizeExt.size(ins.memory_size)
        if sz == 4:
            return f"(double)f32({e.load(ins, 32)})"
        if sz == 8:
            return f"f64({e.load(ins, 64)})"
        return f"f80_load({e.address(ins)})"

    if name == "FLDZ":
        return ["fpu_push(c, 0.0);"]
    if name == "FLD":
        val = load_fp() if ins.op0_kind == OpKind.MEMORY else st(0)
        return [f"{{ double v = {val}; fpu_push(c, v); }}"]
    if name == "FSTP":
        if ins.op0_kind == OpKind.MEMORY:
            sz = MemorySizeExt.size(ins.memory_size)
            if sz == 4:
                return [e.store(ins, 32, "b32((float)FPU_ST(c, 0))"), "fpu_pop(c);"]
            if sz == 8:
                return [e.store(ins, 64, "b64(FPU_ST(c, 0))"), "fpu_pop(c);"]
            return [f"f80_store({e.address(ins)}, FPU_ST(c, 0));", "fpu_pop(c);"]
        return [f"{st(0)} = FPU_ST(c, 0); fpu_pop(c);"]
    if name == "FXCH":
        other = st(1) if ins.op_count >= 2 else "FPU_ST(c, 1)"
        return [f"{{ double t = FPU_ST(c, 0); FPU_ST(c, 0) = {other}; {other} = t; }}"]
    if name == "FCHS":
        return ["FPU_ST(c, 0) = -FPU_ST(c, 0);"]
    if name in ("FDIV", "FMUL", "FADD", "FSUB"):
        op = {"FDIV": "/", "FMUL": "*", "FADD": "+", "FSUB": "-"}[name]
        if ins.op0_kind == OpKind.MEMORY:
            return [f"FPU_ST(c, 0) {op}= {load_fp()};"]
        return [f"{st(0)} {op}= {st(1)};"]
    if name in ("FUCOMI", "FUCOMIP"):
        a, first = e.capture(ins, "a", "double", st(0))
        b, second = e.capture(ins, "b", "double", st(1))
        pop = ["fpu_pop(c);"] if name == "FUCOMIP" else []
        if not e.wants_flags(ins):
            return pop
        flags = {"z": f"!({a} < {b} || {a} > {b})", "p": f"{a} != {a} || {b} != {b}", "c": f"!({a} >= {b})", "o": "0", "s": "0"}
        conditions = {ConditionCode.A: f"{a} > {b}", ConditionCode.AE: f"{a} >= {b}", ConditionCode.BE: f"!({a} > {b})",
                      ConditionCode.NE: f"({a} < {b} || {a} > {b})"}
        return [first, second, *pop, *e.set_flags(ins, fl.Setter(ins.ip, flags, conditions))]
    raise Unsupported(name)


HANDLERS: dict[str, Callable[[Emitter, Instruction, str], list[str]]] = {
    "MOV": move, "MOVBE": swap_move, "MOVZX": zero_extend, "MOVSX": sign_extend, "MOVSXD": sign_extend, "LEA": address_of,
    "PUSH": push, "POP": pop, "LEAVE": leave, "INC": step, "DEC": step, "ADC": with_carry, "SBB": with_carry, "NEG": negate,
    "NOT": negate, "SHL": shift, "SAL": shift, "SHR": shift, "SAR": shift, "ROL": rotate, "ROR": rotate, "SHLD": double_shift,
    "SHRD": double_shift, "IMUL": multiply, "MUL": multiply, "DIV": divide, "IDIV": divide, "XCHG": exchange, "XADD": exchange_add,
    "CMPXCHG": compare_exchange, "CMPXCHG16B": compare_exchange_pair, "BSWAP": byte_swap, "INT": interrupt, "INT3": interrupt,
    "INT1": interrupt, "UD2": interrupt, "RDTSC": clock, "RDTSCP": clock, "PAUSE": lambda e, ins, name: ["guest_idle(c);" if ins.ip in e.world.idle else "guest_pause(c);"],
    "VDPPS": dot, "VDPPD": dot, "VPTEST": test_vector, "VINSERTPS": insert_lane, "VEXTRACTPS": extract_lane, "VMOVDDUP": duplicate,
    "VCVTPH2PS": packed_precision, "VCVTPS2PD": packed_precision, "VCVTPD2PS": packed_precision, "VCVTDQ2PD": packed_precision, "VCVTTPD2DQ": packed_precision,
    "VLDMXCSR": control_word, "VSTMXCSR": control_word, "VCVTSS2SD": change_precision, "VCVTSD2SS": change_precision,
    "VCVTSI2SS": from_integer, "VCVTSI2SD": from_integer, "VPSHUFLW": shuffle_words, "VPSHUFHW": shuffle_words,
    "VMOVD": move_general, "VMOVQ": move_general, "VMOVSS": move_scalar, "VMOVSD": move_scalar,
}
HANDLERS |= dict.fromkeys(("ADD", "SUB", "CMP", "AND", "TEST", "OR", "XOR"), arithmetic)
HANDLERS |= dict.fromkeys(FETCHES, fetch)
HANDLERS |= dict.fromkeys(("CDQ", "CQO", "CDQE", "CWDE", "CBW", "CWD"), widen)
HANDLERS |= dict.fromkeys(("BT", "BTS", "BTR", "BTC"), bit_test)
HANDLERS |= dict.fromkeys(("ANDN", "BEXTR", "BLSI", "BLSR", "BLSMSK"), bit_extract)
HANDLERS |= dict.fromkeys(("POPCNT", "LZCNT", "TZCNT", "BSF", "BSR"), bit_count)
HANDLERS |= dict.fromkeys(("STC", "CLC", "CMC"), carry_flag)
HANDLERS |= dict.fromkeys(("MOVSB", "MOVSW", "MOVSD", "MOVSQ", "STOSB", "STOSW", "STOSD", "STOSQ", "LODSB", "LODSW", "LODSD", "LODSQ"), strings)
HANDLERS |= dict.fromkeys(("PUSHFQ", "POPFQ", "LAHF", "SAHF"), flag_word)
HANDLERS |= dict.fromkeys(PACKED, packed)
HANDLERS |= dict.fromkeys(UNARY, unary)
HANDLERS |= dict.fromkeys(PLAIN_MOVES, move_vector)
HANDLERS |= dict.fromkeys(SHIFTS, vector_shift)
HANDLERS |= dict.fromkeys(EXTENDS, extend_lanes)
HANDLERS |= {f"V{kind}{end}": scalar_operation for kind in SCALAR for end in ("SS", "SD")}
HANDLERS |= dict.fromkeys(("VSQRTSS", "VSQRTSD", "VRCPSS", "VRSQRTSS", "VROUNDSS", "VROUNDSD"), scalar_unary)
HANDLERS |= dict.fromkeys(("VROUNDPS", "VROUNDPD"), round_packed)
HANDLERS |= dict.fromkeys(("VUCOMISS", "VUCOMISD", "VCOMISS", "VCOMISD"), compare_scalars)
HANDLERS |= dict.fromkeys(("VCMPPS", "VCMPPD"), compare_packed)
HANDLERS |= dict.fromkeys(("VCMPSS", "VCMPSD"), compare_lane)
HANDLERS |= dict.fromkeys(("VCVTTSS2SI", "VCVTTSD2SI", "VCVTSS2SI", "VCVTSD2SI"), to_integer)
HANDLERS |= dict.fromkeys(("VMOVHLPS", "VMOVLHPS", "VMOVLPS", "VMOVHPS", "VMOVLPD", "VMOVHPD"), move_half)
HANDLERS |= dict.fromkeys(("VBROADCASTSS", "VBROADCASTSD", "VBROADCASTF128"), duplicate)
HANDLERS |= dict.fromkeys(("VPERMILPS", "VPERMILPD", "VSHUFPS", "VSHUFPD", "VPSHUFD"), shuffle)
HANDLERS |= dict.fromkeys(("VBLENDPS", "VBLENDPD", "VPBLENDW"), blend)
HANDLERS |= dict.fromkeys(("VBLENDVPS", "VBLENDVPD", "VPBLENDVB"), blend_variable)
HANDLERS |= dict.fromkeys(("VPINSRB", "VPINSRW", "VPINSRD", "VPINSRQ"), insert_lane)
HANDLERS |= dict.fromkeys(("VPEXTRB", "VPEXTRW", "VPEXTRD", "VPEXTRQ"), extract_lane)
HANDLERS |= dict.fromkeys(("VINSERTF128", "VEXTRACTF128", "VPERM2F128", "VINSERTI128", "VEXTRACTI128", "VPERM2I128"), halves_move)
HANDLERS |= dict.fromkeys(("VMOVMSKPS", "VMOVMSKPD", "VPMOVMSKB"), mask_bits)
HANDLERS |= dict.fromkeys(("VPSLLDQ", "VPSRLDQ", "VPALIGNR"), byte_shift)
HANDLERS |= dict.fromkeys(("FLD", "FLDZ", "FSTP", "FXCH", "FCHS", "FDIV", "FMUL", "FADD", "FSUB", "FUCOMI", "FUCOMIP"), x87_fpu)

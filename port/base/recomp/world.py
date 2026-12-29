import bisect
import re
import struct
from collections import defaultdict
from pathlib import Path

from iced_x86 import Decoder, FlowControl, InstructionInfoFactory, Instruction, OpAccess, OpKind

import flow
import image as images
from registers import owner

REGION = 20
WRITES = (OpAccess.WRITE, OpAccess.COND_WRITE, OpAccess.READ_WRITE, OpAccess.READ_COND_WRITE)
ENDLESS = (
    "__stack_chk_fail", "abort", "exit", "_exit", "sceKernelDebugRaiseException", "_Exit",
    "_ZSt11_Xbad_allocv", "_ZSt14_Xlength_errorPKc", "_ZSt14_Xout_of_rangePKc",
    "_ZSt19_Xbad_function_callv", "_ZSt24_Throw_C_errori", "_ZSt24_Throw_Cpp_errori",
    "__cxa_throw", "__cxa_rethrow", "_Unwind_Resume", "longjmp", "_longjmp", "siglongjmp",
)


class World:
    def __init__(self, image: images.Image, names: Path, loose: list[int] | None = None, prefix: str = ""):
        self.image = image
        self.prefix = prefix
        self.memory = bytes(image.memory)
        self.functions = dict(image.functions)
        self.code_end = max(start + size for start, size in self.functions.items())
        known = {images.nid(name): name for name in names.read_text().split()}
        self.imports = {}
        for index in sorted({index for _, index, _ in image.imported}):
            symbol = image.symbols[index]
            self.imports[index] = known.get(symbol.nid, "nid_" + re.sub(r"\W", lambda m: f"_{ord(m[0]):x}", symbol.nid))
        self.slots = {target: index for target, index, _ in image.imported}
        self.unsupported = defaultdict(list)
        self.setters = {}
        self.replaced: frozenset[int] = frozenset()
        self.idle: frozenset[int] = frozenset()
        self.needs: dict[int, frozenset[str]] = {}
        self.uses: dict[int, frozenset[str]] = {}
        self.answers: dict[int, frozenset[str]] = {}
        self.given: dict[int, frozenset[str]] = {}
        self.small: frozenset[int] = frozenset()
        self.info = InstructionInfoFactory()
        self.stubs: dict[int, str] = {}
        self.missing: set[int] = set()
        self.endless = self.find_endless()
        self.add_loose_functions(self.find_loose_functions() if loose is None else loose)

    def find_endless(self) -> frozenset[int]:
        found = set()
        # Scan PLT stubs both after code_end (eboot) and before first function (PRX)
        first = min(self.functions) if self.functions else 0
        ranges = []
        if first >= 16:
            ranges.append(range(0, first, 1))
        start = (self.code_end + 15) & ~15
        ranges.append(range(start, min(len(self.memory) - 6, start + 16 * (len(self.imports) + 8)), 16))
        for r in ranges:
            for at in r:
                # Quick pre-filter: FF 25 rel32 (jmp qword ptr [rip+disp32])
                if self.memory[at] == 0xFF and self.memory[at + 1] == 0x25:
                    if self.stub(at) in ENDLESS:
                        found.add(at)
        # Iteratively add small internal noreturn wrappers (no RET, ends in call/jmp to endless)
        changed = True
        while changed:
            changed = False
            for fn_start, fn_sz in self.functions.items():
                if fn_start in found or fn_sz > 256:
                    continue
                ins_list = list(Decoder(64, self.memory[fn_start:fn_start + fn_sz], ip=fn_start))
                if not ins_list:
                    continue
                has_ret = any(i.flow_control == FlowControl.RETURN for i in ins_list)
                if has_ret:
                    continue
                if any(i.flow_control in (FlowControl.CALL, FlowControl.UNCONDITIONAL_BRANCH) and i.near_branch_target in found for i in ins_list):
                    # No RET and no indirect branch/tail-call outside function (other than endless)
                    bad_tail = any(
                        i.flow_control == FlowControl.UNCONDITIONAL_BRANCH
                        and not (fn_start <= i.near_branch_target < fn_start + fn_sz)
                        and i.near_branch_target not in found
                        for i in ins_list
                    )
                    if not bad_tail:
                        found.add(fn_start)
                        changed = True
        return frozenset(found)

    def stub(self, at: int) -> str | None:
        if at in self.stubs:
            return self.stubs[at]
        ins = next(iter(Decoder(64, self.memory[at:at + 16], ip=at)))
        if ins.flow_control == FlowControl.INDIRECT_BRANCH and ins.op0_kind == OpKind.MEMORY and ins.is_ip_rel_memory_operand \
                and ins.ip_rel_memory_address in self.slots:
            self.stubs[at] = self.imports[self.slots[ins.ip_rel_memory_address]]
            return self.stubs[at]
        return None

    def jumps(self, start: int, end: int) -> set[int]:
        found = set()
        for ins in flow.discover(self.memory, start, end, self.endless).code.values():
            if ins.flow_control in (FlowControl.CALL, FlowControl.UNCONDITIONAL_BRANCH, FlowControl.CONDITIONAL_BRANCH):
                target = ins.near_branch_target
                if not start <= target < end and target < self.code_end:
                    found.add(target)
        return found

    def find_loose_functions(self) -> list[int]:
        starts = sorted(self.functions)
        bounds = [*starts, self.code_end]

        def outside(targets: set[int]) -> set[int]:
            return {t for t in targets if t < self.code_end and images.function_at(starts, self.functions, t) is None}

        targets = {value for _, value in self.image.relative}
        for key in (images.DT_INIT, images.DT_FINI):
            if key in self.image.tags and self.image.tags[key]:
                targets.add(self.image.tags[key])
        if self.image.entry:
            targets.add(self.image.entry)
        for sym in self.image.symbols:
            if sym.section != 0 and sym.value and sym.value < self.code_end:
                targets.add(sym.value)
        for start in starts:
            targets |= self.jumps(start, start + self.functions[start])
        found, waiting = set(), outside(targets)
        while waiting:
            start = waiting.pop()
            found.add(start)
            end = bounds[bisect.bisect_right(bounds, start)]
            waiting |= outside(self.jumps(start, end)) - found
        return sorted(found)

    def add_loose_functions(self, loose: list[int]) -> None:
        self.loose = loose
        bounds = sorted({*self.functions, *loose, self.code_end})
        for start in loose:
            self.functions[start] = bounds[bisect.bisect_right(bounds, start)] - start

    def name(self, start: int) -> str:
        return f"{self.prefix}f_{start:07x}"

    def definition(self, start: int) -> str:
        return self.name(start) + ("_original" if start in self.replaced else "")

    def callee(self, target: int) -> str:
        if target in self.functions:
            return self.name(target)
        stub = self.stub(target)
        if stub:
            return f"imp_{stub}"
        self.missing.add(target)
        return f"{self.prefix}f_missing_{target:x}"

    def data_address(self, at: int) -> str:
        return f"(u64)({self.prefix}G_{at >> REGION:02x} + {at & (1 << REGION) - 1:#x})"

    def address(self, at: int) -> str:
        if at in self.functions:
            return f"(u64)&{self.name(at)}"
        return self.data_address(at)

    def written(self, ins: Instruction) -> set[str]:
        return {owner(used.register) for used in self.info.info(ins).used_registers() if used.access in WRITES} - {None}

    def stores(self, ins: Instruction) -> bool:
        return any(used.access in WRITES for used in self.info.info(ins).used_memory())

    def pointer(self, at: int) -> int:
        return struct.unpack_from("<Q", self.memory, at)[0]

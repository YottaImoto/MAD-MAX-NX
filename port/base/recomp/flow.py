import struct
from collections.abc import Callable
from dataclasses import dataclass, field

from iced_x86 import Decoder, FlowControl, Instruction, Mnemonic, OpKind, Register

from registers import GENERAL

BRANCHES = (FlowControl.UNCONDITIONAL_BRANCH, FlowControl.CONDITIONAL_BRANCH)
STOPS = (FlowControl.UNCONDITIONAL_BRANCH, FlowControl.INDIRECT_BRANCH, FlowControl.RETURN, FlowControl.EXCEPTION)
WINDOW = 24
LARGEST_MASK = 1024
LONGEST_WAIT = 64
READERS = (Mnemonic.CMP, Mnemonic.TEST, Mnemonic.PUSH, Mnemonic.JMP, Mnemonic.CALL, Mnemonic.BT)


@dataclass
class Table:
    index: str
    load: int
    targets: list[int]
    bounded: bool


@dataclass
class Function:
    start: int
    end: int
    code: dict[int, Instruction] = field(default_factory=dict)
    order: list[int] = field(default_factory=list)
    leaders: set[int] = field(default_factory=set)
    tables: dict[int, Table] = field(default_factory=dict)
    table_addrs: set[int] = field(default_factory=set)
    following: dict[int, list[int]] = field(default_factory=dict)


def full(register: int) -> str | None:
    return GENERAL[register][0] if register in GENERAL else None


def writes(ins: Instruction, name: str) -> bool:
    return ins.op_count > 0 and ins.op0_kind == OpKind.REGISTER and full(ins.op0_register) == name \
        and ins.mnemonic not in READERS


MOVES = (Mnemonic.MOV, Mnemonic.MOVZX, Mnemonic.MOVSXD, Mnemonic.MOVSX)
FALLS = {Mnemonic.JA: 1, Mnemonic.JAE: 0}
TAKEN = {Mnemonic.JBE: 1, Mnemonic.JB: 0}
TRAIL = 160


@dataclass
class Trail:
    code: list[Instruction]
    taken: set[int]

    def __len__(self) -> int:
        return len(self.code)

    def __getitem__(self, at: int) -> Instruction:
        return self.code[at]


def trail(code: dict[int, Instruction], ip: int, endless: frozenset[int]) -> Trail:
    previous = {ins.next_ip: ins for ins in code.values() if not stops(ins, endless)}
    sources = {}
    for ins in code.values():
        if ins.flow_control in BRANCHES:
            sources.setdefault(ins.near_branch_target, ins)
    found, taken, seen = [], set(), {ip}
    while len(found) < TRAIL:
        before = previous.get(ip)
        if before is None:
            before = sources.get(ip)
            if before is None:
                break
            taken.add(before.ip)
        ip = before.ip
        if ip in seen:
            break
        seen.add(ip)
        found.append(before)
    return Trail(found[::-1], taken)


def stops(ins: Instruction, endless: frozenset[int]) -> bool:
    return ins.flow_control in STOPS or ins.flow_control == FlowControl.CALL and ins.near_branch_target in endless


def last_write(before: Trail, end: int, name: str) -> int:
    for at in range(end - 1, -1, -1):
        if writes(before[at], name):
            return at
    return -1


def copied(ins: Instruction) -> str | None:
    return full(ins.op1_register) if ins.mnemonic in MOVES and ins.op1_kind == OpKind.REGISTER else None


def compared(before: Trail, at: int, name: str) -> int | None:
    ins = before[at]
    if ins.mnemonic != Mnemonic.CMP or ins.op0_kind != OpKind.REGISTER or full(ins.op0_register) != name \
            or ins.op1_kind in (OpKind.REGISTER, OpKind.MEMORY):
        return None
    for later in range(at + 1, len(before)):
        after = before[later]
        bounds = TAKEN if after.ip in before.taken else FALLS
        if after.mnemonic in bounds:
            return ins.immediate(1) + bounds[after.mnemonic]
        if after.rflags_modified:
            break
    return None


def compared_from(before: Trail, start: int, end: int, name: str) -> int | None:
    last = None
    for at in range(start, end):
        count = compared(before, at, name)
        last = last if count is None else count
        if writes(before[at], name):
            break
    return last


def limit(before: Trail, end: int, name: str) -> int | None:
    written = last_write(before, end, name)
    count = compared_from(before, written + 1, end, name)
    if count is not None:
        return count
    for at in range(written + 1, end):
        if copied(before[at]) == name:
            count = compared_from(before, at + 1, end, full(before[at].op0_register))
            if count is not None:
                return count
    if written < 0:
        return None
    if before[written].mnemonic == Mnemonic.AND and before[written].op1_kind not in (OpKind.REGISTER, OpKind.MEMORY) \
            and before[written].immediate(1) < LARGEST_MASK:
        return before[written].immediate(1) + 1
    origin = copied(before[written])
    if origin is None:
        stored = spilled(before, written)
        return limit_of_spill(before, *stored) if stored else None
    count = compared_from(before, written + 1, end, origin)
    return count if count is not None else limit(before, written, origin)


def same_slot(a: Instruction, b: Instruction) -> bool:
    return (a.memory_base, a.memory_index, a.memory_displacement) == (b.memory_base, b.memory_index, b.memory_displacement)


def spilled(before: Trail, load: int) -> tuple[int, str] | None:
    ins = before[load]
    if ins.mnemonic != Mnemonic.MOV or ins.op1_kind != OpKind.MEMORY:
        return None
    for at in range(load - 1, -1, -1):
        store = before[at]
        if store.mnemonic == Mnemonic.MOV and store.op0_kind == OpKind.MEMORY and store.op1_kind == OpKind.REGISTER \
                and same_slot(store, ins):
            return at, full(store.op1_register)
    return None


def limit_of_spill(before: Trail, store: int, name: str) -> int | None:
    count = limit(before, store, name)
    if count is not None:
        return count
    for jump in range(len(before) - 1, store - 1, -1):
        bounds = TAKEN if before[jump].ip in before.taken else FALLS
        if before[jump].mnemonic not in bounds:
            continue
        for at in range(jump - 1, -1, -1):
            ins = before[at]
            if ins.rflags_modified:
                if ins.mnemonic in (Mnemonic.SUB, Mnemonic.CMP) and ins.op1_kind not in (OpKind.REGISTER, OpKind.MEMORY):
                    return ins.immediate(1) + bounds[before[jump].mnemonic]
                return None
    return None


def table_address(before: Trail, end: int, base: str) -> int | None:
    written = last_write(before, end, base)
    if written < 0:
        return None
    ins = before[written]
    if ins.mnemonic == Mnemonic.LEA and ins.is_ip_rel_memory_operand:
        return ins.ip_rel_memory_address
    if copied(ins):
        return table_address(before, written, copied(ins))
    stored = spilled(before, written)
    return table_address(before, *stored) if stored else None


def find_table(memory: bytes, function: Function, before: Trail, jump: Instruction) -> Table | None:
    if jump.op0_kind != OpKind.REGISTER:
        return None
    target = full(jump.op0_register)
    at = len(before) - 1
    while at >= max(0, len(before) - WINDOW) and not writes(before[at], target):
        at -= 1
    if at < max(0, len(before) - WINDOW) or before[at].mnemonic != Mnemonic.ADD or before[at].op1_kind != OpKind.REGISTER:
        return None
    pair = {target, full(before[at].op1_register)}
    load = at - 1
    while load >= 0 and not (before[load].mnemonic == Mnemonic.MOVSXD and full(before[load].op0_register) in pair
                             and before[load].op1_kind == OpKind.MEMORY and before[load].memory_index_scale == 4):
        load -= 1
    if load < 0:
        return None
    base = full(before[load].memory_base)
    index = full(before[load].memory_index)
    table = table_address(before, load, base)
    if table is None:
        known = [(ins.ip, ins.ip_rel_memory_address) for ins in function.code.values() if ins.mnemonic == Mnemonic.LEA
                 and ins.is_ip_rel_memory_operand and full(ins.op0_register) == base]
        if len(known) == 1:
            table = known[0][1]
        elif len(known) > 1:
            before_jump = [pair for pair in known if pair[0] < jump.ip]
            if before_jump:
                table = max(before_jump, key=lambda pair: pair[0])[1]
    if table is None:
        raise ValueError(f"no table found for {jump.ip:#x}")
    count = limit(before, load, index)
    targets = []
    # When count is unknown, make sure table entries stay before the table itself if table is inside function
    upper = table if function.start <= table < function.end else function.end
    while count is None or len(targets) < count:
        if table + len(targets) * 4 + 4 > len(memory):
            break
        entry = table + struct.unpack_from("<i", memory, table + len(targets) * 4)[0]
        if not function.start <= entry < upper:
            if count is not None and not function.start <= entry < function.end:
                raise ValueError(f"table {table:#x} of {jump.ip:#x} leaves the function")
            if count is None:
                break
        if count is None:
            # Stop if entry lands in the middle of an already-decoded instruction
            if any(ip < entry < ins.next_ip for ip, ins in function.code.items()):
                break
        targets.append(entry)
    if targets and function.start <= table < function.end:
        function.table_addrs.add(table)
    return Table(index, before[load].ip, targets, count is not None) if targets else None


def loops(function: Function) -> list[list[Instruction]]:
    places = {ip: k for k, ip in enumerate(function.order)}
    found = []
    for k, ip in enumerate(function.order):
        ins = function.code[ip]
        if ins.flow_control in BRANCHES and ins.near_branch_target in places:
            first = places[ins.near_branch_target]
            if first <= k < first + LONGEST_WAIT:
                found.append([function.code[at] for at in function.order[first:k + 1]])
    return found


def awaited(function: Function, written: Callable[[Instruction], set[str]], stores: Callable[[Instruction], bool]) -> dict[int, str]:
    kinds = {}
    for body in loops(function):
        if any(ins.flow_control in (FlowControl.CALL, FlowControl.INDIRECT_CALL) for ins in body):
            continue
        changed = set().union(*map(written, body))
        kind = "W" if any(map(stores, body)) else "A"
        for ins in body:
            address = {full(ins.memory_base), full(ins.memory_index)} - {None}
            if any(ins.op_kind(k) == OpKind.MEMORY for k in range(ins.op_count)) and ins.mnemonic != Mnemonic.LEA and not address & changed:
                kinds[ins.ip] = min(kind, kinds.get(ins.ip, kind))
    return kinds


def discover(memory: bytes, start: int, end: int, endless: frozenset[int] = frozenset()) -> Function:
    function = Function(start, end)
    code = function.code
    view = memoryview(memory)[start:end]
    work = [start]
    function.leaders.add(start)
    while work:
        at = work.pop()
        if at in code:
            continue
        decoder = Decoder(64, bytes(view[at - start:]), ip=at)
        for ins in decoder:
            if function.table_addrs and ins.ip >= min(function.table_addrs):
                break
            if ins.is_invalid or ins.ip in code:
                if ins.is_invalid and ins.ip + 16 < end and (not function.table_addrs or ins.ip < min(function.table_addrs)):
                    raise ValueError(f"bad instruction at {ins.ip:#x} in {start:#x}")
                break
            code[ins.ip] = ins
            kind = ins.flow_control
            following = ins.next_ip
            if kind in BRANCHES:
                target = ins.near_branch_target
                if start <= target < end:
                    function.leaders.add(target)
                    work.append(target)
                if kind == FlowControl.CONDITIONAL_BRANCH:
                    function.leaders.add(following)
            elif kind == FlowControl.INDIRECT_BRANCH:
                table = find_table(memory, function, trail(code, ins.ip, endless), ins)
                if table:
                    function.tables[ins.ip] = table
                    function.leaders.update(table.targets)
                    work.extend(table.targets)
            if stops(ins, endless):
                break
            if following >= end:
                break
        else:
            if ins.next_ip < end:
                work.append(ins.next_ip)
    function.order = sorted(code)
    for ip in function.order:
        ins = code[ip]
        kind = ins.flow_control
        following = []
        if kind in BRANCHES and start <= ins.near_branch_target < end:
            following.append(ins.near_branch_target)
        if ip in function.tables:
            following.extend(sorted(set(function.tables[ip].targets)))
        if not stops(ins, endless) and ins.next_ip in code:
            following.append(ins.next_ip)
        function.following[ip] = following
    return function

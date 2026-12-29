from dataclasses import dataclass, field

from iced_x86 import ConditionCode, FlowControl, Instruction, RflagsBits

BITS = {"c": RflagsBits.CF, "p": RflagsBits.PF, "z": RflagsBits.ZF, "s": RflagsBits.SF, "o": RflagsBits.OF}
NEEDS = {
    ConditionCode.O: "o", ConditionCode.NO: "o", ConditionCode.B: "c", ConditionCode.AE: "c", ConditionCode.E: "z",
    ConditionCode.NE: "z", ConditionCode.BE: "cz", ConditionCode.A: "cz", ConditionCode.S: "s", ConditionCode.NS: "s",
    ConditionCode.P: "p", ConditionCode.NP: "p", ConditionCode.L: "so", ConditionCode.GE: "so", ConditionCode.LE: "zso",
    ConditionCode.G: "zso",
}
OPPOSITE = {
    ConditionCode.NO: ConditionCode.O, ConditionCode.AE: ConditionCode.B, ConditionCode.NE: ConditionCode.E,
    ConditionCode.A: ConditionCode.BE, ConditionCode.NS: ConditionCode.S, ConditionCode.NP: ConditionCode.P,
    ConditionCode.GE: ConditionCode.L, ConditionCode.G: ConditionCode.LE,
}
CALLS = (FlowControl.CALL, FlowControl.INDIRECT_CALL)


def letters(bits: int) -> str:
    return "".join(name for name, bit in BITS.items() if bits & bit)


@dataclass
class Setter:
    ip: int
    flags: dict[str, str] = field(default_factory=dict)
    conditions: dict[int, str] = field(default_factory=dict)

    def condition(self, code: int) -> str:
        if code in self.conditions:
            return self.conditions[code]
        if code in OPPOSITE:
            return f"!({self.condition(OPPOSITE[code])})"
        return combine(code, self.flags)


def combine(code: int, flags: dict[str, str]) -> str:
    if code in OPPOSITE:
        return f"!({combine(OPPOSITE[code], flags)})"
    if code == ConditionCode.BE:
        return f"({flags['c']}) | ({flags['z']})"
    if code == ConditionCode.L:
        return f"({flags['s']}) != ({flags['o']})"
    if code == ConditionCode.LE:
        return f"({flags['z']}) | (({flags['s']}) != ({flags['o']}))"
    return flags[NEEDS[code]]


@dataclass
class Plan:
    direct: dict[int, int]
    stored: dict[int, set[str]]
    captured: set[int]


def reads(ins: Instruction) -> str:
    return letters(ins.rflags_read)


def plan(order: list[int], code: dict[int, Instruction], following: dict[int, list[int]], weak: set[int]) -> Plan:
    before = {ip: {name: frozenset() for name in BITS} for ip in order}
    preceding = {ip: [] for ip in order}
    for ip, targets in following.items():
        for target in targets:
            preceding[target].append(ip)
    interesting = [ip for ip in order if reads(code[ip])]
    if not interesting:
        return Plan({}, {}, set())

    def after(ip: int) -> dict[str, frozenset[int]]:
        ins = code[ip]
        state = before[ip]
        if ins.flow_control in CALLS:
            return {name: frozenset() for name in BITS}
        modified = letters(ins.rflags_modified)
        if not modified:
            return state
        own = frozenset((ip,))
        return {name: (own | state[name] if ip in weak else own) if name in modified else state[name] for name in BITS}

    work = list(order)
    queued = set(work)
    position = 0
    while position < len(work):
        ip = work[position]
        position += 1
        queued.discard(ip)
        sources = preceding[ip]
        if sources:
            states = [after(source) for source in sources]
            merged = states[0] if len(states) == 1 else {name: frozenset().union(*(s[name] for s in states)) for name in BITS}
            if merged != before[ip]:
                before[ip] = merged
                for target in following[ip]:
                    if target not in queued:
                        queued.add(target)
                        work.append(target)
    result = Plan({}, {}, set())
    for ip in interesting:
        wanted = reads(code[ip])
        sources = {name: before[ip][name] for name in wanted}
        union = frozenset().union(*sources.values())
        if len(union) == 1 and all(len(s) == 1 for s in sources.values()) and not union & weak \
                and code[ip].condition_code != ConditionCode.NONE:
            source = next(iter(union))
            result.direct[ip] = source
            result.captured.add(source)
        else:
            for name, setters in sources.items():
                for setter in setters:
                    result.stored.setdefault(setter, set()).add(name)
    return result

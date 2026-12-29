from collections import defaultdict
from typing import NamedTuple

from iced_x86 import FlowControl, Instruction, OpAccess, OpKind, RegisterExt

import flags as fl
import flow
from registers import PASSED, RESULTS, owner
from world import World

READS = {OpAccess.READ, OpAccess.READ_WRITE, OpAccess.COND_READ, OpAccess.READ_COND_WRITE}
REPLACES = {OpAccess.WRITE, OpAccess.READ_WRITE}
BIT = {name: 1 << k for k, name in enumerate((*PASSED, "rax"))}


def mask(names: tuple[str, ...]) -> int:
    return sum(BIT[name] for name in names)


def named(masks: dict[int, int]) -> dict[int, frozenset[str]]:
    sets = {value: frozenset(name for name, bit in BIT.items() if value & bit) for value in set(masks.values())}
    return {start: sets[value] for start, value in masks.items()}


EVERY, ANSWER = mask(PASSED), mask(RESULTS)
LOST = EVERY | BIT["rax"]
LEAVES = ("call", "tail", "maybe")
WHOLE = 4
SMALL = 12


class Step(NamedTuple):
    reads: int
    replaces: int
    writes: int
    kind: str
    target: int | None
    following: tuple[int, ...]


class Usage(NamedTuple):
    needs: dict[int, frozenset[str]]
    uses: dict[int, frozenset[str]]
    answers: dict[int, frozenset[str]]
    given: dict[int, frozenset[str]]
    small: frozenset[int]


def direct_target(ins: Instruction) -> int | None:
    return None if ins.op0_kind in (OpKind.REGISTER, OpKind.MEMORY) else ins.near_branch_target


def kind_of(ins: Instruction, function: flow.Function) -> tuple[str, int | None]:
    if ins.flow_control in fl.CALLS:
        return "call", direct_target(ins)
    if ins.flow_control == FlowControl.RETURN:
        return "return", None
    if ins.flow_control == FlowControl.UNCONDITIONAL_BRANCH and ins.near_branch_target not in function.code:
        return "tail", ins.near_branch_target
    if ins.flow_control == FlowControl.INDIRECT_BRANCH and ins.ip not in function.tables:
        return "tail", None
    if ins.flow_control == FlowControl.CONDITIONAL_BRANCH and ins.near_branch_target not in function.code:
        return "maybe", ins.near_branch_target
    return "", None


def step_of(world: World, ins: Instruction, function: flow.Function, places: dict[int, int]) -> Step:
    reads = replaces = writes = 0
    for used in world.info.info(ins).used_registers():
        bit = BIT.get(owner(used.register), 0)
        reads |= bit if used.access in READS else 0
        replaces |= bit if used.access in REPLACES and RegisterExt.size(used.register) >= WHOLE else 0
    for name in world.written(ins):
        writes |= BIT.get(name, 0)
    following = tuple(places[ip] for ip in function.following[ins.ip] if ip in places)
    return Step(reads, replaces, writes, *kind_of(ins, function), following)


def outline(world: World, start: int) -> tuple[list[Step], set[int]]:
    function = flow.discover(world.memory, start, start + world.functions[start], world.endless)
    places = {ip: k for k, ip in enumerate(function.order)}
    pointed = {ins.ip_rel_memory_address for ins in function.code.values() if ins.is_ip_rel_memory_operand}
    return [step_of(world, function.code[ip], function, places) for ip in function.order], pointed & world.functions.keys()


class Solver:
    def __init__(self, bodies: dict[int, list[Step]], open_ends: set[int], unknown: int):
        self.bodies = bodies
        self.unknown = unknown
        self.needs = dict.fromkeys(bodies, 0)
        self.answers = {start: ANSWER if start in open_ends else 0 for start in bodies}
        self.given = {start: EVERY if start in open_ends else 0 for start in bodies}
        self.callers = defaultdict(set)
        for start, steps in bodies.items():
            for step in steps:
                self.callers[step.target].add(start)

    def wanted(self, target: int | None) -> int:
        return self.needs.get(target, self.unknown)

    def before(self, start: int, step: Step, after: int) -> int:
        if step.kind == "call":
            return step.reads | self.wanted(step.target) | (after & ~LOST)
        if step.kind == "return":
            return self.answers[start]
        if step.kind == "tail":
            return step.reads | self.wanted(step.target)
        if step.kind == "maybe":
            return self.wanted(step.target) | after
        return step.reads | (after & ~step.replaces)

    def look_back(self, start: int) -> set[int]:
        steps = self.bodies[start]
        live = [0] * len(steps)
        moved, again = True, set()
        while moved:
            moved = False
            for k in range(len(steps) - 1, -1, -1):
                step, after = steps[k], 0
                for following in step.following:
                    after |= live[following]
                again |= self.expect(step, after if step.kind == "call" else self.answers[start])
                now = self.before(start, step, after)
                moved |= now != live[k]
                live[k] = now
        needs = self.needs[start] | live[0] & EVERY
        if needs != self.needs[start]:
            self.needs[start] = needs
            again |= self.callers[start]
        return again

    def expect(self, step: Step, after: int) -> set[int]:
        fresh = after & ANSWER & ~self.answers.get(step.target, ANSWER) if step.kind in LEAVES else 0
        if not fresh:
            return set()
        self.answers[step.target] |= fresh
        return {step.target}

    def look_ahead(self, start: int) -> set[int]:
        steps = self.bodies[start]
        known, work, again = {0: self.given[start]}, [0], set()
        while work:
            k = work.pop()
            step, now = steps[k], known[k]
            if step.kind in LEAVES:
                fresh = now & EVERY & ~self.given.get(step.target, EVERY)
                if fresh:
                    self.given[step.target] |= fresh
                    again.add(step.target)
            now = now & ~LOST | ANSWER if step.kind == "call" else now | step.writes
            for following in step.following:
                merged = known.get(following, 0) | now
                if merged != known.get(following):
                    known[following] = merged
                    work.append(following)
        return again

    def settle(self, look) -> None:
        queue = list(self.bodies)
        waiting = set(queue)
        while queue:
            start = queue.pop()
            waiting.discard(start)
            for other in look(start) - waiting:
                waiting.add(other)
                queue.append(other)


def is_small(steps: list[Step]) -> bool:
    return len(steps) <= SMALL and all(step.kind in ("", "return") for step in steps)


def usage(bodies: dict[int, list[Step]], pointed: set[int], replaced: frozenset[int]) -> Usage:
    called = {step.target for steps in bodies.values() for step in steps}
    open_ends = pointed | replaced | (bodies.keys() - called)
    solver, reader = Solver(bodies, open_ends, EVERY), Solver(bodies, open_ends, 0)
    solver.settle(solver.look_back)
    solver.settle(solver.look_ahead)
    reader.answers = solver.answers
    reader.settle(reader.look_back)
    small = frozenset(start for start, steps in bodies.items() if is_small(steps))
    return Usage(named(solver.needs), named(reader.needs), named(solver.answers), named(solver.given), small)

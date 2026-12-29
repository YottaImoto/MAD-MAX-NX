import lzma
import struct
from dataclasses import dataclass, field
from pathlib import Path

HEAD, PLACE, STATE, EDIT = struct.Struct("<4sIII"), struct.Struct("<QQIIIIIIII"), struct.Struct("<III64s"), struct.Struct("<III")
MARK, RARE, CODE_AT = b"STA3", 1 << 31, 0x7000000000


def place(register: int, *offsets: int) -> int:
    return len(offsets) + 1 << 28 | register << 24 | sum(offset << 12 * (1 - k) for k, offset in enumerate(offsets))


@dataclass(frozen=True)
class Stream:
    slot: int
    stride: int
    format: int


@dataclass
class State:
    stage: int
    user: bytes
    flat: bytes
    runtime: bytes
    streams: tuple[Stream, ...] = ()


@dataclass
class Program:
    hash: int
    archive: str
    entry: int
    at: int
    size: int
    tail: int
    edits: list[tuple[int, int, int]] = field(default_factory=list)
    levels: list[str] = field(default_factory=list)
    states: list[State] = field(default_factory=list)
    rare: bool = False
    extra: bytes = b""

    @property
    def extra_at(self) -> int:
        return CODE_AT + (self.tail + 3 & ~3)


def save(path: Path, programs: list[Program]) -> None:
    archives = sorted({name for program in programs for name in (program.archive, *program.levels)})
    names = "\n".join(archives).encode()
    runtime = len(programs[0].states[0].runtime)
    parts = [HEAD.pack(MARK, len(programs), runtime, len(names)), names]
    for program in programs:
        parts.append(PLACE.pack(program.hash, program.at, archives.index(program.archive), program.entry, program.size, program.tail, sum(1 << archives.index(name) for name in program.levels) | program.rare * RARE, len(program.edits), len(program.states), len(program.extra)))
        parts += [*(EDIT.pack(*edit) for edit in program.edits), program.extra]
        for state in program.states:
            parts += [STATE.pack(state.stage, len(state.flat), len(state.streams), state.user), state.flat, state.runtime]
            parts += [EDIT.pack(stream.slot, stream.stride, stream.format) for stream in state.streams]
    path.parent.mkdir(exist_ok=True)
    path.write_bytes(lzma.compress(b"".join(parts), preset=9 | lzma.PRESET_EXTREME))


def load(path: Path) -> list[Program]:
    data = lzma.decompress(path.read_bytes())
    mark, count, runtime, names = HEAD.unpack_from(data)
    if mark != MARK:
        raise ValueError(f"{path} is not a list of shader states")
    at = HEAD.size + names
    archives = data[HEAD.size:at].decode().split("\n")
    programs = []
    for _ in range(count):
        shader, place, archive, entry, size, tail, levels, edits, states, extra = PLACE.unpack_from(data, at)
        at += PLACE.size
        program = Program(shader, archives[archive], entry, place, size, tail, [EDIT.unpack_from(data, at + EDIT.size * k) for k in range(edits)], [name for k, name in enumerate(archives) if levels >> k & 1], rare=bool(levels & RARE))
        at += EDIT.size * edits
        program.extra = data[at:at + extra]
        at += extra
        for _ in range(states):
            stage, flat, streams, user = STATE.unpack_from(data, at)
            at += STATE.size
            end = at + flat + runtime
            program.states.append(State(stage, user, data[at:at + flat], data[at + flat:end], tuple(Stream(*EDIT.unpack_from(data, end + EDIT.size * k)) for k in range(streams))))
            at = end + EDIT.size * streams
        programs.append(program)
    return programs

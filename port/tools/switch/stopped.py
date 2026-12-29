#!/usr/bin/env python3
import argparse
import bisect
import struct
import sys
from collections import namedtuple
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "tools/shaders"))

from pack_file import Library

KINDS = ("compute", "draw", "pass", "copy", "picture", "screen")
PLACES = ("game", "commands", "upload", "pictures", "code", "picture list", "sampler list", "other", "deko3d")
SUBCHANNELS = {0: "3D", 1: "Compute", 2: "Inline", 3: "2D", 4: "Copy", 6: "Gpfifo"}
STAGES = ("vertex", "tess control", "tess evaluation", "geometry", "pixel")
CALL = struct.Struct("<4I3Q3?5x")
MEMORY = struct.Struct("<QQQI4x")
PLACED = struct.Struct("<3Q")
SENT = struct.Struct("<QII")
REUSED, BEFORE, KEPT = 1, 2, 4
JOB_DATA, NEAREST, PAGE = 0x100 + 32 + 128, 16, 4096
HEAD = struct.Struct("<5Q4I")
VERSION = 3
ENTRY = struct.Struct("<5Q18I")
ITEM_SIZES = (8, 16, 16, 8, 16, 16, 56, 16, 8, 16, 16)
WORDS, SHADER, BUFFER, HANDLE, DISPATCH, INDIRECT = 3, 6, 7, 8, 9, 10
REPORT, PROGRAM, SELECT, BIND_PROGRAM, LOAD_AT, LOAD_DATA, SELECTOR, BIND = 0x6C0, 0x800, 0xE0C, 0xE0E, 0x8E3, 0x8E4, 0x8E0, 0x900
DRAWS, CLEARS = (0xE06, 0xE08), (0xE00, 0xE02)
STAGE_BYTES, STAGE_START, TEXTURES, IMAGES = 416, 16, 32, 8
LISTS_SHOWN, COPY_MOST, MOST_GROUPS, MOST_SHARED, MOST_THREADS, MOST_REGISTERS = 80, 0x3FFFFF, 65535, 48 << 10, 1536, 255

Call = namedtuple("Call", "kind count width height hash other arguments fast marked alone")
Memory = namedtuple("Memory", "gpu cpu size kind")
Entry = namedtuple("Entry", "hash whole blob_at code_at fast_at stage variant blob_size code_size fast_size split wide push flat words idle table_slot table_from table_words rated textures images buffers")
Program = namedtuple("Program", "name fast wide textures images buffers at size registers")
Buffer = namedtuple("Buffer", "at size")


class Names:
    def __init__(self) -> None:
        self.known, self.numbers = {}, {}
        for line in (ROOT / "tools/switch/maxwell.txt").read_text().splitlines()[1:]:
            engine, first, name, count, step, *parts = line.split(" ")
            self.numbers[engine, name] = int(first, 16)
            inner = [part.split("=") for part in parts[0].split(",")] if parts else [[f"{k:x}", ""] for k in range(int(step, 16))]
            for turn in range(int(count)):
                index = f"[{turn}]" if int(count) > 1 else ""
                for at, part in inner:
                    self.known.setdefault((engine, int(first, 16) + turn * int(step, 16) + int(at, 16)), f"{name}{index}" + (f".{part}" if part else "Low" if at != "0" else ""))

    def number(self, engine: str, name: str) -> int:
        return self.numbers[engine, name]

    def of(self, engine: str, method: int) -> str:
        return self.known.get((engine, method), f"method {method:#x}")


class Record:
    def __init__(self, path: Path) -> None:
        data = path.read_bytes()
        self.pieces, self.bytes = {}, []
        at = 0
        while at + 24 <= len(data):
            name, place, size = data[at:at + 8].rstrip(b"\0").decode(), *struct.unpack_from("<QQ", data, at + 8)
            body = data[at + 24:at + 24 + size]
            self.pieces.setdefault(name, []).append((place, body))
            if name in ("words", "data", "code", "pictures", "samplers"):
                self.bytes.append((place, body))
            at += 24 + size
        self.bytes.sort(key=lambda one: one[0])
        self.starts = [one[0] for one in self.bytes]
        version, self.build, self.frame, self.batch, self.mark, self.first, self.passed, self.suspects_end, self.last = HEAD.unpack(self.one("GPUSTOP"))
        if version != VERSION:
            raise ValueError(f"{path} has version {version} of the record, this script reads {VERSION}: take the script of the commit the port was built from")
        self.why = self.one("why").decode()
        self.calls = [Call(*fields) for fields in CALL.iter_unpack(self.one("calls"))]
        self.memory = [Memory(*fields) for fields in MEMORY.iter_unpack(self.one("memory"))]
        self.placed = [fields for fields in PLACED.iter_unpack(self.one("placed"))]
        self.code_at = self.pieces["code"][0][0] if "code" in self.pieces else 0
        self.whole = self.pieces["list"][0][0] == 1
        self.sent = [fields for fields in SENT.iter_unpack(self.one("sent"))]
        self.copies = dict(self.pieces.get("copy", []))
        self.seen = self.pieces.get("seen", [(0, b"")])[0]

    def one(self, name: str) -> bytes:
        return self.pieces[name][0][1]

    def read(self, at: int, size: int) -> bytes | None:
        out = b""
        while len(out) < size:
            k = bisect.bisect_right(self.starts, at + len(out)) - 1
            while k >= 0 and self.starts[k] + len(self.bytes[k][1]) <= at + len(out):
                k -= 1 if self.starts[k] + (1 << 20) > at else k + 1
            if k < 0:
                return None
            place, body = self.bytes[k]
            out += body[at + len(out) - place:][:size - len(out)]
        return out

    def row(self, index: int) -> bytes | None:
        at, count, flags = self.sent[index]
        return self.copies.get(index) or (None if flags & REUSED else self.read(at, count * 4))

    def seen_words(self, at: int, count: int) -> bytes | None:
        start = at - self.seen[0]
        return self.seen[1][start:start + count * 4] if 0 <= start and start + count * 4 <= len(self.seen[1]) else None

    def place(self, at: int) -> Memory | None:
        return next((one for one in self.memory if one.gpu <= at < one.gpu + one.size), None)


class Pack:
    def __init__(self, paths: list[Path], record: Record) -> None:
        self.programs, self.starts, self.wrong = [], [], []
        libraries = [Library(path) for path in paths if path.exists()]
        for name, at, size in sorted(record.placed, key=lambda one: one[1]):
            code = record.read(at, size)
            known = [one for library in libraries if name >> 24 in library.programs for one in self.known(library, name >> 24, name & 0xFFFFFF, at)]
            known.sort(key=lambda one: one[1] != code)
            program, words = known[0] if known else (Program("a shader the pack does not have", False, 0, TEXTURES, IMAGES, 16, at, size, 0), code)
            if words != code:
                self.wrong.append(f"the code of {program.name} in memory is not the code of the pack")
            self.programs.append(program)
            self.starts.append(at)

    def known(self, library: Library, place: int, inside: int, at: int) -> list[tuple[Program, bytes]]:
        data, variants = library.plain(place), library.programs[place][4]
        entries = [Entry(*ENTRY.unpack_from(data, k * library.entry_size)) for k in range(variants)]
        entry = next((one for one in entries if inside in (one.code_at, one.fast_at)), None)
        if not entry:
            return []
        _, _, control, size, programs_at, _ = struct.unpack_from("<6I", data, inside)
        registers = struct.unpack_from("<3I", data, inside + programs_at)[2]
        program = Program(f"{entry.hash:016x}", inside == entry.fast_at, entry.wide, entry.textures, entry.images, min(entry.buffers, 16), at, size, registers)
        return [(program, data[inside + control:inside + control + size])]

    def holding(self, at: int) -> Program | None:
        k = bisect.bisect_right(self.starts, at) - 1
        return self.programs[k] if k >= 0 and at < self.programs[k].at + self.programs[k].size else None


class Work:
    def __init__(self, kind: str, about: str) -> None:
        self.kind, self.about, self.lines, self.problems, self.raw = kind, about, [], [], []


class Stream:
    def __init__(self) -> None:
        self.mode = self.method = self.left = 0
        self.engine, self.start = "", False

    def send(self, value: int) -> None:
        raise NotImplementedError

    def ended(self) -> None:
        pass

    def broken(self, word: int, at: int, words: tuple[int, ...]) -> None:
        pass

    def skip(self, count: int) -> None:
        self.left = max(self.left - count, 0)

    def feed(self, words: tuple[int, ...]) -> None:
        for at, word in enumerate(words):
            if self.left:
                self.send(word)
                self.left -= 1
                if self.mode == 1 or (self.mode == 5 and self.start):
                    self.method += 1
                self.start = False
                if not self.left:
                    self.ended()
            elif word:
                self.mode, amount, self.engine, self.method = word >> 29, word >> 16 & 0x1FFF, SUBCHANNELS.get(word >> 13 & 7, "?"), word & 0x1FFF
                self.start = True
                if self.mode not in (1, 3, 4, 5) or self.engine == "?":
                    self.broken(word, at, words)
                elif self.mode == 4:
                    self.send(amount)
                    self.ended()
                else:
                    self.left = amount


class Check(Stream):
    def __init__(self, names: "Names") -> None:
        super().__init__()
        self.names, self.where, self.origin, self.problems = names, "", "", []

    def send(self, value: int) -> None:
        if self.start and self.method and (self.engine, self.method) not in self.names.known:
            self.problems.append(f"{self.where}: {self.engine} method {self.method:#x} is none deko3d writes")

    def broken(self, word: int, at: int, words: tuple[int, ...]) -> None:
        near = " ".join(f"{one:08x}" for one in words[max(at - 3, 0):at + 5])
        self.problems.append(f"{self.where}: word {at} = {word:#010x} is no command{self.origin}, around it: {near}")


class Reader(Stream):
    def __init__(self, record: Record, pack: Pack) -> None:
        super().__init__()
        self.record, self.pack, self.names, self.where_now = record, pack, Names(), 0
        self.registers, self.works, self.raw = {}, [], []
        self.constants, self.select, self.selected = bytearray(4096), 0, None
        self.programs, self.uniforms = {}, {}
        self.shader, self.buffers, self.handles, self.compute_uniforms = None, {}, {}, {}
        self.macro, self.marks, self.loose = [], [], []
        self.base = record.code_at & ~0xFFFFFFFF if record.code_at else 0

    def run(self) -> None:
        body, at = self.record.one("list"), 0
        while at + 8 <= len(body):
            head = struct.unpack_from("<Q", body, at)[0]
            kind, extra, arg = head & 255, head >> 8 & 0xFFFFFF, head >> 32
            if kind == WORDS:
                for k in range(arg):
                    place, count, _ = struct.unpack_from("<QII", body, at + 8 + 16 * k)
                    self.words(place, count)
            elif kind == SHADER:
                self.shader = (arg, *struct.unpack_from("<12I", body, at + 8))
            elif kind == BUFFER:
                target = self.compute_uniforms if extra < 16 else self.buffers
                target[extra % 16 if extra < 16 else extra - 16] = Buffer(struct.unpack_from("<Q", body, at + 8)[0], arg)
            elif kind == HANDLE:
                self.handles[extra] = arg
            elif kind == DISPATCH:
                self.dispatch((arg, *struct.unpack_from("<II", body, at + 8)), None)
            elif kind == INDIRECT:
                self.dispatch(None, struct.unpack_from("<Q", body, at + 8)[0])
            at += ITEM_SIZES[kind] + (16 * arg if kind == WORDS else 0)

    def words(self, place: int, count: int) -> None:
        body = self.record.read(place, count * 4)
        if body is None:
            self.loose.append(f"{count} command words at {place:#x} are not in the record: {self.where(place)}")
            self.skip(count)
            return
        self.where_now = place
        self.feed(struct.unpack(f"<{count}I", body))

    def ended(self) -> None:
        if self.macro:
            self.macro_done()

    def broken(self, word: int, at: int, words: tuple[int, ...]) -> None:
        self.loose.append(f"word {word:#010x} near {self.where_now:#x} is not a command")

    def send(self, value: int) -> None:
        method = self.method
        if self.engine == "3D" and method >= 0xE00:
            self.macro.append((method, value))
            return
        self.raw.append(f"{self.engine} {self.names.of(self.engine, method)} = {value:#x}")
        self.registers[self.engine, method] = value
        if self.engine == "3D":
            if method == LOAD_AT:
                self.select = value
            elif LOAD_DATA <= method < LOAD_DATA + 16:
                if self.selected is None:
                    struct.pack_into("<I", self.constants, self.select, value) if self.select < 4092 else None
                self.select += 4
            elif method == SELECTOR:
                self.selected = value
            elif method >= BIND and method < BIND + 40 and (method - BIND) % 8 == 4:
                stage, slot = (method - BIND) // 8, value >> 4 & 31
                if value & 1 and self.selected is not None:
                    at = (self.registers.get(("3D", SELECTOR + 1), 0) & 255) << 32 | self.registers.get(("3D", SELECTOR + 2), 0)
                    self.uniforms[stage, slot] = Buffer(at, self.selected)
                else:
                    self.uniforms.pop((stage, slot), None)
            elif method == REPORT + 3:
                at = (self.registers.get(("3D", REPORT), 0) & 255) << 32 | self.registers.get(("3D", REPORT + 1), 0)
                if at == self.record.mark:
                    self.marks.append((len(self.works), self.registers["3D", REPORT + 2]))
        elif self.engine == "Copy" and method == 0xC0:
            self.copy(value)
        elif self.engine == "2D" and self.names.of("2D", method).endswith("SrcY0"):
            self.add(Work("picture", "2D copy"))

    def macro_done(self) -> None:
        method, values = self.macro[0][0], [value for _, value in self.macro]
        self.macro = []
        self.raw.append(f"3D {self.names.of('3D', method)}({', '.join(f'{value:#x}' for value in values)})")
        if method == SELECT:
            self.select, self.selected = values[0] * 4, None
        elif method == BIND_PROGRAM and len(values) >= 6:
            self.programs[values[0]] = values[1:]
            self.registers["3D", PROGRAM + values[0] * 16] = 1
        elif method in DRAWS:
            self.draw(method, values)
        elif method in CLEARS:
            self.add(Work("pass", f"clear {values}"))

    def add(self, work: Work) -> None:
        work.raw, self.raw = self.raw, []
        self.works.append(work)

    def where(self, at: int) -> str:
        place = self.record.place(at)
        return f"{PLACES[place.kind]}+{at - place.gpu:#x}" if place else "nobody gave this address to the GPU"

    def check_range(self, work: Work, name: str, buffer: Buffer, write_size: bool = True) -> None:
        place = self.record.place(buffer.at)
        work.lines.append(f"{name}: {buffer.at:#x}, {buffer.size} bytes, {self.where(buffer.at)}")
        if not place:
            work.problems.append(f"{name}: the GPU does not know {buffer.at:#x}")
        elif buffer.at + buffer.size > place.gpu + place.size and buffer.size != 0xFFFFFFFF:
            work.problems.append(f"{name}: {buffer.at + buffer.size - place.gpu - place.size} bytes past the end of its memory")

    def check_uniform(self, work: Work, name: str, buffer: Buffer) -> None:
        self.check_range(work, name, buffer)
        if buffer.at & 255 or buffer.size > 65536 or buffer.size & 255:
            work.problems.append(f"{name}: a constant buffer needs an address and a size in steps of 256 and at most 65536 bytes")

    def check_program(self, work: Work, name: str, offset: int, registers: int, buffers: dict[int, Buffer]) -> Program | None:
        place = self.base + offset
        program = self.pack.holding(place)
        if not program:
            work.problems.append(f"{name}: no program at {place:#x}")
            return None
        work.lines.append(f"{name}: {program.name}{' fast code' if program.fast else ''}, at {place:#x}, {registers} registers")
        if program.registers and program.registers != registers:
            work.problems.append(f"{name}: {registers} registers given, the program needs {program.registers}")
        if registers > MOST_REGISTERS:
            work.problems.append(f"{name}: {registers} registers are more than {MOST_REGISTERS}")
        for slot, buffer in buffers.items():
            if program.fast and program.wide >> slot & 1 and buffer.at & 15:
                work.problems.append(f"{name}: buffer {slot} at {buffer.at:#x} is read 16 bytes at a time and is not aligned to 16")
        return program

    def check_handle(self, work: Work, name: str, handle: int, sampler: bool) -> None:
        image = handle & 0xFFFFF
        body = self.record.read(self.record.pieces["pictures"][0][0] + image * 32, 32) if "pictures" in self.record.pieces else None
        if body is None:
            work.problems.append(f"{name}: picture {image} is outside the list")
            return
        words = struct.unpack("<8I", body)
        at = (words[2] & 0xFFFF) << 32 | words[1]
        work.lines.append(f"{name}: picture {image}{f', sampler {handle >> 20}' if sampler else ''}, {(words[4] & 0xFFFF) + 1}x{(words[5] & 0xFFFF) + 1} at {at:#x}")
        if not any(words):
            work.problems.append(f"{name}: picture {image} has no description")

    def check_bindings(self, work: Work, name: str, program: Program | None, buffers: dict[int, Buffer], handles: dict[int, int]) -> None:
        if not program:
            return
        for slot in range(program.buffers):
            self.check_range(work, f"{name}buffer {slot}", buffers[slot]) if slot in buffers else work.problems.append(f"{name}buffer {slot} is not given")
        for slot in range(program.textures):
            self.check_handle(work, f"{name}texture {slot}", handles[slot], True) if slot in handles else work.problems.append(f"{name}texture {slot} is not given")
        for slot in range(program.images):
            at = TEXTURES + slot
            self.check_handle(work, f"{name}image {slot}", handles[at], False) if at in handles else work.problems.append(f"{name}image {slot} is not given")

    def dispatch(self, groups: tuple[int, int, int] | None, indirect: int | None) -> None:
        work = Work("compute", "")
        if indirect is not None:
            body = self.record.read(indirect, 12)
            work.lines.append(f"groups are read from {indirect:#x}, {self.where(indirect)}")
            groups = struct.unpack("<3I", body) if body else None
            if indirect & 3:
                work.problems.append("the address of the groups is not aligned to 4")
        work.about = f"groups {'x'.join(map(str, groups)) if groups else 'unknown'}"
        if groups and max(groups) > MOST_GROUPS:
            work.problems.append(f"more than {MOST_GROUPS} groups on one side")
        if groups and not all(groups):
            work.problems.append("no groups to run")
        if not self.shader:
            work.problems.append("no program is bound")
            return self.add(work)
        offset, data_at, data_size, registers, barriers, shared, low, high, stack, scratch, *sides = self.shader
        program = self.check_program(work, "program", offset, registers, self.buffers)
        work.lines.append(f"group {'x'.join(map(str, sides))}, {barriers} barriers, shared {shared}, local {low}+{high}, stack {stack}, scratch {scratch}")
        if shared > MOST_SHARED:
            work.problems.append(f"{shared} bytes of shared memory are more than {MOST_SHARED}")
        if sides[0] * sides[1] * sides[2] > MOST_THREADS:
            work.problems.append(f"more than {MOST_THREADS} threads in a group")
        for slot, buffer in sorted(self.compute_uniforms.items()):
            if buffer.size:
                self.check_uniform(work, f"constants {slot}", buffer)
        self.check_bindings(work, "", program, self.buffers, self.handles)
        self.add(work)

    def draw(self, method: int, values: list[int]) -> None:
        work = Work("draw", f"{'indexed ' if method == 0xE08 else ''}primitive {values[0] & 0xFFFF:#x}, count {values[1]}, instances {values[2]}")
        for number, (_, offset, registers, _, _) in sorted((k, v[:5]) for k, v in self.programs.items()):
            stage = number - 1
            if stage < 0 or not self.registers["3D", PROGRAM + number * 16] & 1:
                continue
            name, start = STAGES[stage], STAGE_START + stage * STAGE_BYTES
            raw = struct.unpack_from("<QIIQIIQIIQIIQIIQIIQIIQIIQIIQIIQIIQIIQIIQIIQIIQII", self.constants, start + (TEXTURES + IMAGES) * 4)
            buffers = {k: Buffer(raw[k * 3], raw[k * 3 + 1]) for k in range(16)}
            program = self.check_program(work, name, offset, registers, buffers)
            handles = struct.unpack_from(f"<{TEXTURES + IMAGES}I", self.constants, start)
            for (whose, slot), buffer in sorted(self.uniforms.items()):
                if whose == stage and slot >= 2:
                    self.check_uniform(work, f"{name} constants {slot - 2}", buffer)
            self.check_bindings(work, f"{name} ", program, buffers, dict(enumerate(handles)))
        self.add(work)

    def copy(self, flags: int) -> None:
        registers = self.registers
        source, target = ((registers.get(("Copy", at), 0) & 255) << 32 | registers.get(("Copy", at + 1), 0) for at in (0x100, 0x102))
        size = registers.get(("Copy", 0x106), 0)
        work = Work("copy", f"{size} bytes from {source:#x} to {target:#x}")
        if flags >> 7 & 3 == 3:
            self.check_range(work, "from", Buffer(source, size))
            self.check_range(work, "to", Buffer(target, size))
        self.add(work)


class Writers(Stream):
    def __init__(self, record: Record, pack: Pack, names: Names) -> None:
        super().__init__()
        self.record, self.pack, self.names, self.registers = record, pack, names, {}
        self.found, self.jobs, self.inline = {}, {}, None
        self.base = record.code_at & ~0xFFFFFFFF if record.code_at else 0

    def value(self, engine: str, name: str, more: int = 0) -> int:
        return self.registers.get((engine, self.names.number(engine, name) + more), 0)

    def address(self, engine: str, name: str) -> int:
        return (self.value(engine, name) & 0xFF) << 32 | self.value(engine, name, 1)

    def write(self, who: str, at: int, size: int) -> None:
        if at:
            self.found[who, at] = max(size, self.found.get((who, at), 0))

    def send(self, value: int) -> None:
        engine, method = self.engine, self.method
        if engine == "3D" and method >= 0xE00:
            if method in (*DRAWS, *CLEARS) and self.start:
                self.targets()
            return
        self.registers[engine, method] = value
        if engine in ("Compute", "Inline") and method == 0x6C:
            at, size = self.address(engine, "OffsetOut"), self.value(engine, "LineLengthIn") * max(self.value(engine, "LineCount"), 1)
            self.inline = [at, size, bytearray()]
            self.write("a job or constants from the command list", at, size)
        elif engine in ("Compute", "Inline") and method == 0x6D and self.inline:
            self.inline[2] += struct.pack("<I", value)
            if len(self.inline[2]) >= self.inline[1]:
                self.jobs[self.inline[0]] = bytes(self.inline[2])
                self.inline = None
        elif engine == "Compute" and method == 0xAD:
            self.job(self.jobs.get(value << 8, b""))
        elif engine == "Copy" and method == 0xC0:
            lines = max(self.value("Copy", "LineCount"), 1) if value >> 9 & 1 else 1
            self.write("copy", self.address("Copy", "OffsetOut"), max(self.value("Copy", "LineLengthIn"), self.value("Copy", "PitchOut") if lines > 1 else 0) * lines)
        elif engine == "2D" and self.names.of("2D", method).endswith("SrcY0"):
            self.write("2D copy", self.address("2D", "SetDstOffset"), max(self.value("2D", "SetDstPitch"), self.value("2D", "SetDstWidth") * 4) * self.value("2D", "SetDstHeight"))
        elif engine == "3D" and method == REPORT + 3:
            self.write("mark", self.address("3D", "SetReportSemaphoreOffset"), 16)

    def targets(self) -> None:
        for k in range(8):
            at = 0x200 + 16 * k
            fields = [self.registers.get(("3D", at + n), 0) for n in range(8)]
            if fields[4]:
                self.write(f"color target {fields[2]}x{fields[3]}", (fields[0] & 0xFF) << 32 | fields[1], fields[7] * 4 * max(fields[6] & 0xFFFF, 1))
        if self.value("3D", "DepthTargetEnable"):
            self.write(f"depth target {self.value('3D', 'DepthTargetHorizontal')}x{self.value('3D', 'DepthTargetVertical')}", self.address("3D", "DepthTargetAddr"), self.value("3D", "DepthTargetLayerStride") * 4 * max(self.value("3D", "DepthTargetArrayMode") & 0xFFFF, 1))

    def job(self, body: bytes) -> None:
        if len(body) < JOB_DATA + STAGE_BYTES:
            return
        program = self.pack.holding(self.base + struct.unpack_from("<I", body, 0x20)[0])
        name = program.name if program else "an unknown program"
        handles = struct.unpack_from(f"<{TEXTURES + IMAGES}I", body, JOB_DATA)
        for slot in range(program.buffers if program else 16):
            at, size = struct.unpack_from("<QI", body, JOB_DATA + (TEXTURES + IMAGES) * 4 + slot * 16)
            self.write(f"compute {name}, buffer {slot} if it writes there", at, size)
        for slot in range(program.images if program else 0):
            words = picture_words(self.record, handles[TEXTURES + slot] & 0xFFFFF)
            if words:
                self.write(f"compute {name}, image {slot}", (words[2] & 0xFFFF) << 32 | words[1], ((words[4] & 0xFFFF) + 1) * ((words[5] & 0xFFFF) + 1) * 4)


def merged(found: dict[tuple[str, int], int]) -> list[tuple[str, int, int]]:
    out = []
    for (who, start), size in sorted(found.items()):
        if out and out[-1][0] == who and start <= out[-1][1] + out[-1][2] + PAGE:
            out[-1] = (who, out[-1][1], max(out[-1][2], start + size - out[-1][1]))
        else:
            out.append((who, start, size))
    return out


def picture_words(record: Record, number: int) -> tuple[int, ...] | None:
    body = record.read(record.pieces["pictures"][0][0] + number * 32, 32) if "pictures" in record.pieces else None
    return struct.unpack("<8I", body) if body else None


def spans(places: list[int]) -> list[tuple[int, int]]:
    out = []
    for at in places:
        if out and at == out[-1][0] + out[-1][1]:
            out[-1] = (out[-1][0], out[-1][1] + 1)
        else:
            out.append((at, 1))
    return out


def content(words: list[int]) -> str:
    numbers = struct.unpack(f"<{len(words)}f", struct.pack(f"<{len(words)}I", *words))
    usual = sum(word == 0 or 1e-6 < abs(number) < 1e6 for word, number in zip(words, numbers))
    look = "one value everywhere, a fill or a clear" if len(words) > 3 and len(set(words)) == 1 else "looks like fractions" if usual > 0.8 * len(words) and any(words) else "looks like integers"
    return f"{look}; hex {' '.join(f'{word:08x}' for word in words[:8])}; fractions {' '.join(f'{number:.4g}' for number in numbers[:8])}; integers {' '.join(map(str, words[:8]))}"


def damage(title: str, at: int, sent: tuple[int, ...], other: tuple[int, ...], writers: Writers, reader: Reader) -> list[str]:
    changed = [k for k in range(len(sent)) if sent[k] != other[k]]
    runs = spans(changed)
    steps = {after[0] - before[0] for before, after in zip(runs, runs[1:])}
    shape = f"{len(changed)} words in {len(runs)} runs of {min(run[1] for run in runs)} to {max(run[1] for run in runs)} words" + (f", every {steps.pop() * 4} bytes" if len(steps) == 1 else "")
    first = at + changed[0] * 4
    out = [f"{title}: {shape}, from {first:#x} to {at + changed[-1] * 4 + 4:#x}, {reader.where(first)}", f"  sent: {content([sent[k] for k in changed])}", f"  there: {content([other[k] for k in changed])}", "  who writes nearest, in this batch and the one before:"]
    near = sorted(((0 if start <= first < start + size else start - first if start > first else first - start - size, who, start, size) for who, start, size in merged(writers.found)))
    return out + [f"    {'covers it' if not far else f'{far} bytes ' + ('above' if start > first else 'below')}: {who}, {size} bytes at {start:#x}, {reader.where(start)}" for far, who, start, size in near[:NEAREST]]


def lists_problems(record: Record, reader: Reader, pack: Pack) -> list[str]:
    writers, check = Writers(record, pack, reader.names), Check(reader.names)
    rows = [(index, at, count, flags, record.row(index)) for index, (at, count, flags) in enumerate(record.sent)]
    for index, at, count, flags, body in rows:
        place = record.place(at)
        commands = place and PLACES[place.kind] in ("commands", "deko3d")
        for stream in (writers, check):
            if not body or not commands:
                stream.skip(count)
            else:
                check.where = f"piece {index} of {len(rows)}, {at:#x}, {reader.where(at)}"
                check.origin = " and was SENT SO" if flags & KEPT else ", sent so or written over since"
                stream.feed(struct.unpack(f"<{count}I", body))
    out = []
    for index, at, count, flags, body in rows:
        now = record.read(at, count * 4)
        if flags & KEPT and not flags & (REUSED | BEFORE) and now and now != body:
            out += damage(f"piece {index} was WRITTEN OVER after it was sent", at, struct.unpack(f"<{count}I", body), struct.unpack(f"<{count}I", now), writers, reader)
        seen = None if flags & BEFORE else record.seen_words(at, count)
        if flags & KEPT and seen and seen != body:
            out += damage(f"piece {index} looked DIFFERENT TO THE GPU when the batch began", at, struct.unpack(f"<{count}I", body), struct.unpack(f"<{count}I", seen), writers, reader)
    return out or check.problems


def pairs(calls: list[Call], works: list[Work]) -> list[list[Work]]:
    out, at = [], 0
    for call in calls:
        kind, taken = KINDS[call.kind], []
        wanted = call.count if kind == "pass" or (kind == "draw" and call.arguments) else (call.count + COPY_MOST - 1) // COPY_MOST if kind == "copy" else 1
        kinds = {"picture": ("picture", "copy"), "screen": ("picture",)}.get(kind, (kind,))
        while at < len(works) and len(taken) < wanted and works[at].kind in kinds:
            taken.append(works[at])
            at += 1
        out.append(taken)
    return out


def words_of(call: Call) -> str:
    kind = KINDS[call.kind]
    if kind == "compute":
        return f"compute {call.hash:016x}, groups " + (f"from {call.arguments:#x}" if call.arguments else f"{call.count}x{call.width}x{call.height}") + (", fast code" if call.fast else "")
    if kind == "draw":
        return f"draw {call.hash:016x}, vertex shader {call.other:016x}, count {call.count}, {call.width}x{call.height}" + (f", arguments at {call.arguments:#x}" if call.arguments else "") + (", fast code" if call.fast else "")
    if kind == "copy":
        return f"copy of {call.count} bytes from {call.other:#x} to {call.hash:#x}"
    if kind == "pass":
        return f"pass with {call.count} clears, {call.width}x{call.height}"
    return f"{kind} {call.hash:#x}, {call.width}x{call.height}"


def show(number: int, call: Call, works: list[Work], sign: str, full: bool, raw: bool) -> None:
    print(f"{sign} call {number}: {words_of(call)}")
    for work in works:
        for problem in work.problems:
            print(f"    WRONG: {problem}")
        for line in [work.about, *work.lines] if full else []:
            print(f"    {line}")
        for line in work.raw if raw else []:
            print(f"      {line}")


def main() -> int:
    parser = argparse.ArgumentParser(description="Reads gpu-stop.bin, the record the port leaves when the GPU stops")
    parser.add_argument("record", type=Path)
    parser.add_argument("--pack", type=Path, nargs="*", default=[ROOT / "out/shaders/all.bin", ROOT / "out/shaders/shaders.bin"])
    parser.add_argument("--call", type=int, help="only this call, with every command word before it")
    parser.add_argument("--all", action="store_true", help="every call of the batch, not only the ones that did not finish")
    args = parser.parse_args()
    record = Record(args.record / "gpu-stop.bin" if args.record.is_dir() else args.record)
    pack = Pack(args.pack, record)
    reader = Reader(record, pack)
    reader.run()
    passed, end = record.passed - record.first, record.suspects_end - record.first
    print(f"{record.why}\nframe {record.frame}, batch {record.batch}: {passed} of {len(record.calls)} calls let the last mark through, suspects are calls {passed} to {end - 1}")
    if not record.whole:
        print("the list of commands is broken")
    lists = lists_problems(record, reader, pack)
    print(f"{len(record.sent)} pieces of commands in this batch, the one before and those after; {len(record.copies)} with a copy; the GPU showed what it saw of {len(record.seen[1]) // 1024} KB")
    for line in [*pack.wrong, *(lists or reader.loose)[:LISTS_SHOWN]]:
        print(line if line.startswith(" ") else f"WRONG: {line}")
    if not lists and record.copies:
        print("the commands are what was sent, every word reads as a command" + (", and the GPU saw the same when the batch began" if record.seen[1] else ""))
    matched = pairs(record.calls, reader.works)
    for number, (call, works) in enumerate(zip(record.calls, matched)):
        guilty = passed <= number < end
        if args.call == number or (args.call is None and (args.all or number >= passed or any(work.problems for work in works))):
            show(number, call, works, ">" if guilty else " ", guilty or args.call == number, args.call == number)
    return 0


if __name__ == "__main__":
    sys.exit(main())

import re
import struct
from collections.abc import Iterable, Iterator
from dataclasses import dataclass, replace
from functools import cached_property
from itertools import product

from psarc import Archive
from shader_files import COLOR_OUT, COMPUTE, FOOTER, FOOTER_SIZE, LABEL_LIST, LABELS, PIXEL, RG16F, RGBA8, RGBA16F, RSRC1, RSRC2, STAGES, VERTEX, common_runtime, pixel_runtime, vertex_runtime
from states import Program, State, Stream, place

SUFFIXES, ANY_STAGE, HEADER, HEADER_SKIP, HEADER_SIZE, ABOUT, DIRECT = (".cxo", ".pxo", ".vxo"), "xo", b"Shdr", 8, 4, struct.Struct("<7sBIBB2xQI"), 16
TITLE, ENTRY, MEMBER, SLOT = struct.Struct("<7I"), struct.Struct("<6I"), struct.Struct("<9I"), struct.Struct("<4B")
MOST_ENTRIES, MOST_MEMBERS, SPARE, INTERFACE, MOST_ORDERS = 128, 2000, 64, 40, 2
READ, SAMPLER, CONSTANTS, WRITTEN, TABLE, FETCH, REST, REST_AT = 0, 1, 2, 4, 10, 18, 27, 12
WAYS = {0x0C: WRITTEN, 0x0E: WRITTEN, 0x0F: WRITTEN, 0x11: WRITTEN, 0x12: WRITTEN, 0x13: WRITTEN, 0x16: CONSTANTS}
ANY_WAY, SEVERAL_SAMPLES, NOT_BOUND, NEVER_DRAWN = (READ, WRITTEN, SAMPLER), 0x08, {0x08, 0x1B}, {0x3EC8819A}
TYPED, STRUCTURED, RAW, CONSTANT = {0x00, 0x0C}, {0x0A, 0x12}, {0x0B, 0x13}, 0x16
VIEWS = {0x02: 9, 0x03: 10, 0x04: 11, 0x06: 13, 0x07: 11, 0x0E: 9, 0x0F: 10, 0x11: 13}
ELEMENTS = {0: (4, 0x20027204), 1: (8, 0x2005F22C), 2: (12, 0x2006F3AC), 3: (16, 0x20077FAC), 12: (4, 0x20024004), 13: (8, 0x2005C02C), 14: (12, 0x2006C3AC), 15: (16, 0x20074FAC)}
IMAGES = {0: (0x1C2, 0x204), 1: (0x1C5, 0x22C), 2: (0x1C6, 0x3AC), 3: (0x1CC, 0xFAC), 12: (0x104, 0x204), 13: (0x10B, 0x22C), 15: (0x10C, 0xFAC)}
STRUCTURED_WORD, RAW_WORD, CONSTANT_STRIDE, CONSTANT_WORD = 0x20027204, 0x2000C004, 16 << 16, 0x20077FAC
VERTEX_COUNT, VERTEX_SLOTS, SOME_PLACE, SOME_RECORDS, COLOR, BYTE_COLOR = 11, 12, 0x100000, 0x10000, 4, (4, 0x20050FAC)
LOAD_TABLE, WAIT_LOADED, FETCH_FORMAT, FETCH_FROM, FETCH_END = 0xC0800300, 0xBF8C007F, 0xE0002000, 0x80000000, (0xBF8C0000, 0xBE802000)
QUAD_STRIDE, MESH_BUFFERS = 64, {"t_indexStream": ((2 << 16, 0x20014004),), "t_posStream": ((0, 0x2000C004), (12 << 16, 0x2006F3AC)), "t_uvStream": ((8 << 16, 0x2005F22C),)}
BLENDED, BLENDED_INDEX = ("b_input", "b_delta"), "b_index"
CHANNELS = (0xFAC, 0x3AC, 0x22C, 0x204, 0x924, 0x800, 0xF2E)
FIRST_LABEL, THREADS, GROUP_IDS, GROUP_MEMORY, COMPUTE_AT = 0x0F, 8, 7, 15, 432
TARGETS = (RGBA16F, (6, 7, (4, 5, 6, 0)), RGBA8, (1, 0, (4, 0, 0, 0)), (3, 0, (4, 5, 0, 0)), (2, 7, (4, 0, 0, 0)), RG16F, (4, 7, (4, 0, 0, 0)), (14, 7, (4, 5, 6, 7)), (9, 0, (6, 5, 4, 7)))


@dataclass(frozen=True)
class Slot:
    way: int
    number: int
    register: int


@dataclass(frozen=True)
class Entry:
    name: str
    number: int
    size: int
    kind: int
    element: int


@dataclass(frozen=True)
class Member:
    name: str
    offset: int
    size: int
    count: int
    first: int


def text(data: bytes, at: int) -> str:
    return data[at:data.index(b"\0", at)].decode("latin1")


class Description:
    def __init__(self, data: bytes) -> None:
        self.entries, self.members = [], []
        found = self.start(data)
        if found is None:
            return
        entries, _, members, *_ = TITLE.unpack_from(data, found)
        at = found + TITLE.size
        for _ in range(entries):
            number, size, kind, _, _, name = ENTRY.unpack_from(data, at)
            self.entries.append(Entry(text(data, at + ENTRY.size - 4 + name), number, size, kind & 0xFF, kind >> 16 & 0xFF))
            at += ENTRY.size
        for _ in range(members):
            _, offset, size, _, _, count, first, name, _ = MEMBER.unpack_from(data, at)
            self.members.append(Member(text(data, at + MEMBER.size - 8 + name), offset, size, count, first))
            at += MEMBER.size

    @staticmethod
    def start(data: bytes) -> int | None:
        for at in range(0, len(data) - TITLE.size, 4):
            entries, none, members, first, second, empty, names = TITLE.unpack_from(data, at)
            rest = len(data) - at - TITLE.size - entries * ENTRY.size - members * MEMBER.size - names
            if not none and not empty and 0 < entries + members and entries < MOST_ENTRIES and members < MOST_MEMBERS and 0 <= rest < SPARE + INTERFACE * ((first & 0xFF) + (second & 0xFF)):
                return at
        return None

    def after(self, at: int) -> int:
        member, inner = self.members[at], self.members[at].first
        if not member.count or inner >= len(self.members):
            return at + 1
        for _ in range(member.count):
            inner = self.after(inner)
        return inner

    def outer(self) -> Iterator[Member]:
        at = 0
        while at < len(self.members):
            yield self.members[at]
            at = self.after(at)

    def sizes(self) -> dict[str, int]:
        buffers = [entry for entry in self.entries if entry.kind in STRUCTURED]
        elements = [member for member in self.outer() if not member.name]
        return {buffer.name: element.size for buffer, element in zip(buffers, elements)} if len(buffers) == len(elements) else {}

    def inside(self, member: Member) -> Iterator[Member]:
        at = member.first
        for _ in range(member.count):
            yield self.members[at]
            at = self.after(at)


@dataclass(frozen=True)
class Service:
    data: bytes
    footer: int

    @cached_property
    def about(self) -> tuple:
        return ABOUT.unpack_from(self.data, self.footer)

    @property
    def stage(self) -> int | None:
        return STAGES.get(self.about[2] >> 2 & 15)

    @property
    def size(self) -> int:
        return self.about[2] >> 8

    @property
    def hash(self) -> int:
        return self.about[5]

    @cached_property
    def header(self) -> tuple[int, ...]:
        at = self.data.index(HEADER) + HEADER_SKIP
        words = struct.unpack_from(f"<{(self.start - at) // 4}I", self.data, at)
        return words + (0,) * LABEL_LIST

    @cached_property
    def start(self) -> int:
        at = self.data.index(HEADER) + HEADER_SKIP
        return at + HEADER_SKIP + struct.unpack_from("<I", self.data, at + 4 * HEADER_SIZE)[0]

    @cached_property
    def slots(self) -> list[Slot]:
        count = self.about[4]
        first = self.footer - (self.about[3] + count) * 4
        return [Slot(*SLOT.unpack_from(self.data, first + 4 * k)[:3]) for k in range(count)]

    @cached_property
    def description(self) -> Description:
        result = Description(self.data[self.footer + FOOTER_SIZE:])
        if not result.entries and any(slot.way in (READ, SAMPLER, WRITTEN, TABLE) for slot in self.slots):
            raise ValueError(f"the description of {self.hash:016x} is not read")
        return result

    def rest(self) -> int:
        return next((slot.register for slot in self.slots if slot.way == REST), REST_AT)

    def at(self, register: int) -> int:
        return place(register) if register < DIRECT else place(self.rest(), register - DIRECT)

    def named(self, entry: Entry, table: int) -> list[int]:
        names = re.split(r"(->|\.)", entry.name)
        member = next(member for member in self.description.members if member.name == names[0])
        way, at, repeats = [], 0, range(1)
        for outer, step, name in zip(names[::2], names[1::2], names[2::2]):
            fields = list(self.description.inside(member))
            if step == "->":
                way.append(at // 4 + (0 if way else table))
            elif outer.endswith("]"):
                repeats = range(0, member.size, fields[-1].offset + fields[-1].size - fields[0].offset)
            member = next(inner for inner in fields if inner.name == name.removesuffix("[0]"))
            at = member.offset
        return [place(*way, (at + more) // 4 + (0 if way else table)) for more in repeats]

    def direct(self, entry: Entry) -> int:
        ways = (WAYS[entry.kind], READ) if entry.kind in WAYS else ANY_WAY
        return self.at(next(slot.register for way in ways for slot in self.slots if slot.way == way and slot.number == entry.number))

    def vertex_inputs(self, header: tuple[int, ...]) -> tuple[tuple[int, int], ...]:
        first, count = VERTEX_SLOTS + len(self.slots), header[VERTEX_COUNT] & 0xFF
        return tuple((word >> 8 & 0xFF, word >> 16 & 0xFF) for word in header[first:first + count])

    @cached_property
    def fetches(self) -> bool:
        return any(slot.way == FETCH for slot in self.slots)

    @cached_property
    def places(self) -> list[tuple[int, Entry]]:
        table = next((slot.register for slot in self.slots if slot.way == TABLE), None)
        entries = [entry for entry in self.description.entries if entry.kind not in NOT_BOUND]
        return [(at, entry) for entry in entries for at in ([self.direct(entry)] if table is None else self.named(entry, table))]

    def inputs(self) -> list[int]:
        count = self.header[LABELS] & 0xFF
        words = self.header[:len(self.header) - LABEL_LIST][-((count + 1) // 2):]
        return [(words[k // 2] >> 16 * (k % 2) & 0xFFFF) - FIRST_LABEL & 31 for k in range(count)]


def bound(entry: Entry, channels: int, sizes: dict[str, int]) -> tuple[int, int]:
    if entry.kind in STRUCTURED:
        return sizes.get(entry.name, entry.size) << 16, STRUCTURED_WORD
    if entry.kind in RAW:
        return 0, RAW_WORD
    if entry.kind == CONSTANT:
        return CONSTANT_STRIDE, CONSTANT_WORD
    if entry.kind in TYPED:
        stride, word = ELEMENTS[entry.element]
        return stride << 16, word
    if entry.kind in VIEWS:
        form, order = IMAGES[entry.element]
        return form << 20, VIEWS[entry.kind] << 28 | (channels if WAYS.get(entry.kind) == WRITTEN else order)
    raise ValueError(f"{entry.name} is a resource of an unknown kind {entry.kind:#x}")


def blended(service: Service) -> list[dict[int, tuple[int, int]]]:
    streams = [[at for at, entry in service.places if entry.name.endswith(f"].{name}")] for name in BLENDED]
    indices = {at: MESH_BUFFERS["t_indexStream"][0] for at, entry in service.places if entry.name.endswith(f"].{BLENDED_INDEX}")}
    vectors = [(stride << 16, word) for stride, word in (ELEMENTS[2], ELEMENTS[3])]
    return [indices | {at: vectors[k >= shorter] for places in streams for k, at in enumerate(places)} for shorter in range(len(indices) + 1)]


def bindings(service: Service) -> list[tuple[Stream, ...]]:
    written = [at for at, entry in service.places if entry.kind in VIEWS and WAYS.get(entry.kind) == WRITTEN]
    constants, several = {service.at(slot.register): (CONSTANT_STRIDE, CONSTANT_WORD) for slot in service.slots if slot.way == CONSTANTS}, []
    sizes, meshes = service.description.sizes(), {at: MESH_BUFFERS[entry.name] for at, entry in service.places if entry.name in MESH_BUFFERS}
    for orders, streams, passes in product(product(CHANNELS, repeat=min(len(written), MOST_ORDERS)), product(*meshes.values()), blended(service)):
        order = dict(zip(written, orders + orders[-1:] * len(written)))
        words = constants | {at: bound(entry, order.get(at, 0), sizes) for at, entry in service.places} | dict(zip(meshes, streams)) | passes
        several.append(tuple(Stream(at, *pair) for at, pair in words.items()))
    return several


def compute_runtime(header: tuple[int, ...]) -> bytes:
    result, groups = common_runtime(header, COMPUTE, 0), header[RSRC2]
    struct.pack_into("<4I3B", result, COMPUTE_AT, (groups >> GROUP_MEMORY & 0x1FF) * 512, *header[THREADS:THREADS + 3], *(groups >> GROUP_IDS + k & 1 for k in range(3)))
    return bytes(result)


def fetch_code(header: tuple[int, ...], registers: Iterable[tuple[int, int]]) -> bytes:
    free = (header[RSRC2] >> 1 & 31) + 3 & ~3
    room = max(1, ((header[RSRC1] >> 6 & 15) * 8 + 8 - free) // 4)
    words, inputs = [], list(enumerate(registers))
    for first in range(0, len(inputs), room):
        batch = inputs[first:first + room]
        words += [LOAD_TABLE | free + 4 * k << 15 | 4 * number for k, (number, _) in enumerate(batch)] + [WAIT_LOADED]
        for k, (_, (register, count)) in enumerate(batch):
            words += [FETCH_FORMAT | count - 1 << 18, FETCH_FROM | free // 4 + k << 16 | register << 8]
    return struct.pack(f"<{len(words) + 2}I", *words, *FETCH_END)


def vertex_table(fields: Iterable[tuple[int, int]]) -> bytes:
    return b"".join(struct.pack("<4I", SOME_PLACE, stride, SOME_RECORDS, word) for stride, word in fields)


def vertex_tables(service: Service) -> list[bytes]:
    counts, several = [count for _, count in service.vertex_inputs(service.header)], {}
    for first in range(len(counts) + 1):
        fields = [BYTE_COLOR if count == COLOR and k >= first else ELEMENTS[count - 1] for k, count in enumerate(counts)]
        for stride in (sum(size for size, _ in fields), QUAD_STRIDE):
            several[vertex_table((stride << 16, word) for _, word in fields)] = None
    return list(several)


def fetching(program: Program, code: bytes, tables: list[bytes]) -> None:
    program.extra = code + b"".join(tables)
    places = [program.extra_at + len(code) + k * len(tables[0]) for k in range(len(tables))]
    program.states = [replace(state, user=struct.pack("<2Q", program.extra_at, at) + bytes(48)) for state in program.states for at in places]


def runtimes(service: Service) -> list[bytes]:
    if service.stage == VERTEX:
        return [vertex_runtime(service.header, rectangles) for rectangles in (False, True)]
    if service.stage == COMPUTE:
        return [compute_runtime(service.header)]
    count = sum(1 for k in range(8) if service.header[COLOR_OUT] >> 4 * k & 15)
    targets = [(), *((target,) * count for target in TARGETS)] if count else [(), (RGBA16F,)]
    return [pixel_runtime(service.header, service.inputs(), several, False) for several in targets]


def service_shaders(name: str, archive: Archive, known: set[int]) -> Iterable[Program]:
    for number, entry in enumerate(archive.entries):
        if not entry.name.endswith(SUFFIXES):
            if entry.name.endswith(ANY_STAGE):
                print(f"{entry.name} is left out: it is of another stage")
            continue
        data = archive.read(entry)
        service = Service(data, data.index(FOOTER))
        if service.stage is None:
            raise ValueError(f"{entry.name} is of an unknown stage")
        if service.hash in known | NEVER_DRAWN:
            continue
        if any(entry.kind == SEVERAL_SAMPLES for entry in service.description.entries):
            print(f"{service.hash:016x} reads an image of several samples, taken for a plain one: {entry.name}")
        known.add(service.hash)
        states = [State(service.stage, bytes(64), b"", runtime, streams) for streams in bindings(service) for runtime in runtimes(service)]
        program = Program(service.hash, name, number, service.start, service.size, service.footer + FOOTER_SIZE - service.start, [], [], states)
        if service.fetches:
            fetching(program, fetch_code(service.header, service.vertex_inputs(service.header)), vertex_tables(service))
        yield program

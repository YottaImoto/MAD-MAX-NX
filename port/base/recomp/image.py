import base64
import bisect
import hashlib
import struct
from dataclasses import dataclass, field
from pathlib import Path

SELF_MAGICS = (b"O\x15=\x1d", b"T\x14\xf5\xee")
PT_LOAD, PT_DYNAMIC, PT_TLS, PT_GNU_EH_FRAME = 1, 2, 7, 0x6474E550
PT_SCE_DYNLIBDATA, PT_SCE_PROCPARAM, PT_SCE_RELRO = 0x61000000, 0x61000001, 0x61000010
DT_NEEDED, DT_INIT, DT_FINI = 1, 12, 13
DT_STRTAB, DT_STRSZ, DT_SYMTAB, DT_SYMTABSZ = 0x61000035, 0x61000037, 0x61000039, 0x6100003F
DT_JMPREL, DT_PLTRELSZ, DT_RELA, DT_RELASZ = 0x61000029, 0x6100002D, 0x6100002F, 0x61000031
DT_IMPORT_LIB, DT_EXPORT_LIB = 0x61000015, 0x61000013
R_64, R_GLOB_DAT, R_JUMP_SLOT, R_RELATIVE, R_DTPMOD64 = 1, 6, 7, 8, 16
SHN_ABS = 0xFFF1
NID_SALT = bytes.fromhex("518d64a635ded8c1e6b039b1c3e55230")
ID_DIGITS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-"


def nid(name: str) -> str:
    digest = hashlib.sha1(name.encode() + NID_SALT).digest()[:8][::-1]
    return base64.b64encode(digest).decode().rstrip("=").replace("/", "-")


def decode_id(text: str) -> int:
    value = 0
    for char in text:
        value = value * 64 + ID_DIGITS.index(char)
    return value


@dataclass
class Segment:
    kind: int
    flags: int
    offset: int
    address: int
    file_size: int
    size: int
    align: int


@dataclass
class Symbol:
    nid: str
    library: str
    kind: int
    binding: int
    section: int
    value: int
    size: int


@dataclass
class Image:
    memory: bytearray
    entry: int
    segments: list[Segment]
    symbols: list[Symbol]
    relative: list[tuple[int, int]] = field(default_factory=list)
    imported: list[tuple[int, int, int]] = field(default_factory=list)
    tags: dict[int, int] = field(default_factory=dict)
    functions: dict[int, int] = field(default_factory=dict)

    @property
    def code(self) -> Segment:
        return next(s for s in self.segments if s.kind == PT_LOAD and s.flags & 1)

    def read_only(self, address: int) -> bool:
        return any(s.address <= address < s.address + s.size and not s.flags & 2 for s in self.segments if s.kind in (PT_LOAD, PT_SCE_RELRO))

    def segment(self, kind: int) -> Segment | None:
        return next((s for s in self.segments if s.kind == kind), None)


def read_elf(path: Path) -> tuple[bytes, list[Segment], int]:
    data = path.read_bytes()
    if data[:4] not in SELF_MAGICS:
        raise ValueError(f"{path} is not a PS4 executable")
    blocks = struct.unpack_from("<H", data, 24)[0]
    base = 32 + blocks * 32
    entry, headers = struct.unpack_from("<QQ", data, base + 24)
    count = struct.unpack_from("<H", data, base + 56)[0]
    segments = []
    for index in range(count):
        kind, flags, offset, address, _, file_size, size, align = struct.unpack_from("<IIQQQQQQ", data, base + headers + index * 56)
        segments.append(Segment(kind, flags, offset, address, file_size, size, align))
    elf = bytearray(max(s.offset + s.file_size for s in segments))
    for index in range(blocks):
        flags, offset, size, _ = struct.unpack_from("<QQQQ", data, 32 + index * 32)
        if not flags & 0x800:
            continue
        if flags & 10:
            raise ValueError(f"{path} is encrypted")
        segment = segments[flags >> 20 & 0xFFF]
        elf[segment.offset:segment.offset + size] = data[offset:offset + size]
    return bytes(elf), segments, entry


def read_symbols(blob: bytes, tags: dict[int, int], pairs: list[tuple[int, int]]) -> list[Symbol]:
    strings = blob[tags[DT_STRTAB]:tags[DT_STRTAB] + tags[DT_STRSZ]]

    def text(offset: int) -> str:
        return strings[offset:strings.index(0, offset)].decode("ascii")

    libraries = {value >> 48: text(value & 0xFFFFFFFF) for tag, value in pairs if tag in (DT_IMPORT_LIB, DT_EXPORT_LIB)}
    symbols = []
    for at in range(tags[DT_SYMTAB], tags[DT_SYMTAB] + tags[DT_SYMTABSZ], 24):
        name, info, _, section, value, size = struct.unpack_from("<IBBHQQ", blob, at)
        parts = text(name).split("#")
        library = libraries[decode_id(parts[1])] if len(parts) > 1 else ""
        symbols.append(Symbol(parts[0], library, info & 15, info >> 4, section, value, size))
    return symbols


def read_encoded(memory: bytes, at: int, encoding: int, base: int) -> tuple[int, int]:
    form = encoding & 15
    code, size = {0: ("<Q", 8), 3: ("<I", 4), 4: ("<Q", 8), 11: ("<i", 4), 12: ("<q", 8)}[form]
    value = struct.unpack_from(code, memory, at)[0]
    if encoding & 0x70 == 0x10:
        value += at
    elif encoding & 0x70 == 0x30:
        value += base
    return value, at + size


def read_leb(memory: bytes, at: int) -> tuple[int, int]:
    value = shift = 0
    while True:
        byte = memory[at]
        at += 1
        value |= (byte & 0x7F) << shift
        shift += 7
        if not byte & 0x80:
            return value, at


def frame_encoding(memory: bytes, record: int) -> int:
    at = record + 9
    end = memory.index(0, at)
    letters = memory[at:end].decode()
    at = end + 1
    for _ in range(3 if memory[record + 8] != 1 else 2):
        _, at = read_leb(memory, at)
    if memory[record + 8] == 1:
        at += 1
    if not letters.startswith("z"):
        return 0
    _, at = read_leb(memory, at)
    for letter in letters[1:]:
        if letter == "R":
            return memory[at]
        if letter == "P":
            _, at = read_encoded(memory, at + 1, memory[at], 0)
        elif letter == "L":
            at += 1
    return 0


def read_functions(memory: bytes, header: int) -> dict[int, int]:
    _, _, count_encoding, table_encoding = memory[header:header + 4]
    _, at = read_encoded(memory, header + 4, memory[header + 1], header)
    count, at = read_encoded(memory, at, count_encoding, header)
    functions = {}
    encodings = {}
    for _ in range(count):
        _, at = read_encoded(memory, at, table_encoding, header)
        record, at = read_encoded(memory, at, table_encoding, header)
        if not struct.unpack_from("<I", memory, record)[0]:
            continue
        shared = record + 4 - struct.unpack_from("<I", memory, record + 4)[0]
        if shared not in encodings:
            encodings[shared] = frame_encoding(memory, shared)
        start, after = read_encoded(memory, record + 8, encodings[shared], 0)
        functions[start] = read_encoded(memory, after, encodings[shared] & 15, 0)[0]
    return functions


def patch(memory: bytearray, patches: Path) -> None:
    for line in patches.read_text().splitlines():
        at, before, after = (bytes.fromhex(part.zfill(8)) if k == 0 else bytes.fromhex(part) for k, part in enumerate(line.split()))
        address = int.from_bytes(at, "big")
        if memory[address:address + len(after)] == after:
            continue
        if memory[address:address + len(before)] != before or len(before) != len(after):
            raise ValueError(f"the patch at {address:#x} does not fit this executable")
        memory[address:address + len(after)] = after


def load(path: Path, patches: Path | None = None) -> Image:
    elf, segments, entry = read_elf(path)
    loaded = [s for s in segments if s.kind in (PT_LOAD, PT_SCE_RELRO)]
    memory = bytearray(max(s.address + s.size for s in loaded))
    for s in loaded:
        memory[s.address:s.address + s.file_size] = elf[s.offset:s.offset + s.file_size]
    if patches:
        patch(memory, patches)
    dynamic = next(s for s in segments if s.kind == PT_DYNAMIC)
    pairs = [struct.unpack_from("<QQ", elf, at) for at in range(dynamic.offset, dynamic.offset + dynamic.file_size, 16)]
    tags = dict(pairs)
    data = next(s for s in segments if s.kind == PT_SCE_DYNLIBDATA)
    blob = elf[data.offset:data.offset + data.file_size]
    image = Image(memory, entry, segments, read_symbols(blob, tags, pairs), tags=tags)
    for table, size in ((DT_RELA, DT_RELASZ), (DT_JMPREL, DT_PLTRELSZ)):
        for at in range(tags[table], tags[table] + tags[size], 24):
            target, info, addend = struct.unpack_from("<QQq", blob, at)
            kind, index = info & 0xFFFFFFFF, info >> 32
            if kind == R_RELATIVE:
                image.relative.append((target, addend))
            elif kind in (R_64, R_GLOB_DAT, R_JUMP_SLOT):
                symbol = image.symbols[index]
                if symbol.section == SHN_ABS:
                    struct.pack_into("<Q", memory, target, symbol.value + addend)
                elif symbol.section:
                    image.relative.append((target, symbol.value + addend))
                else:
                    image.imported.append((target, index, addend))
            elif kind == R_DTPMOD64:
                struct.pack_into("<Q", memory, target, 1)
            else:
                raise ValueError(f"relocation kind {kind} at {target:#x}")
    image.functions = read_functions(memory, next(s for s in segments if s.kind == PT_GNU_EH_FRAME).address)
    return image


def function_at(starts: list[int], functions: dict[int, int], address: int) -> int | None:
    index = bisect.bisect_right(starts, address) - 1
    if index < 0 or address >= starts[index] + functions[starts[index]]:
        return None
    return starts[index]

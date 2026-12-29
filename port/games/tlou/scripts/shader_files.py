import struct
from collections.abc import Iterable

PIXEL, VERTEX, COMPUTE = 0, 1, 6
STAGES = {0: PIXEL, 1: VERTEX, 4: COMPUTE}
RUNTIME, VERTEX_AT, PIXEL_AT, KINDS = 456, 40, 200, {PIXEL: 0, VERTEX: 3, COMPUTE: 5}
FOOTER, FOOTER_SIZE = b"OrbShdr", 28
WIDE_ENCODINGS = {0x34, 0x36, 0x37, 0x38, 0x3A, 0x3C, 0x3E}
IMAGE, LOAD_MIP, AUTO_LEVEL = 0x3C, 1, {0x20, 0x21, 0x25, 0x26, 0x28, 0x29, 0x2D, 0x2E}
RSRC1, RSRC2, DEPTH_OUT, COLOR_OUT, INPUT_ENABLE, INPUT_ADDRESS, INPUTS, BARYCENTRIC, DEPTH_CONTROL, LABELS, LABEL_LIST = 6, 7, 8, 9, 10, 11, 12, 13, 14, 16, 18
DISCARD, FRONT_FACE = 1 << 6, 1 << 24
SCALAR_LOAD, BUFFER_LOADS, USER_REGISTERS, CONSTANTS = 0x18, range(8, 13), 16, (16 << 16, 0x20077FAC)
RGBA8, RG16F, RGBA16F = (10, 0, (4, 5, 6, 7)), (5, 7, (4, 5, 0, 0)), (12, 7, (4, 5, 6, 7))


def words_of(code: bytes) -> list[int]:
    return list(struct.unpack_from(f"<{len(code) // 4}I", code))


def length_of(word: int) -> int:
    literal = word & 0xFF == 0xFF
    if word >> 26 in WIDE_ENCODINGS:
        return 2
    if word >> 27 == 0x18:
        return 1 + (literal and not word >> 8 & 1)
    if not word >> 31:
        return 1 + (word & 0x1FF == 0xFF or word >> 25 in (0x20, 0x21))
    if word >> 30 != 2 or word >> 23 == 0x17F:
        return 1
    if word >> 23 == 0x17D:
        return 1 + literal
    if word >> 28 == 0xB:
        return 1 + (word >> 23 & 31 == 21)
    return 1 + (literal or word >> 8 & 0xFF == 0xFF)


def instructions(words: list[int]) -> Iterable[tuple[int, int]]:
    at = 0
    while at < len(words):
        size = length_of(words[at])
        if at + size <= len(words):
            yield at, size
        at += size


def loaded(code: bytes, pixel: bool) -> list[tuple[int, int, int]]:
    words, edits = words_of(code), []
    for at, size in instructions(words):
        word = new = words[at]
        if pixel and word >> 26 == IMAGE:
            operation = word >> 18 & 0x7F
            new = word ^ (1 if operation in AUTO_LEVEL else 1 << 18 if operation == LOAD_MIP else 0)
        elif pixel and word >> 25 == 0x3F and word >> 9 & 0xFF == 0x3A:
            new = word & 0xFFFE0000 | 0x280
        if new != word:
            edits.append((at, word, new))
    return edits


def sampled(mask: int) -> int:
    return mask & ~2 | 1 if mask & 2 else mask


def common_runtime(header: tuple[int, ...], stage: int, inputs: int) -> bytearray:
    mode, result = header[RSRC1] >> 12, bytearray(RUNTIME)
    struct.pack_into("<II4B3IB", result, 0, stage, KINDS[stage], mode >> 4 & 3, mode >> 6 & 3, mode & 3, mode >> 2 & 3, (header[RSRC1] & 63) * 4 + 4, header[RSRC2] >> 1 & 31, inputs, 1)
    return result


def pixel_runtime(header: tuple[int, ...], inputs: list[int], targets: tuple, early: bool) -> bytes:
    result = common_runtime(header, PIXEL, 0)
    struct.pack_into("<3I", result, PIXEL_AT, sampled(header[INPUT_ENABLE]), sampled(header[INPUT_ADDRESS]), header[INPUTS] & 63)
    for k, label in enumerate(inputs):
        struct.pack_into("<B", result, PIXEL_AT + 12 + 4 * k, label)
    for k, target in enumerate(targets):
        if target:
            data, number, swizzle = target
            struct.pack_into("<9B", result, PIXEL_AT + 140 + 9 * k, data, number, 0, header[COLOR_OUT] >> 4 * k & 15, 0, *swizzle)
    struct.pack_into("<3I4B", result, PIXEL_AT + 212, header[DEPTH_OUT], 1, bool(header[DEPTH_OUT]), bool(header[BARYCENTRIC] & FRONT_FACE), 0, 0, early)
    return bytes(result)


def vertex_runtime(header: tuple[int, ...], rectangles: bool = False) -> bytes:
    result = common_runtime(header, VERTEX, header[RSRC1] >> 24 & 3)
    struct.pack_into("<2I4x2B", result, VERTEX_AT, 1, 1, 0, rectangles)
    return bytes(result)


def constants_of(code: bytes) -> list[int]:
    words, changed, found = words_of(code), set(), set()
    for word in (words[at] for at, _ in instructions(words)):
        if word >> 27 != SCALAR_LOAD:
            continue
        operation, base, first = word >> 22 & 31, (word >> 9 & 63) * 2, word >> 15 & 0x7F
        if operation in BUFFER_LOADS and base < USER_REGISTERS and base not in changed:
            found.add(base)
        changed |= set(range(first, first + (1 << (operation & 7))))
    return sorted(found)


def loads_of(code: bytes) -> list[tuple[int, int]]:
    words, tables, loads = words_of(code), {}, {}
    for at, _ in instructions(words):
        word = words[at]
        if word >> 27 == 0x18 and word >> 22 & 31 < 5:
            first, count, own = word >> 15 & 0x7F, 1 << (word >> 22 & 31), not word >> 9 & 63
            for k in range(0, count, 4):
                tables[first + k] = (word & 0xFF) + k if own else None
        elif word >> 26 == 0x38 and tables.get(words[at + 1] >> 14 & 0x7C) is not None:
            loads[tables[words[at + 1] >> 14 & 0x7C]] = (word >> 18 & 3) + 1
    return sorted(loads.items())


def fetched(code: bytes) -> tuple[int, ...]:
    return tuple(slot for slot, _ in loads_of(code))

from dataclasses import dataclass

from pak import Pak
from service_files import Service

ENTRY, TECHNIQUE, INPUT, TEXTURE = 0x18, 0xD0, 0x10, 0x8
VERTEX_AT, PIXEL_AT, WRITTEN_AT = 0x60, 0x98, 0x50
WHOLE_AT, FOOTER_SIZE, SIZE_AT, HASH_AT = 8, 28, 8, 16


@dataclass(frozen=True)
class Shader:
    hash: int
    code: bytes
    header: tuple[int, ...]
    textures: tuple[tuple[int, str], ...]
    at: int
    tail: int
    fetched: tuple[tuple[int, int], ...]


@dataclass(frozen=True)
class Technique:
    name: str
    inputs: tuple[tuple[str, int], ...]
    vertex: Shader
    pixel: Shader | None
    written: int


Effects = dict[tuple[str, int], list[Technique]]


def name_of(pak: Pak, names: int, index: int) -> str:
    return pak.text(pak.pointer(names + 8 + 8 * index))


def shader_of(pak: Pak, at: int, names: int) -> Shader:
    first, size, textures = pak.pointer(at + 0x28), pak.word(at + 0x30), pak.pointer(at + 0x18)
    end = first + size
    start, footer = end - pak.word(first + WHOLE_AT), end - FOOTER_SIZE
    code = bytes(pak.data[start:start + (pak.word(footer + SIZE_AT) >> 8)])
    header = tuple(pak.word(place) for place in range(first + WHOLE_AT, start, 4))
    constants = 2 * pak.word(at + 8)
    placed = tuple((constants + 8 * pak.word(place + 4), name_of(pak, names, pak.half(place))) for place in range(textures, textures + TEXTURE * pak.word(at + 4), TEXTURE))
    service = Service(bytes(pak.data[first:end]), size - FOOTER_SIZE)
    return Shader(pak.long(footer + HASH_AT), code, header, placed, start, end - start, service.vertex_inputs(header) if service.fetches else ())


def technique_of(pak: Pak, at: int, names: int) -> Technique:
    first = pak.pointer(at + 0x10)
    inputs = tuple((name_of(pak, names, pak.word(place)), pak.word(place + 4)) for place in range(first, first + INPUT * pak.word(at + 0x18), INPUT))
    pixel = shader_of(pak, at + PIXEL_AT, names) if pak.word(at + PIXEL_AT + 0x30) else None
    return Technique(name_of(pak, names, pak.half(at)), inputs, shader_of(pak, at + VERTEX_AT, names), pixel, pak.word(at + WRITTEN_AT))


def effects_at(pak: Pak, table: int) -> Effects:
    entries, effect_names, names = (pak.pointer(table + place) for place in (0x8, 0x10, 0x18))
    result = {}
    for at in range(entries, entries + ENTRY * pak.word(table), ENTRY):
        effect = pak.pointer(at)
        first = pak.pointer(effect)
        result[name_of(pak, effect_names, pak.half(at + 8)), pak.long(at + 16)] = [technique_of(pak, first + TECHNIQUE * k, names) for k in range(pak.word(effect + 8))]
    return result


def effects_of(pak: Pak) -> Effects:
    return {key: techniques for item in pak.items() if item.kind == "EFFECT_TABLE" for key, techniques in effects_at(pak, item.at).items()}

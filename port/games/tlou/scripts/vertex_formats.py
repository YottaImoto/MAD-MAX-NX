#!/usr/bin/env python3
import argparse
import os
import sys
from collections import defaultdict
from collections.abc import Iterable, Iterator
from concurrent.futures import ProcessPoolExecutor
from dataclasses import dataclass
from functools import reduce
from operator import or_
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tools" / "shaders")]

from effects import Effects, Technique, effects_of
from game import workers
from pak import Pak
from psarc import Archive
from states import Stream

ARCHIVES = ("build/ps4/main/world-*[a-z].psarc.lz4b", "build/ps4/main/*common.psarc.lz4b", "patch.psarc.lz4b")
MESH, MATERIAL, STREAM, PART = 0x88, 0x48, 0x18, 0x50
POSITION, NORMAL, TANGENT, LAST_POSITION, PAINT = 0, 2, 3, 7, 14
FORMATS = {0x02: 0xFAC70E, 0x06: 0x3AC70D, 0x0A: 0xFAC70C, 0x10: 0x22C70B, 0x22: 0x22C705, 0x29: 0x204704}
ONE, TWO, THREE, FOUR, HALF_TWO, HALF_FOUR = 0x29, 0x10, 0x06, 0x02, 0x22, 0x0A
FLOATS, BYTES = {4: ONE, 8: TWO, 12: THREE, 16: FOUR}, {ONE: 4, TWO: 8, THREE: 12, FOUR: 16, HALF_TWO: 4, HALF_FOUR: 8}
MISSING = 16, FOUR
MOVING, PARTICLES, FLAT, CLOUDS = "MotionBlur", {"Particle", "BasicParticle"}, "InGame", "CloudShadow"
PARTICLE = {0: THREE, 1: HALF_TWO, 2: HALF_FOUR, 3: HALF_FOUR, 4: HALF_FOUR, 5: HALF_FOUR, 6: FOUR, 7: FOUR, 9: HALF_FOUR, 10: THREE}
FLARE = {0: TWO, 1: TWO, 4: FOUR}
SCREEN = {0: THREE, 1: TWO}
QUAD_STRIDE, QUAD = 64, {"position": FOUR, "uv": TWO, "uv0": TWO, "uv1": TWO, "color": FOUR, "color0": FOUR, "indirectLighting": FOUR}

Layout = tuple[Stream, ...]
Streams = dict[int, tuple[int, int]]


def format_word(form: int) -> int:
    word = FORMATS[form]
    return 0x20000000 | (word & 15) << 15 | (word >> 8 & 7) << 12 | word >> 12


def laid_out(streams: Iterable[tuple[int, int]]) -> Layout:
    return tuple(Stream(4 * k, stride << 16, format_word(form)) for k, (stride, form) in enumerate(streams))


def fields_of(pak: Pak, stream: int) -> Iterator[tuple[int, int, int]]:
    fields = pak.pointer(stream + 8)
    for at in range(fields, fields + 4 * pak.half(stream), 4):
        meaning, _, size, form = pak.data[at:at + 4]
        yield meaning, size, form


def streams_at(pak: Pak, first: int, count: int) -> Streams:
    return {meaning: (pak.half(at + 2), form) for at in range(first, first + STREAM * count, STREAM) for meaning, _, form in fields_of(pak, at)}


def packed(fields: dict[int, int]) -> Streams:
    stride = sum(BYTES[form] for form in fields.values())
    return {meaning: (stride, form) for meaning, form in fields.items()}


def painted(pak: Pak, mesh: int) -> Streams:
    paint = pak.pointer(mesh + 0x78)
    return {PAINT: (BYTES[ONE], ONE)} if paint and pak.word(paint + 4) else {}


def blended(pak: Pak, mesh: int) -> Streams:
    targets, fields = pak.pointer(mesh + 0x70), {}
    for k in range(pak.word(mesh + 0x6C)):
        target = pak.pointer(targets + 8 * k)
        first = pak.pointer(target + 0x10)
        for at in range(first, first + STREAM * pak.word(target + 0x20), STREAM):
            fields |= {meaning: FLOATS[size] for meaning, size, _ in fields_of(pak, at) if meaning not in fields}
    return packed(fields)


def is_bent(pak: Pak, mesh: int, still: Streams) -> bool:
    bones = pak.pointer(mesh + 0x60)
    return bool(POSITION in still and bones and pak.word(mesh + 0x58) and pak.word(bones + 4))


def bent(still: Streams, moving: bool) -> Streams:
    return packed({POSITION: THREE} | {meaning: form for meaning, form in ((NORMAL, THREE), (TANGENT, FOUR)) if meaning in still} | ({LAST_POSITION: THREE} if moving else {}))


def shapes_of(pak: Pak, mesh: int, extra: Streams, movings: set[bool]) -> Iterator[Streams]:
    still = streams_at(pak, pak.pointer(mesh + 0x30), pak.word(mesh + 0x24))
    own = still | extra | painted(pak, mesh) | blended(pak, mesh)
    if not is_bent(pak, mesh, still):
        yield own
        return
    smoothed = {NORMAL: (BYTES[THREE], THREE)} if pak.data[mesh + 0x19] and pak.pointer(mesh + 0x80) else {}
    blown = {POSITION: (BYTES[THREE], THREE)} if pak.data[mesh + 0x1A] else {}
    yield from (own | bent(still, moving) | smoothed | blown for moving in movings)


def is_moving(techniques: Iterable[Technique]) -> bool:
    return any(technique.name == MOVING for technique in techniques)


@dataclass
class Geometry:
    pak: Pak
    at: int
    effects: Effects

    def rows(self, count_at: int, size: int) -> range:
        first = self.pak.pointer(self.at + count_at + 8)
        return range(first, first + size * self.pak.word(self.at + count_at), size)

    def said(self, at: int) -> str:
        return self.pak.text(self.pak.pointer(at))

    def materials(self) -> dict[str, list[Technique]]:
        return {self.said(at): self.effects[self.said(at + 8), int(self.said(at + 0x18), 16)] for at in self.rows(0x48, MATERIAL)}

    def extras(self) -> dict[str, list[Streams]]:
        result = defaultdict(list)
        for instance in map(self.pak.pointer, self.rows(0x28, 8)):
            first = self.pak.pointer(instance + 0x30)
            for part in range(first, first + PART * self.pak.word(instance + 0x20), PART):
                if self.pak.word(part + 0x10):
                    result[self.said(part)].append(streams_at(self.pak, self.pak.pointer(part + 0x18), self.pak.word(part + 0x10)))
        return result

    def layouts(self) -> Iterator[tuple[Technique, Layout]]:
        materials, extras = self.materials(), self.extras()
        anywhere = any(map(is_moving, materials.values()))
        for mesh in self.rows(0x8, MESH):
            techniques = materials.get(self.said(mesh + 0x48), [])
            shared = streams_at(self.pak, self.pak.pointer(mesh + 0x38), self.pak.word(mesh + 0x28))
            for extra in [shared, *extras[self.said(mesh + 8)]]:
                for streams in shapes_of(self.pak, mesh, extra, {False, anywhere}):
                    yield from ((technique, laid_out(streams.get(meaning, MISSING) for _, meaning in technique.inputs)) for technique in techniques)


def particle_layout(inputs: tuple[tuple[str, int], ...]) -> Layout:
    forms = [PARTICLE[meaning] for _, meaning in inputs]
    most = max(2 if form in (HALF_TWO, HALF_FOUR) else 4 for form in forms)
    stride = sum(BYTES[form] for form in forms) + most - 1 & -most
    return laid_out((stride, form) for form in forms)


def quad_layout(inputs: tuple[tuple[str, int], ...]) -> Layout:
    return laid_out((QUAD_STRIDE, QUAD[name]) for name, _ in inputs)


def packed_layout(inputs: tuple[tuple[str, int], ...], forms: dict[int, int]) -> Layout:
    return laid_out(packed({meaning: forms[meaning] for _, meaning in inputs}).values())


def drawn_by_code(techniques: list[Technique]) -> Iterator[tuple[Technique, Layout]]:
    for technique in techniques:
        if technique.name in PARTICLES:
            layout = particle_layout(technique.inputs)
            yield from ((other, layout[:len(other.inputs)]) for other in techniques)
        if technique.name == FLAT and all(name in QUAD for name, _ in technique.inputs):
            yield technique, quad_layout(technique.inputs)
        if technique.name in PARTICLES | {FLAT} and all(meaning in FLARE for _, meaning in technique.inputs):
            yield technique, packed_layout(technique.inputs, FLARE)
        if technique.name == CLOUDS:
            yield technique, packed_layout(technique.inputs, SCREEN)


@dataclass
class Formats:
    layouts: dict[bytes, set[Layout]]
    shaders: dict[bytes, set[int]]

    def __or__(self, other: "Formats") -> "Formats":
        for own, new in ((self.layouts, other.layouts), (self.shaders, other.shaders)):
            for code, several in new.items():
                own[code] |= several
        return self

    def by_shader(self) -> dict[int, set[Layout]]:
        result = defaultdict(set)
        for code, shaders in self.shaders.items():
            for shader in shaders:
                result[shader] |= self.layouts[code]
        return result


def nothing() -> Formats:
    return Formats(defaultdict(set), defaultdict(set))


def formats_in(pak: Pak) -> Formats:
    effects, result = effects_of(pak), nothing()
    drawn = [pair for item in pak.items() if item.kind == "GEOMETRY_1" for pair in Geometry(pak, item.at, effects).layouts()]
    for techniques in effects.values():
        drawn += drawn_by_code(techniques)
        for technique in techniques:
            result.shaders[technique.vertex.code].add(technique.vertex.hash)
    for technique, layout in drawn:
        result.layouts[technique.vertex.code].add(layout)
    return result


def formats_of(path: Path) -> Formats:
    archive, result = Archive(path), nothing()
    for entry in archive.entries:
        if entry.name.endswith(".pak"):
            data = archive.read(entry)
            if Pak.holds(data):
                result |= formats_in(Pak(data))
    return result


def game_formats(game: Path) -> dict[int, set[Layout]]:
    paths = [path for pattern in ARCHIVES for path in sorted(game.glob(pattern)) if "-textures" not in path.name]
    with ProcessPoolExecutor(workers()) as pool:
        return reduce(or_, pool.map(formats_of, paths), nothing()).by_shader()


def main() -> int:
    parser = argparse.ArgumentParser(description="Lists the vertex streams every vertex shader of the game is drawn with, straight from the packages of the levels")
    parser.add_argument("game", type=Path, nargs="?", default=os.environ.get("PACKED"))
    args = parser.parse_args()
    for shader, layouts in sorted(game_formats(args.game).items()):
        for layout in sorted(layouts, key=lambda streams: [(stream.slot, stream.stride, stream.format) for stream in streams]):
            print(f"{shader:016x}", *(f"{stream.slot}:{stream.stride >> 16}:{stream.format:08x}" for stream in layout))
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
import argparse
import os
import sys
from collections.abc import Iterator
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tools" / "shaders")]

from effects import Shader, effects_of
from game import workers
from pak import Pak
from pixel_states import Pixels, game_pixels
from psarc import Archive
from service_files import fetch_code, fetching, service_shaders, vertex_table
from shader_files import CONSTANTS, PIXEL, VERTEX, constants_of, fetched, loaded, vertex_runtime
from shader_levels import shader_worlds
from states import Program, State, Stream, place, save
from vertex_formats import ARCHIVES, Layout, game_formats

SERVICES, NO_USER = "patch.psarc", bytes(64)

Places = dict[tuple[int, bytes], tuple[int, Shader]]


def shaders_in(path: Path) -> Places:
    archive, result = Archive(path), {}
    for number, entry in enumerate(archive.entries):
        if not entry.name.endswith(".pak"):
            continue
        data = archive.read(entry)
        if Pak.holds(data):
            for technique in (technique for techniques in effects_of(Pak(data)).values() for technique in techniques):
                for stage, shader in ((VERTEX, technique.vertex), (PIXEL, technique.pixel)):
                    if shader:
                        result.setdefault((stage, shader.code), (number, shader))
    return result


def constants(shader: Shader) -> Layout:
    return tuple(Stream(place(register), *CONSTANTS) for register in constants_of(shader.code))


def vertex_states(shader: Shader, layouts: set[Layout]) -> list[State]:
    used, runtimes = set(fetched(shader.code)), [vertex_runtime(shader.header, rectangles) for rectangles in ((False, True) if shader.fetched else (False,))]
    kept = {tuple(Stream(place(0, stream.slot), stream.stride, stream.format) for stream in layout if stream.slot in used) for layout in layouts}
    return [State(VERTEX, NO_USER, b"", runtime, layout + constants(shader)) for layout in sorted(kept, key=str) for runtime in runtimes]


def pixel_states(shader: Shader, pixels: Pixels) -> list[State]:
    streams = [images + constants(shader) for images in pixels.images(shader.code)]
    return [State(PIXEL, NO_USER, b"", runtime, several) for several in streams for runtime in sorted(pixels.runtimes[shader.code])]


def level_programs(game: Path, paths: list[Path]) -> Iterator[Program]:
    places: dict = {}
    with ProcessPoolExecutor(workers()) as pool:
        for path, found in zip(paths, pool.map(shaders_in, paths)):
            for key, (entry, shader) in found.items():
                places.setdefault(key, (str(path.relative_to(game)).removesuffix(".lz4b"), entry, shader))
    formats, pixels, worlds = game_formats(game), game_pixels(game), shader_worlds(game)
    for (stage, code), (archive, entry, shader) in places.items():
        states = pixel_states(shader, pixels) if stage == PIXEL else vertex_states(shader, formats.get(shader.hash, set()))
        levels = sorted(worlds.get(shader.hash, ()))
        if not states:
            print(f"{shader.hash:016x} of {archive} is left out: no mesh draws with it")
            continue
        program = Program(shader.hash, archive, entry, shader.at, len(code), shader.tail, loaded(code, stage == PIXEL), levels, states, rare=not levels)
        if stage == VERTEX and shader.fetched:
            tables = [vertex_table((stream.stride, stream.format) for stream in layout) for layout in sorted(formats[shader.hash], key=str)]
            fetching(program, fetch_code(shader.header, shader.fetched), tables)
        yield program


def main() -> int:
    parser = argparse.ArgumentParser(description="Lists every shader of the game with the states it is drawn with, from the files of the game alone")
    parser.add_argument("game", type=Path, nargs="?", default=os.environ.get("PACKED"))
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    paths = [path for pattern in ARCHIVES for path in sorted(args.game.glob(pattern)) if "-textures" not in path.name]
    levels = list(level_programs(args.game, paths))
    services = list(service_shaders(SERVICES, Archive(args.game / f"{SERVICES}.lz4b"), set()))
    save(args.out, levels + services)
    for title, programs in (("of the levels", levels), ("of the engine", services)):
        print(f"{len(programs)} shaders {title} with {sum(len(program.states) for program in programs)} states, {sum(program.rare for program in programs)} drawn in no level")
    return 0


if __name__ == "__main__":
    sys.exit(main())

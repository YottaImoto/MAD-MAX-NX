#!/usr/bin/env python3
import argparse
import os
import re
import sys
from collections import defaultdict
from collections.abc import Iterator
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tools" / "shaders")]

from effects import Technique, effects_of
from game import workers
from pak import Pak
from psarc import Archive
from vertex_formats import ARCHIVES, FLAT, PARTICLES, Geometry

LEVELS, WORLD, MATERIAL_NAME, MESH = "build/ps4/main/pak32.txt", "world-", 0x48, 0x88
FOLDERS, OWN_ENDING = {"package": "pak32", "actor": "actor50"}, re.compile(r"(-tstrm|(?<=-ingame)\d+)?\.pak$")
DEBUG, RAIN = "Debug", "rain.fx"

Shaders = dict[bytes, set[int]]
Drawn = dict[bytes, set[str]]


def drawn_in(pak: Pak) -> Iterator[Technique]:
    effects = effects_of(pak)
    for geometry in (Geometry(pak, item.at, effects) for item in pak.items() if item.kind == "GEOMETRY_1"):
        materials = geometry.materials()
        for name in {geometry.said(mesh + MATERIAL_NAME) for mesh in geometry.rows(0x8, MESH)} & materials.keys():
            yield from materials[name]
    for (effect, _), techniques in effects.items():
        if effect == RAIN or any(technique.name in PARTICLES | {FLAT} for technique in techniques):
            yield from techniques


def packages_of(path: Path) -> tuple[Shaders, Drawn]:
    archive, shaders, drawn = Archive(path), defaultdict(set), defaultdict(set)
    for entry in archive.entries:
        if not entry.name.endswith(".pak"):
            continue
        data, package = archive.read(entry), OWN_ENDING.sub("", "/".join(entry.name.split("/")[-2:]))
        if Pak.holds(data):
            drawn_here = (technique for technique in drawn_in(Pak(data)) if not technique.name.startswith(DEBUG))
            for shader in (shader for technique in drawn_here for shader in (technique.vertex, technique.pixel) if shader):
                shaders[shader.code].add(shader.hash)
                drawn[shader.code].add(package)
    return shaders, drawn


def names_in(path: Path) -> set[str]:
    return {OWN_ENDING.sub("", "/".join(entry.name.split("/")[-2:])) for entry in Archive(path).entries if entry.name.endswith(".pak")}


def level_packages(text: str) -> dict[str, tuple[set[str], set[str]]]:
    levels, name = {}, ""
    for kind, _, value in (line.strip().partition(" ") for line in text.splitlines()):
        if kind == "level-name":
            name = value
            levels[name] = set(), set()
        elif kind in FOLDERS:
            levels[name][0].add(f"{FOLDERS[kind]}/{value.removesuffix('-tstrm')}")
        elif kind == "cache":
            levels[name][1].add(value)
    return levels


def package_worlds(game: Path, paths: list[Path]) -> dict[str, set[str]]:
    levels = level_packages((game / LEVELS).read_text())
    own = {path.name.split(".")[0]: names_in(path) for path in paths if path.name.startswith(WORLD)}
    worlds = {name: {world for world, names in own.items() if any(package in names for package in packages if package.startswith("pak32"))} for name, (packages, _) in levels.items()}
    result = defaultdict(set)
    for world, names in own.items():
        for package in names:
            result[package].add(world)
    for name, (packages, near) in levels.items():
        beside = {world for other, (_, others) in levels.items() if name in others for world in worlds[other]} if not worlds[name] else set()
        for package in packages:
            result[package] |= worlds[name] or beside
    return result


def shader_worlds(game: Path) -> dict[int, set[str]]:
    paths = [path for pattern in ARCHIVES for path in sorted(game.glob(pattern)) if "-textures" not in path.name]
    worlds, shaders, drawn = package_worlds(game, paths), defaultdict(set), defaultdict(set)
    every = {path.name.split(".")[0] for path in paths if path.name.startswith(WORLD)}
    with ProcessPoolExecutor(workers()) as pool:
        for hashes, packages in pool.map(packages_of, paths):
            for code, several in packages.items():
                shaders[code] |= hashes[code]
                for package in several:
                    drawn[code] |= worlds.get(package) or every
    result = defaultdict(set)
    for code, hashes in shaders.items():
        for shader in hashes:
            result[shader] |= drawn[code]
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description="Lists the worlds of the game every shader is drawn in, by the packages their levels load")
    parser.add_argument("game", type=Path, nargs="?", default=os.environ.get("PACKED"))
    args = parser.parse_args()
    for shader, worlds in sorted(shader_worlds(args.game).items()):
        print(f"{shader:016x}", *sorted(worlds))
    return 0


if __name__ == "__main__":
    sys.exit(main())

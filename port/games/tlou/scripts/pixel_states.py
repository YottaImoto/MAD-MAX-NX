#!/usr/bin/env python3
import argparse
import os
import re
import struct
import sys
from collections import defaultdict
from collections.abc import Iterator
from concurrent.futures import ProcessPoolExecutor
from dataclasses import dataclass, field
from itertools import product
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tools" / "shaders")]

from effects import Shader, Technique, effects_of
from game import workers
from pak import Pak
from psarc import Archive
from shader_files import COLOR_OUT, DEPTH_CONTROL, DISCARD, LABELS, PIXEL_AT, pixel_runtime
from states import Stream, place
from vertex_formats import ARCHIVES, Geometry

BINDING, TEXTURE = 0x28, 0x28
RGBA8, BRIGHT_RGBA8, RGBA16F = (10, 0, (4, 5, 6, 7)), (10, 9, (4, 5, 6, 7)), (12, 7, (4, 5, 6, 7))
RG16F, RG8, R8, RGB11F = (5, 7, (4, 5, 0, 0)), (3, 0, (4, 5, 0, 0)), (1, 0, (4, 0, 0, 0)), (6, 7, (4, 5, 6, 0))
MAIN, SURFACES, NOTHING = ((RGBA16F,),), ((RGBA8, RGBA8),), ((),)
PASSES = {
    "Standard": MAIN,
    "StandardFadeout": MAIN,
    "OdtStandardTwoSided": MAIN,
    "HairPass2": MAIN,
    "Reflection": MAIN,
    "NoFogZoneThickness": MAIN,
    "SkyFogColorHack": MAIN,
    "Debug0": MAIN,
    "Debug1": MAIN,
    "DebugNormal": MAIN,
    "DebugTangent": MAIN,
    "DebugBinormal": MAIN,
    "DebugWireframe": MAIN,
    "DepthNormal": SURFACES,
    "DepthOnly": NOTHING,
    "DepthOnlyFadeout": NOTHING,
    "OitDepthOnly": NOTHING,
    "Shadow": NOTHING,
    "ReflectiveShadowMapAnimatedMask": ((RGBA16F, RGBA16F),),
    "MotionBlur": ((RG16F,),),
    "MotionBlurFadeout": ((RG16F,),),
    "ListenModeTech": ((RG8,), (R8,)),
    "ObjectHighlight": ((RGBA8,),),
    "ObjectHighlightDepthEnable": ((RGBA8,),),
    "CloudShadow": ((RGBA8,),),
    "Particle": ((RGBA16F,), (BRIGHT_RGBA8,), (RGBA8,), (RG8,)),
    "BasicParticle": ((RGBA16F,), (BRIGHT_RGBA8,), (RGBA8,), (RG8,)),
    "InGame": ((RGBA16F,), (RGB11F,), (BRIGHT_RGBA8,)),
}
PARTICLES, SECOND, OUTPUTS, FIRST_INPUT, FIRST_TARGET = {"Particle", "BasicParticle"}, 0xF0, 11, PIXEL_AT + 12, PIXEL_AT + 140
PLAIN, CUBE, DEPTH, DEPTHS, STENCIL = (10 << 20, 0x90000FAC), (10 << 20, 0xB0000FAC), (2 << 20, 0x90000FAC), (2 << 20, 0xD0000FAC), (1 << 20 | 4 << 26, 0x90000924)
KINDS = {1: PLAIN, 2: CUBE}
HELD, HELD_BY, OVER_THE_SCREEN = re.compile(r"(firefly-pendant-\d[^/]*|[^/]*-hud)-tstrm\.pak$"), "Standard", ((RGB11F,),)
ENGINE = {"g_tShadow0": DEPTHS, "g_tFlashlightShadowTexture": DEPTHS, "g_tRainOccluderShadow": DEPTH, "g_tSnowOrRainDepthMap": DEPTH, "g_tCurrentStencil": STENCIL, "g_tPrimaryStencilMap": STENCIL}
ENGINE |= dict.fromkeys(("g_tBloodMask", "g_tBloomBufferCopy", "g_tCharBumpMap", "g_tCloudShadow", "g_tCurrentDepthMap", "g_tDynamicAo", "g_tFlashlightAnimatedMask"), PLAIN)
ENGINE |= dict.fromkeys(("g_tFullScreenAmbientShadows", "g_tFullScreenDiffuseLight", "g_tFullScreenDownSampledDepth", "g_tFullScreenRefraction", "g_tFullScreenSpecularLight"), PLAIN)
ENGINE |= dict.fromkeys(("g_tGBuffer1", "g_tGBuffer2", "g_tHaloBrightnessMap", "g_tInstanceOverlayMap", "g_tLightFalloffTexture", "g_tNdFetchCaustics1Map", "g_tNdFetchCaustics2Map"), PLAIN)
ENGINE |= dict.fromkeys(("g_tObjectHighlightsFinalBuffer", "g_tObjectHighlightsMaskBuffer", "g_tPerlinNoiseTexture", "g_tPrimaryColorMap", "g_tPrimaryDepthMap", "g_tReflectionBuffer"), PLAIN)
ENGINE |= dict.fromkeys(("g_tReflectionBufferSampler", "g_tResolvedDepthInfoBuffer", "g_tRippleBump", "g_tShadowInfo", "g_tSubSurfaceTextureMap", "g_tWaterDepthMap", "g_tWetMask"), PLAIN)
ENGINE |= dict.fromkeys(("g_tWordSpacePos", "sourceRefractionTexture"), PLAIN)

Target = tuple[int, int, tuple[int, ...]]
Targets = tuple[Target | None, ...]
Images = tuple[Stream, ...]


def targets_of(technique: Technique, held: bool) -> Iterator[Targets]:
    several = SURFACES if technique.name in PARTICLES and technique.pixel.header[COLOR_OUT] & SECOND else PASSES[technique.name]
    for targets in several + OVER_THE_SCREEN * (held and technique.name == HELD_BY):
        kept = [target if technique.written >> 4 * k & 15 else None for k, target in enumerate(targets)]
        while kept and kept[-1] is None:
            kept.pop()
        yield tuple(kept)


def last_halves(header: tuple[int, ...], count: int) -> list[int]:
    words = header[len(header) - (count + 1) // 2:]
    return [words[k // 2] >> 16 * (k % 2) & 0xFFFF for k in range(count)]


def runtimes_of(technique: Technique, held: bool) -> Iterator[bytes]:
    vertex, header = technique.vertex.header, technique.pixel.header
    outputs = {pair & 0xFF: pair >> 8 for pair in last_halves(vertex, vertex[OUTPUTS] >> 8 & 0xFF)}
    labels = last_halves(header, header[LABELS] & 0xFF)
    for targets in targets_of(technique, held):
        runtime = bytearray(pixel_runtime(header, [outputs.get(label, 0) for label in labels], targets, not header[DEPTH_CONTROL] & DISCARD))
        for k, label in enumerate(labels):
            runtime[FIRST_INPUT + 4 * k + 1] = label not in outputs
        yield bytes(runtime)


def kinds_in(pak: Pak, geometry: Geometry) -> Iterator[tuple[tuple[str, int], str, int]]:
    textures = {pak.word(item.at + 0x14): pak.word(item.at + 0x18) for item in pak.items() if item.kind == "VRAM_DESC"}
    paths = {geometry.said(at): textures[pak.word(at + 8)] for at in geometry.rows(0x38, TEXTURE) if pak.word(at + 8) in textures}
    for material in geometry.rows(0x48, 0x48):
        key, first = (geometry.said(material + 8), int(geometry.said(material + 0x18), 16)), pak.pointer(material + 0x28)
        for at in range(first, first + BINDING * pak.word(material + 0x38), BINDING):
            if geometry.said(at + 0x10) in paths:
                yield key, geometry.said(at), paths[geometry.said(at + 0x10)]


@dataclass
class Pixels:
    shaders: dict[bytes, Shader] = field(default_factory=dict)
    hashes: dict[bytes, set[int]] = field(default_factory=lambda: defaultdict(set))
    runtimes: dict[bytes, set[bytes]] = field(default_factory=lambda: defaultdict(set))
    names: dict[bytes, set[tuple[int, str]]] = field(default_factory=lambda: defaultdict(set))
    bound: dict[bytes, set[tuple[str, int]]] = field(default_factory=lambda: defaultdict(set))
    usual: dict[str, set[int]] = field(default_factory=lambda: defaultdict(set))

    def add(self, pak: Pak, held: bool) -> None:
        effects = effects_of(pak)
        for technique in (technique for techniques in effects.values() for technique in techniques if technique.pixel):
            shader = technique.pixel
            self.shaders[shader.code] = shader
            self.hashes[shader.code].add(shader.hash)
            self.runtimes[shader.code] |= set(runtimes_of(technique, held))
            self.names[shader.code] |= set(shader.textures)
        for geometry in (Geometry(pak, item.at, effects) for item in pak.items() if item.kind == "GEOMETRY_1"):
            for key, name, kind in kinds_in(pak, geometry):
                self.usual[name].add(kind)
                for technique in effects[key]:
                    if technique.pixel:
                        self.bound[technique.pixel.code].add((name, kind))

    def join(self, other: "Pixels") -> None:
        self.shaders |= other.shaders
        for own, new in ((self.hashes, other.hashes), (self.runtimes, other.runtimes), (self.names, other.names), (self.bound, other.bound), (self.usual, other.usual)):
            for key, several in new.items():
                own[key] |= several

    def kinds_of(self, code: bytes, name: str) -> list[tuple[int, int]]:
        if name in ENGINE:
            return [ENGINE[name]]
        kinds = {kind for own, kind in self.bound[code] if own == name} or self.usual[name]
        if not kinds:
            raise ValueError(f"{name} is an image of an unknown kind")
        return [KINDS[kind] for kind in sorted(kinds)]

    def images(self, code: bytes) -> Iterator[Images]:
        places = sorted(self.names[code])
        for several in product(*(self.kinds_of(code, name) for _, name in places)):
            kinds = {at: kind for (at, _), kind in zip(places, several)}
            told = kinds if CUBE in several else {at: kind for at, kind in kinds.items() if kind != PLAIN}
            yield tuple(Stream(place(0, at), *kind) for at, kind in told.items())


def pixels_of(path: Path) -> Pixels:
    archive, result = Archive(path), Pixels()
    for entry in archive.entries:
        if entry.name.endswith(".pak"):
            data = archive.read(entry)
            if Pak.holds(data):
                result.add(Pak(data), bool(HELD.search(entry.name)))
    return result


def game_pixels(game: Path) -> Pixels:
    paths, result = [path for pattern in ARCHIVES for path in sorted(game.glob(pattern)) if "-textures" not in path.name], Pixels()
    with ProcessPoolExecutor(workers()) as pool:
        for pixels in pool.map(pixels_of, paths):
            result.join(pixels)
    return result


def said(runtime: bytes) -> str:
    formats = [struct.unpack_from("<2B", runtime, FIRST_TARGET + 9 * k) for k in range(8)]
    inputs = runtime[FIRST_INPUT:FIRST_INPUT + 4 * runtime[PIXEL_AT + 8]]
    return "+".join(f"{data}.{number}" if data else "-" for data, number in formats).rstrip("+-") + "<" + ",".join(map(str, inputs[::4]))


def main() -> int:
    parser = argparse.ArgumentParser(description="Lists the targets every pixel shader of the game draws to, the outputs of the vertex shader it reads and the kinds of its images, straight from the packages of the levels")
    parser.add_argument("game", type=Path, nargs="?", default=os.environ.get("PACKED"))
    args = parser.parse_args()
    pixels = game_pixels(args.game)
    for code, hashes in sorted(pixels.hashes.items(), key=lambda pair: min(pair[1])):
        images = [",".join(f"{image.slot >> 12 & 0xFFF}:{image.format >> 28}" for image in streams) for streams in pixels.images(code)]
        for shader in sorted(hashes):
            print(f"{shader:016x}", *sorted(map(said, pixels.runtimes[code])), "|", *images)
    return 0


if __name__ == "__main__":
    sys.exit(main())

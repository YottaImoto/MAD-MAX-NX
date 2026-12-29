#!/usr/bin/env python3
import argparse
import hashlib
import re
import subprocess
import sys
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "shaders"))
from pack_file import Library

COMPUTE = 6
VECTORS = r"[iu]?vec[234]"
BLOCK = re.compile(r"layout\(binding = (\d+), std(?:140|430)\) (uniform|(?:\w+ )*buffer) \w+\n\{\n(.*?)\n\} (\w+);\n", re.S)
PICTURE = re.compile(r"layout\([^)]*binding = (\d+)[^)]*\) uniform (?:(?:writeonly|readonly|coherent|restrict) )*\w+ (\w+)(\[\d+\])?;\n")
OUTPUT = re.compile(r"layout\([^)]*\) uniform [^\n;]*\b[iu]?image[123]D[^\n;]*;")
SIDES = re.compile(r"layout\(local_size_x = (\d+), local_size_y = (\d+), local_size_z = (\d+)\) in;\n")
FUNCTION = re.compile(r"^(\w+) (\w+)\(([^\n]*)\)\n\{\n(.*?)^\}\n", re.S | re.M)
SHARED = re.compile(r"shared (\w+) (\w+)\[(\d+)\];\n")
WAVES = {"subgroupAny": "STOP_ANY", "subgroupAll": "STOP_ALL", "subgroupBallot": "STOP_BALLOT", "subgroupBroadcast": "STOP_SHOUT", "subgroupBroadcastFirst": "STOP_SHOUT"}
FLAGS = ["-std=c++20", "-target", "arm64-apple-macos15", "-O1", "-w", "-fno-math-errno", "-ffp-contract=off", "-fPIC"]


def closing(text: str, at: int) -> int:
    depth = 0
    for k in range(at, len(text)):
        depth += (text[k] in "([{") - (text[k] in ")]}")
        if not depth:
            return k
    raise ValueError("a bracket is not closed")


def arguments(text: str) -> list[str]:
    parts, depth, start = [], 0, 0
    for k, letter in enumerate(text):
        depth += (letter in "([{") - (letter in ")]}")
        if letter == "," and not depth:
            parts.append(text[start:k].strip())
            start = k + 1
    return [*parts, text[start:].strip()]


def wave_calls(text: str, line: int) -> str:
    found = re.search(r"\b(" + "|".join(WAVES) + r")\(", text)
    if not found:
        return text
    end = closing(text, found.end() - 1)
    parts = [wave_calls(part, line) for part in arguments(text[found.end():end])]
    name, value = found[1], parts[0]
    stop = f"co_await L.stop({WAVES[name]}, {line}, word_of({value}), {parts[1] if name == 'subgroupBroadcast' else 'FIRST'})"
    answer = {"subgroupBallot": f"make<uvec4>({stop}, 0u, 0u, 0u)", "subgroupAny": f"(({stop}) != 0u)", "subgroupAll": f"(({stop}) != 0u)"}.get(name, f"value_of<std::decay_t<decltype({value})>>({stop})")
    return text[:found.start()] + answer + wave_calls(text[end + 1:], line)


def body(text: str) -> str:
    out = []
    for number, line in enumerate(text.split("\n")):
        line = re.sub(rf"\b({VECTORS})\(", r"make<\1>(", line)
        line = re.sub(r"(?<![\w.])(\d+\.\d+(?:e[+-]?\d+)?)(?![\w.])", r"\1f", line)
        line = re.sub(r"(?<!\w)barrier\(\);", f"co_await L.stop(STOP_BARRIER, {number});", line)
        out.append(wave_calls(line, number))
    return "\n".join(out)


def functions_inside(head: str, buffers: list[str]) -> tuple[str, str]:
    functions = FUNCTION.findall(head)
    if not any(re.search(rf"\b{name}\.data\b", inner) for *_, inner in functions for name in buffers):
        return head, ""
    return FUNCTION.sub("", head), "\n".join(f"    auto {name} = [&]({taken}) -> {kind} {{\n{inner}    }};" for kind, name, taken, inner in functions)


def translate(path: Path, code: str, variant: int) -> str:
    text = re.sub(r"#extension[^\n]*\n|#version[^\n]*\n|#define (?:gl_Subgroup|subgroup)[^\n]*\n|\bprecise |\bhighp ", "", path.read_text())
    sides = SIDES.search(text).groups()
    views, blocks, buffers = [], [], []

    def block(found: re.Match) -> str:
        slot, kind, inner, name = found.groups()
        if kind == "uniform":
            blocks.append((slot, name))
            return f"struct Block_{name} {{\n{inner}\n}};\nstatic Block_{name} {name};\n"
        buffers.append(name)
        views.append(f"    Buffer<{inner.split()[0]}> {name}{{{{J, {slot}}}}};")
        return ""

    text = SIDES.sub("", text)
    text = BLOCK.sub(block, text)
    text = PICTURE.sub(lambda found: f"static Picture {found[2]}{found[3] or ''};\n", text)
    text = SHARED.sub(r"static \1 \2[\3];\n", text)
    head, main = text.split("void main()\n{", 1)
    names = {"gl_LocalInvocationID": "L.local", "gl_WorkGroupID": "L.group", "gl_LocalInvocationIndex": "L.index", "gl_SubgroupInvocationID": "(L.index & 31u)", "gl_SubgroupSize": "32u"}
    head, main = body(head), body(main[:main.rindex("}")])
    head, inside = functions_inside(head, buffers)
    for name, value in names.items():
        main = re.sub(rf"\b{name}\b", value, main)
    main = re.sub(r"\breturn;", "co_return;", main)
    fill = "\n".join(f"    if (J.uniforms[{slot}]) memcpy(&{name}, J.uniforms[{slot}], sizeof {name});" for slot, name in blocks)
    views_text = "\n".join([*views, inside] if inside else views)
    return f"""#include "shader.h"
namespace glsl {{
namespace {{
{head}
Task shader(Job &J, Lane &L) {{
    const uvec3 gl_NumWorkGroups = make<uvec3>(J.groups[0], J.groups[1], J.groups[2]);
{views_text}
{main}
    co_return;
}}
void run(Job &J, const uint *group) {{
    static const uint sides[3] = {{{', '.join(sides)}}};
{fill}
    group_run(sides, group, [&](Lane &lane) {{ return shader(J, lane); }});
}}
}}
}}
extern const ShaderCode {name_of(path, code, variant)};
const ShaderCode {name_of(path, code, variant)} = {{0x{code}ull, {variant}, {{{', '.join(sides)}}}, {is_fast(path)}, {rereads(path)}, glsl::run}};
"""


def is_fast(path: Path) -> int:
    return int(path.suffix == ".fast")


def rereads(path: Path) -> int:
    return int(any("writeonly" not in found[0] for found in OUTPUT.finditer(path.read_text())))


def name_of(path: Path, code: str, variant: int) -> str:
    return f"code_{code}_{variant}{path.suffix.replace('.', '_')}"


def writes_buffers(path: Path) -> bool:
    return any(kind != "uniform" and "readonly" not in kind for _, kind, _, _ in BLOCK.findall(path.read_text()))


def variants(texts: Path) -> list[tuple[Path, str, int]]:
    seen = Counter()
    out = []
    for path in sorted(texts.glob("*_6_*.glsl")):
        code = path.stem.split("_")[-3]
        out += [(text, code, seen[code]) for text in (path, path.with_suffix(".fast")) if text.exists()]
        seen[code] += 1
    return out


def build(one: tuple[Path, str, int], folder: Path) -> tuple[Path, str]:
    path, code, variant = one
    text = translate(path, code, variant)
    mark = hashlib.sha256((text + (HERE / "shader.h").read_text() + " ".join(FLAGS)).encode()).hexdigest()[:16]
    done = folder / f"{path.name}-{mark}.o"
    if done.exists():
        return done, ""
    source = folder / f"{path.name}.cpp"
    source.write_text(text)
    made = subprocess.run(["nice", "-n", "10", "clang++", *FLAGS, f"-I{HERE}", "-c", str(source), "-o", str(done)], capture_output=True, text=True)
    return done, made.stderr


def main() -> int:
    parser = argparse.ArgumentParser(description="Turns the compute shaders that write buffers into code of the Mac, with every address checked")
    parser.add_argument("texts", type=Path, help="out/shaders/glsl")
    parser.add_argument("pack", type=Path, help="out/shaders/all.bin")
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    args.folder.mkdir(parents=True, exist_ok=True)
    every = variants(args.texts)
    packed = sum(variants for _, _, _, stage, variants, *_ in Library(args.pack).programs.values() if stage == COMPUTE)
    plain = sum(not is_fast(path) for path, _, _ in every)
    if packed != plain:
        print(f"{args.texts} holds the texts of another pack: {plain} compute shaders, {args.pack.name} has {packed}")
        return 1
    writing = [one for one in every if writes_buffers(one[0])]
    with ThreadPoolExecutor(3) as pool:
        made = list(pool.map(lambda one: build(one, args.folder), writing))
    wrong = [(one[0], text) for one, (_, text) in zip(writing, made) if text]
    for path, text in wrong:
        print(f"{path.name} was not translated: " + next((line for line in text.splitlines() if "error" in line), text)[:240])
    if wrong:
        return 1
    names = [name_of(*one) for one in writing]
    quiet = "".join(f"static const ShaderCode {name_of(path, code, variant)} = {{0x{code}ull, {variant}, {{1, 1, 1}}, {is_fast(path)}, {rereads(path)}, nullptr}};\n" for path, code, variant in every if (path, code, variant) not in writing)
    all_names = [name_of(*one) for one in every]
    table = args.folder / "table.cpp"
    table.write_text('#include "shader.h"\n' + "".join(f"extern const ShaderCode {name};\n" for name in names) + quiet + 'extern "C" {\nextern const ShaderCode *const shader_codes[];\nextern const unsigned shader_count;\nconst ShaderCode *const shader_codes[] = {' + ", ".join(f"&{name}" for name in all_names) + f"}};\nconst unsigned shader_count = {len(all_names)};\n}}\n")
    subprocess.run(["clang++", *FLAGS, f"-I{HERE}", "-dynamiclib", "-o", str(args.folder / "shaders.dylib"), str(table), *(str(done) for done, _ in made)], check=True)
    fast = sum(is_fast(path) for path, _, _ in writing)
    print(f"{len(names) - fast} of {plain} compute shaders write buffers and will run, {fast} texts of fast code beside them")
    return 0


if __name__ == "__main__":
    sys.exit(main())

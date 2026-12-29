#!/usr/bin/env python3
import re
import sys
from pathlib import Path

KINDS = {
    "lists": "the command list is broken",
    "cache": "the GPU can read an old command from its cache",
    "address": "the GPU is sent to memory it was never given",
    "size": "a buffer or a call is larger than allowed",
    "alignment": "a wide read is not aligned",
    "program": "a program is not where it should be",
    "writes": "a shader writes past its buffer",
    "samples": "a count of pixels did not reach the game",
    "queue": "more lists of commands wait than the queue of the GPU holds",
    "stand": "the stand itself failed",
}
TROUBLE = re.compile(r"STAND TROUBLE (\w+): (.*)")
TIME = re.compile(r"^\[ *(\d+\.\d+)\]")
COUNTS = re.compile(r"STAND: (\d+ draws, .*)")
RUNS = {
    "whole": ("the shaders of the whole game", r"shaders: the whole set from", 30),
    "small": ("the small set of the program", r"shaders: no whole set at", 30),
    "long": ("few shaders kept, the long way", r"made and [1-9]\d* dropped", 270),
    "plain": ("every switch at its older way", r"setting \w+ = 0 from the environment", 30),
    "movie": ("a movie", r"movie decoder for", 40),
    "continue": ("a saved game continued", r"(?s)\A(?!.*save dialog: mode).*Switching world: from core to world-", 60),
    "stay": ("a saved game continued for five minutes", r"(?s)\A(?!.*save dialog: mode).*Switching world: from core to world-", 250),
    "slow": ("a saved game continued on a slow GPU that stands still for 4 s", r"the job hangs on purpose", 40),
    "measure": ("the port measuring by itself", r"MEASURE the saves are as they were", 30),
    "sizes": ("the size of the scene changed on the way, round and straight back", r"scene: \d+x\d+ on a screen", 120),
    "own-sizes": ("the same with the light picture players start with", r"shadow maps: sun 768x512", 120),
    "town": ("a crowded street on a slow GPU that stands still for 4 s", r"the job hangs on purpose", 100),
    "turn": ("a crowded street while the camera turns sharply to both sides", r"input script: scene", 250),
    "boston": ("the tunnel in Boston where batch 10 ran out of memory", r"of images in .*short 0 times", 60),
    "flips": ("eleven faster ways going off and on in a crowded street", r"settings were changed [1-9]\d{2,} times on the way", 100),
    "stop": ("a screen that keeps its pictures, on purpose", r"STAND: after \d+ pictures the screen keeps every picture", 0),
    "scale": ("the port measuring every size of the scene", r"MEASURE the saves are as they were", 20),
    "city": ("the port turning its faster ways off and on in the city, paused and not", r"(?s)MEASURE city, .*MEASURE city-live, .*MEASURE the saves are as they were", 60),
    "ride": ("the port turning its faster ways off and on on the road", r"(?s)MEASURE ride, .*MEASURE the saves are as they were", 60),
}
WHOLE, PRINTED_EVERY = {"sizes", "own-sizes", "measure", "scale", "city", "ride"}, 12
MEASURES, MEASURES_END = {"measure", "scale", "city", "ride"}, "the settings of the player are back"
ORDER = ("continue", "stay", "slow", "town", "movie", "stop", "whole", "boston", "turn", "long", "sizes", "own-sizes", "small", "plain", "scale", "measure", "city", "ride", "flips")
PAUSED, UNKNOWN = {*MEASURES, "flips"}, {"town"}
LOOKED_AT = re.compile(r"^(base|games|tools/shaders|tools/stand)/")
NOT_SEEN = re.compile(r"\.md$|/LICENSE|^base/gpu/(metal|none)/|^base/platform/mac/|^base/platform/switch/(?!video)\w+\.[cS]$|third_party/uam/|^base/recomp/kept\.py$"
                      r"|^games/\w+/(scripts/|scenarios/(?!switches)|config/order\.txt|game\.env|files\.txt)|^tools/stand/(check\.sh|verdict\.py)$")
CHANGED = (
    (r"^base/gpu/(dk|pm4)/|^base/runtime/(thread|fiber|queue|graphics|video)\.c|^games/\w+/(natives|config)/|^tools/stand/", {"town"}),
    (r"^base/gpu/dk/(screen|system|memory)\.|^base/gpu/pm4/processor\.c|^base/runtime/(thread|queue|graphics|video)\.c", {"stop"}),
    (r"^base/gpu/dk/(memory|blocks|textures)\.|^base/runtime/memory\.c|^base/platform/switch/\w+\.h", {"town", "boston", "sizes", "own-sizes"}),
    (r"^base/gpu/dk/pass\.|stretch|smooth|smaa|paint|^games/\w+/natives/(sizes|scene|shadows|blur)\.c", {"sizes", "own-sizes"}),
    (r"^base/gpu/shader/|gcn-recompiler/|^games/\w+/shaders/|^tools/shaders/", {"town", "long"}),
    (r"^base/gpu/dk/(shaders|library)\.", {"long"}),
    (r"^base/gpu/dk/library\.|^tools/shaders/pack\.(sh|cpp)$", {"small"}),
    (r"video|movies|decoder|/avc|/sound|atrac9|minimp3", {"movie"}),
    (r"settings\.[ch]$|scenarios/switches", {"plain"}),
    (r"natives/(unseen|depth|shade|passes|skeleton|people|joints)|natives/.*late", {"turn"}),
    (r"measure", {"scale", "measure", "city", "ride"}),
    (r"pm4/(ways|late|far|filled)\.h$", {"flips"}),
    (r"^base/gpu/pm4/|^base/menu/|natives/(sizes|cloth)", {"measure"}),
    (r"^base/recomp/", {"town", "movie"}),
)
SWITCH = re.compile(r"^([A-Z_]+=\d+)$", re.M)
USUAL = re.compile(r'X\(\w+, (\w+), \w+, "([^"]*)"')
SETTINGS = Path(__file__).resolve().parents[2] / "base" / "platform" / "settings.h"
SCENE = re.compile(r"scene: (\d+x\d+) on a screen")
SIZES, CHANGES = 6, 24
BLOCKS, EMPTY_MOST = re.compile(r"GPU memory: (\d+) MB of images in \d+ blocks of (\d+) MB"), 375
HELD = (("MB of memory", re.compile(r"host footprint (\d+) MB"), 450), ("KB of code of shaders", re.compile(r"(\d+) KB of code"), 1024))


STUCK = re.compile(r"stuck: GPU batches made (\d+), sent (\d+), done (\d+)(.*)")
STACK = re.compile(r"\]   ([^:]+): (.* < .*)")
STANDS = {"gpu recorder": "nwindowDequeueBuffer", "gpu finisher": "finisher", "gpu commands": "host_"}
WAKES = re.compile(r"wakes that came late or never: (\d+)")
QUEUE = re.compile(r"at most (\d+) lists of commands waited for the GPU, there is room for (\d+)")
COUNTED = re.compile(r"GPU queue: at most (\d+) pieces of commands on their way at once, (\d+) waits")
USUAL_ROOM = 2048
LATE = re.compile(r"late skinning: .*?(\d+) asked after their frame")


def stop_problems(lines: list[str]) -> dict[str, list[str]]:
    stopped = next((k for k, line in enumerate(lines) if "on purpose" in line), len(lines))
    after, problems = lines[stopped:], {}
    told = [found.groups() for line in after if (found := STUCK.search(line))]
    if not any(int(made) > int(sent) and "on its way" not in more for made, sent, _, more in told):
        problems["the journal does not say that the port waits for the screen"] = [f"made {made}, sent {sent}, done {done}{more}" for made, sent, done, more in told] or ["no line with stuck"]
    stacks = {found[1]: found[2] for line in after if (found := STACK.search(line))}
    wrong = [f"{thread}: {stacks.get(thread, 'no stack')[:200]}" for thread, place in STANDS.items() if place not in stacks.get(thread, "")]
    if wrong:
        problems["the stacks of the threads do not show where they stand"] = wrong
    print(f"  threads with a stack: {len(stacks)}")
    return problems


def sizes_problems(lines: list[str]) -> dict[str, list[str]]:
    seen, held = [], {}
    for line in lines:
        if found := SCENE.search(line):
            seen.append(found[1])
        for name, pattern, _ in HELD:
            if seen and (found := pattern.search(line)):
                held.setdefault((name, seen[-1]), []).append((len(seen), int(found[1])))
    problems = {}
    if len(seen) <= CHANGES or len(set(seen)) < SIZES:
        problems["the size of the scene did not change as asked"] = [f"{max(len(seen) - 1, 0)} changes of {CHANGES}, {len(set(seen))} sizes of {SIZES}: {', '.join(sorted(set(seen)))}"]
    blocks = [found.groups() for line in lines if (found := BLOCKS.search(line))]
    empty = int(blocks[-1][1]) - int(blocks[-1][0]) if blocks else 0
    if not blocks or empty > EMPTY_MOST:
        problems["the blocks of pictures stay empty after the changes of the size"] = [f"{empty} MB of {blocks[-1][1]} MB, {EMPTY_MOST} MB allowed" if blocks else "no line with the blocks"]
    for name, _, most in HELD:
        values = held.get((name, seen[-1]), []) if seen else []
        first = [value for visit, value in values if visit == values[0][0]]
        if not values or values[0][0] == values[-1][0]:
            problems.setdefault("what the changes leave behind is not known", []).append(f"no two visits with {name}")
        elif values[-1][1] - first[-1] > most:
            problems.setdefault("every change of the size leaves something behind", []).append(f"{first[-1]} {name} at {seen[-1]} at first, {values[-1][1]} after the last change")
    return problems


def judge(name: str, journal: Path, stages: list[list[str]], switches: list[str]) -> bool:
    title, needed, least = RUNS[name]
    if not journal.exists():
        print(f"\nWith {title}:\n  the run did not start, so it proves nothing")
        return False
    lines = journal.read_text(errors="replace").splitlines()
    text = "\n".join(lines)
    reasons = {}
    for kind, what in TROUBLE.findall(text):
        reasons.setdefault(KINDS.get(kind, kind), []).append(what)
    for line in lines:
        if re.search(r"\] (?:STOP|CRASH):|ASSERTION", line):
            reasons.setdefault("the port stopped", []).append(line)
        if re.search(r"\] BROKEN (?!shader)", line):
            reasons.setdefault("the port found itself broken", []).append(line)
    if not re.search(needed, text):
        reasons.setdefault("the journal does not show what this run is for", []).append(f"no line like {needed}")
    for switch in switches:
        if f"setting {switch.replace('=', ' = ')} from the environment" not in text:
            reasons.setdefault("the port does not know a switch, so its older way was not tried", []).append(switch)
    now, reached, last, last_at = 0.0, {}, "no commands were counted", 0.0
    for line in lines:
        found = TIME.match(line)
        now = float(found[1]) if found else now
        for stage, mark in stages:
            if mark in line:
                reached.setdefault(stage, now)
        if counts := COUNTS.search(line):
            last, last_at = counts[1], now
    last_stage = stages[-1][0]
    if last_stage not in reached:
        reasons.setdefault(f"the run did not get to \"{last_stage}\", so it proves nothing about it", []).append("reached: " + (", ".join(reached) or "nothing"))
    elif last_at - reached[last_stage] < least:
        reasons.setdefault(f"the GPU worked too little in \"{last_stage}\"", []).append(f"{max(last_at - reached[last_stage], 0):.0f} s of {least}")
    jobs = re.findall(r"STAND JOB (\w+): (\d+) runs", text)
    if not jobs:
        reasons.setdefault("no compute shader ran, so writes past buffers were not looked for", []).append("see out/stand/code")
    print(f"\nWith {title}:")
    for stage, _ in stages:
        print(f"  {stage}: {f'{reached[stage]:.0f} s' if stage in reached else 'not reached'}")
    print(f"  by {last_at:.0f} s: {last}")
    print(f"  compute shaders run with every address checked: {len({name for name, _ in jobs})}")
    if wakes := WAKES.findall(text):
        print(f"  wakes that came late or never: {wakes[-1]}")
    if queue := QUEUE.findall(text):
        print(f"  lists of commands waiting for the GPU: {queue[-1][0]} at most, room for {queue[-1][1]}")
    if late := LATE.findall(text):
        print(f"  meshes left for later and asked after their frame: {late[-1]}")
    if counted := COUNTED.findall(text):
        most, waits = max(int(found[0]) for found in counted), counted[-1][1]
        print(f"  the port counts {most} and {waits} waits of a millisecond" + (f", MORE than the usual {USUAL_ROOM} of libnx" if most > USUAL_ROOM else ""))
    if name in ("sizes", "own-sizes"):
        reasons.update(sizes_problems(lines))
    if name == "stop":
        reasons.update(stop_problems(lines))
    missing = sorted(set(re.findall(r"missing shader (\w+)", text)))
    if missing and name != "small":
        reasons["the pack of the whole game has no such shaders"] = missing
    if missing:
        print(f"  shaders the pack does not have: {len(missing)}, things drawn with them will not be seen: {', '.join(missing[:8])}")
    broken = sorted(set(re.findall(r"BROKEN shader (\w+)", text)))
    if broken:
        print(f"  shaders the pack has without code: {len(broken)}, things drawn with them will not be seen: {', '.join(broken[:8])}")
    for reason, all_of in reasons.items():
        print(f"\n  {reason}: {len(all_of)} lines")
        for one in list(dict.fromkeys(all_of))[:5]:
            print(f"    {one}")
    return not reasons


def stages_of(path: str) -> list[list[str]]:
    return [line.split("|") for line in Path(path).read_text().splitlines()]


def stop_after(run: str, stages: str) -> int:
    mark = stages_of(stages)[-1][1]
    if run in MEASURES:
        print(f"--mark={MEASURES_END}\n--more={PRINTED_EVERY}")
    if RUNS[run][2] and run not in WHOLE:
        print(f"--mark={mark}\n--more={RUNS[run][2] + PRINTED_EVERY}")
    return 0


def runs_for(files: list[str]) -> int:
    seen = [file for file in files if LOOKED_AT.search(file) and not NOT_SEEN.search(file)]
    runs = set()
    for file in seen:
        asked = [more for pattern, more in CHANGED if re.search(pattern, file)]
        runs.update(*asked or [UNKNOWN])
    print(" ".join(run for run in ORDER if run in runs - PAUSED))
    return 0


def main() -> int:
    if sys.argv[1] == "runs-for":
        return runs_for(sys.stdin.read().split())
    if sys.argv[1] == "stop-after":
        return stop_after(*sys.argv[2:])
    good, usual = [], USUAL.findall(SETTINGS.read_text())
    for run in sys.argv[3:]:
        name, scenario, settings = run.split("=")
        chosen = Path(sys.argv[2], f"{settings}.env")
        switches = [switch for switch in SWITCH.findall(chosen.read_text()) if not switch.startswith("STAND_") and tuple(switch.split("=")) not in usual] if chosen.exists() else []
        good.append(judge(name, Path(f"{sys.argv[1]}-{name}/stdout.txt"), stages_of(f"{sys.argv[2]}/{scenario}.stages"), switches))
    print("\nYES: this build may go to the console" if all(good) else "\nNO: do not put this build on the console")
    return not all(good)


if __name__ == "__main__":
    sys.exit(main())

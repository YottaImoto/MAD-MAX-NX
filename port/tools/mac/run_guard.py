#!/usr/bin/env python3
import argparse
import csv
import ctypes
import json
import os
import re
import signal
import statistics
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
RUNS = ROOT / "out" / "runs"
SHARED = ROOT.parent / "locks"
MARK = SHARED / "gpu_level.json"
LEVELS = SHARED / "gpu_levels.csv"
UNITS = {"B": 1 / 1048576, "K": 1 / 1024, "M": 1, "G": 1024, "T": 1048576}
MB = 1048576
NOISE = 3
LIMIT_MOST = 600
GROWTHS_MOST = 3
SETTLE = 3
OUTLIVES_PROCESS = {"_shm_open", "_shmget", "_sem_open"}
MEASURE = "memory of the GPU"
BUILD_LOCK = Path(os.environ["LOCKS"]) / "build.lock" / "owner"
BUSY = "|".join(filter(None, (r"OrbStack Helper|clang|cc1plus|tools/pack$", os.environ["NEIGHBOURS"])))


class RUsageInfoV2(ctypes.Structure):
    _fields_ = [("uuid", ctypes.c_uint8 * 16)] + [
        (name, ctypes.c_uint64)
        for name in (
            "user_time", "system_time", "pkg_idle_wkups", "interrupt_wkups", "pageins", "wired_size",
            "resident_size", "phys_footprint", "proc_start_abstime", "proc_exit_abstime",
            "child_user_time", "child_system_time", "child_pkg_idle_wkups", "child_interrupt_wkups",
            "child_pageins", "child_elapsed_abstime", "diskio_bytesread", "diskio_byteswritten",
        )
    ]


LIBC = ctypes.CDLL("/usr/lib/libSystem.dylib")


def output(*args: str) -> str:
    return subprocess.run(args, capture_output=True, text=True, check=True).stdout


def footprint(pid: int) -> float:
    info = RUsageInfoV2()
    if LIBC.proc_pid_rusage(pid, 2, ctypes.byref(info)) != 0:
        return 0.0
    return info.phys_footprint / MB


def unowned_once() -> float:
    stat = output("vm_stat")
    page = int(re.search(r"page size of (\d+) bytes", stat)[1])
    names = ("Anonymous pages", "Pages stored in compressor")
    pages = sum(int(re.search(rf"{name}:\s+(\d+)", stat)[1]) for name in names)
    rows = re.findall(r"^([\d.]+)([BKMGT])\S*\s+\S", output("top", "-l", "1", "-n", "10000", "-stats", "mem,command"), re.M)
    return pages * page / MB - sum(float(size) * UNITS[unit] for size, unit in rows)


def gpu_taken() -> float:
    return int(re.search(r'"Alloc system memory"=(\d+)', output("ioreg", "-r", "-d", "1", "-c", "IOAccelerator"))[1]) / MB


def levels(count: int) -> tuple[float, float, float]:
    samples = []
    for _ in range(count):
        samples.append((gpu_taken(), unowned_once()))
        time.sleep(1)
    gpu, unowned = zip(*samples)
    return statistics.median(gpu), max(gpu) - min(gpu), statistics.median(unowned)


def outliving_calls(program: str) -> set[str]:
    return OUTLIVES_PROCESS & set(output("nm", "-u", program).split())


def busy_neighbours() -> bool:
    rows = re.findall(r"^\s*([\d.]+)\s+(.*)$", output("ps", "-Ao", "pcpu,comm"), re.M)
    return any(float(cpu) > 25 and re.search(BUSY, name) for cpu, name in rows)


def build_runs() -> bool:
    if busy_neighbours():
        return True
    try:
        os.kill(int(re.search(r"^pid (\d+)", BUILD_LOCK.read_text(), re.M)[1]), 0)
    except (FileNotFoundError, ProcessLookupError):
        return False
    return True


def boot_time() -> int:
    return int(re.search(r"sec = (\d+)", output("sysctl", "-n", "kern.boottime"))[1])


def stop(process: subprocess.Popen) -> None:
    if process.poll() is None:
        os.killpg(process.pid, signal.SIGKILL)
        process.wait()


class Mark:
    def __init__(self, journal: Path, text: str, more: float):
        self.journal, self.text, self.more = journal.open("rb"), text.encode(), more
        self.rest, self.seen = b"", 0.0

    def passed(self) -> bool:
        if not self.text:
            return False
        if not self.seen:
            self.rest += self.journal.read()
            self.seen = time.monotonic() if self.text in self.rest else 0.0
            self.rest = self.rest[-len(self.text):]
        return bool(self.seen) and time.monotonic() - self.seen >= self.more


def watch(process: subprocess.Popen, args: argparse.Namespace, folder: Path) -> tuple[str, float]:
    start = time.monotonic()
    peak = 0.0
    mark = Mark(folder / "stdout.txt", args.mark, args.more)
    with (folder / "memory.csv").open("w", newline="") as file:
        rows = csv.writer(file)
        rows.writerow(("second", "mb"))
        while process.poll() is None:
            second = time.monotonic() - start
            used = footprint(process.pid)
            peak = max(peak, used)
            rows.writerow((round(second, 1), round(used)))
            file.flush()
            if used > args.limit_mb:
                stop(process)
                return f"stopped: {used:.0f} MB is over the limit of {args.limit_mb} MB", peak
            if mark.passed():
                stop(process)
                return f"stopped after {second:.0f} s, {args.more:.0f} s after \"{args.mark}\"", peak
            if second >= args.seconds:
                stop(process)
                return f"stopped after {args.seconds} s", peak
            time.sleep(min(args.every, max(0.1, args.seconds - second)))
    return f"exited by itself with code {process.returncode}", peak


def last_level() -> dict:
    mark = json.loads(MARK.read_text()) if MARK.exists() else {}
    return mark if mark.get("boot") == boot_time() else {}


def mark_write(mark: dict) -> None:
    fresh = MARK.with_name(f"{MARK.name}.{os.getpid()}")
    fresh.write_text(json.dumps(mark))
    fresh.replace(MARK)


def growths(last: dict, before: float, limit: float) -> int:
    return last["grown"] + 1 if last and before - last["before_mb"] > limit else 0


def levels_write(*row: str | float) -> None:
    fresh = not LEVELS.exists()
    with LEVELS.open("a", newline="") as file:
        rows = csv.writer(file)
        if fresh:
            rows.writerow(("time", "run", "gpu_before", "grown", "gpu_left", "unowned_before", "unowned_left", "rough"))
        rows.writerow((time.strftime("%m-%d %H:%M:%S"), *row))


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("name")
    parser.add_argument("--seconds", type=float, default=90)
    parser.add_argument("--every", type=float, default=5)
    parser.add_argument("--mark", default="")
    parser.add_argument("--more", type=float, default=0)
    parser.add_argument("--limit-mb", type=int, default=7168)
    parser.add_argument("--left-mb", type=int, default=200)
    if "--" not in sys.argv:
        parser.error("the command goes after --")
    cut = sys.argv.index("--")
    args = parser.parse_args(sys.argv[1:cut])
    command = sys.argv[cut + 1:]
    whose = f"{args.name} ({ROOT.name})"
    last = last_level()
    if last and last.get("measure") != MEASURE:
        print(f"NOT STARTED: an earlier run left memory taken, the level before it is not known: {json.dumps(last)}", file=sys.stderr)
        return 75
    calls = outliving_calls(command[0])
    if calls:
        print(f"NOT STARTED: {command[0]} can leave memory after it dies: {', '.join(sorted(calls))}", file=sys.stderr)
        return 75
    noisy = build_runs()
    before, spread, unowned_before = levels(5)
    limit = min(max(args.left_mb, round(NOISE * spread)), LIMIT_MOST)
    grown = growths(last, before, limit)
    if grown:
        print(f"the GPU holds {before - last['before_mb']:.0f} MB more than before {last['run']}, {limit} MB allowed: {grown} times in a row, {GROWTHS_MOST} stop all", file=sys.stderr)
    if grown >= GROWTHS_MOST:
        print("NOT STARTED: the runs leave memory of the GPU taken, no more of them until the level is back or the Mac restarts", file=sys.stderr)
        return 75
    folder = RUNS / args.name
    folder.mkdir(parents=True, exist_ok=True)
    SHARED.mkdir(exist_ok=True)
    shots = folder / "shots"
    shots.mkdir(exist_ok=True)
    for old in (*shots.glob("[0-9]*.png"), *shots.glob("frame/[0-9]*.png")):
        old.unlink()
    mark_write({"boot": boot_time(), "measure": MEASURE, "run": whose, "before_mb": round(before), "grown": grown})
    with (folder / "stdout.txt").open("wb") as out, (folder / "stderr.txt").open("wb") as err:
        process = subprocess.Popen(command, stdout=out, stderr=err, start_new_session=True, env={**os.environ, "SHOT_FOLDER": str(shots)})
        try:
            ending, peak = watch(process, args, folder)
        finally:
            stop(process)
    time.sleep(SETTLE)
    after, _, unowned_after = levels(3)
    noisy = noisy or build_runs()
    rough = ", rough: heavy work ran beside it" if noisy else ""
    print(f"{args.name}: {ending}; peak {peak:.0f} MB; the GPU holds {after - before:+.0f} MB, without an owner {unowned_after - unowned_before:+.0f} MB{rough}")
    levels_write(whose, round(before), grown, round(after - before), round(unowned_before), round(unowned_after - unowned_before), int(noisy))
    return 70 if "over the limit" in ending else 0


if __name__ == "__main__":
    sys.exit(main())

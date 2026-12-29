#!/usr/bin/env python3
import csv
import statistics
import sys
import time
from pathlib import Path

TIMES = Path(__file__).resolve().parent.parent / "out" / "build_times.csv"
SLOW, ENOUGH, KEPT = 1.5, 5, 20


def alike(row: list[str], target: str, steps: int, jobs: int) -> bool:
    return row[1] == target and int(row[3]) == jobs and steps / 2 <= int(row[2]) <= steps * 2


def main() -> int:
    target, steps, jobs, spent = sys.argv[1], *map(int, sys.argv[2:5])
    rows = list(csv.reader(TIMES.open())) if TIMES.exists() else []
    before = [int(row[4]) / int(row[2]) for row in rows if alike(row, target, steps, jobs)][-KEPT:]
    if steps:
        with TIMES.open("a", newline="") as file:
            csv.writer(file).writerow((time.strftime("%Y-%m-%d %H:%M"), target, steps, jobs, spent))
    if len(before) >= ENOUGH and spent > 20 and spent / steps > SLOW * statistics.median(before):
        print(f"SLOW BUILD: {spent} s for {steps} steps, usually {statistics.median(before) * steps:.0f} s")
    return 0


if __name__ == "__main__":
    sys.exit(main())

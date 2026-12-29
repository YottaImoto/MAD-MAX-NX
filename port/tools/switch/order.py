import argparse
import bisect
from collections import Counter
from pathlib import Path

from crash import names
from hot import read


def numbers(text: str) -> list[int]:
    ends = [part.split("-") for part in text.split(",")]
    return [number for end in ends for number in range(int(end[0]), int(end[-1]) + 1)]


def main() -> None:
    parser = argparse.ArgumentParser(description="Name the functions a console was seen in, the busiest first, for config/order.txt of the game")
    parser.add_argument("file", type=Path, help="profile.bin of the console")
    parser.add_argument("elf", type=Path, help="the ELF of the build that was on the console")
    parser.add_argument("parts", type=numbers, help="numbers of the parts to count, such as 24-26,63-101")
    args = parser.parse_args()
    known = names(args.elf)
    starts = [address for address, _ in known]
    parts = read(args.file)
    count = Counter(known[bisect.bisect_right(starts, pc) - 1][1] for number in args.parts for _, pc, _, _ in parts[number - 1][1] if pc)
    for name, _ in sorted(count.items(), key=lambda one: (-one[1], one[0])):
        print(name)


if __name__ == "__main__":
    main()

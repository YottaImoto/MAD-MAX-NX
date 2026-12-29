import argparse
import bisect
import struct
from collections import Counter, defaultdict
from pathlib import Path

from crash import names


def read(path: Path) -> list[tuple[dict[int, tuple[int, str]], list[tuple[int, int, int, int]]]]:
    data, at, parts, threads = path.read_bytes(), 0, [], {}
    while at < len(data):
        end = data.index(b"\n", at)
        line, at = data[at:end].decode(), end + 1
        kind, _, rest = line.split(" ", 2)
        if kind == "T":
            handle, share, name = rest.split(" ", 2)
            threads[int(handle)] = (int(share), name)
            continue
        count = int(rest)
        parts.append((threads, [struct.unpack_from("<4I", data, at + 16 * k) for k in range(count)]))
        threads, at = {}, at + 16 * count + 1
    return parts


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("file", type=Path)
    parser.add_argument("elf", type=Path, help="the ELF of the build that was on the console")
    parser.add_argument("--last", type=int, default=2)
    parser.add_argument("--top", type=int, default=25)
    parser.add_argument("--threads", type=int, default=8)
    args = parser.parse_args()
    known = names(args.elf)
    starts = [address for address, _ in known]

    def name(address: int) -> str:
        return known[bisect.bisect_right(starts, address) - 1][1] if address else "kernel or unknown"

    share, count = defaultdict(float), defaultdict(Counter)
    parts = read(args.file)[-args.last:]
    for threads, samples in parts:
        for part, title in threads.values():
            share[title] += part / 10 / len(parts)
        for handle, pc, link, _ in samples:
            if handle not in threads:
                continue
            place = name(pc)
            count[threads[handle][1]][f"{place} < {name(link)}" if place.startswith("svc") else place] += 1
    for title, part in sorted(share.items(), key=lambda item: -item[1])[:args.threads]:
        total = sum(count[title].values())
        print(f"{part:6.1f} % {title}, {total} samples")
        for place, times in count[title].most_common(args.top):
            print(f"    {100 * times / total:5.1f} %  {place[:110]}")


if __name__ == "__main__":
    main()

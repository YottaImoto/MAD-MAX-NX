#!/usr/bin/env python3
import argparse
import ctypes
import hashlib
import os
import struct
import subprocess
import sys
import zlib
from collections import defaultdict
from dataclasses import dataclass
from functools import cache
from itertools import accumulate
from pathlib import Path


@dataclass
class Entry:
    name: str
    digest: bytes
    first: int
    size: int
    offset: int


@cache
def lz4() -> ctypes.CDLL:
    folder = os.environ.get("LZ4") or subprocess.run(["brew", "--prefix", "lz4"], capture_output=True, text=True, check=True).stdout.strip()
    return ctypes.CDLL(f"{folder}/lib/liblz4.{'dylib' if sys.platform == 'darwin' else 'so'}")


class Packed:
    def __init__(self, path: Path):
        self.unpack = lz4().LZ4_decompress_safe
        self.file = path.open("rb")
        mark, version, self.block, self.size, count, _ = struct.unpack("<8sIIQII", self.file.read(32))
        if mark != b"RXLZ4BLK" or version != 1:
            raise ValueError(f"{path} is not a packed archive")
        self.file.seek(-16, 2)
        self.file.seek(struct.unpack("<Q", self.file.read(8))[0])
        self.places = list(accumulate(struct.unpack(f"<{count}I", self.file.read(4 * count)), initial=32))
        self.at, self.kept, self.kept_block = 0, b"", -1

    def seek(self, at: int):
        self.at = at

    def read(self, size: int) -> bytes:
        parts = []
        while size > 0 and self.at < self.size:
            index, inside = divmod(self.at, self.block)
            if index != self.kept_block:
                self.kept, self.kept_block = self.block_of(index), index
            piece = self.kept[inside:inside + size]
            parts.append(piece)
            self.at += len(piece)
            size -= len(piece)
        return b"".join(parts)

    def block_of(self, index: int) -> bytes:
        self.file.seek(self.places[index])
        data = self.file.read(self.places[index + 1] - self.places[index])
        plain = min(self.block, self.size - index * self.block)
        if len(data) == plain:
            return data
        out = ctypes.create_string_buffer(plain)
        if self.unpack(data, out, len(data), plain) != plain:
            raise ValueError(f"block {index} is broken")
        return out.raw


class Archive:
    def __init__(self, path: Path):
        self.path = path
        self.file = Packed(path) if path.suffix == ".lz4b" else path.open("rb")
        magic, version, self.method, toc, entry_size, count, self.block, flags = struct.unpack(">4sI4sIIIII", self.file.read(32))
        if magic != b"PSAR":
            raise ValueError(f"{path} is not a plain archive")
        body = self.file.read(toc - 32)
        self.version, self.toc, self.entry_size, self.flags = version, toc, entry_size, flags
        raw = [struct.unpack_from(">16sI5s5s", body, k * entry_size) for k in range(count)]
        self.entries = [Entry("", digest, first, int.from_bytes(size, "big"), int.from_bytes(offset, "big")) for digest, first, size, offset in raw]
        width = 1
        while 256 ** width < self.block:
            width += 1
        self.width = width
        sizes = body[count * entry_size:]
        self.sizes = [int.from_bytes(sizes[k:k + width], "big") for k in range(0, len(sizes) // width * width, width)]
        listing = self.read(self.entries[0])
        names = listing.split(b"\0" if b"\0" in listing else b"\n")
        places = {entry.digest: entry for entry in self.entries[1:]}
        for name in (name.decode().strip("\0") for name in names if name):
            places[next(digest for digest in digests(name) if digest in places)].name = name

    def blocks(self, entry: Entry):
        self.file.seek(entry.offset)
        left, index = entry.size, entry.first
        while left > 0:
            packed = self.sizes[index] or self.block
            plain = min(left, self.block)
            yield self.file.read(packed), plain
            left -= plain
            index += 1

    def read(self, entry: Entry) -> bytes:
        return b"".join(unpack(data, plain) for data, plain in self.blocks(entry))

    def part(self, entry: Entry, at: int, size: int) -> bytes:
        first, last = at // self.block, (at + size - 1) // self.block
        packed = [self.sizes[entry.first + k] or self.block for k in range(last + 1)]
        self.file.seek(entry.offset + sum(packed[:first]))
        plain = [min(self.block, entry.size - k * self.block) for k in range(first, last + 1)]
        whole = b"".join(unpack(self.file.read(packed[first + k]), plain[k]) for k in range(len(plain)))
        return whole[at - first * self.block:][:size]


def digests(name: str) -> list[bytes]:
    return [hashlib.md5(text.encode()).digest() for text in (name, "/" + name, name.upper(), "/" + name.upper())]


def unpack(data: bytes, plain: int) -> bytes:
    return data if len(data) == plain or data[:1] != b"x" else zlib.decompress(data)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("archives", type=Path, nargs="+")
    parser.add_argument("--kinds", action="store_true")
    args = parser.parse_args()
    total = defaultdict(lambda: [0, 0, 0])
    for path in args.archives:
        archive = Archive(path)
        for entry in archive.entries[1:]:
            packed = sum(archive.sizes[k] or archive.block for k in range(entry.first, entry.first + (entry.size + archive.block - 1) // archive.block))
            kind = entry.name.rsplit(".", 1)[-1] if args.kinds else entry.name
            row = total[kind]
            row[0] += 1
            row[1] += entry.size
            row[2] += packed
    for kind, (count, plain, packed) in sorted(total.items(), key=lambda item: -item[1][2]):
        print(f"{packed / 1e6:10.1f} MB of {plain / 1e6:10.1f} MB {count:6d} {kind}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Zero already-skipped top-level texture mip ranges inside *.psarc.lz4b archives.

Reuses smaller_textures.py as the single source of truth so the zeroed ranges
match edits.bin exactly. Preserves logical PSARC size, block size, and all
untouched compressed blocks byte-for-byte, so edits.bin and Switch runtime
code work unchanged.
"""

from __future__ import annotations

import argparse
import ctypes
import os
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import psarc  # noqa: E402
import smaller_textures as st  # noqa: E402

PACKED_MARK = b"RXLZ4BLK"
PACKED_END = b"RXLZ4END"
HEAD_FMT = "<8sIIQII"
FOOT_FMT = "<Q8s"
HEAD_SIZE = struct.calcsize(HEAD_FMT)
FOOT_SIZE = struct.calcsize(FOOT_FMT)


def load_lz4() -> ctypes.CDLL:
    folder = os.environ.get("LZ4")
    if folder:
        lib_path = Path(folder) / "lib" / "liblz4.so"
    else:
        lib_path = Path("liblz4.so")
    lib = ctypes.CDLL(str(lib_path))
    lib.LZ4_compress_HC.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int, ctypes.c_int, ctypes.c_int]
    lib.LZ4_compress_HC.restype = ctypes.c_int
    lib.LZ4_decompress_safe.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int, ctypes.c_int]
    lib.LZ4_decompress_safe.restype = ctypes.c_int
    lib.LZ4_compressBound.argtypes = [ctypes.c_int]
    lib.LZ4_compressBound.restype = ctypes.c_int
    return lib


def collect_zero_ranges(arc: psarc.Archive, smallest: int) -> list[tuple[int, int]]:
    ranges: list[tuple[int, int]] = []
    kept_ranges: list[tuple[int, int]] = []
    for entry in arc.entries[1:]:
        if not st.DICTIONARY.search(entry.name):
            continue
        head = st.head_of(arc, entry)
        words = struct.unpack_from("<16I", head)
        head_len = entry.size - words[8]
        data_base = entry.offset + head_len
        for m in st.NAME.finditer(head):
            at = m.start() - st.DESCRIPTION
            if at < 0 or at % 4 or struct.unpack_from("<3I", head, at + 4) != st.MARKS:
                continue
            off, size, _, kind, form, _, levels, width, height = struct.unpack_from("<Q8I", head, at + st.OFFSET)
            if kind != st.FLAT or form not in st.BLOCK_BYTES or levels < 2:
                continue
            if not smallest <= max(width, height) < 2 * st.SKIP_FROM * smallest:
                if size > 0:
                    kept_ranges.append((data_base + off, data_base + off + size))
                continue
            if st.chain_bytes(width, height, levels, st.BLOCK_BYTES[form]) != size:
                if size > 0:
                    kept_ranges.append((data_base + off, data_base + off + size))
                continue
            top = st.level_bytes(width, height, st.BLOCK_BYTES[form])
            if top <= 0 or top >= size:
                raise ValueError(f"invalid top mip size {top} of {size} in {entry.name}")
            z_start = data_base + off
            z_end = z_start + top
            k_start = z_end
            k_end = data_base + off + size
            if z_end > arc.file.size or k_end > arc.file.size:
                raise ValueError(f"range outside archive in {entry.name}")
            ranges.append((z_start, z_end))
            kept_ranges.append((k_start, k_end))

    ranges.sort()
    for i in range(1, len(ranges)):
        if ranges[i][0] < ranges[i - 1][1]:
            raise ValueError(f"overlapping zero ranges: {ranges[i - 1]} and {ranges[i]}")

    # Verify no zero range touches any kept mip data.
    kept_ranges.sort()
    j = 0
    for zs, ze in ranges:
        while j < len(kept_ranges) and kept_ranges[j][1] <= zs:
            j += 1
        if j < len(kept_ranges) and kept_ranges[j][0] < ze:
            raise ValueError(f"zero range {(zs, ze)} overlaps kept range {kept_ranges[j]}")

    return ranges


def process_archive(src: Path, dst: Path, smallest: int, level: int, lib: ctypes.CDLL) -> tuple[int, int, int, int]:
    arc = psarc.Archive(src)
    ranges = collect_zero_ranges(arc, smallest)
    if not ranges:
        return src.stat().st_size, src.stat().st_size, 0, 0

    with src.open("rb") as fin:
        head_raw = fin.read(HEAD_SIZE)
        mark, version, block_sz, logical_sz, count, zero = struct.unpack(HEAD_FMT, head_raw)
        if mark != PACKED_MARK or version != 1:
            raise ValueError(f"unsupported header in {src}")
        fin.seek(-FOOT_SIZE, os.SEEK_END)
        index_at, end_mark = struct.unpack(FOOT_FMT, fin.read(FOOT_SIZE))
        if end_mark != PACKED_END:
            raise ValueError(f"bad footer in {src}")
        fin.seek(index_at)
        old_sizes = list(struct.unpack(f"<{count}I", fin.read(count * 4)))
        if len(old_sizes) != count:
            raise ValueError(f"truncated index in {src}")

        out_buf = ctypes.create_string_buffer(lib.LZ4_compressBound(block_sz))
        dec_buf = ctypes.create_string_buffer(block_sz)
        check_buf = ctypes.create_string_buffer(block_sz)

        dst.parent.mkdir(parents=True, exist_ok=True)
        part = dst.with_suffix(dst.suffix + ".part")
        new_sizes: list[int] = []
        stored = 0
        modified_blocks = 0
        zeroed_bytes = 0
        r_idx = 0

        fin.seek(HEAD_SIZE)
        with part.open("wb") as fout:
            fout.write(head_raw)
            for idx, comp_sz in enumerate(old_sizes):
                comp_data = fin.read(comp_sz)
                if len(comp_data) != comp_sz:
                    raise ValueError(f"short read at block {idx} in {src}")
                off = idx * block_sz
                plain_sz = min(block_sz, logical_sz - off)
                end = off + plain_sz

                while r_idx < len(ranges) and ranges[r_idx][1] <= off:
                    r_idx += 1

                if r_idx >= len(ranges) or ranges[r_idx][0] >= end:
                    # Untouched block: copy compressed bytes verbatim.
                    fout.write(comp_data)
                    new_sizes.append(comp_sz)
                    stored += comp_sz
                    continue

                if comp_sz == plain_sz:
                    raw = bytearray(comp_data)
                else:
                    got = lib.LZ4_decompress_safe(comp_data, dec_buf, comp_sz, block_sz)
                    if got != plain_sz:
                        raise ValueError(f"decompress failed at block {idx} in {src}: {got} != {plain_sz}")
                    raw = bytearray(dec_buf.raw[:plain_sz])

                k = r_idx
                while k < len(ranges) and ranges[k][0] < end:
                    a = max(off, ranges[k][0]) - off
                    b = min(end, ranges[k][1]) - off
                    raw[a:b] = b"\x00" * (b - a)
                    zeroed_bytes += b - a
                    k += 1

                raw_bytes = bytes(raw)
                made = lib.LZ4_compress_HC(raw_bytes, out_buf, plain_sz, len(out_buf), level)
                if made > 0 and made < plain_sz:
                    comp_new = out_buf.raw[:made]
                    ver = lib.LZ4_decompress_safe(comp_new, check_buf, made, block_sz)
                    if ver != plain_sz or check_buf.raw[:plain_sz] != raw_bytes:
                        raise ValueError(f"round-trip check failed at block {idx} in {src}")
                    fout.write(comp_new)
                    new_sizes.append(made)
                    stored += made
                else:
                    fout.write(raw_bytes)
                    new_sizes.append(plain_sz)
                    stored += plain_sz
                modified_blocks += 1

            fout.write(struct.pack(f"<{count}I", *new_sizes))
            fout.write(struct.pack(FOOT_FMT, HEAD_SIZE + stored, PACKED_END))

    part.replace(dst)
    return src.stat().st_size, dst.stat().st_size, modified_blocks, zeroed_bytes


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--packed", type=Path, required=True, help="Folder with source *.psarc.lz4b files")
    parser.add_argument("--out", type=Path, required=True, help="Output folder (mirrors relative paths)")
    parser.add_argument("--smallest", type=int, default=512)
    parser.add_argument("--level", type=int, default=9)
    parser.add_argument("--only", action="append", default=[], help="Only process archives whose name contains this substring")
    args = parser.parse_args()

    lib = load_lz4()
    total_before = total_after = total_zero = 0
    for src in sorted(args.packed.rglob("*.psarc.lz4b")):
        if args.only and not any(s in src.name for s in args.only):
            continue
        rel = src.relative_to(args.packed)
        dst = args.out / rel
        before, after, mod, zeroed = process_archive(src, dst, args.smallest, args.level, lib)
        if zeroed == 0:
            continue
        total_before += before
        total_after += after
        total_zero += zeroed
        print(
            f"{src.name}: {before / (1 << 20):.1f} -> {after / (1 << 20):.1f} MB "
            f"(saved {(before - after) / (1 << 20):.1f} MB, zeroed {zeroed / (1 << 20):.1f} MB in {mod} blocks)",
            flush=True,
        )
    print(
        f"TOTAL: {total_before / (1 << 20):.1f} -> {total_after / (1 << 20):.1f} MB "
        f"(saved {(total_before - total_after) / (1 << 20):.1f} MB, zeroed {total_zero / (1 << 20):.1f} MB)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

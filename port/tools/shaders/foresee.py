#!/usr/bin/env python3
import argparse
import struct
import sys
from itertools import groupby
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from psarc import Archive
from states import CODE_AT, EDIT, RARE, Program, load

RECORD = 0x31435254


def code_of(archive: Archive, program: Program) -> bytes:
    code = bytearray(archive.part(archive.entries[program.entry], program.at, program.tail))
    for word, before, after in program.edits:
        if struct.unpack_from("<I", code, 4 * word)[0] != before:
            raise ValueError(f"{program.hash:016x} is another shader in {archive.path.name}")
        struct.pack_into("<I", code, 4 * word, after)
    return bytes(code) + bytes(-len(code) % 4) + program.extra


def jobs_of(archive: Archive, program: Program):
    code = code_of(archive, program)
    for number, state in enumerate(program.states):
        yield struct.pack("<IIQQ", RECORD, state.stage, program.hash, CODE_AT) + state.user + state.runtime
        streams = b"".join(EDIT.pack(stream.slot, stream.stride, stream.format) for stream in state.streams)
        yield struct.pack("<IIII", number, len(code), len(state.flat or streams) // 4, 0 if state.flat else program.size) + code + (state.flat or streams)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("states", type=Path)
    parser.add_argument("game", type=Path)
    parser.add_argument("jobs", type=Path)
    parser.add_argument("levels", type=Path)
    args = parser.parse_args()
    programs = sorted(load(args.states), key=lambda program: (program.archive, program.entry, program.at))
    names = sorted({name for program in programs for name in program.levels})
    masks = [f"{program.hash:016x} {sum(1 << names.index(name) for name in program.levels) | program.rare * RARE:x}" for program in programs]
    args.levels.write_text("\n".join([" ".join(Path(name).stem for name in names), *masks, ""]))
    with args.jobs.open("wb") as file:
        for name, group in groupby(programs, key=lambda program: program.archive):
            path = args.game / name
            archive = Archive(path if path.exists() else path.with_name(path.name + ".lz4b"))
            for program in group:
                file.writelines(jobs_of(archive, program))
    print(f"{sum(len(program.states) for program in programs)} states of {len(programs)} shaders")
    return 0


if __name__ == "__main__":
    sys.exit(main())

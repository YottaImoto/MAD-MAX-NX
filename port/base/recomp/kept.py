import hashlib
import json
import os
import shutil
import subprocess
import sys
from argparse import Namespace
from importlib.metadata import version
from pathlib import Path

KEPT_MOST, SUMS = 10, "sums.json"
OF_THE_COPY = {"output", "jobs", "kept", "natives", "only_kept"}


def key_of(args: Namespace, by_hand: frozenset[int]) -> str:
    digest = hashlib.sha256()
    parts = [(file.name, file.read_bytes()) for file in sorted(Path(__file__).parent.glob("*.py"))]
    parts += [(name, path.read_bytes() if path else b"none") for name, path in sorted(vars(args).items()) if name not in OF_THE_COPY]
    parts.append(("tools", f"{sys.version} {version('iced-x86')}".encode()))
    parts.append(("natives", " ".join(map(hex, sorted(by_hand))).encode()))
    for name, data in parts:
        digest.update(f"{name} {len(data)}\n".encode() + data)
    return digest.hexdigest()[:24]


def sum_of(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def clone(files: list[Path], folder: Path) -> None:
    if files:
        subprocess.run(["cp", *(["-c"] if sys.platform == "darwin" else []), *map(str, files), str(folder)], check=True)


def is_whole(folder: Path, sums: dict[str, str]) -> bool:
    return all((folder / name).is_file() and sum_of(folder / name) == known for name, known in sums.items())


def take(store: Path, key: str, output: Path) -> int | None:
    folder = store / key
    if not (folder / SUMS).is_file():
        return None
    sums = json.loads((folder / SUMS).read_text())
    if not is_whole(folder, sums):
        shutil.rmtree(folder)
        return None
    output.mkdir(parents=True, exist_ok=True)
    changed = [name for name, known in sums.items() if not (output / name).is_file() or sum_of(output / name) != known]
    for name in changed:
        os.utime(folder / name)
    clone([folder / name for name in changed], output)
    os.utime(folder)
    return len(changed)


def keep(store: Path, key: str, output: Path, names: list[str]) -> None:
    fresh = store / f".{key}-{os.getpid()}"
    fresh.mkdir(parents=True)
    clone([output / name for name in names], fresh)
    (fresh / SUMS).write_text(json.dumps({name: sum_of(fresh / name) for name in names}))
    if (store / key).exists():
        shutil.rmtree(store / key)
    fresh.rename(store / key)
    for old in sorted((one for one in store.iterdir() if not one.name.startswith(".")), key=lambda one: -one.stat().st_mtime)[KEPT_MOST:]:
        shutil.rmtree(old)

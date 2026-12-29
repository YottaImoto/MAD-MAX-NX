import os
import re
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


@dataclass(frozen=True)
class Game:
    name: str
    folder: Path
    app: str
    executable: Path


def facts(folder: Path) -> dict[str, str]:
    return dict(re.findall(r'^([A-Z_]+)="([^"]*)"$', (folder / "game.env").read_text(), re.M))


def workers() -> int:
    return int(os.environ.get("JOBS") or os.cpu_count())


def load() -> Game:
    name = os.environ.get("GAME") or (ROOT / "games" / "default.txt").read_text().strip()
    folder = ROOT / "games" / name
    about = facts(folder)
    return Game(name, folder, about["APP"], ROOT.parent / about["DATA"] / about["DISC"] / "eboot.bin")

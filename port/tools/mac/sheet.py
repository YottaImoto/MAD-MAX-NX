#!/usr/bin/env python3
import subprocess
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent.parent
WIDTH, HEIGHT, COLUMNS = 320, 180, 6


def main() -> int:
    folder = ROOT / "out" / "runs" / sys.argv[1] / "shots" / (sys.argv[3] if len(sys.argv) > 3 else "")
    files = sorted(folder.glob("[0-9]*.png"))[-int(sys.argv[2]) if len(sys.argv) > 2 else 0:]
    rows = -(-len(files) // COLUMNS)
    sheet = np.zeros((rows * HEIGHT, COLUMNS * WIDTH, 3), np.uint8)
    for number, path in enumerate(files):
        small = folder / "small.bmp"
        subprocess.run(["sips", "-s", "format", "bmp", "-z", str(HEIGHT), str(WIDTH), path, "--out", small], check=True, capture_output=True)
        data = small.read_bytes()
        start, bits = int.from_bytes(data[10:14], "little"), int.from_bytes(data[28:30], "little")
        height = int.from_bytes(data[22:26], "little", signed=True)
        stride = (WIDTH * bits // 8 + 3) & ~3
        pixels = np.frombuffer(data, np.uint8, stride * HEIGHT, start).reshape(HEIGHT, stride)[:, :WIDTH * bits // 8].reshape(HEIGHT, WIDTH, bits // 8)[:, :, 2::-1]
        y, x = divmod(number, COLUMNS)
        sheet[y * HEIGHT:(y + 1) * HEIGHT, x * WIDTH:(x + 1) * WIDTH] = pixels if height < 0 else pixels[::-1]
        small.unlink()
    ppm = folder / "sheet.ppm"
    ppm.write_bytes(b"P6 %d %d 255\n" % (sheet.shape[1], sheet.shape[0]) + sheet.tobytes())
    subprocess.run(["sips", "-s", "format", "png", ppm, "--out", folder / "sheet.png"], check=True, capture_output=True)
    ppm.unlink()
    print(folder / "sheet.png", " ".join(path.stem.lstrip("0") for path in files))
    return 0


if __name__ == "__main__":
    sys.exit(main())

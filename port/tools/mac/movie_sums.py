import re
import subprocess
import sys

import numpy

BANDS, BAND_LINES, WORDS, BATCH = 8, 16, 64, 64
START, PRIME = 2166136261, 16777619


def journal_sums(path):
    sums = {}
    for first, listed in re.findall(r"movie sums (\d+):((?: [0-9a-f]{8})+)", open(path, errors="replace").read()):
        for k, value in enumerate(listed.split()):
            sums.setdefault(int(first) + k, set()).add(int(value, 16))
    return sums


def band_sums(planes, width, height):
    lines = [(band * BAND_LINES + line) * height // (BANDS * BAND_LINES) for band in range(BANDS) for line in range(BAND_LINES)]
    at = [word * width // WORDS for word in range(WORDS)]
    rows = planes[:, lines, :].astype(numpy.uint32)
    words = sum(rows[:, :, [place + k for place in at]] << numpy.uint32(8 * k) for k in range(4))
    words = words.reshape(len(planes), BANDS, BAND_LINES * WORDS)
    sums = numpy.full((len(planes), BANDS), START, numpy.uint32)
    for k in range(words.shape[2]):
        sums = (sums ^ words[:, :, k]) * numpy.uint32(PRIME)
    return sums


def file_sums(path, width, height):
    size = width * height * 3 // 2
    command = ["ffmpeg", "-v", "error", "-f", "h264", "-i", path, "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "nv12", "-"]
    reader = subprocess.Popen(command, stdout=subprocess.PIPE)
    while data := reader.stdout.read(size * BATCH):
        pictures = numpy.frombuffer(data, numpy.uint8).reshape(-1, size)
        luma = pictures[:, : width * height].reshape(-1, height, width)
        chroma = pictures[:, width * height :].reshape(-1, height // 2, width)
        whole = numpy.full(len(pictures), START, numpy.uint32)
        for sums in (band_sums(luma, width, height), band_sums(chroma, width, height // 2)):
            for band in range(BANDS):
                whole = (whole ^ sums[:, band]) * numpy.uint32(PRIME)
        yield from whole.tolist()
    if reader.wait():
        sys.exit(f"ffmpeg did not read {path}")


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: movie_sums.py JOURNAL MOVIE.bsf")
    seen = journal_sums(sys.argv[1])
    compared = {number: right in seen[number] for number, right in enumerate(file_sums(sys.argv[2], 1920, 1080)) if number in seen}
    broken = [number for number, same in compared.items() if not same]
    print(f"{len(seen)} pictures in the journal, {len(compared)} compared, {len(broken)} are not the ones of the file")
    if broken:
        print(" ".join(map(str, broken)))


if __name__ == "__main__":
    main()

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <thread>
#include <vector>

#include "platform/ready_sound.h"
extern "C" {
#include "third_party/atrac9/libatrac9.h"
}

constexpr uint32_t PAST = 32, ANCHOR_STEP = 64;

struct Coming {
    uint32_t config, size, pieces;
};

struct Made {
    ReadySound about;
    std::vector<uint64_t> prints;
    std::vector<std::vector<uint8_t>> pieces;
};

struct Block {
    uint32_t filters[READY_LANES], width = 1;
    int16_t rest[READY_LANES][READY_STEPS];
};

struct Lane {
    const int16_t *sound, *before;
    uint32_t channels, channel;
    int start;

    int at(int k) const { return start + k >= 0 ? sound[(start + k) * (int)channels + (int)channel] : before[(start + k + 2) * (int)channels + (int)channel]; }
};

static uint32_t width_of(int16_t value) {
    uint32_t width = 1;
    for (int left = value < 0 ? ~value : value; left; left >>= 1) ++width;
    return width;
}

static int16_t rest_of(const Lane &lane, int k, uint32_t filter) {
    int sum = lane.at(k - 1) * ready_filters[0][filter] + lane.at(k - 2) * ready_filters[1][filter];
    return (int16_t)(lane.at(k) - std::clamp((sum + (1 << (READY_BITS - 1))) >> READY_BITS, INT16_MIN, INT16_MAX));
}

static Block block_of(const Lane *lanes, int from) {
    Block block;
    for (uint32_t k = 0; k < READY_LANES; ++k) {
        uint32_t least = READY_WIDEST + 1;
        for (uint32_t filter = 0; filter < READY_FILTERS; ++filter) {
            uint32_t width = 1;
            for (int step = 0; step < READY_STEPS && width < least; ++step) width = std::max(width, width_of(rest_of(lanes[k], from + step, filter)));
            if (width < least) least = width, block.filters[k] = filter;
        }
        block.width = std::max(block.width, least);
        for (int step = 0; step < READY_STEPS; ++step) block.rest[k][step] = rest_of(lanes[k], from + step, block.filters[k]);
    }
    return block;
}

static void block_put(const Block &block, std::vector<uint8_t> &out) {
    size_t at = out.size();
    out.resize(at + READY_ABOUT + READY_STEPS * READY_LANES * block.width / 8);
    for (uint32_t k = 0; k < READY_LANES; ++k) out[at + k / 2] |= (uint8_t)(block.filters[k] << (k % 2 * 4));
    out[at + READY_LANES / 2] = (uint8_t)block.width;
    std::vector<uint16_t> words((block.width + 1) * READY_LANES);
    for (uint32_t k = 0; k < READY_LANES; ++k)
        for (uint32_t step = 0; step < READY_STEPS; ++step) {
            uint32_t bit = step * block.width, bits = ((uint32_t)block.rest[k][step] & ((1u << block.width) - 1)) << bit % 16;
            words[bit / 16 * READY_LANES + k] |= (uint16_t)bits;
            words[(bit / 16 + 1) * READY_LANES + k] |= (uint16_t)(bits >> 16);
        }
    memcpy(&out[at + READY_ABOUT], words.data(), READY_LANES * block.width * sizeof(uint16_t));
}

static void piece_put(const int16_t *sound, uint32_t channels, const int16_t *before, std::vector<uint8_t> &out) {
    int steps = (int)(READY_SAMPLES * channels / READY_LANES);
    Lane lanes[READY_LANES];
    ReadyPiece *piece = (ReadyPiece *)out.data();
    for (uint32_t k = 0; k < READY_LANES; ++k) {
        lanes[k] = {sound, before, channels, k % channels, (int)(k / channels) * steps};
        piece->before[0][k] = (int16_t)lanes[k].at(-1), piece->before[1][k] = (int16_t)lanes[k].at(-2);
    }
    for (int from = 0; from < steps; from += READY_STEPS) block_put(block_of(lanes, from), out);
}

static bool sound_make(const Coming &coming, const std::vector<uint8_t> &packed, Made &made) {
    void *decoder = Atrac9GetHandle();
    Atrac9CodecInfo about;
    uint8_t config[4];
    memcpy(config, &coming.config, sizeof config);
    bool good = !Atrac9InitDecoder(decoder, config) && !Atrac9GetCodecInfo(decoder, &about) && about.superframeSize == (int)coming.size && about.framesInSuperframe == READY_FRAMES &&
                about.frameSamples * about.framesInSuperframe == READY_SAMPLES && (about.channels == 1 || about.channels == 2 || about.channels == 4);
    uint32_t channels = good ? (uint32_t)about.channels : 1;
    std::vector<int16_t> sound(READY_SAMPLES * channels), before(2 * channels);
    std::vector<uint8_t> input(coming.size + PAST);
    made.about = {0, coming.pieces, coming.config, (uint16_t)coming.size, (uint16_t)channels};
    for (uint32_t k = 0; k < coming.pieces && good; ++k) {
        memcpy(input.data(), &packed[(size_t)k * coming.size], coming.size);
        std::vector<uint8_t> data(sizeof(ReadyPiece));
        uint16_t taken[READY_FRAMES];
        uint32_t at = 0;
        for (uint32_t frame = 0; frame < READY_FRAMES && good; ++frame) {
            int used = 0;
            good = !Atrac9Decode(decoder, &input[at], &sound[frame * (uint32_t)about.frameSamples * channels], &used) && !Atrac9AddsNoise(decoder);
            taken[frame] = (uint16_t)used;
            at += (uint32_t)used;
        }
        if (!good) break;
        uint64_t print = ready_mix(coming.config, input.data(), coming.size);
        made.prints.push_back(print);
        piece_put(sound.data(), channels, before.data(), data);
        ReadyPiece *piece = (ReadyPiece *)data.data();
        memcpy(piece->used, taken, sizeof taken);
        piece->print = (uint32_t)(print >> 32);
        piece->sum = (uint32_t)(ready_mix(0, piece->used, (uint32_t)(data.size() - offsetof(ReadyPiece, used))) >> 32);
        made.pieces.push_back(std::move(data));
        memcpy(before.data(), &sound[(READY_SAMPLES - 2) * channels], 2 * channels * sizeof(int16_t));
    }
    Atrac9ReleaseHandle(decoder);
    return good;
}

static std::vector<ReadyAnchor> anchors_of(const std::vector<std::vector<uint64_t>> &prints) {
    std::map<uint64_t, uint32_t> met;
    for (const auto &sound : prints)
        for (uint64_t print : sound) ++met[print];
    std::vector<ReadyAnchor> anchors;
    for (uint32_t sound = 0; sound < prints.size(); ++sound)
        for (uint32_t k = 0; k < prints[sound].size();) {
            while (k < prints[sound].size() && met[prints[sound][k]] > 1) ++k;
            if (k == prints[sound].size()) break;
            anchors.push_back({prints[sound][k], sound, k});
            k = (k / ANCHOR_STEP + 1) * ANCHOR_STEP;
        }
    std::sort(anchors.begin(), anchors.end(), [](const ReadyAnchor &a, const ReadyAnchor &b) { return a.print < b.print; });
    return anchors;
}

static bool chunks_write(const Made &made, FILE *out, std::vector<uint64_t> &chunks) {
    for (size_t from = 0; from < made.pieces.size(); from += READY_PIECES) {
        size_t count = std::min<size_t>(READY_PIECES, made.pieces.size() - from);
        ReadyChunk chunk = {};
        chunk.at[0] = sizeof chunk;
        for (size_t k = 0; k < READY_PIECES; ++k) chunk.at[k + 1] = chunk.at[k] + (k < count ? (uint32_t)made.pieces[from + k].size() : 0);
        if (fwrite(&chunk, sizeof chunk, 1, out) != 1) return false;
        for (size_t k = 0; k < count; ++k)
            if (fwrite(made.pieces[from + k].data(), 1, made.pieces[from + k].size(), out) != made.pieces[from + k].size()) return false;
        chunks.push_back(chunks.back() + chunk.at[READY_PIECES]);
    }
    return true;
}

template <typename One>
static uint64_t list_write(const std::vector<One> &list, FILE *out, uint64_t sum, bool &whole) {
    whole = whole && fwrite(list.data(), sizeof(One), list.size(), out) == list.size();
    return ready_mix(sum, list.data(), (uint32_t)(list.size() * sizeof(One)));
}

int main(int count, char **arguments) {
    if (count < 3) return fprintf(stderr, "ready_sounds OUT THREADS < SOUNDS\n"), 2;
    FILE *out = fopen(arguments[1], "wb");
    if (!out) return perror("open"), 1;
    size_t threads = (size_t)std::max(1, atoi(arguments[2]));
    ReadyHead head = {{}, READY_VERSION, 0, 0, 0, 0, 0};
    memcpy(head.mark, READY_MARK, sizeof head.mark);
    fwrite(&head, sizeof head, 1, out);
    std::vector<uint64_t> chunks = {sizeof head};
    std::vector<ReadySound> sounds;
    std::vector<std::vector<uint64_t>> prints;
    for (bool more = true; more;) {
        std::vector<Coming> coming;
        std::vector<std::vector<uint8_t>> packed;
        for (Coming next; coming.size() < threads * 2 && (more = fread(&next, sizeof next, 1, stdin) == 1);) {
            packed.emplace_back((size_t)next.size * next.pieces);
            if (fread(packed.back().data(), 1, packed.back().size(), stdin) != packed.back().size()) return fprintf(stderr, "a sound is cut\n"), 1;
            coming.push_back(next);
        }
        std::vector<Made> made(coming.size());
        std::vector<char> good(coming.size());
        std::atomic<size_t> next = 0;
        auto work = [&] {
            for (size_t k; (k = next++) < coming.size();) good[k] = sound_make(coming[k], packed[k], made[k]);
        };
        std::vector<std::thread> workers;
        for (size_t k = 0; k < threads; ++k) workers.emplace_back(work);
        for (std::thread &worker : workers) worker.join();
        for (size_t k = 0; k < made.size(); ++k) {
            if (!good[k]) continue;
            made[k].about.chunk = (uint32_t)chunks.size() - 1;
            if (!chunks_write(made[k], out, chunks)) return perror("write"), 1;
            sounds.push_back(made[k].about);
            prints.push_back(std::move(made[k].prints));
        }
        printf("%zu sounds, %llu MB\n", sounds.size(), (unsigned long long)chunks.back() >> 20);
        fflush(stdout);
    }
    std::vector<ReadyAnchor> anchors = anchors_of(prints);
    bool whole = !sounds.empty();
    head.sounds = (uint32_t)sounds.size(), head.chunks = (uint32_t)chunks.size(), head.anchors = (uint32_t)anchors.size(), head.list = chunks.back();
    head.sum = list_write(anchors, out, list_write(chunks, out, list_write(sounds, out, 0, whole), whole), whole);
    whole = whole && !fseeko(out, 0, SEEK_SET) && fwrite(&head, sizeof head, 1, out) == 1 && !fclose(out);
    if (!whole) return fprintf(stderr, "the output is not whole\n"), 1;
    printf("%u sounds, %u anchors\n", head.sounds, head.anchors);
    return 0;
}

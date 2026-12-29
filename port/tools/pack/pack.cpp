#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <lz4.h>
#include <lz4hc.h>
#include <string>
#include <thread>
#include <vector>

#include "platform/packed.h"

constexpr size_t BLOCK = 256 << 10;
constexpr int LEVEL = 9;

int main(int count, char **arguments) {
    if (count < 4) return fprintf(stderr, "pack IN OUT THREADS\n"), 2;
    size_t threads = (size_t)atoi(arguments[3]);
    FILE *in = fopen(arguments[1], "rb"), *out = fopen(arguments[2], "wb");
    if (!in || !out) return perror("open"), 1;
    fseeko(in, 0, SEEK_END);
    uint64_t size = (uint64_t)ftello(in), stored = 0;
    fseeko(in, 0, SEEK_SET);
    PackedHead head = {{}, PACKED_LZ4, BLOCK, size, (uint32_t)((size + BLOCK - 1) / BLOCK), 0};
    memcpy(head.mark, PACKED_MARK, sizeof head.mark);
    fwrite(&head, sizeof head, 1, out);
    std::vector<uint32_t> sizes;
    std::vector<std::vector<char>> plain(threads * 16, std::vector<char>(BLOCK)), packed(plain.size(), std::vector<char>((size_t)LZ4_compressBound(BLOCK)));
    std::vector<size_t> lengths(plain.size()), results(plain.size());
    for (bool more = true; more;) {
        size_t filled = 0;
        while (filled < plain.size() && (lengths[filled] = fread(plain[filled].data(), 1, BLOCK, in))) ++filled;
        more = filled == plain.size();
        std::atomic<size_t> next = 0;
        std::atomic<bool> broken = false;
        auto work = [&] {
            std::vector<char> check(BLOCK);
            for (size_t k; (k = next++) < filled;) {
                int made = LZ4_compress_HC(plain[k].data(), packed[k].data(), (int)lengths[k], (int)packed[k].size(), LEVEL);
                results[k] = made > 0 && (size_t)made < lengths[k] ? (size_t)made : lengths[k];
                if (results[k] == lengths[k]) continue;
                if (LZ4_decompress_safe(packed[k].data(), check.data(), made, (int)BLOCK) != (int)lengths[k] || memcmp(check.data(), plain[k].data(), lengths[k])) broken = true;
            }
        };
        std::vector<std::thread> workers;
        for (size_t k = 0; k < threads; ++k) workers.emplace_back(work);
        for (std::thread &worker : workers) worker.join();
        if (broken) return fprintf(stderr, "a block does not unpack to itself\n"), 1;
        for (size_t k = 0; k < filled; ++k) {
            const char *data = results[k] == lengths[k] ? plain[k].data() : packed[k].data();
            if (fwrite(data, 1, results[k], out) != results[k]) return perror("write"), 1;
            sizes.push_back((uint32_t)results[k]);
            stored += results[k];
        }
    }
    PackedFoot foot = {sizeof head + stored, {}};
    memcpy(foot.mark, PACKED_END, sizeof foot.mark);
    fwrite(sizes.data(), 4, sizes.size(), out);
    fwrite(&foot, sizeof foot, 1, out);
    if (sizes.size() != head.count || fclose(out)) return fprintf(stderr, "the output is not whole\n"), 1;
    printf("%6.2f %% %s\n", 100.0 * (double)stored / (double)std::max<uint64_t>(size, 1), arguments[1]);
    return 0;
}

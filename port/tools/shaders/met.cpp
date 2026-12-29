#include <sys/mman.h>

#define main pack_main
#include "pack.cpp"
#undef main

namespace {

constexpr uint32_t OLD_SCENE = 960 << 16 | 540;

using Key = std::pair<uint64_t, uint32_t>;

struct Counts {
    std::atomic<uint32_t> uncompiled, met, lost;
};

struct Set {
    Bytes data, dictionary;
    std::map<Key, std::vector<PackProgram>> programs;

    explicit Set(const std::filesystem::path &path) : data(read(path)) {
        PackHead head;
        memcpy(&head, data.data(), sizeof head);
        std::vector<PackProgram> all(head.programs);
        memcpy(all.data(), &data[sizeof head], all.size() * sizeof(PackProgram));
        auto phrases = data.begin() + (std::ptrdiff_t)(sizeof head + all.size() * sizeof(PackProgram));
        dictionary.assign(phrases, phrases + head.dictionary);
        for (const PackProgram &program : all) programs[{program.whole, program.stage}].push_back(program);
        for (auto &[key, several] : programs) std::sort(several.begin(), several.end(), [](const PackProgram &a, const PackProgram &b) { return rank_of(a.scene) < rank_of(b.scene); });
    }

    Bytes unpacked(const PackProgram &program, const Bytes &phrases) const {
        Bytes plain(program.plain);
        LZ4_decompress_safe_usingDict((const char *)&data[program.at], (char *)plain.data(), (int)program.packed, (int)program.plain, (const char *)phrases.data(), (int)phrases.size());
        return plain;
    }

    std::vector<Bytes> scenes(const std::vector<PackProgram> &several) const {
        std::vector<Bytes> plain;
        for (const PackProgram &program : several) plain.push_back(unpacked(program, rank_of(program.scene) ? plain[0] : dictionary));
        return plain;
    }
};

std::vector<PackEntry> entries_of(const PackProgram &program, const Bytes &plain) {
    std::vector<PackEntry> entries(program.variants);
    memcpy(entries.data(), plain.data(), entries.size() * sizeof(PackEntry));
    return entries;
}

std::string told(uint64_t name, uint32_t stage) {
    char text[40];
    snprintf(text, sizeof text, "%016llx stage %u", (unsigned long long)name, stage);
    return text;
}

Input met_input(const std::filesystem::path &path, const Set &set) {
    Input input = input_of(path);
    if (set.programs.contains({input.name.whole, input.head.stage})) return input;
    for (auto &[head, data] : input.reads) {
        if (head.at < input.head.code || head.at >= input.code_end) continue;
        uint32_t *words = (uint32_t *)data;
        for (uint64_t k = 0; k < std::min(head.size, input.code_end - head.at) / 4; ++k)
            for (const SceneNumber *number = scene_numbers; number < scene_numbers + scene_number_count; ++number)
                if (words[k] == scene_word(number, OLD_SCENE)) words[k] = number->word;
    }
    input.name = catalog_name(input.head.code, replay, &input);
    return input;
}

std::string reasons_of(Input &input, const std::vector<gcn_shader *> &pool) {
    const std::string UNLIKE = "runtime info";
    std::set<std::string> reasons;
    for (const gcn_shader *shader : pool) {
        char why[512] = "";
        gcn_shader_explain_mismatch(shader, input.head.user, &input.head.runtime, replay, &input, why, sizeof why);
        reasons.insert(why);
    }
    if (reasons.size() > 1) reasons.erase(UNLIKE);
    std::string all;
    for (const std::string &reason : reasons) all += ", " + reason;
    return all;
}

std::string lost_in(Input &input, const PackProgram &program, const Bytes &plain) {
    std::vector<gcn_shader *> pool;
    std::vector<PackEntry> entries = entries_of(program, plain);
    for (const PackEntry &entry : entries) {
        char why[512] = "";
        if (gcn_shader_deserialize(&plain[entry.blob_at], entry.blob_size, input.head.code, &pool.emplace_back(), why, sizeof why) != GCN_OK) return std::string(", ") + why;
    }
    input.scene = program.scene;
    int found = gcn_shader_find_compatible(pool.data(), (uint32_t)pool.size(), input.head.user, &input.head.runtime, replay, &input);
    std::string why = found < 0 ? reasons_of(input, pool) : entries[(size_t)found].code_size ? "" : ", not compiled";
    for (gcn_shader *shader : pool) gcn_shader_destroy(shader);
    return why;
}

std::string lost(const std::filesystem::path &path, const Set &set) {
    Input input = met_input(path, set);
    auto known = set.programs.find({input.name.whole, input.head.stage});
    std::string name = "MET, NOT FORESEEN: " + told(input.name.name, input.head.stage);
    if (known == set.programs.end()) return name + ", no such shader";
    settle_rates(input);
    std::vector<Bytes> plain = set.scenes(known->second);
    for (size_t k = 0; k < plain.size(); ++k)
        if (std::string why = lost_in(input, known->second[k], plain[k]); !why.empty()) return name + why;
    return "";
}

void look_for_uncompiled(const Set &set, uint32_t part, uint32_t parts, std::map<std::string, uint32_t> &lines, Counts &counts) {
    uint32_t number = 0;
    for (const auto &[key, several] : set.programs) {
        if (number++ % parts != part) continue;
        std::vector<Bytes> plain = set.scenes(several);
        for (size_t k = 0; k < several.size(); ++k)
            for (const PackEntry &entry : entries_of(several[k], plain[k]))
                if (!entry.code_size) ++lines["foreseen, not compiled: " + told(several[k].hash, several[k].stage)], ++counts.uncompiled;
    }
}

int look(const Set &set, const std::vector<std::filesystem::path> &records, uint32_t part, uint32_t parts, Counts &counts) {
    std::map<std::string, uint32_t> lines;
    look_for_uncompiled(set, part, parts, lines, counts);
    for (const std::filesystem::path &path : records) {
        std::string name = path.stem();
        if (std::hash<std::string>{}(name.substr(0, name.find('_'))) % parts != part) continue;
        std::string line = lost(path, set);
        ++counts.met;
        if (!line.empty()) ++lines[line], ++counts.lost;
    }
    for (const auto &[line, count] : lines) printf("%s (%u)\n", line.c_str(), count);
    fflush(stdout);
    return 0;
}

std::vector<std::filesystem::path> records_in(const std::filesystem::path &folder) {
    std::vector<std::filesystem::path> records;
    for (const auto &entry : std::filesystem::recursive_directory_iterator(folder))
        if (entry.path().extension() == ".rec") records.push_back(entry.path());
    std::sort(records.begin(), records.end());
    return records;
}

}

int main(int, char **arguments) {
    const Set set(arguments[1]);
    const std::vector<std::filesystem::path> records = records_in(arguments[2]);
    uint32_t parts = (uint32_t)atoi(arguments[3]);
    Counts &counts = *new (mmap(nullptr, sizeof(Counts), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0)) Counts();
    for (uint32_t part = 0; part < parts; ++part)
        if (!fork()) _exit(look(set, records, part, parts, counts));
    bool failed = false;
    for (uint32_t part = 0; part < parts; ++part) {
        int status;
        wait(&status);
        failed |= status != 0;
    }
    printf("%u variants foreseen and not compiled, %u of %zu states met in the game and not foreseen\n", counts.uncompiled.load(), counts.lost.load(), records.size());
    return failed || counts.lost || counts.met != records.size();
}

#include <fstream>
#include <pthread.h>
#include <sstream>
#include <stdio.h>
#include <stdlib.h>

#include "uam_api.h"

namespace {

struct Work {
    char **names;
    int count;
};

void array_write(FILE *out, const char *name, const std::vector<uint8_t> &data) {
    fprintf(out, "alignas(256) constexpr unsigned char %s_code[] = {", name);
    for (size_t k = 0; k < data.size(); ++k) fprintf(out, "%s%u,", k % 40 ? "" : "\n    ", data[k]);
    fprintf(out, "\n};\n");
}

void *run(void *given) {
    const Work &work = *(const Work *)given;
    FILE *out = fopen(work.names[0], "w");
    fprintf(out, "#pragma once\n\n");
    uam::init(true);
    for (int k = 1; k < work.count; ++k) {
        std::string path = work.names[k], file = path.substr(path.rfind('/') + 1), name = file.substr(0, file.find('.'));
        std::stringstream text;
        text << std::ifstream(path).rdbuf();
        uam::Result made = uam::compile(file.ends_with(".vert") ? uam::Stage::Vertex : uam::Stage::Fragment, text.str().c_str());
        if (!made.ok) {
            fprintf(stderr, "%s: %s\n", path.c_str(), made.log.c_str());
            exit(1);
        }
        array_write(out, name.c_str(), made.dksh);
    }
    fclose(out);
    return nullptr;
}

}

int main(int count, char **names) {
    Work work = {names + 1, count - 1};
    pthread_attr_t how;
    pthread_attr_init(&how);
    pthread_attr_setstacksize(&how, 64 << 20);
    pthread_t thread;
    pthread_create(&thread, &how, run, &work);
    pthread_join(thread, nullptr);
    return 0;
}

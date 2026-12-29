#include "folders.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { PATH = 1024, PIECE = 32 << 10 };

bool folder_exists(const char *path) {
    struct stat about;
    return !stat(path, &about) && S_ISDIR(about.st_mode);
}

static bool file_copy(const char *from, const char *to) {
    char *piece = malloc(PIECE);
    int in = open(from, O_RDONLY), out = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    ssize_t got = -1;
    bool fine = in >= 0 && out >= 0;
    while (fine && (got = read(in, piece, PIECE)) > 0) fine = write(out, piece, (size_t)got) == got;
    if (in >= 0) close(in);
    if (out >= 0 && close(out)) fine = false;
    free(piece);
    return fine && !got;
}

static bool each(const char *path, bool (*act)(const char *from, const char *to), const char *to) {
    DIR *folder = opendir(path);
    if (!folder) return false;
    bool fine = true;
    for (struct dirent *entry; fine && (entry = readdir(folder));) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        char inner[PATH], target[PATH];
        snprintf(inner, sizeof inner, "%s/%s", path, entry->d_name);
        snprintf(target, sizeof target, "%s/%s", to, entry->d_name);
        fine = act(inner, target);
    }
    closedir(folder);
    return fine;
}

static bool any_copy(const char *from, const char *to) { return folder_exists(from) ? folder_copy(from, to) : file_copy(from, to); }
bool folder_copy(const char *from, const char *to) { return !mkdir(to, 0755) && each(from, any_copy, to); }

static bool any_flush(const char *path, const char *unused) {
    if (folder_exists(path)) return folder_flush(path);
    int file = open(path, O_RDWR);
    bool fine = file >= 0 && !fsync(file);
    if (file >= 0) close(file);
    return fine;
}
bool folder_flush(const char *path) { return each(path, any_flush, ""); }

static bool any_remove(const char *path, const char *unused) {
    if (folder_exists(path)) folder_remove(path);
    else unlink(path);
    return true;
}
void folder_remove(const char *path) {
    each(path, any_remove, "");
    rmdir(path);
}

static uint64_t sum;
static void sum_add(const void *data, size_t size) {
    for (size_t k = 0; k < size; ++k) sum = (sum ^ ((const uint8_t *)data)[k]) * 0x100000001B3;
}
static bool any_sum(const char *path, const char *unused) {
    uint64_t others = sum;
    sum = 0xCBF29CE484222325;
    sum_add(path, strlen(path));
    if (folder_exists(path)) {
        each(path, any_sum, "");
    } else {
        char *piece = malloc(PIECE);
        int file = open(path, O_RDONLY);
        for (ssize_t got; file >= 0 && (got = read(file, piece, PIECE)) > 0;) sum_add(piece, (size_t)got);
        if (file >= 0) close(file);
        free(piece);
    }
    sum += others;
    return true;
}
uint64_t folder_sum(const char *path) {
    sum = 0;
    any_sum(path, "");
    return sum;
}

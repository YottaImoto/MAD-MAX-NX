#include "edits.h"
#include "long_frame.h"
#include "packed.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../gpu/pm4/render.h"
#include "../platform/packed.h"

enum { FILES = 512, OPEN_CREATE = 0x200, OPEN_TRUNCATE = 0x400, OPEN_EXCLUSIVE = 0x800, OPEN_APPEND = 8, OPEN_FOLDER = 0x20000, NUMBERLESS = 1 };

typedef struct {
    i64 seconds, nanoseconds;
} Moment;

typedef struct {
    u32 device, inode;
    u16 mode, links;
    u32 user, group, special;
    Moment accessed, modified, changed;
    i64 size, blocks;
    u32 block_size, flags, generation;
    i32 spare;
    Moment born;
} GuestStat;

typedef struct {
    int host;
    DIR *folder;
    Packed *packed;
    u64 at;
    bool used;
    char path[256];
} File;

typedef struct {
    const char *guest;
    const char *(*root)(void);
    const char *folder;
    bool writable;
} Mount;

static File files[FILES];
static u32 files_lock;
static const Mount mounts[] = {
    {"/app0", host_data_folder, "", false},         {"/save", host_user_folder, "/save", true},
    {"/temp0", host_user_folder, "/temp", true},    {"/temp", host_user_folder, "/temp", true},      {"/download0", host_user_folder, "/download", true},
    {"/hostapp", host_data_folder, "", false},      {"/data", host_user_folder, "/data", true},
};

void files_start(void) {
    for (size_t k = 0; k < sizeof mounts / sizeof *mounts; ++k) {
        if (!mounts[k].writable) continue;
        char path[1024];
        mkdir(mounts[k].root(), 0755);
        snprintf(path, sizeof path, "%s%s", mounts[k].root(), mounts[k].folder);
        mkdir(path, 0755);
    }
    saves_start();
    edits_start();
}

#if HOST_MAC
#define FOLDER_HANDLE(folder) dirfd(folder)
#else
#define FOLDER_HANDLE(folder) (1 << 20)
#endif

bool guest_path(const char *path, char *out, size_t size) {
    while (path[0] == '/' && path[1] == '/') ++path;
    if (save_path(path, out, size)) return true;
    for (size_t k = 0; k < sizeof mounts / sizeof *mounts; ++k) {
        size_t length = strlen(mounts[k].guest);
        if (strncasecmp(path, mounts[k].guest, length) || (path[length] && path[length] != '/')) continue;
        snprintf(out, size, "%s%s%s", mounts[k].root(), mounts[k].folder, path + length);
        return true;
    }
    if (path[0] == '/') return false;
    snprintf(out, size, "%s/%s", host_data_folder(), path);
    return true;
}

static i32 failure(void) {
    switch (errno) {
    case EAGAIN: return GUEST_EAGAIN;
    case ETIMEDOUT: return GUEST_ETIMEDOUT;
    case EDEADLK: return GUEST_EDEADLK;
    case ENOTEMPTY: return GUEST_ENOTEMPTY;
    default: return errno;
    }
}

static i64 done(i64 value, bool posix) {
    if (value >= 0) return value;
    i32 problem = failure();
    if (!posix) return SCE_ERROR((u32)problem);
    *guest_error() = problem;
    return -1;
}

static File *file_of(i32 id) { return id >= 3 && id < FILES && files[id].used ? &files[id] : NULL; }
static int host_file(i32 id) {
    File *file = file_of(id);
    if (file) return file->host;
    errno = EBADF;
    return -1;
}

static i32 open_file(const char *path, i32 flags, bool posix) {
    char real[1024];
    int host = -1;
    DIR *folder = NULL;
    Packed *packed = NULL;
    bool writes = flags & (3 | OPEN_CREATE | OPEN_TRUNCATE);
    if (!guest_path(path, real, sizeof real)) {
        errno = ENOENT;
    } else if (writes && !(save_changes(path) && guest_path(path, real, sizeof real))) {
        errno = EIO;
    } else {
        struct stat about;
        int status = stat(real, &about);
        bool immutable = !strncmp(path, "/app0/", 6) || !strncmp(path, "/hostapp/", 9);
        bool missing = status < 0 && errno == ENOENT;
        bool is_folder = !status && S_ISDIR(about.st_mode);
        if (is_folder) {
            folder = opendir(real);
            host = folder ? FOLDER_HANDLE(folder) : -1;
        } else if (flags & OPEN_FOLDER) {
            errno = ENOTDIR;
        } else {
            int wanted = flags & 3;
            if (flags & OPEN_CREATE) wanted |= O_CREAT;
            if (flags & OPEN_TRUNCATE) wanted |= O_TRUNC;
            if (flags & OPEN_EXCLUSIVE) wanted |= O_EXCL;
            if (flags & OPEN_APPEND) wanted |= O_APPEND;
            if (missing && !writes && immutable) errno = ENOENT;
            else host = open(real, wanted, 0644);
            if (host < 0 && errno == ENOENT && !(flags & 3)) {
                strlcat(real, PACKED_SUFFIX, sizeof real);
                host = open(real, O_RDONLY);
                if (host >= 0 && !(packed = packed_open(host, real))) stop("%s cannot be unpacked", real);
            }
        }
    }
    if (option(SET_TRACE_FILES)) say("open %s flags %#x: %s", path, flags, host < 0 ? strerror(errno) : "ok");
    if (host < 0) return (i32)done(-1, posix);
    lock_take(&files_lock);
    i32 id = 3;
    while (id < FILES && files[id].used) ++id;
    if (id == FILES) stop("too many open files");
    files[id] = (File){host, folder, packed, 0, true, ""};
    strlcpy(files[id].path, path, sizeof files[id].path);
    lock_give(&files_lock);
    return id;
}

static i32 close_file(i32 id, bool posix) {
    File *file = file_of(id);
    if (!file) return errno = EBADF, (i32)done(-1, posix);
    if (file->packed) packed_close(file->packed);
    int problem = file->folder ? closedir(file->folder) : close(file->host);
    file->used = false;
    return (i32)done(problem, posix);
}

static void describe(const struct stat *from, GuestStat *to) {
    memset(to, 0, sizeof *to);
    to->device = 1;
    to->inode = (u32)from->st_ino;
    to->mode = from->st_mode;
    to->links = (u16)from->st_nlink;
    to->size = from->st_size;
    to->blocks = from->st_blocks;
    to->block_size = 0x10000;
    to->modified = to->changed = to->accessed = to->born = (Moment){from->st_mtime, 0};
}

i32 IMPORT(sceKernelOpen)(const char *path, i32 flags, u16 mode) { return open_file(path, flags, false); }
i32 IMPORT(open)(const char *path, i32 flags, u16 mode) { return open_file(path, flags, true); }
i32 IMPORT(sceKernelClose)(i32 id) { return close_file(id, false); }
i32 IMPORT(close)(i32 id) { return close_file(id, true); }

static i64 read_packed(File *file, void *out, u64 size, u64 at) {
    render_archive_read(file->path, at);
    return packed_read(file->packed, out, size, at);
}
static i64 read_file(i32 id, void *out, u64 size) {
    File *file = file_of(id);
    host_memory_ready(out, size);
    if (!file || !file->packed) return read(host_file(id), out, size);
    i64 got = read_packed(file, out, size, file->at);
    if (got > 0) file->at += (u64)got;
    return got;
}
static i64 read_file_at(i32 id, void *out, u64 size, i64 at) {
    File *file = file_of(id);
    return file && file->packed ? read_packed(file, out, size, (u64)at) : host_read_at(host_file(id), out, size, at);
}
static i64 read_counted(i32 id, void *out, u64 size, i64 at) {
    u64 began = host_now();
    i64 got = at < 0 ? read_file(id, out, size) : read_file_at(id, out, size, at);
    if (got > 0) beside(BESIDE_READ, (u64)got);
    beside(BESIDE_READ_TIME, host_now() - began);
    return got;
}
static i64 seek_file(i32 id, i64 at, i32 from) {
    File *file = file_of(id);
    if (!file || !file->packed) return lseek(host_file(id), at, from);
    u64 start = from == SEEK_SET ? 0 : from == SEEK_CUR ? file->at : packed_size(file->packed);
    return (i64)(file->at = start + (u64)at);
}

i64 IMPORT(sceKernelRead)(i32 id, void *out, u64 size) { return done(read_counted(id, out, size, -1), false); }
i64 IMPORT(read)(i32 id, void *out, u64 size) { return done(read_counted(id, out, size, -1), true); }
i64 IMPORT(sceKernelPread)(i32 id, void *out, u64 size, i64 at) { return done(read_counted(id, out, size, at), false); }
i64 IMPORT(sceKernelWrite)(i32 id, const void *in, u64 size) {
    if (id == 1 || id == 2) return host_log(in, size), (i64)size;
    return done(write(host_file(id), in, size), false);
}
i64 IMPORT(write)(i32 id, const void *in, u64 size) {
    if (id == 1 || id == 2) return host_log(in, size), (i64)size;
    return done(write(host_file(id), in, size), true);
}
i64 IMPORT(sceKernelPwrite)(i32 id, const void *in, u64 size, i64 at) { return done(host_write_at(host_file(id), in, size, at), false); }
i64 IMPORT(sceKernelLseek)(i32 id, i64 at, i32 from) { return done(seek_file(id, at, from), false); }
i64 IMPORT(lseek)(i32 id, i64 at, i32 from) { return done(seek_file(id, at, from), true); }
i32 IMPORT(sceKernelFstat)(i32 id, GuestStat *out) {
    struct stat about;
    const File *file = file_of(id);
    int problem = fstat(host_file(id), &about);
    if (!problem && file && file->packed) about.st_size = (off_t)packed_size(file->packed);
    if (!problem) describe(&about, out);
    return (i32)done(problem, false);
}
static int stat_file(char *real, size_t room, struct stat *about) {
    if (!stat(real, about)) return 0;
    strlcat(real, PACKED_SUFFIX, room);
    int file = open(real, O_RDONLY);
    if (file < 0) return errno = ENOENT, -1;
    PackedHead head;
    int problem = fstat(file, about);
    if (host_read_at(file, &head, sizeof head, 0) == sizeof head) about->st_size = (off_t)head.size;
    close(file);
    return problem;
}
static bool stat_opened(const char *path, struct stat *about) {
    bool found = false;
    lock_take(&files_lock);
    for (i32 id = 3; id < FILES && !found; ++id)
        found = files[id].used && !files[id].folder && !files[id].packed && !strcmp(files[id].path, path) && !fstat(files[id].host, about);
    lock_give(&files_lock);
    return found;
}
i32 IMPORT(sceKernelStat)(const char *path, GuestStat *out) {
    char real[1024];
    struct stat about;
    int problem = -1;
    if (stat_opened(path, &about)) problem = 0;
    else if (guest_path(path, real, sizeof real)) problem = stat_file(real, sizeof real, &about);
    else errno = ENOENT;
    if (!problem) describe(&about, out);
    if (option(SET_TRACE_FILES)) say("stat %s: %s", path, problem ? strerror(errno) : "ok");
    return (i32)done(problem, false);
}
i32 IMPORT(stat)(const char *path, GuestStat *out) {
    char real[1024];
    struct stat about;
    int problem = -1;
    if (stat_opened(path, &about)) problem = 0;
    else if (guest_path(path, real, sizeof real)) problem = stat_file(real, sizeof real, &about);
    else errno = ENOENT;
    if (!problem) describe(&about, out);
    return (i32)done(problem, true);
}
i32 IMPORT(sceKernelFsync)(i32 id) { return (i32)done(fsync(host_file(id)), false); }
i32 IMPORT(fsync)(i32 id) { return (i32)done(fsync(host_file(id)), true); }
i32 IMPORT(sceKernelFtruncate)(i32 id, i64 size) { return (i32)done(ftruncate(host_file(id), size), false); }
void IMPORT(sceKernelSync)(void) {}

#define WITH_PATH(name, action)                                                                                        \
    i32 IMPORT(name)(const char *path, i64 value) {                                                                    \
        char real[1024];                                                                                               \
        if (!save_changes(path)) return SCE_ERROR(GUEST_EIO);                                                          \
        if (!guest_path(path, real, sizeof real)) return SCE_ERROR(GUEST_ENOENT);                                      \
        return (i32)done(action, false);                                                                               \
    }
WITH_PATH(sceKernelTruncate, truncate(real, value))
WITH_PATH(sceKernelUnlink, unlink(real))
WITH_PATH(sceKernelMkdir, mkdir(real, 0755))
WITH_PATH(sceKernelRmdir, rmdir(real))
WITH_PATH(sceKernelUtimes, 0)
i32 IMPORT(sceKernelRename)(const char *from, const char *to) {
    char a[1024], b[1024];
    if (!save_changes(from) || !save_changes(to)) return SCE_ERROR(GUEST_EIO);
    if (!guest_path(from, a, sizeof a) || !guest_path(to, b, sizeof b)) return SCE_ERROR(GUEST_ENOENT);
    return (i32)done(rename(a, b), false);
}

i32 IMPORT(sceKernelGetdirentries)(i32 id, u8 *out, i32 size, i64 *base) {
    File *file = file_of(id);
    if (!file || !file->folder) return SCE_ERROR(GUEST_ENOTDIR);
    i32 used = 0;
    for (;;) {
        long before = telldir(file->folder);
        struct dirent *entry = readdir(file->folder);
        if (!entry) break;
        char *suffix = strstr(entry->d_name, PACKED_SUFFIX);
        if (suffix && !suffix[sizeof PACKED_SUFFIX - 1]) *suffix = 0;
        u32 length = (u32)strlen(entry->d_name), record = (8 + length + 1 + 3) & ~3u;
        if (used + (i32)record > size) {
            seekdir(file->folder, before);
            break;
        }
        *(u32 *)(out + used) = (u32)entry->d_ino ? (u32)entry->d_ino : NUMBERLESS;
        *(u16 *)(out + used + 4) = (u16)record;
        out[used + 6] = entry->d_type;
        out[used + 7] = (u8)length;
        memcpy(out + used + 8, entry->d_name, length + 1);
        used += (i32)record;
    }
    if (base) *base = 0;
    return used;
}
i32 IMPORT(sceKernelGetdents)(i32 id, u8 *out, i32 size) { return IMPORT(sceKernelGetdirentries)(id, out, size, NULL); }

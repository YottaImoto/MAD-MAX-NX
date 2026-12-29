#include "runtime.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum {
    FIOS_OK = 0,
    FIOS_ERR_BAD_PATH = (i32)0x80810002,
    FIOS_ERR_BAD_PTR = (i32)0x80810003,
    FIOS_ERR_BAD_FH = (i32)0x8081000A,
    FIOS_ERR_BAD_DH = (i32)0x8081000B,
    FIOS_ERR_ACCESS = (i32)0x8081000D,
    FIOS_ERR_EOF = (i32)0x80810018,
    FIOS_ERR_CANT_OPEN = (i32)0x8081000E,
    FIOS_O_READ = 1,
    FIOS_O_WRITE = 2,
    FIOS_O_APPEND = 4,
    FIOS_O_CREAT = 8,
    FIOS_O_TRUNC = 16,
    FIOS_O_DIRECT = 32,
    FIOS_HANDLES = 256,
};

typedef struct {
    u64 size;
    u16 open_flags;
    u16 op_flags;
    u32 buf_size;
    void *buf;
} FiosOpenParams;

typedef struct {
    i64 file_size;
    u64 access_date;
    u64 modification_date;
    u64 creation_date;
    u32 stat_flags;
    u32 name_len;
    u32 full_path_len;
    u32 offset_to_name;
    char full_path[1024];
} FiosDirEntry;

typedef struct {
    i64 file_size;
    u64 access_date;
    u64 modification_date;
    u64 creation_date;
    u32 stat_flags;
    u32 reserved;
} FiosStat;

typedef struct {
    bool used;
    i32 kfd;
    char path[512];
} FiosFile;

typedef struct {
    bool used;
    DIR *dir;
    char guest_dir[512];
    char real_dir[1024];
} FiosDir;

static FiosFile fios_files[FIOS_HANDLES];
static FiosDir fios_dirs[FIOS_HANDLES];
static u32 fios_lock;

i32 IMPORT(sceKernelOpen)(const char *path, i32 flags, u32 mode);
i32 IMPORT(sceKernelClose)(i32 id);
i64 IMPORT(sceKernelRead)(i32 id, void *out, u64 size);
i64 IMPORT(sceKernelWrite)(i32 id, const void *in, u64 size);
i64 IMPORT(sceKernelLseek)(i32 id, i64 at, i32 from);
i32 IMPORT(sceKernelFsync)(i32 id);
i32 IMPORT(sceKernelUnlink)(const char *path, i64 value);
i32 IMPORT(sceKernelMkdir)(const char *path, i64 value);

static u64 unix_to_fios_date(time_t t) { return (u64)t * 1000000000ull; }

i32 IMPORT(sceFiosFHOpenSync)(const void *attr, i32 *out_fh, const char *path, const FiosOpenParams *params) {
    (void)attr;
    if (!out_fh || !path) return FIOS_ERR_BAD_PTR;
    u16 of = params ? params->open_flags : FIOS_O_READ;
    i32 kflags = 0;
    if ((of & FIOS_O_READ) && (of & FIOS_O_WRITE)) kflags = O_RDWR;
    else if (of & FIOS_O_WRITE) kflags = O_WRONLY;
    else kflags = O_RDONLY;
    if (of & FIOS_O_CREAT) kflags |= 0x200;
    if (of & FIOS_O_TRUNC) kflags |= 0x400;
    if (of & FIOS_O_APPEND) kflags |= 8;
    i32 kfd = IMPORT(sceKernelOpen)(path, kflags, 0666);
    if (kfd < 0) {
        if (option(SET_TRACE_FILES)) say("fios open %s failed (%#x)", path, kfd);
        return FIOS_ERR_CANT_OPEN;
    }
    lock_take(&fios_lock);
    i32 slot = -1;
    for (i32 k = 1; k < FIOS_HANDLES; ++k) {
        if (!fios_files[k].used) {
            slot = k;
            fios_files[k].used = true;
            fios_files[k].kfd = kfd;
            snprintf(fios_files[k].path, sizeof fios_files[k].path, "%s", path);
            break;
        }
    }
    lock_give(&fios_lock);
    if (slot < 0) {
        IMPORT(sceKernelClose)(kfd);
        return FIOS_ERR_CANT_OPEN;
    }
    *out_fh = slot;
    if (option(SET_TRACE_FILES)) say("fios open %s -> fh=%d", path, slot);
    return FIOS_OK;
}

i32 IMPORT(sceFiosFHCloseSync)(const void *attr, i32 fh) {
    (void)attr;
    if (fh <= 0 || fh >= FIOS_HANDLES || !fios_files[fh].used) return FIOS_ERR_BAD_FH;
    i32 kfd = fios_files[fh].kfd;
    lock_take(&fios_lock);
    fios_files[fh].used = false;
    lock_give(&fios_lock);
    IMPORT(sceKernelClose)(kfd);
    return FIOS_OK;
}

i64 IMPORT(sceFiosFHReadSync)(const void *attr, i32 fh, void *buf, i64 len) {
    (void)attr;
    if (fh <= 0 || fh >= FIOS_HANDLES || !fios_files[fh].used) return FIOS_ERR_BAD_FH;
    if (len < 0) return FIOS_ERR_BAD_PTR;
    i64 got = IMPORT(sceKernelRead)(fios_files[fh].kfd, buf, (u64)len);
    return got < 0 ? FIOS_ERR_ACCESS : got;
}

i64 IMPORT(sceFiosFHWriteSync)(const void *attr, i32 fh, const void *buf, i64 len) {
    (void)attr;
    if (fh <= 0 || fh >= FIOS_HANDLES || !fios_files[fh].used) return FIOS_ERR_BAD_FH;
    if (len < 0) return FIOS_ERR_BAD_PTR;
    i64 put = IMPORT(sceKernelWrite)(fios_files[fh].kfd, buf, (u64)len);
    return put < 0 ? FIOS_ERR_ACCESS : put;
}

i64 IMPORT(sceFiosFHSeek)(i32 fh, i64 offset, i32 whence) {
    if (fh <= 0 || fh >= FIOS_HANDLES || !fios_files[fh].used) return FIOS_ERR_BAD_FH;
    int w = whence == 0 ? SEEK_SET : whence == 1 ? SEEK_CUR : SEEK_END;
    i64 pos = IMPORT(sceKernelLseek)(fios_files[fh].kfd, offset, w);
    return pos < 0 ? FIOS_ERR_ACCESS : pos;
}

i64 IMPORT(sceFiosFHTell)(i32 fh) {
    if (fh <= 0 || fh >= FIOS_HANDLES || !fios_files[fh].used) return FIOS_ERR_BAD_FH;
    i64 pos = IMPORT(sceKernelLseek)(fios_files[fh].kfd, 0, SEEK_CUR);
    return pos < 0 ? FIOS_ERR_ACCESS : pos;
}

i32 IMPORT(sceFiosFHSyncSync)(const void *attr, i32 fh) {
    (void)attr;
    if (fh <= 0 || fh >= FIOS_HANDLES || !fios_files[fh].used) return FIOS_ERR_BAD_FH;
    return IMPORT(sceKernelFsync)(fios_files[fh].kfd) < 0 ? FIOS_ERR_ACCESS : FIOS_OK;
}

i32 IMPORT(sceFiosStatSync)(const void *attr, const char *path, FiosStat *out) {
    (void)attr;
    if (!path || !out) return FIOS_ERR_BAD_PTR;
    char real[1024];
    if (!guest_path(path, real, sizeof real)) return FIOS_ERR_BAD_PATH;
    struct stat st;
    if (stat(real, &st) != 0) return FIOS_ERR_CANT_OPEN;
    memset(out, 0, sizeof *out);
    out->file_size = (i64)st.st_size;
    out->access_date = unix_to_fios_date(st.st_atime);
    out->modification_date = unix_to_fios_date(st.st_mtime);
    out->creation_date = unix_to_fios_date(st.st_ctime);
    out->stat_flags = S_ISDIR(st.st_mode) ? 1u : 0u;
    return FIOS_OK;
}

i32 IMPORT(sceFiosFileDeleteSync)(const void *attr, const char *path) {
    (void)attr;
    if (!path) return FIOS_ERR_BAD_PTR;
    return IMPORT(sceKernelUnlink)(path, 0) < 0 ? FIOS_ERR_ACCESS : FIOS_OK;
}

i32 IMPORT(sceFiosDirectoryCreate)(const void *attr, const char *path) {
    (void)attr;
    if (!path) return FIOS_ERR_BAD_PTR;
    i32 r = IMPORT(sceKernelMkdir)(path, 0);
    return (r == 0 || r == SCE_ERROR(GUEST_EEXIST)) ? FIOS_OK : FIOS_ERR_ACCESS;
}

i32 IMPORT(sceFiosDHOpenSync)(const void *attr, i32 *out_dh, const char *path, void *buf, u64 buf_size) {
    (void)attr;
    (void)buf;
    (void)buf_size;
    if (!out_dh || !path) return FIOS_ERR_BAD_PTR;
    char real[1024];
    if (!guest_path(path, real, sizeof real)) return FIOS_ERR_BAD_PATH;
    DIR *dir = opendir(real);
    if (!dir) return FIOS_ERR_CANT_OPEN;
    lock_take(&fios_lock);
    i32 slot = -1;
    for (i32 k = 1; k < FIOS_HANDLES; ++k) {
        if (!fios_dirs[k].used) {
            slot = k;
            fios_dirs[k].used = true;
            fios_dirs[k].dir = dir;
            snprintf(fios_dirs[k].guest_dir, sizeof fios_dirs[k].guest_dir, "%s", path);
            snprintf(fios_dirs[k].real_dir, sizeof fios_dirs[k].real_dir, "%s", real);
            break;
        }
    }
    lock_give(&fios_lock);
    if (slot < 0) {
        closedir(dir);
        return FIOS_ERR_CANT_OPEN;
    }
    *out_dh = slot;
    return FIOS_OK;
}

i32 IMPORT(sceFiosDHCloseSync)(const void *attr, i32 dh) {
    (void)attr;
    if (dh <= 0 || dh >= FIOS_HANDLES || !fios_dirs[dh].used) return FIOS_ERR_BAD_DH;
    DIR *dir = fios_dirs[dh].dir;
    lock_take(&fios_lock);
    fios_dirs[dh].used = false;
    lock_give(&fios_lock);
    closedir(dir);
    return FIOS_OK;
}

i32 IMPORT(sceFiosDHReadSync)(const void *attr, i32 dh, FiosDirEntry *out) {
    (void)attr;
    if (dh <= 0 || dh >= FIOS_HANDLES || !fios_dirs[dh].used || !out) return FIOS_ERR_BAD_DH;
    struct dirent *ent;
    while ((ent = readdir(fios_dirs[dh].dir)) != NULL) {
        if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")) continue;
        memset(out, 0, sizeof *out);
        char rfull[1280];
        snprintf(rfull, sizeof rfull, "%s/%s", fios_dirs[dh].real_dir, ent->d_name);
        struct stat st = {0};
        stat(rfull, &st);
        out->file_size = (i64)st.st_size;
        out->access_date = unix_to_fios_date(st.st_atime);
        out->modification_date = unix_to_fios_date(st.st_mtime);
        out->creation_date = unix_to_fios_date(st.st_ctime);
        out->stat_flags = S_ISDIR(st.st_mode) ? 1u : 0u;
        size_t dlen = strlen(fios_dirs[dh].guest_dir);
        bool slash = dlen > 0 && fios_dirs[dh].guest_dir[dlen - 1] == '/';
        int n = snprintf(out->full_path, sizeof out->full_path, "%s%s%s", fios_dirs[dh].guest_dir, slash ? "" : "/", ent->d_name);
        out->full_path_len = (u32)(n > 0 ? n : 0);
        out->name_len = (u32)strlen(ent->d_name);
        out->offset_to_name = out->full_path_len - out->name_len;
        return FIOS_OK;
    }
    return FIOS_ERR_EOF;
}

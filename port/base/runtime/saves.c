#include "folders.h"
#include "measure.h"
#include "runtime.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define PART ".part"
#define READY ".ready"
#define OLD ".old"
#define SYSTEM "/sce_sys"
#define ABOUT SYSTEM "/about"
#define ICON SYSTEM "/icon0.png"

enum { SLOTS = 4, NAME = 32, LISTED = 64, CREATE = 4, CREATE_OR_OPEN = 32, BLOCKS = 32768 };
enum {
    BAD_PARAMETER = 0x809F0000, NOT_MOUNTED = 0x809F0004, EXISTS = 0x809F0007, NOT_FOUND = 0x809F0008, INTERNAL = 0x809F000B, FULL = 0x809F000C,
    ALREADY_MOUNTED = 0x809F000D,
};
enum { DIALOG_IDLE, DIALOG_READY, DIALOG_RUNNING, DIALOG_FINISHED };
enum { DIALOG_NOT_READY = 0x80B80003, DIALOG_NOT_FINISHED = 0x80B80005, DIALOG_NOT_RUNNING = 0x80B8000B };
enum { LIST = 1, PROGRESS = 5, MESSAGE_PROGRESS = 2, CANCELLED = 1 };

typedef struct {
    char title[128], subtitle[128], detail[1024];
    u32 user;
    i32 pad;
    i64 time;
    u8 spare[32];
} SaveAbout;

typedef struct {
    i32 user, pad;
    const char *name;
    u64 blocks;
    u32 mode;
} MountRequest;

typedef struct {
    char point[16];
    u64 required;
    u32 unused, created;
    u8 spare[32];
} MountResult;

typedef struct {
    i32 user, pad;
    const char *title, *name;
} SaveNamed;

typedef struct {
    SaveNamed which;
    u32 key, order;
} SearchRequest;

typedef struct {
    u32 found;
    i32 pad;
    char (*names)[NAME];
    u32 room, filled;
    SaveAbout *abouts;
    struct {
        u64 blocks, free;
        u8 spare[32];
    } *sizes;
} SearchResult;

typedef struct {
    const void *data;
    u64 room, size;
} SaveIcon;

typedef struct {
    char name[NAME];
    SaveAbout about;
} Save;

typedef struct {
    u32 status, mode, result;
    u64 user;
    char name[NAME];
} Dialog;

_Static_assert(sizeof(SaveAbout) == 1328, "save description layout");
_Static_assert(sizeof(MountResult) == 64, "mount result layout");

typedef struct {
    char name[NAME];
    bool staged, failed;
} Slot;

static Slot slots[SLOTS];
static u32 guard;
static u32 sort_key, sort_order;
static Dialog save_dialog, message_dialog;

static bool named_well(const char *name) { return name && name[0] && name[0] != '.' && strnlen(name, NAME) < NAME && !strchr(name, '/'); }
static void folder_of(char *out, size_t size, const char *name, const char *rest) {
    snprintf(out, size, "%s/save/%s%s", host_user_folder(), name, rest);
}

static void slot_folder(char *out, size_t size, i32 slot, const char *rest) {
    char inner[1024];
    snprintf(inner, sizeof inner, "%s%s", slots[slot].staged ? PART : "", rest);
    folder_of(out, size, slots[slot].name, inner);
}

static bool save_finish(const char *name) {
    char now[1024], ready[1024], old[1024];
    folder_of(now, sizeof now, name, "");
    folder_of(ready, sizeof ready, name, READY);
    folder_of(old, sizeof old, name, OLD);
    if (folder_exists(ready)) {
        if (folder_exists(now)) {
            folder_remove(old);
            if (rename(now, old)) return false;
        }
        if (rename(ready, now)) return false;
    } else if (!folder_exists(now) && folder_exists(old)) {
        return !rename(old, now);
    }
    folder_remove(old);
    return true;
}

static bool save_stage(i32 slot) {
    if (slots[slot].staged) return true;
    char now[1024], part[1024];
    folder_of(now, sizeof now, slots[slot].name, "");
    folder_of(part, sizeof part, slots[slot].name, PART);
    folder_remove(part);
    slots[slot].failed = false;
    return slots[slot].staged = folder_exists(now) ? folder_copy(now, part) : !mkdir(part, 0755);
}

static bool save_commit(i32 slot) {
    if (!slots[slot].staged) return true;
    char part[1024], ready[1024];
    folder_of(part, sizeof part, slots[slot].name, PART);
    folder_of(ready, sizeof ready, slots[slot].name, READY);
    bool failed = slots[slot].failed;
    slots[slot].staged = false;
    slots[slot].failed = false;
    if (failed || measure_chosen()) return folder_remove(part), !failed;
    folder_remove(ready);
    return folder_flush(part) && !rename(part, ready) && save_finish(slots[slot].name);
}

u64 saves_sum(void) {
    char path[1024];
    folder_of(path, sizeof path, "", "");
    return folder_sum(path);
}

void saves_start(void) {
    static char names[LISTED][NAME];
    char path[1024];
    u32 count = 0;
    folder_of(path, sizeof path, "", "");
    DIR *folder = opendir(path);
    if (!folder) stop("no save folder %s", path);
    for (struct dirent *entry; count < LISTED && (entry = readdir(folder));) {
        char *suffix = strchr(entry->d_name, '.');
        if (!suffix || suffix == entry->d_name || suffix - entry->d_name >= NAME) continue;
        if (strcmp(suffix, PART) && strcmp(suffix, READY) && strcmp(suffix, OLD)) continue;
        snprintf(names[count++], NAME, "%.*s", (int)(suffix - entry->d_name), entry->d_name);
    }
    closedir(folder);
    for (u32 k = 0; k < count; ++k) {
        folder_of(path, sizeof path, names[k], PART);
        folder_remove(path);
        say("save %s was left half written, %s", names[k], save_finish(names[k]) ? "a whole one is in place" : "and cannot be put right");
    }
}

static bool about_write(i32 slot, const SaveAbout *about) {
    char path[1024];
    slot_folder(path, sizeof path, slot, SYSTEM);
    mkdir(path, 0755);
    slot_folder(path, sizeof path, slot, ABOUT);
    FILE *file = fopen(path, "wb");
    if (!file) {
        slots[slot].failed = true;
        return false;
    }
    SaveAbout copy = *about;
    copy.time = time(NULL);
    bool ok = fwrite(&copy, sizeof copy, 1, file) == 1 && fflush(file) == 0;
    if (fclose(file) != 0) ok = false;
    if (!ok) slots[slot].failed = true;
    return ok;
}
static FILE *about_open(const char *name, bool staged) {
    const char *places[] = {staged ? PART ABOUT : ABOUT, ".about"};
    char path[1024];
    FILE *file = NULL;
    for (u32 k = 0; k < 2 && !file; ++k) {
        folder_of(path, sizeof path, name, places[k]);
        file = fopen(path, "rb");
    }
    return file;
}
static SaveAbout about_read(const char *name, bool staged) {
    SaveAbout about = {0};
    FILE *file = about_open(name, staged);
    if (file) {
        if (fread(&about, sizeof about, 1, file) != 1) about = (SaveAbout){0};
        fclose(file);
    }
    return about;
}

static i32 slot_of(const char *point) {
    if (strncmp(point, "/savedata", 9)) return -1;
    i32 slot = point[9] - '0';
    return slot >= 0 && slot < SLOTS && slots[slot].name[0] ? slot : -1;
}
bool save_path(const char *path, char *out, size_t size) {
    i32 slot = slot_of(path);
    if (slot < 0) return false;
    slot_folder(out, size, slot, path + 10);
    return true;
}
bool save_changes(const char *path) {
    lock_take(&guard);
    i32 slot = slot_of(path);
    bool fine = slot < 0 || save_stage(slot);
    lock_give(&guard);
    return fine;
}

i32 IMPORT(sceSaveDataInitialize)(const void *parameters) { return 0; }
i32 IMPORT(sceSaveDataInitialize3)(const void *parameters) { return 0; }
i32 IMPORT(sceSaveDataTerminate)(void) { return 0; }
i32 IMPORT(sceSaveDataCheckBackupData)(const void *p) { return (i32)NOT_FOUND; }
i32 IMPORT(sceSaveDataRestoreBackupData)(const void *p) { return (i32)NOT_FOUND; }

static i32 mount(const MountRequest *request, MountResult *result) {
    char path[1024];
    if (!named_well(request->name)) return (i32)BAD_PARAMETER;
    if (!save_finish(request->name)) return (i32)INTERNAL;
    folder_of(path, sizeof path, request->name, "");
    bool exists = folder_exists(path);
    if (exists && request->mode & CREATE) return (i32)EXISTS;
    if (!exists && !(request->mode & (CREATE | CREATE_OR_OPEN))) return (i32)NOT_FOUND;
    i32 slot = -1;
    for (i32 k = SLOTS - 1; k >= 0; --k) {
        if (!strcmp(slots[k].name, request->name)) return (i32)ALREADY_MOUNTED;
        if (!slots[k].name[0]) slot = k;
    }
    if (slot < 0) return (i32)FULL;
    slots[slot] = (Slot){0};
    strcpy(slots[slot].name, request->name);
    if (!exists) {
        if (!save_stage(slot)) return slots[slot].name[0] = 0, (i32)INTERNAL;
        about_write(slot, &(SaveAbout){0});
    }
    *result = (MountResult){.created = !exists};
    snprintf(result->point, sizeof result->point, "/savedata%d", slot);
    say("save %s mounted at %s, %s", request->name, result->point, exists ? "opened" : "created");
    return 0;
}
i32 IMPORT(sceSaveDataMount2)(const MountRequest *request, MountResult *result) {
    lock_take(&guard);
    i32 answer = mount(request, result);
    lock_give(&guard);
    return answer;
}
typedef struct {
    i32 user, pad;
    const char *title, *name, *fingerprint;
    u64 blocks;
    u32 mode;
} MountV1Request;
i32 IMPORT(sceSaveDataMount)(const MountV1Request *request, MountResult *result) {
    MountRequest v2 = {request->user, 0, request->name, request->blocks, request->mode};
    return IMPORT(sceSaveDataMount2)(&v2, result);
}
i32 IMPORT(sceSaveDataUmount)(const char *point) {
    lock_take(&guard);
    i32 slot = slot_of(point);
    bool staged = slot >= 0 && slots[slot].staged, fine = slot < 0 || save_commit(slot);
    if (staged) say("save %s %s", slots[slot].name, fine ? "written" : "could not be put in place");
    if (slot >= 0) slots[slot].name[0] = 0;
    lock_give(&guard);
    return slot < 0 ? (i32)NOT_FOUND : fine ? 0 : (i32)INTERNAL;
}
i32 IMPORT(sceSaveDataUmountWithBackup)(const char *point) { return IMPORT(sceSaveDataUmount)(point); }
i32 IMPORT(sceSaveDataSetParam)(const char *point, u32 kind, const void *data, u64 size) {
    i32 slot = slot_of(point);
    if (slot < 0) return (i32)NOT_MOUNTED;
    if (!save_changes(point)) return (i32)INTERNAL;
    SaveAbout about = about_read(slots[slot].name, true);
    switch (kind) {
    case 0: about = *(const SaveAbout *)data; break;
    case 1: snprintf(about.title, sizeof about.title, "%.*s", (int)size, (const char *)data); break;
    case 2: snprintf(about.subtitle, sizeof about.subtitle, "%.*s", (int)size, (const char *)data); break;
    case 3: snprintf(about.detail, sizeof about.detail, "%.*s", (int)size, (const char *)data); break;
    case 4: about.user = *(const u32 *)data; break;
    default: return (i32)BAD_PARAMETER;
    }
    about_write(slot, &about);
    return 0;
}
i32 IMPORT(sceSaveDataSaveIcon)(const char *point, const SaveIcon *icon) {
    i32 slot = slot_of(point);
    if (slot < 0) return (i32)NOT_MOUNTED;
    if (!save_changes(point)) return (i32)INTERNAL;
    char path[1024];
    slot_folder(path, sizeof path, slot, SYSTEM);
    mkdir(path, 0755);
    slot_folder(path, sizeof path, slot, ICON);
    FILE *file = fopen(path, "wb");
    if (!file) return (i32)INTERNAL;
    bool written = fwrite(icon->data, 1, icon->size, file) == icon->size;
    fclose(file);
    return written ? 0 : (i32)INTERNAL;
}
i32 IMPORT(sceSaveDataDelete)(const SaveNamed *which) {
    if (!named_well(which->name)) return (i32)BAD_PARAMETER;
    if (measure_chosen()) return 0;
    char from[1024], to[1024], stamp[64];
    snprintf(stamp, sizeof stamp, ".deleted-%lld", (long long)time(NULL));
    folder_of(from, sizeof from, which->name, "");
    snprintf(to, sizeof to, "%s/temp/%s%s", host_user_folder(), which->name, stamp);
    if (rename(from, to)) return (i32)NOT_FOUND;
    say("save %s moved to %s", which->name, to);
    return 0;
}

static bool matches(const char *text, const char *pattern) {
    if (!*pattern) return !*text;
    if (*pattern == '%') {
        for (;; ++text) {
            if (matches(text, pattern + 1)) return true;
            if (!*text) return false;
        }
    }
    return *text && (*pattern == '_' || *pattern == *text) && matches(text + 1, pattern + 1);
}
static int in_order(const void *left, const void *right) {
    const Save *a = left, *b = right;
    int order = sort_key == 1   ? (a->about.user > b->about.user) - (a->about.user < b->about.user)
                : sort_key == 3 ? (a->about.time > b->about.time) - (a->about.time < b->about.time)
                                : strcmp(a->name, b->name);
    return sort_order ? -order : order;
}
i32 IMPORT(sceSaveDataDirNameSearch)(const SearchRequest *request, SearchResult *result) {
    char path[1024];
    folder_of(path, sizeof path, "", "");
    lock_take(&guard);
    Save *saves = malloc(LISTED * sizeof *saves);
    u32 count = 0;
    DIR *folder = opendir(path);
    if (!folder) stop("no save folder %s", path);
    for (struct dirent *entry; count < LISTED && (entry = readdir(folder));) {
        if (!named_well(entry->d_name) || strchr(entry->d_name, '.')) continue;
        if (request->which.name && request->which.name[0] && !matches(entry->d_name, request->which.name)) continue;
        strcpy(saves[count].name, entry->d_name);
        saves[count++].about = about_read(entry->d_name, false);
    }
    closedir(folder);
    sort_key = request->key;
    sort_order = request->order;
    qsort(saves, count, sizeof *saves, in_order);
    result->found = count;
    result->filled = count < result->room ? count : result->room;
    for (u32 k = 0; k < result->filled; ++k) {
        if (result->names) memcpy(result->names[k], saves[k].name, NAME);
        if (result->abouts) result->abouts[k] = saves[k].about;
        if (result->sizes) {
            memset(&result->sizes[k], 0, sizeof *result->sizes);
            result->sizes[k].blocks = BLOCKS;
            result->sizes[k].free = BLOCKS / 2;
        }
    }
    free(saves);
    lock_give(&guard);
    return 0;
}

static i32 dialog_start(Dialog *dialog) { return dialog->status = DIALOG_READY, 0; }
static i32 dialog_end(Dialog *dialog) { return dialog->status = DIALOG_IDLE, 0; }
static i32 dialog_close(Dialog *dialog) {
    if (dialog->status != DIALOG_RUNNING) return (i32)DIALOG_NOT_RUNNING;
    return dialog->status = DIALOG_FINISHED, 0;
}
static i32 dialog_progress(Dialog *dialog) { return dialog->status == DIALOG_RUNNING ? 0 : (i32)DIALOG_NOT_RUNNING; }

i32 IMPORT(sceSaveDataDialogInitialize)(void) { return dialog_start(&save_dialog); }
i32 IMPORT(sceSaveDataDialogTerminate)(void) { return dialog_end(&save_dialog); }
i32 IMPORT(sceSaveDataDialogUpdateStatus)(void) { return (i32)save_dialog.status; }
i32 IMPORT(sceSaveDataDialogIsReadyToDisplay)(void) { return 1; }
i32 IMPORT(sceSaveDataDialogClose)(const void *parameters) { return dialog_close(&save_dialog); }
i32 IMPORT(sceSaveDataDialogProgressBarSetValue)(i32 target, u32 value) { return dialog_progress(&save_dialog); }
i32 IMPORT(sceSaveDataDialogOpen)(const u8 *request) {
    if (save_dialog.status == DIALOG_IDLE) return (i32)DIALOG_NOT_READY;
    const u8 *items = *(const u8 *const *)(request + 72);
    const char *names = items ? *(const char *const *)(items + 16) : NULL;
    u32 count = items ? *(const u32 *)(items + 24) : 0;
    save_dialog = (Dialog){.mode = *(const u32 *)(request + 52), .user = *(const u64 *)(request + 112)};
    save_dialog.status = save_dialog.mode == PROGRESS ? DIALOG_RUNNING : DIALOG_FINISHED;
    if (count) memcpy(save_dialog.name, names, NAME - 1);
    if (save_dialog.mode == LIST && !count && !*(const u64 *)(items + 32)) save_dialog.result = CANCELLED;
    say("save dialog: mode %u, %u saves, first %s, answered %s", save_dialog.mode, count, count ? save_dialog.name : "none", save_dialog.result ? "cancel" : "yes");
    return 0;
}
i32 IMPORT(sceSaveDataDialogGetResult)(u8 *out) {
    if (save_dialog.status != DIALOG_FINISHED) return (i32)DIALOG_NOT_FINISHED;
    *(u32 *)out = save_dialog.mode;
    *(u32 *)(out + 4) = save_dialog.result;
    *(u32 *)(out + 8) = 1;
    char *name = *(char **)(out + 16);
    SaveAbout *about = *(SaveAbout **)(out + 24);
    if (name) memcpy(name, save_dialog.name, NAME);
    if (about && save_dialog.name[0]) *about = about_read(save_dialog.name, false);
    *(u64 *)(out + 32) = save_dialog.user;
    return 0;
}

i32 IMPORT(sceCommonDialogInitialize)(void) { return 0; }
i32 IMPORT(sceMsgDialogInitialize)(void) { return dialog_start(&message_dialog); }
i32 IMPORT(sceMsgDialogTerminate)(void) { return dialog_end(&message_dialog); }
i32 IMPORT(sceMsgDialogUpdateStatus)(void) { return (i32)message_dialog.status; }
i32 IMPORT(sceMsgDialogClose)(void) { return dialog_close(&message_dialog); }
i32 IMPORT(sceMsgDialogOpen)(const u8 *request) {
    if (message_dialog.status == DIALOG_IDLE) return (i32)DIALOG_NOT_READY;
    message_dialog.mode = *(const u32 *)(request + 56);
    message_dialog.status = message_dialog.mode == MESSAGE_PROGRESS ? DIALOG_RUNNING : DIALOG_FINISHED;
    say("message dialog: mode %u, answered yes", message_dialog.mode);
    return 0;
}
i32 IMPORT(sceMsgDialogGetResult)(u32 *out) {
    if (message_dialog.status != DIALOG_FINISHED) return (i32)DIALOG_NOT_FINISHED;
    out[0] = message_dialog.mode;
    out[1] = 0;
    out[2] = 1;
    return 0;
}

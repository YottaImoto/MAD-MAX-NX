#include "edits.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../platform/packed.h"

#if HOST_MAC
#define EDITS_FILE "generated/edits.bin"
#else
#define EDITS_FILE "romfs:/edits.bin"
#endif

static struct {
    EditsHead head;
    const EditedArchive *archives;
    const Edit *items;
} edits;

static bool archive_fits(const EditedArchive *archive) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s" PACKED_SUFFIX, host_data_folder(), archive->path);
    PackedHead head;
    int file = open(path, O_RDONLY);
    bool fits = file >= 0 && host_read_at(file, &head, sizeof head, 0) == sizeof head && !memcmp(head.mark, PACKED_MARK, sizeof head.mark) && head.size == archive->size;
    if (file >= 0) close(file);
    if (!fits) say("edits: off, %s is not the archive they were made for", path);
    return fits;
}

void edits_start(void) {
    int file = option(SET_PACKED_EDITS) ? open(EDITS_FILE, O_RDONLY) : -1;
    if (file < 0) return say("edits: off, %s", option(SET_PACKED_EDITS) ? "no " EDITS_FILE : "by the settings");
    EditsHead head;
    if (host_read_at(file, &head, sizeof head, 0) != sizeof head || memcmp(head.mark, EDITS_MARK, sizeof head.mark)) stop("%s is from another version", EDITS_FILE);
    if (option(SET_SKIP_LEVEL_FROM) != head.made_for) {
        close(file);
        return say("edits: off, they are made for SKIP_LEVEL_FROM %u, not %llu", head.made_for, option(SET_SKIP_LEVEL_FROM));
    }
    u64 archives = head.archives * sizeof(EditedArchive), size = archives + head.count * sizeof(Edit);
    u8 *body = malloc(size);
    if (host_read_at(file, body, size, sizeof head) != (i64)size) stop("%s is cut short", EDITS_FILE);
    close(file);
    const EditedArchive *list = (const EditedArchive *)body;
    for (u32 k = 0; k < head.archives; ++k)
        if (!archive_fits(&list[k])) return free(body);
    edits.head = head;
    edits.archives = list;
    edits.items = (const Edit *)(body + archives);
    say("edits: %u words in %u archives", head.count, head.archives);
}

u64 skip_level_from(void) { return edits.head.count ? edits.head.skip_level_from : option(SET_SKIP_LEVEL_FROM); }

Edits edits_for(const char *path) {
    size_t length = strlen(path);
    for (u32 k = 0; k < edits.head.archives; ++k) {
        const EditedArchive *archive = &edits.archives[k];
        char name[sizeof archive->path + sizeof PACKED_SUFFIX + 1];
        size_t size = (size_t)snprintf(name, sizeof name, "/%s" PACKED_SUFFIX, archive->path);
        if (length >= size && !strcasecmp(path + length - size, name)) return (Edits){edits.items + archive->first, archive->count, archive->path};
    }
    return (Edits){0};
}

static void edit_apply(const Edits *list, const Edit *edit, u8 *out, u64 size, u64 place) {
    if (place < size && size - place >= sizeof edit->before && memcmp(out + place, &edit->before, sizeof edit->before)) stop("edits: %s has another word at %#llx", list->archive, edit->word * 4ull);
    for (u32 k = 0; k < sizeof edit->after; ++k)
        if (place + k < size) out[place + k] = ((const u8 *)&edit->after)[k];
}

void edits_apply(const Edits *list, u8 *out, u64 size, u64 at) {
    u32 low = 0, high = list->count;
    while (low < high) {
        u32 middle = (low + high) / 2;
        if ((list->items[middle].word + 1ull) * 4 <= at) low = middle + 1;
        else high = middle;
    }
    for (; low < list->count && list->items[low].word * 4ull < at + size; ++low) edit_apply(list, &list->items[low], out, size, list->items[low].word * 4ull - at);
}

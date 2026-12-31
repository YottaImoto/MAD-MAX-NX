#include "../menu/trophies.h"
#include "runtime.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

enum { USER = 1, SKU_FULL = 3, SFO_MARK = 0x46535000, SFO_SIZE = 16 << 10 };

typedef struct {
    u32 mark, version, keys, values, count;
} SfoHead;

typedef struct {
    u16 key, format;
    u32 size, room, value;
} SfoEntry;

static i32 disc_number(u32 which) {
    static u8 file[SFO_SIZE];
    char path[1024], wanted[32];
    snprintf(path, sizeof path, "%s/sce_sys/param.sfo", host_data_folder());
    snprintf(wanted, sizeof wanted, "USER_DEFINED_PARAM_%u", which);
    FILE *from = fopen(path, "rb");
    size_t size = from ? fread(file, 1, sizeof file - 1, from) : 0;
    if (from) fclose(from);
    const SfoHead *head = (const SfoHead *)file;
    const SfoEntry *entries = (const SfoEntry *)(head + 1);
    if (size < sizeof *head || head->mark != SFO_MARK) return say("%s was not read", path), 0;
    for (u32 k = 0; k < head->count; ++k)
        if (!strcmp((const char *)file + head->keys + entries[k].key, wanted)) return *(const i32 *)(file + head->values + entries[k].value);
    return 0;
}

static bool language_of_console(void) { return !strcmp(option_text(SET_GAME_LANGUAGE), "auto"); }

i32 system_language(void) { return language_of_console() ? host_language() : (i32)option(SET_GAME_LANGUAGE); }

i32 IMPORT(sceUserServiceInitialize)(const void *parameters) { return 0; }
i32 IMPORT(sceUserServiceGetInitialUser)(i32 *out) { return *out = USER, 0; }

i32 IMPORT(sceSystemServiceParamGetInt)(i32 id, i32 *out) {
    switch (id) {
    case 1:
        *out = system_language();
        say("system language %d from the %s", *out, language_of_console() ? "console" : "settings");
        break;
    case 2: case 3: case 1000: *out = 1; break;
    case 4: *out = 300; break;
    default: *out = 0;
    }
    return 0;
}
i32 IMPORT(sceSystemServiceGetStatus)(u8 *out) { return memset(out, 0, 12), 0; }
i32 IMPORT(sceSystemServiceReceiveEvent)(void *event) { return (i32)0x80A10004; }
i32 IMPORT(sceSystemServiceHideSplashScreen)(void) { return 0; }

i32 IMPORT(sceSysmoduleLoadModule)(u16 id) { return 0; }
i32 IMPORT(sceSysmoduleUnloadModule)(u16 id) { return 0; }
i32 IMPORT(sceSysmoduleIsLoaded)(u16 id) { return 0; }
i32 IMPORT(sceKernelIsNeoMode)(void) { return 0; }
i32 IMPORT(sceKernelGetCurrentCpu)(void) { return 0; }
i32 IMPORT(sceKernelCheckReachability)(const char *path) {
    char real[1024];
    if (!path || !guest_path(path, real, sizeof real)) return SCE_ERROR(GUEST_ENOENT);
    return access(real, F_OK) == 0 ? 0 : SCE_ERROR(GUEST_ENOENT);
}
i32 IMPORT(sceKernelDlsym)(i32 handle, const char *name, u64 *out) { return *out = 0, SCE_ERROR(GUEST_ESRCH); }
i32 IMPORT(sceKernelGetModuleList)(i32 *list, u64 size, u64 *count) { return *count = 0, 0; }

i32 IMPORT(sceUserServiceTerminate)(void) { return 0; }
i32 IMPORT(sceUserServiceGetLoginUserIdList)(i32 *list) {
    list[0] = USER;
    list[1] = list[2] = list[3] = -1;
    return 0;
}
i32 IMPORT(sceUserServiceGetUserName)(i32 user, char *out, u64 size) {
    if (out && size) snprintf(out, (size_t)size, "Player");
    return 0;
}
i32 IMPORT(sceUserServiceGetEvent)(void *event) { return (i32)0x80960007; }

i32 IMPORT(sceAppContentInitialize)(const void *in, u8 *out) { return memset(out, 0, 40), 0; }
i32 IMPORT(sceAppContentAppParamGetInt)(u32 id, i32 *out) {
    *out = id ? disc_number(id) : SKU_FULL;
    say("number %u of the disc: %d", id, *out);
    return 0;
}
i32 IMPORT(sceAppContentGetAddcontInfoList)(u32 label, void *list, u32 size, u32 *found) { return *found = 0, 0; }

i32 IMPORT(sceDiscMapIsRequestOnHDD)(const char *path, i64 at, i64 size, i32 *out) { return *out = 1, 0; }

enum { PLAYGO_HANDLE = 1, LOCAL_FAST = 3 };
i32 IMPORT(scePlayGoInitialize)(const void *parameters) { return 0; }
i32 IMPORT(scePlayGoOpen)(i32 *out, const void *parameters) { return *out = PLAYGO_HANDLE, 0; }
i32 IMPORT(scePlayGoGetLocus)(i32 handle, const u16 *chunks, u32 count, i8 *out) { return memset(out, LOCAL_FAST, count), 0; }
i32 IMPORT(scePlayGoGetProgress)(i32 handle, const u16 *chunks, u32 count, u64 *out) { return out[0] = out[1] = 1, 0; }
i32 IMPORT(scePlayGoGetEta)(i32 handle, const u16 *chunks, u32 count, i64 *out) { return *out = 0, 0; }
i32 IMPORT(scePlayGoGetInstallSpeed)(i32 handle, i32 *out) { return *out = 1, 0; }
i32 IMPORT(scePlayGoGetLanguageMask)(i32 handle, u64 *out) { return *out = ~0ull, 0; }
i32 IMPORT(scePlayGoGetToDoList)(i32 handle, void *list, u32 count, u32 *out) { return *out = 0, 0; }
i32 IMPORT(scePlayGoClose)(i32 handle) { return 0; }
i32 IMPORT(scePlayGoTerminate)(void) { return 0; }

enum { SIGNED_OUT = 0x80550006, NOT_CONNECTED = 0x80412108, NO_NETWORK = 0x80410133 };
i32 IMPORT(sceNpGetState)(i32 user, i32 *out) { return *out = 1, 0; }
i32 IMPORT(sceNpGetNpId)(i32 user, void *out) { return (i32)SIGNED_OUT; }
i32 IMPORT(sceNpGetAccountIdA)(i32 user, u64 *out) { return (i32)SIGNED_OUT; }
i32 IMPORT(sceNpGetAccountCountry)(i32 user, void *out) { return (i32)SIGNED_OUT; }
i32 IMPORT(sceNetCtlGetState)(i32 *out) { return *out = 0, 0; }
i32 IMPORT(sceNetCtlGetInfo)(i32 code, void *out) { return (i32)NOT_CONNECTED; }
i32 IMPORT(sceNetCtlGetNatInfo)(u32 *out) { return out[1] = 0, out[2] = 3, out[3] = 0, 0; }
i32 *IMPORT(sceNetErrnoLoc)(void) {
    static i32 value;
    return &value;
}
i32 IMPORT(sceNetInit)(void) { return 0; }
i32 IMPORT(sceNetPoolCreate)(const char *name, i32 size, i32 flags) { return 1; }
i32 IMPORT(sceNetSocket)(const char *name, i32 family, i32 type, i32 protocol) { return (i32)NO_NETWORK; }
i32 IMPORT(sceNetResolverCreate)(const char *name, i32 pool, i32 flags) { return 1; }
i32 IMPORT(sceNetEpollCreate)(const char *name, i32 flags) { return 1; }
i32 IMPORT(sceHttpInit)(i32 net, i32 ssl, u64 size) { return 1; }
i32 IMPORT(sceSslInit)(u64 size) { return 1; }
i32 IMPORT(sceNpWebApiInitialize)(i32 http, u64 size) { return 1; }
i32 IMPORT(sceNpTrophyCreateContext)(i32 *out) { return *out = 1, 0; }
i32 IMPORT(sceNpTrophyCreateHandle)(i32 *out) { return *out = 1, 0; }
i32 IMPORT(sceNpTrophyRegisterContext)(i32 ctx, i32 handle, u64 options) {
    (void)ctx; (void)handle; (void)options;
    trophies_init();
    return 0;
}
i32 IMPORT(sceNpTrophyUnlockTrophy)(i32 ctx, i32 handle, i32 trophy_id, i32 *platinum_id) {
    (void)ctx; (void)handle;
    return trophies_unlock(trophy_id, platinum_id);
}
i32 IMPORT(socket)(i32 family, i32 type, i32 protocol) { return *guest_error() = GUEST_ENETDOWN, -1; }

i32 IMPORT(sceMouseInit)(void) { return 0; }
i32 IMPORT(sceMouseOpen)(i32 user, i32 type, i32 index, const void *parameters) { return (i32)0x80DF0007; }
i32 IMPORT(sceRazorIsLoaded)(void) { return 0; }

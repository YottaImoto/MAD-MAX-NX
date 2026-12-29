#include "runtime.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "toml.h"

enum { KEY = 32, VALUE = 4096 };

typedef enum { SECTION_GAME, SECTION_PICTURE, SECTION_SYSTEM, SECTION_DEBUG, SECTION_MAC, SECTIONS } Section;
typedef enum { KIND_NUMBER, KIND_SWITCH, KIND_TEXT } Kind;

#if HOST_MAC
enum { SECTIONS_HERE = SECTIONS };
#else
enum { SECTIONS_HERE = SECTION_MAC };
#endif

static const struct {
    Section section;
    const char *name;
    Kind kind;
    const char *value, *about;
} settings[] = {
#define X(section, name, kind, value, about) {SECTION_##section, #name, KIND_##kind, value, about},
    SETTINGS(X)
#undef X
};
static const char *const sections[SECTIONS] = {"game", "picture", "system", "debug", "mac"};

static struct {
    const char *value;
    u64 number;
    bool from_environment;
} chosen[SETTING_COUNT];
static bool started;

static const char *value_now(Setting setting);

static const SettingGroup *group_led_by(Setting step) {
    for (u32 k = 0; k < setting_group_count; ++k)
        if (setting_groups[k].step == step) return &setting_groups[k];
    return NULL;
}

static const char *part_usual(const SettingGroup *group, u32 part) {
    for (u32 k = 0; k < SETTING_STEPS && group->levels[k].step; ++k)
        if (!strcmp(group->levels[k].step, value_now(group->step))) return group->levels[k].parts[part];
    return settings[group->parts[part]].value;
}

static const char *setting_usual(Setting setting) {
    for (const SettingGroup *group = setting_groups; group < setting_groups + setting_group_count; ++group)
        for (u32 k = 0; k < group->count; ++k)
            if (group->parts[k] == setting) return part_usual(group, k);
    for (u32 k = 0; k < game_setting_count; ++k)
        if (game_settings[k].setting == setting) return game_settings[k].value;
    return settings[setting].value;
}

static const char *value_now(Setting setting) {
    const char *text = __atomic_load_n(&chosen[setting].value, __ATOMIC_ACQUIRE);
    return text && *text ? text : setting_usual(setting);
}

static u64 number_of(Setting setting, const char *value) { return strtoull(value && *value ? value : setting_usual(setting), NULL, 0); }

static void setting_choose(Setting setting, const char *value) {
    __atomic_store_n(&chosen[setting].value, value, __ATOMIC_RELEASE);
    __atomic_store_n(&chosen[setting].number, number_of(setting, value), __ATOMIC_RELEASE);
    const SettingGroup *group = group_led_by(setting);
    for (u32 k = 0; group && k < group->count; ++k) setting_choose(group->parts[k], chosen[group->parts[k]].value);
}

static const char *key_of(Setting setting, char *out) {
    const char *name = settings[setting].name;
    size_t size = strlen(name);
    for (size_t k = 0; k <= size; ++k) out[k] = (char)tolower((u8)name[k]);
    return out;
}

static const char *written(Setting setting, const char *value, char *out) {
    Kind kind = settings[setting].kind;
    if (kind == KIND_TEXT) snprintf(out, VALUE, "\"%s\"", value);
    else snprintf(out, VALUE, "%s", kind == KIND_NUMBER ? value : strtoull(value, NULL, 0) ? "true" : "false");
    return out;
}

static char *file_text(const char *path) {
    char fresh[1024];
    char *text = toml_read(path);
    snprintf(fresh, sizeof fresh, "%s.new", path);
    if (!text && !rename(fresh, path)) text = toml_read(path);
    return text ?: strdup("# Settings of " GAME_NAME ", read when it starts.\n# A line with # in front shows the usual value. Take the # away to set your own.\n");
}

static char *setting_put(char *text, Setting setting, const char *value) {
    char key[KEY], line[VALUE];
    return toml_put(text, &(TomlLine){sections[settings[setting].section], settings[setting].about, key_of(setting, key), written(setting, value, line), !strcmp(value, setting_usual(setting))});
}

static char *setting_read(char *text, Setting setting) {
    char key[KEY], value[VALUE];
    if (!toml_find(text, key_of(setting, key), value, sizeof value)) return setting_put(text, setting, setting_usual(setting));
    if (!chosen[setting].from_environment) setting_choose(setting, strdup(value));
    return text;
}

void settings_start(void) {
    for (Setting k = 0; k < SETTING_COUNT; ++k) {
        setting_choose(k, getenv(settings[k].name));
        chosen[k].from_environment = chosen[k].value;
    }
    __atomic_store_n(&started, true, __ATOMIC_RELEASE);
    const char *path = host_settings_file();
    char *text = file_text(path), *before = toml_read(path);
    for (Setting k = 0; k < SETTING_COUNT; ++k)
        if (settings[k].section < SECTIONS_HERE) text = setting_read(text, k);
    if ((!before || strcmp(text, before)) && !toml_write(path, text)) say("%s was not written", path);
    free(before);
    free(text);
}

const char *setting_name(Setting setting) { return settings[setting].name; }

bool setting_of_picture(Setting setting) { return settings[setting].section == SECTION_PICTURE; }

bool setting_mixed(Setting step) {
    const SettingGroup *group = group_led_by(step);
    for (u32 k = 0; group && k < group->count; ++k)
        if (strcmp(value_now(group->parts[k]), setting_usual(group->parts[k]))) return true;
    return false;
}

void setting_try(Setting setting, const char *value) {
    const SettingGroup *group = group_led_by(setting);
    for (u32 k = 0; group && k < group->count; ++k) setting_choose(group->parts[k], NULL);
    setting_choose(setting, value);
}

void setting_save(Setting setting, const char *value) {
    const char *path = host_settings_file();
    const SettingGroup *group = group_led_by(setting);
    say("setting %s = %s from the menu", settings[setting].name, value);
    char *text = setting_put(file_text(path), setting, value);
    for (u32 k = 0; group && k < group->count; ++k) text = setting_put(text, group->parts[k], setting_usual(group->parts[k]));
    if (!toml_write(path, text)) say("%s was not written", path);
    free(text);
}

void setting_set(Setting setting, const char *value) {
    setting_try(setting, value);
    setting_save(setting, value);
}

const char *option_text(Setting setting) {
    const char *text = value_now(setting);
    return *text ? text : NULL;
}

uint64_t option(Setting setting) {
    if (__builtin_expect(!__atomic_load_n(&started, __ATOMIC_ACQUIRE), 0)) return number_of(setting, NULL);
    return __atomic_load_n(&chosen[setting].number, __ATOMIC_ACQUIRE);
}

void settings_print(void) {
    for (Setting k = 0; k < SETTING_COUNT; ++k)
        if (chosen[k].value && *chosen[k].value && strcmp(chosen[k].value, setting_usual(k))) say("setting %s = %.200s from %s", settings[k].name, chosen[k].value, chosen[k].from_environment ? "the environment" : "the file");
}

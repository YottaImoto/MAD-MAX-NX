#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    const char *section, *about, *key, *value;
    bool usual;
} TomlLine;

char *toml_read(const char *path);
bool toml_write(const char *path, const char *text);
bool toml_find(const char *text, const char *key, char *out, size_t size);
char *toml_put(char *text, const TomlLine *line);

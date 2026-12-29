#include "runtime.h"

#include <ctype.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    u32 general, floating;
    u64 *stack;
    u8 *saved;
} VaList;

typedef struct {
    VaList list;
    struct {
        u64 general[6];
        V vectors[8];
    } saved;
} VaArea;

static u64 next_general(VaList *list) {
    if (list->general < 48) {
        u64 value = *(u64 *)(list->saved + list->general);
        list->general += 8;
        return value;
    }
    return *list->stack++;
}

static double next_double(VaList *list) {
    if (list->floating < 176) {
        double value = *(double *)(list->saved + list->floating);
        list->floating += 16;
        return value;
    }
    return *(double *)list->stack++;
}

static size_t put(char *out, size_t size, size_t used, const char *format, ...) {
    va_list list;
    va_start(list, format);
    int length = vsnprintf(used < size ? out + used : NULL, used < size ? size - used : 0, format, list);
    va_end(list);
    return length > 0 ? (size_t)length : 0;
}

static size_t format_list(char *out, size_t size, const char *format, VaList *list) {
    size_t used = 0;
    while (*format) {
        if (*format != '%') {
            if (used + 1 < size) out[used] = *format;
            ++used;
            ++format;
            continue;
        }
        char spec[48];
        size_t length = 0;
        const char *start = format++;
        spec[length++] = '%';
        while (*format && strchr("-+ #0'", *format) && length < 20) spec[length++] = *format++;
        for (int part = 0; part < 2; ++part) {
            if (part == 1) {
                if (*format != '.') break;
                spec[length++] = *format++;
            }
            if (*format == '*') {
                ++format;
                length += (size_t)snprintf(spec + length, 12, "%d", (i32)next_general(list));
            } else {
                while (isdigit((unsigned char)*format) && length < 32) spec[length++] = *format++;
            }
        }
        int longs = 0, shorts = 0;
        for (; *format && strchr("hlLqjzt", *format); ++format) {
            if (*format == 'h') ++shorts;
            else ++longs;
        }
        char kind = *format ? *format++ : 0;
        switch (kind) {
        case 'd': case 'i': {
            i64 value = (i64)next_general(list);
            if (!longs) value = shorts > 1 ? (i8)value : shorts ? (i16)value : (i32)value;
            memcpy(spec + length, "lld", 4);
            used += put(out, size, used, spec, (long long)value);
            break;
        }
        case 'u': case 'x': case 'X': case 'o': {
            u64 value = next_general(list);
            if (!longs) value = shorts > 1 ? (u8)value : shorts ? (u16)value : (u32)value;
            spec[length++] = 'l';
            spec[length++] = 'l';
            spec[length++] = kind;
            spec[length] = 0;
            used += put(out, size, used, spec, (unsigned long long)value);
            break;
        }
        case 'c':
            spec[length++] = 'c';
            spec[length] = 0;
            used += put(out, size, used, spec, (int)next_general(list));
            break;
        case 'p':
            used += put(out, size, used, "%#llx", (unsigned long long)next_general(list));
            break;
        case 's': {
            const char *text = (const char *)next_general(list);
            spec[length++] = 's';
            spec[length] = 0;
            used += put(out, size, used, spec, text ? text : "(null)");
            break;
        }
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A':
            spec[length++] = kind;
            spec[length] = 0;
            used += put(out, size, used, spec, next_double(list));
            break;
        case 'n':
            *(i32 *)next_general(list) = (i32)used;
            break;
        case '%':
            if (used + 1 < size) out[used] = '%';
            ++used;
            break;
        default:
            for (; start < format; ++start) {
                if (used + 1 < size) out[used] = *start;
                ++used;
            }
        }
    }
    if (size) out[used < size ? used : size - 1] = 0;
    return used;
}

size_t text_format(char *out, size_t size, const char *format, u64 list) {
    VaList copy = *(const VaList *)list;
    return format_list(out, size, format, &copy);
}

#define VARIADIC(fixed)                                                                                                \
    VaArea area = {{(fixed) * 8, 48, (u64 *)(rsp + 8), (u8 *)&area.saved}, {{rdi, rsi, rdx, rcx, r8, r9}, {x0, x1, x2, x3, x4, x5, x6, x7}}}
#define VARIADIC_FUNCTION(name)                                                                                        \
    GUEST Ret IMPORT(name)(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7)
#define RETURN(value) return (Ret) { .rax = (u64)(value) }

static size_t emit(FILE *file, const char *format, VaList *list) {
    char text[4096];
    size_t length = format_list(text, sizeof text, format, list);
    size_t kept = length < sizeof text ? length : sizeof text - 1;
    extern char IMPORT(_Stdout)[], IMPORT(_Stderr)[];
    if (!file || (char *)file == IMPORT(_Stdout) || (char *)file == IMPORT(_Stderr))
        host_log(text, kept);
    else
        fwrite(text, 1, kept, file);
    return length;
}

VARIADIC_FUNCTION(printf) {
    VARIADIC(1);
    RETURN(emit(NULL, (const char *)rdi, &area.list));
}
VARIADIC_FUNCTION(fprintf) {
    VARIADIC(2);
    RETURN(emit((FILE *)rdi, (const char *)rsi, &area.list));
}
VARIADIC_FUNCTION(sprintf) {
    VARIADIC(2);
    RETURN(format_list((char *)rdi, 1 << 20, (const char *)rsi, &area.list));
}
VARIADIC_FUNCTION(snprintf) {
    VARIADIC(3);
    RETURN(format_list((char *)rdi, rsi, (const char *)rdx, &area.list));
}
VARIADIC_FUNCTION(sprintf_s) {
    VARIADIC(3);
    RETURN(format_list((char *)rdi, rsi, (const char *)rdx, &area.list));
}
VARIADIC_FUNCTION(sscanf) {
    u64 a[24] = {rdx, rcx, r8, r9};
    memcpy(a + 4, (void *)(rsp + 8), sizeof(u64) * 20);
    RETURN(sscanf((const char *)rdi, (const char *)rsi, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9], a[10], a[11], a[12], a[13],
                  a[14], a[15], a[16], a[17], a[18], a[19], a[20], a[21], a[22], a[23]));
}
i32 IMPORT(vprintf)(const char *format, VaList *list) { return (i32)emit(NULL, format, list); }
i32 IMPORT(vsprintf)(char *out, const char *format, VaList *list) { return (i32)format_list(out, 1 << 20, format, list); }
i32 IMPORT(vsnprintf)(char *out, u64 size, const char *format, VaList *list) { return (i32)format_list(out, size, format, list); }
i32 IMPORT(puts)(const char *text) { return host_log(text, strlen(text)), host_log("\n", 1), 0; }
i32 IMPORT(putchar)(i32 letter) {
    char byte = (char)letter;
    return host_log(&byte, 1), letter;
}

char *IMPORT(strcat)(char *a, const char *b) { return strcat(a, b); }
char *IMPORT(strchr)(const char *a, i32 b) { return strchr(a, b); }
i32 IMPORT(strcmp)(const char *a, const char *b) { return strcmp(a, b); }
char *IMPORT(strcpy)(char *a, const char *b) { return strcpy(a, b); }
u64 IMPORT(strlen)(const char *a) { return strlen(a); }
char *IMPORT(strncat)(char *a, const char *b, u64 n) { return strncat(a, b, n); }
i32 IMPORT(strncmp)(const char *a, const char *b, u64 n) { return strncmp(a, b, n); }
char *IMPORT(strncpy)(char *a, const char *b, u64 n) { return strncpy(a, b, n); }
char *IMPORT(strrchr)(const char *a, i32 b) { return strrchr(a, b); }
char *IMPORT(strstr)(const char *a, const char *b) { return strstr(a, b); }
i32 IMPORT(strcasecmp)(const char *a, const char *b) { return strcasecmp(a, b); }
i32 IMPORT(strncasecmp)(const char *a, const char *b, u64 n) { return strncasecmp(a, b, n); }
u64 IMPORT(strlcpy)(char *a, const char *b, u64 n) { return strlcpy(a, b, n); }
u64 IMPORT(strlcat)(char *a, const char *b, u64 n) { return strlcat(a, b, n); }
char *IMPORT(strtok)(char *a, const char *b) { return strtok(a, b); }
char *IMPORT(strtok_r)(char *a, const char *b, char **state) { return strtok_r(a, b, state); }
i64 IMPORT(strtol)(const char *a, char **end, i32 base) { return strtol(a, end, base); }
double IMPORT(strtod)(const char *a, char **end) { return strtod(a, end); }
u64 IMPORT(_Stoul)(const char *a, char **end, i32 base) { return strtoul(a, end, base); }
u64 IMPORT(_Stoull)(const char *a, char **end, i32 base) { return strtoull(a, end, base); }
i64 IMPORT(_Stoll)(const char *a, char **end, i32 base) { return strtoll(a, end, base); }
double IMPORT(_Stod)(const char *a, char **end, i64 scale) {
    double value = strtod(a, end);
    for (; scale > 0; --scale) value *= 10;
    for (; scale < 0; ++scale) value /= 10;
    return value;
}
char *IMPORT(strerror)(i32 number) { return strerror(number); }
void IMPORT(perror)(const char *text) { say("%s: error %d", text ? text : "", *guest_error()); }
i32 IMPORT(strcpy_s)(char *a, u64 size, const char *b) {
    if (!a || !b || strlen(b) >= size) {
        if (a && size) *a = 0;
        return GUEST_EINVAL;
    }
    return strcpy(a, b), 0;
}
i32 IMPORT(strcat_s)(char *a, u64 size, const char *b) {
    if (!a || !b || strlen(a) + strlen(b) >= size) {
        if (a && size) *a = 0;
        return GUEST_EINVAL;
    }
    return strcat(a, b), 0;
}
struct lconv *IMPORT(localeconv)(void) { return localeconv(); }

static i16 letters[257], lowers[257], uppers[257];

static void fill_letters(void) {
    enum { HEX = 1, UPPER = 2, SPACE = 4, PUNCTUATION = 8, LOWER = 16, DIGIT = 32, CONTROL_SPACE = 64, CONTROL = 128, BLANK = 0x400 };
    for (int k = 0; k < 256; ++k) {
        i16 bits = 0;
        if (k < 128) {
            if (isxdigit(k) && !isdigit(k)) bits |= HEX;
            if (isdigit(k)) bits |= DIGIT | HEX;
            if (isupper(k)) bits |= UPPER;
            if (islower(k)) bits |= LOWER;
            if (ispunct(k)) bits |= PUNCTUATION;
            if (k == ' ') bits |= SPACE;
            if (k >= 9 && k <= 13) bits |= CONTROL_SPACE;
            else if (iscntrl(k)) bits |= CONTROL;
            if (k == '\t') bits |= BLANK;
        }
        letters[k + 1] = bits;
        lowers[k + 1] = (i16)(k < 128 ? tolower(k) : k);
        uppers[k + 1] = (i16)(k < 128 ? toupper(k) : k);
    }
    lowers[0] = uppers[0] = -1;
}
static const i16 *table(const i16 *which) {
    if (!lowers[0]) fill_letters();
    return which + 1;
}
const i16 *IMPORT(_Getpctype)(void) { return table(letters); }
const i16 *IMPORT(_Getptolower)(void) { return table(lowers); }
const i16 *IMPORT(_Getptoupper)(void) { return table(uppers); }

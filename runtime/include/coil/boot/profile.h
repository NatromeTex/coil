/* Profile expressions as Spring's Profiles.of takes them: "dev", "!prod",
 * "eu & (staging | prod)". '&' and '|' mix only with parentheses. In the C
 * that is also C++: the compiler checks @Profile with it, and programs run it. */
#ifndef COIL_BOOT_PROFILE_H
#define COIL_BOOT_PROFILE_H

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* Is the profile with this name active? */
typedef bool (*coil_profile_active)(const void *ctx, const char *name, size_t length);

static inline bool coil_profile_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
           c == '.' || c == '+' || c == '@' || (unsigned char)c >= 0x80;
}

/* A name that can also be part of a file's: application-<name>.toml. */
static inline bool coil_profile_name(const char *s) {
    if (!*s) return false;
    for (; *s; s++) {
        if (!coil_profile_char(*s)) return false;
    }
    return true;
}

static inline const char *coil_profile_ws(const char *s) {
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

/* 1, 0, or -1 if the expression is malformed. */
static inline int coil_profile_expr(const char **s, coil_profile_active active, const void *ctx, int depth) {
    char op = 0;
    int result = -1;
    if (depth > 32) return -1;
    for (;;) {
        bool negate = false;
        int term;
        *s = coil_profile_ws(*s);
        while (**s == '!') {
            negate = !negate;
            *s = coil_profile_ws(*s + 1);
        }
        if (**s == '(') {
            ++*s;
            term = coil_profile_expr(s, active, ctx, depth + 1);
            if (term < 0 || **s != ')') return -1;
            ++*s;
        } else {
            const char *start = *s;
            while (coil_profile_char(**s)) ++*s;
            if (*s == start) return -1;
            term = active(ctx, start, (size_t)(*s - start)) ? 1 : 0;
        }
        if (negate) term = !term;
        result = !op ? term : op == '&' ? (result && term) : (result || term);
        *s = coil_profile_ws(*s);
        if (**s != '&' && **s != '|') return result;
        if (op && op != **s) return -1;
        op = **s;
        ++*s;
    }
}

static inline int coil_profile_matches(const char *text, coil_profile_active active, const void *ctx) {
    int result = coil_profile_expr(&text, active, ctx, 0);
    return *text ? -1 : result;
}

#endif

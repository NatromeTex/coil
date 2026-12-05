#ifndef COIL_COMMON_H
#define COIL_COMMON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>

#define COIL_VERSION "0.1.0"

#if defined(__GNUC__)
#define COIL_PRINTF(fmt_idx, args_idx) __attribute__((format(printf, fmt_idx, args_idx)))
#else
#define COIL_PRINTF(fmt_idx, args_idx)
#endif

/* Allocation wrappers: abort the process on out-of-memory. */
void *xmalloc(size_t size);
void *xcalloc(size_t count, size_t size);
void *xrealloc(void *ptr, size_t size);
char *xstrdup(const char *s);

/* Non-owning view into a string. Not NUL-terminated. */
typedef struct {
    const char *ptr;
    size_t len;
} StrView;

#define SV_FMT "%.*s"
#define SV_ARG(sv) (int)(sv).len, (sv).ptr

StrView sv_from_cstr(const char *s);
bool sv_eq_cstr(StrView sv, const char *s);

/* Bump allocator. Everything is released at once by arena_free. */
typedef struct ArenaChunk ArenaChunk;
typedef struct {
    ArenaChunk *head;
} Arena;

void *arena_alloc(Arena *arena, size_t size);
char *arena_strdup(Arena *arena, const char *s);
char *arena_strndup(Arena *arena, const char *s, size_t len);
/* Copies n bytes into the arena. Returns NULL when n is 0. */
void *arena_memdup(Arena *arena, const void *p, size_t n);
void arena_free(Arena *arena);

/* Growable array. Declare with `typedef Vec(T) TVec;` and zero-initialise. */
#define Vec(T)       \
    struct {         \
        T *items;    \
        size_t len;  \
        size_t cap;  \
    }

#define vec_push(v, x)                                                          \
    do {                                                                        \
        if ((v)->len == (v)->cap) {                                             \
            (v)->cap = (v)->cap ? (v)->cap * 2 : 16;                            \
            (v)->items = xrealloc((v)->items, (v)->cap * sizeof *(v)->items);   \
        }                                                                       \
        (v)->items[(v)->len++] = (x);                                           \
    } while (0)

#define vec_free(v)            \
    do {                       \
        free((v)->items);      \
        (v)->items = NULL;     \
        (v)->len = (v)->cap = 0; \
    } while (0)

/* Growable NUL-terminated string. Zero-initialise. */
typedef struct {
    char *data;
    size_t len;
    size_t cap;
} StrBuf;

void sb_append(StrBuf *sb, const char *s);
void sb_append_n(StrBuf *sb, const char *s, size_t n);
void sb_append_sv(StrBuf *sb, StrView sv);
void sb_printf(StrBuf *sb, const char *fmt, ...) COIL_PRINTF(2, 3);
void sb_free(StrBuf *sb);

#endif

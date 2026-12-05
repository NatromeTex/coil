#include "coil/common.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static _Noreturn void out_of_memory(void) {
    fputs("coil: fatal: out of memory\n", stderr);
    exit(2);
}

void *xmalloc(size_t size) {
    void *p = malloc(size ? size : 1);
    if (!p) out_of_memory();
    return p;
}

void *xcalloc(size_t count, size_t size) {
    void *p = calloc(count ? count : 1, size ? size : 1);
    if (!p) out_of_memory();
    return p;
}

void *xrealloc(void *ptr, size_t size) {
    void *p = realloc(ptr, size ? size : 1);
    if (!p) out_of_memory();
    return p;
}

char *xstrdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = xmalloc(n);
    memcpy(p, s, n);
    return p;
}

StrView sv_from_cstr(const char *s) {
    StrView sv = {s, strlen(s)};
    return sv;
}

bool sv_eq_cstr(StrView sv, const char *s) {
    size_t n = strlen(s);
    return sv.len == n && memcmp(sv.ptr, s, n) == 0;
}

/* ---- Arena ---------------------------------------------------------------- */

#define ARENA_CHUNK_MIN ((size_t)64 * 1024)

struct ArenaChunk {
    ArenaChunk *next;
    size_t cap;
    size_t used;
    max_align_t data[];
};

static size_t align_up(size_t n) {
    size_t a = _Alignof(max_align_t);
    return (n + a - 1) & ~(a - 1);
}

void *arena_alloc(Arena *arena, size_t size) {
    size = align_up(size ? size : 1);
    ArenaChunk *c = arena->head;
    if (!c || c->cap - c->used < size) {
        size_t cap = size > ARENA_CHUNK_MIN ? size : ARENA_CHUNK_MIN;
        c = xmalloc(sizeof *c + cap);
        c->next = arena->head;
        c->cap = cap;
        c->used = 0;
        arena->head = c;
    }
    void *p = (unsigned char *)c->data + c->used;
    c->used += size;
    return p;
}

char *arena_strndup(Arena *arena, const char *s, size_t len) {
    char *p = arena_alloc(arena, len + 1);
    memcpy(p, s, len);
    p[len] = '\0';
    return p;
}

void *arena_memdup(Arena *arena, const void *p, size_t n) {
    if (n == 0) return NULL;
    void *q = arena_alloc(arena, n);
    memcpy(q, p, n);
    return q;
}

char *arena_strdup(Arena *arena, const char *s) {
    return arena_strndup(arena, s, strlen(s));
}

void arena_free(Arena *arena) {
    ArenaChunk *c = arena->head;
    while (c) {
        ArenaChunk *next = c->next;
        free(c);
        c = next;
    }
    arena->head = NULL;
}

/* ---- StrBuf --------------------------------------------------------------- */

static void sb_reserve(StrBuf *sb, size_t extra) {
    size_t need = sb->len + extra + 1;
    if (need <= sb->cap) return;
    size_t cap = sb->cap ? sb->cap : 256;
    while (cap < need) cap *= 2;
    sb->data = xrealloc(sb->data, cap);
    sb->cap = cap;
}

void sb_append_n(StrBuf *sb, const char *s, size_t n) {
    sb_reserve(sb, n);
    if (n) memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
}

void sb_append(StrBuf *sb, const char *s) { sb_append_n(sb, s, strlen(s)); }

void sb_append_sv(StrBuf *sb, StrView sv) { sb_append_n(sb, sv.ptr, sv.len); }

void sb_printf(StrBuf *sb, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    sb_reserve(sb, (size_t)n);
    va_start(ap, fmt);
    vsnprintf(sb->data + sb->len, (size_t)n + 1, fmt, ap);
    va_end(ap);
    sb->len += (size_t)n;
}

void sb_free(StrBuf *sb) {
    free(sb->data);
    sb->data = NULL;
    sb->len = sb->cap = 0;
}

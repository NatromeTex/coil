#include "coil/common.h"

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

#include "coil/source.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

int source_load(SourceFile *out, Arena *arena, const char *path) {
    errno = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return errno ? errno : EIO;

    size_t cap = 4096, len = 0;
    char *buf = xmalloc(cap);
    for (;;) {
        if (len == cap) {
            cap *= 2;
            buf = xrealloc(buf, cap);
        }
        size_t n = fread(buf + len, 1, cap - len, f);
        len += n;
        if (n == 0) break;
    }
    int err = ferror(f) ? (errno ? errno : EIO) : 0;
    fclose(f);
    if (err) {
        free(buf);
        return err;
    }

    const char *start = buf;
    if (len >= 3 && memcmp(buf, "\xEF\xBB\xBF", 3) == 0) {
        start += 3;
        len -= 3;
    }

    source_from_text(out, arena, path, start, len);
    free(buf);
    return 0;
}

void source_from_text(SourceFile *out, Arena *arena, const char *path, const char *start, size_t len) {
    char *text = arena_strndup(arena, start, len);
    size_t lines = 1;
    for (size_t i = 0; i < len; i++) {
        if (text[i] == '\n') lines++;
    }
    size_t *starts = arena_alloc(arena, lines * sizeof *starts);
    size_t k = 0;
    starts[k++] = 0;
    for (size_t i = 0; i < len; i++) {
        if (text[i] == '\n') starts[k++] = i + 1;
    }

    out->path = arena_strdup(arena, path);
    out->text = text;
    out->len = len;
    out->line_starts = starts;
    out->line_count = lines;
}

SrcLoc source_loc(const SourceFile *src, size_t offset) {
    if (offset > src->len) offset = src->len;
    /* Largest line index whose start is <= offset. */
    size_t lo = 0, hi = src->line_count;
    while (hi - lo > 1) {
        size_t mid = lo + (hi - lo) / 2;
        if (src->line_starts[mid] <= offset) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    SrcLoc loc = {(unsigned)(lo + 1), (unsigned)(offset - src->line_starts[lo] + 1)};
    return loc;
}

StrView source_line(const SourceFile *src, unsigned line) {
    StrView sv = {"", 0};
    if (line == 0 || line > src->line_count) return sv;
    size_t begin = src->line_starts[line - 1];
    size_t end = line < src->line_count ? src->line_starts[line] - 1 : src->len;
    if (end > begin && src->text[end - 1] == '\r') end--;
    sv.ptr = src->text + begin;
    sv.len = end - begin;
    return sv;
}

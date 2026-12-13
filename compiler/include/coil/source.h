#ifndef COIL_SOURCE_H
#define COIL_SOURCE_H

#include "coil/common.h"

/* A source file loaded fully into memory. A leading UTF-8 BOM is stripped. */
typedef struct {
    const char *path;         /* as given by the user */
    const char *text;         /* NUL-terminated; may contain embedded NULs */
    size_t len;               /* bytes, excluding the terminator */
    size_t *line_starts;      /* byte offset of the first byte of each line */
    size_t line_count;
} SourceFile;

/* 1-based line and byte column. */
typedef struct {
    unsigned line;
    unsigned col;
} SrcLoc;

/* Loads `path`. Storage comes from `arena`. Returns 0 or an errno value. */
int source_load(SourceFile *out, Arena *arena, const char *path);

/* A copy of `text`, shown as `path` in messages. */
void source_from_text(SourceFile *out, Arena *arena, const char *path, const char *text, size_t len);

SrcLoc source_loc(const SourceFile *src, size_t offset);

/* Text of a 1-based line, without its line terminator. */
StrView source_line(const SourceFile *src, unsigned line);

#endif

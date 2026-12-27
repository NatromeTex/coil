#include "coil/diag.h"

#include <stdarg.h>

void diag_init(Diag *diag, FILE *out) {
    diag->out = out;
    diag->errors = 0;
    diag->warnings = 0;
}

static const char *level_name(DiagLevel level) {
    switch (level) {
    case DIAG_ERROR: return "error";
    case DIAG_WARNING: return "warning";
    case DIAG_NOTE: return "note";
    }
    return "error";
}

static void count(Diag *diag, DiagLevel level) {
    if (level == DIAG_ERROR) diag->errors++;
    if (level == DIAG_WARNING) diag->warnings++;
}

void diag_at(Diag *diag, DiagLevel level, const SourceFile *src, size_t offset, size_t length,
             const char *fmt, ...) {
    FILE *out = diag->out;
    SrcLoc loc = source_loc(src, offset);

    fprintf(out, "%s:%u:%u: %s: ", src->path, loc.line, loc.col, level_name(level));
    va_list ap;
    va_start(ap, fmt);
    vfprintf(out, fmt, ap);
    va_end(ap);
    fputc('\n', out);

    /* Source excerpt with a caret under the range, clipped to the line.
     * Tabs before the column are echoed so the caret lines up. */
    StrView line = source_line(src, loc.line);
    size_t col = loc.col - 1;
    fprintf(out, "%5u | " SV_FMT "\n", loc.line, SV_ARG(line));
    fputs("      | ", out);
    for (size_t i = 0; i < col && i < line.len; i++) {
        fputc(line.ptr[i] == '\t' ? '\t' : ' ', out);
    }
    fputc('^', out);
    size_t avail = line.len > col ? line.len - col : 0;
    size_t n = length < avail ? length : avail;
    for (size_t i = 1; i < n; i++) fputc('~', out);
    fputc('\n', out);

    count(diag, level);
}

void diag_plain(Diag *diag, DiagLevel level, const char *fmt, ...) {
    print_tag(diag->out, level == DIAG_ERROR ? TAG_ERROR : level == DIAG_WARNING ? TAG_WARNING : TAG_INFO);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(diag->out, fmt, ap);
    va_end(ap);
    fputc('\n', diag->out);
    count(diag, level);
}

void diag_info(const char *fmt, ...) {
    print_tag(stdout, TAG_INFO);
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
}

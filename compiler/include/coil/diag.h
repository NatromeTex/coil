#ifndef COIL_DIAG_H
#define COIL_DIAG_H

#include <stdio.h>

#include "coil/common.h"
#include "coil/source.h"
#include "coil/tag.h"

typedef enum {
    DIAG_ERROR,
    DIAG_WARNING,
    DIAG_NOTE,
} DiagLevel;

/* Takes a message instead of `out`. src is NULL if it has no location. */
typedef void DiagSink(void *ctx, DiagLevel level, const SourceFile *src, size_t offset, size_t length,
                      const char *message);

typedef struct {
    FILE *out;
    size_t errors;
    size_t warnings;
    DiagSink *sink; /* NULL: messages are printed */
    void *sink_ctx;
    const char *warn_under; /* NULL: warnings are for every file, else for those whose path starts so */
} Diag;

void diag_init(Diag *diag, FILE *out);

/* Reports at a source range:
 *   path:line:col: error: message
 *       3 |     String s = "abc
 *         |                ^~~~
 */
void diag_at(Diag *diag, DiagLevel level, const SourceFile *src, size_t offset, size_t length,
             const char *fmt, ...) COIL_PRINTF(6, 7);

/* Reports without a location: "[ERROR] message". */
void diag_plain(Diag *diag, DiagLevel level, const char *fmt, ...) COIL_PRINTF(3, 4);

/* Prints progress to stdout: "[INFO] message". */
void diag_info(const char *fmt, ...) COIL_PRINTF(1, 2);

#endif

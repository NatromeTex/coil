#ifndef COIL_CONFIG_H
#define COIL_CONFIG_H

#include "coil/common.h"
#include "coil/diag.h"

/* A project's application.toml. Strings live in the arena; NULL when unset. */
typedef struct {
    const char *name;    /* name = "..."            (default: project directory name) */
    const char *version; /* version = "..." */
    const char *cxx_std; /* [compiler] std = "C++17" -> "c++17" (default "c++17") */
} AppConfig;

/* Loads a TOML subset: [section] headers, bare keys, and string, integer or
 * boolean values, with # comments. Unknown keys are warnings. Returns false on
 * I/O or syntax errors (reported to `diag`). */
bool config_load(const char *path, Arena *arena, Diag *diag, AppConfig *out);

#endif

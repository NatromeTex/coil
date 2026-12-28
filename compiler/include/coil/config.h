#ifndef COIL_CONFIG_H
#define COIL_CONFIG_H

#include "coil/common.h"
#include "coil/diag.h"

/* One application setting, flattened to a Spring-style property:
 * [server] port = 8080  ->  {"server.port", "8080"}. */
typedef struct {
    const char *key;
    const char *value;
} ConfigProp;

/* A project's application.toml. Strings live in the arena; NULL when unset. */
typedef struct {
    const char *name;    /* name = "..."            (default: project directory name) */
    const char *version; /* version = "..." */
    const char *cxx_std; /* [compiler] std = "C++17" -> "c++17" (default "c++17") */
    /* Application settings (every section but [compiler]), in file order.
     * Arrays add "key[i]" entries and "key" = the elements joined by ','. */
    ConfigProp *props;
    size_t prop_count;
} AppConfig;

/* An application-<name>.toml. */
typedef struct {
    const char *name;
    ConfigProp *props;
    size_t prop_count;
} ConfigProfile;

/* The profile that a file is for: "dev" for application-dev.toml. NULL if it is
 * not such a file. The caller frees it. */
char *config_profile_of(const char *file_name);

/* Loads a TOML subset: [table] and [[table]] headers (dotted names allowed), bare, dotted or
 * quoted keys, and string, integer, float, boolean or single-line array
 * values, with # comments. Unknown compiler keys are warnings. Returns false
 * on I/O or syntax errors (reported to `diag`). */
bool config_load(const char *path, Arena *arena, Diag *diag, AppConfig *out);

/* The same for text in memory, without a byte order mark. A profile's file
 * (config_profile_of) has application settings only. */
bool config_load_text(const char *path, const char *text, size_t len, Arena *arena, Diag *diag, AppConfig *out);

#endif

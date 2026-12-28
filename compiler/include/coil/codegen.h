#ifndef COIL_CODEGEN_H
#define COIL_CODEGEN_H

#include "coil/common.h"
#include "coil/config.h"
#include "coil/sema.h"

/* What the program knows about its application (for coil.boot): the
 * project's name, its version (NULL if unset) and its settings. */
typedef struct {
    const char *name;
    const char *version;
    const ConfigProp *props;
    size_t prop_count;
    const ConfigProfile *profiles; /* application-<profile>.toml */
    size_t profile_count;
} CodegenApp;

/* Emits a single C++ translation unit for a checked program. It includes
 * <coil/runtime.hpp> and defines main(). User code lives in namespace
 * ::coil_user::<package>, and every reference is fully qualified. */
void codegen_cpp(const Program *prog, const CodegenApp *app, StrBuf *out);

/* Does the program use a database? It then needs SQLite's header and object. */
bool codegen_uses_data(const Program *prog, const CodegenApp *app);

#endif

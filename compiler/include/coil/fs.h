#ifndef COIL_FS_H
#define COIL_FS_H

#include "coil/common.h"
#include "coil/diag.h"

typedef Vec(char *) PathList;

bool fs_is_dir(const char *path);

/* Joins two path segments with '/'. Caller frees. */
char *fs_join(const char *dir, const char *name);

/* Recursively appends files under `dir` whose names end in `ext` (heap-allocated
 * paths, sorted). Reports problems to `diag`; returns false if any occurred. */
bool fs_collect_files(const char *dir, const char *ext, PathList *out, Diag *diag);

void fs_free_paths(PathList *paths);

#endif

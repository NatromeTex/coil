#ifndef COIL_FS_H
#define COIL_FS_H

#include <stdint.h>

#include "coil/common.h"
#include "coil/diag.h"

typedef Vec(char *) PathList;

bool fs_is_dir(const char *path);

/* Joins two path segments with '/'. Caller frees. */
char *fs_join(const char *dir, const char *name);

/* Recursively appends files under `dir` whose names end in `ext` (heap-allocated
 * paths, sorted). Reports problems to `diag`; returns false if any occurred. */
bool fs_collect_files(const char *dir, const char *ext, PathList *out, Diag *diag);

/* The same for the files in `dir` itself. */
bool fs_list_files(const char *dir, const char *ext, PathList *out, Diag *diag);

void fs_free_paths(PathList *paths);

bool fs_is_file(const char *path);

/* A file's modification time, in units of its own, and size. */
bool fs_stamp(const char *path, int64_t *mtime, int64_t *size);

/* mkdir -p. Returns 0 or an errno value. */
int fs_mkdirs(const char *path);

/* Writes (replacing) a whole file. Returns 0 or an errno value. */
int fs_write_file(const char *path, const char *data, size_t len);

/* Renames a file, replacing `to`. Returns 0 or an errno value. */
int fs_rename(const char *from, const char *to);

/* The user's directory for coil's caches. Caller frees. NULL if unknown. */
char *fs_cache_dir(void);

/* This process's id. */
long proc_id(void);

/* Absolute, symlink-free path. Caller frees. NULL on failure. */
char *fs_realpath(const char *path);

/* Path of the running executable. Caller frees. NULL if unknown. */
char *fs_exe_path(void);

/* Directory containing the running executable. Caller frees. NULL if unknown. */
char *fs_exe_dir(void);

/* Last path component (a view into `path`). */
const char *fs_basename(const char *path);

/* Runs argv[0] (searched in PATH) with inherited stdio and waits for it.
 * Returns its exit status, 128+signal if killed, or -1 if it could not start
 * (errno is set). */
int proc_run(char *const argv[]);

/* Replaces the current process with argv[0]. Returns only on failure. */
void proc_exec(char *const argv[]);

#endif

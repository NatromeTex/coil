/* POSIX directory walking. A Windows implementation comes with the native
 * Windows build; until then the compiler builds under WSL/Linux. */
#define _XOPEN_SOURCE 700

#include "coil/fs.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define FS_MAX_DEPTH 64

bool fs_is_dir(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

char *fs_join(const char *dir, const char *name) {
    size_t dlen = strlen(dir);
    while (dlen > 1 && dir[dlen - 1] == '/') dlen--;
    size_t nlen = strlen(name);
    char *p = xmalloc(dlen + 1 + nlen + 1);
    memcpy(p, dir, dlen);
    p[dlen] = '/';
    memcpy(p + dlen + 1, name, nlen + 1);
    return p;
}

static bool has_ext(const char *name, const char *ext) {
    size_t n = strlen(name), e = strlen(ext);
    return n > e && strcmp(name + n - e, ext) == 0;
}

static bool collect(const char *dir, const char *ext, PathList *out, Diag *diag, int depth) {
    if (depth > FS_MAX_DEPTH) {
        diag_plain(diag, DIAG_ERROR, "directory nesting too deep at '%s'", dir);
        return false;
    }
    DIR *dp = opendir(dir);
    if (!dp) {
        diag_plain(diag, DIAG_ERROR, "cannot open directory '%s': %s", dir, strerror(errno));
        return false;
    }

    bool ok = true;
    struct dirent *e;
    while ((e = readdir(dp)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char *path = fs_join(dir, e->d_name);
        struct stat st;
        if (stat(path, &st) != 0) {
            diag_plain(diag, DIAG_ERROR, "cannot stat '%s': %s", path, strerror(errno));
            ok = false;
            free(path);
        } else if (S_ISDIR(st.st_mode)) {
            ok = collect(path, ext, out, diag, depth + 1) && ok;
            free(path);
        } else if (S_ISREG(st.st_mode) && has_ext(e->d_name, ext)) {
            vec_push(out, path);
        } else {
            free(path);
        }
    }
    closedir(dp);
    return ok;
}

static int cmp_paths(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

bool fs_collect_files(const char *dir, const char *ext, PathList *out, Diag *diag) {
    bool ok = collect(dir, ext, out, diag, 0);
    if (out->len > 1) qsort(out->items, out->len, sizeof *out->items, cmp_paths);
    return ok;
}

void fs_free_paths(PathList *paths) {
    for (size_t i = 0; i < paths->len; i++) free(paths->items[i]);
    vec_free(paths);
}

bool fs_is_file(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

int fs_mkdirs(const char *path) {
    char *p = xstrdup(path);
    int err = 0;
    for (char *s = p + 1;; s++) {
        if (*s == '/' || *s == '\0') {
            char saved = *s;
            *s = '\0';
            if (mkdir(p, 0777) != 0 && errno != EEXIST) {
                err = errno;
                break;
            }
            *s = saved;
            if (saved == '\0') break;
        }
    }
    free(p);
    if (!err && !fs_is_dir(path)) err = ENOTDIR;
    return err;
}

int fs_write_file(const char *path, const char *data, size_t len) {
    FILE *f = fopen(path, "wb");
    if (!f) return errno;
    size_t n = fwrite(data, 1, len, f);
    int err = n == len ? 0 : (errno ? errno : EIO);
    if (fclose(f) != 0 && !err) err = errno ? errno : EIO;
    return err;
}

char *fs_realpath(const char *path) {
    char *r = realpath(path, NULL);
    if (!r) return NULL;
    char *copy = xstrdup(r);
    free(r);
    return copy;
}

char *fs_exe_path(void) {
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) return NULL;
    buf[n] = '\0';
    return xstrdup(buf);
}

char *fs_exe_dir(void) {
    char *path = fs_exe_path();
    char *slash = path ? strrchr(path, '/') : NULL;
    if (!slash) {
        free(path);
        return NULL;
    }
    slash[slash == path ? 1 : 0] = '\0';
    return path;
}

const char *fs_basename(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

int proc_run(char *const argv[]) {
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        execvp(argv[0], argv);
        _exit(127);
    }
    int status;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    if (WIFEXITED(status)) {
        if (WEXITSTATUS(status) == 127) errno = ENOENT;
        return WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return -1;
}

void proc_exec(char *const argv[]) {
    fflush(NULL);
    execvp(argv[0], argv);
}

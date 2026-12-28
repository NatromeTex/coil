/* Files and processes. MinGW has most of POSIX's file functions; what it
 * lacks has a Windows version at the end. Paths are UTF-8 everywhere: on
 * Windows compiler/coil.manifest makes that the process's code page. */
#ifndef _WIN32
#define _XOPEN_SOURCE 700
#define _DARWIN_C_SOURCE /* st_mtimespec */
#endif

#include "coil/fs.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#define mkdir(path, mode) _mkdir(path)
#define IS_SEP(c) ((c) == '/' || (c) == '\\')
#else
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#define IS_SEP(c) ((c) == '/')
#endif

#define FS_MAX_DEPTH 64

bool fs_is_dir(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

char *fs_join(const char *dir, const char *name) {
    size_t dlen = strlen(dir);
    while (dlen > 1 && IS_SEP(dir[dlen - 1])) dlen--;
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

/* depth < 0: not the directories in it */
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
            if (depth >= 0) ok = collect(path, ext, out, diag, depth + 1) && ok;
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

bool fs_list_files(const char *dir, const char *ext, PathList *out, Diag *diag) {
    bool ok = collect(dir, ext, out, diag, -1);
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

bool fs_stamp(const char *path, int64_t *mtime, int64_t *size) {
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &a)) return false;
    *mtime = (int64_t)((uint64_t)a.ftLastWriteTime.dwHighDateTime << 32 | a.ftLastWriteTime.dwLowDateTime);
    *size = (int64_t)((uint64_t)a.nFileSizeHigh << 32 | a.nFileSizeLow);
#else
    struct stat st;
    if (stat(path, &st) != 0) return false;
#ifdef __APPLE__
    struct timespec t = st.st_mtimespec;
#else
    struct timespec t = st.st_mtim;
#endif
    *mtime = (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
    *size = (int64_t)st.st_size;
#endif
    return true;
}

int fs_mkdirs(const char *path) {
    char *p = xstrdup(path);
    int err = 0;
    for (char *s = p + 1;; s++) {
        if (IS_SEP(*s) || *s == '\0') {
            char saved = *s;
#ifdef _WIN32
            if (s[-1] == ':' && saved) continue; /* the drive, in C:/dir */
#endif
            *s = '\0';
            if (mkdir(p, 0777) != 0 && errno != EEXIST && !fs_is_dir(p)) {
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

/* $XDG_CACHE_HOME/coil, %LOCALAPPDATA%/coil or ~/.cache/coil. */
char *fs_cache_dir(void) {
    const char *dir = getenv("XDG_CACHE_HOME");
    if (dir && dir[0]) return fs_join(dir, "coil");
#ifdef _WIN32
    dir = getenv("LOCALAPPDATA");
    return dir && dir[0] ? fs_join(dir, "coil") : NULL;
#else
    dir = getenv("HOME");
    return dir && dir[0] ? fs_join(dir, ".cache/coil") : NULL;
#endif
}

const char *fs_basename(const char *path) {
    const char *base = path;
    for (const char *s = path; *s; s++) {
        if (IS_SEP(*s)) base = s + 1;
    }
    return base;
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

#ifndef _WIN32

int fs_rename(const char *from, const char *to) { return rename(from, to) == 0 ? 0 : errno; }

long proc_id(void) { return (long)getpid(); }

char *fs_realpath(const char *path) {
    char *r = realpath(path, NULL);
    if (!r) return NULL;
    char *copy = xstrdup(r);
    free(r);
    return copy;
}

char *fs_exe_path(void) {
    char buf[4096];
#ifdef __APPLE__
    uint32_t size = sizeof buf;
    return _NSGetExecutablePath(buf, &size) == 0 ? fs_realpath(buf) : NULL;
#else
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) return NULL;
    buf[n] = '\0';
    return xstrdup(buf);
#endif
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

#else /* _WIN32 */

int fs_rename(const char *from, const char *to) {
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) ? 0 : EACCES;
}

long proc_id(void) { return (long)GetCurrentProcessId(); }

static char *forward_slashes(char *path) {
    for (char *s = path; *s; s++) {
        if (*s == '\\') *s = '/';
    }
    return path;
}

char *fs_realpath(const char *path) {
    char buf[4096];
    DWORD n = GetFullPathNameA(path, sizeof buf, buf, NULL);
    if (n == 0 || n >= sizeof buf) return NULL;
    while (n > 3 && IS_SEP(buf[n - 1])) buf[--n] = '\0'; /* keep "C:\" */
    return forward_slashes(xstrdup(buf));
}

char *fs_exe_path(void) {
    char buf[4096];
    DWORD n = GetModuleFileNameA(NULL, buf, sizeof buf);
    if (n == 0 || n >= sizeof buf) return NULL;
    return forward_slashes(xstrdup(buf));
}

/* Windows programs get one string and split it themselves. This quotes an
 * argument as Microsoft's C library expects: backslashes are special only
 * before a double quote. */
static void append_quoted(StrBuf *sb, const char *arg) {
    if (arg[0] && !strpbrk(arg, " \t\n\v\"")) {
        sb_append(sb, arg);
        return;
    }
    sb_append(sb, "\"");
    size_t slashes = 0;
    for (const char *s = arg; *s; s++) {
        if (*s == '"') {
            for (size_t i = 0; i < slashes + 1; i++) sb_append(sb, "\\");
        }
        slashes = *s == '\\' ? slashes + 1 : 0;
        sb_append_n(sb, s, 1);
    }
    for (size_t i = 0; i < slashes; i++) sb_append(sb, "\\");
    sb_append(sb, "\"");
}

/* Ctrl+C goes to the program as well, which decides what to do with it. */
static BOOL WINAPI ignore_ctrl(DWORD event) {
    return event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT;
}

int proc_run(char *const argv[]) {
    fflush(NULL);
    StrBuf cmd = {0};
    /* Windows doesn't find a relative program path written with '/'. */
    char *program = xstrdup(argv[0]);
    for (char *p = program; *p; p++) {
        if (*p == '/') *p = '\\';
    }
    append_quoted(&cmd, program);
    free(program);
    for (size_t i = 1; argv[i]; i++) {
        sb_append(&cmd, " ");
        append_quoted(&cmd, argv[i]);
    }
    /* The program ends with coil, even if coil is killed. */
    HANDLE job = CreateJobObjectA(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {0};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (job) SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits);

    STARTUPINFOA si = {0};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    BOOL started = CreateProcessA(NULL, cmd.data, NULL, NULL, TRUE, CREATE_SUSPENDED, NULL, NULL, &si, &pi);
    DWORD error = GetLastError();
    sb_free(&cmd);
    if (!started) {
        if (job) CloseHandle(job);
        errno = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? ENOENT : EACCES;
        return -1;
    }
    if (job) AssignProcessToJobObject(job, pi.hProcess);
    SetConsoleCtrlHandler(ignore_ctrl, TRUE);
    ResumeThread(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    SetConsoleCtrlHandler(ignore_ctrl, FALSE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (job) CloseHandle(job);
    return (int)(code & 0x7fffffff); /* a crash's code is negative */
}

/* Windows can't replace a process: run the program and exit as it did. */
void proc_exec(char *const argv[]) {
    int code = proc_run(argv);
    if (code >= 0) exit(code);
}

#endif

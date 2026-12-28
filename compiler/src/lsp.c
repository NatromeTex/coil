/* `coil lsp`. One thread and no timers: a message is handled, and when no more
 * input waits, what it changed is analyzed and its diagnostics published.
 * Protocol messages go to stdout, everything else to stderr. */
#ifndef _WIN32
#define _XOPEN_SOURCE 700
#endif

#include "coil/lsp.h"

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <poll.h>
#include <signal.h>
#include <unistd.h>
#endif

#include "coil/ast.h"
#include "coil/common.h"
#include "coil/config.h"
#include "coil/diag.h"
#include "coil/fs.h"
#include "coil/ide.h"
#include "coil/jsontext.h"
#include "coil/lexer.h"
#include "coil/parser.h"
#include "coil/source.h"

#define MAX_MESSAGE ((size_t)64 << 20)
#define MAX_HEADER_LINE 8192
#define MAX_PER_FILE 1000 /* diagnostics */

enum {
    PARSE_ERROR = -32700,
    INVALID_REQUEST = -32600,
    METHOD_NOT_FOUND = -32601,
    NOT_INITIALIZED = -32002,
};

typedef struct {
    Arena arena;
    IdeFile *files;
    size_t count;
} FileSet;

/* A file whose diagnostics the client has, under `uri`. */
typedef struct {
    char *path, *uri;
} Published;

typedef Vec(Published) PublishedList;

typedef struct {
    char *dir, *src_dir, *test_dir, *toml;
    bool dirty;
    FileSet set; /* what `snap` was made from */
    IdeSnapshot *snap;
    PublishedList published;
} Project;

typedef struct {
    char *uri; /* as the client wrote it */
    char *path; /* NULL: not a file */
    StrBuf text;
    long version;
    bool coil; /* Coil source, and not application.toml or something else */
    bool dirty;
    bool loose_shown; /* has syntax diagnostics of its own at the client */
    Project *project;
} Doc;

/* A file's text as last read from disk. */
typedef struct {
    char *path, *text;
    size_t len;
    int64_t mtime, size;
} Cached;

typedef struct {
    int out;
    bool initialized, shutdown, exited;
    bool utf8, snippets, label_details, label_offsets;
    Vec(Doc *) docs;
    Vec(Project *) projects;
    Vec(Cached) cache;
    /* input read but not handled */
    char *in;
    size_t in_pos, in_len, in_cap;
} Server;

static void logf_(const char *fmt, ...) COIL_PRINTF(1, 2);
static void logf_(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fputs("coil lsp: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

/* ---- Output ---------------------------------------------------------------- */

static void write_all(Server *s, const char *p, size_t len) {
    while (len) {
#ifdef _WIN32
        int n = _write(s->out, p, len > (1u << 20) ? 1u << 20 : (unsigned)len);
#else
        ssize_t n = write(s->out, p, len);
        if (n < 0 && errno == EINTR) continue;
#endif
        if (n <= 0) { /* the client is gone */
            s->exited = true;
            return;
        }
        p += n;
        len -= (size_t)n;
    }
}

static void send_message(Server *s, const StrBuf *body) {
    StrBuf m = {0};
    sb_printf(&m, "Content-Length: %zu\r\n\r\n", body->len);
    sb_append_n(&m, body->data, body->len);
    write_all(s, m.data, m.len);
    sb_free(&m);
}

static void put_id(StrBuf *sb, const Jt *id) {
    if (id && id->kind == JT_STRING) jt_put_string_n(sb, id->str, id->len);
    else if (id && id->kind == JT_NUMBER) sb_append_n(sb, id->str, id->len);
    else sb_append(sb, "null");
}

static void respond(Server *s, const Jt *id, const char *result) {
    StrBuf m = {0};
    sb_append(&m, "{\"jsonrpc\":\"2.0\",\"id\":");
    put_id(&m, id);
    sb_append(&m, ",\"result\":");
    sb_append(&m, result);
    sb_append(&m, "}");
    send_message(s, &m);
    sb_free(&m);
}

static void respond_error(Server *s, const Jt *id, int code, const char *message) {
    StrBuf m = {0};
    sb_append(&m, "{\"jsonrpc\":\"2.0\",\"id\":");
    put_id(&m, id);
    sb_printf(&m, ",\"error\":{\"code\":%d,\"message\":", code);
    jt_put_string(&m, message);
    sb_append(&m, "}}");
    send_message(s, &m);
    sb_free(&m);
}

/* `items` are the diagnostics, comma-separated. version < 0: none. */
static void publish(Server *s, const char *uri, long version, const char *items) {
    StrBuf m = {0};
    sb_append(&m, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":");
    jt_put_string(&m, uri);
    if (version >= 0) sb_printf(&m, ",\"version\":%ld", version);
    sb_append(&m, ",\"diagnostics\":[");
    sb_append(&m, items);
    sb_append(&m, "]}}");
    send_message(s, &m);
    sb_free(&m);
}

/* ---- Paths and URIs -------------------------------------------------------- */

static int fold(char c) {
#ifdef _WIN32
    if (c >= 'A' && c <= 'Z') return c - 'A' + 'a';
#endif
    return (unsigned char)c;
}

/* Whether the first n bytes name the same. */
static bool path_prefix(const char *path, const char *prefix, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (!path[i] || fold(path[i]) != fold(prefix[i])) return false;
    }
    return true;
}

static bool path_eq(const char *a, const char *b) {
    size_t n = strlen(a);
    return path_prefix(b, a, n) && !b[n];
}

static bool ends_with(const char *s, const char *end) {
    size_t n = strlen(s), e = strlen(end);
    return n >= e && strcmp(s + n - e, end) == 0;
}

static int hex_digit(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* Resolves "", "." and ".." between '/'s of an absolute path, after `keep`
 * bytes that name its root. */
static void normalize(char *path, size_t keep) {
    size_t out = keep;
    const char *p = path + keep;
    while (*p) {
        while (*p == '/') p++;
        const char *start = p;
        while (*p && *p != '/') p++;
        size_t n = (size_t)(p - start);
        if (n == 0 || (n == 1 && start[0] == '.')) continue;
        if (n == 2 && start[0] == '.' && start[1] == '.') {
            while (out > keep && path[--out] != '/') {
            }
            continue;
        }
        if (out > keep) path[out++] = '/';
        memmove(path + out, start, n);
        out += n;
    }
    path[out] = '\0';
}

/* The file a file:// URI names, with '/' separators. NULL if it is no file
 * URI. Caller frees. */
static char *uri_to_path(const char *uri) {
    if (strncmp(uri, "file://", 7) != 0) return NULL;
    StrBuf d = {0};
    sb_append(&d, "");
    for (const char *p = uri + 7; *p && *p != '?' && *p != '#'; p++) {
        char c = *p;
        if (c == '%' && hex_digit(p[1]) >= 0 && hex_digit(p[2]) >= 0) {
            c = (char)(hex_digit(p[1]) * 16 + hex_digit(p[2]));
            p += 2;
            if (!c) {
                sb_free(&d);
                return NULL;
            }
        }
#ifdef _WIN32
        if (c == '\\') c = '/';
#endif
        sb_append_n(&d, &c, 1);
    }
    char *slash = strchr(d.data, '/');
    if (!slash) {
        sb_free(&d);
        return NULL;
    }
    size_t host = (size_t)(slash - d.data);
    bool local = host == 0 || (host == 9 && strncmp(d.data, "localhost", 9) == 0);
    StrBuf out = {0};
    size_t keep = 1;
#ifdef _WIN32
    if (local && slash[1] && slash[2] == ':') { /* "/d:/x" */
        char drive = slash[1] >= 'a' && slash[1] <= 'z' ? (char)(slash[1] - 'a' + 'A') : slash[1];
        sb_printf(&out, "%c:/%s", drive, slash + 3);
        keep = 3;
    } else if (!local) { /* \\server\share */
        sb_printf(&out, "//%s", d.data);
        keep = 2;
    } else {
        sb_append(&out, slash);
    }
#else
    if (!local) {
        sb_free(&d);
        return NULL;
    }
    sb_append(&out, slash);
#endif
    sb_free(&d);
    normalize(out.data, keep);
    return out.data;
}

static char *path_to_uri(const char *path) {
    StrBuf u = {0};
    sb_append(&u, "file://");
    if (path[0] == '/' && path[1] == '/') path += 2; /* a server's name is the host */
    else if (path[0] != '/') sb_append(&u, "/");
    for (const char *p = path; *p; p++) {
        unsigned char c = (unsigned char)*p;
        bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("-._~/:", c);
        if (plain) sb_append_n(&u, p, 1);
        else sb_printf(&u, "%%%02X", c);
    }
    return u.data;
}

/* The directory of `path`, or false at a root. Shortens it in place. */
static bool to_parent(char *path) {
    char *slash = strrchr(path, '/');
    if (!slash || !slash[1]) return false;
    if (slash == path || slash[-1] == ':') slash++; /* "/" and "C:/" keep it */
    *slash = '\0';
    return true;
}

/* ---- Positions ------------------------------------------------------------- */

typedef struct {
    size_t line, character;
} Pos;

/* The units of the character at s, and its bytes in *n. */
static size_t units(const Server *s, const char *text, size_t len, size_t *n) {
    *n = jt_utf8(text, len);
    if (!*n) *n = 1;
    return s->utf8 ? *n : *n == 4 ? 2 : 1;
}

/* Where the line that starts at `start` ends, before its "\n" or "\r\n". */
static size_t line_end(const char *text, size_t len, size_t start) {
    const char *nl = memchr(text + start, '\n', len - start);
    if (!nl) return len;
    size_t end = (size_t)(nl - text);
    return end > start && text[end - 1] == '\r' ? end - 1 : end;
}

/* The byte offset of a position; positions past a line or the text are at its
 * end, and one inside a character is at its start. */
static size_t offset_of(const Server *s, const char *text, size_t len, Pos pos) {
    size_t start = 0;
    for (size_t i = 0; i < pos.line; i++) {
        const char *nl = memchr(text + start, '\n', len - start);
        if (!nl) return len;
        start = (size_t)(nl - text) + 1;
    }
    size_t end = line_end(text, len, start), at = start, done = 0;
    while (at < end) {
        size_t n, u = units(s, text + at, end - at, &n);
        if (done + u > pos.character) break;
        done += u;
        at += n;
    }
    return at;
}

/* The position of `offset` in the line `line`, which starts at `start`. */
static Pos column_of(const Server *s, const char *text, size_t len, size_t line, size_t start, size_t offset) {
    size_t end = line_end(text, len, start), at = start;
    Pos pos = {line, 0};
    if (offset > end) offset = end;
    while (at < offset) {
        size_t n, u = units(s, text + at, end - at, &n);
        if (at + n > offset) break;
        pos.character += u;
        at += n;
    }
    return pos;
}

static Pos position_of(const Server *s, const char *text, size_t len, size_t offset) {
    if (offset > len) offset = len;
    size_t line = 0, start = 0;
    const char *nl;
    while ((nl = memchr(text + start, '\n', offset - start)) != NULL) {
        start = (size_t)(nl - text) + 1;
        line++;
    }
    return column_of(s, text, len, line, start, offset);
}

static void put_range_pos(StrBuf *sb, Pos a, Pos b) {
    sb_printf(sb, "{\"start\":{\"line\":%zu,\"character\":%zu},\"end\":{\"line\":%zu,\"character\":%zu}}", a.line,
              a.character, b.line, b.character);
}

static void put_range(const Server *s, StrBuf *sb, const char *text, size_t len, size_t offset, size_t length) {
    put_range_pos(sb, position_of(s, text, len, offset), position_of(s, text, len, offset + length));
}

static Pos read_pos(const Jt *v) {
    Pos p = {(size_t)jt_int(jt_get(v, "line"), 0), (size_t)jt_int(jt_get(v, "character"), 0)};
    return p;
}

/* ---- Documents and the disk ------------------------------------------------ */

static const char *doc_text(const Doc *d) { return d->text.data ? d->text.data : ""; }

static Doc *doc_by_path(Server *s, const char *path) {
    for (size_t i = 0; i < s->docs.len; i++) {
        if (s->docs.items[i]->path && path_eq(s->docs.items[i]->path, path)) return s->docs.items[i];
    }
    return NULL;
}

static Doc *find_doc(Server *s, const char *uri) {
    if (!uri) return NULL;
    char *path = uri_to_path(uri);
    Doc *found = NULL;
    if (path) {
        found = doc_by_path(s, path);
    } else {
        for (size_t i = 0; i < s->docs.len && !found; i++) {
            if (strcmp(s->docs.items[i]->uri, uri) == 0) found = s->docs.items[i];
        }
    }
    free(path);
    return found;
}

static void doc_free(Doc *d) {
    free(d->uri);
    free(d->path);
    sb_free(&d->text);
    free(d);
}

/* Drops a leading byte order mark. */
static void doc_set_text(Doc *d, const char *text, size_t len) {
    if (len >= 3 && memcmp(text, "\xEF\xBB\xBF", 3) == 0) text += 3, len -= 3;
    sb_free(&d->text);
    sb_append_n(&d->text, text, len);
}

static void cache_drop(Server *s, size_t i) {
    free(s->cache.items[i].path);
    free(s->cache.items[i].text);
    s->cache.items[i] = s->cache.items[--s->cache.len];
}

static void cache_clear(Server *s) {
    while (s->cache.len) cache_drop(s, s->cache.len - 1);
}

/* A file's text, read again when its time or size changes. NULL: unreadable. */
static const Cached *read_cached(Server *s, const char *path) {
    size_t i = 0;
    while (i < s->cache.len && strcmp(s->cache.items[i].path, path) != 0) i++;
    int64_t mtime, size;
    bool exists = fs_stamp(path, &mtime, &size) && fs_is_file(path);
    if (i < s->cache.len) {
        Cached *c = &s->cache.items[i];
        if (exists && c->mtime == mtime && c->size == size) return c;
        cache_drop(s, i);
    }
    if (!exists || size > (int64_t)MAX_MESSAGE) return NULL;
    Arena arena = {0};
    SourceFile src;
    int err = source_load(&src, &arena, path);
    if (err) {
        logf_("cannot read '%s': %s", path, strerror(err));
        arena_free(&arena);
        return NULL;
    }
    Cached c = {xstrdup(path), xmalloc(src.len + 1), src.len, mtime, size};
    memcpy(c.text, src.text, src.len + 1);
    arena_free(&arena);
    vec_push(&s->cache, c);
    return &s->cache.items[s->cache.len - 1];
}

/* ---- Projects -------------------------------------------------------------- */

static bool is_project(const char *dir) {
    char *toml = fs_join(dir, "application.toml"), *src = fs_join(dir, "src");
    bool yes = fs_is_file(toml) && fs_is_dir(src);
    free(toml);
    free(src);
    return yes;
}

/* Whether `path` is under `dir` (which may end in '/', as a root does). */
static bool path_under(const char *path, const char *dir) {
    size_t n = strlen(dir);
    return path_prefix(path, dir, n) && ((n && dir[n - 1] == '/') ? path[n] != '\0' : path[n] == '/');
}

/* application.toml, or a profile's application-dev.toml? */
static bool is_config(const char *path) {
    const char *name = fs_basename(path);
    if (path_eq(name, "application.toml")) return true;
    char *profile = config_profile_of(name);
    free(profile);
    return profile != NULL;
}

/* The directory of the project a document belongs to, or NULL. Caller frees. */
static char *project_dir_of(const Doc *d) {
    if (!d->path) return NULL;
    bool toml = is_config(d->path);
    if (!toml && !(d->coil && ends_with(d->path, ".cl"))) return NULL;
    char *dir = xstrdup(d->path);
    while (to_parent(dir)) {
        if (is_project(dir)) {
            if (toml) return dir;
            char *src = fs_join(dir, "src"), *test = fs_join(dir, "test");
            bool under = path_under(d->path, src) || path_under(d->path, test);
            free(src);
            free(test);
            if (under) return dir;
        }
        if (toml) break; /* only its own directory */
    }
    free(dir);
    return NULL;
}

static Project *get_project(Server *s, const char *dir) {
    for (size_t i = 0; i < s->projects.len; i++) {
        if (path_eq(s->projects.items[i]->dir, dir)) return s->projects.items[i];
    }
    Project *p = xcalloc(1, sizeof *p);
    p->dir = xstrdup(dir);
    p->src_dir = fs_join(dir, "src");
    p->test_dir = fs_join(dir, "test");
    p->toml = fs_join(dir, "application.toml");
    p->dirty = true;
    vec_push(&s->projects, p);
    return p;
}

static void set_free(FileSet *set) {
    arena_free(&set->arena);
    set->files = NULL;
    set->count = 0;
}

static void project_free(Project *p) {
    ide_free(p->snap);
    set_free(&p->set);
    for (size_t i = 0; i < p->published.len; i++) {
        free(p->published.items[i].path);
        free(p->published.items[i].uri);
    }
    vec_free(&p->published);
    free(p->dir);
    free(p->src_dir);
    free(p->test_dir);
    free(p->toml);
    free(p);
}

/* Finds which project a document is in now. */
static void resolve(Server *s, Doc *d) {
    char *dir = project_dir_of(d);
    Project *p = dir ? get_project(s, dir) : NULL;
    free(dir);
    if (p == d->project) return;
    if (d->project) d->project->dirty = true;
    if (p) {
        p->dirty = true;
        if (d->loose_shown) publish(s, d->uri, d->version, "");
        d->loose_shown = false;
    }
    d->project = p;
    d->dirty = true;
}

static int compare_files(const void *a, const void *b) {
    return strcmp(((const IdeFile *)a)->path, ((const IdeFile *)b)->path);
}

static void add_file(FileSet *set, size_t *n, const Project *p, const char *path, const char *text, size_t len) {
    IdeFile *f = &set->files[(*n)++];
    f->path = arena_strdup(&set->arena, path);
    f->is_test = path_under(path, p->test_dir);
    f->rel_path = f->path + strlen(f->is_test ? p->test_dir : p->src_dir) + 1;
    f->text = arena_strndup(&set->arena, text, len);
    f->len = len;
}

static bool is_source(const Project *p, const char *path) {
    return path_under(path, p->src_dir) || path_under(path, p->test_dir);
}

/* The project's .cl files, tests too: the open documents, and the rest from disk. */
static void load_files(Server *s, const Project *p, FileSet *set) {
    memset(set, 0, sizeof *set);
    PathList paths = {0};
    Diag diag;
    diag_init(&diag, stderr);
    fs_collect_files(p->src_dir, ".cl", &paths, &diag);
    if (fs_is_dir(p->test_dir)) {
        PathList tests = {0};
        fs_collect_files(p->test_dir, ".cl", &tests, &diag);
        for (size_t i = 0; i < tests.len; i++) vec_push(&paths, xstrdup(tests.items[i]));
        fs_free_paths(&tests);
    }
    set->files = arena_alloc(&set->arena, (paths.len + s->docs.len + 1) * sizeof *set->files);
    size_t n = 0;
    for (size_t i = 0; i < paths.len; i++) {
        const Doc *d = doc_by_path(s, paths.items[i]);
        if (d) {
            add_file(set, &n, p, paths.items[i], doc_text(d), d->text.len);
        } else {
            const Cached *c = read_cached(s, paths.items[i]);
            if (c) add_file(set, &n, p, paths.items[i], c->text, c->len);
        }
    }
    /* New files, not saved yet. */
    size_t on_disk = n;
    for (size_t i = 0; i < s->docs.len; i++) {
        const Doc *d = s->docs.items[i];
        if (!d->path || !ends_with(d->path, ".cl") || !is_source(p, d->path)) continue;
        size_t k = 0;
        while (k < on_disk && !path_eq(set->files[k].path, d->path)) k++;
        if (k == on_disk) add_file(set, &n, p, d->path, doc_text(d), d->text.len);
    }
    set->count = n;
    if (n > on_disk) qsort(set->files, n, sizeof *set->files, compare_files);
    /* Forget files that are gone. */
    for (size_t i = s->cache.len; i-- > 0;) {
        const char *path = s->cache.items[i].path;
        if (!is_source(p, path)) continue;
        size_t k = 0;
        while (k < paths.len && strcmp(paths.items[k], path) != 0) k++;
        if (k == paths.len) cache_drop(s, i);
    }
    fs_free_paths(&paths);
}

static size_t file_index(const FileSet *set, const char *path) {
    size_t i = 0;
    while (i < set->count && !path_eq(set->files[i].path, path)) i++;
    return i;
}

static bool same_files(const FileSet *a, const FileSet *b) {
    if (a->count != b->count) return false;
    for (size_t i = 0; i < a->count; i++) {
        const IdeFile *x = &a->files[i], *y = &b->files[i];
        if (strcmp(x->path, y->path) != 0 || x->len != y->len || memcmp(x->text, y->text, x->len) != 0) return false;
    }
    return true;
}

/* ---- Diagnostics ----------------------------------------------------------- */

/* One file's diagnostics, as they are collected. */
typedef struct {
    StrBuf items;
    size_t count;
} Bucket;

typedef struct {
    const Server *server;
    const FileSet *set; /* NULL for a loose document */
    Bucket *buckets; /* one per file, then application.toml's, and the profiles' files' */
    const PathList *profiles; /* those files; or NULL */
    const char *toml, *toml_text; /* application.toml, or the loose document */
    size_t toml_len;
} Collect;

static void add_diagnostic(Bucket *b, const StrBuf *range, DiagLevel level, const char *message) {
    if (b->count++ >= MAX_PER_FILE) return;
    int severity = level == DIAG_ERROR ? 1 : level == DIAG_WARNING ? 2 : 3;
    if (b->items.len) sb_append(&b->items, ",");
    sb_printf(&b->items, "{\"range\":%s,\"severity\":%d,\"source\":\"coil\",\"message\":", range->data, severity);
    jt_put_string(&b->items, message);
    sb_append(&b->items, "}");
}

static void collect(void *ctx, DiagLevel level, const SourceFile *src, size_t offset, size_t length,
                    const char *message) {
    Collect *c = ctx;
    size_t others = c->set ? c->set->count : 0, at = others;
    if (src && c->set) {
        at = 0;
        while (at < c->set->count && strcmp(c->set->files[at].path, src->path) != 0) at++;
    }
    StrBuf range = {0};
    for (size_t i = 0; src && at == others && c->profiles && i < c->profiles->len; i++) {
        if (strcmp(c->profiles->items[i], src->path) == 0) at = others + 1 + i;
    }
    if (src && (at != others || strcmp(src->path, c->toml) == 0)) {
        SrcLoc a = source_loc(src, offset);
        SrcLoc b = source_loc(src, length > src->len ? src->len : offset + length);
        size_t a_start = src->line_starts[a.line - 1], b_start = src->line_starts[b.line - 1];
        put_range_pos(&range,
                      column_of(c->server, src->text, src->len, a.line - 1, a_start, a_start + a.col - 1),
                      column_of(c->server, src->text, src->len, b.line - 1, b_start, b_start + b.col - 1));
    } else {
        /* No place: the first line of application.toml. */
        at = others;
        size_t end = c->toml_len ? line_end(c->toml_text, c->toml_len, 0) : 0;
        put_range_pos(&range, position_of(c->server, c->toml_text, c->toml_len, 0),
                      position_of(c->server, c->toml_text, c->toml_len, end));
    }
    add_diagnostic(&c->buckets[at], &range, level, message);
    sb_free(&range);
}

/* Publishes a project's buckets, and empties those that no longer have any. */
static void publish_project(Server *s, Project *p, const FileSet *set, const PathList *profiles, const Bucket *buckets) {
    PublishedList old = p->published, now = {0};
    for (size_t i = 0; set && i <= set->count + profiles->len; i++) {
        if (!buckets[i].count) continue;
        const char *path = i < set->count    ? set->files[i].path
                           : i == set->count ? p->toml
                                             : profiles->items[i - set->count - 1];
        const Doc *d = doc_by_path(s, path);
        size_t k = 0;
        while (k < old.len && !(old.items[k].path && path_eq(old.items[k].path, path))) k++;
        char *uri = d ? xstrdup(d->uri) : k < old.len ? xstrdup(old.items[k].uri) : path_to_uri(path);
        if (k < old.len) {
            if (strcmp(old.items[k].uri, uri) != 0) publish(s, old.items[k].uri, -1, "");
            free(old.items[k].path);
            old.items[k].path = NULL; /* still has some */
        }
        publish(s, uri, d ? d->version : -1, buckets[i].items.data);
        Published entry = {xstrdup(path), uri};
        vec_push(&now, entry);
    }
    for (size_t k = 0; k < old.len; k++) {
        if (old.items[k].path) {
            const Doc *d = doc_by_path(s, old.items[k].path);
            if (d && strcmp(d->uri, old.items[k].uri) != 0) publish(s, old.items[k].uri, -1, "");
            publish(s, d ? d->uri : old.items[k].uri, d ? d->version : -1, "");
            free(old.items[k].path);
        }
        free(old.items[k].uri);
    }
    vec_free(&old);
    p->published = now;
}

/* Checks the project with these files, which it takes over. */
static void analyze(Server *s, Project *p, FileSet *set) {
    const Doc *toml_doc = doc_by_path(s, p->toml);
    const Cached *cached = toml_doc ? NULL : read_cached(s, p->toml);
    const char *toml_text = toml_doc ? doc_text(toml_doc) : cached ? cached->text : "";
    size_t toml_len = toml_doc ? toml_doc->text.len : cached ? cached->len : 0;

    /* The profiles' files, also new ones that are not saved yet. */
    PathList all = {0}, profiles = {0};
    Diag quiet;
    diag_init(&quiet, stderr);
    fs_list_files(p->dir, ".toml", &all, &quiet);
    for (size_t i = 0; i < s->docs.len; i++) {
        const Doc *d = s->docs.items[i];
        bool known = d->project != p || !d->path || d->coil;
        for (size_t k = 0; k < all.len && !known; k++) known = path_eq(all.items[k], d->path);
        if (!known) vec_push(&all, xstrdup(d->path));
    }
    for (size_t i = 0; i < all.len; i++) {
        char *profile = config_profile_of(fs_basename(all.items[i]));
        if (profile) vec_push(&profiles, xstrdup(all.items[i]));
        free(profile);
    }
    fs_free_paths(&all);

    size_t bucket_count = set->count + 1 + profiles.len;
    Bucket *buckets = xcalloc(bucket_count, sizeof *buckets);
    Collect c = {s, set, buckets, &profiles, p->toml, toml_text, toml_len};
    Diag diag;
    diag_init(&diag, stderr);
    diag.sink = collect;
    diag.sink_ctx = &c;

    Arena arena = {0};
    AppConfig config;
    config_load_text(p->toml, toml_text, toml_len, &arena, &diag, &config);
    for (size_t i = 0; i < profiles.len; i++) {
        const Doc *d = doc_by_path(s, profiles.items[i]);
        const Cached *on_disk = d ? NULL : read_cached(s, profiles.items[i]);
        if (d) config_load_text(profiles.items[i], doc_text(d), d->text.len, &arena, &diag, &config);
        else if (on_disk) config_load_text(profiles.items[i], on_disk->text, on_disk->len, &arena, &diag, &config);
    }
    arena_free(&arena);
    ide_free(p->snap);
    p->snap = ide_analyze(set->files, set->count, &diag);

    publish_project(s, p, set, &profiles, buckets);
    for (size_t i = 0; i < bucket_count; i++) sb_free(&buckets[i].items);
    fs_free_paths(&profiles);
    free(buckets);
    set_free(&p->set);
    p->set = *set;
    memset(set, 0, sizeof *set);
    p->dirty = false;
}

/* Brings the project's snapshot up to date, also with the disk. */
static void refresh(Server *s, Project *p) {
    FileSet set;
    load_files(s, p, &set);
    if (p->snap && !p->dirty && same_files(&set, &p->set)) {
        set_free(&set);
        return;
    }
    analyze(s, p, &set);
}

/* A document outside any project: its syntax only. */
static void analyze_loose(Server *s, Doc *d) {
    Bucket bucket = {0};
    Collect c = {s, NULL, &bucket, NULL, d->uri, doc_text(d), d->text.len};
    Diag diag;
    diag_init(&diag, stderr);
    diag.sink = collect;
    diag.sink_ctx = &c;

    Arena arena = {0};
    SourceFile src;
    source_from_text(&src, &arena, d->uri, doc_text(d), d->text.len);
    TokenList tokens = {0};
    CompilationUnit *unit;
    if (lex_source(&src, &diag, &tokens)) parse_unit(&src, &tokens, &arena, &diag, &unit);
    vec_free(&tokens);
    arena_free(&arena);

    publish(s, d->uri, d->version, bucket.items.data ? bucket.items.data : "");
    d->loose_shown = bucket.count > 0;
    sb_free(&bucket.items);
    d->dirty = false;
}

/* What waits until there is no more input. */
static void idle(Server *s) {
    for (size_t i = 0; i < s->docs.len; i++) resolve(s, s->docs.items[i]);
    for (size_t i = 0; i < s->projects.len;) {
        Project *p = s->projects.items[i];
        if (!p->dirty) {
            i++;
        } else if (!is_project(p->dir)) { /* no longer one; resolve() has left it */
            publish_project(s, p, NULL, NULL, NULL);
            for (size_t k = 0; k < s->docs.len; k++) {
                Doc *d = s->docs.items[k];
                if (d->project == p) d->project = NULL, d->dirty = true;
            }
            project_free(p);
            s->projects.items[i] = s->projects.items[--s->projects.len];
        } else {
            FileSet set;
            load_files(s, p, &set);
            analyze(s, p, &set);
            i++;
        }
    }
    for (size_t i = 0; i < s->docs.len; i++) {
        Doc *d = s->docs.items[i];
        if (!d->project && d->coil && d->dirty) analyze_loose(s, d);
    }
}

/* ---- Document notifications ------------------------------------------------ */

static void mark_dirty(Server *s, Doc *d) {
    d->dirty = true;
    resolve(s, d);
    if (d->project) d->project->dirty = true;
}

static void did_open(Server *s, const Jt *params) {
    const Jt *td = jt_get(params, "textDocument");
    const char *uri = jt_str(jt_get(td, "uri"));
    const Jt *text = jt_get(td, "text");
    if (!uri || !jt_str(text)) return;
    Doc *d = find_doc(s, uri);
    if (!d) {
        d = xcalloc(1, sizeof *d);
        vec_push(&s->docs, d);
    } else if (d->loose_shown && strcmp(d->uri, uri) != 0) {
        publish(s, d->uri, -1, "");
    }
    free(d->uri);
    free(d->path);
    d->uri = xstrdup(uri);
    d->path = uri_to_path(uri);
    d->version = jt_int(jt_get(td, "version"), 0);
    const char *language = jt_str(jt_get(td, "languageId"));
    d->coil = (language && strcmp(language, "coil") == 0) || (d->path && ends_with(d->path, ".cl"));
    if (d->path && is_config(d->path)) d->coil = false;
    doc_set_text(d, text->str, text->len);
    mark_dirty(s, d);
}

static void did_change(Server *s, const Jt *params) {
    const Jt *td = jt_get(params, "textDocument");
    Doc *d = find_doc(s, jt_str(jt_get(td, "uri")));
    const Jt *changes = jt_get(params, "contentChanges");
    if (!d || !changes || changes->kind != JT_ARRAY) return;
    d->version = jt_int(jt_get(td, "version"), d->version);
    for (const Jt *change = changes->first; change; change = change->next) {
        const Jt *text = jt_get(change, "text"), *range = jt_get(change, "range");
        if (!jt_str(text)) continue;
        if (!range || range->kind != JT_OBJECT) {
            doc_set_text(d, text->str, text->len);
            continue;
        }
        const char *old = doc_text(d);
        size_t from = offset_of(s, old, d->text.len, read_pos(jt_get(range, "start")));
        size_t to = offset_of(s, old, d->text.len, read_pos(jt_get(range, "end")));
        if (to < from) {
            size_t t = from;
            from = to;
            to = t;
        }
        StrBuf next = {0};
        sb_append_n(&next, old, from);
        sb_append_n(&next, text->str, text->len);
        sb_append_n(&next, old + to, d->text.len - to);
        sb_free(&d->text);
        d->text = next;
    }
    mark_dirty(s, d);
}

static void did_save(Server *s, const Jt *params) {
    Doc *d = find_doc(s, jt_str(jt_get(jt_get(params, "textDocument"), "uri")));
    if (d) mark_dirty(s, d);
}

static void did_close(Server *s, const Jt *params) {
    Doc *d = find_doc(s, jt_str(jt_get(jt_get(params, "textDocument"), "uri")));
    if (!d) return;
    resolve(s, d);
    if (d->project) d->project->dirty = true; /* the disk's text counts again */
    else if (d->coil) publish(s, d->uri, -1, "");
    for (size_t i = 0; i < s->docs.len; i++) {
        if (s->docs.items[i] == d) s->docs.items[i] = s->docs.items[--s->docs.len];
    }
    doc_free(d);
}

static void did_change_watched(Server *s) {
    cache_clear(s);
    for (size_t i = 0; i < s->projects.len; i++) s->projects.items[i]->dirty = true;
    for (size_t i = 0; i < s->docs.len; i++) s->docs.items[i]->dirty = true;
}

/* ---- Requests -------------------------------------------------------------- */

typedef struct {
    Doc *doc;
    Project *project;
    Pos pos;
} Target;

/* The document and position of a request, if the document is in a project. */
static bool target(Server *s, const Jt *params, Target *t) {
    t->doc = find_doc(s, jt_str(jt_get(jt_get(params, "textDocument"), "uri")));
    const Jt *pos = jt_get(params, "position");
    if (!t->doc || !t->doc->coil || !pos) return false;
    resolve(s, t->doc);
    t->project = t->doc->project;
    t->pos = read_pos(pos);
    return t->project != NULL;
}

/* Plain text that markdown shows as it is. */
static void append_escaped(StrBuf *sb, const char *text) {
    for (const char *p = text; *p; p++) {
        if (strchr("\\`*_[]<>", *p)) sb_append(sb, "\\");
        sb_append_n(sb, p, 1);
    }
}

static void hover(Server *s, const Jt *id, const Jt *params) {
    Target t;
    if (!target(s, params, &t)) {
        respond(s, id, "null");
        return;
    }
    refresh(s, t.project);
    const FileSet *set = &t.project->set;
    size_t file = file_index(set, t.doc->path);
    IdeHover h = {0};
    if (file == set->count ||
        !ide_hover(t.project->snap, file, offset_of(s, set->files[file].text, set->files[file].len, t.pos), &h) ||
        !h.code) {
        respond(s, id, "null");
        return;
    }
    StrBuf md = {0}, out = {0};
    sb_printf(&md, "```coil\n%s\n```", h.code);
    if (h.note && h.note[0]) {
        sb_append(&md, "\n\n");
        append_escaped(&md, h.note);
    }
    sb_append(&out, "{\"contents\":{\"kind\":\"markdown\",\"value\":");
    jt_put_string(&out, md.data);
    sb_append(&out, "},\"range\":");
    put_range(s, &out, set->files[file].text, set->files[file].len, h.offset, h.length);
    sb_append(&out, "}");
    respond(s, id, out.data);
    sb_free(&md);
    sb_free(&out);
}

static void definition(Server *s, const Jt *id, const Jt *params) {
    Target t;
    if (!target(s, params, &t)) {
        respond(s, id, "null");
        return;
    }
    refresh(s, t.project);
    const FileSet *set = &t.project->set;
    size_t file = file_index(set, t.doc->path);
    IdeLocation loc = {0};
    if (file == set->count ||
        !ide_definition(t.project->snap, file, offset_of(s, set->files[file].text, set->files[file].len, t.pos), &loc) ||
        loc.file >= set->count) {
        respond(s, id, "null");
        return;
    }
    const IdeFile *f = &set->files[loc.file];
    const Doc *d = doc_by_path(s, f->path);
    char *uri = d ? NULL : path_to_uri(f->path);
    StrBuf out = {0};
    sb_append(&out, "{\"uri\":");
    jt_put_string(&out, d ? d->uri : uri);
    sb_append(&out, ",\"range\":");
    put_range(s, &out, f->text, f->len, loc.offset, loc.length);
    sb_append(&out, "}");
    respond(s, id, out.data);
    sb_free(&out);
    free(uri);
}

static int completion_kind(IdeItemKind kind) {
    switch (kind) {
    case IDE_KEYWORD: return 14;
    case IDE_VARIABLE: return 6;
    case IDE_FIELD: return 5;
    case IDE_METHOD: return 2;
    case IDE_CONSTRUCTOR: return 4;
    case IDE_CLASS: return 7;
    case IDE_INTERFACE: return 8;
    case IDE_ENUM: return 13;
    case IDE_ENUM_CONSTANT: return 20;
    case IDE_ANNOTATION: return 8;
    case IDE_PACKAGE: return 9;
    }
    return 1;
}

/* A snippet without its placeholders and escapes. */
static void plain_text(const char *snippet, StrBuf *out) {
    int depth = 0; /* of "${n:" */
    sb_append(out, "");
    for (const char *p = snippet; *p; p++) {
        if (*p == '\\' && p[1]) {
            sb_append_n(out, ++p, 1);
        } else if (*p == '$' && p[1] >= '0' && p[1] <= '9') {
            while (p[1] >= '0' && p[1] <= '9') p++;
        } else if (*p == '$' && p[1] == '{') {
            p += 2;
            while (*p >= '0' && *p <= '9') p++;
            if (*p == ':') depth++;
            else if (*p != '}') p--;
            if (!*p) break;
        } else if (*p == '}' && depth) {
            depth--;
        } else {
            sb_append_n(out, p, 1);
        }
    }
}

static void put_item(const Server *s, StrBuf *out, const IdeFile *f, const IdeCompletions *c, const IdeItem *item) {
    sb_append(out, "{\"label\":");
    jt_put_string(out, item->label);
    sb_printf(out, ",\"kind\":%d", completion_kind(item->kind));
    StrBuf detail = {0};
    if (s->label_details) {
        if (item->params || item->type) {
            sb_append(out, ",\"labelDetails\":{");
            if (item->params) {
                sb_append(out, "\"detail\":");
                jt_put_string(out, item->params);
            }
            if (item->type) {
                sb_append(out, item->params ? ",\"description\":" : "\"description\":");
                jt_put_string(out, item->type);
            }
            sb_append(out, "}");
        }
    } else {
        if (item->params) sb_append(&detail, item->params);
        if (item->type) sb_printf(&detail, "%s%s", detail.len ? " " : "", item->type);
    }
    if (item->import) { /* shown, so that it is no surprise */
        size_t n = strlen(item->import);
        while (n && (item->import[n - 1] == '\n' || item->import[n - 1] == '\r')) n--;
        size_t skip = 0;
        while (skip < n && (item->import[skip] == '\n' || item->import[skip] == '\r')) skip++;
        if (detail.len) sb_append(&detail, "  ");
        sb_append_n(&detail, item->import + skip, n - skip);
    }
    if (detail.len) {
        sb_append(out, ",\"detail\":");
        jt_put_string_n(out, detail.data, detail.len);
    }
    const char *insert = item->insert ? item->insert : item->label;
    StrBuf plain = {0};
    if (!s->snippets) {
        plain_text(insert, &plain);
        insert = plain.data;
    }
    sb_printf(out, ",\"insertTextFormat\":%d,\"textEdit\":{\"range\":", s->snippets ? 2 : 1);
    put_range(s, out, f->text, f->len, c->offset, c->length);
    sb_append(out, ",\"newText\":");
    jt_put_string(out, insert);
    sb_append(out, "}");
    if (item->import) {
        sb_append(out, ",\"additionalTextEdits\":[{\"range\":");
        put_range(s, out, f->text, f->len, c->import_offset, 0);
        sb_append(out, ",\"newText\":");
        jt_put_string(out, item->import);
        sb_append(out, "}]");
    }
    sb_printf(out, ",\"sortText\":\"%010u", item->rank);
    StrBuf label = {0};
    jt_put_string(&label, item->label);
    sb_append_n(out, label.data + 1, label.len - 1); /* the label and the quote */
    sb_append(out, ",\"filterText\":");
    sb_append_n(out, label.data, label.len);
    sb_append(out, "}");
    sb_free(&label);
    sb_free(&detail);
    sb_free(&plain);
}

static void completion(Server *s, const Jt *id, const Jt *params) {
    Target t;
    if (!target(s, params, &t)) {
        respond(s, id, "null");
        return;
    }
    FileSet set;
    load_files(s, t.project, &set);
    size_t file = file_index(&set, t.doc->path);
    if (file == set.count) {
        respond(s, id, "null");
        set_free(&set);
        return;
    }
    const IdeFile *f = &set.files[file];
    IdeCompletions *c = ide_complete(set.files, set.count, file, offset_of(s, f->text, f->len, t.pos));
    StrBuf out = {0};
    sb_append(&out, "{\"isIncomplete\":false,\"items\":[");
    for (size_t i = 0; i < c->count; i++) {
        if (i) sb_append(&out, ",");
        put_item(s, &out, f, c, &c->items[i]);
    }
    sb_append(&out, "]}");
    respond(s, id, out.data);
    sb_free(&out);
    ide_free_completions(c);
    set_free(&set);
}

/* The UTF-16 length of the first `bytes` of a label. */
static size_t utf16_length(const char *s, size_t len, size_t bytes) {
    size_t count = 0;
    for (size_t i = 0; i < bytes && i < len;) {
        size_t n = jt_utf8(s + i, len - i);
        count += n == 4 ? 2 : 1;
        i += n ? n : 1;
    }
    return count;
}

static void signature_help(Server *s, const Jt *id, const Jt *params) {
    Target t;
    if (!target(s, params, &t)) {
        respond(s, id, "null");
        return;
    }
    FileSet set;
    load_files(s, t.project, &set);
    size_t file = file_index(&set, t.doc->path);
    IdeSignatures *sig = NULL;
    if (file < set.count) {
        const IdeFile *f = &set.files[file];
        sig = ide_signatures(set.files, set.count, file, offset_of(s, f->text, f->len, t.pos));
    }
    if (!sig || !sig->count) {
        respond(s, id, "null");
    } else {
        StrBuf out = {0};
        sb_append(&out, "{\"signatures\":[");
        for (size_t i = 0; i < sig->count; i++) {
            const IdeSignature *item = &sig->items[i];
            size_t len = strlen(item->label);
            sb_append(&out, i ? ",{\"label\":" : "{\"label\":");
            jt_put_string(&out, item->label);
            sb_append(&out, ",\"parameters\":[");
            for (size_t k = 0; k < item->param_count; k++) {
                size_t start = item->params[k].start, end = item->params[k].end;
                if (end > len) end = len;
                if (start > end) start = end;
                sb_append(&out, k ? ",{\"label\":" : "{\"label\":");
                if (s->label_offsets) {
                    sb_printf(&out, "[%zu,%zu]", utf16_length(item->label, len, start),
                              utf16_length(item->label, len, end));
                } else {
                    jt_put_string_n(&out, item->label + start, end - start);
                }
                sb_append(&out, "}");
            }
            sb_append(&out, "]}");
        }
        sb_printf(&out, "],\"activeSignature\":%zu,\"activeParameter\":%zu}",
                  sig->active < sig->count ? sig->active : 0, sig->active_param);
        respond(s, id, out.data);
        sb_free(&out);
    }
    ide_free_signatures(sig);
    set_free(&set);
}

/* ---- Messages -------------------------------------------------------------- */

static void initialize(Server *s, const Jt *id, const Jt *params) {
    const Jt *caps = jt_get(params, "capabilities");
    const Jt *encodings = jt_get(jt_get(caps, "general"), "positionEncodings");
    for (const Jt *e = encodings && encodings->kind == JT_ARRAY ? encodings->first : NULL; e; e = e->next) {
        if (jt_str(e) && strcmp(jt_str(e), "utf-8") == 0) s->utf8 = true;
    }
    const Jt *text = jt_get(caps, "textDocument");
    const Jt *item = jt_get(jt_get(text, "completion"), "completionItem");
    s->snippets = jt_true(jt_get(item, "snippetSupport"));
    s->label_details = jt_true(jt_get(item, "labelDetailsSupport"));
    const Jt *info = jt_get(jt_get(text, "signatureHelp"), "signatureInformation");
    s->label_offsets = jt_true(jt_get(jt_get(info, "parameterInformation"), "labelOffsetSupport"));
    s->initialized = true;

    StrBuf out = {0};
    sb_printf(&out,
              "{\"capabilities\":{\"positionEncoding\":\"%s\","
              "\"textDocumentSync\":{\"openClose\":true,\"change\":2,\"save\":true},"
              "\"hoverProvider\":true,\"definitionProvider\":true,"
              "\"completionProvider\":{\"triggerCharacters\":[\".\",\"@\"]},"
              "\"signatureHelpProvider\":{\"triggerCharacters\":[\"(\",\",\"],\"retriggerCharacters\":[\",\"]}},"
              "\"serverInfo\":{\"name\":\"coil\",\"version\":\"" COIL_VERSION "\"}}",
              s->utf8 ? "utf-8" : "utf-16");
    respond(s, id, out.data);
    sb_free(&out);
}

static void handle(Server *s, const Jt *msg) {
    if (!msg || msg->kind != JT_OBJECT) {
        respond_error(s, NULL, msg ? INVALID_REQUEST : PARSE_ERROR, msg ? "not a request" : "not JSON");
        return;
    }
    const Jt *id = jt_get(msg, "id"), *params = jt_get(msg, "params");
    const char *method = jt_str(jt_get(msg, "method"));
    if (!method) {
        /* Without a method it may be a response; this server asks nothing. */
        if (!jt_get(msg, "result") && !jt_get(msg, "error")) respond_error(s, id, INVALID_REQUEST, "no method");
        return;
    }
    if (strcmp(method, "exit") == 0) {
        s->exited = true;
        return;
    }
    if (!id) { /* a notification */
        if (!s->initialized || s->shutdown) return;
        if (strcmp(method, "textDocument/didOpen") == 0) did_open(s, params);
        else if (strcmp(method, "textDocument/didChange") == 0) did_change(s, params);
        else if (strcmp(method, "textDocument/didSave") == 0) did_save(s, params);
        else if (strcmp(method, "textDocument/didClose") == 0) did_close(s, params);
        else if (strcmp(method, "workspace/didChangeWatchedFiles") == 0) did_change_watched(s);
        return;
    }
    if (s->shutdown) {
        respond_error(s, id, INVALID_REQUEST, "shutting down");
    } else if (strcmp(method, "initialize") == 0) {
        if (s->initialized) respond_error(s, id, INVALID_REQUEST, "initialized already");
        else initialize(s, id, params);
    } else if (!s->initialized) {
        respond_error(s, id, NOT_INITIALIZED, "not initialized");
    } else if (strcmp(method, "shutdown") == 0) {
        s->shutdown = true;
        respond(s, id, "null");
    } else if (strcmp(method, "textDocument/hover") == 0) {
        hover(s, id, params);
    } else if (strcmp(method, "textDocument/definition") == 0) {
        definition(s, id, params);
    } else if (strcmp(method, "textDocument/completion") == 0) {
        completion(s, id, params);
    } else if (strcmp(method, "textDocument/signatureHelp") == 0) {
        signature_help(s, id, params);
    } else {
        respond_error(s, id, METHOD_NOT_FOUND, "unknown method");
    }
}

/* ---- Input ----------------------------------------------------------------- */

/* Reads more. False at the end of input. */
static bool fill(Server *s) {
    if (s->in_pos) {
        memmove(s->in, s->in + s->in_pos, s->in_len - s->in_pos);
        s->in_len -= s->in_pos;
        s->in_pos = 0;
    }
    if (s->in_len == s->in_cap) {
        s->in_cap *= 2;
        s->in = xrealloc(s->in, s->in_cap);
    }
#ifdef _WIN32
    int n = _read(0, s->in + s->in_len, (unsigned)(s->in_cap - s->in_len));
#else
    ssize_t n;
    do {
        n = read(0, s->in + s->in_len, s->in_cap - s->in_len);
    } while (n < 0 && errno == EINTR);
#endif
    if (n <= 0) return false;
    s->in_len += (size_t)n;
    return true;
}

static bool input_waiting(const Server *s) {
    if (s->in_len > s->in_pos) return true;
#ifdef _WIN32
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD available = 0;
    if (GetFileType(h) != FILE_TYPE_PIPE) return false;
    /* It fails once the other end is closed: there is an end to read. */
    return !PeekNamedPipe(h, NULL, 0, NULL, &available, NULL) || available > 0;
#else
    struct pollfd p = {0, POLLIN, 0};
    return poll(&p, 1, 0) > 0;
#endif
}

/* The Content-Length of one line of a header, or -1. It may follow what is
 * left of a broken message. */
static long long content_length(const char *line, size_t len) {
    static const char name[] = "content-length:";
    size_t n = sizeof name - 1;
    for (size_t i = 0; i + n <= len; i++) {
        size_t k = 0;
        while (k < n && (line[i + k] == name[k] || (line[i + k] >= 'A' && line[i + k] <= 'Z' && line[i + k] + 32 == name[k]))) {
            k++;
        }
        if (k < n) continue;
        size_t p = i + n;
        while (p < len && (line[p] == ' ' || line[p] == '\t')) p++;
        if (p >= len || line[p] < '0' || line[p] > '9') return -1;
        long long v = 0;
        for (; p < len && line[p] >= '0' && line[p] <= '9'; p++) {
            if (v < (1LL << 50)) v = v * 10 + (line[p] - '0');
        }
        return v;
    }
    return -1;
}

/* Reads and handles the next message. False at the end of input. */
static bool next_message(Server *s) {
    long long length = -1;
    for (;;) { /* header lines, up to an empty one */
        const char *start = s->in + s->in_pos;
        const char *nl = memchr(start, '\n', s->in_len - s->in_pos);
        if (!nl) {
            if (s->in_len - s->in_pos > MAX_HEADER_LINE) s->in_pos = s->in_len - 64; /* noise */
            if (!fill(s)) return false;
            continue;
        }
        size_t n = (size_t)(nl - start);
        s->in_pos += n + 1;
        if (n && start[n - 1] == '\r') n--;
        if (n == 0) {
            if (length >= 0) break;
            continue;
        }
        long long v = content_length(start, n);
        if (v >= 0) length = v;
    }
    if ((unsigned long long)length > MAX_MESSAGE) {
        respond_error(s, NULL, INVALID_REQUEST, "message too large");
        while (length > 0) {
            if (s->in_len == s->in_pos && !fill(s)) return false;
            size_t n = s->in_len - s->in_pos;
            if ((long long)n > length) n = (size_t)length;
            s->in_pos += n;
            length -= (long long)n;
        }
        return true;
    }
    while (s->in_len - s->in_pos < (size_t)length) {
        if (!fill(s)) return false;
    }
    Arena arena = {0};
    handle(s, jt_parse(&arena, s->in + s->in_pos, (size_t)length));
    arena_free(&arena);
    s->in_pos += (size_t)length;
    /* Don't keep the room a large message needed. */
    if (s->in_cap > (1u << 20) && s->in_len - s->in_pos < 65536) {
        memmove(s->in, s->in + s->in_pos, s->in_len - s->in_pos);
        s->in_len -= s->in_pos;
        s->in_pos = 0;
        s->in_cap = 65536;
        s->in = xrealloc(s->in, s->in_cap);
    }
    return true;
}

int lsp_main(void) {
    Server s = {0};
    s.in_cap = 65536;
    s.in = xmalloc(s.in_cap);
    /* Keep stdout for the protocol: whatever else is printed goes to stderr. */
    fflush(stdout);
#ifdef _WIN32
    _setmode(0, _O_BINARY);
    s.out = _dup(1);
    if (s.out < 0 || _dup2(2, 1) != 0) s.out = 1;
    else _setmode(s.out, _O_BINARY);
#else
    signal(SIGPIPE, SIG_IGN);
    s.out = dup(1);
    if (s.out < 0 || dup2(2, 1) < 0) s.out = 1;
#endif

    while (!s.exited && next_message(&s)) {
        if (!s.exited && s.initialized && !s.shutdown && !input_waiting(&s)) idle(&s);
    }

    for (size_t i = 0; i < s.docs.len; i++) doc_free(s.docs.items[i]);
    vec_free(&s.docs);
    for (size_t i = 0; i < s.projects.len; i++) project_free(s.projects.items[i]);
    vec_free(&s.projects);
    cache_clear(&s);
    vec_free(&s.cache);
    free(s.in);
    return s.shutdown ? 0 : 1;
}

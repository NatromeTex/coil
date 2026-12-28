#include "coil/config.h"

#include <ctype.h>
#include <string.h>

#include "coil/source.h"
#include "../../runtime/include/coil/boot/profile.h"

typedef enum { VAL_STRING, VAL_INT, VAL_FLOAT, VAL_BOOL, VAL_ARRAY } ValueKind;

typedef Vec(char *) StrVec;

typedef struct {
    const char *name;
    size_t count;
} TableCount;

typedef struct {
    const SourceFile *src;
    Arena *arena;
    Diag *diag;
    AppConfig *cfg;
    bool ok;
    const char *section; /* "server", "servers[1]" */
    bool profile;        /* the file is a profile's */
    Vec(TableCount) tables; /* those of [[name]] headers */
    /* keys seen so far, "section.key", for duplicate detection */
    StrVec seen;
    Vec(ConfigProp) props;
    struct {
        bool file; /* 'logs.file' is set */
        char *name, *rotation;
        /* the first key that only matters with a file */
        const char *file_key;
        size_t file_key_off, file_key_len;
        size_t name_off, name_len;
    } logs;
} Loader;

static const StrView none = {"", 0};

static void err(Loader *l, size_t offset, size_t length, const char *msg, StrView arg) {
    diag_at(l->diag, DIAG_ERROR, l->src, offset, length, "%s" SV_FMT "%s", msg, SV_ARG(arg),
            arg.len ? "'" : "");
    l->ok = false;
}

static bool is_bare_key_char(char c) {
    return isalnum((unsigned char)c) || c == '_' || c == '-';
}

static void skip_ws(const char *s, size_t *i, size_t end) {
    while (*i < end && (s[*i] == ' ' || s[*i] == '\t')) (*i)++;
}

/* Requires only whitespace or a comment from i to end of line. */
static void expect_line_end(Loader *l, size_t i, size_t end) {
    const char *s = l->src->text;
    skip_ws(s, &i, end);
    if (i < end && s[i] != '#') err(l, i, end - i, "unexpected text after value", none);
}

static void add_prop(Loader *l, const char *key, const char *value) {
    ConfigProp p = {arena_strdup(l->arena, key), arena_strdup(l->arena, value)};
    vec_push(&l->props, p);
}

/* A quoted string at s[*i] (the quote). Basic strings ("...") take the
 * escapes \" \\ \n \t; literal strings ('...') take none. On success the
 * decoded text is in `out` and *i is past the closing quote. */
static bool scan_string(Loader *l, size_t *i, size_t end, StrBuf *out) {
    const char *s = l->src->text;
    size_t start = *i;
    char q = s[*i];
    if (*i + 2 < end && s[*i + 1] == q && s[*i + 2] == q) {
        err(l, *i, 3, "multi-line strings are not supported", none);
        return false;
    }
    size_t p = *i + 1;
    while (p < end && s[p] != q) {
        char c = s[p];
        if (q == '"' && c == '\\') {
            char e = p + 1 < end ? s[p + 1] : '\0';
            const char *rep = e == '"' ? "\"" : e == '\\' ? "\\" : e == 'n' ? "\n" : e == 't' ? "\t" : NULL;
            if (!rep) {
                err(l, p, 2, "unsupported escape in string", none);
                return false;
            }
            sb_append(out, rep);
            p += 2;
            continue;
        }
        sb_append_n(out, &c, 1);
        p++;
    }
    if (p >= end) {
        err(l, start, 1, "unterminated string", none);
        return false;
    }
    *i = p + 1;
    if (!out->data) sb_append(out, "");
    return true;
}

/* A bare scalar (integer, float or boolean) at s[*i], ending at whitespace,
 * '#', or (inside an array) ',' or ']'. */
static bool scan_bare(Loader *l, size_t *i, size_t end, bool in_array, ValueKind *kind, StrBuf *out) {
    const char *s = l->src->text;
    size_t start = *i, p = *i;
    while (p < end && s[p] != ' ' && s[p] != '\t' && s[p] != '#' && !(in_array && (s[p] == ',' || s[p] == ']'))) {
        p++;
    }
    StrView raw = {s + start, p - start};
    if (raw.len == 0) {
        err(l, start, 1, "expected a value", none);
        return false;
    }
    if (sv_eq_cstr(raw, "true") || sv_eq_cstr(raw, "false")) {
        *kind = VAL_BOOL;
        sb_append_sv(out, raw);
        *i = p;
        return true;
    }
    /* [+-] digits [. digits] [e [+-] digits], with '_' between digits. */
    size_t j = (raw.ptr[0] == '+' || raw.ptr[0] == '-') ? 1 : 0;
    bool any = false, frac = false, exp = false, valid = true;
    for (; j < raw.len && valid; j++) {
        char c = raw.ptr[j];
        if (isdigit((unsigned char)c)) {
            any = true;
        } else if (c == '_' && any && j + 1 < raw.len && isdigit((unsigned char)raw.ptr[j + 1])) {
            continue;
        } else if (c == '.' && any && !frac && !exp && j + 1 < raw.len && isdigit((unsigned char)raw.ptr[j + 1])) {
            frac = true;
        } else if ((c == 'e' || c == 'E') && any && !exp) {
            exp = true;
            if (j + 1 < raw.len && (raw.ptr[j + 1] == '+' || raw.ptr[j + 1] == '-')) j++;
            valid = j + 1 < raw.len;
        } else {
            valid = false;
        }
    }
    if (!any || !valid) {
        err(l, start, raw.len, "unsupported value '", raw);
        return false;
    }
    *kind = frac || exp ? VAL_FLOAT : VAL_INT;
    for (size_t k = 0; k < raw.len; k++) {
        if (raw.ptr[k] != '_' && raw.ptr[k] != '+') sb_append_n(out, &raw.ptr[k], 1);
    }
    *i = p;
    return true;
}

/* ---- [logs] ----
 * The same rules as the runtime's (boot/logs.hpp), which checks values from
 * the command line and the environment. Values with ${...} are left to it. */

static bool one_of(const char *value, const char *const *names) {
    for (; *names; names++) {
        if (strcmp(value, *names) == 0) return true;
    }
    return false;
}

/* "12h", "30 days", "30" (days), "forever". `v` is in lower case. */
static bool is_retention(const char *v) {
    static const char *const units[] = {"",  "h",    "hour", "hours", "d", "day",
                                        "days", "w", "week", "weeks", NULL};
    if (strcmp(v, "forever") == 0) return true;
    size_t i = 0;
    bool nonzero = false;
    for (; i < 6 && isdigit((unsigned char)v[i]); i++) nonzero = nonzero || v[i] != '0';
    while (v[i] == ' ') i++;
    return nonzero && one_of(v + i, units);
}

/* Scans a file-name pattern, collecting the letters of its dates. */
static bool scan_file_name(const char *p, const char *bare, StrBuf *letters) {
    static const char *const fields[] = {"yyyy", "yy", "MM", "dd", "HH", "mm", "ss", NULL};
    for (; *p; p++) {
        if (*p != '%') continue;
        if (*++p == '%') continue;
        if (*p != 'd') return false;
        if (p[1] != '{') {
            sb_append(letters, bare);
            continue;
        }
        p += 2;
        while (*p && *p != '}') {
            if (*p == ':' || *p == '%' || *p == '{') return false;
            if (!isalpha((unsigned char)*p)) {
                p++;
                continue;
            }
            char field[8] = {0};
            size_t n = 1;
            while (p[n] == *p) n++;
            if (n > 4) return false;
            memcpy(field, p, n);
            if (!one_of(field, fields)) return false;
            sb_append(letters, field);
            p += n;
        }
        if (!*p) return false;
    }
    return true;
}

static void check_logs(Loader *l, const char *full, size_t key_off, size_t key_len, ValueKind kind,
                       const char *value, size_t off, size_t len) {
    static const char *const rotations[] = {"never", "hourly", "daily", "weekly", "monthly", NULL};
    static const char *const booleans[] = {"true", "false", "yes", "no", "on", "off", NULL};
    const char *key = full + 5;
    bool later = kind == VAL_STRING && strstr(value, "${");
    const char *expected = NULL;
    char *lower = arena_strdup(l->arena, value);
    for (char *c = lower; *c; c++) *c = (char)tolower((unsigned char)*c);

    if (strcmp(key, "console") == 0 || strcmp(key, "file") == 0) {
        bool ok = kind == VAL_BOOL || (kind == VAL_STRING && one_of(lower, booleans));
        if (key[0] == 'f') l->logs.file = true;
        if (!ok && !later) {
            expected = key[0] == 'f' ? "must be true or false; 'file-name' names the file" : "must be true or false";
        }
    } else if (strcmp(key, "file-name") == 0) {
        l->logs.name = arena_strdup(l->arena, value);
        l->logs.name_off = off;
        l->logs.name_len = len;
        if (kind != VAL_STRING || !value[0]) expected = "must be the name of a file";
    } else if (strcmp(key, "rotation") == 0) {
        l->logs.rotation = lower;
        if (kind != VAL_STRING || (!later && !one_of(lower, rotations))) {
            expected = "must be \"never\", \"hourly\", \"daily\", \"weekly\" or \"monthly\"";
        }
    } else if (strcmp(key, "retention") == 0) {
        if ((kind != VAL_STRING && kind != VAL_INT) || (!later && !is_retention(lower))) {
            expected = "must be a duration such as \"12h\", \"30d\" or \"8w\", or \"forever\"";
        }
    } else {
        diag_at(l->diag, DIAG_WARNING, l->src, key_off, key_len, "unknown key '%s' (ignored)%s", full,
                strncmp(key, "level", 5) == 0 ? "; log levels are set under [logging.level]" : "");
        return;
    }
    if (strcmp(key, "console") != 0 && strcmp(key, "file") != 0 && !l->logs.file_key) {
        l->logs.file_key = arena_strdup(l->arena, full);
        l->logs.file_key_off = key_off;
        l->logs.file_key_len = key_len;
    }
    if (expected) {
        diag_at(l->diag, DIAG_ERROR, l->src, off, len, "'%s' %s", full, expected);
        l->ok = false;
    }
}

/* [database] ddl-auto, which the runtime (boot/database.hpp) checks too. */
static void check_ddl_auto(Loader *l, ValueKind kind, const char *value, size_t off, size_t len) {
    static const char *const modes[] = {"none", "validate", "update", NULL};
    if (kind == VAL_STRING && (strstr(value, "${") || one_of(value, modes))) return;
    diag_at(l->diag, DIAG_ERROR, l->src, off, len,
            "'database.ddl-auto' must be \"none\", \"validate\" or \"update\"");
    l->ok = false;
}

/* What depends on more than one key, once all are read. */
static void finish_logs(Loader *l) {
    const char *name = l->logs.name, *rotation = l->logs.rotation;
    if (l->logs.file_key && !l->logs.file) {
        diag_at(l->diag, DIAG_WARNING, l->src, l->logs.file_key_off, l->logs.file_key_len,
                "'%s' has no effect without 'file = true'", l->logs.file_key);
    }
    if (!l->ok || !name || (rotation && strstr(rotation, "${"))) return;
    bool hourly = rotation && strcmp(rotation, "hourly") == 0;
    bool monthly = rotation && strcmp(rotation, "monthly") == 0;
    bool never = rotation ? strcmp(rotation, "never") == 0 : strstr(name, "%d") == NULL;
    const char *bare = hourly ? "yyyy-MM-dd-HH" : monthly ? "yyyy-MM" : "yyyy-MM-dd";
    const char *need = never ? "" : hourly ? "yMdH" : monthly ? "yM" : "yMd";
    StrBuf letters = {0};
    sb_append(&letters, "");
    bool valid = scan_file_name(name, bare, &letters);
    bool enough = true;
    for (; *need; need++) enough = enough && strchr(letters.data, *need);
    sb_free(&letters);
    if (strstr(name, "${")) return;
    if (!valid) {
        diag_at(l->diag, DIAG_ERROR, l->src, l->logs.name_off, l->logs.name_len,
                "a date in 'logs.file-name' is %%d or %%d{...}, of yyyy, yy, MM, dd, HH, mm, ss and punctuation "
                "but ':'");
    } else if (!enough) {
        diag_at(l->diag, DIAG_ERROR, l->src, l->logs.name_off, l->logs.name_len,
                "%s rotation needs %%d or %%d{%s} in 'logs.file-name', so that each file gets its own name",
                rotation ? rotation : "daily", bare);
    }
    l->ok = l->ok && valid && enough;
}

/* Records key `full` with its value. Compiler keys (root name/version and
 * [compiler]) are validated; everything else is an application property. */
static void store(Loader *l, const char *full, size_t key_off, size_t key_len, ValueKind kind, const char *value,
                  const StrVec *elems, size_t value_off, size_t value_len) {
    for (size_t i = 0; i < l->seen.len; i++) {
        if (strcmp(l->seen.items[i], full) == 0) {
            diag_at(l->diag, DIAG_ERROR, l->src, key_off, key_len, "duplicate key '%s'", full);
            l->ok = false;
            return;
        }
    }
    vec_push(&l->seen, arena_strdup(l->arena, full));

    bool root = strchr(full, '.') == NULL;
    bool compiler_owned = root || strncmp(full, "compiler.", 9) == 0;
    if (l->profile && (compiler_owned || strncmp(full, "coil.profiles.", 14) == 0)) {
        diag_at(l->diag, DIAG_ERROR, l->src, key_off, key_len, "'%s' cannot be in a profile's file; it belongs in "
                "application.toml", full);
        l->ok = false;
        return;
    }
    if (!compiler_owned) {
        /* Application settings ([server], [database], ...) become properties. */
        if (strncmp(full, "logs.", 5) == 0) check_logs(l, full, key_off, key_len, kind, value, value_off, value_len);
        if (strcmp(full, "database.ddl-auto") == 0) check_ddl_auto(l, kind, value, value_off, value_len);
        if (kind != VAL_ARRAY) {
            add_prop(l, full, value);
            return;
        }
        StrBuf joined = {0}, k = {0};
        sb_append(&joined, "");
        for (size_t i = 0; i < elems->len; i++) {
            if (i) sb_append(&joined, ",");
            sb_append(&joined, elems->items[i]);
        }
        add_prop(l, full, joined.data);
        for (size_t i = 0; i < elems->len; i++) {
            k.len = 0;
            sb_printf(&k, "%s[%zu]", full, i);
            add_prop(l, k.data, elems->items[i]);
        }
        sb_free(&joined);
        sb_free(&k);
        return;
    }

    const char **slot = NULL;
    bool is_std = false;
    if (strcmp(full, "name") == 0) slot = &l->cfg->name;
    else if (strcmp(full, "version") == 0) slot = &l->cfg->version;
    else if (strcmp(full, "compiler.std") == 0) slot = &l->cfg->cxx_std, is_std = true;

    if (!slot) {
        diag_at(l->diag, DIAG_WARNING, l->src, key_off, key_len, "unknown key '%s' (ignored)", full);
        return;
    }
    if (kind != VAL_STRING) {
        diag_at(l->diag, DIAG_ERROR, l->src, value_off, value_len, "'%s' must be a string", full);
        l->ok = false;
        return;
    }
    if (is_std) {
        static const char *const allowed[] = {"c++17", "c++20", "c++23"};
        char lower[16] = {0};
        size_t n = strlen(value);
        for (size_t i = 0; i < n && i < sizeof lower - 1; i++) lower[i] = (char)tolower((unsigned char)value[i]);
        for (size_t i = 0; i < sizeof allowed / sizeof allowed[0]; i++) {
            if (n < sizeof lower && strcmp(lower, allowed[i]) == 0) {
                *slot = allowed[i];
                return;
            }
        }
        diag_at(l->diag, DIAG_ERROR, l->src, value_off, value_len,
                "unsupported C++ standard \"%s\" (expected \"C++17\", \"C++20\" or \"C++23\")", value);
        l->ok = false;
        return;
    }
    if (strcmp(full, "name") == 0) {
        bool valid = value[0] != '\0';
        for (const char *c = value; *c; c++) {
            if (!is_bare_key_char(*c) && *c != '.') valid = false;
        }
        if (!valid || value[0] == '.') {
            diag_at(l->diag, DIAG_ERROR, l->src, value_off, value_len,
                    "'name' must be non-empty and contain only letters, digits, '.', '_' or '-'");
            l->ok = false;
            return;
        }
    }
    *slot = arena_strdup(l->arena, value);
}

/* A single-line array of scalars at s[*i] ('['). */
static bool scan_array(Loader *l, size_t *i, size_t end, StrVec *elems) {
    const char *s = l->src->text;
    size_t start = *i;
    /* Find the closing bracket first, for the "unterminated" message. */
    char in_str = 0;
    int depth = 0;
    size_t close = start;
    for (; close < end; close++) {
        char c = s[close];
        if (in_str) {
            if (c == '\\' && in_str == '"') close++;
            else if (c == in_str) in_str = 0;
        } else if (c == '"' || c == '\'') {
            in_str = c;
        } else if (c == '[') {
            depth++;
        } else if (c == ']' && --depth == 0) {
            break;
        }
    }
    if (close >= end) {
        err(l, start, 1, "unterminated array (multi-line arrays are not supported)", none);
        return false;
    }
    size_t p = start + 1;
    for (;;) {
        skip_ws(s, &p, close);
        if (p >= close) break;
        StrBuf v = {0};
        bool ok;
        if (s[p] == '"' || s[p] == '\'') {
            ok = scan_string(l, &p, close, &v);
        } else if (s[p] == '[') {
            err(l, p, 1, "nested arrays are not supported", none);
            ok = false;
        } else if (s[p] == '{') {
            err(l, p, 1, "inline tables are not supported", none);
            ok = false;
        } else {
            ValueKind k;
            ok = scan_bare(l, &p, close, true, &k, &v);
        }
        if (!ok) {
            sb_free(&v);
            return false;
        }
        vec_push(elems, arena_strdup(l->arena, v.data));
        sb_free(&v);
        skip_ws(s, &p, close);
        if (p < close && s[p] == ',') {
            p++;
            continue;
        }
        if (p < close) {
            err(l, p, 1, "expected ',' or ']' in array", none);
            return false;
        }
    }
    *i = close + 1;
    return true;
}

/* Parses the value starting at s[i]; reports errors itself. */
static void parse_value(Loader *l, const char *full, size_t key_off, size_t key_len, size_t i, size_t end) {
    const char *s = l->src->text;
    if (i >= end || s[i] == '#') {
        err(l, i, 1, "expected a value", none);
        return;
    }
    size_t start = i;
    StrBuf v = {0};
    StrVec elems = {0};
    ValueKind kind = VAL_STRING;
    bool ok;
    if (s[i] == '"' || s[i] == '\'') {
        ok = scan_string(l, &i, end, &v);
    } else if (s[i] == '[') {
        kind = VAL_ARRAY;
        ok = scan_array(l, &i, end, &elems);
    } else if (s[i] == '{') {
        err(l, i, 1, "inline tables are not supported", none);
        ok = false;
    } else {
        ok = scan_bare(l, &i, end, false, &kind, &v);
    }
    if (ok) {
        size_t before = l->diag->errors;
        expect_line_end(l, i, end);
        if (l->diag->errors == before) {
            store(l, full, key_off, key_len, kind, v.data ? v.data : "", &elems, start, i - start);
        }
    }
    sb_free(&v);
    vec_free(&elems);
}

/* A key: bare words or quoted strings joined by '.', appended to `out`.
 * Returns false (reported) if there is none. */
static bool scan_key(Loader *l, size_t *i, size_t end, StrBuf *out) {
    const char *s = l->src->text;
    for (;;) {
        skip_ws(s, i, end);
        if (*i < end && (s[*i] == '"' || s[*i] == '\'')) {
            StrBuf q = {0};
            if (!scan_string(l, i, end, &q)) {
                sb_free(&q);
                return false;
            }
            sb_append(out, q.data);
            sb_free(&q);
        } else {
            size_t start = *i;
            while (*i < end && is_bare_key_char(s[*i])) (*i)++;
            if (*i == start) {
                err(l, *i, 1, "expected a key", none);
                return false;
            }
            sb_append_n(out, s + start, *i - start);
        }
        skip_ws(s, i, end);
        if (*i < end && s[*i] == '.') {
            sb_append(out, ".");
            (*i)++;
            continue;
        }
        return true;
    }
}

static void parse_line(Loader *l, size_t i, size_t end) {
    const char *s = l->src->text;
    skip_ws(s, &i, end);
    if (i >= end || s[i] == '#') return;

    if (s[i] == '[') {
        size_t open = i++;
        bool array = i < end && s[i] == '[';
        if (array) i++;
        skip_ws(s, &i, end);
        size_t name_start = i;
        while (i < end && (is_bare_key_char(s[i]) || s[i] == '.')) i++;
        size_t name_end = i;
        skip_ws(s, &i, end);
        if (name_end == name_start || i >= end || s[i] != ']' || (array && (i + 1 >= end || s[i + 1] != ']'))) {
            err(l, open, end - open, "malformed table header", none);
            return;
        }
        const char *name = arena_strndup(l->arena, s + name_start, name_end - name_start);
        l->section = name;
        if (array) {
            /* [[servers]]: servers[0], then servers[1], ... */
            size_t t = 0;
            while (t < l->tables.len && strcmp(l->tables.items[t].name, name) != 0) t++;
            if (t == l->tables.len) {
                TableCount first = {name, 0};
                vec_push(&l->tables, first);
            }
            StrBuf b = {0};
            sb_printf(&b, "%s[%zu]", name, l->tables.items[t].count++);
            l->section = arena_strdup(l->arena, b.data);
            sb_free(&b);
        }
        expect_line_end(l, i + (array ? 2 : 1), end);
        return;
    }

    size_t key_start = i;
    StrBuf full = {0};
    if (l->section) sb_printf(&full, "%s.", l->section);
    if (!scan_key(l, &i, end, &full)) {
        sb_free(&full);
        return;
    }
    size_t key_len = i - key_start;
    while (key_len && (s[key_start + key_len - 1] == ' ' || s[key_start + key_len - 1] == '\t')) key_len--;
    if (i >= end || s[i] != '=') {
        StrView key = {s + key_start, key_len};
        err(l, i < end ? i : end, 1, "expected '=' after key '", key);
        sb_free(&full);
        return;
    }
    i++;
    skip_ws(s, &i, end);
    parse_value(l, full.data, key_start, key_len, i, end);
    sb_free(&full);
}

static const char *file_name(const char *path) {
    const char *name = path;
    for (const char *p = path; *p; p++) {
        if (*p == '/' || *p == '\\') name = p + 1;
    }
    return name;
}

char *config_profile_of(const char *name) {
    size_t n = strlen(name);
    if (n < 18 || strncmp(name, "application-", 12) != 0 || strcmp(name + n - 5, ".toml") != 0) return NULL;
    char *profile = xstrdup(name + 12);
    profile[n - 17] = '\0';
    if (coil_profile_name(profile)) return profile;
    free(profile);
    return NULL;
}

static bool load(const SourceFile *src, Arena *arena, Diag *diag, AppConfig *out) {
    Loader l = {0};
    l.src = src;
    l.arena = arena;
    l.diag = diag;
    l.cfg = out;
    l.ok = true;
    char *profile = config_profile_of(file_name(src->path));
    l.profile = profile != NULL;
    free(profile);
    for (unsigned line = 1; line <= src->line_count; line++) {
        StrView text = source_line(src, line);
        size_t start = (size_t)(text.ptr - src->text);
        parse_line(&l, start, start + text.len);
    }
    if (!l.profile) finish_logs(&l); /* else application.toml has the rest */
    out->props = arena_memdup(arena, l.props.items, l.props.len * sizeof *l.props.items);
    out->prop_count = l.props.len;
    vec_free(&l.seen);
    vec_free(&l.tables);
    vec_free(&l.props);
    if (!out->cxx_std) out->cxx_std = "c++17";
    return l.ok;
}

bool config_load(const char *path, Arena *arena, Diag *diag, AppConfig *out) {
    memset(out, 0, sizeof *out);
    SourceFile *src = arena_alloc(arena, sizeof *src);
    int e = source_load(src, arena, path);
    if (e) {
        diag_plain(diag, DIAG_ERROR, "cannot read '%s': %s", path, strerror(e));
        return false;
    }
    return load(src, arena, diag, out);
}

bool config_load_text(const char *path, const char *text, size_t len, Arena *arena, Diag *diag, AppConfig *out) {
    memset(out, 0, sizeof *out);
    SourceFile *src = arena_alloc(arena, sizeof *src);
    source_from_text(src, arena, path, text, len);
    return load(src, arena, diag, out);
}

#include "coil/config.h"

#include <ctype.h>
#include <string.h>

#include "coil/source.h"

typedef enum { VAL_STRING, VAL_INT, VAL_BOOL, VAL_ARRAY } ValueKind;

typedef struct {
    const SourceFile *src;
    Arena *arena;
    Diag *diag;
    AppConfig *cfg;
    bool ok;
    StrView section;
    /* keys seen so far, "section.key", for duplicate detection */
    Vec(char *) seen;
} Loader;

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
    if (i < end && s[i] != '#') {
        StrView none = {"", 0};
        err(l, i, end - i, "unexpected text after value", none);
    }
}

static void store(Loader *l, StrView key, size_t key_off, ValueKind kind, const char *value,
                  size_t value_off, size_t value_len) {
    /* Full key for duplicate detection and lookup. */
    char full[256];
    snprintf(full, sizeof full, SV_FMT "%s" SV_FMT, SV_ARG(l->section), l->section.len ? "." : "",
             SV_ARG(key));
    for (size_t i = 0; i < l->seen.len; i++) {
        if (strcmp(l->seen.items[i], full) == 0) {
            diag_at(l->diag, DIAG_ERROR, l->src, key_off, key.len, "duplicate key '%s'", full);
            l->ok = false;
            return;
        }
    }
    vec_push(&l->seen, arena_strdup(l->arena, full));

    /* Other sections ([server], [database], ...) are application settings,
     * not the compiler's business. */
    bool compiler_owned = l->section.len == 0 || sv_eq_cstr(l->section, "compiler");
    if (!compiler_owned) return;

    const char **slot = NULL;
    bool is_std = false;
    if (strcmp(full, "name") == 0) slot = &l->cfg->name;
    else if (strcmp(full, "version") == 0) slot = &l->cfg->version;
    else if (strcmp(full, "compiler.std") == 0) slot = &l->cfg->cxx_std, is_std = true;

    if (!slot) {
        diag_at(l->diag, DIAG_WARNING, l->src, key_off, key.len, "unknown key '%s' (ignored)", full);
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
    *slot = value;
}

/* Parses the value starting at s[i]; reports errors itself. */
static void parse_value(Loader *l, StrView key, size_t key_off, size_t i, size_t end) {
    const char *s = l->src->text;
    StrView none = {"", 0};
    if (i >= end || s[i] == '#') {
        err(l, i, 1, "expected a value", none);
        return;
    }
    size_t start = i;
    char q = s[i];
    if (q == '"' || q == '\'') {
        if (i + 2 < end && s[i + 1] == q && s[i + 2] == q) {
            err(l, i, 3, "multi-line strings are not supported", none);
            return;
        }
        StrBuf buf = {0};
        i++;
        while (i < end && s[i] != q) {
            char c = s[i];
            if (q == '"' && c == '\\') {
                char e = i + 1 < end ? s[i + 1] : '\0';
                const char *rep = e == '"' ? "\"" : e == '\\' ? "\\" : e == 'n' ? "\n" : e == 't' ? "\t" : NULL;
                if (!rep) {
                    err(l, i, 2, "unsupported escape in string", none);
                    sb_free(&buf);
                    return;
                }
                sb_append(&buf, rep);
                i += 2;
                continue;
            }
            sb_append_n(&buf, &c, 1);
            i++;
        }
        if (i >= end) {
            err(l, start, 1, "unterminated string", none);
            sb_free(&buf);
            return;
        }
        i++;
        char *value = arena_strdup(l->arena, buf.data ? buf.data : "");
        sb_free(&buf);
        expect_line_end(l, i, end);
        store(l, key, key_off, VAL_STRING, value, start, i - start);
        return;
    }
    if (q == '[') {
        /* Single-line array of scalars: kept only for validation. */
        char in_str = 0;
        int depth = 0;
        for (; i < end; i++) {
            char c = s[i];
            if (in_str) {
                if (c == '\\' && in_str == '"') i++;
                else if (c == in_str) in_str = 0;
            } else if (c == '"' || c == '\'') {
                in_str = c;
            } else if (c == '[') {
                depth++;
            } else if (c == ']' && --depth == 0) {
                break;
            }
        }
        if (i >= end) {
            err(l, start, 1, "unterminated array (multi-line arrays are not supported)", none);
            return;
        }
        i++;
        expect_line_end(l, i, end);
        store(l, key, key_off, VAL_ARRAY, NULL, start, i - start);
        return;
    }
    while (i < end && s[i] != ' ' && s[i] != '\t' && s[i] != '#') i++;
    StrView raw = {s + start, i - start};
    ValueKind kind;
    if (sv_eq_cstr(raw, "true") || sv_eq_cstr(raw, "false")) {
        kind = VAL_BOOL;
    } else {
        size_t j = (raw.ptr[0] == '+' || raw.ptr[0] == '-') ? 1 : 0;
        bool digits = j < raw.len;
        for (; j < raw.len; j++) {
            if (!isdigit((unsigned char)raw.ptr[j]) && raw.ptr[j] != '_') digits = false;
        }
        if (!digits) {
            err(l, start, raw.len, "unsupported value '", raw);
            return;
        }
        kind = VAL_INT;
    }
    expect_line_end(l, i, end);
    store(l, key, key_off, kind, arena_strndup(l->arena, raw.ptr, raw.len), start, raw.len);
}

static void parse_line(Loader *l, size_t i, size_t end) {
    const char *s = l->src->text;
    StrView none = {"", 0};
    skip_ws(s, &i, end);
    if (i >= end || s[i] == '#') return;

    if (s[i] == '[') {
        size_t open = i++;
        skip_ws(s, &i, end);
        size_t name_start = i;
        while (i < end && (is_bare_key_char(s[i]) || s[i] == '.')) i++;
        size_t name_end = i;
        skip_ws(s, &i, end);
        if (name_end == name_start || i >= end || s[i] != ']') {
            err(l, open, end - open, "malformed table header", none);
            return;
        }
        l->section.ptr = s + name_start;
        l->section.len = name_end - name_start;
        expect_line_end(l, i + 1, end);
        return;
    }

    size_t key_start = i;
    while (i < end && is_bare_key_char(s[i])) i++;
    StrView key = {s + key_start, i - key_start};
    if (key.len == 0) {
        err(l, i, 1, "expected a key", none);
        return;
    }
    skip_ws(s, &i, end);
    if (i >= end || s[i] != '=') {
        err(l, i < end ? i : end, 1, "expected '=' after key '", key);
        return;
    }
    i++;
    skip_ws(s, &i, end);
    parse_value(l, key, key_start, i, end);
}

bool config_load(const char *path, Arena *arena, Diag *diag, AppConfig *out) {
    memset(out, 0, sizeof *out);
    SourceFile *src = arena_alloc(arena, sizeof *src);
    int e = source_load(src, arena, path);
    if (e) {
        diag_plain(diag, DIAG_ERROR, "cannot read '%s': %s", path, strerror(e));
        return false;
    }
    Loader l = {0};
    l.src = src;
    l.arena = arena;
    l.diag = diag;
    l.cfg = out;
    l.ok = true;
    for (unsigned line = 1; line <= src->line_count; line++) {
        StrView text = source_line(src, line);
        size_t start = (size_t)(text.ptr - src->text);
        parse_line(&l, start, start + text.len);
    }
    vec_free(&l.seen);
    if (!out->cxx_std) out->cxx_std = "c++17";
    return l.ok;
}

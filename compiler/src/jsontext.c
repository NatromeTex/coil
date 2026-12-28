#include "coil/jsontext.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_DEPTH 100
#define MAX_VALUES (1 << 20)

typedef struct {
    Arena *arena;
    const char *p, *end;
    size_t values;
} Reader;

size_t jt_utf8(const char *s, size_t len) {
    const unsigned char *p = (const unsigned char *)s;
    if (len == 0) return 0;
    if (p[0] < 0x80) return 1;
    size_t n = p[0] >= 0xC2 && p[0] <= 0xDF ? 2 : (p[0] & 0xF0) == 0xE0 ? 3 : p[0] >= 0xF0 && p[0] <= 0xF4 ? 4 : 0;
    if (n == 0 || n > len) return 0;
    for (size_t i = 1; i < n; i++) {
        if ((p[i] & 0xC0) != 0x80) return 0;
    }
    /* Overlong forms, surrogates and values past U+10FFFF. */
    if ((p[0] == 0xE0 && p[1] < 0xA0) || (p[0] == 0xED && p[1] > 0x9F) || (p[0] == 0xF0 && p[1] < 0x90) ||
        (p[0] == 0xF4 && p[1] > 0x8F)) {
        return 0;
    }
    return n;
}

static void skip_space(Reader *r) {
    while (r->p < r->end && (*r->p == ' ' || *r->p == '\t' || *r->p == '\r' || *r->p == '\n')) r->p++;
}

static int hex4(const char *p) {
    int v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return -1;
        v = v * 16 + d;
    }
    return v;
}

static size_t encode(char *out, unsigned long c) {
    if (c < 0x80) {
        out[0] = (char)c;
        return 1;
    }
    if (c < 0x800) {
        out[0] = (char)(0xC0 | c >> 6);
        out[1] = (char)(0x80 | (c & 0x3F));
        return 2;
    }
    if (c < 0x10000) {
        out[0] = (char)(0xE0 | c >> 12);
        out[1] = (char)(0x80 | (c >> 6 & 0x3F));
        out[2] = (char)(0x80 | (c & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | c >> 18);
    out[1] = (char)(0x80 | (c >> 12 & 0x3F));
    out[2] = (char)(0x80 | (c >> 6 & 0x3F));
    out[3] = (char)(0x80 | (c & 0x3F));
    return 4;
}

/* The string at r->p, which is a quote. */
static bool read_string(Reader *r, const char **out, size_t *len) {
    const char *p = ++r->p, *close = p;
    while (close < r->end && *close != '"') {
        if ((unsigned char)*close < 0x20) return false;
        if (*close == '\\') close++;
        close++;
    }
    if (close >= r->end) return false;
    /* Escapes are never shorter than what they stand for. */
    char *s = arena_alloc(r->arena, (size_t)(close - p) + 1);
    size_t n = 0;
    while (p < close) {
        if (*p != '\\') {
            s[n++] = *p++;
            continue;
        }
        char e = p[1];
        p += 2;
        if (e == '"' || e == '\\' || e == '/') {
            s[n++] = e;
        } else if (e == 'n') {
            s[n++] = '\n';
        } else if (e == 'r') {
            s[n++] = '\r';
        } else if (e == 't') {
            s[n++] = '\t';
        } else if (e == 'b') {
            s[n++] = '\b';
        } else if (e == 'f') {
            s[n++] = '\f';
        } else if (e == 'u') {
            int c = close - p >= 4 ? hex4(p) : -1;
            if (c < 0) return false;
            p += 4;
            unsigned long code = (unsigned long)c;
            if (c >= 0xD800 && c <= 0xDFFF) {
                int low = close - p >= 6 && p[0] == '\\' && p[1] == 'u' ? hex4(p + 2) : -1;
                if (c <= 0xDBFF && low >= 0xDC00 && low <= 0xDFFF) {
                    code = 0x10000 + (((unsigned long)c - 0xD800) << 10) + ((unsigned long)low - 0xDC00);
                    p += 6;
                } else {
                    code = 0xFFFD; /* half a pair */
                }
            }
            n += encode(s + n, code);
        } else {
            return false;
        }
    }
    s[n] = '\0';
    r->p = close + 1;
    *out = s;
    *len = n;
    return true;
}

static bool digits(Reader *r) {
    const char *start = r->p;
    while (r->p < r->end && *r->p >= '0' && *r->p <= '9') r->p++;
    return r->p > start;
}

static bool read_number(Reader *r, Jt *v) {
    const char *start = r->p;
    if (r->p < r->end && *r->p == '-') r->p++;
    if (!digits(r)) return false;
    if (r->p < r->end && *r->p == '.') {
        r->p++;
        if (!digits(r)) return false;
    }
    if (r->p < r->end && (*r->p == 'e' || *r->p == 'E')) {
        r->p++;
        if (r->p < r->end && (*r->p == '+' || *r->p == '-')) r->p++;
        if (!digits(r)) return false;
    }
    v->kind = JT_NUMBER;
    v->len = (size_t)(r->p - start);
    v->str = arena_strndup(r->arena, start, v->len);
    return true;
}

static bool word(Reader *r, const char *w) {
    size_t n = strlen(w);
    if ((size_t)(r->end - r->p) < n || memcmp(r->p, w, n) != 0) return false;
    r->p += n;
    return true;
}

static Jt *read_value(Reader *r, int depth) {
    skip_space(r);
    if (r->p >= r->end || depth > MAX_DEPTH || ++r->values > MAX_VALUES) return NULL;
    Jt *v = arena_alloc(r->arena, sizeof *v);
    memset(v, 0, sizeof *v);
    char c = *r->p;
    if (c == '"') {
        v->kind = JT_STRING;
        return read_string(r, &v->str, &v->len) ? v : NULL;
    }
    if (c == '{' || c == '[') {
        char close = c == '{' ? '}' : ']';
        v->kind = c == '{' ? JT_OBJECT : JT_ARRAY;
        r->p++;
        skip_space(r);
        if (r->p < r->end && *r->p == close) {
            r->p++;
            return v;
        }
        const Jt **tail = &v->first;
        for (;;) {
            const char *key = NULL;
            size_t key_len = 0;
            if (c == '{') {
                skip_space(r);
                if (r->p >= r->end || *r->p != '"' || !read_string(r, &key, &key_len)) return NULL;
                skip_space(r);
                if (r->p >= r->end || *r->p++ != ':') return NULL;
            }
            Jt *item = read_value(r, depth + 1);
            if (!item) return NULL;
            item->key = key;
            item->key_len = key_len;
            *tail = item;
            tail = &item->next;
            skip_space(r);
            if (r->p >= r->end) return NULL;
            if (*r->p == close) {
                r->p++;
                return v;
            }
            if (*r->p++ != ',') return NULL;
        }
    }
    if (word(r, "null")) return v;
    if (word(r, "true")) {
        v->kind = JT_BOOL;
        v->boolean = true;
        return v;
    }
    if (word(r, "false")) {
        v->kind = JT_BOOL;
        return v;
    }
    return read_number(r, v) ? v : NULL;
}

const Jt *jt_parse(Arena *arena, const char *text, size_t len) {
    Reader r = {arena, text, text + len, 0};
    Jt *v = read_value(&r, 0);
    skip_space(&r);
    return r.p == r.end ? v : NULL;
}

const Jt *jt_get(const Jt *object, const char *key) {
    if (!object || object->kind != JT_OBJECT) return NULL;
    size_t n = strlen(key);
    for (const Jt *v = object->first; v; v = v->next) {
        if (v->key_len == n && memcmp(v->key, key, n) == 0) return v;
    }
    return NULL;
}

const char *jt_str(const Jt *value) { return value && value->kind == JT_STRING ? value->str : NULL; }

long jt_int(const Jt *value, long fallback) {
    if (!value || value->kind != JT_NUMBER) return fallback;
    double d = strtod(value->str, NULL);
    return d >= 2147483647.0 ? 2147483647L : d > 0 ? (long)d : 0;
}

bool jt_true(const Jt *value) { return value && value->kind == JT_BOOL && value->boolean; }

void jt_put_string_n(StrBuf *sb, const char *s, size_t len) {
    sb_append(sb, "\"");
    size_t done = 0, i = 0; /* bytes up to `done` are written */
    while (i < len) {
        unsigned char c = (unsigned char)s[i];
        size_t n = jt_utf8(s + i, len - i);
        if (n && c >= 0x20 && c != '"' && c != '\\') {
            i += n;
            continue;
        }
        sb_append_n(sb, s + done, i - done);
        if (!n) sb_append(sb, "\xEF\xBF\xBD");
        else if (c == '"') sb_append(sb, "\\\"");
        else if (c == '\\') sb_append(sb, "\\\\");
        else if (c == '\n') sb_append(sb, "\\n");
        else if (c == '\r') sb_append(sb, "\\r");
        else if (c == '\t') sb_append(sb, "\\t");
        else sb_printf(sb, "\\u%04x", c);
        done = ++i;
    }
    sb_append_n(sb, s + done, len - done);
    sb_append(sb, "\"");
}

void jt_put_string(StrBuf *sb, const char *s) { jt_put_string_n(sb, s, strlen(s)); }

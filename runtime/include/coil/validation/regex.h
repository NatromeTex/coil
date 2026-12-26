/* Regular expressions for @Pattern, in java.util.regex's syntax. In the C
 * that is also C++: the compiler checks patterns with it, and programs run it.
 *
 * Matching answers only "does the whole text match?", so it needs no
 * backtracking: for each position from the end, it finds the instructions
 * from which the rest can match. The time is at most text x pattern, and the
 * stack doesn't grow with the text, whatever a request sends.
 *
 * Not supported: back references, lookbehind, possessive quantifiers, atomic
 * groups, class intersections (&&) and Unicode properties such as \p{L}. */
#ifndef COIL_VALIDATION_REGEX_H
#define COIL_VALIDATION_REGEX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    COIL_RE_CHAR,  /* a: the code point */
    COIL_RE_ANY,   /* .: all but line ends; a: 1 for all (?s) */
    COIL_RE_SET,   /* a, b: its ranges; neg */
    COIL_RE_SPLIT, /* to a or b */
    COIL_RE_JUMP,  /* to a */
    COIL_RE_BEGIN, /* ^: a: 1 for (?m) */
    COIL_RE_END,   /* $: a: 1 for (?m), 2 for \z */
    COIL_RE_WORD,  /* \b; neg: \B */
    COIL_RE_LOOK,  /* (?=...): its code is a..b, ending in MATCH; goes on at b; neg: (?!...) */
    COIL_RE_MATCH
};

#define COIL_RE_MAX_CODE 20000
#define COIL_RE_MAX_DEPTH 100

typedef struct {
    int op;
    int a, b;
    bool neg;
} coil_re_inst;

typedef struct {
    uint32_t lo, hi;
} coil_re_range;

typedef struct {
    coil_re_inst *code;
    int len, cap;
    coil_re_range *ranges;
    int range_len, range_cap;
    bool icase;
} coil_regex;

typedef struct {
    coil_regex *re;
    const char *p, *start;
    int depth;
    bool dotall, multiline;
    char *why;
    size_t why_size;
    bool failed;
} coil_re_parser;

static inline void coil_regex_free(coil_regex *re) {
    free(re->code);
    free(re->ranges);
    memset(re, 0, sizeof *re);
}

static inline void coil_re_fail(coil_re_parser *P, const char *what) {
    if (P->failed) return;
    P->failed = true;
    snprintf(P->why, P->why_size, "%s near index %d", what, (int)(P->p - P->start));
}

static inline int coil_re_emit(coil_re_parser *P, int op, int a, int b, bool neg) {
    coil_regex *re = P->re;
    if (P->failed) return 0;
    if (re->len == re->cap) {
        int cap = re->cap ? re->cap * 2 : 64;
        coil_re_inst *n = re->len >= COIL_RE_MAX_CODE
                              ? NULL
                              : (coil_re_inst *)realloc(re->code, (size_t)cap * sizeof *n);
        if (!n) {
            coil_re_fail(P, "The pattern is too large");
            return 0;
        }
        re->code = n;
        re->cap = cap;
    }
    re->code[re->len].op = op;
    re->code[re->len].a = a;
    re->code[re->len].b = b;
    re->code[re->len].neg = neg;
    return re->len++;
}

static inline void coil_re_add_range(coil_re_parser *P, uint32_t lo, uint32_t hi) {
    coil_regex *re = P->re;
    if (P->failed) return;
    if (re->range_len == re->range_cap) {
        int cap = re->range_cap ? re->range_cap * 2 : 32;
        coil_re_range *n = (coil_re_range *)realloc(re->ranges, (size_t)cap * sizeof *n);
        if (!n) {
            coil_re_fail(P, "The pattern is too large");
            return;
        }
        re->ranges = n;
        re->range_cap = cap;
    }
    re->ranges[re->range_len].lo = lo;
    re->ranges[re->range_len].hi = hi;
    re->range_len++;
}

/* The next code point of UTF-8 text; a stray byte stands for itself. */
static inline uint32_t coil_re_decode(const char **s, const char *end) {
    const unsigned char *u = (const unsigned char *)*s;
    size_t left = (size_t)(end - *s), n = u[0] < 0x80 ? 1 : u[0] >= 0xF0 ? 4 : u[0] >= 0xE0 ? 3 : u[0] >= 0xC0 ? 2 : 1;
    uint32_t c = u[0];
    if (n > 1 && n <= left) {
        size_t i;
        c = u[0] & (0xFFu >> (n + 1));
        for (i = 1; i < n; i++) {
            if ((u[i] & 0xC0) != 0x80) {
                *s += 1;
                return u[0];
            }
            c = (c << 6) | (u[i] & 0x3Fu);
        }
        *s += n;
        return c;
    }
    *s += 1;
    return c;
}

static inline uint32_t coil_re_fold(uint32_t c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* \d, \w, \s, \p{Alpha}, ... as ranges. negated: everything else. */
static inline void coil_re_class(coil_re_parser *P, const coil_re_range *r, int n, bool negated) {
    int i;
    uint32_t next = 0;
    for (i = 0; i < n; i++) {
        if (!negated) {
            coil_re_add_range(P, r[i].lo, r[i].hi);
        } else {
            if (r[i].lo > next) coil_re_add_range(P, next, r[i].lo - 1);
            next = r[i].hi + 1;
        }
    }
    if (negated) coil_re_add_range(P, next, 0x10FFFF);
}

static inline uint32_t coil_re_hex(coil_re_parser *P, int digits) {
    uint32_t v = 0;
    int i;
    for (i = 0; i < digits; i++, P->p++) {
        char c = *P->p;
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) {
            coil_re_fail(P, "Illegal hexadecimal escape sequence");
            return 0;
        }
        v = v * 16 + (uint32_t)d;
    }
    return v;
}

/* After a backslash. Returns true for a class, whose ranges it added; else
 * *c is the character. */
static inline bool coil_re_escape(coil_re_parser *P, uint32_t *c) {
    static const coil_re_range digit[] = {{'0', '9'}}, word[] = {{'0', '9'}, {'A', 'Z'}, {'_', '_'}, {'a', 'z'}},
                               space[] = {{'\t', '\r'}, {' ', ' '}}, alpha[] = {{'A', 'Z'}, {'a', 'z'}},
                               alnum[] = {{'0', '9'}, {'A', 'Z'}, {'a', 'z'}}, lower[] = {{'a', 'z'}},
                               upper[] = {{'A', 'Z'}}, punct[] = {{'!', '/'}, {':', '@'}, {'[', '`'}, {'{', '~'}},
                               ascii[] = {{0, 127}}, xdigit[] = {{'0', '9'}, {'A', 'F'}, {'a', 'f'}};
    static const struct {
        const char *name;
        const coil_re_range *r;
        int n;
    } named[] = {{"{Digit}", digit, 1}, {"{Alpha}", alpha, 2}, {"{Alnum}", alnum, 3}, {"{Lower}", lower, 1},
                 {"{Upper}", upper, 1}, {"{Punct}", punct, 4}, {"{Space}", space, 2}, {"{ASCII}", ascii, 1},
                 {"{XDigit}", xdigit, 3}};
    char e = *P->p;
    size_t i;
    *c = 0;
    if (!e) {
        coil_re_fail(P, "Unexpected end after \\");
        return false;
    }
    P->p++;
    switch (e) {
    case 'd': case 'D': coil_re_class(P, digit, 1, e == 'D'); return true;
    case 'w': case 'W': coil_re_class(P, word, 4, e == 'W'); return true;
    case 's': case 'S': coil_re_class(P, space, 2, e == 'S'); return true;
    case 'p': case 'P':
        for (i = 0; i < sizeof named / sizeof named[0]; i++) {
            size_t n = strlen(named[i].name);
            if (strncmp(P->p, named[i].name, n) != 0) continue;
            P->p += n;
            coil_re_class(P, named[i].r, named[i].n, e == 'P');
            return true;
        }
        coil_re_fail(P, "Unsupported character property (only Alpha, Digit, Alnum, Lower, Upper, Punct, Space, XDigit "
                        "and ASCII are)");
        return false;
    case 't': *c = '\t'; return false;
    case 'n': *c = '\n'; return false;
    case 'r': *c = '\r'; return false;
    case 'f': *c = '\f'; return false;
    case 'a': *c = 7; return false;
    case 'e': *c = 27; return false;
    case 'x': *c = coil_re_hex(P, 2); return false;
    case 'u': *c = coil_re_hex(P, 4); return false;
    default:
        if (e >= '0' && e <= '9') {
            coil_re_fail(P, "Back references and octal escapes are not supported");
        } else if ((e >= 'a' && e <= 'z') || (e >= 'A' && e <= 'Z')) {
            coil_re_fail(P, "Illegal or unsupported escape sequence");
        } else {
            P->p--;
            *c = coil_re_decode(&P->p, P->p + strlen(P->p));
        }
        return false;
    }
}

/* [...]: at the character after '['. Its instruction. */
static inline void coil_re_set(coil_re_parser *P) {
    int first = P->re->range_len;
    bool neg = *P->p == '^', any = false;
    if (neg) P->p++;
    while (!P->failed && (*P->p != ']' || !any)) {
        uint32_t lo, hi;
        any = true;
        if (!*P->p) {
            coil_re_fail(P, "Unclosed character class");
            return;
        }
        if (*P->p == '[' || (P->p[0] == '&' && P->p[1] == '&')) {
            coil_re_fail(P, "Nested character classes and && are not supported (write \\[ for a bracket)");
            return;
        }
        if (*P->p == '\\') {
            P->p++;
            if (coil_re_escape(P, &lo)) continue;
        } else {
            lo = coil_re_decode(&P->p, P->p + strlen(P->p));
        }
        hi = lo;
        if (P->p[0] == '-' && P->p[1] && P->p[1] != ']') {
            P->p++;
            if (*P->p == '\\') {
                P->p++;
                if (coil_re_escape(P, &hi)) {
                    coil_re_fail(P, "Illegal character range");
                    return;
                }
            } else {
                hi = coil_re_decode(&P->p, P->p + strlen(P->p));
            }
            if (hi < lo) {
                coil_re_fail(P, "Illegal character range");
                return;
            }
        }
        coil_re_add_range(P, lo, hi);
    }
    if (P->failed) return;
    P->p++;
    coil_re_emit(P, COIL_RE_SET, first, P->re->range_len, neg);
}

static inline void coil_re_alternatives(coil_re_parser *P);

/* Appends a copy of the code in [from, to), whose jumps stay inside it. */
static inline void coil_re_copy(coil_re_parser *P, int from, int to) {
    int i, shift = P->re->len - from;
    for (i = from; i < to && !P->failed; i++) {
        coil_re_inst in = P->re->code[i];
        bool jumps = in.op == COIL_RE_SPLIT || in.op == COIL_RE_JUMP || in.op == COIL_RE_LOOK;
        coil_re_emit(P, in.op, jumps ? in.a + shift : in.a, jumps && in.op != COIL_RE_JUMP ? in.b + shift : in.b, in.neg);
    }
}

/* Makes room for one instruction at `at`, moving the code after it. */
static inline void coil_re_insert(coil_re_parser *P, int at, int op) {
    int i;
    coil_regex *re = P->re;
    coil_re_emit(P, op, 0, 0, false);
    if (P->failed) return;
    for (i = re->len - 1; i > at; i--) {
        coil_re_inst in = re->code[i - 1];
        if (in.op == COIL_RE_SPLIT || in.op == COIL_RE_JUMP || in.op == COIL_RE_LOOK) {
            in.a++;
            if (in.op != COIL_RE_JUMP) in.b++;
        }
        re->code[i] = in;
    }
    re->code[at].op = op;
    re->code[at].neg = false;
}

static inline bool coil_re_number(coil_re_parser *P, int *out) {
    int n = 0;
    if (*P->p < '0' || *P->p > '9') return false;
    while (*P->p >= '0' && *P->p <= '9') {
        n = n * 10 + (*P->p++ - '0');
        if (n > COIL_RE_MAX_CODE) {
            coil_re_fail(P, "The repetition is too large");
            return false;
        }
    }
    *out = n;
    return true;
}

/* The quantifier, if any, of the code that starts at `from`. */
static inline void coil_re_quantifier(coil_re_parser *P, int from) {
    coil_regex *re = P->re;
    int min, max, to = re->len, i;
    char q = *P->p;
    if (P->failed) return;
    if (q == '*' || q == '+' || q == '?') {
        P->p++;
        min = q == '+';
        max = q == '?' ? 1 : -1;
    } else if (q == '{') {
        P->p++;
        if (!coil_re_number(P, &min)) {
            coil_re_fail(P, "Illegal repetition");
            return;
        }
        max = min;
        if (*P->p == ',') {
            P->p++;
            if (*P->p == '}') max = -1;
            else if (!coil_re_number(P, &max)) max = -2;
        }
        if (*P->p != '}' || max == -2 || (max >= 0 && max < min)) {
            coil_re_fail(P, "Illegal repetition range");
            return;
        }
        P->p++;
    } else {
        return;
    }
    if (*P->p == '?') P->p++; /* lazy: the same texts match */
    if (*P->p == '+') {
        coil_re_fail(P, "Possessive quantifiers are not supported");
        return;
    }
    if (*P->p == '*' || *P->p == '?' || *P->p == '{') {
        coil_re_fail(P, "Dangling meta character");
        return;
    }
    if (max == 0) {
        re->len = from;
        return;
    }
    for (i = 1; i < min; i++) coil_re_copy(P, from, to);
    if (max < 0) {
        if (min == 0) {
            /* L: split body, end; body; jump L */
            coil_re_insert(P, from, COIL_RE_SPLIT);
            if (P->failed) return;
            coil_re_emit(P, COIL_RE_JUMP, from, 0, false);
            if (P->failed) return;
            re->code[from].a = from + 1;
            re->code[from].b = re->len;
        } else {
            int last = re->len - (to - from); /* the last copy, again */
            coil_re_emit(P, COIL_RE_SPLIT, last, re->len + 1, false);
        }
        return;
    }
    /* max - min optional copies, each one skipping to its own end. */
    for (i = min; i < max && !P->failed; i++) {
        if (i == 0) {
            coil_re_insert(P, from, COIL_RE_SPLIT);
            if (P->failed) return;
            re->code[from].a = from + 1;
            re->code[from].b = re->len;
            from++; /* what to copy */
            to++;
        } else {
            int split = coil_re_emit(P, COIL_RE_SPLIT, re->len + 1, 0, false);
            coil_re_copy(P, from, to);
            if (P->failed) return;
            re->code[split].b = re->len;
        }
    }
}

/* (?i), (?s), (?m): at the letters. */
static inline bool coil_re_flags(coil_re_parser *P) {
    const char *s = P->p;
    while (*s == 'i' || *s == 's' || *s == 'm' || *s == 'u') s++;
    if (*s != ')' || s == P->p) return false;
    for (; P->p < s; P->p++) {
        if (*P->p == 'i') {
            if (P->re->len) {
                coil_re_fail(P, "(?i) is only supported at the start of the pattern");
                return true;
            }
            P->re->icase = true;
        }
        if (*P->p == 's') P->dotall = true;
        if (*P->p == 'm') P->multiline = true;
    }
    P->p++;
    return true;
}

static inline void coil_re_atom(coil_re_parser *P) {
    int from = P->re->len;
    uint32_t c;
    switch (*P->p) {
    case '(': {
        bool look = false, neg = false;
        int at = 0;
        P->p++;
        if (*P->p == '?') {
            P->p++;
            if (*P->p == ':') {
                P->p++;
            } else if (*P->p == '=' || *P->p == '!') {
                look = true;
                neg = *P->p++ == '!';
            } else if (*P->p == '<' && P->p[1] != '=' && P->p[1] != '!') {
                while (*P->p && *P->p != '>') P->p++;
                if (*P->p) P->p++;
            } else if (coil_re_flags(P)) {
                return;
            } else {
                coil_re_fail(P, "Unknown or unsupported group (lookbehind and atomic groups are not supported)");
                return;
            }
        }
        if (++P->depth > COIL_RE_MAX_DEPTH) {
            coil_re_fail(P, "Groups are nested too deeply");
            return;
        }
        if (look) at = coil_re_emit(P, COIL_RE_LOOK, P->re->len + 1, 0, neg);
        coil_re_alternatives(P);
        P->depth--;
        if (P->failed) return;
        if (*P->p != ')') {
            coil_re_fail(P, "Unclosed group");
            return;
        }
        P->p++;
        if (look) {
            coil_re_emit(P, COIL_RE_MATCH, 0, 0, false);
            if (P->failed) return;
            P->re->code[at].b = P->re->len;
        }
        break;
    }
    case '[':
        P->p++;
        coil_re_set(P);
        break;
    case '.':
        P->p++;
        coil_re_emit(P, COIL_RE_ANY, P->dotall, 0, false);
        break;
    case '^':
        P->p++;
        coil_re_emit(P, COIL_RE_BEGIN, P->multiline, 0, false);
        break;
    case '$':
        P->p++;
        coil_re_emit(P, COIL_RE_END, P->multiline, 0, false);
        break;
    case '*': case '+': case '?':
        coil_re_fail(P, "Dangling meta character");
        return;
    case '{':
        coil_re_fail(P, "Illegal repetition");
        return;
    case '\\':
        P->p++;
        if (*P->p == 'b' || *P->p == 'B') {
            coil_re_emit(P, COIL_RE_WORD, 0, 0, *P->p++ == 'B');
        } else if (*P->p == 'A') {
            P->p++;
            coil_re_emit(P, COIL_RE_BEGIN, 0, 0, false);
        } else if (*P->p == 'z' || *P->p == 'Z') {
            coil_re_emit(P, COIL_RE_END, *P->p++ == 'z' ? 2 : 0, 0, false);
        } else if (*P->p == 'Q') {
            const char *end = strstr(++P->p, "\\E"), *stop = end ? end : P->p + strlen(P->p);
            while (P->p < stop && !P->failed) {
                from = P->re->len;
                coil_re_emit(P, COIL_RE_CHAR, (int)coil_re_decode(&P->p, stop), 0, false);
            }
            if (end) P->p += 2;
        } else {
            int first = P->re->range_len;
            if (coil_re_escape(P, &c)) coil_re_emit(P, COIL_RE_SET, first, P->re->range_len, false);
            else coil_re_emit(P, COIL_RE_CHAR, (int)c, 0, false);
        }
        break;
    default:
        c = coil_re_decode(&P->p, P->p + strlen(P->p));
        coil_re_emit(P, COIL_RE_CHAR, (int)c, 0, false);
        break;
    }
    coil_re_quantifier(P, from);
}

static inline void coil_re_alternatives(coil_re_parser *P) {
    int from = P->re->len;
    while (!P->failed && *P->p && *P->p != ')' && *P->p != '|') coil_re_atom(P);
    if (P->failed || *P->p != '|') return;
    if (++P->depth > COIL_RE_MAX_DEPTH) {
        coil_re_fail(P, "Too many alternatives");
        return;
    }
    P->p++;
    {
        /* split left, right; left; jump end; right */
        int jump;
        coil_re_insert(P, from, COIL_RE_SPLIT);
        jump = coil_re_emit(P, COIL_RE_JUMP, 0, 0, false);
        if (P->failed) return;
        P->re->code[from].a = from + 1;
        P->re->code[from].b = P->re->len;
        coil_re_alternatives(P);
        if (P->failed) return;
        P->re->code[jump].a = P->re->len;
    }
    P->depth--;
}

/* False, with the reason in `why`, if the pattern is wrong or not supported. */
static inline bool coil_regex_compile(const char *pattern, coil_regex *re, char *why, size_t why_size) {
    coil_re_parser P;
    memset(re, 0, sizeof *re);
    memset(&P, 0, sizeof P);
    P.re = re;
    P.p = P.start = pattern;
    P.why = why;
    P.why_size = why_size;
    coil_re_alternatives(&P);
    if (!P.failed && *P.p) coil_re_fail(&P, "Unmatched closing ')'");
    coil_re_emit(&P, COIL_RE_MATCH, 0, 0, false);
    if (P.failed) coil_regex_free(re);
    return !P.failed;
}

static inline bool coil_re_in_set(const coil_regex *re, const coil_re_inst *in, uint32_t c) {
    int i;
    for (i = in->a; i < in->b; i++) {
        if (c >= re->ranges[i].lo && c <= re->ranges[i].hi) return true;
        if (re->icase && c < 128) {
            uint32_t up = c >= 'a' && c <= 'z' ? c - 32 : c, low = coil_re_fold(c);
            if ((up >= re->ranges[i].lo && up <= re->ranges[i].hi) || (low >= re->ranges[i].lo && low <= re->ranges[i].hi)) {
                return true;
            }
        }
    }
    return false;
}

static inline bool coil_re_line_end(uint32_t c) { return c == '\n' || c == '\r' || c == 0x85 || c == 0x2028 || c == 0x2029; }

static inline bool coil_re_is_word(uint32_t c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

/* Does the whole text match? *ok is false if there was no memory. */
static inline bool coil_regex_matches(const coil_regex *re, const char *text, size_t size, bool *ok) {
    const char *s = text, *end = text + size;
    size_t n = 0, m = (size_t)re->len, pos;
    /* now[i], next[i]: the text from this position (the next one) on matches the code from i on. */
    uint32_t *chars = (uint32_t *)malloc((size + 1) * sizeof *chars);
    unsigned char *mem = (unsigned char *)calloc(m * 2 + 1, 1), *now = mem, *next = mem + m;
    bool result = false;
    *ok = chars && mem;
    if (*ok) {
        while (s < end) chars[n++] = coil_re_decode(&s, end);
        for (pos = n + 1; pos-- > 0;) {
            uint32_t c = pos < n ? chars[pos] : 0;
            bool changed = true;
            memset(now, 0, m);
            while (changed) { /* loops jump back: again until nothing changes */
                size_t i;
                changed = false;
                for (i = m; i-- > 0;) {
                    const coil_re_inst *in = &re->code[i];
                    bool v = false;
                    if (now[i]) continue;
                    switch (in->op) {
                    case COIL_RE_CHAR:
                        v = pos < n && next[i + 1] &&
                            (c == (uint32_t)in->a || (re->icase && coil_re_fold(c) == coil_re_fold((uint32_t)in->a)));
                        break;
                    case COIL_RE_ANY: v = pos < n && next[i + 1] && (in->a || !coil_re_line_end(c)); break;
                    case COIL_RE_SET: v = pos < n && next[i + 1] && coil_re_in_set(re, in, c) != in->neg; break;
                    case COIL_RE_SPLIT: v = now[in->a] || now[in->b]; break;
                    case COIL_RE_JUMP: v = now[in->a]; break;
                    case COIL_RE_BEGIN: v = now[i + 1] && (pos == 0 || (in->a && pos < n && chars[pos - 1] == '\n')); break;
                    case COIL_RE_END:
                        v = now[i + 1] && (pos == n || (in->a != 2 && pos == n - 1 && c == '\n') || (in->a == 1 && c == '\n'));
                        break;
                    case COIL_RE_WORD: {
                        bool l = pos > 0 && coil_re_is_word(chars[pos - 1]), r = pos < n && coil_re_is_word(c);
                        v = now[i + 1] && (l != r) != in->neg;
                        break;
                    }
                    case COIL_RE_LOOK:
                        /* A negative one waits for the code inside it, below. */
                        v = !in->neg && now[in->a] && now[in->b];
                        break;
                    default: /* MATCH: the pattern's own needs the whole text, a lookahead's doesn't */
                        v = i + 1 < m || pos == n;
                        break;
                    }
                    if (v) now[i] = changed = true;
                }
                if (!changed) {
                    /* Everything positive is known: the innermost negative
                     * lookaheads that failed to match may let more through. */
                    size_t k;
                    for (k = m; k-- > 0;) {
                        const coil_re_inst *in = &re->code[k];
                        if (in->op != COIL_RE_LOOK || !in->neg || now[k] || now[in->a] || !now[in->b]) continue;
                        now[k] = changed = true;
                        break;
                    }
                }
            }
            {
                unsigned char *t = now;
                now = next;
                next = t;
            }
        }
        result = next[0] != 0;
    }
    free(chars);
    free(mem);
    return result;
}

#endif

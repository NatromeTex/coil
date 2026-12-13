#include "coil/query.h"

#include <ctype.h>
#include <string.h>

static bool upper(StrView s, size_t i) { return i < s.len && isupper((unsigned char)s.ptr[i]); }

static bool sv_eq(StrView a, StrView b) { return a.len == b.len && memcmp(a.ptr, b.ptr, a.len) == 0; }

static StrView sub(StrView s, size_t from, size_t to) {
    StrView r = {s.ptr + from, to - from};
    return r;
}

static bool starts_with(StrView s, const char *w) { return s.len >= strlen(w) && memcmp(s.ptr, w, strlen(w)) == 0; }

/* Removes a suffix. */
static bool take_end(StrView *s, const char *w) {
    size_t n = strlen(w);
    if (s->len < n || memcmp(s->ptr + s->len - n, w, n) != 0) return false;
    s->len -= n;
    return true;
}

/* Where `word` starts in s, at or after `from`; with `cap`, only where a new
 * word follows it: "Or" separates in "AgeOrName", but not in "Origin". */
static size_t find_word(StrView s, size_t from, const char *word, bool cap) {
    size_t n = strlen(word);
    for (size_t i = from; i + n <= s.len; i++) {
        if (memcmp(s.ptr + i, word, n) == 0 && (!cap || upper(s, i + n))) return i;
    }
    return s.len;
}

static const char *message(Arena *arena, const char *fmt, StrView s) {
    StrBuf b = {0};
    const char *at = strchr(fmt, '$');
    sb_append_n(&b, fmt, (size_t)(at - fmt));
    sb_append_sv(&b, s);
    sb_append(&b, at + 1);
    const char *m = arena_strdup(arena, b.data);
    sb_free(&b);
    return m;
}

/* "FullName" names property fullName, and "URL" names URL or uRL. */
static bool find_property(StrView text, const StrView *names, size_t n, size_t *out) {
    for (size_t i = 0; i < n; i++) {
        StrView p = names[i];
        if (!p.len || p.len != text.len || memcmp(p.ptr + 1, text.ptr + 1, p.len - 1) != 0) continue;
        if (p.ptr[0] != text.ptr[0] && toupper((unsigned char)p.ptr[0]) != text.ptr[0]) continue;
        *out = i;
        return true;
    }
    return false;
}

static const char *unknown_property(Arena *arena, StrView text) {
    char *name = arena_strndup(arena, text.ptr, text.len);
    if (name[0]) name[0] = (char)tolower((unsigned char)name[0]);
    return message(arena, "there is no property '$'", sv_from_cstr(name));
}

/* Keywords after a property, in the order Spring tries them. */
static const struct {
    const char *word, *op;
    QueryOperand operand;
} keywords[] = {
    {"IsNotNull", "IsNotNull", OPERAND_NONE},
    {"NotNull", "IsNotNull", OPERAND_NONE},
    {"IsNull", "IsNull", OPERAND_NONE},
    {"Null", "IsNull", OPERAND_NONE},
    {"IsBetween", "Between", OPERAND_RANGE},
    {"Between", "Between", OPERAND_RANGE},
    {"IsLessThanEqual", "LessThanEqual", OPERAND_VALUE},
    {"LessThanEqual", "LessThanEqual", OPERAND_VALUE},
    {"IsLessThan", "LessThan", OPERAND_VALUE},
    {"LessThan", "LessThan", OPERAND_VALUE},
    {"IsGreaterThanEqual", "GreaterThanEqual", OPERAND_VALUE},
    {"GreaterThanEqual", "GreaterThanEqual", OPERAND_VALUE},
    {"IsGreaterThan", "GreaterThan", OPERAND_VALUE},
    {"GreaterThan", "GreaterThan", OPERAND_VALUE},
    {"IsBefore", "LessThan", OPERAND_VALUE},
    {"Before", "LessThan", OPERAND_VALUE},
    {"IsAfter", "GreaterThan", OPERAND_VALUE},
    {"After", "GreaterThan", OPERAND_VALUE},
    {"IsNotLike", "NotLike", OPERAND_TEXT},
    {"NotLike", "NotLike", OPERAND_TEXT},
    {"IsLike", "Like", OPERAND_TEXT},
    {"Like", "Like", OPERAND_TEXT},
    {"IsStartingWith", "StartingWith", OPERAND_TEXT},
    {"StartingWith", "StartingWith", OPERAND_TEXT},
    {"StartsWith", "StartingWith", OPERAND_TEXT},
    {"IsEndingWith", "EndingWith", OPERAND_TEXT},
    {"EndingWith", "EndingWith", OPERAND_TEXT},
    {"EndsWith", "EndingWith", OPERAND_TEXT},
    {"IsNotContaining", "NotContaining", OPERAND_TEXT},
    {"NotContaining", "NotContaining", OPERAND_TEXT},
    {"NotContains", "NotContaining", OPERAND_TEXT},
    {"IsContaining", "Containing", OPERAND_TEXT},
    {"Containing", "Containing", OPERAND_TEXT},
    {"Contains", "Containing", OPERAND_TEXT},
    {"IsNotIn", "NotIn", OPERAND_LIST},
    {"NotIn", "NotIn", OPERAND_LIST},
    {"IsIn", "In", OPERAND_LIST},
    {"In", "In", OPERAND_LIST},
    {"IsTrue", "True", OPERAND_BOOLEAN},
    {"True", "True", OPERAND_BOOLEAN},
    {"IsFalse", "False", OPERAND_BOOLEAN},
    {"False", "False", OPERAND_BOOLEAN},
    {"IsNot", "IsNot", OPERAND_VALUE},
    {"Not", "IsNot", OPERAND_VALUE},
    {"Is", "Is", OPERAND_VALUE},
    {"Equals", "Is", OPERAND_VALUE},
};

/* "AgeGreaterThan", "NameIgnoreCase", "Email". */
static const char *parse_cond(Arena *arena, StrView part, const StrView *names, size_t n, QueryCond *c) {
    if (!part.len) return "a property name is missing between its keywords";
    /* A property may end like a keyword: "checkIn". */
    c->op = "Is";
    c->operand = OPERAND_VALUE;
    if (find_property(part, names, n, &c->property)) return NULL;
    /* "NameIgnoreCaseContaining" and "NameContainingIgnoreCase" are the same. */
    static const char *const ignore[] = {"IgnoreCase", "IgnoringCase"};
    for (size_t i = 0; i < 2 && !c->ignore_case; i++) {
        size_t n_word = strlen(ignore[i]), at = find_word(part, 1, ignore[i], false);
        if (at >= part.len) continue;
        char *rest = arena_strndup(arena, part.ptr, part.len);
        memmove(rest + at, rest + at + n_word, part.len - at - n_word);
        part.ptr = rest;
        part.len -= n_word;
        c->ignore_case = true;
    }
    if (find_property(part, names, n, &c->property)) return NULL;
    StrView whole = part;
    for (size_t i = 0; i < sizeof keywords / sizeof keywords[0]; i++) {
        part = whole;
        if (!take_end(&part, keywords[i].word)) continue;
        c->op = keywords[i].op;
        c->operand = keywords[i].operand;
        return find_property(part, names, n, &c->property) ? NULL : unknown_property(arena, part);
    }
    return unknown_property(arena, whole);
}

/* "NameAscAgeDesc", "Name". */
static const char *parse_orders(Arena *arena, StrView s, const StrView *names, size_t n, DerivedQuery *out) {
    Vec(QueryOrder) orders = {0};
    const char *err = s.len ? NULL : "a property name is missing after 'OrderBy'";
    while (s.len && !err) {
        size_t asc = find_word(s, 1, "Asc", false), desc = find_word(s, 1, "Desc", false);
        while (asc + 3 < s.len && !upper(s, asc + 3)) asc = find_word(s, asc + 1, "Asc", false);
        while (desc + 4 < s.len && !upper(s, desc + 4)) desc = find_word(s, desc + 1, "Desc", false);
        size_t end = asc < desc ? asc : desc, next = asc < desc ? asc + 3 : desc < s.len ? desc + 4 : s.len;
        QueryOrder o = {0, desc < asc};
        if (!find_property(sub(s, 0, end), names, n, &o.property)) err = unknown_property(arena, sub(s, 0, end));
        vec_push(&orders, o);
        s = sub(s, next, s.len);
    }
    out->orders = arena_memdup(arena, orders.items, orders.len * sizeof *orders.items);
    out->order_count = orders.len;
    vec_free(&orders);
    return err;
}

const char *derive_query(Arena *arena, StrView method, const StrView *names, size_t name_count, DerivedQuery *out) {
    static const struct {
        const char *word;
        QueryAction action;
    } verbs[] = {
        {"find", QUERY_FIND},     {"read", QUERY_FIND},   {"get", QUERY_FIND},      {"query", QUERY_FIND},
        {"search", QUERY_FIND},   {"stream", QUERY_FIND}, {"count", QUERY_COUNT},   {"exists", QUERY_EXISTS},
        {"delete", QUERY_DELETE}, {"remove", QUERY_DELETE},
    };
    memset(out, 0, sizeof *out);
    out->limit = -1;
    size_t at = 0;
    for (size_t i = 0; i < sizeof verbs / sizeof verbs[0] && !at; i++) {
        if (!starts_with(method, verbs[i].word) || !upper(method, strlen(verbs[i].word))) continue;
        at = strlen(verbs[i].word);
        out->action = verbs[i].action;
    }
    size_t by = at ? find_word(method, at, "By", false) : method.len;
    if (by == method.len) {
        return "its name must be like findBy..., countBy..., existsBy... or deleteBy..., or it needs a @Query";
    }

    /* find[Distinct][First|Top[n]][anything]By. Rows are distinct anyway. */
    StrView subject = sub(method, at, by);
    if (starts_with(subject, "Distinct")) subject = sub(subject, 8, subject.len);
    size_t top = starts_with(subject, "First") ? 5 : starts_with(subject, "Top") ? 3 : 0;
    if (top) {
        int64_t n = 0;
        size_t i = top;
        for (; i < subject.len && isdigit((unsigned char)subject.ptr[i]) && n < 100000000; i++) {
            n = n * 10 + (subject.ptr[i] - '0');
        }
        if (i == subject.len || upper(subject, i)) {
            if (i > top && n == 0) return "the number of rows must be greater than 0";
            if (out->action != QUERY_FIND) return message(arena, "'$' is only supported in find queries", sub(subject, 0, i));
            out->limit = i > top ? n : 1;
        }
    }

    StrView rest = sub(method, by + 2, method.len);
    size_t order = find_word(rest, 0, "OrderBy", false);
    if (order < rest.len) {
        const char *err = parse_orders(arena, sub(rest, order + 7, rest.len), names, name_count, out);
        if (err) return err;
        rest = sub(rest, 0, order);
    }
    out->all_ignore_case = take_end(&rest, "AllIgnoreCase") || take_end(&rest, "AllIgnoringCase");
    if (!rest.len) return NULL; /* findAllByOrderByName */

    Vec(QueryCond) conds = {0};
    const char *err = NULL;
    for (size_t i = 0; i <= rest.len && !err;) {
        size_t or = find_word(rest, i, "Or", true), and = find_word(rest, i, "And", true);
        size_t end = or < and ? or : and;
        QueryCond c = {0};
        c.starts_or = i >= 2 && memcmp(rest.ptr + i - 2, "Or", 2) == 0;
        err = parse_cond(arena, sub(rest, i, end), names, name_count, &c);
        vec_push(&conds, c);
        if (end == rest.len) break;
        i = end + (or < and ? 2 : 3);
    }
    out->conds = arena_memdup(arena, conds.items, conds.len * sizeof *conds.items);
    out->cond_count = conds.len;
    vec_free(&conds);
    return err;
}

static bool word_char(char c) { return isalnum((unsigned char)c) || c == '_'; }

const char *split_sql(Arena *arena, const char *sql, const StrView *params, const bool *lists, size_t param_count,
                      SqlPieces *out) {
    Vec(const char *) pieces = {0};
    Vec(size_t) slots = {0};
    StrBuf piece = {0};
    const char *err = NULL;
    sb_append(&piece, "");
    for (const char *p = sql; *p && !err;) {
        const char *from = p;
        if (*p == '\'' || *p == '"' || *p == '`') {
            char q = *p++;
            while (*p && *p != q) p++;
            if (*p) p++;
        } else if (p[0] == '-' && p[1] == '-') {
            while (*p && *p != '\n') p++;
        } else if (p[0] == '/' && p[1] == '*') {
            const char *end = strstr(p + 2, "*/");
            p = end ? end + 2 : p + strlen(p);
        } else if (p[0] == ':' && p[1] == ':') {
            p += 2; /* PostgreSQL's cast */
        } else if (*p == '?' || (*p == ':' && word_char(p[1]) && !isdigit((unsigned char)p[1]))) {
            size_t len = 0, slot = param_count;
            while (word_char(p[1 + len])) len++;
            StrView name = {p + 1, len};
            if (*p == '?') {
                size_t n = 0;
                for (size_t i = 0; i < len && n < 1000; i++) {
                    n = isdigit((unsigned char)name.ptr[i]) ? n * 10 + (size_t)(name.ptr[i] - '0') : 1000;
                }
                if (!len) err = "a parameter is written :name or ?1, not ?";
                else if (n < 1 || n > param_count) err = message(arena, "the method has no parameter for '?$'", name);
                slot = n - 1;
            } else {
                for (size_t i = 0; i < param_count; i++) {
                    if (sv_eq(params[i], name)) slot = i;
                }
                if (slot == param_count) err = message(arena, "the method has no parameter for ':$'", name);
            }
            p += 1 + len;
            if (err) break;
            size_t before = piece.len;
            while (before && isspace((unsigned char)piece.data[before - 1])) before--;
            const char *after = p;
            while (isspace((unsigned char)*after)) after++;
            bool wrap = lists[slot] && !(before && piece.data[before - 1] == '(' && *after == ')');
            if (wrap) sb_append(&piece, "(");
            vec_push(&pieces, arena_strdup(arena, piece.data));
            vec_push(&slots, slot);
            sb_free(&piece);
            sb_append(&piece, wrap ? ")" : "");
            continue;
        } else {
            p++;
        }
        sb_append_n(&piece, from, (size_t)(p - from));
    }
    vec_push(&pieces, arena_strdup(arena, piece.data));
    sb_free(&piece);
    out->pieces = arena_memdup(arena, pieces.items, pieces.len * sizeof *pieces.items);
    out->slots = arena_memdup(arena, slots.items, slots.len * sizeof *slots.items);
    out->slot_count = slots.len;
    vec_free(&pieces);
    vec_free(&slots);
    return err;
}

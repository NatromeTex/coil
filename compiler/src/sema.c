#include "coil/sema.h"

#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Data ----------------------------------------------------------------- */

typedef struct {
    StrView name; /* simple name it binds */
    ClassSym *cls;
} ImportBinding;

struct FileScope {
    const CompilationUnit *unit;
    const char *rel_path;
    const char *package; /* from the directory: "hello", "" for src/ itself */
    StrView stem;        /* file name without ".cl" */
    ImportBinding *imports;
    size_t import_count;
};

typedef struct {
    StrView name;
    Type type;
    bool is_final;
} Local;

typedef Vec(ClassSym *) ClassVec;
typedef Vec(FileScope *) FileVec;
typedef Vec(FieldSym *) FieldVec;
typedef Vec(MethodSym *) MethodVec;
typedef Vec(Local) LocalVec;

typedef struct {
    Arena *arena;
    Diag *diag;
    ClassVec classes;
    FileVec files;
    ClassSym *logger_cls;
    ClassVec libs;     /* Logger, Getter, Setter, AccessLevel, coil.util classes */
    ClassSym *list_cls, *set_cls, *map_cls, *iterable_cls;
    ClassSym *builtin_cls[TY_PARAM + 1]; /* by TypeKind: String, Int, ... methods */
    ClassSym *entry;
    bool saw_entry_header; /* an 'entry' line exists, even if it failed */

    /* Current context. */
    FileScope *file;
    ClassSym *cls;
    MethodSym *method; /* NULL while checking a field initializer */
    FieldSym *field;   /* field whose initializer is being checked */
    bool is_static;
    bool this_call_ok; /* checking the first statement of a constructor */
    LocalVec locals;
    /* Target typing: the type `expect_expr` is being converted to, which
     * infers `new List<>()` and `List.of()` type arguments. */
    const Expr *expect_expr;
    Type expect;
} Sema;

/* Types built during checking (substitutions) live in this arena. */
static Arena *type_arena;

static Type ty(TypeKind k) {
    Type t;
    memset(&t, 0, sizeof t);
    t.kind = k;
    return t;
}

static Type ty_cls(TypeKind k, ClassSym *c) {
    Type t = ty(k);
    t.cls = c;
    return t;
}

static Type ty_generic(ClassSym *c, const Type *args, unsigned n) {
    Type t = ty_cls(TY_OBJECT, c);
    if (n) {
        Type *copy = arena_alloc(type_arena, n * sizeof *copy);
        memcpy(copy, args, n * sizeof *copy);
        t.args = copy;
    }
    t.nargs = n;
    return t;
}

static bool type_eq(Type a, Type b) {
    if (a.kind != b.kind) return false;
    if (a.kind == TY_PARAM) return a.cls == b.cls && a.param == b.param;
    if (a.kind != TY_OBJECT && a.kind != TY_CLASS) return true;
    if (a.cls != b.cls || a.nargs != b.nargs) return false;
    for (unsigned i = 0; i < a.nargs; i++) {
        if (!type_eq(a.args[i], b.args[i])) return false;
    }
    return true;
}

/* t with the type parameters of its library class replaced by targs. */
static Type subst(Type t, const Type *targs) {
    if (!targs) return t;
    if (t.kind == TY_PARAM) return targs[t.param];
    if (t.kind != TY_OBJECT || !t.nargs) return t;
    Type tmp[8];
    for (unsigned i = 0; i < t.nargs && i < 8; i++) tmp[i] = subst(t.args[i], targs);
    return ty_generic(t.cls, tmp, t.nargs);
}

/* The instance of supertype class `sup` that t (an object type) is, if any:
 * List<String> as Collection -> Collection<String>. */
static bool as_super(Type t, const ClassSym *sup, Type *out) {
    if (t.kind != TY_OBJECT) return false;
    if (t.cls == sup) {
        *out = t;
        return true;
    }
    for (size_t i = 0; i < t.cls->super_count; i++) {
        if (as_super(subst(t.cls->supers[i], t.args), sup, out)) return true;
    }
    return false;
}

/* Java subtyping for objects: same class and type arguments (generics are
 * invariant), or a library supertype (List<T> is a Collection<T>). */
static bool is_subtype(Type from, Type to) {
    Type up;
    return as_super(from, to.cls, &up) && type_eq(up, to);
}

static void *zalloc(Sema *S, size_t size) {
    void *p = arena_alloc(S->arena, size);
    memset(p, 0, size);
    return p;
}

#define ZNEW(S, T) ((T *)zalloc((S), sizeof(T)))

/* ---- Diagnostics ---------------------------------------------------------- */

static void report_in(Sema *S, DiagLevel level, const FileScope *f, Span sp, const char *fmt,
                      va_list ap) {
    char msg[512];
    vsnprintf(msg, sizeof msg, fmt, ap);
    diag_at(S->diag, level, f->unit->src, sp.offset, sp.length, "%s", msg);
}

static void error_in(Sema *S, const FileScope *f, Span sp, const char *fmt, ...) COIL_PRINTF(4, 5);
static void error_in(Sema *S, const FileScope *f, Span sp, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    report_in(S, DIAG_ERROR, f, sp, fmt, ap);
    va_end(ap);
}

static void error(Sema *S, Span sp, const char *fmt, ...) COIL_PRINTF(3, 4);
static void error(Sema *S, Span sp, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    report_in(S, DIAG_ERROR, S->file, sp, fmt, ap);
    va_end(ap);
}

/* ---- Names and types ------------------------------------------------------ */

static bool sv_eq(StrView a, StrView b) { return a.len == b.len && memcmp(a.ptr, b.ptr, a.len) == 0; }

static const char *qualname_str(Sema *S, const QualName *q) {
    StrBuf b = {0};
    for (size_t i = 0; i < q->count; i++) {
        if (i) sb_append(&b, ".");
        sb_append_sv(&b, q->parts[i]);
    }
    char *s = arena_strdup(S->arena, b.data ? b.data : "");
    sb_free(&b);
    return s;
}

static const struct {
    const char *name;
    TypeKind kind;
} builtins[] = {
    {"Int", TY_INT},   {"Float", TY_FLOAT}, {"Double", TY_DOUBLE},
    {"Boolean", TY_BOOL}, {"Char", TY_CHAR},   {"String", TY_STRING},
};

static bool builtin_type(StrView name, Type *out) {
    for (size_t i = 0; i < sizeof builtins / sizeof builtins[0]; i++) {
        if (sv_eq_cstr(name, builtins[i].name)) {
            *out = ty(builtins[i].kind);
            return true;
        }
    }
    return false;
}

static void type_text(StrBuf *b, Type t) {
    switch (t.kind) {
    case TY_ERROR: sb_append(b, "<error>"); return;
    case TY_VOID: sb_append(b, "void"); return;
    case TY_NULL: sb_append(b, "null"); return;
    case TY_BOOL: sb_append(b, "Boolean"); return;
    case TY_INT: sb_append(b, "Int"); return;
    case TY_FLOAT: sb_append(b, "Float"); return;
    case TY_DOUBLE: sb_append(b, "Double"); return;
    case TY_CHAR: sb_append(b, "Char"); return;
    case TY_STRING: sb_append(b, "String"); return;
    case TY_PARAM: sb_append(b, t.cls->tparams[t.param]); return;
    case TY_OBJECT:
    case TY_CLASS:
        sb_append(b, t.cls->display ? t.cls->display : t.cls->qualified);
        if (t.nargs) {
            sb_append(b, "<");
            for (unsigned i = 0; i < t.nargs; i++) {
                if (i) sb_append(b, ", ");
                type_text(b, t.args[i]);
            }
            sb_append(b, ">");
        }
        return;
    }
}

/* Rotating buffers: a message may name a few types at once. */
const char *type_name(Type t) {
    static char bufs[8][256];
    static unsigned next;
    char *out = bufs[next++ % 8];
    StrBuf b = {0};
    type_text(&b, t);
    snprintf(out, sizeof bufs[0], "%s", b.data ? b.data : "");
    sb_free(&b);
    return out;
}

static bool is_numeric(Type t) { return t.kind == TY_INT || t.kind == TY_FLOAT || t.kind == TY_DOUBLE; }

/* Builtins, null, and objects (through toString()). */
static bool is_printable(Type t) {
    return t.kind == TY_NULL || t.kind == TY_BOOL || t.kind == TY_CHAR || t.kind == TY_STRING ||
           is_numeric(t) || (t.kind == TY_OBJECT && t.cls->library != LIB_LOGGER);
}

static int numeric_rank(Type t) { return t.kind == TY_INT ? 1 : t.kind == TY_FLOAT ? 2 : 3; }

static ClassSym *find_class(Sema *S, const char *qualified) {
    for (size_t i = 0; i < S->libs.len; i++) {
        if (strcmp(qualified, S->libs.items[i]->qualified) == 0) return S->libs.items[i];
    }
    for (size_t i = 0; i < S->classes.len; i++) {
        if (strcmp(S->classes.items[i]->qualified, qualified) == 0) return S->classes.items[i];
    }
    return NULL;
}

/* A simple class name in file f: imports first, then the file's own package. */
static ClassSym *lookup_class_name(Sema *S, const FileScope *f, StrView name) {
    for (size_t i = 0; i < f->import_count; i++) {
        if (sv_eq(f->imports[i].name, name)) return f->imports[i].cls;
    }
    for (size_t i = 0; i < S->classes.len; i++) {
        ClassSym *c = S->classes.items[i];
        if (strcmp(c->package, f->package) == 0 && sv_eq(c->name, name)) return c;
    }
    return NULL;
}

/* A dotted class name: fully qualified, or a member class of a class in
 * scope (Map.Entry with Map imported). */
static ClassSym *lookup_qualname_class(Sema *S, const QualName *q) {
    if (q->count == 1) return lookup_class_name(S, S->file, q->parts[0]);
    ClassSym *c = find_class(S, qualname_str(S, q));
    if (c) return c;
    ClassSym *outer = lookup_class_name(S, S->file, q->parts[0]);
    if (!outer) return NULL;
    StrBuf b = {0};
    sb_append(&b, outer->qualified);
    for (size_t i = 1; i < q->count; i++) {
        sb_append(&b, ".");
        sb_append_sv(&b, q->parts[i]);
    }
    c = find_class(S, b.data);
    sb_free(&b);
    return c;
}

static Type set_type(Expr *e, Type t) {
    e->type = t;
    return t;
}

static bool is_static_field(const FieldSym *f) { return (f->modifiers & MOD_STATIC) != 0; }
static bool is_static_method(const MethodSym *m) { return (m->modifiers & MOD_STATIC) != 0; }

static FieldSym *find_field(ClassSym *c, StrView name) {
    if (c->logger && sv_eq(c->logger->name, name)) return c->logger;
    for (size_t i = 0; i < c->field_count; i++) {
        if (sv_eq(c->fields[i]->name, name)) return c->fields[i];
    }
    return NULL;
}

static MethodSym *find_method(ClassSym *c, StrView name) {
    for (size_t i = 0; i < c->method_count; i++) {
        if (sv_eq(c->methods[i]->name, name)) return c->methods[i];
    }
    return NULL;
}

static Local *find_local(Sema *S, StrView name) {
    for (size_t i = S->locals.len; i-- > 0;) {
        if (sv_eq(S->locals.items[i].name, name)) return &S->locals.items[i];
    }
    return NULL;
}

/* The class holding a builtin type's methods ("s".length()), or NULL. */
static ClassSym *builtin_class(Sema *S, Type t) {
    return (unsigned)t.kind <= TY_PARAM ? S->builtin_cls[t.kind] : NULL;
}

/* `Int` in `Int.parseInt(s)` / `Int.MAX_VALUE`: a builtin type name used as a
 * class (unless a variable of that name hides it). */
static bool builtin_type_as_class(Sema *S, Expr *object) {
    Type bt;
    if (object->kind != EXPR_NAME || !builtin_type(object->as.name, &bt)) return false;
    if (find_local(S, object->as.name) || find_field(S->cls, object->as.name)) return false;
    ClassSym *c = builtin_class(S, bt);
    if (!c) return false;
    object->ref = REF_CLASS;
    object->sym.cls = c;
    set_type(object, ty_cls(TY_CLASS, c));
    return true;
}

static Type resolve_type(Sema *S, const TypeRef *t) {
    Type out;
    if (t->name.count == 1 && builtin_type(t->name.parts[0], &out)) {
        if (t->arg_count) {
            error(S, t->span, "type '%s' does not take type arguments", type_name(out));
            return ty(TY_ERROR);
        }
        return out;
    }
    ClassSym *c = lookup_qualname_class(S, &t->name);
    if (!c) {
        error(S, t->span, "cannot find type '%s'", qualname_str(S, &t->name));
        return ty(TY_ERROR);
    }
    if (t->diamond) {
        error(S, t->span, "'<>' can only be used with 'new'");
        return ty(TY_ERROR);
    }
    if (c->static_only) {
        error(S, t->span, "'%s' has only static members; it cannot be used as a type", c->qualified);
        return ty(TY_ERROR);
    }
    if (c->library == LIB_UTIL) {
        if (t->arg_count != c->tparam_count) {
            StrBuf want = {0};
            for (unsigned i = 0; i < c->tparam_count; i++) {
                sb_printf(&want, "%s%s", i ? ", " : "", c->tparams[i]);
            }
            if (c->tparam_count == 0) {
                error(S, t->span, "type '%s' does not take type arguments", c->display);
            } else if (t->arg_count == 0) {
                error(S, t->span, "'%s' needs type arguments: %s<%s>", c->display, c->display, want.data);
            } else {
                error(S, t->span, "'%s' takes %u type argument%s (%s<%s>), found %zu", c->display,
                      c->tparam_count, c->tparam_count == 1 ? "" : "s", c->display, want.data, t->arg_count);
            }
            sb_free(&want);
            return ty(TY_ERROR);
        }
        Type args[8];
        bool ok = true;
        for (size_t i = 0; i < t->arg_count && i < 8; i++) {
            args[i] = resolve_type(S, t->args[i]);
            if (args[i].kind == TY_ERROR) ok = false;
        }
        return ok ? ty_generic(c, args, (unsigned)t->arg_count) : ty(TY_ERROR);
    }
    if (c->library != LIB_NONE) {
        error(S, t->span, "'%s' cannot be used as a type", c->qualified);
        return ty(TY_ERROR);
    }
    if (!c->is_public && strcmp(c->package, S->file->package) != 0) {
        error(S, t->span, "class '%s' is not public in package '%s'", c->qualified, c->package);
        return ty(TY_ERROR);
    }
    if (t->arg_count) {
        error(S, t->span, "class '%s' does not take type arguments", c->qualified);
        return ty(TY_ERROR);
    }
    return ty_cls(TY_OBJECT, c);
}

/* Can code in the current class use a member of `owner` with `mods`? */
static bool check_access(Sema *S, ClassSym *owner, unsigned mods, StrView name, Span sp) {
    if (owner == S->cls || owner->library != LIB_NONE || (mods & MOD_PUBLIC)) return true;
    if (mods & MOD_PRIVATE) {
        error(S, sp, "'" SV_FMT "' has private access in '%s'", SV_ARG(name), owner->qualified);
        return false;
    }
    if (strcmp(owner->package, S->cls->package) != 0) {
        error(S, sp, "'" SV_FMT "' is not public in '%s' and cannot be used outside package '%s'",
              SV_ARG(name), owner->qualified, owner->package);
        return false;
    }
    return true;
}

/* Records reads of fields from field initializers: static init order and
 * forward references between instance fields. */
static void note_field_use(Sema *S, FieldSym *f, Span sp) {
    FieldSym *cur = S->field;
    if (!cur || f->is_logger || f->owner->library != LIB_NONE) return;
    if (is_static_field(cur) && is_static_field(f)) {
        for (size_t i = 0; i < cur->dep_count; i++) {
            if (cur->deps[i] == f) return;
        }
        if (cur->dep_count == cur->dep_cap) {
            cur->dep_cap = cur->dep_cap ? cur->dep_cap * 2 : 4;
            cur->deps = xrealloc(cur->deps, cur->dep_cap * sizeof *cur->deps);
        }
        cur->deps[cur->dep_count++] = f;
    } else if (!is_static_field(cur) && !is_static_field(f) && f->owner == cur->owner &&
               f->index >= cur->index) {
        error(S, sp, "illegal forward reference to field '" SV_FMT "'", SV_ARG(f->name));
    }
}

/* ---- Expressions ---------------------------------------------------------- */

static Type check_expr(Sema *S, Expr *e);

/* An expression that must produce a value (not a class, not void). */
static Type check_value(Sema *S, Expr *e) {
    Type t = check_expr(S, e);
    if (t.kind == TY_CLASS) {
        error(S, e->span, "'%s' is a class, not a value", t.cls->qualified);
        return ty(TY_ERROR);
    }
    if (t.kind == TY_VOID) {
        error(S, e->span, "expression has no value (its type is void)");
        return ty(TY_ERROR);
    }
    return t;
}

/* check_value where the result converts to `expect` (initializers,
 * assignments, returns): infers `new List<>()` and `List.of()`. */
static Type check_value_to(Sema *S, Expr *e, Type expect) {
    const Expr *saved_e = S->expect_expr;
    Type saved_t = S->expect;
    S->expect_expr = e;
    S->expect = expect;
    Type t = check_value(S, e);
    S->expect_expr = saved_e;
    S->expect = saved_t;
    return t;
}

static bool assignable(Type from, Type to, const Expr *e) {
    if (from.kind == TY_ERROR || to.kind == TY_ERROR) return true;
    /* Every Coil value may be null. */
    if (from.kind == TY_NULL) return to.kind != TY_VOID && to.kind != TY_CLASS;
    if (from.kind == to.kind) {
        if (from.kind == TY_VOID || from.kind == TY_CLASS) return false;
        if (from.kind == TY_PARAM) return type_eq(from, to);
        return from.kind != TY_OBJECT || is_subtype(from, to);
    }
    if (to.kind == TY_DOUBLE && (from.kind == TY_INT || from.kind == TY_FLOAT)) return true;
    if (to.kind == TY_FLOAT && from.kind == TY_INT) return true;
    /* A floating-point literal (Double) may initialize a Float. */
    if (to.kind == TY_FLOAT && from.kind == TY_DOUBLE && e) {
        if (e->kind == EXPR_UNARY && e->as.unary.op == TOK_MINUS) e = e->as.unary.operand;
        return e->kind == EXPR_FLOAT;
    }
    return false;
}

static void check_assignable(Sema *S, Type from, Type to, const Expr *e, const char *what) {
    if (!assignable(from, to, e)) {
        error(S, e->span, "cannot convert '%s' to '%s'%s", type_name(from), type_name(to), what);
    }
}

static Type check_int_literal(Sema *S, Expr *e) {
    StrView t = e->as.literal;
    uint64_t v = 0;
    bool overflow = false;
    if (t.len > 2 && t.ptr[0] == '0' && (t.ptr[1] == 'x' || t.ptr[1] == 'X')) {
        for (size_t i = 2; i < t.len; i++) {
            char c = t.ptr[i];
            unsigned d = c <= '9' ? (unsigned)(c - '0') : (unsigned)((c | 0x20) - 'a' + 10);
            if (v > (UINT64_MAX >> 4)) overflow = true;
            v = v * 16 + d;
        }
    } else {
        for (size_t i = 0; i < t.len; i++) {
            unsigned d = (unsigned)(t.ptr[i] - '0');
            if (v > (UINT64_MAX - d) / 10) overflow = true;
            v = v * 10 + d;
        }
    }
    if (overflow || v > (uint64_t)INT64_MAX) {
        error(S, e->span, "integer literal is too large for Int");
        return set_type(e, ty(TY_ERROR));
    }
    e->value.i = (int64_t)v;
    return set_type(e, ty(TY_INT));
}

static Type check_float_literal(Sema *S, Expr *e) {
    char buf[128];
    size_t n = e->as.literal.len < sizeof buf - 1 ? e->as.literal.len : sizeof buf - 1;
    memcpy(buf, e->as.literal.ptr, n);
    buf[n] = '\0';
    errno = 0;
    double d = strtod(buf, NULL);
    if (e->as.literal.len >= sizeof buf || (errno == ERANGE && isinf(d))) {
        error(S, e->span, "floating-point literal is out of range for Double");
        return set_type(e, ty(TY_ERROR));
    }
    return set_type(e, ty(TY_DOUBLE));
}

static Type check_char_literal(Expr *e) {
    const unsigned char *p = (const unsigned char *)e->as.literal.ptr + 1; /* past ' */
    uint32_t cp;
    if (p[0] == '\\') {
        switch (p[1]) {
        case 'n': cp = '\n'; break;
        case 't': cp = '\t'; break;
        case 'r': cp = '\r'; break;
        case '0': cp = 0; break;
        default: cp = p[1]; break; /* \\ \' \" */
        }
    } else if (p[0] < 0x80) {
        cp = p[0];
    } else if ((p[0] & 0xE0) == 0xC0) {
        cp = ((uint32_t)(p[0] & 0x1F) << 6) | (p[1] & 0x3F);
    } else if ((p[0] & 0xF0) == 0xE0) {
        cp = ((uint32_t)(p[0] & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
    } else {
        cp = ((uint32_t)(p[0] & 0x07) << 18) | ((uint32_t)(p[1] & 0x3F) << 12) |
             ((uint32_t)(p[2] & 0x3F) << 6) | (p[3] & 0x3F);
    }
    e->value.c = cp;
    return set_type(e, ty(TY_CHAR));
}

static Type check_name(Sema *S, Expr *e) {
    StrView name = e->as.name;
    Local *l = find_local(S, name);
    if (l) {
        e->ref = REF_LOCAL;
        return set_type(e, l->type);
    }
    FieldSym *f = find_field(S->cls, name);
    if (f) {
        if (!is_static_field(f) && S->is_static) {
            error(S, e->span, "cannot use instance field '" SV_FMT "' in a static context",
                  SV_ARG(name));
            return set_type(e, ty(TY_ERROR));
        }
        note_field_use(S, f, e->span);
        e->ref = REF_FIELD;
        e->sym.field = f;
        return set_type(e, f->type);
    }
    if (find_method(S->cls, name)) {
        error(S, e->span, "method '" SV_FMT "' must be called: " SV_FMT "(...)", SV_ARG(name),
              SV_ARG(name));
        return set_type(e, ty(TY_ERROR));
    }
    ClassSym *c = lookup_class_name(S, S->file, name);
    if (c) {
        e->ref = REF_CLASS;
        e->sym.cls = c;
        return set_type(e, ty_cls(TY_CLASS, c));
    }
    error(S, e->span, "cannot find symbol '" SV_FMT "'", SV_ARG(name));
    return set_type(e, ty(TY_ERROR));
}

static Type check_member(Sema *S, Expr *e) {
    StrView name = e->as.member.name;
    Span nsp = e->as.member.name_span;
    Type ot = builtin_type_as_class(S, e->as.member.object) ? e->as.member.object->type
                                                            : check_expr(S, e->as.member.object);
    if (ot.kind == TY_ERROR) return set_type(e, ot);
    if (ot.kind != TY_CLASS && ot.kind != TY_OBJECT) {
        error(S, nsp, "type '%s' has no member '" SV_FMT "'", type_name(ot), SV_ARG(name));
        return set_type(e, ty(TY_ERROR));
    }
    ClassSym *c = ot.cls;
    FieldSym *f = find_field(c, name);
    if (!f) {
        if (find_method(c, name)) {
            error(S, nsp, "method '" SV_FMT "' must be called: " SV_FMT "(...)", SV_ARG(name),
                  SV_ARG(name));
        } else {
            error(S, nsp, "'%s' has no field '" SV_FMT "'", c->qualified, SV_ARG(name));
        }
        return set_type(e, ty(TY_ERROR));
    }
    if (ot.kind == TY_CLASS && !is_static_field(f)) {
        error(S, nsp, "cannot access instance field '" SV_FMT "' through class '%s'", SV_ARG(name),
              c->qualified);
        return set_type(e, ty(TY_ERROR));
    }
    if (!check_access(S, c, f->modifiers, name, nsp)) return set_type(e, ty(TY_ERROR));
    /* Forward references only matter for this class's own fields. */
    if (is_static_field(f) || e->as.member.object->kind == EXPR_THIS) note_field_use(S, f, e->span);
    e->ref = REF_FIELD;
    e->sym.field = f;
    return set_type(e, f->type);
}

static const char *class_label(const ClassSym *c) { return c->display ? c->display : c->qualified; }

/* "add(Int, Int)", "of(T...)" */
static const char *signature(Sema *S, const MethodSym *m) {
    StrBuf b = {0};
    sb_append_sv(&b, m->name);
    sb_append(&b, "(");
    for (size_t i = 0; i < m->param_count; i++) {
        bool va = m->varargs && i + 1 == m->param_count;
        Type p = va && m->params[i].nargs ? m->params[i].args[0] : m->params[i];
        sb_printf(&b, "%s%s%s", i ? ", " : "", type_name(p), va ? "..." : "");
    }
    if (m->variadic) sb_append(&b, m->param_count ? ", ..." : "...");
    sb_append(&b, ")");
    const char *s = arena_strdup(S->arena, b.data);
    sb_free(&b);
    return s;
}

static bool has_method(const ClassSym *c, StrView name) {
    for (size_t i = 0; i < c->method_count; i++) {
        if (sv_eq(c->methods[i]->name, name)) return true;
    }
    return false;
}

/* One overload under consideration, its type parameters bound. */
typedef struct {
    MethodSym *m;
    const Type *targs; /* bindings of the owner's type parameters, or NULL */
    Type *params;      /* parameter types after substitution */
    Type ret;
    bool infer_failed;
    bool infer_conflict; /* the bindings disagree (vs. some left unknown) */
} Cand;

/* What overload resolution chose. */
typedef struct {
    MethodSym *m;
    const Type *targs;
    Type ret;
    bool packed; /* variable-arity call: trailing arguments become a List */
    Type pack;   /* that List's type */
} Resolved;

static Type elem_of(Type list) { return list.nargs ? list.args[0] : ty(TY_ERROR); }

/* The parameter type argument i converts to. In variable-arity mode the
 * varargs parameter stands for any number of its element type. */
static Type param_at(const Type *params, const MethodSym *m, size_t i, bool var) {
    size_t n = m->param_count;
    if (var && i + 1 >= n) return elem_of(params[n - 1]);
    return params[i];
}

/* Infers type parameters by matching pattern p against actual type a. */
static bool unify(Type p, Type a, Type *bind, bool *bound) {
    if (p.kind == TY_PARAM) {
        if (a.kind == TY_NULL || a.kind == TY_ERROR || a.kind == TY_VOID || a.kind == TY_CLASS) return true;
        if (!bound[p.param]) {
            bind[p.param] = a;
            bound[p.param] = true;
            return true;
        }
        Type *b = &bind[p.param];
        if (type_eq(*b, a)) return true;
        if (is_numeric(*b) && is_numeric(a)) {
            if (numeric_rank(a) > numeric_rank(*b)) *b = a;
            return true;
        }
        return false;
    }
    if (p.kind == TY_OBJECT && p.nargs && a.kind == TY_OBJECT) {
        Type up;
        if (!as_super(a, p.cls, &up)) return true; /* assignability reports it */
        for (unsigned i = 0; i < p.nargs; i++) {
            if (!unify(p.args[i], up.args[i], bind, bound)) return false;
        }
    }
    return true;
}

/* Does t mention type parameter `param`? */
static bool mentions(Type t, unsigned param) {
    if (t.kind == TY_PARAM) return t.param == param;
    for (unsigned i = 0; i < t.nargs; i++) {
        if (mentions(t.args[i], param)) return true;
    }
    return false;
}

static bool method_mentions(const MethodSym *m, unsigned param) {
    if (mentions(m->ret, param)) return true;
    for (size_t i = 0; i < m->param_count; i++) {
        if (mentions(m->params[i], param)) return true;
    }
    return false;
}

/* Binds m's type parameters (from the receiver, or inferred for a static
 * generic method from the target type and the arguments) and substitutes. */
static bool prepare(MethodSym *m, const Type *targs, const Type *args, size_t argc, bool var,
                    const Type *expect, Cand *c) {
    memset(c, 0, sizeof *c);
    c->m = m;
    unsigned tn = m->owner->tparam_count;
    if (tn && !targs) {
        Type *bind = arena_alloc(type_arena, tn * sizeof *bind);
        bool bound[8] = {0};
        if (expect && expect->kind == TY_OBJECT && m->ret.kind == TY_OBJECT) {
            Type up;
            if (as_super(m->ret, expect->cls, &up)) unify(up, *expect, bind, bound);
        }
        for (size_t i = 0; i < argc; i++) {
            if (!var && i >= m->param_count) break;
            if (var && !m->varargs) break;
            if (!unify(param_at(m->params, m, i, var), args[i], bind, bound)) {
                c->infer_failed = c->infer_conflict = true;
                return false;
            }
        }
        for (unsigned i = 0; i < tn; i++) {
            if (bound[i]) continue;
            if (method_mentions(m, i)) {
                c->infer_failed = true;
                return false;
            }
            bind[i] = ty(TY_ERROR); /* unused by this method */
        }
        targs = bind;
    }
    c->targs = targs;
    c->params = m->param_count ? arena_alloc(type_arena, m->param_count * sizeof *c->params) : NULL;
    for (size_t i = 0; i < m->param_count; i++) c->params[i] = subst(m->params[i], targs);
    c->ret = subst(m->ret, targs);
    return true;
}

static bool applicable(const Cand *c, const Type *args, Expr **arg_exprs, size_t argc, bool var) {
    const MethodSym *m = c->m;
    size_t pc = m->param_count;
    if (var) {
        if (!m->varargs || argc + 1 < pc) return false;
    } else if (m->variadic ? argc < pc : argc != pc) {
        return false;
    }
    for (size_t i = 0; i < argc; i++) {
        if (var || i < pc) {
            if (!assignable(args[i], param_at(c->params, m, i, var), arg_exprs[i])) return false;
        } else if (!is_printable(args[i]) && args[i].kind != TY_ERROR) {
            return false;
        }
    }
    return true;
}

/* a is at least as specific as b: each of a's parameters converts to b's. */
static bool more_specific(const Cand *a, const Cand *b, bool var) {
    size_t pa = a->m->param_count, pb = b->m->param_count;
    if (!var) {
        if (pa != pb) return pa > pb;
        for (size_t i = 0; i < pa; i++) {
            if (!assignable(a->params[i], b->params[i], NULL)) return false;
        }
        return true;
    }
    size_t k = pa > pb ? pa : pb;
    for (size_t i = 0; i < k; i++) {
        if (!assignable(param_at(a->params, a->m, i, true), param_at(b->params, b->m, i, true), NULL)) {
            return false;
        }
    }
    return true;
}

typedef Vec(Cand) CandVec;

/* Picks the overload of `name` among `list` for the given arguments, or
 * reports why none fits. Java rules: first without variable arity, then
 * with it; among the applicable candidates, the unique most specific one.
 * `targs` are the receiver's type arguments (NULL: infer them). */
static bool resolve_in(Sema *S, MethodSym **list, size_t n, StrView name, Span sp, const Type *targs,
                       const Type *expect, const Type *args, Expr **arg_exprs, size_t argc, Resolved *out) {
    MethodVec cands = {0};
    CandVec fits = {0};
    bool found = false, infer_failed = false, infer_conflict = false, var = false;
    bool ctor = n && (list[0]->kind == MK_CTOR || list[0]->kind == MK_DEFAULT_CTOR);
    const char *what = ctor ? "constructor" : "method";
    memset(out, 0, sizeof *out);
    for (size_t i = 0; i < n; i++) {
        if (sv_eq(list[i]->name, name)) vec_push(&cands, list[i]);
    }
    for (size_t i = 0; i < argc; i++) {
        if (args[i].kind == TY_ERROR) goto done; /* already reported */
    }
    for (int phase = 0; phase < 2 && fits.len == 0; phase++) {
        var = phase == 1;
        for (size_t i = 0; i < cands.len; i++) {
            Cand c;
            if (var && !cands.items[i]->varargs) continue;
            if (!prepare(cands.items[i], targs, args, argc, var, expect, &c)) {
                if (c.infer_failed) infer_failed = true;
                if (c.infer_conflict) infer_conflict = true;
                continue;
            }
            if (applicable(&c, args, arg_exprs, argc, var)) vec_push(&fits, c);
        }
    }

    if (fits.len >= 1) {
        Vec(size_t) best = {0};
        for (size_t i = 0; i < fits.len; i++) {
            bool beats_all = true;
            for (size_t k = 0; k < fits.len && beats_all; k++) {
                if (k != i && !more_specific(&fits.items[i], &fits.items[k], var)) beats_all = false;
            }
            if (beats_all) vec_push(&best, i);
        }
        if (best.len == 1) {
            const Cand *c = &fits.items[best.items[0]];
            out->m = c->m;
            out->targs = c->targs;
            out->ret = c->ret;
            out->packed = var;
            if (var) out->pack = c->params[c->m->param_count - 1];
            found = true;
        } else {
            StrBuf names = {0};
            for (size_t i = 0; i < fits.len; i++) {
                sb_printf(&names, "%s%s", i ? ", " : "", signature(S, fits.items[i].m));
            }
            error(S, sp, "call to '" SV_FMT "' is ambiguous: %s", SV_ARG(name), names.data);
            sb_free(&names);
        }
        vec_free(&best);
    } else if (infer_conflict) {
        error(S, sp, "cannot infer type arguments for '" SV_FMT "': the arguments and the target type do not "
              "agree on one type", SV_ARG(name));
    } else if (infer_failed && cands.len) {
        error(S, sp, "cannot infer type arguments for '" SV_FMT "'; declare the type of the variable it is "
              "assigned to", SV_ARG(name));
    } else if (cands.len == 1) {
        /* One candidate: say exactly what is wrong. */
        MethodSym *m = cands.items[0];
        Cand c;
        prepare(m, targs, args, argc, m->varargs, expect, &c);
        size_t pc = m->param_count;
        size_t min = m->varargs ? pc - 1 : pc;
        bool count_ok = (m->variadic || m->varargs) ? argc >= min : argc == pc;
        if (!count_ok) {
            error(S, sp, "%s '%s' expects %s%zu argument%s, found %zu", what, signature(S, m),
                  (m->variadic || m->varargs) ? "at least " : "", min, min == 1 ? "" : "s", argc);
        } else {
            for (size_t i = 0; i < argc; i++) {
                bool printable_only = m->variadic && i >= pc;
                Type want = printable_only ? ty(TY_STRING) : param_at(c.params, m, i, m->varargs);
                if (printable_only ? !is_printable(args[i]) : !assignable(args[i], want, arg_exprs[i])) {
                    if (!printable_only) {
                        error(S, arg_exprs[i]->span, "argument %zu of '%s': cannot convert '%s' to '%s'",
                              i + 1, signature(S, m), type_name(args[i]), type_name(want));
                    } else {
                        error(S, arg_exprs[i]->span, "argument %zu of '%s': '%s' cannot be printed",
                              i + 1, signature(S, m), type_name(args[i]));
                    }
                }
            }
        }
    } else {
        StrBuf got = {0}, names = {0};
        for (size_t i = 0; i < argc; i++) sb_printf(&got, "%s%s", i ? ", " : "", type_name(args[i]));
        for (size_t i = 0; i < cands.len && i < 3; i++) {
            sb_printf(&names, "%s%s", i ? ", " : "", signature(S, cands.items[i]));
        }
        if (cands.len > 3) sb_printf(&names, ", ... (%zu in all)", cands.len);
        error(S, sp, "no overload of '" SV_FMT "' accepts (%s); candidates: %s", SV_ARG(name),
              got.data ? got.data : "", names.data ? names.data : "");
        sb_free(&got);
        sb_free(&names);
    }
done:
    vec_free(&cands);
    vec_free(&fits);
    return found;
}

/* Records a variable-arity call on the call or new expression. */
static void note_packing(Expr *e, const Resolved *r) {
    e->packed = r->packed;
    if (r->packed) {
        e->pack = r->pack;
        e->pack_from = r->m->param_count - 1;
    }
}

/* Checks call/new arguments; returns their types (caller frees). */
static Type *check_args(Sema *S, const ExprList *args) {
    Type *types = xmalloc((args->count + 1) * sizeof *types);
    for (size_t i = 0; i < args->count; i++) types[i] = check_value(S, args->items[i]);
    return types;
}

/* this(...): delegation to another constructor of the same class. */
static Type check_this_call(Sema *S, Expr *e) {
    Expr *callee = e->as.call.callee;
    ExprList *args = &e->as.call.args;
    bool ok = S->this_call_ok;
    S->this_call_ok = false;
    if (!ok) error(S, e->span, "call to 'this(...)' must be the first statement in a constructor");
    Type *types = check_args(S, args);
    Resolved r;
    bool found = resolve_in(S, S->cls->ctors, S->cls->ctor_count, S->cls->name, e->span, NULL, NULL, types,
                            args->items, args->count, &r);
    free(types);
    if (!found) return set_type(e, ty(TY_ERROR));
    note_packing(e, &r);
    callee->ref = REF_METHOD;
    callee->sym.method = r.m;
    if (ok) S->method->delegate = r.m;
    return set_type(e, ty(TY_VOID));
}

/* new C(args) */
static Type check_new(Sema *S, Expr *e) {
    const TypeRef *t = e->as.new_obj.type;
    ExprList *args = &e->as.new_obj.args;
    Type ct = ty(TY_ERROR);
    Type bt;
    ClassSym *diamond = NULL;
    if (t->name.count == 1 && builtin_type(t->name.parts[0], &bt)) {
        error(S, t->span, "cannot instantiate builtin type '%s' with 'new'", type_name(bt));
    } else {
        ClassSym *c = lookup_qualname_class(S, &t->name);
        if (c && c->library != LIB_NONE && c->library != LIB_UTIL) {
            error(S, t->span, "'%s' cannot be instantiated", c->qualified);
        } else if (c && c->is_abstract) {
            error(S, t->span, "'%s' is abstract; cannot be instantiated", class_label(c));
        } else if (c && c->library == LIB_UTIL && c->ctor_count == 0) {
            error(S, t->span, "'%s' cannot be instantiated%s", class_label(c),
                  c->static_only ? "; its members are static" : "; use its static factory methods");
        } else if (c && t->diamond) {
            if (c->tparam_count == 0) {
                error(S, t->span, "cannot use '<>' with non-generic class '%s'", class_label(c));
            } else {
                diamond = c; /* inferred with the constructor, below */
            }
        } else {
            ct = resolve_type(S, t);
        }
    }
    Type *types = check_args(S, args);
    Resolved r = {0};
    bool found = false;
    if (diamond) {
        /* new List<>(...): type arguments from the target type and arguments. */
        const Type *expect = S->expect_expr == e ? &S->expect : NULL;
        found = resolve_in(S, diamond->ctors, diamond->ctor_count, diamond->name, t->span, NULL, expect, types,
                           args->items, args->count, &r);
        if (found) ct = ty_generic(diamond, r.targs, diamond->tparam_count);
    } else if (ct.kind == TY_OBJECT) {
        ClassSym *c = ct.cls;
        found = resolve_in(S, c->ctors, c->ctor_count, c->name, t->span, ct.nargs ? ct.args : NULL, NULL, types,
                           args->items, args->count, &r);
        if (found && !check_access(S, c, r.m->modifiers, c->name, t->span)) found = false;
    }
    free(types);
    if (!found) return set_type(e, ty(TY_ERROR));
    note_packing(e, &r);
    e->sym.method = r.m;
    return set_type(e, ct);
}

static bool has_static_method(const ClassSym *c, StrView name) {
    for (size_t i = 0; i < c->method_count; i++) {
        if (sv_eq(c->methods[i]->name, name) && is_static_method(c->methods[i])) return true;
    }
    return false;
}

static Type check_call(Sema *S, Expr *e) {
    Expr *callee = e->as.call.callee;
    ExprList *args = &e->as.call.args;
    if (callee->kind == EXPR_THIS) return check_this_call(S, e);

    /* Receiver first, then arguments (source order). */
    ClassSym *target = NULL;
    const Type *targs = NULL;
    bool through_class = false;
    StrView name = {NULL, 0};
    Span nsp = callee->span;
    if (callee->kind == EXPR_NAME) {
        name = callee->as.name;
        if (has_method(S->cls, name)) {
            target = S->cls;
        } else if (find_local(S, name) || find_field(S->cls, name)) {
            error(S, callee->span, "'" SV_FMT "' is not a method", SV_ARG(name));
        } else {
            error(S, callee->span, "cannot find method '" SV_FMT "' in class '%s'", SV_ARG(name),
                  S->cls->qualified);
        }
    } else if (callee->kind == EXPR_MEMBER) {
        name = callee->as.member.name;
        nsp = callee->as.member.name_span;
        Expr *object = callee->as.member.object;
        Type ot = builtin_type_as_class(S, object) ? object->type : check_expr(S, object);
        ClassSym *oc = (ot.kind == TY_CLASS || ot.kind == TY_OBJECT) ? ot.cls : builtin_class(S, ot);
        if (ot.kind == TY_ERROR) {
            /* reported */
        } else if (!oc) {
            error(S, nsp, "type '%s' has no method '" SV_FMT "'", type_name(ot), SV_ARG(name));
        } else if (!has_method(oc, name)) {
            error(S, nsp, "'%s' has no method '" SV_FMT "'", ot.kind == TY_CLASS ? class_label(oc) : type_name(ot),
                  SV_ARG(name));
        } else if (ot.kind == TY_CLASS && oc->library != LIB_NONE && !has_static_method(oc, name)) {
            error(S, nsp, "cannot call instance method '" SV_FMT "' through class '%s'", SV_ARG(name),
                  class_label(oc));
        } else {
            target = oc;
            through_class = ot.kind == TY_CLASS;
            if (ot.kind == TY_OBJECT && ot.nargs) targs = ot.args;
        }
    } else {
        check_expr(S, callee);
        error(S, callee->span, "expression is not callable");
    }

    Type *types = check_args(S, args);
    Resolved r = {0};
    bool found = false;
    if (target) {
        Span where = callee->kind == EXPR_MEMBER ? nsp : e->span;
        const Type *expect = S->expect_expr == e ? &S->expect : NULL;
        found = resolve_in(S, target->methods, target->method_count, name, where, targs, expect, types,
                           args->items, args->count, &r);
    }
    free(types);
    if (!found) return set_type(e, ty(TY_ERROR));
    MethodSym *m = r.m;

    if (callee->kind == EXPR_NAME && !is_static_method(m) && S->is_static) {
        error(S, callee->span, "cannot call instance method '" SV_FMT "' from a static context",
              SV_ARG(name));
        return set_type(e, ty(TY_ERROR));
    }
    if (through_class && !is_static_method(m)) {
        error(S, nsp, "cannot call instance method '" SV_FMT "' through class '%s'", SV_ARG(name),
              class_label(target));
        return set_type(e, ty(TY_ERROR));
    }
    if (callee->kind == EXPR_MEMBER && !check_access(S, target, m->modifiers, name, nsp)) {
        return set_type(e, ty(TY_ERROR));
    }
    if (target->library == LIB_UTIL && sv_eq_cstr(name, "sort") && r.targs) {
        Type el = r.targs[0];
        if (el.kind == TY_OBJECT && !(el.cls->library == LIB_UTIL && has_method(el.cls, sv_from_cstr("compareTo")))) {
            error(S, nsp, "sort() needs elements with a natural order (Int, Double, String, Date, ...); "
                  "'%s' has none", type_name(el));
            return set_type(e, ty(TY_ERROR));
        }
    }
    note_packing(e, &r);
    if (is_static_method(m) && target->library == LIB_UTIL && target->tparam_count && !target->static_only) {
        e->inst = ty_generic(target, r.targs, target->tparam_count);
    }
    callee->ref = REF_METHOD;
    callee->sym.method = m;
    return set_type(e, r.ret);
}

static Type check_binary(Sema *S, Expr *e) {
    TokenKind op = e->as.binary.op;
    Type l = check_value(S, e->as.binary.lhs);
    Type r = check_value(S, e->as.binary.rhs);
    if (l.kind == TY_ERROR || r.kind == TY_ERROR) return set_type(e, ty(TY_ERROR));

    Type result = ty(TY_ERROR);
    switch (op) {
    case TOK_PLUS:
        if ((l.kind == TY_STRING && is_printable(r)) || (r.kind == TY_STRING && is_printable(l))) {
            /* String + anything printable; a null operand prints "null". */
            result = ty(TY_STRING);
            break;
        }
        /* fall through */
    case TOK_MINUS:
    case TOK_STAR:
    case TOK_SLASH:
        if (is_numeric(l) && is_numeric(r)) result = numeric_rank(l) >= numeric_rank(r) ? l : r;
        break;
    case TOK_PERCENT:
        if (l.kind == TY_INT && r.kind == TY_INT) result = l;
        break;
    case TOK_LT:
    case TOK_GT:
    case TOK_LE:
    case TOK_GE:
        if ((is_numeric(l) && is_numeric(r)) || (l.kind == TY_CHAR && r.kind == TY_CHAR)) {
            result = ty(TY_BOOL);
        }
        break;
    case TOK_EQ:
    case TOK_NE:
        if ((is_numeric(l) && is_numeric(r)) || l.kind == TY_NULL || r.kind == TY_NULL ||
            (l.kind == r.kind && (l.kind == TY_BOOL || l.kind == TY_CHAR || l.kind == TY_STRING)) ||
            (l.kind == TY_OBJECT && r.kind == TY_OBJECT && (is_subtype(l, r) || is_subtype(r, l)))) {
            /* Objects compare by identity, as in Java. */
            result = ty(TY_BOOL);
        }
        break;
    case TOK_AND_AND:
    case TOK_OR_OR:
        if (l.kind == TY_BOOL && r.kind == TY_BOOL) result = ty(TY_BOOL);
        break;
    default: break;
    }
    if (result.kind == TY_ERROR) {
        error(S, e->span, "operator %s cannot be applied to '%s' and '%s'", token_kind_desc(op),
              type_name(l), type_name(r));
    }
    return set_type(e, result);
}

/* `x = v` or `this.x = v` setting a blank final instance field from a
 * constructor of its class that does not delegate with this(...). */
static bool blank_final_init(Sema *S, const Expr *target) {
    const FieldSym *f = target->sym.field;
    const MethodSym *m = S->method;
    if (!m || m->kind != MK_CTOR || m->delegate || f->owner != S->cls) return false;
    if (is_static_field(f) || !f->decl || f->decl->init) return false;
    return target->kind == EXPR_NAME || target->as.member.object->kind == EXPR_THIS;
}

static Type check_assign(Sema *S, Expr *e) {
    Expr *target = e->as.assign.target;
    Type tt = ty(TY_ERROR);
    if (target->kind == EXPR_NAME || target->kind == EXPR_MEMBER) {
        tt = check_expr(S, target);
        if (tt.kind != TY_ERROR) {
            if (target->ref == REF_LOCAL) {
                Local *l = find_local(S, target->as.name);
                if (l && l->is_final) {
                    error(S, target->span, "cannot assign to final variable '" SV_FMT "'",
                          SV_ARG(l->name));
                }
            } else if (target->ref == REF_FIELD) {
                if ((target->sym.field->modifiers & MOD_FINAL) && !blank_final_init(S, target)) {
                    error(S, target->span, "cannot assign to final field '" SV_FMT "'",
                          SV_ARG(target->sym.field->name));
                }
            } else {
                error(S, target->span, "cannot assign to this expression");
                tt = ty(TY_ERROR);
            }
        }
    } else {
        check_expr(S, target);
        error(S, target->span, "cannot assign to this expression");
    }
    Type vt = check_value_to(S, e->as.assign.value, tt);
    check_assignable(S, vt, tt, e->as.assign.value, "");
    return set_type(e, tt);
}

static Type check_expr(Sema *S, Expr *e) {
    switch (e->kind) {
    case EXPR_ERROR: return set_type(e, ty(TY_ERROR));
    case EXPR_INT: return check_int_literal(S, e);
    case EXPR_FLOAT: return check_float_literal(S, e);
    case EXPR_STRING: return set_type(e, ty(TY_STRING));
    case EXPR_CHAR: return check_char_literal(e);
    case EXPR_BOOL: return set_type(e, ty(TY_BOOL));
    case EXPR_NULL: return set_type(e, ty(TY_NULL));
    case EXPR_THIS:
        if (S->is_static) {
            error(S, e->span, "cannot use 'this' in a static context");
            return set_type(e, ty(TY_ERROR));
        }
        return set_type(e, ty_cls(TY_OBJECT, S->cls));
    case EXPR_NAME: return check_name(S, e);
    case EXPR_MEMBER: return check_member(S, e);
    case EXPR_CALL: return check_call(S, e);
    case EXPR_CLASS_LIT:
        error(S, e->span, "'.class' is not supported yet");
        return set_type(e, ty(TY_ERROR));
    case EXPR_INDEX:
        error(S, e->span, "indexing is not supported yet");
        return set_type(e, ty(TY_ERROR));
    case EXPR_NEW: return check_new(S, e);
    case EXPR_UNARY: {
        Type t = check_value(S, e->as.unary.operand);
        if (t.kind == TY_ERROR) return set_type(e, t);
        if (e->as.unary.op == TOK_BANG ? t.kind == TY_BOOL : is_numeric(t)) return set_type(e, t);
        error(S, e->span, "operator %s cannot be applied to '%s'", token_kind_desc(e->as.unary.op),
              type_name(t));
        return set_type(e, ty(TY_ERROR));
    }
    case EXPR_BINARY: return check_binary(S, e);
    case EXPR_ASSIGN: return check_assign(S, e);
    }
    return set_type(e, ty(TY_ERROR));
}

/* ---- Statements ----------------------------------------------------------- */

static void check_stmt(Sema *S, Stmt *s);

static void check_cond(Sema *S, Expr *cond, const char *what) {
    Type t = check_value(S, cond);
    if (t.kind != TY_ERROR && t.kind != TY_BOOL) {
        error(S, cond->span, "%s must be 'Boolean', found '%s'", what, type_name(t));
    }
}

static void declare_local(Sema *S, StrView name, Span sp, Type type, bool is_final) {
    if (find_local(S, name)) {
        error(S, sp, "variable '" SV_FMT "' is already defined in this method", SV_ARG(name));
    }
    Local l = {name, type, is_final};
    vec_push(&S->locals, l);
}

static void check_var(Sema *S, Stmt *s) {
    Type t = resolve_type(S, s->as.var.type);
    s->as.var.resolved = t;
    if (s->as.var.init) {
        Type it = check_value_to(S, s->as.var.init, t);
        check_assignable(S, it, t, s->as.var.init, "");
    }
    declare_local(S, s->as.var.name, s->as.var.name_span, t, s->as.var.is_final);
}

/* for (T x : iterable): iterable is a List, Set, Collection or Iterable. */
static void check_foreach(Sema *S, Stmt *s) {
    Stmt *var = s->as.foreach.var;
    Type it = check_value(S, s->as.foreach.iterable);
    Type t = resolve_type(S, var->as.var.type);
    var->as.var.resolved = t;
    Type up;
    s->as.foreach.elem = ty(TY_ERROR);
    if (it.kind == TY_ERROR) {
        /* reported */
    } else if (!as_super(it, S->iterable_cls, &up)) {
        error(S, s->as.foreach.iterable->span, "for-each needs a List, Set or other Iterable, found '%s'",
              type_name(it));
    } else {
        s->as.foreach.elem = up.args[0];
        if (!assignable(up.args[0], t, NULL)) {
            error(S, var->span, "cannot convert element type '%s' to '%s'", type_name(up.args[0]),
                  type_name(t));
        }
    }
    declare_local(S, var->as.var.name, var->as.var.name_span, t, var->as.var.is_final);
    check_stmt(S, s->as.foreach.body);
}

static void check_stmt(Sema *S, Stmt *s) {
    size_t mark = S->locals.len;
    switch (s->kind) {
    case STMT_BLOCK:
        for (size_t i = 0; i < s->as.block.count; i++) check_stmt(S, s->as.block.items[i]);
        S->locals.len = mark;
        break;
    case STMT_VAR: check_var(S, s); break;
    case STMT_EXPR: check_expr(S, s->as.expr); break;
    case STMT_IF:
        check_cond(S, s->as.if_.cond, "condition");
        check_stmt(S, s->as.if_.then_branch);
        S->locals.len = mark;
        if (s->as.if_.else_branch) {
            check_stmt(S, s->as.if_.else_branch);
            S->locals.len = mark;
        }
        break;
    case STMT_WHILE:
        check_cond(S, s->as.while_.cond, "condition");
        check_stmt(S, s->as.while_.body);
        S->locals.len = mark;
        break;
    case STMT_FOR:
        if (s->as.for_.init) check_stmt(S, s->as.for_.init);
        if (s->as.for_.cond) check_cond(S, s->as.for_.cond, "condition");
        if (s->as.for_.update) check_expr(S, s->as.for_.update);
        check_stmt(S, s->as.for_.body);
        S->locals.len = mark;
        break;
    case STMT_FOREACH: check_foreach(S, s); S->locals.len = mark; break;
    case STMT_RETURN: {
        Type ret = S->method->ret;
        if (s->as.ret) {
            Type t = check_value_to(S, s->as.ret, ret);
            if (ret.kind == TY_VOID) {
                error(S, s->as.ret->span, "cannot return a value from a void method");
            } else {
                check_assignable(S, t, ret, s->as.ret, " in return");
            }
        } else if (ret.kind != TY_VOID && ret.kind != TY_ERROR) {
            error(S, s->span, "missing return value (method returns '%s')", type_name(ret));
        }
        break;
    }
    }
}

static bool is_true_literal(const Expr *e) { return e && e->kind == EXPR_BOOL && e->as.boolean; }

/* Conservative: does every path through s end in a return? */
static bool always_returns(const Stmt *s) {
    switch (s->kind) {
    case STMT_RETURN: return true;
    case STMT_BLOCK:
        for (size_t i = 0; i < s->as.block.count; i++) {
            if (always_returns(s->as.block.items[i])) return true;
        }
        return false;
    case STMT_IF:
        return s->as.if_.else_branch && always_returns(s->as.if_.then_branch) &&
               always_returns(s->as.if_.else_branch);
    case STMT_WHILE: return is_true_literal(s->as.while_.cond); /* no 'break' in Coil yet */
    case STMT_FOR: return !s->as.for_.cond || is_true_literal(s->as.for_.cond);
    default: return false;
    }
}

/* ---- Declarations --------------------------------------------------------- */

static ClassSym *make_library_class(Sema *S, const char *name, const char *qualified, LibraryKind kind) {
    ClassSym *c = ZNEW(S, ClassSym);
    c->name = sv_from_cstr(name);
    c->qualified = qualified;
    c->package = "coil";
    c->library = kind;
    c->is_public = true;
    return c;
}

static ClassSym *make_logger_class(Sema *S) {
    ClassSym *c = make_library_class(S, "Logger", "coil.Logger", LIB_LOGGER);
    c->cpp_name = "::coil::Logger";
    static const char *const levels[] = {"debug", "info", "warn", "error"};
    size_t n = sizeof levels / sizeof levels[0];
    c->methods = arena_alloc(S->arena, n * sizeof *c->methods);
    c->method_count = n;
    for (size_t i = 0; i < n; i++) {
        MethodSym *m = ZNEW(S, MethodSym);
        m->name = sv_from_cstr(levels[i]);
        m->ret = ty(TY_VOID);
        m->params = arena_alloc(S->arena, sizeof *m->params);
        m->params[0] = ty(TY_STRING);
        m->param_count = 1;
        m->modifiers = MOD_PUBLIC;
        m->variadic = true; /* SLF4J-style: info("{} of {}", a, b) */
        m->owner = c;
        c->methods[i] = m;
    }
    return c;
}

/* ---- coil.util ------------------------------------------------------------- */
/* The collection classes, declared as Coil signatures. Their C++ classes
 * live in runtime/include/coil/util/collections.hpp, with the same method
 * names; C++ overloading picks among library overloads. */

static const char *const iterable_members[] = {
    "String toString()", "Int hashCode()", "Boolean equals(Iterable<T>)", NULL,
};
static const char *const collection_members[] = {
    "Int size()", "Boolean isEmpty()", "Boolean contains(T)",
    "String toString()", "Int hashCode()", "Boolean equals(Collection<T>)", NULL,
};
static const char *const list_members[] = {
    "List()", "List(Collection<T>)",
    "Int size()", "Boolean isEmpty()", "T get(Int)", "T set(Int, T)", "Boolean add(T)", "void add(Int, T)",
    "T remove(Int)", "Boolean contains(T)", "Int indexOf(T)", "Int lastIndexOf(T)", "void clear()",
    "Boolean addAll(Collection<T>)", "List<T> subList(Int, Int)", "void sort()",
    "String toString()", "Int hashCode()", "Boolean equals(List<T>)",
    "static List<T> of(T...)", NULL,
};
static const char *const set_members[] = {
    "Set()", "Set(Collection<T>)",
    "Int size()", "Boolean isEmpty()", "Boolean add(T)", "Boolean remove(T)", "Boolean contains(T)",
    "void clear()", "Boolean addAll(Collection<T>)",
    "String toString()", "Int hashCode()", "Boolean equals(Set<T>)",
    "static Set<T> of(T...)", NULL,
};
static const char *const map_members[] = {
    "Map()", "Map(Map<K, V>)",
    "Int size()", "Boolean isEmpty()", "V get(K)", "V getOrDefault(K, V)", "V put(K, V)",
    "V putIfAbsent(K, V)", "V remove(K)", "Boolean containsKey(K)", "Boolean containsValue(V)",
    "Set<K> keySet()", "Collection<V> values()", "Set<Map.Entry<K, V>> entrySet()", "void clear()",
    "void putAll(Map<K, V>)", "String toString()", "Int hashCode()", "Boolean equals(Map<K, V>)", NULL,
};
static const char *const entry_members[] = {
    "K getKey()", "V getValue()", "String toString()", "Int hashCode()", "Boolean equals(Map.Entry<K, V>)",
    NULL,
};

static const char *const math_members[] = {
    "static Int abs(Int)", "static Float abs(Float)", "static Double abs(Double)",
    "static Int min(Int, Int)", "static Float min(Float, Float)", "static Double min(Double, Double)",
    "static Int max(Int, Int)", "static Float max(Float, Float)", "static Double max(Double, Double)",
    "static Double pow(Double, Double)", "static Double sqrt(Double)", "static Double floor(Double)",
    "static Double ceil(Double)", "static Int round(Double)", NULL,
};
static const char *const math_fields[] = {"Double PI", "Double E", NULL};

static const char *const objects_members[] = {
    "static Boolean equals(T, T)", "static Int hash(Object...)", "static Int hashCode(T)",
    "static T requireNonNull(T)", "static T requireNonNull(T, String)", "static Boolean isNull(T)",
    "static Boolean nonNull(T)", "static String toString(T)", "static String toString(T, String)", NULL,
};

static const char *const random_members[] = {
    "Random()", "Random(Int)",
    "Int nextInt()", "Int nextInt(Int)", "Int nextInt(Int, Int)", "Double nextDouble()", "Boolean nextBoolean()",
    "void setSeed(Int)", "String toString()", "Int hashCode()", "Boolean equals(Random)", NULL,
};

static const char *const uuid_members[] = {
    "static UUID randomUUID()", "static UUID fromString(String)",
    "String toString()", "Int hashCode()", "Boolean equals(UUID)", "Int compareTo(UUID)", NULL,
};

/* java.time: LocalDate, LocalDateTime, Instant, Duration
 * (runtime/include/coil/util/time.hpp). */
static const char *const date_members[] = {
    "static Date now()", "static Date of(Int, Int, Int)", "static Date parse(String)", "static Date ofEpochDay(Int)",
    "Int getYear()", "Int getMonthValue()", "Int getDayOfMonth()", "Int getDayOfYear()", "String getDayOfWeek()",
    "Int lengthOfMonth()", "Int lengthOfYear()", "Boolean isLeapYear()", "Int toEpochDay()",
    "Date plusDays(Int)", "Date plusWeeks(Int)", "Date plusMonths(Int)", "Date plusYears(Int)", "Date minusDays(Int)", "Date minusWeeks(Int)", "Date minusMonths(Int)", "Date minusYears(Int)",
    "DateTime atStartOfDay()", "DateTime atTime(Int, Int)", "DateTime atTime(Int, Int, Int)",
    "Boolean isBefore(Date)", "Boolean isAfter(Date)", "Int compareTo(Date)", "String format(String)",
    "String toString()", "Int hashCode()", "Boolean equals(Date)", NULL,
};
static const char *const datetime_members[] = {
    "static DateTime now()", "static DateTime of(Int, Int, Int, Int, Int)",
    "static DateTime of(Int, Int, Int, Int, Int, Int)", "static DateTime of(Int, Int, Int, Int, Int, Int, Int)",
    "static DateTime parse(String)",
    "Int getYear()", "Int getMonthValue()", "Int getDayOfMonth()", "Int getDayOfYear()", "String getDayOfWeek()",
    "Int getHour()", "Int getMinute()", "Int getSecond()", "Int getNano()",
    "DateTime plusYears(Int)", "DateTime plusMonths(Int)", "DateTime plusWeeks(Int)", "DateTime plusDays(Int)", "DateTime plusHours(Int)", "DateTime plusMinutes(Int)", "DateTime plusSeconds(Int)", "DateTime plusNanos(Int)", "DateTime minusYears(Int)", "DateTime minusMonths(Int)", "DateTime minusWeeks(Int)", "DateTime minusDays(Int)", "DateTime minusHours(Int)", "DateTime minusMinutes(Int)", "DateTime minusSeconds(Int)", "DateTime minusNanos(Int)",
    "DateTime plus(Duration)", "DateTime minus(Duration)", "Date toDate()",
    "Boolean isBefore(DateTime)", "Boolean isAfter(DateTime)", "Int compareTo(DateTime)", "String format(String)",
    "String toString()", "Int hashCode()", "Boolean equals(DateTime)", NULL,
};
static const char *const instant_members[] = {
    "static Instant now()", "static Instant ofEpochMilli(Int)", "static Instant ofEpochSecond(Int)",
    "static Instant ofEpochSecond(Int, Int)", "static Instant parse(String)",
    "Int toEpochMilli()", "Int getEpochSecond()", "Int getNano()",
    "Instant plus(Duration)", "Instant minus(Duration)", "Instant plusSeconds(Int)", "Instant plusMillis(Int)",
    "Instant plusNanos(Int)", "Instant minusSeconds(Int)", "Instant minusMillis(Int)", "Instant minusNanos(Int)",
    "Boolean isBefore(Instant)", "Boolean isAfter(Instant)", "Int compareTo(Instant)",
    "String toString()", "Int hashCode()", "Boolean equals(Instant)", NULL,
};
static const char *const instant_fields[] = {"Instant EPOCH", NULL};
static const char *const duration_members[] = {
    "static Duration ofDays(Int)", "static Duration ofHours(Int)", "static Duration ofMinutes(Int)",
    "static Duration ofSeconds(Int)", "static Duration ofSeconds(Int, Int)", "static Duration ofMillis(Int)",
    "static Duration ofNanos(Int)", "static Duration between(Instant, Instant)",
    "static Duration between(DateTime, DateTime)",
    "Int toDays()", "Int toHours()", "Int toMinutes()", "Int toSeconds()", "Int toMillis()", "Int toNanos()",
    "Int getSeconds()", "Int getNano()",
    "Duration plus(Duration)", "Duration minus(Duration)", "Duration multipliedBy(Int)", "Duration negated()",
    "Duration abs()", "Boolean isZero()", "Boolean isNegative()",
    "Int compareTo(Duration)", "String toString()", "Int hashCode()", "Boolean equals(Duration)", NULL,
};
static const char *const duration_fields[] = {"Duration ZERO", NULL};

typedef struct {
    const char *display, *name, *qualified, *cpp;
    const char *tparams[2];
    unsigned tparam_count;
    const char *super;
    bool is_abstract;
    const char *const *members;
    bool static_only;
    const char *const *fields; /* static final constants: "Double PI" */
} LibDef;

static const LibDef util_defs[] = {
    {"Iterable", "Iterable", "coil.util.Iterable", "::coil::util::Iterable", {"T"}, 1, NULL, true, iterable_members, false, NULL},
    {"Collection", "Collection", "coil.util.Collection", "::coil::util::Collection", {"T"}, 1, "Iterable<T>", true,
     collection_members, false, NULL},
    {"List", "List", "coil.util.List", "::coil::util::List", {"T"}, 1, "Collection<T>", false, list_members, false, NULL},
    {"Set", "Set", "coil.util.Set", "::coil::util::Set", {"T"}, 1, "Collection<T>", false, set_members, false, NULL},
    {"Map", "Map", "coil.util.Map", "::coil::util::Map", {"K", "V"}, 2, NULL, false, map_members, false, NULL},
    {"Map.Entry", "Entry", "coil.util.Map.Entry", "::coil::util::MapEntry", {"K", "V"}, 2, NULL, true,
     entry_members, false, NULL},
    {"Math", "Math", "coil.util.Math", "::coil::util::Math", {0}, 0, NULL, false, math_members, true, math_fields},
    {"Objects", "Objects", "coil.util.Objects", "::coil::util::Objects", {"T"}, 1, NULL, false, objects_members,
     true, NULL},
    {"Random", "Random", "coil.util.Random", "::coil::util::Random", {0}, 0, NULL, false, random_members, false, NULL},
    {"UUID", "UUID", "coil.util.UUID", "::coil::util::UUID", {0}, 0, NULL, false, uuid_members, false, NULL},
    {"Date", "Date", "coil.util.Date", "::coil::util::Date", {0}, 0, NULL, false, date_members, false, NULL},
    {"DateTime", "DateTime", "coil.util.DateTime", "::coil::util::DateTime", {0}, 0, NULL, false, datetime_members,
     false, NULL},
    {"Instant", "Instant", "coil.util.Instant", "::coil::util::Instant", {0}, 0, NULL, false, instant_members, false,
     instant_fields},
    {"Duration", "Duration", "coil.util.Duration", "::coil::util::Duration", {0}, 0, NULL, false, duration_members,
     false, duration_fields},
};

/* Methods of the builtin types (java.lang's String, Long, Double, ...). The
 * C++ side (runtime/include/coil/lang/builtins.hpp) takes the receiver as a
 * first argument: "s".length() -> StringOps::length("s"). */
static const char *const string_members[] = {
    "Int length()", "Char charAt(Int)", "String substring(Int)", "String substring(Int, Int)",
    "Int indexOf(String)", "Int indexOf(Char)", "Int indexOf(String, Int)", "Int indexOf(Char, Int)",
    "Int lastIndexOf(String)", "Int lastIndexOf(Char)",
    "Boolean contains(String)", "Boolean startsWith(String)", "Boolean endsWith(String)",
    "String toUpperCase()", "String toLowerCase()", "String trim()", "String strip()",
    "Boolean isEmpty()", "Boolean isBlank()", "String repeat(Int)",
    "String replace(String, String)", "String replace(Char, Char)", "List<String> split(String)",
    "Boolean equals(String)", "Boolean equalsIgnoreCase(String)", "Int compareTo(String)",
    "Int hashCode()", "String toString()",
    "static String join(String, String...)", "static String join(String, Iterable<String>)",
    "static String valueOf(T)", "static String format(String, Object...)", NULL,
};
static const char *const int_members[] = {
    "static Int parseInt(String)", "static Int compare(Int, Int)",
    "Int compareTo(Int)", "Boolean equals(Int)", "Int hashCode()", "String toString()", NULL,
};
static const char *const int_fields[] = {"Int MAX_VALUE", "Int MIN_VALUE", NULL};
static const char *const double_members[] = {
    "static Double parseDouble(String)", "static Int compare(Double, Double)",
    "Boolean isNaN()", "Boolean isInfinite()",
    "Int compareTo(Double)", "Boolean equals(Double)", "Int hashCode()", "String toString()", NULL,
};
static const char *const double_fields[] = {
    "Double MAX_VALUE", "Double MIN_VALUE", "Double POSITIVE_INFINITY", "Double NEGATIVE_INFINITY", "Double NaN",
    NULL,
};
static const char *const float_members[] = {
    "static Float parseFloat(String)", "static Int compare(Float, Float)",
    "Boolean isNaN()", "Boolean isInfinite()",
    "Int compareTo(Float)", "Boolean equals(Float)", "Int hashCode()", "String toString()", NULL,
};
static const char *const float_fields[] = {"Float MAX_VALUE", "Float MIN_VALUE", NULL};
static const char *const boolean_members[] = {
    "static Boolean parseBoolean(String)", "static Int compare(Boolean, Boolean)",
    "Int compareTo(Boolean)", "Boolean equals(Boolean)", "Int hashCode()", "String toString()", NULL,
};
static const char *const char_members[] = {
    "static Boolean isDigit(Char)", "static Boolean isLetter(Char)", "static Boolean isLetterOrDigit(Char)",
    "static Boolean isWhitespace(Char)", "static Boolean isUpperCase(Char)", "static Boolean isLowerCase(Char)",
    "static Char toUpperCase(Char)", "static Char toLowerCase(Char)", "static Int compare(Char, Char)",
    "Int compareTo(Char)", "Boolean equals(Char)", "Int hashCode()", "String toString()", NULL,
};

static const LibDef builtin_defs[] = {
    {"String", "String", "String", "::coil::lang::StringOps", {"T"}, 1, NULL, false, string_members, true, NULL},
    {"Int", "Int", "Int", "::coil::lang::IntOps", {0}, 0, NULL, false, int_members, true, int_fields},
    {"Double", "Double", "Double", "::coil::lang::DoubleOps", {0}, 0, NULL, false, double_members, true,
     double_fields},
    {"Float", "Float", "Float", "::coil::lang::FloatOps", {0}, 0, NULL, false, float_members, true, float_fields},
    {"Boolean", "Boolean", "Boolean", "::coil::lang::BooleanOps", {0}, 0, NULL, false, boolean_members, true,
     NULL},
    {"Char", "Char", "Char", "::coil::lang::CharOps", {0}, 0, NULL, false, char_members, true, NULL},
};

typedef struct {
    Sema *S;
    ClassSym *owner;
    const char *p;
} SigParser;

static void sig_ws(SigParser *sp) {
    while (*sp->p == ' ') sp->p++;
}

static bool sig_ident_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.';
}

static StrView sig_word(SigParser *sp) {
    sig_ws(sp);
    StrView w = {sp->p, 0};
    /* '.' continues a name only before a letter: Map.Entry, but not T... */
    while (sig_ident_char(sp->p[w.len]) && !(sp->p[w.len] == '.' && sp->p[w.len + 1] == '.')) w.len++;
    sp->p += w.len;
    return w;
}

static Type sig_type(SigParser *sp) {
    StrView w = sig_word(sp);
    Type t;
    for (unsigned i = 0; i < sp->owner->tparam_count; i++) {
        if (sv_eq_cstr(w, sp->owner->tparams[i])) {
            t = ty_cls(TY_PARAM, sp->owner);
            t.param = i;
            return t;
        }
    }
    if (sv_eq_cstr(w, "void")) return ty(TY_VOID);
    if (builtin_type(w, &t)) return t;
    ClassSym *c = NULL;
    for (size_t i = 0; i < sp->S->libs.len && !c; i++) {
        ClassSym *l = sp->S->libs.items[i];
        if (l->display && sv_eq_cstr(w, l->display)) c = l;
    }
    if (!c) {
        fprintf(stderr, "coil: internal error: unknown type '%.*s' in library signature\n", (int)w.len, w.ptr);
        abort();
    }
    Type args[8];
    unsigned n = 0;
    sig_ws(sp);
    if (*sp->p == '<') {
        sp->p++;
        do {
            args[n++] = sig_type(sp);
            sig_ws(sp);
        } while (*sp->p == ',' && sp->p++);
        sp->p++; /* '>' */
    }
    return ty_generic(c, args, n);
}

/* "static List<T> of(T...)", "T get(Int)", "List(Collection<T>)" */
static MethodSym *sig_method(Sema *S, ClassSym *owner, const char *sig) {
    SigParser sp = {S, owner, sig};
    MethodSym *m = ZNEW(S, MethodSym);
    m->owner = owner;
    m->modifiers = MOD_PUBLIC;
    m->kind = MK_USER;
    if (strncmp(sig, "static ", 7) == 0) {
        m->modifiers |= MOD_STATIC;
        sp.p += 7;
    }
    const char *save = sp.p;
    StrView first = sig_word(&sp);
    sig_ws(&sp);
    if (*sp.p == '(' && sv_eq(first, owner->name)) {
        /* A constructor "returns" its class (List<T>), so `new List<>(...)`
         * infers T like a generic method does. */
        Type self[8];
        for (unsigned i = 0; i < owner->tparam_count; i++) {
            self[i] = ty_cls(TY_PARAM, owner);
            self[i].param = i;
        }
        m->kind = MK_CTOR;
        m->name = owner->name;
        m->ret = ty_generic(owner, self, owner->tparam_count);
    } else {
        sp.p = save;
        m->ret = sig_type(&sp);
        StrView name = sig_word(&sp);
        m->name.ptr = arena_strndup(S->arena, name.ptr, name.len);
        m->name.len = name.len;
        sig_ws(&sp);
    }
    sp.p++; /* '(' */
    Type params[24];
    size_t n = 0;
    sig_ws(&sp);
    while (*sp.p && *sp.p != ')') {
        if (strncmp(sp.p, "Object...", 9) == 0) {
            /* Java's Object...: any further values (printable/hashable), passed
             * to a C++ variadic template. */
            sp.p += 9;
            m->variadic = true;
            break;
        }
        params[n] = sig_type(&sp);
        sig_ws(&sp);
        if (strncmp(sp.p, "...", 3) == 0) {
            sp.p += 3;
            m->varargs = true;
            params[n] = ty_generic(S->list_cls, &params[n], 1);
        }
        n++;
        sig_ws(&sp);
        if (*sp.p == ',') sp.p++;
        sig_ws(&sp);
    }
    m->param_count = n;
    m->params = n ? arena_memdup(S->arena, params, n * sizeof *params) : NULL;
    return m;
}

/* "Double PI": a public static final constant of a library class. */
static FieldSym *sig_field(Sema *S, ClassSym *owner, const char *sig, size_t index) {
    SigParser sp = {S, owner, sig};
    FieldSym *f = ZNEW(S, FieldSym);
    f->type = sig_type(&sp);
    StrView name = sig_word(&sp);
    f->name.ptr = arena_strndup(S->arena, name.ptr, name.len);
    f->name.len = name.len;
    f->modifiers = MOD_PUBLIC | MOD_STATIC | MOD_FINAL;
    f->owner = owner;
    f->index = index;
    return f;
}

static void make_lib_classes(Sema *S, const LibDef *defs, size_t n, LibraryKind kind) {
    ClassSym *cls[32];
    if (n > 32) abort(); /* raise the bound */
    for (size_t i = 0; i < n; i++) {
        const LibDef *d = &defs[i];
        ClassSym *c = make_library_class(S, d->name, d->qualified, kind);
        c->package = kind == LIB_UTIL ? "coil.util" : "coil";
        c->display = d->display;
        c->cpp_name = d->cpp;
        c->tparams = d->tparams;
        c->tparam_count = d->tparam_count;
        c->is_abstract = d->is_abstract;
        c->static_only = d->static_only;
        Type bt;
        if (kind == LIB_BUILTIN && builtin_type(c->name, &bt)) {
            S->builtin_cls[bt.kind] = c; /* not importable: reached through the type */
        } else {
            vec_push(&S->libs, c);
        }
        cls[i] = c;
        if (strcmp(d->display, "List") == 0) S->list_cls = c;
        if (strcmp(d->display, "Set") == 0) S->set_cls = c;
        if (strcmp(d->display, "Map") == 0) S->map_cls = c;
        if (strcmp(d->display, "Iterable") == 0) S->iterable_cls = c;
    }
    for (size_t i = 0; i < n; i++) {
        const LibDef *d = &defs[i];
        ClassSym *c = cls[i];
        if (d->fields) {
            size_t k = 0;
            while (d->fields[k]) k++;
            c->fields = arena_alloc(S->arena, k * sizeof *c->fields);
            c->field_count = k;
            for (size_t j = 0; j < k; j++) c->fields[j] = sig_field(S, c, d->fields[j], j);
        }
        if (d->super) {
            SigParser sp = {S, c, d->super};
            c->supers = ZNEW(S, Type);
            c->supers[0] = sig_type(&sp);
            c->super_count = 1;
        }
        MethodVec methods = {0}, ctors = {0};
        for (const char *const *m = d->members; *m; m++) {
            MethodSym *ms = sig_method(S, c, *m);
            if (ms->kind == MK_CTOR) {
                vec_push(&ctors, ms);
            } else {
                vec_push(&methods, ms);
            }
        }
        if (c == S->map_cls) {
            /* Map.of(k1, v1, ..., kn, vn) for up to 10 pairs, as in Java. */
            for (int pairs = 0; pairs <= 10; pairs++) {
                StrBuf sig = {0};
                sb_append(&sig, "static Map<K, V> of(");
                for (int k = 0; k < pairs; k++) sb_append(&sig, k ? ", K, V" : "K, V");
                sb_append(&sig, ")");
                vec_push(&methods, sig_method(S, c, arena_strdup(S->arena, sig.data)));
                sb_free(&sig);
            }
        }
        c->methods = arena_memdup(S->arena, methods.items, methods.len * sizeof *methods.items);
        c->method_count = methods.len;
        c->ctors = arena_memdup(S->arena, ctors.items, ctors.len * sizeof *ctors.items);
        c->ctor_count = ctors.len;
        vec_free(&methods);
        vec_free(&ctors);
    }
}

static Span start_of_file(void) {
    Span s = {0, 0};
    return s;
}

/* Pass 1: packages, headers and class symbols for one file. */
static void declare_file(Sema *S, FileScope *f) {
    S->file = f;
    const CompilationUnit *u = f->unit;

    /* Package from the directory, file stem from the name. */
    const char *slash = strrchr(f->rel_path, '/');
    StrBuf pkg = {0};
    if (slash) {
        for (const char *c = f->rel_path; c < slash; c++) sb_append_n(&pkg, *c == '/' ? "." : c, 1);
    }
    f->package = arena_strdup(S->arena, pkg.data ? pkg.data : "");
    sb_free(&pkg);
    const char *base = slash ? slash + 1 : f->rel_path;
    f->stem.ptr = base;
    f->stem.len = strlen(base) - 3; /* ".cl" */

    if (f->package[0] == '\0') {
        error(S, start_of_file(), "source files must be inside a package directory under src/");
    } else if (strcmp(f->package, "coil") == 0 || strncmp(f->package, "coil.", 5) == 0) {
        error(S, start_of_file(), "package '%s' is reserved for the Coil library", f->package);
    }

    StrView entry_class = {NULL, 0};
    if (u->header_kind == HEADER_NONE) {
        if (f->package[0]) error(S, start_of_file(), "missing 'module %s;' declaration", f->package);
    } else {
        const QualName *h = &u->header;
        size_t pkg_parts = h->count;
        if (u->header_kind == HEADER_ENTRY) {
            S->saw_entry_header = true;
            if (h->count < 2) {
                error(S, h->span, "entry must name a class in a package: 'entry %s.%s;'",
                      f->package[0] ? f->package : "<package>", qualname_str(S, h));
                pkg_parts = 0;
            } else {
                pkg_parts = h->count - 1;
                entry_class = h->parts[h->count - 1];
            }
        }
        if (pkg_parts && f->package[0]) {
            QualName p = *h;
            p.count = pkg_parts;
            const char *declared = qualname_str(S, &p);
            if (strcmp(declared, f->package) != 0) {
                error(S, h->span, "package '%s' does not match the file's directory 'src/%s'",
                      declared, slash ? arena_strndup(S->arena, f->rel_path, (size_t)(slash - f->rel_path)) : "");
            }
        }
    }

    for (size_t i = 0; i < u->class_count; i++) {
        const ClassDecl *d = &u->classes[i];
        ClassSym *c = ZNEW(S, ClassSym);
        c->name = d->name;
        c->package = f->package;
        StrBuf q = {0};
        sb_printf(&q, "%s%s" SV_FMT, f->package, f->package[0] ? "." : "", SV_ARG(d->name));
        c->qualified = arena_strdup(S->arena, q.data);
        sb_free(&q);
        c->decl = d;
        c->file = f;
        c->src = u->src;
        c->is_public = (d->modifiers & MOD_PUBLIC) != 0;

        Type bt;
        if (builtin_type(d->name, &bt)) {
            error(S, d->name_span, "class name '" SV_FMT "' clashes with the builtin type",
                  SV_ARG(d->name));
        }
        if (d->modifiers & MOD_STATIC) error(S, d->name_span, "a class cannot be 'static'");
        if (d->modifiers & (MOD_PRIVATE | MOD_PROTECTED)) {
            error(S, d->name_span, "a top-level class cannot be private or protected");
        }
        if (c->is_public && !sv_eq(d->name, f->stem)) {
            error(S, d->name_span, "public class '" SV_FMT "' must be declared in a file named '" SV_FMT ".cl'",
                  SV_ARG(d->name), SV_ARG(d->name));
        }
        ClassSym *dup = find_class(S, c->qualified);
        if (dup && dup->decl) {
            error(S, d->name_span, "duplicate class '%s' (also declared in src/%s)", c->qualified,
                  dup->file->rel_path);
            continue;
        }
        vec_push(&S->classes, c);

        if (entry_class.ptr && sv_eq(entry_class, d->name)) {
            if (S->entry) {
                error(S, u->header_span, "multiple entry classes ('%s' is already the entry)",
                      S->entry->qualified);
            } else {
                S->entry = c;
            }
            entry_class.ptr = NULL;
        }
    }
    if (entry_class.ptr) {
        error(S, u->header.span, "entry class '" SV_FMT "' is not declared in this file",
              SV_ARG(entry_class));
    }
}

/* Pass 2: imports of one file. */
static void resolve_imports(Sema *S, FileScope *f) {
    S->file = f;
    const CompilationUnit *u = f->unit;
    Vec(ImportBinding) list = {0};
    for (size_t i = 0; i < u->import_count; i++) {
        const Import *imp = &u->imports[i];
        const char *q = qualname_str(S, &imp->name);
        ClassSym *c = find_class(S, q);
        if (!c) {
            bool is_pkg = false;
            size_t n = strlen(q);
            for (size_t k = 0; k < S->classes.len; k++) {
                const char *p = S->classes.items[k]->package;
                if (strncmp(p, q, n) == 0 && (p[n] == '\0' || p[n] == '.')) is_pkg = true;
            }
            if (is_pkg) {
                error(S, imp->name.span, "'%s' is a package; import a class from it", q);
            } else {
                error(S, imp->name.span, "cannot find class '%s'", q);
            }
            continue;
        }
        if (c->library == LIB_NONE && !c->is_public && strcmp(c->package, f->package) != 0) {
            error(S, imp->name.span, "class '%s' is not public in package '%s'", q, c->package);
            continue;
        }
        bool clash = false;
        for (size_t k = 0; k < list.len; k++) {
            if (sv_eq(list.items[k].name, c->name)) {
                if (list.items[k].cls == c) {
                    error(S, imp->span, "duplicate import of '%s'", q);
                } else {
                    error(S, imp->span, "'" SV_FMT "' is already imported from '%s'", SV_ARG(c->name),
                          list.items[k].cls->qualified);
                }
                clash = true;
            }
        }
        for (size_t k = 0; k < u->class_count && !clash; k++) {
            if (sv_eq(u->classes[k].name, c->name) && strcmp(c->package, f->package) != 0) {
                error(S, imp->span, "import of '%s' clashes with class '" SV_FMT "' declared in this file",
                      q, SV_ARG(c->name));
                clash = true;
            }
        }
        if (clash) continue;
        ImportBinding b = {c->name, c};
        vec_push(&list, b);
    }
    f->imports = arena_memdup(S->arena, list.items, list.len * sizeof *list.items);
    f->import_count = list.len;
    vec_free(&list);
}

/* Resolves an annotation. Returns the library kind, or LIB_NONE after an error. */
static LibraryKind resolve_annotation(Sema *S, const Annotation *a) {
    ClassSym *c = lookup_qualname_class(S, &a->name);
    const char *name = qualname_str(S, &a->name);
    if (!c) {
        if (strcmp(name, "Logger") == 0 || strcmp(name, "Getter") == 0 || strcmp(name, "Setter") == 0) {
            error(S, a->span, "cannot find annotation '@%s' (missing 'import coil.%s;'?)", name, name);
        } else {
            error(S, a->span, "cannot find annotation '@%s'", name);
        }
        return LIB_NONE;
    }
    if (c->library == LIB_NONE || c->library == LIB_ACCESS_LEVEL) {
        error(S, a->span, "'%s' is not an annotation", c->qualified);
        return LIB_NONE;
    }
    return c->library;
}

/* What @Getter / @Setter asked for on a class or field. */
typedef struct {
    bool on;
    bool none;       /* AccessLevel.NONE: generate nothing */
    unsigned access; /* MOD_PUBLIC, MOD_PROTECTED, MOD_PRIVATE, or 0 (package) */
} AccessorSpec;

/* "a.b.c" for a chain of names, or NULL. */
static const char *expr_path(Sema *S, const Expr *e) {
    if (e->kind == EXPR_NAME) return arena_strndup(S->arena, e->as.name.ptr, e->as.name.len);
    if (e->kind != EXPR_MEMBER) return NULL;
    const char *head = expr_path(S, e->as.member.object);
    if (!head) return NULL;
    StrBuf b = {0};
    sb_printf(&b, "%s." SV_FMT, head, SV_ARG(e->as.member.name));
    char *s = arena_strdup(S->arena, b.data);
    sb_free(&b);
    return s;
}

/* @Getter, @Getter(AccessLevel.X) or @Getter(value = AccessLevel.X). */
static AccessorSpec accessor_spec(Sema *S, const Annotation *a, LibraryKind kind) {
    AccessorSpec spec = {true, false, MOD_PUBLIC};
    const char *an = kind == LIB_GETTER ? "Getter" : "Setter";
    if (a->arg_count == 0) return spec;
    if (a->arg_count > 1 || (a->args[0].name.len && !sv_eq_cstr(a->args[0].name, "value"))) {
        error(S, a->span, "@%s takes one argument: an access level such as AccessLevel.PRIVATE", an);
        return spec;
    }
    const Expr *v = a->args[0].value;
    const char *owner = v->kind == EXPR_MEMBER ? expr_path(S, v->as.member.object) : NULL;
    ClassSym *c = NULL;
    if (owner) c = strchr(owner, '.') ? find_class(S, owner) : lookup_class_name(S, S->file, sv_from_cstr(owner));
    if (!c && owner && strcmp(owner, "AccessLevel") == 0) {
        error(S, v->as.member.object->span,
              "cannot find symbol 'AccessLevel' (missing 'import coil.AccessLevel;'?)");
        return spec;
    }
    if (!c || c->library != LIB_ACCESS_LEVEL) {
        error(S, v->span, "@%s argument must be an access level such as AccessLevel.PRIVATE", an);
        return spec;
    }
    static const struct {
        const char *name;
        unsigned access;
    } levels[] = {{"PUBLIC", MOD_PUBLIC}, {"PROTECTED", MOD_PROTECTED}, {"PACKAGE", 0}, {"PRIVATE", MOD_PRIVATE}};
    StrView lv = v->as.member.name;
    if (sv_eq_cstr(lv, "NONE")) {
        spec.none = true;
        return spec;
    }
    for (size_t i = 0; i < sizeof levels / sizeof levels[0]; i++) {
        if (sv_eq_cstr(lv, levels[i].name)) {
            spec.access = levels[i].access;
            return spec;
        }
    }
    error(S, v->as.member.name_span,
          "'coil.AccessLevel' has no constant '" SV_FMT "' (PUBLIC, PROTECTED, PACKAGE, PRIVATE, NONE)",
          SV_ARG(lv));
    return spec;
}

static bool member_name_taken(Sema *S, ClassSym *c, const Member *m, size_t field_count,
                              FieldSym **fields, size_t method_count, MethodSym **methods) {
    if (c->logger && sv_eq(m->name, c->logger->name)) {
        error(S, m->name_span, "'" SV_FMT "' clashes with the logger added by @Logger", SV_ARG(m->name));
        return true;
    }
    for (size_t i = 0; i < field_count; i++) {
        if (sv_eq(fields[i]->name, m->name)) {
            error(S, m->name_span, "duplicate member '" SV_FMT "' in class '%s'", SV_ARG(m->name),
                  c->qualified);
            return true;
        }
    }
    for (size_t i = 0; i < method_count; i++) {
        /* Methods may share a name (overloads); a field may not share one. */
        if (sv_eq(methods[i]->name, m->name) && m->kind == MEMBER_FIELD) {
            error(S, m->name_span, "duplicate member '" SV_FMT "' in class '%s'", SV_ARG(m->name),
                  c->qualified);
            return true;
        }
    }
    return false;
}

static bool same_params(const MethodSym *a, const MethodSym *b) {
    if (a->param_count != b->param_count) return false;
    for (size_t j = 0; j < a->param_count; j++) {
        if (!type_eq(a->params[j], b->params[j])) return false;
    }
    return true;
}

/* A method or constructor from its declaration (parameters resolved). */
static MethodSym *declare_method(Sema *S, ClassSym *c, const Member *m) {
    MethodSym *ms = ZNEW(S, MethodSym);
    ms->name = m->name;
    ms->kind = m->kind == MEMBER_CONSTRUCTOR ? MK_CTOR : MK_USER;
    ms->ret = m->type ? resolve_type(S, m->type) : ty(TY_VOID);
    ms->modifiers = m->modifiers;
    ms->decl = m;
    ms->owner = c;
    ms->param_count = m->param_count;
    ms->params = m->param_count ? arena_alloc(S->arena, m->param_count * sizeof *ms->params) : NULL;
    for (size_t k = 0; k < m->param_count; k++) {
        const Param *p = &m->params[k];
        for (size_t a = 0; a < p->annotation_count; a++) {
            if (resolve_annotation(S, &p->annotations[a]) != LIB_NONE) {
                error(S, p->annotations[a].span, "annotation '@%s' cannot be used on a parameter",
                      qualname_str(S, &p->annotations[a].name));
            }
        }
        ms->params[k] = resolve_type(S, p->type);
        if (p->is_varargs) {
            /* Int... xs: xs is a List<Int>. */
            ms->varargs = true;
            if (ms->params[k].kind != TY_ERROR) ms->params[k] = ty_generic(S->list_cls, &ms->params[k], 1);
        }
        for (size_t j = 0; j < k; j++) {
            if (sv_eq(m->params[j].name, p->name)) {
                error(S, p->span, "duplicate parameter '" SV_FMT "'", SV_ARG(p->name));
            }
        }
    }
    return ms;
}

static MethodSym *new_method(Sema *S, ClassSym *c, const char *name, MethodKind kind, Type ret,
                             unsigned modifiers, size_t param_count) {
    MethodSym *m = ZNEW(S, MethodSym);
    m->name = sv_from_cstr(name);
    m->kind = kind;
    m->ret = ret;
    m->modifiers = modifiers;
    m->owner = c;
    m->param_count = param_count;
    m->params = param_count ? arena_alloc(S->arena, param_count * sizeof *m->params) : NULL;
    return m;
}

static bool method_named(const MethodVec *methods, const char *name) {
    for (size_t i = 0; i < methods->len; i++) {
        if (sv_eq_cstr(methods->items[i]->name, name)) return true;
    }
    return false;
}

static bool field_named(const FieldVec *fields, const char *name) {
    for (size_t i = 0; i < fields->len; i++) {
        if (sv_eq_cstr(fields->items[i]->name, name)) return true;
    }
    return false;
}

/* Lombok naming: getName / isActive (Boolean) / setName; a Boolean field
 * already named isActive keeps that name for the getter and drops the
 * prefix for the setter. */
static const char *accessor_name(Sema *S, const FieldSym *f, bool setter) {
    StrView n = f->name;
    bool is_prefixed = f->type.kind == TY_BOOL && n.len > 2 && n.ptr[0] == 'i' && n.ptr[1] == 's' &&
                       n.ptr[2] >= 'A' && n.ptr[2] <= 'Z';
    StrBuf b = {0};
    if (is_prefixed) {
        if (!setter) {
            sb_append_sv(&b, n);
        } else {
            sb_append(&b, "set");
            sb_append_n(&b, n.ptr + 2, n.len - 2);
        }
    } else {
        sb_append(&b, setter ? "set" : f->type.kind == TY_BOOL ? "is" : "get");
        char first = n.ptr[0] >= 'a' && n.ptr[0] <= 'z' ? (char)(n.ptr[0] - 'a' + 'A') : n.ptr[0];
        sb_append_n(&b, &first, 1);
        sb_append_n(&b, n.ptr + 1, n.len - 1);
    }
    char *s = arena_strdup(S->arena, b.data);
    sb_free(&b);
    return s;
}

/* Getters and setters for @Getter / @Setter. A method with the same name
 * written by hand (or generated earlier) wins, as in Lombok. */
static void generate_accessors(Sema *S, ClassSym *c, FieldVec *fields, MethodVec *methods,
                               const AccessorSpec *class_get, const AccessorSpec *class_set,
                               const AccessorSpec *field_get, const AccessorSpec *field_set) {
    for (size_t i = 0; i < fields->len; i++) {
        FieldSym *f = fields->items[i];
        bool is_static = is_static_field(f);
        for (int setter = 0; setter < 2; setter++) {
            const AccessorSpec *own = setter ? &field_set[i] : &field_get[i];
            const AccessorSpec *cls = setter ? class_set : class_get;
            const AccessorSpec *spec = own->on ? own : (cls->on && !is_static) ? cls : NULL;
            if (!spec || spec->none || f->type.kind == TY_ERROR) continue;
            if (setter && (f->modifiers & MOD_FINAL)) {
                if (own->on) {
                    error(S, f->decl->name_span, "cannot generate a setter for final field '" SV_FMT "'",
                          SV_ARG(f->name));
                }
                continue;
            }
            const char *name = accessor_name(S, f, setter);
            bool own_name = sv_eq_cstr(f->name, name); /* Boolean isActive -> isActive() */
            if (method_named(methods, name) || (field_named(fields, name) && !own_name)) continue;
            if (own_name) f->renamed = true;
            unsigned mods = spec->access | (is_static ? MOD_STATIC : 0);
            MethodSym *m = new_method(S, c, name, setter ? MK_SETTER : MK_GETTER,
                                      setter ? ty(TY_VOID) : f->type, mods, setter ? 1 : 0);
            if (setter) m->params[0] = f->type;
            m->field = f;
            vec_push(methods, m);
        }
    }
}

/* toString(), equals(C) and hashCode(), as Java's Object provides them.
 * A declared one must keep Object's signature (public, same return type). */
static void add_object_methods(Sema *S, ClassSym *c, FieldVec *fields, MethodVec *methods) {
    MethodSym *to_string = NULL, *equals = NULL, *hash_code = NULL;
    for (size_t i = 0; i < methods->len; i++) {
        MethodSym *m = methods->items[i];
        if (m->kind != MK_USER) continue;
        MethodSym **slot = NULL;
        Type want;
        const char *sig;
        if (sv_eq_cstr(m->name, "toString") && m->param_count == 0) {
            slot = &to_string, want = ty(TY_STRING), sig = "String toString()";
        } else if (sv_eq_cstr(m->name, "hashCode") && m->param_count == 0) {
            slot = &hash_code, want = ty(TY_INT), sig = "Int hashCode()";
        } else if (sv_eq_cstr(m->name, "equals") && m->param_count == 1 && m->params[0].kind == TY_OBJECT &&
                   m->params[0].cls == c) {
            slot = &equals, want = ty(TY_BOOL), sig = "Boolean equals(...)";
        } else {
            continue;
        }
        *slot = m;
        bool bad_ret = m->ret.kind != want.kind && m->ret.kind != TY_ERROR;
        if (bad_ret || !(m->modifiers & MOD_PUBLIC) || (m->modifiers & MOD_STATIC)) {
            error(S, m->decl->name_span, "'%s' must be declared 'public %s'", signature(S, m), sig);
        }
    }
    static const char *const names[] = {"toString", "equals", "hashCode"};
    for (size_t i = 0; i < 3; i++) {
        if (field_named(fields, names[i])) {
            error_in(S, c->file, c->decl->name_span, "field '%s' clashes with the method %s() of every class",
                     names[i], names[i]);
        }
    }
    if (!to_string) {
        to_string = new_method(S, c, "toString", MK_TO_STRING, ty(TY_STRING), MOD_PUBLIC, 0);
        vec_push(methods, to_string);
    }
    if (!equals) {
        equals = new_method(S, c, "equals", MK_EQUALS, ty(TY_BOOL), MOD_PUBLIC, 1);
        equals->params[0] = ty_cls(TY_OBJECT, c);
        vec_push(methods, equals);
    }
    if (!hash_code) {
        hash_code = new_method(S, c, "hashCode", MK_HASH_CODE, ty(TY_INT), MOD_PUBLIC, 0);
        vec_push(methods, hash_code);
    }
    c->to_string = to_string;
    c->hash_code = hash_code;
}

/* Pass 3: annotations, fields, constructors and method signatures of one class. */
static void declare_members(Sema *S, ClassSym *c) {
    S->file = c->file;
    S->cls = c;
    const ClassDecl *d = c->decl;
    AccessorSpec class_get = {0}, class_set = {0};

    for (size_t i = 0; i < d->annotation_count; i++) {
        const Annotation *a = &d->annotations[i];
        LibraryKind k = resolve_annotation(S, a);
        if (k == LIB_GETTER || k == LIB_SETTER) {
            AccessorSpec *spec = k == LIB_GETTER ? &class_get : &class_set;
            if (spec->on) {
                error(S, a->span, "duplicate annotation '@%s'", k == LIB_GETTER ? "Getter" : "Setter");
                continue;
            }
            *spec = accessor_spec(S, a, k);
            continue;
        }
        if (k != LIB_LOGGER) continue;
        if (a->arg_count) error(S, a->span, "@Logger takes no arguments");
        if (c->logger) {
            error(S, a->span, "duplicate annotation '@Logger'");
            continue;
        }
        FieldSym *f = ZNEW(S, FieldSym);
        f->name = sv_from_cstr("log");
        f->type = ty_cls(TY_OBJECT, S->logger_cls);
        f->modifiers = MOD_PRIVATE | MOD_STATIC | MOD_FINAL;
        f->is_logger = true;
        f->owner = c;
        c->logger = f;
    }

    FieldVec fields = {0};
    MethodVec methods = {0}, ctors = {0};
    Vec(AccessorSpec) field_get = {0}, field_set = {0};
    for (size_t i = 0; i < d->member_count; i++) {
        const Member *m = &d->members[i];
        AccessorSpec get = {0}, set = {0};
        for (size_t k = 0; k < m->annotation_count; k++) {
            const Annotation *a = &m->annotations[k];
            LibraryKind lk = resolve_annotation(S, a);
            if (lk == LIB_NONE) continue;
            const char *an = qualname_str(S, &a->name);
            if ((lk == LIB_GETTER || lk == LIB_SETTER) && m->kind == MEMBER_FIELD) {
                AccessorSpec *spec = lk == LIB_GETTER ? &get : &set;
                if (spec->on) {
                    error(S, a->span, "duplicate annotation '@%s'", an);
                } else {
                    *spec = accessor_spec(S, a, lk);
                }
            } else if (lk == LIB_GETTER || lk == LIB_SETTER) {
                error(S, a->span, "annotation '@%s' cannot be used on a %s", an,
                      m->kind == MEMBER_METHOD ? "method" : "constructor");
            } else {
                error(S, a->span, "annotation '@%s' cannot be used on a member", an);
            }
        }

        if (m->kind == MEMBER_CONSTRUCTOR) {
            if (m->modifiers & (MOD_STATIC | MOD_FINAL)) {
                error(S, m->name_span, "modifier '%s' is not allowed on a constructor",
                      m->modifiers & MOD_STATIC ? "static" : "final");
            }
            MethodSym *ms = declare_method(S, c, m);
            bool dup = false;
            for (size_t k = 0; k < ctors.len && !dup; k++) dup = same_params(ctors.items[k], ms);
            if (dup) {
                error(S, m->name_span, "constructor '%s' is already defined in class '%s'", signature(S, ms),
                      c->qualified);
            } else {
                vec_push(&ctors, ms);
            }
            continue;
        }
        if (member_name_taken(S, c, m, fields.len, fields.items, methods.len, methods.items)) continue;

        if (m->kind == MEMBER_FIELD) {
            FieldSym *f = ZNEW(S, FieldSym);
            f->name = m->name;
            f->type = resolve_type(S, m->type);
            f->modifiers = m->modifiers;
            f->decl = m;
            f->owner = c;
            f->index = fields.len;
            vec_push(&fields, f);
            vec_push(&field_get, get);
            vec_push(&field_set, set);
        } else {
            MethodSym *ms = declare_method(S, c, m);
            bool dup = false;
            for (size_t k = 0; k < methods.len && !dup; k++) {
                dup = sv_eq(methods.items[k]->name, ms->name) && same_params(methods.items[k], ms);
            }
            if (dup) {
                error(S, m->name_span, "method '%s' is already defined in class '%s'", signature(S, ms),
                      c->qualified);
            } else {
                vec_push(&methods, ms);
            }
        }
    }

    /* A final field needs an initializer, unless (instance fields only) every
     * constructor assigns it; that is checked with the constructor bodies. */
    for (size_t i = 0; i < fields.len; i++) {
        FieldSym *f = fields.items[i];
        if (!(f->modifiers & MOD_FINAL) || f->decl->init) continue;
        if (is_static_field(f) || ctors.len == 0) {
            error(S, f->decl->name_span, "final field '" SV_FMT "' must be initialized", SV_ARG(f->name));
        }
    }

    if (ctors.len == 0) {
        /* Implicit no-argument constructor, with the class's access. */
        MethodSym *m = new_method(S, c, "", MK_DEFAULT_CTOR, ty(TY_VOID), c->is_public ? MOD_PUBLIC : 0, 0);
        m->name = c->name;
        vec_push(&ctors, m);
    }
    for (size_t k = 0; k < ctors.len; k++) ctors.items[k]->overload = (unsigned)k + 1;

    generate_accessors(S, c, &fields, &methods, &class_get, &class_set, field_get.items, field_set.items);
    add_object_methods(S, c, &fields, &methods);

    /* Number overloads so codegen can give each a distinct C++ name. */
    for (size_t k = 0; k < methods.len; k++) {
        unsigned n = 0, mine = 0;
        for (size_t j = 0; j < methods.len; j++) {
            if (sv_eq(methods.items[j]->name, methods.items[k]->name)) {
                n++;
                if (j == k) mine = n;
            }
        }
        methods.items[k]->overload = n > 1 ? mine : 0;
    }
    c->fields = arena_memdup(S->arena, fields.items, fields.len * sizeof *fields.items);
    c->field_count = fields.len;
    c->methods = arena_memdup(S->arena, methods.items, methods.len * sizeof *methods.items);
    c->method_count = methods.len;
    c->ctors = arena_memdup(S->arena, ctors.items, ctors.len * sizeof *ctors.items);
    c->ctor_count = ctors.len;
    vec_free(&fields);
    vec_free(&methods);
    vec_free(&ctors);
    vec_free(&field_get);
    vec_free(&field_set);
}

/* Instance fields of class type hold their objects by value, so a class may
 * not contain itself, directly or through other classes. Also orders the
 * classes so each comes after the classes it contains (C++ needs that). */
static void order_containment(Sema *S, ClassSym *c, ClassVec *out) {
    if (c->visit == 2) return;
    c->visit = 1;
    for (size_t i = 0; i < c->field_count; i++) {
        FieldSym *f = c->fields[i];
        if (is_static_field(f) || f->type.kind != TY_OBJECT || f->type.cls->library != LIB_NONE) continue;
        ClassSym *t = f->type.cls;
        if (t->visit == 1) {
            error_in(S, c->file, f->decl->name_span,
                     "field '" SV_FMT "' makes '%s' contain itself; objects are values, so a class "
                     "cannot contain an instance of itself",
                     SV_ARG(f->name), t->qualified);
            continue;
        }
        order_containment(S, t, out);
    }
    c->visit = 2;
    vec_push(out, c);
}

/* Does this top-level statement of a constructor assign field f? */
static bool assigns_field(const Stmt *s, const FieldSym *f) {
    if (s->kind != STMT_EXPR || s->as.expr->kind != EXPR_ASSIGN) return false;
    const Expr *t = s->as.expr->as.assign.target;
    if (t->ref != REF_FIELD || t->sym.field != f) return false;
    return t->kind == EXPR_NAME || t->as.member.object->kind == EXPR_THIS;
}

static void check_method_body(Sema *S, MethodSym *m) {
    S->method = m;
    S->is_static = is_static_method(m);
    S->locals.len = 0;
    for (size_t k = 0; k < m->param_count; k++) {
        const Param *p = &m->decl->params[k];
        Local l = {p->name, m->params[k], p->is_final};
        vec_push(&S->locals, l);
    }
    const Stmt *body = m->decl->body;
    if (m->kind == MK_CTOR && body->as.block.count) {
        const Stmt *first = body->as.block.items[0];
        if (first->kind == STMT_EXPR && first->as.expr->kind == EXPR_CALL &&
            first->as.expr->as.call.callee->kind == EXPR_THIS) {
            S->this_call_ok = true;
            m->this_call = first->as.expr;
        }
    }
    check_stmt(S, m->decl->body);
    S->this_call_ok = false;
    if (m->ret.kind != TY_VOID && m->ret.kind != TY_ERROR && !always_returns(m->decl->body)) {
        error(S, m->decl->name_span, "missing return statement in method '" SV_FMT "'", SV_ARG(m->name));
    }
}

/* Pass 4: field initializers, constructor and method bodies of one class. */
static void check_bodies(Sema *S, ClassSym *c) {
    S->file = c->file;
    S->cls = c;
    for (size_t i = 0; i < c->field_count; i++) {
        FieldSym *f = c->fields[i];
        if (!f->decl->init) continue;
        S->method = NULL;
        S->field = f;
        S->is_static = is_static_field(f);
        S->locals.len = 0;
        Type t = check_value_to(S, f->decl->init, f->type);
        check_assignable(S, t, f->type, f->decl->init, "");
        S->field = NULL;
    }
    for (size_t i = 0; i < c->ctor_count; i++) {
        MethodSym *m = c->ctors[i];
        if (m->kind != MK_CTOR) continue;
        check_method_body(S, m);
        if (m->delegate) continue;
        /* Blank final fields: each constructor must assign them directly. */
        const StmtList *body = &m->decl->body->as.block;
        for (size_t k = 0; k < c->field_count; k++) {
            const FieldSym *f = c->fields[k];
            if (!(f->modifiers & MOD_FINAL) || is_static_field(f) || f->decl->init) continue;
            bool assigned = false;
            for (size_t j = 0; j < body->count && !assigned; j++) assigned = assigns_field(body->items[j], f);
            if (!assigned) {
                error(S, m->decl->name_span, "final field '" SV_FMT "' is not initialized by constructor '%s'",
                      SV_ARG(f->name), signature(S, m));
            }
        }
    }
    for (size_t i = 0; i < c->method_count; i++) {
        if (c->methods[i]->kind == MK_USER) check_method_body(S, c->methods[i]);
    }
    /* this(...) chains must end in a constructor that does not delegate. */
    for (size_t i = 0; i < c->ctor_count; i++) {
        MethodSym *m = c->ctors[i], *p = m->delegate;
        for (size_t steps = 0; p && p != m && steps < c->ctor_count; steps++) p = p->delegate;
        if (p == m) error(S, m->this_call->span, "recursive constructor invocation");
    }
    S->method = NULL;
}

/* main(): the zero-parameter overload if there is one, else any 'main'. */
static MethodSym *find_main(ClassSym *c) {
    MethodSym *any = NULL;
    for (size_t i = 0; i < c->method_count; i++) {
        MethodSym *m = c->methods[i];
        if (m->kind != MK_USER || !sv_eq_cstr(m->name, "main")) continue;
        if (m->param_count == 0) return m;
        if (!any) any = m;
    }
    return any;
}

static MethodSym *find_no_arg_ctor(ClassSym *c) {
    for (size_t i = 0; i < c->ctor_count; i++) {
        if (c->ctors[i]->param_count == 0) return c->ctors[i];
    }
    return NULL;
}

static void check_entry(Sema *S) {
    if (!S->entry) {
        if (S->saw_entry_header) return; /* already reported */
        diag_plain(S->diag, DIAG_ERROR,
                   "no entry class: add 'entry <package>.<Class>;' to the file that declares main");
        return;
    }
    ClassSym *c = S->entry;
    S->file = c->file;
    MethodSym *m = find_main(c);
    if (!m) {
        error(S, c->decl->name_span, "entry class '%s' has no 'main' method", c->qualified);
        return;
    }
    /* main(), main(List<String> args) or main(Int argc, List<String> argv);
     * as in Java, the arguments exclude the program name. */
    Type strings = ty_generic(S->list_cls, &(Type){.kind = TY_STRING}, 1);
    bool ok = m->param_count == 0 ||
              (m->param_count == 1 && type_eq(m->params[0], strings) && !m->varargs) ||
              (m->param_count == 2 && m->params[0].kind == TY_INT && type_eq(m->params[1], strings) &&
               !m->varargs);
    bool reported = false;
    for (size_t i = 0; i < m->param_count; i++) reported = reported || m->params[i].kind == TY_ERROR;
    if (!ok && !reported) {
        error(S, m->decl->name_span,
              "'main' must be declared main(), main(List<String> args) or main(Int argc, List<String> argv)");
    }
    if (m->ret.kind != TY_VOID && m->ret.kind != TY_INT && m->ret.kind != TY_ERROR) {
        error(S, m->decl->name_span, "'main' must return void or Int, not '%s'", type_name(m->ret));
    }
    if (!is_static_method(m) && !find_no_arg_ctor(c)) {
        error(S, m->decl->name_span,
              "instance 'main' needs a no-argument constructor in '%s' (or make 'main' static)",
              c->qualified);
    }
}

static void order_static(Sema *S, FieldSym *f, FieldVec *out) {
    if (f->visit == 2) return;
    if (f->visit == 1) {
        error_in(S, f->owner->file, f->decl->name_span,
                 "circular static initialization involving '%s." SV_FMT "'", f->owner->qualified,
                 SV_ARG(f->name));
        return;
    }
    f->visit = 1;
    for (size_t i = 0; i < f->dep_count; i++) order_static(S, f->deps[i], out);
    f->visit = 2;
    vec_push(out, f);
}

bool sema_check(const SemaInput *files, size_t count, Arena *arena, Diag *diag, Program *out) {
    size_t errors_before = diag->errors;
    Sema S = {0};
    S.arena = arena;
    S.diag = diag;
    type_arena = arena;
    S.logger_cls = make_logger_class(&S);
    vec_push(&S.libs, S.logger_cls);
    vec_push(&S.libs, make_library_class(&S, "Getter", "coil.Getter", LIB_GETTER));
    vec_push(&S.libs, make_library_class(&S, "Setter", "coil.Setter", LIB_SETTER));
    vec_push(&S.libs, make_library_class(&S, "AccessLevel", "coil.AccessLevel", LIB_ACCESS_LEVEL));
    make_lib_classes(&S, util_defs, sizeof util_defs / sizeof util_defs[0], LIB_UTIL);
    make_lib_classes(&S, builtin_defs, sizeof builtin_defs / sizeof builtin_defs[0], LIB_BUILTIN);

    for (size_t i = 0; i < count; i++) {
        FileScope *f = ZNEW(&S, FileScope);
        f->unit = files[i].unit;
        f->rel_path = files[i].rel_path;
        vec_push(&S.files, f);
        declare_file(&S, f);
    }

    /* A class and a package may not share a name (they would collide in C++). */
    for (size_t i = 0; i < S.classes.len; i++) {
        ClassSym *c = S.classes.items[i];
        size_t n = strlen(c->qualified);
        for (size_t k = 0; k < S.files.len; k++) {
            const char *p = S.files.items[k]->package;
            if (strncmp(p, c->qualified, n) == 0 && (p[n] == '\0' || p[n] == '.')) {
                error_in(&S, c->file, c->decl->name_span, "class '%s' clashes with package '%s'",
                         c->qualified, p);
                break;
            }
        }
    }

    for (size_t i = 0; i < S.files.len; i++) resolve_imports(&S, S.files.items[i]);
    for (size_t i = 0; i < S.classes.len; i++) declare_members(&S, S.classes.items[i]);
    ClassVec def_order = {0};
    for (size_t i = 0; i < S.classes.len; i++) order_containment(&S, S.classes.items[i], &def_order);
    check_entry(&S);
    for (size_t i = 0; i < S.classes.len; i++) check_bodies(&S, S.classes.items[i]);

    FieldVec statics = {0};
    for (size_t i = 0; i < S.classes.len; i++) {
        ClassSym *c = S.classes.items[i];
        for (size_t k = 0; k < c->field_count; k++) {
            if (is_static_field(c->fields[k])) order_static(&S, c->fields[k], &statics);
        }
    }
    for (size_t i = 0; i < S.classes.len; i++) {
        ClassSym *c = S.classes.items[i];
        for (size_t k = 0; k < c->field_count; k++) {
            free(c->fields[k]->deps);
            c->fields[k]->deps = NULL;
            c->fields[k]->dep_count = c->fields[k]->dep_cap = 0;
        }
    }

    memset(out, 0, sizeof *out);
    out->classes = arena_memdup(arena, S.classes.items, S.classes.len * sizeof *S.classes.items);
    out->class_count = S.classes.len;
    out->entry = S.entry;
    out->def_order = arena_memdup(arena, def_order.items, def_order.len * sizeof *def_order.items);
    out->entry_main = S.entry ? find_main(S.entry) : NULL;
    out->entry_ctor = S.entry ? find_no_arg_ctor(S.entry) : NULL;
    vec_free(&def_order);
    out->static_fields = arena_memdup(arena, statics.items, statics.len * sizeof *statics.items);
    out->static_field_count = statics.len;

    vec_free(&statics);
    vec_free(&S.classes);
    vec_free(&S.files);
    vec_free(&S.libs);
    vec_free(&S.locals);
    return diag->errors == errors_before;
}

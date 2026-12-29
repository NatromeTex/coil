#include "coil/sema.h"

#include "../../runtime/include/coil/boot/cron.h"
#include "../../runtime/include/coil/boot/profile.h"
#include "../../runtime/include/coil/validation/regex.h"

#include "coil/json.h"

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "coil/prelude.h"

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
    bool prelude;        /* coil.lang's exception classes (prelude.c) */
    bool is_test;        /* under test/ */
    ImportBinding *imports;
    size_t import_count;
};

typedef struct {
    StrView name;
    Type type;
    bool is_final;
    unsigned id;     /* nonzero: a pattern variable (codegen names it uniquely) */
    unsigned lambda; /* depth of lambda nesting it was declared at */
    bool captured;   /* used by a lambda declared after it */
    bool reassigned; /* assigned after its declaration */
    bool shared;     /* a parameter that shares a bean */
    bool is_caught;  /* a catch parameter: `rethrow` are the checked exceptions
                        that rethrowing it can throw */
    const Type *rethrow;
    size_t rethrow_count;
} Local;

/* A place that can throw a checked exception. */
typedef struct {
    Type type;
    Span span;
    const MethodSym *via; /* the method or constructor called; NULL: a throw */
} ThrowSite;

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
    ClassSym *class_cls;    /* coil.lang.Class: implicitly imported */
    ClassSym *object_cls;   /* coil.lang.Object: implicitly imported */
    ClassSym *comparable_cls; /* coil.lang.Comparable */
    ClassSym *override_cls; /* coil.lang.Override: implicitly imported */
    ClassSym *coil_app_cls; /* coil.boot.CoilApplication */
    ClassSym *request_cls;  /* coil.http.Request */
    ClassSym *optional_cls, *crud_cls, *jpa_cls, *page_cls, *sort_cls, *pageable_cls; /* coil.util, coil.data */
    ClassVec entity_kin; /* every @Entity class */
    bool uses_json; /* a column holds JSON, or coil.json is named */
    bool uses_mapper; /* a class of coil.json is named */
    bool uses_client, uses_tasks, uses_concurrent, uses_websocket; /* see Program */
    bool uses_ipc, uses_retry, uses_relay;
    ClassSym *execution_exc_cls, *completion_exc_cls, *rejected_exc_cls, *interrupted_exc_cls, *timeout_exc_cls;
    bool uses_jdbc; /* a class of coil/data/jdbc.hpp is named */
    ClassSym *builtin_cls[TY_PARAM + 1]; /* by TypeKind: String, Int, ... methods */
    ClassSym *entry;
    bool saw_entry_header; /* an 'entry' line exists, even if it failed */

    /* Current context. */
    FileScope *file;
    ClassSym *cls;
    MethodSym *method; /* NULL while checking a field initializer */
    FieldSym *field;   /* field whose initializer is being checked */
    bool is_static;
    unsigned loop_depth;        /* > 0: continue is allowed */
    unsigned break_depth;       /* > 0: break is allowed (loops and switch statements) */
    Vec(Stmt *) labels;         /* labeled statements around the code being checked */
    size_t label_base;          /* labels below this are outside a lambda or switch expression */
    unsigned next_label_id;
    unsigned next_switch_id;
    struct YieldCtx *yield;     /* the switch expression being checked */
    ClassSym *autocloseable_cls; /* coil.lang.AutoCloseable */
    struct AnonCtx *anon;       /* the anonymous class whose bodies are being checked */
    size_t local_base;          /* locals below this belong to the method creating an anonymous class */
    Vec(ThrowSite) thrown;      /* checked exceptions not caught so far */
    ClassSym *throwable_cls, *exception_cls, *runtime_exc_cls, *error_cls;
    ClassSym *json_exc_cls; /* coil.json's JsonProcessingException */
    ClassSym *io_exc_cls, *limit_exc_cls; /* what coil.web.socket throws */
    bool prelude_used;          /* the project names an exception class */
    bool uses_validation;       /* it has constraints */
    bool uses_binding;          /* it has @ConfigurationProperties classes */
    bool uses_test_client;      /* a test names RestTestClient */
    LocalVec locals;
    MethodSym *tp_method;  /* generic method whose type parameters are in scope */
    unsigned next_local_id;
    unsigned lambda_depth; /* > 0 inside a lambda body */
    LambdaInfo *lambda;    /* innermost lambda being checked */
    /* Overload numbers of hierarchy methods: C++ names unique program-wide. */
    Vec(struct SlotCount { StrView name; unsigned n; }) slots;
    /* Target typing: the type `expect_expr` is being converted to, which
     * infers `new List<>()` and `List.of()` type arguments. */
    const Expr *expect_expr;
    Type expect;
    /* @EnableMethodSecurity somewhere in the program, and what it turns on. */
    const Annotation *method_security_ann;
    ClassSym *authentication_exc_cls, *access_denied_exc_cls; /* coil.lang's, for coil.security's handlers */
    const ClassSym *method_security_cls;
    bool pre_post_enabled, secured_enabled, jsr250_enabled;
    Vec(const Annotation *) security_warned; /* method security annotations already warned about */
    SemaWorld *world; /* checking for an editor; else NULL */
} Sema;

/* Types built during checking (substitutions) live in this arena. */
static Arena *type_arena;
/* coil.lang.Object, for assignability (every value converts to it). */
static ClassSym *object_class;
static ClassSym *comparable_class; /* builtins are Comparable<themselves> */
static ClassSym *array_class;      /* T[] */

static bool is_array_type(Type t) { return t.kind == TY_OBJECT && t.cls == array_class && array_class; }

/* For-each over an array: its element type as an Iterable's would be. */
static bool as_array(Type t, Type *out) {
    if (!is_array_type(t)) return false;
    *out = t;
    return true;
}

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

bool type_eq(Type a, Type b) {
    if (a.kind != b.kind) return false;
    if (a.kind == TY_PARAM) return a.cls == b.cls && a.meth == b.meth && a.param == b.param;
    if (a.kind == TY_LAMBDA) return false;
    if (a.kind != TY_OBJECT && a.kind != TY_CLASS) return true;
    if (a.cls != b.cls || a.nargs != b.nargs) return false;
    for (unsigned i = 0; i < a.nargs; i++) {
        if (!type_eq(a.args[i], b.args[i])) return false;
    }
    return true;
}

/* t with the type parameters of class `cls` replaced by cargs and those of
 * generic method `m` by margs (either may be NULL). */
static Type subst_in(Type t, const ClassSym *cls, const Type *cargs, const MethodSym *m, const Type *margs) {
    if (t.kind == TY_PARAM) {
        if (t.meth) return (m && t.meth == m && margs) ? margs[t.param] : t;
        return (cargs && t.cls == cls) ? cargs[t.param] : t;
    }
    if (t.kind != TY_OBJECT || !t.nargs) return t;
    Type tmp[8];
    for (unsigned i = 0; i < t.nargs && i < 8; i++) tmp[i] = subst_in(t.args[i], cls, cargs, m, margs);
    return ty_generic(t.cls, tmp, t.nargs);
}

static Type subst(Type t, const ClassSym *cls, const Type *targs) { return subst_in(t, cls, targs, NULL, NULL); }

/* The bounds of a type parameter (none: Object). */
static unsigned param_bounds(Type t, const Type **out) {
    if (t.meth) {
        *out = t.meth->tbounds ? t.meth->tbounds[t.param] : NULL;
        return t.meth->tbound_counts ? t.meth->tbound_counts[t.param] : 0;
    }
    *out = t.cls->tbounds ? t.cls->tbounds[t.param] : NULL;
    return t.cls->tbound_counts ? t.cls->tbound_counts[t.param] : 0;
}

/* The instance of supertype class `sup` that t is, if any: List<String> as
 * Collection -> Collection<String>; a type parameter through its bounds. */
static bool as_super(Type t, const ClassSym *sup, Type *out) {
    if (t.kind == TY_PARAM) {
        const Type *b;
        unsigned n = param_bounds(t, &b);
        for (unsigned i = 0; i < n; i++) {
            if (as_super(b[i], sup, out)) return true;
        }
        return false;
    }
    if (sup == comparable_class && comparable_class &&
        (t.kind == TY_INT || t.kind == TY_DOUBLE || t.kind == TY_FLOAT || t.kind == TY_CHAR || t.kind == TY_BOOL ||
         t.kind == TY_STRING)) {
        /* Integer, String, ... implement Comparable<themselves>. */
        *out = ty_generic(comparable_class, &t, 1);
        return true;
    }
    if (t.kind != TY_OBJECT) return false;
    if (t.cls == sup) {
        *out = t;
        return true;
    }
    for (size_t i = 0; i < t.cls->super_count; i++) {
        if (as_super(subst(t.cls->supers[i], t.cls, t.args), sup, out)) return true;
    }
    return false;
}

/* Java subtyping for objects: the same class and type arguments (generics
 * are invariant), or a supertype (List<T> is a Collection<T>; a Dog is an
 * Animal); a type parameter through its bounds. */
static bool is_subtype(Type from, Type to) {
    Type up;
    if (to.kind != TY_OBJECT) return type_eq(from, to);
    return as_super(from, to.cls, &up) && type_eq(up, to);
}

static bool is_object_type(Type t) { return t.kind == TY_OBJECT && t.cls == object_class; }

/* A class's own type: Box<T> inside Box. */
static Type self_type(ClassSym *c) {
    Type args[8];
    for (unsigned i = 0; i < c->tparam_count && i < 8; i++) {
        args[i] = ty_cls(TY_PARAM, c);
        args[i].param = i;
    }
    return ty_generic(c, args, c->tparam_count);
}

/* The type arguments of `owner` as seen from receiver type recv (for members
 * inherited from a generic supertype), or NULL. */
static const Type *owner_args(Type recv, const ClassSym *owner) {
    Type up;
    if (!owner->tparam_count || !as_super(recv, owner, &up)) return NULL;
    return up.args;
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

static void warning_in(Sema *S, const FileScope *f, Span sp, const char *fmt, ...) COIL_PRINTF(4, 5);
static void warning_in(Sema *S, const FileScope *f, Span sp, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    report_in(S, DIAG_WARNING, f, sp, fmt, ap);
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
    case TY_PARAM: sb_append(b, t.meth ? t.meth->tparams[t.param] : t.cls->tparams[t.param]); return;
    case TY_LAMBDA: sb_append(b, "lambda"); return;
    case TY_OBJECT:
    case TY_CLASS:
        if (t.cls == array_class && t.nargs == 1) {
            type_text(b, t.args[0]);
            sb_append(b, "[]");
            return;
        }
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
Type type_in_class(Type t, const ClassSym *owner, const ClassSym *c) {
    return subst(t, owner, owner_args(self_type((ClassSym *)c), owner));
}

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
           is_numeric(t) || t.kind == TY_PARAM || (t.kind == TY_OBJECT && t.cls->library != LIB_LOGGER);
}

static int numeric_rank(Type t) { return t.kind == TY_INT ? 1 : t.kind == TY_FLOAT ? 2 : 3; }

/* A class found by name. Codegen emits only the exception classes that the
 * project names. */
static void mark_used(Sema *S, ClassSym *c) {
    S->prelude_used = c->used = true;
    for (size_t i = 0; i < c->super_count; i++) mark_used(S, c->supers[i].cls);
}

static ClassSym *note_class(Sema *S, ClassSym *c) {
    S->uses_jdbc = S->uses_jdbc || c->needs_data;
    if (c->needs_json && !S->file->prelude) {
        S->uses_mapper = S->uses_json = true;
        mark_used(S, S->json_exc_cls); /* the runtime throws it */
    }
    if (c->needs_client && !S->file->prelude) S->uses_client = S->uses_json = true;
    if (c->needs_relay && !S->file->prelude) {
        S->uses_relay = true; /* and what execute() throws */
        mark_used(S, S->io_exc_cls);
    }
    if (c->needs_client && !strncmp(c->qualified, "coil.test.", 10)) S->uses_test_client = true;
    if (c->needs_tasks && !S->file->prelude) {
        S->uses_tasks = true;
        mark_used(S, S->rejected_exc_cls); /* the runtime throws it */
    }
    if (c->needs_websocket && !S->file->prelude) {
        S->uses_websocket = true; /* and what the runtime gives handlers, and throws */
        mark_used(S, S->exception_cls);
        mark_used(S, S->io_exc_cls);
        mark_used(S, S->limit_exc_cls);
    }
    if (c->needs_concurrent && !S->file->prelude) {
        S->uses_concurrent = true; /* and what get() and join() throw */
        ClassSym *thrown[] = {S->execution_exc_cls, S->completion_exc_cls, S->interrupted_exc_cls, S->timeout_exc_cls};
        for (size_t i = 0; i < sizeof thrown / sizeof *thrown; i++) mark_used(S, thrown[i]);
    }
    if (c->prelude && !S->file->prelude) mark_used(S, c);
    if (c->takes_security_errors && !S->file->prelude) {
        mark_used(S, S->authentication_exc_cls);
        mark_used(S, S->access_denied_exc_cls);
    }
    return c;
}

static ClassSym *find_class(Sema *S, const char *qualified) {
    for (size_t i = 0; i < S->libs.len; i++) {
        if (strcmp(qualified, S->libs.items[i]->qualified) == 0) return S->libs.items[i];
    }
    for (size_t i = 0; i < S->classes.len; i++) {
        if (strcmp(S->classes.items[i]->qualified, qualified) == 0) return note_class(S, S->classes.items[i]);
    }
    return NULL;
}

/* The class named `name` declared inside class o. */
static ClassSym *nested_named(Sema *S, const ClassSym *o, StrView name) {
    for (size_t i = 0; i < S->classes.len; i++) {
        ClassSym *c = S->classes.items[i];
        if (c->outer == o && !c->is_anon && sv_eq(c->name, name)) return c;
    }
    return NULL;
}

static ClassSym *top_class(ClassSym *c) {
    while (c->outer) c = c->outer;
    return c;
}

/* A simple class name in file f: classes declared in the current class and
 * those around it, imports, then the file's own package. */
static bool is_value_class(const ClassSym *c);
static ClassSym *lookup_class_name(Sema *S, const FileScope *f, StrView name) {
    for (ClassSym *o = S->cls && S->cls->file == f ? S->cls : NULL; o; o = o->outer) {
        ClassSym *n = nested_named(S, o, name);
        if (n) return n;
    }
    for (size_t i = 0; i < f->import_count; i++) {
        if (sv_eq(f->imports[i].name, name)) return note_class(S, f->imports[i].cls);
    }
    for (size_t i = 0; i < S->classes.len; i++) {
        ClassSym *c = S->classes.items[i];
        if (!c->outer && strcmp(c->package, f->package) == 0 && sv_eq(c->name, name)) return c;
    }
    for (size_t i = 0; i < S->classes.len; i++) {
        ClassSym *c = S->classes.items[i];
        if (!c->outer && c->prelude && sv_eq(c->name, name)) return note_class(S, c);
    }
    /* java.lang's classes: visible everywhere, like the builtin types. */
    for (size_t i = 0; i < S->libs.len; i++) {
        ClassSym *l = S->libs.items[i];
        /* A member class, ProcessBuilder.Redirect, is named through its class. */
        if (l->package && strcmp(l->package, "coil.lang") == 0 && sv_eq(name, l->name) && !strchr(l->display, '.')) return l;
    }
    if (S->class_cls && sv_eq(name, S->class_cls->name)) return S->class_cls;
    if (S->object_cls && sv_eq(name, S->object_cls->name)) return S->object_cls;
    if (S->override_cls && sv_eq(name, S->override_cls->name)) return S->override_cls;
    return NULL;
}

/* A dotted class name: fully qualified, or a member class of a class in
 * scope (Map.Entry with Map imported). */
static ClassSym *lookup_qualname_class(Sema *S, const QualName *q) {
    if (!q->count) return NULL; /* after a syntax error */
    if (q->count == 1) return lookup_class_name(S, S->file, q->parts[0]);
    ClassSym *c = find_class(S, qualname_str(S, q));
    if (c) return note_class(S, c);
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

static bool is_probe(const Sema *S, StrView name) {
    const char *p = S->world ? S->world->probe : NULL;
    return p && name.ptr && p >= name.ptr && p < name.ptr + name.len;
}

/* The editor's cursor is on the name being checked: note what is in scope. */
static void probe_hit(Sema *S, SemaProbeKind kind, Type t) {
    SemaProbe *h = &S->world->hit;
    if (h->kind != PROBE_NONE && h->type.kind != TY_ERROR) return;
    SemaLocal *locals = arena_alloc(S->arena, (S->locals.len + 1) * sizeof *locals);
    for (size_t i = 0; i < S->locals.len; i++) {
        locals[i].name = S->locals.items[i].name;
        locals[i].type = S->locals.items[i].type;
    }
    h->kind = kind;
    h->type = t;
    h->cls = S->cls;
    h->is_static = S->is_static;
    h->locals = locals;
    h->local_count = S->locals.len;
}

static bool is_static_field(const FieldSym *f) { return (f->modifiers & MOD_STATIC) != 0; }
static bool is_static_method(const MethodSym *m) { return (m->modifiers & MOD_STATIC) != 0; }

/* A field of c or (inherited) of its supertypes: the superclass chain,
 * then interface constants. */
static FieldSym *find_field_depth(ClassSym *c, StrView name, int depth) {
    if (depth > 64) return NULL;
    if (c->logger && sv_eq(c->logger->name, name)) return c->logger;
    for (size_t i = 0; i < c->field_count; i++) {
        if (sv_eq(c->fields[i]->name, name)) return c->fields[i];
    }
    if (c->library != LIB_NONE) return NULL;
    FieldSym *hidden = NULL; /* a private one: another superclass may have a usable one */
    for (size_t i = 0; i < c->super_count; i++) {
        FieldSym *f = find_field_depth(c->supers[i].cls, name, depth + 1);
        if (f && !(f->modifiers & MOD_PRIVATE)) return f;
        if (f && !hidden) hidden = f;
    }
    return hidden;
}

static FieldSym *find_field(ClassSym *c, StrView name) { return find_field_depth(c, name, 0); }

/* The methods visible on a class: its own and inherited ones (project
 * classes), or its declared ones (library classes). */
static MethodSym **class_methods(const ClassSym *c, size_t *n) {
    if (c->vis) {
        *n = c->vis_count;
        return c->vis;
    }
    *n = c->method_count;
    return c->methods;
}

static MethodSym *find_method(ClassSym *c, StrView name) {
    size_t n;
    MethodSym **ms = class_methods(c, &n);
    for (size_t i = 0; i < n; i++) {
        if (sv_eq(ms[i]->name, name)) return ms[i];
    }
    return NULL;
}

/* A field's type as seen through receiver type recv (inherited generic fields). */
static Type field_type(const FieldSym *f, Type recv) {
    return subst(f->type, f->owner, owner_args(recv, f->owner));
}

static Local *find_local(Sema *S, StrView name) {
    for (size_t i = S->locals.len; i-- > 0;) {
        if (sv_eq(S->locals.items[i].name, name)) return &S->locals.items[i];
    }
    return NULL;
}

static void error(Sema *S, Span sp, const char *fmt, ...);

/* A lambda reading a local of an enclosing scope copies it, so the local
 * must be effectively final, as in Java. */
static bool capture_ok(Sema *S, Local *l, Span sp) {
    if (l->reassigned) {
        const char *who = S->anon && !S->lambda ? "an anonymous class" : "a lambda";
        error(S, sp, "local variable '" SV_FMT "' is assigned after its declaration, so %s cannot use it "
              "(variables %s uses must be final or effectively final)", SV_ARG(l->name), who, who);
        return false;
    }
    l->captured = true;
    return true;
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

/* A type parameter named `name` in scope: the current generic method's,
 * then the current class's. */
static bool lookup_tparam(Sema *S, StrView name, Type *out) {
    MethodSym *m = S->tp_method;
    for (unsigned i = 0; m && i < m->tparam_count; i++) {
        if (sv_eq_cstr(name, m->tparams[i])) {
            *out = ty(TY_PARAM);
            out->meth = m;
            out->param = i;
            return true;
        }
    }
    ClassSym *c = S->cls;
    for (unsigned i = 0; c && c->library == LIB_NONE && i < c->tparam_count; i++) {
        if (sv_eq_cstr(name, c->tparams[i])) {
            *out = ty_cls(TY_PARAM, c);
            out->param = i;
            return true;
        }
    }
    return false;
}

static bool assignable(Type from, Type to, const Expr *e);

/* Does each type argument fit its parameter's bounds? */
static bool check_bounds(Sema *S, ClassSym *c, const Type *args, const TypeRef *t) {
    for (unsigned i = 0; c->tbounds && i < c->tparam_count; i++) {
        for (unsigned k = 0; k < c->tbound_counts[i]; k++) {
            Type b = subst(c->tbounds[i][k], c, args);
            if (args[i].kind != TY_ERROR && b.kind != TY_ERROR && !assignable(args[i], b, NULL) &&
                !is_subtype(args[i], b)) {
                error(S, t->args[i]->span, "type argument '%s' is not within the bounds of type parameter '%s' "
                      "(it must be a '%s')", type_name(args[i]), c->tparams[i], type_name(b));
                return false;
            }
        }
    }
    return true;
}

static Type resolve_type_base(Sema *S, const TypeRef *t);

static Type array_of(Type elem) { return ty_generic(array_class, &elem, 1); }

/* A type, with its [] (Int[][] is an array of Int[]). */
static Type resolve_type(Sema *S, const TypeRef *t) {
    Type out = resolve_type_base(S, t);
    if (out.kind == TY_ERROR || out.kind == TY_VOID) return out;
    for (unsigned i = 0; i < t->dims; i++) out = array_of(out);
    return out;
}

static Type resolve_type_base(Sema *S, const TypeRef *t) {
    Type out;
    if (!t->name.count) return ty(TY_ERROR); /* after a syntax error */
    for (size_t i = 0; S->world && i < t->name.count; i++) {
        if (is_probe(S, t->name.parts[i])) probe_hit(S, PROBE_TYPE, ty(TY_ERROR));
    }
    if (t->name.count == 1 && lookup_tparam(S, t->name.parts[0], &out)) {
        if (t->arg_count) {
            error(S, t->span, "type parameter '" SV_FMT "' does not take type arguments", SV_ARG(t->name.parts[0]));
            return ty(TY_ERROR);
        }
        return out;
    }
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
        if (ok && c == S->class_cls && args[0].kind == TY_OBJECT && args[0].cls->library != LIB_NONE &&
            !is_value_class(args[0].cls)) {
            error(S, t->args[0]->span, "the type argument of 'Class' must be a builtin type, date, UUID or project class, not '%s'",
                  type_name(args[0]));
            return ty(TY_ERROR);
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
    if (t->arg_count != c->tparam_count) {
        if (c->tparam_count == 0) {
            error(S, t->span, "class '%s' does not take type arguments", c->qualified);
        } else {
            StrBuf want = {0};
            for (unsigned i = 0; i < c->tparam_count; i++) sb_printf(&want, "%s%s", i ? ", " : "", c->tparams[i]);
            error(S, t->span, "'%s' takes %u type argument%s (" SV_FMT "<%s>), found %zu", c->qualified,
                  c->tparam_count, c->tparam_count == 1 ? "" : "s", SV_ARG(c->name), want.data, t->arg_count);
            sb_free(&want);
        }
        return ty(TY_ERROR);
    }
    if (!c->tparam_count) return ty_cls(TY_OBJECT, c);
    Type args[8];
    for (size_t i = 0; i < t->arg_count && i < 8; i++) {
        args[i] = resolve_type(S, t->args[i]);
        if (args[i].kind == TY_ERROR) return args[i];
    }
    if (!check_bounds(S, c, args, t)) return ty(TY_ERROR);
    return ty_generic(c, args, c->tparam_count);
}

/* Can code in the current class use a member of `owner` with `mods`? */
static bool check_access(Sema *S, ClassSym *owner, unsigned mods, StrView name, Span sp) {
    if (owner == S->cls || owner->library != LIB_NONE || (mods & MOD_PUBLIC)) return true;
    if (owner->library == LIB_NONE && top_class(owner) == top_class(S->cls)) return true; /* nested classes share */
    if (mods & MOD_PRIVATE) {
        error(S, sp, "'" SV_FMT "' has private access in '%s'", SV_ARG(name), owner->qualified);
        return false;
    }
    Type up;
    if ((mods & MOD_PROTECTED) && as_super(self_type(S->cls), owner, &up)) return true; /* a subclass */
    if (strcmp(owner->package, S->cls->package) != 0) {
        if (mods & MOD_PROTECTED) {
            error(S, sp, "'" SV_FMT "' has protected access in '%s'", SV_ARG(name), owner->qualified);
            return false;
        }
        error(S, sp, "'" SV_FMT "' is not public in '%s' and cannot be used outside package '%s'",
              SV_ARG(name), owner->qualified, owner->package);
        return false;
    }
    return true;
}

/* A lambda, and a method of an inner class, can run while nobody holds the
 * lock of the object whose field it uses: codegen then takes it (find_monitors
 * decides which objects have one). */
static void note_state_use(Sema *S, const FieldSym *f, unsigned levels) {
    if (is_static_field(f) || f->autowired || f->shared || f->is_logger || f->owner->library != LIB_NONE) return;
    FieldUses *u = S->lambda ? &S->lambda->uses : levels && S->method ? &S->method->outer_uses : NULL;
    if (!u) return;
    for (size_t i = 0; i < u->count; i++) {
        if (u->items[i].field == f && u->items[i].levels == levels) return;
    }
    FieldUse *grown = arena_alloc(S->arena, (u->count + 1) * sizeof *grown);
    if (u->count) memcpy(grown, u->items, u->count * sizeof *grown);
    grown[u->count].field = f;
    grown[u->count++].levels = levels;
    u->items = grown;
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
    if (from.kind == TY_LAMBDA) {
        /* A lambda converts to a functional interface of the same arity. */
        return to.kind == TY_OBJECT && to.cls->is_functional &&
               (from.param == ~0u || from.param == to.cls->sam->param_count);
    }
    /* Every Coil value may be null. */
    if (from.kind == TY_NULL) return to.kind != TY_VOID && to.kind != TY_CLASS;
    if (from.kind == TY_VOID || from.kind == TY_CLASS) return false;
    /* Every value is an Object (builtins too: they are boxed). */
    if (is_object_type(to)) return true;
    if (from.kind == TY_PARAM && to.kind == TY_OBJECT) return is_subtype(from, to);
    if (from.kind == to.kind) {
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
    bool bits = false; /* hex and binary: all 64 bits, as Java's long literals (0xFFFFFFFFFFFFFFFFL is -1) */
    if (t.len > 2 && t.ptr[0] == '0' && (t.ptr[1] | 0x20) == 'x') {
        bits = true;
        for (size_t i = 2; i < t.len; i++) {
            char c = t.ptr[i];
            if (c == '_') continue;
            unsigned d = c <= '9' ? (unsigned)(c - '0') : (unsigned)((c | 0x20) - 'a' + 10);
            if (v > (UINT64_MAX >> 4)) overflow = true;
            v = v * 16 + d;
        }
    } else if (t.len > 2 && t.ptr[0] == '0' && (t.ptr[1] | 0x20) == 'b') {
        bits = true;
        for (size_t i = 2; i < t.len; i++) {
            if (t.ptr[i] == '_') continue;
            if (v > (UINT64_MAX >> 1)) overflow = true;
            v = v * 2 + (unsigned)(t.ptr[i] - '0');
        }
    } else {
        for (size_t i = 0; i < t.len; i++) {
            if (t.ptr[i] == '_') continue;
            unsigned d = (unsigned)(t.ptr[i] - '0');
            if (v > (UINT64_MAX - d) / 10) overflow = true;
            v = v * 10 + d;
        }
    }
    if (overflow || (!bits && v > (uint64_t)INT64_MAX)) {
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

/* The anonymous class whose bodies are being checked, inside the method
 * (or field initializer) that creates it. */
typedef struct AnonCtx {
    ClassSym *cls;
    unsigned depth;       /* lambda_depth of its bodies: locals below are the creator's */
    bool static_ctx;      /* created in a static context: no object around it */
    struct AnonCtx *prev; /* an anonymous class around this one */
} AnonCtx;

/* The class `levels` objects out from S->cls: each inner or anonymous object
 * keeps the one around it (coil_outer). */
static ClassSym *outer_class_at(Sema *S, unsigned levels) {
    ClassSym *c = S->cls;
    for (unsigned i = 0; i < levels && c; i++) c = c->outer;
    return c;
}

typedef enum { OUTER_FOUND, OUTER_NONE, OUTER_STATIC_ANON } OuterSearch;

static bool below(const ClassSym *a, const ClassSym *b);
static const char *decapitalize(Sema *S, StrView n);

/* Finds the object of class `target` (or a subclass; with `exact`, of target
 * itself) that the code being checked can reach: this one, or one that an
 * inner or anonymous object keeps, `*levels` steps out. */
static OuterSearch find_outer(Sema *S, const ClassSym *target, unsigned *levels, bool exact) {
    ClassSym *c = S->cls;
    if (S->is_static) return OUTER_NONE;
    for (unsigned n = 0; c; n++) {
        if (c == target || (!exact && below(c, target))) {
            *levels = n;
            return OUTER_FOUND;
        }
        if (c->is_anon) {
            AnonCtx *a = S->anon;
            while (a && a->cls != c) a = a->prev;
            if (!a) return OUTER_NONE;
            if (a->static_ctx) return OUTER_STATIC_ANON;
        } else if (!c->is_inner) {
            return OUTER_NONE;
        }
        c = c->outer;
    }
    return OUTER_NONE;
}

/* Marks the classes between S->cls and `levels` out as keeping their outer objects. */
static void use_outer(Sema *S, unsigned levels) {
    ClassSym *c = S->cls;
    for (unsigned i = 0; i < levels; i++, c = c->outer) {
        if (c->is_anon) c->uses_outer = true;
        c->outer->has_inner = true;
    }
    if (S->lambda) S->lambda->uses_this = true;
}

/* The object `levels` out (0: `this`), as an expression. */
static Expr *outer_object(Sema *S, unsigned levels, Span sp) {
    Expr *t = ZNEW(S, Expr);
    t->kind = EXPR_THIS;
    t->span = sp;
    t->outer = (unsigned char)levels;
    use_outer(S, levels);
    set_type(t, self_type(outer_class_at(S, levels)));
    return t;
}

/* The object of `o` (a class around S->cls) for an instance member named
 * `what`, or NULL after an error. */
static Expr *outer_object_of(Sema *S, ClassSym *o, const char *what, StrView name, Span sp) {
    unsigned levels = 0;
    OuterSearch r = find_outer(S, o, &levels, false);
    if (r == OUTER_FOUND) return outer_object(S, levels, sp);
    if (r == OUTER_STATIC_ANON) {
        AnonCtx *a = S->anon;
        error(S, sp, "'%s' is created in a static context, so it has no '%s' object to use", a->cls->qualified,
              a->cls->outer->qualified);
    } else if (S->is_static) {
        error(S, sp, "cannot use instance %s '" SV_FMT "' of '%s' in a static context", what, SV_ARG(name),
              o->qualified);
    } else {
        error(S, sp, "'" SV_FMT "' is an instance %s of '%s'; a static nested class has no '%s' object", SV_ARG(name),
              what, o->qualified, o->qualified);
    }
    return NULL;
}

/* A local of the method creating an anonymous class, used inside it: the
 * class copies it into a field (and so does each anonymous class around it,
 * which creates this one). */
static bool mentions_param(Type t) {
    if (t.kind == TY_PARAM) return true;
    for (unsigned i = 0; (t.kind == TY_OBJECT || t.kind == TY_CLASS) && i < t.nargs; i++) {
        if (mentions_param(t.args[i])) return true;
    }
    return false;
}

static void note_anon_capture(Sema *S, Expr *e, const Local *l) {
    if (mentions_param(l->type)) {
        error(S, e->span, "an anonymous class cannot use '" SV_FMT "', whose type '%s' is a type parameter; use a "
              "lambda, or a nested class with a field for it", SV_ARG(l->name), type_name(l->type));
        return;
    }
    e->anon_capture = true;
    if (S->lambda) S->lambda->uses_this = true;
    for (AnonCtx *a = S->anon; a && l->lambda < a->depth; a = a->prev) {
        ClassSym *c = a->cls;
        bool have = false;
        for (size_t i = 0; i < c->capture_count && !have; i++) {
            have = sv_eq(c->captures[i].name, l->name) && c->captures[i].local_id == l->id;
        }
        if (have) continue;
        Expr *v = ZNEW(S, Expr);
        v->kind = EXPR_NAME;
        v->span = e->span;
        v->as.name = l->name;
        v->ref = REF_LOCAL;
        v->local_id = l->id;
        v->local_decl = l->name.ptr;
        v->anon_capture = a->prev && l->lambda < a->prev->depth;
        v->shared = l->shared && !v->anon_capture; /* the anonymous object keeps a copy */
        set_type(v, l->type);
        AnonCapture cap = {l->name, l->id, l->type, v};
        AnonCapture *grown = arena_alloc(S->arena, (c->capture_count + 1) * sizeof *grown);
        if (c->capture_count) memcpy(grown, c->captures, c->capture_count * sizeof *grown);
        grown[c->capture_count++] = cap;
        c->captures = grown;
    }
}

static Type check_member(Sema *S, Expr *e);
static size_t qualified_super(Sema *S, Expr *sup, bool interfaces);

static Type check_name(Sema *S, Expr *e) {
    StrView name = e->as.name;
    if (is_probe(S, name)) {
        probe_hit(S, PROBE_NAME, ty(TY_ERROR));
        return set_type(e, ty(TY_ERROR));
    }
    Local *l = find_local(S, name);
    if (l) {
        if (S->lambda_depth && l->lambda < S->lambda_depth && !capture_ok(S, l, e->span)) {
            return set_type(e, ty(TY_ERROR));
        }
        e->ref = REF_LOCAL;
        e->local_id = l->id;
        e->local_decl = l->name.ptr;
        e->shared = l->shared;
        if (S->anon && l->lambda < S->anon->depth) {
            note_anon_capture(S, e, l);
            e->shared = false; /* the anonymous object has a copy */
        }
        return set_type(e, l->type);
    }
    FieldSym *f = find_field(S->cls, name);
    for (ClassSym *o = S->cls->outer; !f && !find_method(S->cls, name) && o; o = o->outer) {
        FieldSym *of = find_field(o, name);
        if (!of) continue;
        if (is_static_field(of)) break; /* Outer.x, below */
        /* A field of an object around this one: coil_outer->x */
        Span sp = e->span;
        Expr *obj = outer_object_of(S, o, "field", name, sp);
        if (!obj) return set_type(e, ty(TY_ERROR));
        e->kind = EXPR_MEMBER;
        e->as.member.object = obj;
        e->as.member.name = name;
        e->as.member.name_span = sp;
        return check_member(S, e);
    }
    if (f) {
        if (!is_static_field(f) && S->is_static) {
            error(S, e->span, "cannot use instance field '" SV_FMT "' in a static context",
                  SV_ARG(name));
            return set_type(e, ty(TY_ERROR));
        }
        if (f->owner != S->cls && !check_access(S, f->owner, f->modifiers, name, e->span)) {
            return set_type(e, ty(TY_ERROR));
        }
        if (!is_static_field(f) && S->lambda) S->lambda->uses_this = true;
        note_field_use(S, f, e->span);
        note_state_use(S, f, 0);
        e->ref = REF_FIELD;
        e->sym.field = f;
        return set_type(e, field_type(f, self_type(S->cls)));
    }
    if (find_method(S->cls, name)) {
        error(S, e->span, "method '" SV_FMT "' must be called: " SV_FMT "(...)", SV_ARG(name),
              SV_ARG(name));
        return set_type(e, ty(TY_ERROR));
    }
    for (ClassSym *o = S->cls->outer; o; o = o->outer) {
        FieldSym *of = find_field(o, name);
        if (!of) continue;
        if (!is_static_field(of)) {
            error(S, e->span, "'" SV_FMT "' is an instance field of '%s'; a nested class has no '%s' object",
                  SV_ARG(name), o->qualified, o->qualified);
            return set_type(e, ty(TY_ERROR));
        }
        /* Outer.x */
        Expr *owner = ZNEW(S, Expr);
        owner->kind = EXPR_NAME;
        owner->span = e->span;
        owner->as.name = o->name;
        owner->ref = REF_CLASS;
        owner->sym.cls = o;
        set_type(owner, ty_cls(TY_CLASS, o));
        e->kind = EXPR_MEMBER;
        e->as.member.object = owner;
        e->as.member.name = name;
        e->as.member.name_span = e->span;
        return check_member(S, e);
    }
    Type tp;
    if (lookup_tparam(S, name, &tp)) {
        error(S, e->span, "type parameter '" SV_FMT "' is not a value", SV_ARG(name));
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

static const char *class_label(const ClassSym *c);
static const char *expr_path(Sema *S, const Expr *e);

/* Outer.this: this object, or one around it that inner and anonymous objects keep. */
static Type check_qualified_this(Sema *S, Expr *e) {
    const Expr *q = e->as.this_.qual;
    const char *path = expr_path(S, q);
    ClassSym *c = NULL;
    if (path) c = strchr(path, '.') ? find_class(S, path) : lookup_class_name(S, S->file, sv_from_cstr(path));
    if (!c && q->kind == EXPR_MEMBER) {
        Type t = check_expr(S, (Expr *)q); /* Outer.Inner */
        if (t.kind == TY_CLASS) c = t.cls;
    }
    if (!c) {
        error(S, q->span, "cannot find class '%s'", path ? path : "?");
        return set_type(e, ty(TY_ERROR));
    }
    if (S->is_static) {
        error(S, e->span, "cannot use '%s.this' in a static context", class_label(c));
        return set_type(e, ty(TY_ERROR));
    }
    ClassSym *at = S->cls;
    while (at && at != c) at = at->outer;
    if (!at) {
        error(S, e->span, "'%s' is not a class around '%s'", class_label(c), S->cls->qualified);
        return set_type(e, ty(TY_ERROR));
    }
    unsigned levels = 0;
    if (find_outer(S, c, &levels, true) != OUTER_FOUND) {
        error(S, e->span, "'%s' has no '%s' object: %s", S->cls->qualified, class_label(c),
              "only inner (non-static) and anonymous classes keep the object around them");
        return set_type(e, ty(TY_ERROR));
    }
    e->outer = (unsigned char)levels;
    use_outer(S, levels);
    if (!levels && S->lambda) S->lambda->uses_this = true;
    return set_type(e, self_type(c));
}

static Type check_member(Sema *S, Expr *e) {
    StrView name = e->as.member.name;
    Span nsp = e->as.member.name_span;
    if (e->as.member.object->kind == EXPR_SUPER) {
        if (is_probe(S, name) && S->cls->superclass) {
            Type st = *S->cls->superclass;
            if (e->as.member.object->as.super_.qual) { /* A.super.name */
                size_t at = qualified_super(S, e->as.member.object, true);
                if (at != (size_t)-1) st = S->cls->supers[at];
            }
            probe_hit(S, PROBE_MEMBER, st);
        }
        error(S, e->span, "'super." SV_FMT "' is not supported; fields are inherited, so use '" SV_FMT "'",
              SV_ARG(name), SV_ARG(name));
        return set_type(e, ty(TY_ERROR));
    }
    Type ot = builtin_type_as_class(S, e->as.member.object) ? e->as.member.object->type
                                                            : check_expr(S, e->as.member.object);
    if (is_probe(S, name)) {
        probe_hit(S, PROBE_MEMBER, ot);
        return set_type(e, ty(TY_ERROR));
    }
    if (ot.kind == TY_ERROR) return set_type(e, ot);
    if (ot.kind == TY_PARAM) {
        error(S, nsp, "type parameter '%s' has no fields; it is not known to be a class with field '" SV_FMT "'",
              type_name(ot), SV_ARG(name));
        return set_type(e, ty(TY_ERROR));
    }
    if (ot.kind != TY_CLASS && ot.kind != TY_OBJECT) {
        error(S, nsp, "type '%s' has no member '" SV_FMT "'", type_name(ot), SV_ARG(name));
        return set_type(e, ty(TY_ERROR));
    }
    ClassSym *c = ot.cls;
    FieldSym *f = find_field(c, name);
    if (!f && ot.kind == TY_CLASS) {
        ClassSym *n = c->library == LIB_NONE ? nested_named(S, c, name) : NULL; /* Outer.Inner */
        if (c->library != LIB_NONE) { /* ProcessBuilder.Redirect */
            StrBuf b = {0};
            sb_append(&b, c->qualified);
            sb_append(&b, ".");
            sb_append_sv(&b, name);
            n = find_class(S, b.data);
            sb_free(&b);
        }
        if (n) {
            e->ref = REF_CLASS;
            e->sym.cls = n;
            return set_type(e, ty_cls(TY_CLASS, n));
        }
    }
    if (!f && ot.kind == TY_CLASS && c->needs_websocket) {
        /* ConcurrentWebSocketSessionDecorator.OverflowStrategy */
        for (size_t i = 0; i < S->libs.len; i++) {
            ClassSym *n = S->libs.items[i];
            size_t len = strlen(c->qualified);
            if (strncmp(n->qualified, c->qualified, len) != 0 || n->qualified[len] != '.' ||
                !sv_eq_cstr(name, n->qualified + len + 1)) {
                continue;
            }
            e->ref = REF_CLASS;
            e->sym.cls = note_class(S, n);
            return set_type(e, ty_cls(TY_CLASS, n));
        }
    }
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
    if (is_static_field(f) || (e->as.member.object->kind == EXPR_THIS && !e->as.member.object->outer)) {
        note_field_use(S, f, e->span);
    }
    if (e->as.member.object->kind == EXPR_THIS) note_state_use(S, f, e->as.member.object->outer);
    e->ref = REF_FIELD;
    e->sym.field = f;
    return set_type(e, ot.kind == TY_OBJECT ? field_type(f, ot) : f->type);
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
    size_t n;
    MethodSym **ms = class_methods(c, &n);
    for (size_t i = 0; i < n; i++) {
        if (sv_eq(ms[i]->name, name) && ms[i]->kind != MK_BRIDGE) return true;
    }
    return false;
}

/* One overload under consideration, its type parameters bound. */
typedef struct {
    MethodSym *m;
    const Type *targs; /* bindings of the owner's type parameters, or NULL */
    Type *margs;       /* bindings of a generic method's own type parameters */
    bool *mbound;      /* which of those are known (the rest come from lambdas) */
    Type *params;      /* parameter types after substitution */
    Type ret;
    bool infer_failed;
    bool infer_conflict; /* the bindings disagree (vs. some left unknown) */
} Cand;

/* What overload resolution chose. */
typedef struct {
    MethodSym *m;
    const Type *targs;
    const Type *margs;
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

/* Bindings being inferred: the owner's type parameters (when not fixed by a
 * receiver) and the method's own. */
typedef struct {
    const ClassSym *cls; /* NULL: the owner's parameters are not inferred */
    Type *cb;
    bool *cbd;
    const MethodSym *m;
    Type *mb;
    bool *mbd;
} Binds;

static bool bind_one(Type *b, bool *bound, Type a) {
    if (a.kind == TY_NULL || a.kind == TY_ERROR || a.kind == TY_VOID || a.kind == TY_CLASS || a.kind == TY_LAMBDA) {
        return true;
    }
    if (!*bound) {
        *b = a;
        *bound = true;
        return true;
    }
    if (type_eq(*b, a)) return true;
    if (is_numeric(*b) && is_numeric(a)) {
        if (numeric_rank(a) > numeric_rank(*b)) *b = a;
        return true;
    }
    return false;
}

/* Infers type parameters by matching pattern p against actual type a. */
static bool unify(const Binds *B, Type p, Type a) {
    if (p.kind == TY_PARAM) {
        if (p.meth && p.meth == B->m) return bind_one(&B->mb[p.param], &B->mbd[p.param], a);
        if (!p.meth && B->cls && p.cls == B->cls) return bind_one(&B->cb[p.param], &B->cbd[p.param], a);
        return true;
    }
    if (p.kind == TY_OBJECT && p.nargs && (a.kind == TY_OBJECT || a.kind == TY_PARAM)) {
        Type up;
        if (!as_super(a, p.cls, &up)) return true; /* assignability reports it */
        for (unsigned i = 0; i < p.nargs; i++) {
            if (!unify(B, p.args[i], up.args[i])) return false;
        }
    }
    return true;
}

/* The same for an argument. A parameter of type T takes subtypes of what T
 * already is, from the target type or an argument before it. */
static bool unify_arg(const Binds *B, Type p, Type a) {
    if (p.kind == TY_PARAM) {
        bool own = p.meth && p.meth == B->m, cls = !p.meth && B->cls && p.cls == B->cls;
        if (own && B->mbd[p.param] && assignable(a, B->mb[p.param], NULL)) return true;
        if (cls && B->cbd[p.param] && assignable(a, B->cb[p.param], NULL)) return true;
    }
    return unify(B, p, a);
}

/* Does t mention type parameter `param` of class `cls` (or of method m)? */
static bool mentions(Type t, const ClassSym *cls, const MethodSym *m, unsigned param) {
    if (t.kind == TY_PARAM) return t.param == param && (m ? t.meth == m : (!t.meth && t.cls == cls));
    for (unsigned i = 0; i < t.nargs; i++) {
        if (mentions(t.args[i], cls, m, param)) return true;
    }
    return false;
}

static bool method_mentions(const MethodSym *m, const ClassSym *cls, const MethodSym *gm, unsigned param) {
    if (mentions(m->ret, cls, gm, param)) return true;
    for (size_t i = 0; i < m->param_count; i++) {
        if (mentions(m->params[i], cls, gm, param)) return true;
    }
    return false;
}

/* Binds m's type parameters (the owner's from the receiver, or inferred for
 * a static method or constructor of a generic class; the method's own from
 * the target type and the arguments) and substitutes. Method type
 * parameters used only in lambda results stay open (mbound false) until the
 * lambdas are checked. */
static bool prepare(MethodSym *m, const Type *targs, const Type *args, size_t argc, bool var,
                    const Type *expect, Cand *c) {
    memset(c, 0, sizeof *c);
    c->m = m;
    unsigned tn = m->owner->tparam_count, mn = m->tparam_count;
    bool infer_cls = tn && !targs;
    if (infer_cls || mn) {
        Binds B = {0};
        bool cbd[8] = {0};
        if (infer_cls) {
            B.cls = m->owner;
            B.cb = arena_alloc(type_arena, tn * sizeof *B.cb);
            B.cbd = cbd;
        }
        if (mn) {
            B.m = m;
            B.mb = arena_alloc(type_arena, mn * sizeof *B.mb);
            B.mbd = arena_alloc(type_arena, mn * sizeof *B.mbd);
            memset(B.mbd, 0, mn * sizeof *B.mbd);
            for (unsigned i = 0; i < mn; i++) B.mb[i] = ty(TY_ERROR);
        }
        if (expect && expect->kind == TY_OBJECT && m->ret.kind == TY_OBJECT) {
            Type up;
            Type r = infer_cls ? m->ret : subst(m->ret, m->owner, targs);
            if (as_super(r, expect->cls, &up)) unify(&B, up, *expect);
        }
        for (size_t i = 0; i < argc; i++) {
            if (!var && i >= m->param_count) break;
            if (var && !m->varargs) break;
            Type pt = param_at(m->params, m, i, var);
            if (!infer_cls) pt = subst(pt, m->owner, targs);
            if (!unify_arg(&B, pt, args[i])) {
                c->infer_failed = c->infer_conflict = true;
                return false;
            }
        }
        for (unsigned i = 0; i < tn && infer_cls; i++) {
            if (cbd[i]) continue;
            if (method_mentions(m, m->owner, NULL, i)) {
                c->infer_failed = true;
                return false;
            }
            B.cb[i] = ty(TY_ERROR); /* unused by this method */
        }
        for (unsigned i = 0; i < mn; i++) {
            if (B.mbd[i] || !method_mentions(m, NULL, m, i)) continue;
            /* Open: allowed only if a lambda argument's result can supply it. */
            bool from_lambda = false;
            for (size_t k = 0; k < argc && !from_lambda; k++) {
                if (args[k].kind == TY_LAMBDA && (var || k < m->param_count)) {
                    from_lambda = mentions(param_at(m->params, m, k, var), NULL, m, i);
                }
            }
            if (!from_lambda) {
                c->infer_failed = true;
                return false;
            }
            B.mb[i] = ty_cls(TY_PARAM, NULL);
            B.mb[i].meth = m;
            B.mb[i].param = i;
        }
        if (infer_cls) targs = B.cb;
        c->margs = B.mb;
        c->mbound = B.mbd;
    }
    c->targs = targs;
    c->params = m->param_count ? arena_alloc(type_arena, m->param_count * sizeof *c->params) : NULL;
    for (size_t i = 0; i < m->param_count; i++) c->params[i] = subst_in(m->params[i], m->owner, targs, m, c->margs);
    c->ret = subst_in(m->ret, m->owner, targs, m, c->margs);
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
            Type pt = param_at(c->params, m, i, var);
            /* A lambda's target may still mention an open method type parameter. */
            if (args[i].kind == TY_LAMBDA && pt.kind == TY_OBJECT && pt.cls->is_functional) {
                if (args[i].param != ~0u && args[i].param != pt.cls->sam->param_count) return false;
                continue;
            }
            if (!assignable(args[i], pt, arg_exprs[i])) return false;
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

static Type check_lambda(Sema *S, Expr *e, Type target, bool infer_ret);
static void loose_lambdas(Sema *S, Expr **exprs, size_t n);

/* After choosing c: checks the lambda arguments against their parameter
 * types, binding the method type parameters their results determine. */
static bool finish_lambdas(Sema *S, Cand *c, const Type *args, Expr **arg_exprs, size_t argc, bool var) {
    MethodSym *m = c->m;
    bool ok = true;
    for (size_t i = 0; i < argc; i++) {
        if (args[i].kind != TY_LAMBDA) continue;
        Type pt = param_at(c->params, m, i, var);
        bool open = false;
        for (unsigned k = 0; k < m->tparam_count; k++) open = open || (!c->mbound[k] && mentions(pt, NULL, m, k));
        Type got = check_lambda(S, arg_exprs[i], pt, open);
        if (got.kind == TY_ERROR) {
            ok = false;
            continue;
        }
        if (!open) continue;
        /* The interface method's result, in terms of the open parameters. */
        LambdaInfo *li = arg_exprs[i]->kind == EXPR_LAMBDA ? arg_exprs[i]->as.lambda.info
                                                            : arg_exprs[i]->as.mref.lowered->as.lambda.info;
        Binds B = {0};
        B.m = m;
        B.mb = c->margs;
        B.mbd = c->mbound;
        if (!unify(&B, li->ret, got) || got.kind == TY_VOID) {
            error(S, arg_exprs[i]->span, "cannot infer type arguments for '" SV_FMT "' from this lambda's result",
                  SV_ARG(m->name));
            return false;
        }
        for (size_t k = 0; k < m->param_count; k++) c->params[k] = subst_in(c->params[k], NULL, NULL, m, c->margs);
        c->ret = subst_in(c->ret, NULL, NULL, m, c->margs);
        li->ret = subst_in(li->ret, NULL, NULL, m, c->margs);
        li->iface = subst_in(li->iface, NULL, NULL, m, c->margs);
        for (size_t k = 0; k < li->param_count; k++) li->params[k] = subst_in(li->params[k], NULL, NULL, m, c->margs);
    }
    for (unsigned k = 0; ok && k < m->tparam_count; k++) {
        if (!c->mbound[k] && method_mentions(m, NULL, m, k)) {
            bool still = false;
            for (size_t i = 0; i < m->param_count; i++) still = still || mentions(c->params[i], NULL, m, k);
            if (still || mentions(c->ret, NULL, m, k)) {
                error(S, arg_exprs[0] ? arg_exprs[0]->span : arg_exprs[0]->span,
                      "cannot infer type argument '%s' of '" SV_FMT "'", m->tparams[k], SV_ARG(m->name));
                return false;
            }
        }
    }
    return ok;
}

/* The inferred type arguments of a generic method must fit their bounds. */
static bool method_bounds_ok(Sema *S, const Cand *c, Span sp) {
    const MethodSym *m = c->m;
    for (unsigned i = 0; m->tbounds && i < m->tparam_count; i++) {
        Type arg = c->margs[i];
        if (arg.kind == TY_ERROR) continue;
        for (unsigned k = 0; k < m->tbound_counts[i]; k++) {
            Type b = subst_in(m->tbounds[i][k], m->owner, c->targs, m, c->margs);
            if (b.kind == TY_ERROR || assignable(arg, b, NULL) || is_subtype(arg, b)) continue;
            error(S, sp, "inferred type '%s' for type parameter '%s' of '" SV_FMT "' is not within its bounds (it "
                  "must be a '%s')", type_name(arg), m->tparams[i], SV_ARG(m->name), type_name(b));
            return false;
        }
    }
    return true;
}

static void mute(void *ctx, DiagLevel level, const SourceFile *src, size_t offset, size_t length,
                 const char *message) {
    (void)ctx, (void)level, (void)src, (void)offset, (void)length, (void)message;
}

/* For an editor: no overload fits (the call is being typed), but the bodies of
 * its lambdas should still be checked, with the parameter types of the method
 * that is most likely meant. Says nothing: the call was reported. */
static void typed_lambdas(Sema *S, const MethodVec *cands, Type recv, const Type *args, Expr **arg_exprs,
                          size_t argc) {
    MethodSym *best = NULL;
    for (size_t i = 0; i < cands->len; i++) {
        MethodSym *m = cands->items[i];
        if (!best || (best->param_count != argc && m->param_count == argc)) best = m;
    }
    Diag quiet = {0}, *saved = S->diag;
    quiet.sink = mute;
    size_t mark = S->thrown.len;
    for (size_t i = 0; best && i < argc && i < best->param_count; i++) {
        if (args[i].kind != TY_LAMBDA) continue;
        Type pt = best->params[i];
        if (recv.kind != TY_ERROR) pt = subst(pt, best->owner, owner_args(recv, best->owner));
        if (pt.kind != TY_OBJECT || !pt.cls->is_functional) continue;
        S->diag = &quiet;
        check_lambda(S, arg_exprs[i], pt, true);
        S->diag = saved;
    }
    S->thrown.len = mark;
    loose_lambdas(S, arg_exprs, argc);
}

/* Picks the overload of `name` among `list` for the given arguments, or
 * reports why none fits. Java rules: first without variable arity, then
 * with it; among the applicable candidates, the unique most specific one.
 * `recv` is the receiver's type (TY_ERROR: none, so a generic owner's type
 * arguments are inferred); inherited methods see it as their owner. */
static bool resolve_in(Sema *S, MethodSym **list, size_t n, StrView name, Span sp, Type recv,
                       const Type *expect, const Type *args, Expr **arg_exprs, size_t argc, Resolved *out) {
    MethodVec cands = {0};
    CandVec fits = {0};
    bool found = false, infer_failed = false, infer_conflict = false, var = false;
    bool ctor = n && (list[0]->kind == MK_CTOR || list[0]->kind == MK_DEFAULT_CTOR);
    const char *what = ctor ? "constructor" : "method";
    memset(out, 0, sizeof *out);
    for (size_t i = 0; i < n; i++) {
        if (sv_eq(list[i]->name, name) && list[i]->kind != MK_BRIDGE) vec_push(&cands, list[i]);
    }
    for (size_t i = 0; i < argc; i++) {
        if (args[i].kind == TY_ERROR) goto done; /* already reported */
    }
    for (int phase = 0; phase < 2 && fits.len == 0; phase++) {
        var = phase == 1;
        for (size_t i = 0; i < cands.len; i++) {
            Cand c;
            if (var && !cands.items[i]->varargs) continue;
            const Type *targs = recv.kind != TY_ERROR ? owner_args(recv, cands.items[i]->owner) : NULL;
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
            Cand *c = &fits.items[best.items[0]];
            if (finish_lambdas(S, c, args, arg_exprs, argc, var) && method_bounds_ok(S, c, sp)) {
                out->m = c->m;
                out->targs = c->targs;
                out->margs = c->margs;
                out->ret = c->ret;
                out->packed = var;
                if (var) out->pack = c->params[c->m->param_count - 1];
                found = true;
            }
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
        prepare(m, recv.kind != TY_ERROR ? owner_args(recv, m->owner) : NULL, args, argc, m->varargs, expect, &c);
        size_t pc = m->param_count;
        size_t min = m->varargs ? pc - 1 : pc;
        bool count_ok = (m->variadic || m->varargs) ? argc >= min : argc == pc;
        if (!count_ok) {
            error(S, sp, "%s '%s' expects %s%zu argument%s, found %zu", what, signature(S, m),
                  (m->variadic || m->varargs) ? "at least " : "", min, min == 1 ? "" : "s", argc);
        } else {
            for (size_t i = 0; i < argc; i++) {
                bool printable_only = m->variadic && i >= pc;
                Type want = printable_only ? ty(TY_STRING) : param_at(c.params ? c.params : m->params, m, i, m->varargs);
                if (printable_only ? !is_printable(args[i]) : !assignable(args[i], want, arg_exprs[i])) {
                    if (!printable_only && args[i].kind == TY_LAMBDA) {
                        error(S, arg_exprs[i]->span, "argument %zu of '%s': a lambda needs a functional interface "
                              "with a method of %u parameter%s, not '%s'", i + 1, signature(S, m), args[i].param,
                              args[i].param == 1 ? "" : "s", type_name(want));
                    } else if (!printable_only) {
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
    if (!found && S->world) typed_lambdas(S, &cands, recv, args, arg_exprs, argc);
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

/* Like check_args, for a call of list's `name` through recv. If only one
 * method can be meant, its parameter types help to infer the type arguments
 * of calls among the arguments: found.orElse(ResponseEntity.notFound()). */
static Type *check_args_for(Sema *S, const ExprList *args, MethodSym **list, size_t n, StrView name, Type recv) {
    const MethodSym *m = NULL;
    size_t fits = 0;
    for (size_t i = 0; i < n; i++) {
        if (!sv_eq(list[i]->name, name) || list[i]->kind == MK_BRIDGE) continue;
        if (list[i]->param_count != args->count && !list[i]->varargs && !list[i]->variadic) continue;
        m = list[i];
        fits++;
    }
    if (fits != 1 || m->varargs || m->variadic) m = NULL;
    Type *types = xmalloc((args->count + 1) * sizeof *types);
    for (size_t i = 0; i < args->count; i++) {
        Expr *a = args->items[i];
        bool helps = m && (a->kind == EXPR_CALL || a->kind == EXPR_NEW || a->kind == EXPR_COND);
        Type p = helps ? m->params[i] : ty(TY_ERROR);
        for (unsigned k = 0; helps && k < m->tparam_count; k++) helps = !mentions(p, NULL, m, k);
        const Type *targs = helps && recv.kind == TY_OBJECT ? owner_args(recv, m->owner) : NULL;
        if (targs) {
            p = subst(p, m->owner, targs);
        } else {
            for (unsigned k = 0; helps && k < m->owner->tparam_count; k++) helps = !mentions(p, m->owner, NULL, k);
        }
        types[i] = helps ? check_value_to(S, a, p) : check_value(S, a);
    }
    return types;
}

/* Checks call/new arguments; returns their types (caller frees). */
static Type *check_args(Sema *S, const ExprList *args) {
    Type *types = xmalloc((args->count + 1) * sizeof *types);
    for (size_t i = 0; i < args->count; i++) types[i] = check_value(S, args->items[i]);
    return types;
}

/* ---- Checked exceptions ----------------------------------------------------
 * As in Java: an Exception that is neither a RuntimeException nor an Error
 * must be caught, or declared with `throws`. Thrown values of builtin types
 * are unchecked. S->thrown collects the sites in the code being checked; a
 * try statement removes those its clauses catch. */

static bool is_throwable(const Sema *S, Type t) {
    Type up;
    return S->throwable_cls && as_super(t, S->throwable_cls, &up);
}

static bool is_checked(const Sema *S, Type t) {
    Type up;
    return is_throwable(S, t) && !as_super(t, S->runtime_exc_cls, &up) && !as_super(t, S->error_cls, &up);
}

static bool covered_by(Type t, const Type *list, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (is_subtype(t, list[i])) return true;
    }
    return false;
}

static void note_throw(Sema *S, Type t, Span sp, const MethodSym *via) {
    if (!is_checked(S, t)) return;
    ThrowSite site = {t, sp, via};
    vec_push(&S->thrown, site);
}

static void note_throws(Sema *S, const MethodSym *m, Span sp) {
    for (size_t i = 0; i < m->throws_count; i++) note_throw(S, m->throws[i], sp, m);
}

/* Reports the sites since `mark` that `throws` does not declare, and drops
 * them all. `fix` ends the message: what to do about it. */
static void check_thrown(Sema *S, size_t mark, const Type *throws, size_t n, const char *fix) {
    for (size_t i = mark; i < S->thrown.len; i++) {
        ThrowSite t = S->thrown.items[i];
        if (covered_by(t.type, throws, n)) continue;
        if (t.via) {
            error(S, t.span, "unhandled exception '%s', thrown by '%s'; %s", type_name(t.type), signature(S, t.via), fix);
        } else {
            error(S, t.span, "unhandled exception '%s'; %s", type_name(t.type), fix);
        }
    }
    S->thrown.len = mark;
}

static const char *expr_path(Sema *S, const Expr *e);

/* The superclass of S->cls that Name.super names: an index into its supers,
 * or (size_t)-1 after an error. Interfaces count only for method calls. */
static size_t qualified_super(Sema *S, Expr *sup, bool interfaces) {
    const char *path = expr_path(S, sup->as.super_.qual);
    ClassSym *q = NULL;
    if (path) q = strchr(path, '.') ? find_class(S, path) : lookup_class_name(S, S->file, sv_from_cstr(path));
    if (!q) {
        error(S, sup->as.super_.qual->span, "cannot find class '%s'", path ? path : "?");
        return (size_t)-1;
    }
    size_t n = interfaces ? S->cls->super_count : S->cls->superclass_count;
    for (size_t i = 0; i < n; i++) {
        if (S->cls->supers[i].cls == q) {
            sup->as.super_.index = (unsigned)i;
            return i;
        }
    }
    error(S, sup->as.super_.qual->span, "'%s' is not a direct superclass of '%s'", class_label(q), S->cls->qualified);
    return (size_t)-1;
}

/* Is e one of the this(...) / super(...) statements that start its constructor? */
static bool is_lead_call(const Sema *S, const Expr *e) {
    const MethodSym *m = S->method;
    if (!m || m->kind != MK_CTOR) return false;
    for (size_t i = 0; i < m->lead; i++) {
        if (m->decl->body->as.block.items[i]->as.expr == e) return true;
    }
    return false;
}

/* this(...): delegation to another constructor of the same class;
 * super(...): the superclass constructor that starts this one. An exception
 * class with several superclasses picks one with Name.super(...); plain
 * super(...) is the first. */
static Type check_this_call(Sema *S, Expr *e) {
    Expr *callee = e->as.call.callee;
    ExprList *args = &e->as.call.args;
    bool is_super = callee->kind == EXPR_SUPER;
    const char *kw = is_super ? "super" : "this";
    bool ok = is_lead_call(S, e);
    if (!ok) error(S, e->span, "call to '%s(...)' must be the first statement in a constructor", kw);
    ClassSym *c = S->cls;
    size_t index = 0;
    Type recv = self_type(c);
    if (is_super) {
        if (!c->superclass) {
            Type *types = check_args(S, args);
            free(types);
            error(S, e->span, "'%s' has no superclass to call with 'super(...)'", c->qualified);
            return set_type(e, ty(TY_ERROR));
        }
        if (callee->as.super_.qual) index = qualified_super(S, callee, false);
        if (index == (size_t)-1) {
            Type *types = check_args(S, args);
            free(types);
            return set_type(e, ty(TY_ERROR));
        }
        if (S->method && S->method->kind == MK_CTOR) {
            if (ok && S->method->super_calls[index]) {
                error(S, e->span, "the constructor of '%s' was already called", class_label(c->supers[index].cls));
            }
            S->method->super_calls[index] = e;
        }
        recv = c->supers[index];
        c = recv.cls;
    }
    Type *types = check_args(S, args);
    Resolved r;
    bool found = resolve_in(S, c->ctors, c->ctor_count, c->name, e->span, recv, NULL, types, args->items,
                            args->count, &r);
    free(types);
    if (!found) return set_type(e, ty(TY_ERROR));
    if (is_super && !check_access(S, c, r.m->modifiers, c->name, e->span)) return set_type(e, ty(TY_ERROR));
    note_packing(e, &r);
    callee->ref = REF_METHOD;
    callee->sym.method = r.m;
    note_throws(S, r.m, e->span);
    if (ok && is_super) S->method->super_ctors[index] = r.m;
    if (ok && !is_super) S->method->delegate = r.m;
    return set_type(e, ty(TY_VOID));
}

/* Library classes that X.class works for: values that a column can have. */
static bool is_value_class(const ClassSym *c) {
    static const char *const values[] = {"Object", "Date", "DateTime", "Instant", "Duration", "UUID",
                                         "JsonNode", "ObjectNode", "ArrayNode"};
    for (size_t i = 0; c->library != LIB_NONE && c->display && i < sizeof values / sizeof *values; i++) {
        if (strcmp(c->display, values[i]) == 0) return true;
    }
    return false;
}

static bool is_filter_class(const ClassSym *c) {
    return c->library != LIB_NONE && strncmp(c->qualified, "coil.security.", 14) == 0 && strlen(c->qualified) > 6 &&
           strcmp(c->qualified + strlen(c->qualified) - 6, "Filter") == 0;
}

bool sema_class_literal(const ClassSym *c) {
    return c->library == LIB_NONE || c->library == LIB_BUILTIN || is_value_class(c) || is_filter_class(c);
}

/* X.class: a Class<X>. */
static Type check_class_lit(Sema *S, Expr *e) {
    Expr *t = e->as.class_lit.type;
    Type bt;
    if (t->kind == EXPR_NAME && builtin_type(t->as.name, &bt)) {
        return set_type(e, ty_generic(S->class_cls, &bt, 1));
    }
    const char *path = expr_path(S, t);
    ClassSym *c = NULL;
    const char *dot = path ? strchr(path, '.') : NULL;
    if (path) c = dot ? find_class(S, path) : lookup_class_name(S, S->file, sv_from_cstr(path));
    if (!c && dot) {
        /* Outer.Inner.class */
        StrView first = {path, (size_t)(dot - path)};
        ClassSym *outer = lookup_class_name(S, S->file, first);
        if (outer) {
            StrBuf b = {0};
            sb_printf(&b, "%s%s", outer->qualified, dot);
            c = find_class(S, b.data);
            sb_free(&b);
        }
    }
    if (!c) {
        error(S, t->span, "cannot find class '%s'", path ? path : "?");
        return set_type(e, ty(TY_ERROR));
    }
    if (c->library != LIB_NONE && !is_filter_class(c) && !is_value_class(c)) {
        error(S, e->span, "'.class' is only supported for builtin types, dates, UUID and project classes, not '%s'", class_label(c));
        return set_type(e, ty(TY_ERROR));
    }
    if (!c->is_public && strcmp(c->package, S->file->package) != 0) {
        error(S, t->span, "class '%s' is not public in package '%s'", c->qualified, c->package);
        return set_type(e, ty(TY_ERROR));
    }
    c->class_lit_used = true;
    Type arg = ty_cls(TY_OBJECT, c);
    return set_type(e, ty_generic(S->class_cls, &arg, 1));
}

/* A test makes mocks of t: its methods, and its superclasses', ask the mock. */
static bool mark_mocked(Sema *S, Type t, const FileScope *file, Span span) {
    if (t.kind == TY_ERROR) return false;
    ClassSym *c = t.kind == TY_OBJECT ? t.cls : NULL;
    const char *why = !c                                         ? "it is not a class"
                      : c->library != LIB_NONE || c->prelude     ? "it is not a class of the project"
                      : c->is_enum                               ? "it is an enum"
                      : c->is_record                             ? "it is a record"
                      : c->is_throwable                          ? "it is an exception class"
                      : c->is_inner || c->is_anon                ? "it is an inner class"
                      : c->tparam_count                          ? "it is generic"
                      : c->is_application                        ? "it is the application"
                                                                 : NULL;
    if (why) {
        error_in(S, file, span, "cannot mock '%s': %s", type_name(t), why);
        return false;
    }
    c->mocked = true;
    for (ClassSym *s = c; s && !s->is_interface; s = s->superclass ? s->superclass->cls : NULL) {
        if (s->library == LIB_NONE) s->mock_hooks = true;
    }
    return true;
}

/* new C(args) */
static void check_thrown(Sema *S, size_t mark, const Type *declared, size_t declared_count, const char *fix);
static void check_stmt(Sema *S, Stmt *s);
static bool always_returns(const Stmt *s);

static Type check_array_init(Sema *S, Expr *e, Type t);
static void declare_local(Sema *S, StrView name, Span sp, Type type, bool is_final);

static ClassSym *anon_class_of(Sema *S, const Expr *e) {
    for (size_t i = S->classes.len; i-- > 0;) {
        if (S->classes.items[i]->anon_expr == e) return S->classes.items[i];
    }
    return NULL;
}

/* The bodies of an anonymous class, where it is created: its methods see
 * the creator's locals (copies, so they must be effectively final) and the
 * creator's object. */
static void check_anon_bodies(Sema *S, ClassSym *c) {
    AnonCtx ctx = {c, S->lambda_depth + 1, S->is_static, S->anon};
    ClassSym *saved_cls = S->cls;
    MethodSym *saved_m = S->method, *saved_tp = S->tp_method;
    FieldSym *saved_f = S->field;
    LambdaInfo *saved_l = S->lambda;
    bool saved_static = S->is_static;
    unsigned saved_loop = S->loop_depth, saved_break = S->break_depth;
    size_t saved_labels = S->labels.len, saved_label_base = S->label_base, saved_local_base = S->local_base;
    struct YieldCtx *saved_yield = S->yield;
    const Expr *saved_ee = S->expect_expr;
    Type saved_et = S->expect;
    size_t locals = S->locals.len, thrown = S->thrown.len;
    S->anon = &ctx;
    S->lambda_depth++;
    S->cls = c;
    S->lambda = NULL;
    S->yield = NULL;
    S->loop_depth = S->break_depth = 0;
    S->label_base = S->labels.len;
    S->local_base = S->locals.len;
    S->expect_expr = NULL;
    for (size_t i = 0; i < c->field_count; i++) {
        FieldSym *f = c->fields[i];
        if (is_static_field(f)) {
            error(S, f->decl->name_span, "an anonymous class cannot have static fields");
            continue;
        }
        if (!f->decl->init) continue;
        S->method = NULL;
        S->field = f;
        S->is_static = false;
        size_t mark = S->thrown.len;
        if (f->decl->init->kind == EXPR_ARRAY_INIT) {
            check_array_init(S, f->decl->init, f->type);
        } else {
            Type t = check_value_to(S, f->decl->init, f->type);
            check_assignable(S, t, f->type, f->decl->init, "");
        }
        check_thrown(S, mark, NULL, 0, "a field initializer cannot throw it; assign the field in a method");
        S->thrown.len = mark;
    }
    S->field = NULL;
    for (size_t i = 0; i < c->method_count; i++) {
        MethodSym *m = c->methods[i];
        if (m->kind != MK_USER || !m->decl->body) continue;
        if (is_static_method(m)) {
            error(S, m->decl->name_span, "an anonymous class cannot have static methods");
            continue;
        }
        size_t mark = S->locals.len, tmark = S->thrown.len;
        S->method = m;
        S->tp_method = m;
        S->is_static = false;
        S->loop_depth = S->break_depth = 0;
        for (size_t k = 0; k < m->param_count; k++) {
            const Param *p = &m->decl->params[k];
            declare_local(S, p->name, p->span, m->params[k], p->is_final);
        }
        check_stmt(S, m->decl->body);
        check_thrown(S, tmark, m->throws, m->throws_count, "catch it, or declare it with 'throws' on the method");
        if (m->ret.kind != TY_VOID && m->ret.kind != TY_ERROR && !always_returns(m->decl->body)) {
            error(S, m->decl->name_span, "missing return statement in method '" SV_FMT "'", SV_ARG(m->name));
        }
        S->locals.len = mark;
        S->thrown.len = tmark;
    }
    c->anon_checked = true;
    S->anon = ctx.prev;
    S->lambda_depth--;
    S->cls = saved_cls;
    S->method = saved_m;
    S->tp_method = saved_tp;
    S->field = saved_f;
    S->lambda = saved_l;
    S->is_static = saved_static;
    S->loop_depth = saved_loop;
    S->break_depth = saved_break;
    S->labels.len = saved_labels;
    S->label_base = saved_label_base;
    S->local_base = saved_local_base;
    S->yield = saved_yield;
    S->expect_expr = saved_ee;
    S->expect = saved_et;
    S->locals.len = locals;
    S->thrown.len = thrown;
}

/* new X(args) { ... } */
static Type check_anon_new(Sema *S, Expr *e) {
    ClassSym *c = anon_class_of(S, e);
    ExprList *args = &e->as.new_obj.args;
    if (!c || (!c->super_count && !c->decl->extend_count && !c->decl->implement_count)) {
        Type *types = check_args(S, args);
        free(types);
        return set_type(e, ty(TY_ERROR)); /* reported with its header */
    }
    if (c->superclass) {
        /* The arguments go to the superclass's constructor. */
        Type st = *c->superclass;
        ClassSym *sc = st.cls;
        Type *types = check_args_for(S, args, sc->ctors, sc->ctor_count, sc->name, st);
        Resolved r = {0};
        bool found = resolve_in(S, sc->ctors, sc->ctor_count, sc->name, e->as.new_obj.type->span, st, NULL, types,
                                args->items, args->count, &r);
        free(types);
        if (found && (r.m->modifiers & MOD_PRIVATE) && top_class(sc) != top_class(c)) {
            error(S, e->as.new_obj.type->span, "constructor '%s' is not accessible here", signature(S, r.m));
            found = false;
        }
        if (!found) return set_type(e, ty(TY_ERROR));
        note_packing(e, &r);
        note_throws(S, r.m, e->span);
        e->sym.method = r.m;
    } else {
        Type *types = check_args(S, args);
        free(types);
        if (args->count) {
            error(S, args->items[0]->span, "an anonymous class %s%s takes no arguments",
                  c->super_count ? "implementing interface " : "extending Object",
                  c->super_count ? class_label(c->supers[0].cls) : "");
            return set_type(e, ty(TY_ERROR));
        }
        e->sym.method = NULL;
    }
    check_anon_bodies(S, c);
    bool reaches_self = c->uses_outer;
    for (size_t i = 0; i < c->capture_count; i++) reaches_self = reaches_self || c->captures[i].value->anon_capture;
    if (reaches_self && S->lambda) S->lambda->uses_this = true;
    return set_type(e, ty_cls(TY_OBJECT, c));
}

static Type check_anon_new(Sema *S, Expr *e);

/* o.new Inner(...): o, which must be a variable, a field or `this`, as the
 * inner object keeps it. Returns Inner, or NULL after an error. */
static ClassSym *check_outer_new(Sema *S, Expr *e) {
    Expr *o = e->as.new_obj.outer;
    const TypeRef *t = e->as.new_obj.type;
    Type ot = check_expr(S, o);
    if (ot.kind == TY_ERROR) return NULL;
    if (ot.kind != TY_OBJECT || ot.cls->library != LIB_NONE) {
        error(S, o->span, "'%s' has no inner classes", type_name(ot));
        return NULL;
    }
    const Expr *v = o;
    while (v->kind == EXPR_MEMBER && v->ref == REF_FIELD) v = v->as.member.object;
    if (v->kind != EXPR_THIS && !(v->kind == EXPR_NAME && (v->ref == REF_LOCAL || v->ref == REF_FIELD))) {
        error(S, o->span, "the object an inner object is created with must be a variable, a field or 'this', as "
              "the inner object keeps it");
        return NULL;
    }
    if (t->name.count != 1 || t->arg_count || t->diamond) {
        error(S, t->span, "write the inner class's simple name after '.new', without type arguments");
        return NULL;
    }
    for (ClassSym *k = ot.cls; k; k = k->superclass ? k->superclass->cls : NULL) {
        ClassSym *n = nested_named(S, k, t->name.parts[0]);
        if (!n) continue;
        if (!n->is_inner) {
            error(S, t->span, "'%s' is a static nested class; create it with 'new %s(...)'", n->qualified,
                  class_label(n));
            return NULL;
        }
        return n;
    }
    error(S, t->span, "'%s' has no inner class '" SV_FMT "'", ot.cls->qualified, SV_ARG(t->name.parts[0]));
    return NULL;
}

static void decode_string(StrBuf *out, StrView literal);

static void check_cron_literal(Sema *S, const Expr *e) {
    StrBuf text = {0};
    decode_string(&text, e->as.literal);
    coil_cron cron;
    char why[256];
    if (!coil_cron_parse(text.data ? text.data : "", &cron, why, sizeof why)) error(S, e->span, "%s", why);
    sb_free(&text);
}

static Type check_new(Sema *S, Expr *e) {
    if (e->as.new_obj.body) return check_anon_new(S, e);
    const TypeRef *t = e->as.new_obj.type;
    ExprList *args = &e->as.new_obj.args;
    Type ct = ty(TY_ERROR);
    Type bt;
    ClassSym *diamond = NULL;
    if (e->as.new_obj.outer) {
        ClassSym *n = check_outer_new(S, e);
        if (n && n->is_abstract) {
            error(S, t->span, "'%s' is abstract; cannot be instantiated", class_label(n));
        } else if (n) {
            ct = ty_cls(TY_OBJECT, n);
        }
        if (n && !check_access(S, n, n->decl->modifiers, n->name, t->span)) ct = ty(TY_ERROR);
    } else if (t->name.count == 1 && builtin_type(t->name.parts[0], &bt)) {
        error(S, t->span, "cannot instantiate builtin type '%s' with 'new'", type_name(bt));
    } else {
        ClassSym *c = lookup_qualname_class(S, &t->name);
        if (c && c->library != LIB_NONE && c->library != LIB_UTIL) {
            error(S, t->span, "'%s' cannot be instantiated", c->qualified);
        } else if (c && c->is_enum && !(S->field && S->field->enum_constant && S->field->decl->init == e)) {
            error(S, t->span, "enum '%s' cannot be instantiated; use one of its constants", c->qualified);
        } else if (c && c->is_abstract) {
            error(S, t->span, "'%s' is %s; cannot be instantiated", class_label(c),
                  c->is_interface ? "an interface" : "abstract");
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
    bool known = ct.kind == TY_OBJECT && !diamond;
    Type *types = known ? check_args_for(S, args, ct.cls->ctors, ct.cls->ctor_count, ct.cls->name, ct)
                        : check_args(S, args);
    Resolved r = {0};
    bool found = false;
    if (diamond) {
        /* new List<>(...): type arguments from the target type and arguments. */
        const Type *expect = S->expect_expr == e ? &S->expect : NULL;
        found = resolve_in(S, diamond->ctors, diamond->ctor_count, diamond->name, t->span, ty(TY_ERROR), expect,
                           types, args->items, args->count, &r);
        if (found && diamond->library == LIB_NONE && !check_access(S, diamond, r.m->modifiers, diamond->name, t->span)) {
            found = false;
        }
        if (found) {
            ct = ty_generic(diamond, r.targs, diamond->tparam_count);
            for (unsigned i = 0; i < diamond->tparam_count; i++) {
                if (r.targs[i].kind == TY_ERROR) {
                    error(S, t->span, "cannot infer the type arguments of '%s'; write them out", class_label(diamond));
                    found = false;
                    break;
                }
            }
        }
    } else if (ct.kind == TY_OBJECT) {
        ClassSym *c = ct.cls;
        found = resolve_in(S, c->ctors, c->ctor_count, c->name, t->span, ct, NULL, types, args->items, args->count,
                           &r);
        if (found && !check_access(S, c, r.m->modifiers, c->name, t->span)) found = false;
    }
    free(types);
    if (!found) return set_type(e, ty(TY_ERROR));
    note_packing(e, &r);
    note_throws(S, r.m, e->span);
    e->sym.method = r.m;
    if (ct.cls->needs_tasks && args->count == 1 && args->items[0]->kind == EXPR_STRING) {
        check_cron_literal(S, args->items[0]);
    }
    if (ct.cls->is_inner && !e->as.new_obj.outer) {
        /* new Inner(...): with this object, or one around it, of Inner's outer class. */
        unsigned levels = 0;
        if (find_outer(S, ct.cls->outer, &levels, false) != OUTER_FOUND) {
            error(S, t->span, "'%s' is an inner class, so its objects need a '%s' object: create it in an instance "
                  "method of '%s', or with 'outer.new " SV_FMT "(...)'", ct.cls->qualified, ct.cls->outer->qualified,
                  ct.cls->outer->qualified, SV_ARG(ct.cls->name));
            return set_type(e, ty(TY_ERROR));
        }
        e->as.new_obj.outer = outer_object(S, levels, t->span);
    }
    if (ct.cls->is_inner) ct.cls->outer->has_inner = true;
    return set_type(e, ct);
}

static bool has_static_method(const ClassSym *c, StrView name) {
    for (size_t i = 0; i < c->method_count; i++) {
        if (sv_eq(c->methods[i]->name, name) && is_static_method(c->methods[i])) return true;
    }
    return false;
}

static bool castable(Type from, Type to);

/* Elements sort() can order without a Comparator: builtins, library value
 * classes with compareTo, and classes implementing Comparable. */
static bool has_natural_order(Sema *S, Type t) {
    if (t.kind == TY_PARAM) {
        const Type *b;
        unsigned n = param_bounds(t, &b);
        for (unsigned i = 0; i < n; i++) {
            if (has_natural_order(S, b[i])) return true;
        }
        return false;
    }
    if (t.kind != TY_OBJECT) return true;
    if (t.cls->is_enum) return true; /* in the order of their constants */
    if (t.cls->library == LIB_UTIL && has_method(t.cls, sv_from_cstr("compareTo"))) return true;
    Type up;
    return S->comparable_cls && as_super(t, S->comparable_cls, &up);
}

/* The class whose methods a receiver of type t offers: its class, a
 * builtin's, a type parameter's bound (or Object). Sets *recv to the type
 * the methods are seen through. */
static ClassSym *receiver_class(Sema *S, Type t, StrView name, Type *recv) {
    *recv = t;
    if (t.kind == TY_CLASS || t.kind == TY_OBJECT) return t.cls;
    if (t.kind == TY_PARAM) {
        const Type *b;
        unsigned n = param_bounds(t, &b);
        for (unsigned i = 0; i < n; i++) {
            if (b[i].kind == TY_OBJECT && has_method(b[i].cls, name)) {
                *recv = b[i];
                return b[i].cls;
            }
        }
        *recv = ty_cls(TY_OBJECT, S->object_cls);
        return S->object_cls;
    }
    *recv = ty(TY_ERROR);
    return builtin_class(S, t);
}

/* Component methods run on several threads, so a component's fields that
 * change after it is set up need a lock (find_monitors). Notes the fields that
 * a change of e, or a call on it that may change it, reaches: in `a.b.c = 1`
 * and `a.get(0).clear()` also a. */
static void note_change(Sema *S, const Expr *e) {
    bool setup = S->method && !S->lambda && (S->method->kind == MK_CTOR || S->method->post_construct);
    while (e) {
        if (e->kind == EXPR_INDEX) {
            e = e->as.index.object; /* a[i] = v changes a */
            continue;
        }
        if (e->kind == EXPR_CALL) {
            const Expr *callee = e->as.call.callee;
            e = callee->kind == EXPR_MEMBER ? callee->as.member.object : NULL;
            continue;
        }
        if ((e->kind != EXPR_NAME && e->kind != EXPR_MEMBER) || e->ref != REF_FIELD) return;
        FieldSym *f = e->sym.field;
        if (f->autowired || f->shared) return; /* another component: its methods see to it */
        const Expr *object = e->kind == EXPR_MEMBER ? e->as.member.object : NULL;
        bool own = !object || object->kind == EXPR_THIS;
        if (is_static_field(f)) {
            if (S->cls->is_component && S->method && S->method->kind == MK_USER && !is_static_method(S->method) &&
                !S->method->post_construct && !f->changes) {
                warning_in(S, S->file, e->span,
                           "static field '" SV_FMT "' is shared by all requests, which run at the same time: change it in "
                           "a 'static synchronized' method, or make it an instance field", SV_ARG(f->name));
            }
            f->changes = true;
            return;
        }
        if (!own || !setup) f->changes = true;
        e = object;
    }
}

/* Can a library method change the object it is called on? */
static bool only_reads(const MethodSym *m) {
    static const char *const names[] = {
        "get", "getFirst", "getLast", "getOrDefault", "size", "isEmpty", "contains", "containsAll", "containsKey",
        "containsValue", "indexOf", "lastIndexOf", "forEach", "keySet", "values", "entrySet", "getKey", "getValue",
        "subList", "toString", "hashCode", "equals", "compareTo", NULL,
    };
    const ClassSym *c = m->owner;
    if (c->library == LIB_BUILTIN || c->library == LIB_LOGGER || m->kind == MK_GETTER) return true;
    if (c->library == LIB_NONE) return false;
    bool mutable = false;
    if (strcmp(c->display, "ObjectNode") == 0 || strcmp(c->display, "ArrayNode") == 0) {
        static const char *const changes[] = {"put", "set", "add", "remove", "putNull", "addNull"};
        for (size_t i = 0; i < sizeof changes / sizeof *changes; i++) mutable = mutable || sv_eq_cstr(m->name, changes[i]);
        return !mutable;
    }
    if (strcmp(c->display, "ProcessBuilder") == 0) {
        return m->param_count == 0 && !sv_eq_cstr(m->name, "clearEnvironment");
    }
    static const char *const mutables[] = {"List",
                                           "Set",
                                           "Map",
                                           "Map.Entry",
                                           "Collection",
                                           "Iterable",
                                           "Random",
                                           "DelegatingPasswordEncoder",
                                           "JwsHeader.Builder",
                                           "JwtClaimsSet.Builder",
                                           "NimbusJwtEncoder.SecretKeyJwtEncoderBuilder",
                                           "NimbusJwtDecoder.SecretKeyJwtDecoderBuilder",
                                           "NimbusJwtEncoder.KeyPairJwtEncoderBuilder",
                                           "NimbusJwtDecoder.PublicKeyJwtDecoderBuilder",
                                           "NimbusJwtDecoder.JwkSourceJwtDecoderBuilder",
                                           "RSAKey.Builder",
                                           "ClientRegistration.Builder",
                                           "ECKey.Builder",
                                           "AKPKey.Builder",
                                           "RestClient.Builder",
                                           "KeyPairGenerator",
                                           "Signature",
                                           NULL};
    for (size_t i = 0; mutables[i]; i++) mutable = mutable || strcmp(c->display, mutables[i]) == 0;
    /* Values (dates, Optional, ...) and handles (coil.io's streams, which lock
     * themselves): calls on them don't change the object that holds them. */
    if (!mutable) return true;
    for (size_t i = 0; names[i]; i++) {
        if (sv_eq_cstr(m->name, names[i])) return true;
    }
    return false;
}

static bool json_body_type_ok(Sema *S, Type t, int depth);
static bool is_bean_class(const ClassSym *c);

/* A lambda that keeps `this` and is called later: only a component's object
 * stays where it is, and only once it is built. */
static void check_later_lambdas(Sema *S, const ExprList *args) {
    for (size_t i = 0; i < args->count; i++) {
        const Expr *a = args->items[i];
        const Expr *lam = a->kind == EXPR_METHOD_REF ? a->as.mref.lowered : a->kind == EXPR_LAMBDA ? a : NULL;
        if (!lam || !lam->as.lambda.info || !lam->as.lambda.info->uses_this) continue;
        bool setup = S->method && !S->lambda && S->method->kind == MK_CTOR;
        if (is_bean_class(S->cls) && !setup) continue;
        error(S, a->span, "this %s uses 'this' and runs later, when the object may be gone: %s",
              a->kind == EXPR_LAMBDA ? "lambda" : "method reference",
              setup ? "schedule it in a @PostConstruct method, not the constructor"
                    : "only a component's methods can do that; copy what it needs into local variables");
    }
}

static Type check_call(Sema *S, Expr *e) {
    Expr *callee = e->as.call.callee;
    ExprList *args = &e->as.call.args;
    if (callee->kind == EXPR_THIS || callee->kind == EXPR_SUPER) return check_this_call(S, e);

    /* Receiver first, then arguments (source order). */
    ClassSym *target = NULL;
    Type recv = ty(TY_ERROR);
    bool through_class = false, via_super = false;
    StrView name = {NULL, 0};
    Span nsp = callee->span;
    if (callee->kind == EXPR_NAME && !has_method(S->cls, name = callee->as.name) && !find_local(S, name) &&
        !find_field(S->cls, name)) {
        for (ClassSym *o = S->cls->outer; o; o = o->outer) {
            if (!has_method(o, name)) continue;
            unsigned levels = 0;
            if (!has_static_method(o, name) && find_outer(S, o, &levels, false) == OUTER_FOUND) {
                /* A method of an object around this one. */
                Span sp = callee->span;
                callee->kind = EXPR_MEMBER;
                callee->as.member.object = outer_object(S, levels, sp);
                callee->as.member.name = name;
                callee->as.member.name_span = sp;
                break;
            }
            /* A method of a class around this one: Outer.m(...) */
            Expr *owner = ZNEW(S, Expr);
            owner->kind = EXPR_NAME;
            owner->span = callee->span;
            owner->as.name = o->name;
            owner->ref = REF_CLASS;
            owner->sym.cls = o;
            set_type(owner, ty_cls(TY_CLASS, o));
            Span sp = callee->span;
            callee->kind = EXPR_MEMBER;
            callee->as.member.object = owner;
            callee->as.member.name = name;
            callee->as.member.name_span = sp;
            break;
        }
    }
    if (callee->kind == EXPR_NAME && is_probe(S, callee->as.name)) probe_hit(S, PROBE_NAME, ty(TY_ERROR));
    if (callee->kind == EXPR_NAME) {
        name = callee->as.name;
        if (has_method(S->cls, name)) {
            target = S->cls;
            recv = self_type(S->cls);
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
        Type ot;
        if (object->kind == EXPR_SUPER) {
            /* super.m(): the superclass's method, without dynamic dispatch. */
            via_super = true;
            if (S->is_static) {
                error(S, object->span, "cannot use 'super' in a static context");
                ot = ty(TY_ERROR);
            } else if (object->as.super_.qual) {
                size_t i = qualified_super(S, object, true);
                ot = i == (size_t)-1 ? ty(TY_ERROR) : S->cls->supers[i];
            } else if (!S->cls->superclass) {
                ot = ty_cls(TY_OBJECT, S->object_cls);
                for (size_t i = 0; i < S->cls->super_count; i++) { /* TextWebSocketHandler's */
                    if (S->cls->supers[i].cls->lib_extendable && has_method(S->cls->supers[i].cls, name)) {
                        ot = S->cls->supers[i];
                        break;
                    }
                }
            } else {
                ot = *S->cls->superclass;
                for (size_t i = 0; i < S->cls->superclass_count; i++) {
                    if (has_method(S->cls->supers[i].cls, name)) {
                        ot = S->cls->supers[i];
                        break;
                    }
                }
            }
            if (S->lambda) S->lambda->uses_this = true;
            set_type(object, ot);
        } else {
            ot = builtin_type_as_class(S, object) ? object->type : check_expr(S, object);
        }
        if (is_probe(S, name)) probe_hit(S, PROBE_MEMBER, ot);
        Type orecv;
        ClassSym *oc = ot.kind == TY_ERROR ? NULL : receiver_class(S, ot, name, &orecv);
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
            if (!through_class) recv = orecv;
        }
    } else {
        check_expr(S, callee);
        error(S, callee->span, "expression is not callable");
    }

    size_t n = 0;
    MethodSym **ms = target ? class_methods(target, &n) : NULL;
    Type *types = check_args_for(S, args, ms, n, name, recv);
    Resolved r = {0};
    bool found = false;
    if (target) {
        Span where = callee->kind == EXPR_MEMBER ? nsp : e->span;
        const Type *expect = S->expect_expr == e ? &S->expect : NULL;
        found = resolve_in(S, ms, n, name, where, recv, expect, types, args->items, args->count, &r);
    } else {
        loose_lambdas(S, args->items, args->count);
    }
    free(types);
    if (!found) return set_type(e, ty(TY_ERROR));
    MethodSym *m = r.m;
    if (via_super) {
        if (m->is_abstract) {
            error(S, nsp, "abstract method '%s' cannot be called through 'super'", signature(S, m));
            return set_type(e, ty(TY_ERROR));
        }
        e->super_call = true;
    }
    if (callee->kind == EXPR_NAME && !is_static_method(m) && S->lambda) S->lambda->uses_this = true;
    e->margs = r.margs;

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
    if (callee->kind == EXPR_MEMBER && !check_access(S, m->owner, m->modifiers, name, nsp)) {
        return set_type(e, ty(TY_ERROR));
    }
    if (target->library == LIB_UTIL && sv_eq_cstr(name, "sort") && r.targs &&
        (m->param_count == 0 || (m->param_count == 1 && is_static_method(m)))) {
        Type el = r.targs[0];
        if ((el.kind == TY_OBJECT || el.kind == TY_PARAM) && !has_natural_order(S, el)) {
            error(S, nsp, "sort() needs elements with a natural order (Int, Double, String, Date, ...); "
                  "'%s' has none", type_name(el));
            return set_type(e, ty(TY_ERROR));
        }
    }
    if (r.margs && sv_eq_cstr(name, "mock") && strcmp(target->qualified, "coil.test.Mockito") == 0) {
        mark_mocked(S, r.margs[0], S->file, args->items[0]->span);
    }
    if (target == S->coil_app_cls && sv_eq_cstr(name, "run") && r.targs) {
        Type app = r.targs[0];
        if (app.kind != TY_ERROR && !(app.kind == TY_OBJECT && app.cls->is_application)) {
            error(S, args->items[0]->span, "'%s' is not an @Application class%s", type_name(app),
                  app.kind == TY_OBJECT && app.cls->library == LIB_NONE ? "; annotate it with @Application to run it" : "");
            return set_type(e, ty(TY_ERROR));
        }
    }
    if ((target->needs_json || target->needs_client) && m->tparam_count && r.margs) {
        /* readValue, treeToValue: what is read must have a reader. */
        Type x = r.margs[0];
        bool raw = x.kind == TY_OBJECT && x.cls->library == LIB_NONE && x.cls->tparam_count != x.nargs;
        if (x.kind != TY_PARAM && x.kind != TY_ERROR && (raw || !json_body_type_ok(S, x, 0))) {
            error(S, nsp, "%s() cannot read JSON into '%s'; use String, a builtin type, a class, or a List, Set or "
                          "Map of those%s", m->name.ptr, type_name(x),
                  raw ? "; name a generic class's type arguments with new TypeReference<...>() {}" : "");
            return set_type(e, ty(TY_ERROR));
        }
    }
    if (target == S->optional_cls && m->tparam_count && sv_eq_cstr(name, "orElseThrow")) {
        Type x = r.margs[0]; /* orElseThrow(() -> new NotFound()) throws it */
        if (!is_throwable(S, x)) {
            error(S, args->items[0]->span, "orElseThrow() needs an exception class (a subclass of Throwable), not '%s'",
                  type_name(x));
            return set_type(e, ty(TY_ERROR));
        }
        note_throw(S, x, nsp, NULL);
    }
    if ((target->needs_tasks && !is_static_method(m)) || (target->needs_concurrent && sv_eq_cstr(name, "thenAccept"))) {
        check_later_lambdas(S, args);
    }
    note_packing(e, &r);
    note_throws(S, m, callee->kind == EXPR_MEMBER ? nsp : e->span);
    if (is_static_method(m) && m->owner->tparam_count && !m->owner->static_only && r.targs) {
        e->inst = ty_generic(m->owner, r.targs, m->owner->tparam_count);
    }
    callee->ref = REF_METHOD;
    callee->sym.method = m;
    if (callee->kind == EXPR_MEMBER && !through_class && !is_static_method(m) && !only_reads(m)) {
        note_change(S, callee->as.member.object);
    }
    return set_type(e, r.ret);
}

static Type binary_type(Sema *S, Expr *e, Type l, Type r);

static Type check_binary(Sema *S, Expr *e) {
    Type l = check_value(S, e->as.binary.lhs);
    Type r = check_value(S, e->as.binary.rhs);
    return binary_type(S, e, l, r);
}

static Type binary_type(Sema *S, Expr *e, Type l, Type r) {
    TokenKind op = e->as.binary.op;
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
            castable(l, r)) {
            /* Objects compare by identity, as in Java. */
            result = ty(TY_BOOL);
        }
        break;
    case TOK_AND_AND:
    case TOK_OR_OR:
        if (l.kind == TY_BOOL && r.kind == TY_BOOL) result = ty(TY_BOOL);
        break;
    case TOK_AMP:
    case TOK_PIPE:
    case TOK_CARET:
        /* Bits of Ints, or Booleans without short-circuiting. */
        if ((l.kind == TY_INT && r.kind == TY_INT) || (l.kind == TY_BOOL && r.kind == TY_BOOL)) result = l;
        break;
    case TOK_SHL:
    case TOK_SHR:
    case TOK_USHR:
        if (l.kind == TY_INT && r.kind == TY_INT) result = l;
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

static bool is_cast_numeric(Type t);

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
                } else if (l && l->shared) {
                    error(S, target->span, "cannot assign to parameter '" SV_FMT "': it is the container's bean; "
                          "copy it into a variable to change which object you use", SV_ARG(l->name));
                } else if (l && (l->captured || (S->lambda_depth && l->lambda < S->lambda_depth))) {
                    error(S, target->span, "cannot assign to local variable '" SV_FMT "': a lambda or anonymous "
                          "class uses it, so it must be final or effectively final", SV_ARG(l->name));
                } else if (l) {
                    l->reassigned = true;
                }
            } else if (target->ref == REF_FIELD) {
                note_change(S, target);
                if (target->sym.field->autowired) {
                    error(S, target->span, "cannot assign to @Autowired field '" SV_FMT "'; it is final once injected",
                          SV_ARG(target->sym.field->name));
                } else if (target->sym.field->shared &&
                           !(S->method && S->method->kind == MK_CTOR && S->cls == target->sym.field->owner &&
                             !S->lambda_depth && !e->as.assign.compound)) {
                    error(S, target->span, "cannot assign to field '" SV_FMT "': it shares the bean that the "
                          "constructor gets, so only a constructor sets it", SV_ARG(target->sym.field->name));
                } else if ((target->sym.field->modifiers & MOD_FINAL) &&
                           (e->as.assign.compound || !blank_final_init(S, target))) {
                    error(S, target->span, "cannot assign to final field '" SV_FMT "'",
                          SV_ARG(target->sym.field->name));
                }
            } else {
                error(S, target->span, "cannot assign to this expression");
                tt = ty(TY_ERROR);
            }
        }
    } else if (target->kind == EXPR_INDEX) {
        tt = check_expr(S, target);
        if (tt.kind != TY_ERROR) note_change(S, target->as.index.object);
    } else {
        check_expr(S, target);
        error(S, target->span, "cannot assign to this expression");
    }
    if (e->as.assign.compound) {
        /* target = (T)(target op x): the numeric result is cast back, as in Java. */
        Expr *bin = e->as.assign.value;
        if (bin->kind == EXPR_CAST) bin = bin->as.cast.operand; /* checked before */
        bin->as.binary.lhs = target;
        Type r = check_value(S, bin->as.binary.rhs), lt = tt;
        if (e->as.assign.step && tt.kind != TY_ERROR && !is_cast_numeric(tt)) {
            error(S, e->span, "operator %s cannot be applied to '%s'", token_kind_desc(e->as.assign.step),
                  type_name(tt));
            return set_type(e, ty(TY_ERROR));
        }
        if (tt.kind == TY_CHAR && r.kind == TY_INT) {
            /* c += 1 and c++ count in code points. */
            Expr *code = ZNEW(S, Expr);
            code->kind = EXPR_CAST;
            code->span = target->span;
            code->as.cast.operand = target;
            lt = set_type(code, ty(TY_INT));
            bin->as.binary.lhs = code;
        }
        Type vt = binary_type(S, bin, lt, r);
        if (vt.kind == TY_ERROR) return set_type(e, tt);
        if (is_numeric(vt) && is_cast_numeric(tt) && vt.kind != tt.kind) {
            Expr *cast = ZNEW(S, Expr);
            cast->kind = EXPR_CAST;
            cast->span = bin->span;
            cast->as.cast.operand = bin;
            e->as.assign.value = cast;
            set_type(cast, tt);
        } else {
            check_assignable(S, vt, tt, bin, "");
        }
        return set_type(e, tt);
    }
    Type vt = check_value_to(S, e->as.assign.value, tt);
    const Expr *val = e->as.assign.value;
    if ((val->kind == EXPR_LAMBDA || val->kind == EXPR_METHOD_REF) && vt.kind != TY_ERROR && S->method &&
        S->method->kind == MK_CTOR && !S->lambda && target->ref == REF_FIELD && !is_static_field(target->sym.field)) {
        const LambdaInfo *li = val->kind == EXPR_LAMBDA ? val->as.lambda.info : val->as.mref.lowered->as.lambda.info;
        if (li && li->uses_this) {
            error(S, val->span, "a %s stored in a field by a constructor cannot use 'this': the object is copied "
                  "when the constructor returns; create it in a method instead",
                  val->kind == EXPR_LAMBDA ? "lambda" : "method reference");
        }
    }
    check_assignable(S, vt, tt, e->as.assign.value, "");
    return set_type(e, tt);
}

/* Java's cast legality between reference types (and Object/type parameters
 * to anything): could a value of type `from` be a `to`? */
static bool castable(Type from, Type to) {
    if (from.kind == TY_ERROR || to.kind == TY_ERROR) return true;
    if (type_eq(from, to)) return from.kind != TY_VOID && from.kind != TY_CLASS && from.kind != TY_LAMBDA;
    if (from.kind == TY_NULL || to.kind == TY_NULL) return to.kind != TY_VOID && from.kind != TY_VOID;
    bool fref = from.kind == TY_OBJECT || from.kind == TY_PARAM, tref = to.kind == TY_OBJECT || to.kind == TY_PARAM;
    if (is_object_type(from) || from.kind == TY_PARAM) return to.kind != TY_VOID && to.kind != TY_CLASS && to.kind != TY_LAMBDA;
    if (is_object_type(to) || to.kind == TY_PARAM) return from.kind != TY_VOID && from.kind != TY_CLASS && from.kind != TY_LAMBDA;
    if (!fref || !tref) return false;
    if (is_subtype(from, to) || is_subtype(to, from)) return true;
    /* Exception classes: some class may extend both. */
    if (from.cls->is_throwable && to.cls->is_throwable && !from.cls->is_final && !to.cls->is_final) return true;
    /* An interface and a class that is not final (some subclass may implement it). */
    if ((from.cls->is_interface && !to.cls->is_final && to.cls->library == LIB_NONE) ||
        (to.cls->is_interface && !from.cls->is_final && from.cls->library == LIB_NONE) ||
        (from.cls->is_interface && to.cls->is_interface)) {
        return true;
    }
    return false;
}

static bool is_cast_numeric(Type t) { return is_numeric(t) || t.kind == TY_CHAR; }

/* Pattern-variable bindings an expression introduces when true / false. */
typedef Vec(Local) Bindings;

static Type check_flow(Sema *S, Expr *e, Bindings *t, Bindings *f);
static void check_cond_flow(Sema *S, Expr *cond, Bindings *t, Bindings *f);

static void bind_all(Sema *S, const Bindings *b) {
    for (size_t i = 0; i < b->len; i++) vec_push(&S->locals, b->items[i]);
}

static bool is_builtin_kind(Type t);
#define is_builtin_kind_t is_builtin_kind
static bool always_returns(const Stmt *s);
static void check_stmt(Sema *S, Stmt *s);

/* x instanceof T [name] */
static Type check_instanceof(Sema *S, Expr *e, Bindings *t) {
    Type ot = check_value(S, e->as.instanceof_.object);
    Type tt = resolve_type(S, e->as.instanceof_.type);
    e->inst = tt;
    if (ot.kind != TY_ERROR && tt.kind != TY_ERROR) {
        if (!castable(ot, tt) || ot.kind == TY_NULL) {
            error(S, e->span, "incompatible types: '%s' cannot be a '%s'", type_name(ot), type_name(tt));
        } else if (!(tt.kind == TY_OBJECT || tt.kind == TY_PARAM || is_builtin_kind_t(tt))) {
            error(S, e->as.instanceof_.type->span, "'%s' cannot be tested with instanceof", type_name(tt));
        }
    }
    if (e->as.instanceof_.binding.len) {
        Local l = {0};
        l.name = e->as.instanceof_.binding;
        l.type = tt;
        l.id = ++S->next_local_id;
        l.lambda = S->lambda_depth;
        e->as.instanceof_.binding_id = l.id;
        if (find_local(S, l.name)) {
            error(S, e->as.instanceof_.binding_span, "variable '" SV_FMT "' is already defined in this method",
                  SV_ARG(l.name));
        } else if (t) {
            vec_push(t, l);
        }
    }
    return set_type(e, ty(TY_BOOL));
}

/* (T) x */
static Type check_cast(Sema *S, Expr *e) {
    Type tt = resolve_type(S, e->as.cast.type);
    Type ot = check_value(S, e->as.cast.operand);
    if (ot.kind == TY_ERROR || tt.kind == TY_ERROR) return set_type(e, tt);
    bool ok = (is_cast_numeric(ot) && is_cast_numeric(tt)) || castable(ot, tt);
    if (ok && is_builtin_kind_t(tt) && !type_eq(ot, tt) && !(is_cast_numeric(ot) && is_cast_numeric(tt)) &&
        !is_object_type(ot) && ot.kind != TY_PARAM && ot.kind != TY_NULL) {
        ok = false;
    }
    if (!ok) error(S, e->span, "incompatible types: cannot cast '%s' to '%s'", type_name(ot), type_name(tt));
    return set_type(e, tt);
}

/* The closest class or interface that both are, if there is one. */
static bool common_super(Type a, Type b, Type *out) {
    if (a.kind != TY_OBJECT) return false;
    if (is_subtype(b, a)) {
        *out = a;
        return true;
    }
    for (size_t i = 0; i < a.cls->super_count; i++) {
        if (common_super(subst(a.cls->supers[i], a.cls, a.args), b, out)) return true;
    }
    return false;
}

/* The type of c ? a : b when its context doesn't give one. */
static Type cond_type(Type a, Type b) {
    Type t;
    if (a.kind == TY_ERROR || b.kind == TY_ERROR) return ty(TY_ERROR);
    if (b.kind == TY_NULL || type_eq(a, b)) return a;
    if (a.kind == TY_NULL) return b;
    if (is_numeric(a) && is_numeric(b)) return numeric_rank(a) >= numeric_rank(b) ? a : b;
    if (assignable(a, b, NULL)) return b;
    if (assignable(b, a, NULL)) return a;
    if (common_super(a, b, &t)) return t;
    return object_class ? ty_cls(TY_OBJECT, object_class) : ty(TY_ERROR);
}

/* cond ? a : b. As in Java, two numbers have the wider type; other values
 * have the type that the context expects, or else one that both are. */
static Type check_conditional(Sema *S, Expr *e) {
    bool targeted = S->expect_expr == e && S->expect.kind != TY_ERROR && S->expect.kind != TY_VOID;
    Type want = S->expect;
    Expr *a = e->as.cond.then, *b = e->as.cond.else_;
    Bindings t = {0}, f = {0};
    check_cond_flow(S, e->as.cond.cond, &t, &f);
    size_t mark = S->locals.len;
    bind_all(S, &t);
    Type at = targeted ? check_value_to(S, a, want) : check_value(S, a);
    S->locals.len = mark;
    bind_all(S, &f);
    Type bt = targeted ? check_value_to(S, b, want) : check_value(S, b);
    S->locals.len = mark;
    vec_free(&t);
    vec_free(&f);
    if (at.kind == TY_ERROR || bt.kind == TY_ERROR) return set_type(e, ty(TY_ERROR));
    if (targeted) {
        bool numbers = is_numeric(at) && is_numeric(bt);
        if (!numbers || (is_numeric(want) && assignable(at, want, a) && assignable(bt, want, b))) {
            check_assignable(S, at, want, a, "");
            check_assignable(S, bt, want, b, "");
            return set_type(e, want);
        }
    } else if (at.kind == TY_LAMBDA || bt.kind == TY_LAMBDA) {
        const Expr *l = at.kind == TY_LAMBDA ? a : b;
        error(S, l->span, "the type of this %s is not known here; assign it to a variable first",
              l->kind == EXPR_METHOD_REF ? "method reference" : "lambda");
        return set_type(e, ty(TY_ERROR));
    }
    return set_type(e, cond_type(at, bt));
}

static Type check_flow(Sema *S, Expr *e, Bindings *t, Bindings *f) {
    if (e->kind == EXPR_INSTANCEOF) return check_instanceof(S, e, t);
    if (e->kind == EXPR_UNARY && e->as.unary.op == TOK_BANG) {
        Type ot = check_flow(S, e->as.unary.operand, f, t);
        if (ot.kind == TY_ERROR) return set_type(e, ot);
        if (ot.kind != TY_BOOL) {
            error(S, e->span, "operator %s cannot be applied to '%s'", token_kind_desc(TOK_BANG), type_name(ot));
            return set_type(e, ty(TY_ERROR));
        }
        return set_type(e, ot);
    }
    if (e->kind == EXPR_BINARY && (e->as.binary.op == TOK_AND_AND || e->as.binary.op == TOK_OR_OR)) {
        bool and = e->as.binary.op == TOK_AND_AND;
        Bindings lt = {0}, lf = {0}, rt = {0}, rf = {0};
        Type l = check_flow(S, e->as.binary.lhs, &lt, &lf);
        size_t mark = S->locals.len;
        for (size_t i = 0; i < (and ? lt.len : lf.len); i++) vec_push(&S->locals, (and ? lt : lf).items[i]);
        Type r = check_flow(S, e->as.binary.rhs, &rt, &rf);
        S->locals.len = mark;
        Bindings *keep_l = and ? &lt : &lf, *keep_r = and ? &rt : &rf, *out = and ? t : f;
        for (size_t i = 0; out && i < keep_l->len; i++) vec_push(out, keep_l->items[i]);
        for (size_t i = 0; out && i < keep_r->len; i++) vec_push(out, keep_r->items[i]);
        vec_free(&lt);
        vec_free(&lf);
        vec_free(&rt);
        vec_free(&rf);
        if (l.kind == TY_ERROR || r.kind == TY_ERROR) return set_type(e, ty(TY_ERROR));
        if (l.kind != TY_BOOL || r.kind != TY_BOOL) {
            error(S, e->span, "operator %s cannot be applied to '%s' and '%s'", token_kind_desc(e->as.binary.op),
                  type_name(l), type_name(r));
            return set_type(e, ty(TY_ERROR));
        }
        return set_type(e, ty(TY_BOOL));
    }
    return check_expr(S, e);
}

/* ---- Lambdas ------------------------------------------------------------------ */

static Expr *mk_expr(Sema *S, ExprKind k, Span sp) {
    Expr *e = ZNEW(S, Expr);
    e->kind = k;
    e->span = sp;
    return e;
}

static bool is_class_path(Sema *S, const Expr *e) {
    const Expr *head = e;
    while (head->kind == EXPR_MEMBER) head = head->as.member.object;
    if (head->kind != EXPR_NAME) return false;
    if (find_local(S, head->as.name) || find_field(S->cls, head->as.name)) return false;
    Type bt;
    if (e->kind == EXPR_NAME && builtin_type(e->as.name, &bt)) return true;
    const char *path = expr_path(S, e);
    if (!path) return false;
    return (strchr(path, '.') ? find_class(S, path) : lookup_class_name(S, S->file, sv_from_cstr(path))) != NULL;
}

/* Is `name` a method of the class `path` names: static with n parameters
 * (want_static), or an instance method with n (or any number: n == ~0)? */
static bool has_arity(Sema *S, const Expr *path, StrView name, size_t n, bool want_static) {
    ClassSym *c = NULL;
    Type bt;
    if (path->kind == EXPR_NAME && builtin_type(path->as.name, &bt)) {
        c = builtin_class(S, bt);
    } else {
        const char *p = expr_path(S, path);
        c = !p ? NULL : strchr(p, '.') ? find_class(S, p) : lookup_class_name(S, S->file, sv_from_cstr(p));
    }
    if (!c) return false;
    size_t cnt;
    MethodSym **ms = class_methods(c, &cnt);
    for (size_t i = 0; i < cnt; i++) {
        if (sv_eq(ms[i]->name, name) && is_static_method(ms[i]) == want_static &&
            (n == (size_t)~0 || ms[i]->param_count == n || (ms[i]->varargs && n + 1 >= ms[i]->param_count))) {
            return true;
        }
    }
    return false;
}

/* X::m, x::m, X::new as the lambda it stands for, with `arity` parameters. */
static Expr *lower_mref(Sema *S, Expr *e, size_t arity) {
    Span sp = e->span;
    Expr *lam = mk_expr(S, EXPR_LAMBDA, sp);
    lam->as.lambda.param_count = arity;
    lam->as.lambda.params = arity ? zalloc(S, arity * sizeof *lam->as.lambda.params) : NULL;
    Expr **pnames = arity ? zalloc(S, arity * sizeof *pnames) : NULL;
    for (size_t i = 0; i < arity; i++) {
        char buf[32];
        snprintf(buf, sizeof buf, "coil_mr%zu", i);
        lam->as.lambda.params[i].name = sv_from_cstr(arena_strdup(S->arena, buf));
        lam->as.lambda.params[i].span = sp;
        pnames[i] = mk_expr(S, EXPR_NAME, sp);
        pnames[i]->as.name = lam->as.lambda.params[i].name;
    }
    Expr *obj = e->as.mref.object;
    StrView name = e->as.mref.name;
    Expr *body;
    size_t first = 0;
    if (!name.len) {
        /* X::new */
        body = mk_expr(S, EXPR_NEW, sp);
        TypeRef *t = ZNEW(S, TypeRef);
        const char *path = expr_path(S, obj);
        if (path) {
            size_t parts = 1;
            for (const char *c = path; *c; c++) parts += *c == '.';
            t->name.parts = zalloc(S, parts * sizeof *t->name.parts);
            const char *c = path;
            for (size_t i = 0; i < parts; i++) {
                const char *dot = strchr(c, '.');
                size_t n = dot ? (size_t)(dot - c) : strlen(c);
                t->name.parts[i].ptr = c;
                t->name.parts[i].len = n;
                c += n + 1;
            }
            t->name.count = parts;
            ClassSym *cls = lookup_qualname_class(S, &t->name);
            t->diamond = cls && cls->tparam_count > 0;
        }
        t->span = obj->span;
        t->name.span = obj->span;
        body->as.new_obj.type = t;
        body->as.new_obj.args.items = pnames;
        body->as.new_obj.args.count = arity;
    } else {
        Expr *recv = obj;
        /* X::m: a static method taking every argument, else an instance
         * method of the first (String::length is s -> s.length()). */
        if (obj->kind != EXPR_THIS && obj->kind != EXPR_SUPER && is_class_path(S, obj) && arity > 0 &&
            !has_arity(S, obj, name, arity, true) &&
            (has_arity(S, obj, name, arity - 1, false) || !has_arity(S, obj, name, (size_t)~0, true))) {
            recv = pnames[0];
            first = 1;
        }
        Expr *callee = mk_expr(S, EXPR_MEMBER, sp);
        callee->as.member.object = recv;
        callee->as.member.name = name;
        callee->as.member.name_span = e->as.mref.name_span;
        body = mk_expr(S, EXPR_CALL, sp);
        body->as.call.callee = callee;
        body->as.call.args.items = pnames ? pnames + first : NULL;
        body->as.call.args.count = arity - first;
    }
    lam->as.lambda.expr = body;
    e->as.mref.lowered = lam;
    return lam;
}

/* For an editor: checks the bodies of lambdas that have no type, with
 * parameters of unknown type (or their declared one). */
static void loose_lambdas(Sema *S, Expr **exprs, size_t n) {
    for (size_t i = 0; S->world && i < n; i++) {
        Expr *e = exprs[i];
        if (e->kind != EXPR_LAMBDA || e->as.lambda.info) continue;
        Diag quiet = {0}, *saved_diag = S->diag;
        quiet.sink = mute;
        S->diag = &quiet;
        LambdaInfo *li = ZNEW(S, LambdaInfo);
        MethodSym *ms = ZNEW(S, MethodSym);
        ms->kind = MK_LAMBDA;
        ms->name = sv_from_cstr("lambda");
        ms->ret = li->ret = ty(TY_ERROR);
        li->infer_ret = true;
        li->inferred = ty(TY_VOID);
        ms->lambda = li;
        ms->owner = S->cls;
        li->sym = ms;
        size_t mark = S->locals.len, thrown = S->thrown.len, labels = S->label_base;
        MethodSym *saved_m = S->method;
        LambdaInfo *saved_l = S->lambda;
        FieldSym *saved_f = S->field;
        unsigned saved_loop = S->loop_depth, saved_break = S->break_depth;
        struct YieldCtx *saved_yield = S->yield;
        const Expr *saved_ee = S->expect_expr;
        Type saved_et = S->expect;
        for (size_t k = 0; k < e->as.lambda.param_count; k++) {
            const LambdaParam *lp = &e->as.lambda.params[k];
            Local l = {0};
            l.name = lp->name;
            l.type = lp->type ? resolve_type(S, lp->type) : ty(TY_ERROR);
            l.lambda = S->lambda_depth + 1;
            vec_push(&S->locals, l);
        }
        S->method = ms;
        S->lambda = li;
        S->field = NULL;
        S->loop_depth = S->break_depth = 0;
        S->label_base = S->labels.len;
        S->yield = NULL;
        S->expect_expr = NULL;
        S->lambda_depth++;
        if (e->as.lambda.expr) check_expr(S, e->as.lambda.expr);
        else if (e->as.lambda.block) check_stmt(S, e->as.lambda.block);
        S->lambda_depth--;
        S->locals.len = mark;
        S->thrown.len = thrown;
        S->label_base = labels;
        S->method = saved_m;
        S->lambda = saved_l;
        S->field = saved_f;
        S->loop_depth = saved_loop;
        S->break_depth = saved_break;
        S->yield = saved_yield;
        S->expect_expr = saved_ee;
        S->expect = saved_et;
        S->diag = saved_diag;
    }
}

/* Checks a lambda (or method reference) against its target type. Returns
 * the target, or with infer_ret the type its body produces (the target's
 * result mentions a type parameter still being inferred). */
static Type check_lambda(Sema *S, Expr *e, Type target, bool infer_ret) {
    if (target.kind == TY_ERROR) {
        loose_lambdas(S, &e, 1);
        return set_type(e, target);
    }
    if (target.kind != TY_OBJECT || !target.cls->is_functional) {
        loose_lambdas(S, &e, 1);
        error(S, e->span, "a %s needs a functional interface type (an interface with one abstract method), not '%s'",
              e->kind == EXPR_LAMBDA ? "lambda" : "method reference", type_name(target));
        return set_type(e, ty(TY_ERROR));
    }
    MethodSym *sam = target.cls->sam;
    Expr *lam = e;
    if (e->kind == EXPR_METHOD_REF) {
        if (e->as.mref.object->kind == EXPR_SUPER && !S->cls->superclass) {
            error(S, e->span, "'%s' has no superclass for 'super::'", S->cls->qualified);
            return set_type(e, ty(TY_ERROR));
        }
        lam = lower_mref(S, e, sam->param_count);
    }
    size_t n = lam->as.lambda.param_count;
    if (n != sam->param_count) {
        error(S, e->span, "lambda has %zu parameter%s, but '%s' takes %zu", n, n == 1 ? "" : "s",
              signature(S, sam), sam->param_count);
        loose_lambdas(S, &e, 1);
        return set_type(e, ty(TY_ERROR));
    }
    const Type *targs = owner_args(target, sam->owner);
    LambdaInfo *li = ZNEW(S, LambdaInfo);
    li->iface = target;
    li->method = sam;
    li->param_count = n;
    li->params = n ? zalloc(S, n * sizeof *li->params) : NULL;
    for (size_t i = 0; i < n; i++) li->params[i] = subst(sam->params[i], sam->owner, targs);
    li->ret = subst(sam->ret, sam->owner, targs);
    lam->as.lambda.info = li;
    MethodSym *ms = ZNEW(S, MethodSym);
    ms->kind = MK_LAMBDA;
    ms->name = sv_from_cstr("lambda");
    ms->ret = li->ret;
    li->infer_ret = infer_ret;
    li->inferred = ty(TY_VOID);
    ms->lambda = li;
    ms->owner = S->cls;
    ms->modifiers = S->method ? S->method->modifiers & MOD_STATIC : (S->is_static ? MOD_STATIC : 0);
    li->sym = ms;

    /* Parameters: explicit types must match; others are inferred. */
    size_t mark = S->locals.len;
    for (size_t i = 0; i < n; i++) {
        LambdaParam *lp = &lam->as.lambda.params[i];
        if (lp->type) {
            Type pt = resolve_type(S, lp->type);
            if (pt.kind != TY_ERROR && !type_eq(pt, li->params[i])) {
                error(S, lp->type->span, "lambda parameter '" SV_FMT "' must have type '%s', not '%s'",
                      SV_ARG(lp->name), type_name(li->params[i]), type_name(pt));
            }
        }
        if (find_local(S, lp->name)) {
            error(S, lp->span, "variable '" SV_FMT "' is already defined in this method", SV_ARG(lp->name));
        }
        Local l = {0};
        l.name = lp->name;
        l.type = li->params[i];
        l.lambda = S->lambda_depth + 1;
        vec_push(&S->locals, l);
    }
    /* Locals declared inside the body belong to the lambda too. */
    MethodSym *saved_m = S->method;
    LambdaInfo *saved_l = S->lambda;
    FieldSym *saved_f = S->field;
    unsigned saved_loop = S->loop_depth, saved_break = S->break_depth;
    size_t saved_label_base = S->label_base;
    struct YieldCtx *saved_yield = S->yield;
    size_t thrown_mark = S->thrown.len;
    const Expr *saved_ee = S->expect_expr;
    Type saved_et = S->expect;
    S->method = ms;
    S->lambda = li;
    S->field = NULL;
    S->loop_depth = S->break_depth = 0;
    S->label_base = S->labels.len;
    S->yield = NULL;
    S->expect_expr = NULL;
    S->lambda_depth++;
    Type result = ty(TY_VOID);
    if (lam->as.lambda.expr) {
        Expr *body = lam->as.lambda.expr;
        if (!infer_ret && li->ret.kind == TY_VOID) {
            Type bt = check_expr(S, body);
            if (bt.kind != TY_ERROR && body->kind != EXPR_CALL && body->kind != EXPR_ASSIGN && body->kind != EXPR_NEW) {
                error(S, body->span, "a lambda for '%s' returns nothing; its body must be a statement such as a call",
                      signature(S, sam));
            }
        } else if (infer_ret) {
            result = check_value(S, body);
        } else {
            result = check_value_to(S, body, li->ret);
            check_assignable(S, result, li->ret, body, " in lambda result");
        }
    } else {
        check_stmt(S, lam->as.lambda.block);
        result = infer_ret ? li->inferred : li->ret;
        Type need = result;
        if (need.kind != TY_VOID && need.kind != TY_ERROR && !always_returns(lam->as.lambda.block)) {
            error(S, e->span, "missing return statement in lambda");
        }
    }
    StrBuf fix = {0};
    sb_printf(&fix, "'%s' does not declare it, so the %s must catch it", signature(S, sam),
              e->kind == EXPR_LAMBDA ? "lambda" : "method");
    check_thrown(S, thrown_mark, sam->throws, sam->throws_count, fix.data);
    sb_free(&fix);
    S->lambda_depth--;
    S->method = saved_m;
    S->lambda = saved_l;
    S->field = saved_f;
    S->loop_depth = saved_loop;
    S->break_depth = saved_break;
    S->label_base = saved_label_base;
    S->yield = saved_yield;
    S->expect_expr = saved_ee;
    S->expect = saved_et;
    S->locals.len = mark;
    if (lam != e) set_type(lam, target);
    if (li->uses_this && saved_l) saved_l->uses_this = true;
    if (li->uses_this && !saved_l && saved_f && !is_static_field(saved_f)) {
        /* The object is copied out of its constructor (objects are values),
         * so the `this` such a lambda holds would not be the object's. */
        error(S, e->span, "a %s in a field initializer cannot use 'this' (fields or methods of the object): the "
              "object is copied when the constructor returns; create it in a method instead",
              e->kind == EXPR_LAMBDA ? "lambda" : "method reference");
    }
    set_type(e, target);
    return infer_ret ? result : target;
}

static Type check_switch(Sema *S, SwitchBody *sw, Expr *as_expr);

/* a[i] */
static Type check_index(Sema *S, Expr *e) {
    Type at = check_value(S, e->as.index.object);
    Type it = check_value(S, e->as.index.index);
    if (at.kind == TY_ERROR || it.kind == TY_ERROR) return set_type(e, ty(TY_ERROR));
    if (!is_array_type(at)) {
        error(S, e->as.index.object->span, "'[ ]' needs an array, found '%s'%s", type_name(at),
              at.kind == TY_OBJECT && at.cls == S->list_cls   ? "; use get(i) for a List"
              : at.kind == TY_OBJECT && at.cls == S->map_cls  ? "; use get(key) for a Map"
              : at.kind == TY_STRING                          ? "; use charAt(i) for a String"
                                                              : "");
        return set_type(e, ty(TY_ERROR));
    }
    if (it.kind != TY_INT) {
        error(S, e->as.index.index->span, "an array index must be 'Int', found '%s'", type_name(it));
        return set_type(e, ty(TY_ERROR));
    }
    return set_type(e, at.args[0]);
}

/* {a, b, c} for an array of type t. */
static Type check_array_init(Sema *S, Expr *e, Type t) {
    if (t.kind == TY_ERROR) return set_type(e, t);
    if (!is_array_type(t)) {
        error(S, e->span, "'{...}' creates an array, but the type here is '%s'", type_name(t));
        return set_type(e, ty(TY_ERROR));
    }
    Type elem = t.args[0];
    for (size_t i = 0; i < e->as.array_init.count; i++) {
        Expr *item = e->as.array_init.items[i];
        if (item->kind == EXPR_ARRAY_INIT) {
            check_array_init(S, item, elem);
        } else {
            Type vt = check_value_to(S, item, elem);
            check_assignable(S, vt, elem, item, "");
        }
    }
    return set_type(e, t);
}

/* new T[n], new T[n][m], new T[n][], new T[]{...} */
static Type check_new_array(Sema *S, Expr *e) {
    Type elem = resolve_type(S, e->as.new_array.elem);
    bool ok = elem.kind != TY_ERROR;
    if (ok && elem.kind == TY_VOID) {
        error(S, e->as.new_array.elem->span, "cannot create an array of 'void'");
        ok = false;
    }
    if (ok && e->as.new_array.elem->arg_count) {
        /* Java refuses generic arrays; Coil's arrays are values, so they are fine. */
    }
    for (size_t i = 0; i < e->as.new_array.sizes.count; i++) {
        Expr *n = e->as.new_array.sizes.items[i];
        Type nt = check_value(S, n);
        if (nt.kind != TY_ERROR && nt.kind != TY_INT) {
            error(S, n->span, "an array length must be 'Int', found '%s'", type_name(nt));
            ok = false;
        }
    }
    if (!ok) {
        if (e->as.new_array.init) set_type(e->as.new_array.init, ty(TY_ERROR));
        return set_type(e, ty(TY_ERROR));
    }
    Type t = elem;
    for (unsigned i = 0; i < e->as.new_array.dims; i++) t = array_of(t);
    if (e->as.new_array.init) check_array_init(S, e->as.new_array.init, t);
    return set_type(e, t);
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
        if (e->outer) return set_type(e, self_type(outer_class_at(S, e->outer))); /* outer_object() checked it */
        if (e->as.this_.qual) return check_qualified_this(S, e);
        if (S->is_static) {
            error(S, e->span, "cannot use 'this' in a static context");
            return set_type(e, ty(TY_ERROR));
        }
        if (S->lambda) S->lambda->uses_this = true;
        return set_type(e, self_type(S->cls));
    case EXPR_NAME: return check_name(S, e);
    case EXPR_MEMBER: return check_member(S, e);
    case EXPR_CALL: return check_call(S, e);
    case EXPR_CLASS_LIT: return check_class_lit(S, e);
    case EXPR_INDEX: return check_index(S, e);
    case EXPR_NEW_ARRAY: return check_new_array(S, e);
    case EXPR_ARRAY_INIT:
        error(S, e->span, "'{...}' creates an array only where it is declared (Int[] a = {...}); "
              "elsewhere write new T[]{...}");
        for (size_t i = 0; i < e->as.array_init.count; i++) {
            if (e->as.array_init.items[i]->kind != EXPR_ARRAY_INIT) check_expr(S, e->as.array_init.items[i]);
        }
        return set_type(e, ty(TY_ERROR));
    case EXPR_SWITCH: return check_switch(S, e->as.switch_, e);
    case EXPR_NEW: return check_new(S, e);
    case EXPR_UNARY: {
        if (e->as.unary.op == TOK_BANG) return check_flow(S, e, NULL, NULL);
        Type t = check_value(S, e->as.unary.operand);
        if (t.kind == TY_ERROR) return set_type(e, t);
        if (e->as.unary.op == TOK_TILDE ? t.kind == TY_INT : is_numeric(t)) return set_type(e, t);
        error(S, e->span, "operator %s cannot be applied to '%s'", token_kind_desc(e->as.unary.op),
              type_name(t));
        return set_type(e, ty(TY_ERROR));
    }
    case EXPR_BINARY:
        if (e->as.binary.op == TOK_AND_AND || e->as.binary.op == TOK_OR_OR) return check_flow(S, e, NULL, NULL);
        return check_binary(S, e);
    case EXPR_ASSIGN: return check_assign(S, e);
    case EXPR_INSTANCEOF: return check_instanceof(S, e, NULL);
    case EXPR_CAST: return check_cast(S, e);
    case EXPR_COND: return check_conditional(S, e);
    case EXPR_SUPER:
        error(S, e->span, "'super' must be followed by '.' or '('");
        return set_type(e, ty(TY_ERROR));
    case EXPR_LAMBDA:
    case EXPR_METHOD_REF:
        if (S->expect_expr == e) return check_lambda(S, e, S->expect, false);
        {
            Type t = ty(TY_LAMBDA);
            t.param = e->kind == EXPR_LAMBDA ? (unsigned)e->as.lambda.param_count : ~0u;
            return set_type(e, t);
        }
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

static void check_cond_flow(Sema *S, Expr *cond, Bindings *t, Bindings *f) {
    Type ct = check_flow(S, cond, t, f);
    if (ct.kind == TY_CLASS || ct.kind == TY_VOID) {
        error(S, cond->span, "condition must be 'Boolean', found '%s'", type_name(ct));
    } else if (ct.kind != TY_ERROR && ct.kind != TY_BOOL) {
        error(S, cond->span, "condition must be 'Boolean', found '%s'", type_name(ct));
    }
}

static void declare_local(Sema *S, StrView name, Span sp, Type type, bool is_final) {
    Local *prev = find_local(S, name);
    if (prev && (size_t)(prev - S->locals.items) >= S->local_base) {
        error(S, sp, "variable '" SV_FMT "' is already defined in this method", SV_ARG(name));
    }
    Local l = {0};
    l.name = name;
    l.type = type;
    l.is_final = is_final;
    l.lambda = S->lambda_depth;
    vec_push(&S->locals, l);
}

/* `var` in `var x = ...`: the type of the value. */
static bool is_var_type(const TypeRef *t) {
    return t->name.count == 1 && sv_eq_cstr(t->name.parts[0], "var") && !t->arg_count && !t->dims;
}

/* The type `var x = init` gets. */
static Type infer_var(Sema *S, Stmt *s) {
    Expr *init = s->as.var.init;
    s->as.var.inferred = true;
    if (!init) {
        error(S, s->as.var.name_span, "'var' needs a value to take the type from: var " SV_FMT " = ...",
              SV_ARG(s->as.var.name));
        return ty(TY_ERROR);
    }
    if (init->kind == EXPR_ARRAY_INIT) {
        error(S, init->span, "'var' cannot take its type from '{...}'; write the array's type, or new T[]{...}");
        return ty(TY_ERROR);
    }
    Type t = check_value(S, init);
    if (t.kind == TY_NULL) {
        error(S, init->span, "'var' cannot take its type from 'null'");
        return ty(TY_ERROR);
    }
    if (t.kind == TY_LAMBDA) {
        loose_lambdas(S, &init, 1);
        error(S, init->span, "'var' cannot take its type from a %s; write the interface it implements",
              init->kind == EXPR_METHOD_REF ? "method reference" : "lambda");
        return ty(TY_ERROR);
    }
    return t;
}

static Type check_array_init(Sema *S, Expr *e, Type t);

static void check_var(Sema *S, Stmt *s) {
    Type t;
    if (is_var_type(s->as.var.type)) {
        t = infer_var(S, s);
    } else {
        t = resolve_type(S, s->as.var.type);
        if (s->as.var.init && s->as.var.init->kind == EXPR_ARRAY_INIT) {
            check_array_init(S, s->as.var.init, t);
        } else if (s->as.var.init) {
            Type it = check_value_to(S, s->as.var.init, t);
            check_assignable(S, it, t, s->as.var.init, "");
        }
    }
    s->as.var.resolved = t;
    declare_local(S, s->as.var.name, s->as.var.name_span, t, s->as.var.is_final);
}

/* for (T x : iterable): iterable is a List, Set, Collection or Iterable. */
static void check_foreach(Sema *S, Stmt *s) {
    Stmt *var = s->as.foreach.var;
    Type it = check_value(S, s->as.foreach.iterable);
    bool infer = is_var_type(var->as.var.type);
    Type t = infer ? ty(TY_ERROR) : resolve_type(S, var->as.var.type);
    Type up;
    s->as.foreach.elem = ty(TY_ERROR);
    if (it.kind == TY_ERROR) {
        /* reported */
    } else if (!as_super(it, S->iterable_cls, &up) && !as_array(it, &up)) {
        error(S, s->as.foreach.iterable->span, "for-each needs an array, a List, a Set or another Iterable, found '%s'",
              type_name(it));
    } else {
        s->as.foreach.elem = up.args[0];
        if (infer) {
            t = up.args[0];
            var->as.var.inferred = true;
        } else if (!assignable(up.args[0], t, NULL)) {
            error(S, var->span, "cannot convert element type '%s' to '%s'", type_name(up.args[0]),
                  type_name(t));
        }
    }
    var->as.var.resolved = t;
    declare_local(S, var->as.var.name, var->as.var.name_span, t, var->as.var.is_final);
    S->loop_depth++;
    S->break_depth++;
    check_stmt(S, s->as.foreach.body);
    S->loop_depth--;
    S->break_depth--;
}

/* ---- switch -------------------------------------------------------------------- */

/* The switch expression whose `yield`s are being checked. */
typedef struct YieldCtx {
    bool targeted; /* its context gives its type: want */
    Type want;
    Vec(Expr *) values;
} YieldCtx;

static bool is_enum_type(Type t) { return t.kind == TY_OBJECT && t.cls->is_enum; }

/* An enum's constant named n, or NULL. */
static FieldSym *enum_constant_named(const ClassSym *c, StrView n) {
    for (size_t i = 0; i < c->constant_count; i++) {
        if (sv_eq(c->constants[i]->name, n)) return c->constants[i];
    }
    return NULL;
}

/* A case label's value, to find duplicates: "i42", "c65", "s<text>", "e3". */
static const char *label_key(Sema *S, const Expr *l) {
    StrBuf b = {0};
    const Expr *v = l->kind == EXPR_UNARY && l->as.unary.op == TOK_MINUS ? l->as.unary.operand : l;
    switch (v->kind) {
    case EXPR_INT: sb_printf(&b, "i%" PRId64, v == l ? v->value.i : -v->value.i); break;
    case EXPR_CHAR: sb_printf(&b, "c%" PRIu32, v->value.c); break;
    case EXPR_STRING: sb_append(&b, "s"); sb_append_sv(&b, v->as.literal); break;
    case EXPR_NULL: sb_append(&b, "null"); break;
    default:
        if (l->ref == REF_FIELD && l->sym.field->enum_constant) sb_printf(&b, "e%u", l->sym.field->ordinal);
        else if (l->ref == REF_FIELD) sb_printf(&b, "f%p", (void *)l->sym.field);
        else return NULL;
    }
    const char *k = arena_strdup(S->arena, b.data);
    sb_free(&b);
    return k;
}

/* Can this case label be compared with the selector? Constants only: a
 * literal, or a static final field of a builtin type. */
static void check_case_label(Sema *S, SwitchBody *sw, Expr *l) {
    if (l->kind == EXPR_NULL) {
        set_type(l, ty(TY_NULL));
        sw->has_null = true;
        return;
    }
    Type sel = sw->sel;
    if (l->kind == EXPR_NAME && is_probe(S, l->as.name)) {
        probe_hit(S, PROBE_CASE, sel);
        set_type(l, ty(TY_ERROR));
        return;
    }
    if (is_enum_type(sel)) {
        /* case RED, or case Color.RED */
        FieldSym *f = NULL;
        if (l->kind == EXPR_NAME) {
            f = enum_constant_named(sel.cls, l->as.name);
        } else if (l->kind == EXPR_MEMBER) {
            Type t = check_expr(S, l);
            if (t.kind == TY_ERROR) return;
            f = l->ref == REF_FIELD && l->sym.field->enum_constant ? l->sym.field : NULL;
            if (f && f->owner != sel.cls) f = NULL;
        }
        if (!f) {
            error(S, l->span, "a case of a switch on '%s' must be one of its constants", type_name(sel));
            set_type(l, ty(TY_ERROR));
            return;
        }
        l->ref = REF_FIELD;
        l->sym.field = f;
        set_type(l, sel);
        return;
    }
    Type t = check_value(S, l);
    if (t.kind == TY_ERROR || sel.kind == TY_ERROR) return;
    const Expr *v = l->kind == EXPR_UNARY && l->as.unary.op == TOK_MINUS ? l->as.unary.operand : l;
    bool constant = v->kind == EXPR_INT || v->kind == EXPR_CHAR || (v->kind == EXPR_STRING && v == l) ||
                    (l->ref == REF_FIELD && is_static_field(l->sym.field) && (l->sym.field->modifiers & MOD_FINAL) &&
                     is_builtin_kind(l->sym.field->type));
    if (!constant) {
        error(S, l->span, "a case must be a constant: a literal, or a static final field");
    } else if (!type_eq(t, sel)) {
        error(S, l->span, "a case of a switch on '%s' cannot be '%s'", type_name(sel), type_name(t));
    }
}

/* Can a statement reach the end of a case of a switch expression? Then it
 * would neither yield a value nor throw. */
static bool completes(const Stmt *s) { return !always_returns(s); }

static Type check_switch(Sema *S, SwitchBody *sw, Expr *as_expr) {
    sw->id = ++S->next_switch_id;
    bool targeted = as_expr && S->expect_expr == as_expr && S->expect.kind != TY_ERROR && S->expect.kind != TY_VOID;
    Type want = S->expect;
    Type sel = sw->sel = check_value(S, sw->selector);
    if (sel.kind != TY_ERROR && sel.kind != TY_INT && sel.kind != TY_CHAR && sel.kind != TY_STRING &&
        !is_enum_type(sel)) {
        error(S, sw->selector->span, "a switch needs an Int, Char, String or enum value, found '%s'", type_name(sel));
        sel = sw->sel = ty(TY_ERROR);
    }
    YieldCtx y = {0};
    YieldCtx *saved_yield = S->yield;
    unsigned saved_loop = S->loop_depth, saved_break = S->break_depth;
    size_t saved_base = S->label_base;
    if (as_expr) {
        /* break and continue cannot leave a switch expression, nor can return. */
        y.targeted = targeted;
        y.want = want;
        S->yield = &y;
        S->loop_depth = S->break_depth = 0;
        S->label_base = S->labels.len;
    } else {
        S->break_depth++;
    }
    S->expect_expr = NULL;
    Vec(const char *) seen = {0};
    bool has_default = false;
    size_t enum_seen = 0;
    for (size_t i = 0; i < sw->case_count; i++) {
        SwitchCase *c = &sw->cases[i];
        if (c->is_default) {
            if (has_default) error(S, c->span, "the switch already has a 'default'");
            has_default = true;
        }
        for (size_t k = 0; k < c->label_count; k++) {
            Expr *l = c->labels[k];
            check_case_label(S, sw, l);
            if (l->type.kind == TY_ERROR) continue;
            const char *key = label_key(S, l);
            bool dup = false;
            for (size_t j = 0; key && j < seen.len && !dup; j++) dup = strcmp(seen.items[j], key) == 0;
            if (dup) {
                error(S, l->span, "duplicate case label");
            } else if (key) {
                vec_push(&seen, key);
                if (key[0] == 'e') enum_seen++;
            }
        }
        size_t mark = S->locals.len;
        check_stmt(S, c->body);
        S->locals.len = mark;
        if (as_expr && (sw->arrow ? c->body->kind == STMT_BLOCK : i + 1 == sw->case_count) && completes(c->body)) {
            error(S, c->body->span, "this case of the switch expression must end with 'yield value;' or a throw");
        }
    }
    vec_free(&seen);
    S->yield = saved_yield;
    S->loop_depth = saved_loop;
    S->break_depth = saved_break;
    S->label_base = saved_base;
    if (!as_expr) return ty(TY_VOID);

    bool exhaustive = has_default || (is_enum_type(sel) && enum_seen == sel.cls->constant_count);
    if (!exhaustive && sel.kind != TY_ERROR) {
        error(S, sw->span, "the switch expression does not cover every value; add a 'default'");
    }
    Type result = ty(TY_ERROR);
    if (targeted) {
        result = want;
    } else {
        bool first = true;
        for (size_t i = 0; i < y.values.len; i++) {
            Type t = y.values.items[i]->type;
            if (t.kind == TY_LAMBDA) {
                error(S, y.values.items[i]->span, "the type of this %s is not known here; assign it to a variable first",
                      y.values.items[i]->kind == EXPR_METHOD_REF ? "method reference" : "lambda");
                result = ty(TY_ERROR);
                break;
            }
            result = first ? t : cond_type(result, t);
            first = false;
        }
        if (first) result = ty(TY_ERROR); /* no yield: reported */
    }
    vec_free(&y.values);
    sw->result = result;
    return set_type(as_expr, result);
}

/* yield v; */
static void check_yield(Sema *S, Stmt *s) {
    YieldCtx *y = S->yield;
    if (!y) {
        check_expr(S, s->as.yielded);
        error(S, s->span, "'yield' outside of a switch expression");
        return;
    }
    Type t;
    if (y->targeted) {
        t = check_value_to(S, s->as.yielded, y->want);
        check_assignable(S, t, y->want, s->as.yielded, "");
    } else {
        t = check_value(S, s->as.yielded);
    }
    vec_push(&y->values, s->as.yielded);
}

/* ---- labels, break and continue -------------------------------------------- */

static bool is_loop(const Stmt *s) {
    return s->kind == STMT_WHILE || s->kind == STMT_FOR || s->kind == STMT_FOREACH || s->kind == STMT_DO;
}

static void check_jump(Sema *S, Stmt *s) {
    bool brk = s->kind == STMT_BREAK;
    StrView label = s->as.jump.label;
    if (!label.len) {
        if (brk ? !S->break_depth : !S->loop_depth) {
            error(S, s->span, "'%s' outside of a loop%s%s", brk ? "break" : "continue", brk ? " or switch" : "",
                  S->yield ? " (it cannot leave a switch expression)"
                  : S->lambda ? " (a lambda cannot leave a loop around it)" : "");
        }
        return;
    }
    for (size_t i = S->labels.len; i-- > S->label_base;) {
        Stmt *l = S->labels.items[i];
        if (!sv_eq(l->as.labeled.name, label)) continue;
        if (!brk && !is_loop(l->as.labeled.body)) {
            error(S, s->as.jump.label_span, "'continue " SV_FMT "': '" SV_FMT "' is not the label of a loop",
                  SV_ARG(label), SV_ARG(label));
            return;
        }
        s->as.jump.target = l->as.labeled.id;
        if (brk) l->as.labeled.breaks = true;
        else l->as.labeled.continues = true;
        return;
    }
    for (size_t i = 0; i < S->label_base; i++) {
        if (sv_eq(S->labels.items[i]->as.labeled.name, label)) {
            error(S, s->as.jump.label_span, "'%s " SV_FMT "' cannot leave a %s", brk ? "break" : "continue", SV_ARG(label),
                  S->yield ? "switch expression" : "lambda");
            return;
        }
    }
    error(S, s->as.jump.label_span, "undefined label '" SV_FMT "'", SV_ARG(label));
}

static void check_labeled(Sema *S, Stmt *s) {
    for (size_t i = S->label_base; i < S->labels.len; i++) {
        if (sv_eq(S->labels.items[i]->as.labeled.name, s->as.labeled.name)) {
            error(S, s->span, "label '" SV_FMT "' is already in use", SV_ARG(s->as.labeled.name));
        }
    }
    s->as.labeled.id = ++S->next_label_id;
    vec_push(&S->labels, s);
    check_stmt(S, s->as.labeled.body);
    S->labels.len--;
}

/* throw x: an exception object, or a value of a builtin type. */
static void check_throw(Sema *S, Stmt *s) {
    Expr *e = s->as.thrown;
    Type t = check_value(S, e);
    if (t.kind == TY_ERROR || t.kind == TY_NULL || is_builtin_kind(t)) return;
    Local *l = e->kind == EXPR_NAME && e->ref == REF_LOCAL ? find_local(S, e->as.name) : NULL;
    if (l && l->is_caught && !l->reassigned) {
        /* Rethrowing: only what the try block can throw (Java's precise rethrow). */
        for (size_t i = 0; i < l->rethrow_count; i++) note_throw(S, l->rethrow[i], s->span, NULL);
        return;
    }
    if (!is_throwable(S, t)) {
        error(S, e->span, "cannot throw '%s'; throw an object of an exception class (a subclass of Throwable) or a "
              "value of a builtin type", type_name(t));
        return;
    }
    note_throw(S, t, s->span, NULL);
}

/* The nearest class that is a supertype of every alternative. */
static bool common_class(Type t, const Type *ts, size_t n, Type *out) {
    bool all = true;
    for (size_t i = 0; i < n && all; i++) all = is_subtype(ts[i], t);
    if (all) {
        *out = t;
        return true;
    }
    for (size_t i = 0; i < t.cls->superclass_count; i++) {
        if (common_class(t.cls->supers[i], ts, n, out)) return true;
    }
    return false;
}

/* The type of one catch alternative. */
static Type check_catch_type(Sema *S, const TypeRef *r) {
    Type t = resolve_type(S, r);
    if (t.kind == TY_ERROR || is_builtin_kind(t) || is_object_type(t)) return t;
    if (t.kind == TY_OBJECT && t.cls->is_throwable) return t;
    error(S, r->span, "cannot catch '%s'; catch an exception class (Throwable or a subclass), a builtin type, or "
          "Object for everything", type_name(t));
    return ty(TY_ERROR);
}

/* try (R r = ...): r must be AutoCloseable; its close() runs at the end. */
static void check_resources(Sema *S, Stmt *s) {
    size_t n = s->as.try_.resource_count;
    s->as.try_.closers = n ? zalloc(S, n * sizeof *s->as.try_.closers) : NULL;
    for (size_t i = 0; i < n; i++) {
        Stmt *r = s->as.try_.resources[i];
        Type t;
        if (r->kind == STMT_VAR) {
            check_var(S, r);
            S->locals.items[S->locals.len - 1].is_final = true; /* as in Java */
            t = r->as.var.resolved;
        } else {
            Expr *e = r->as.expr;
            t = check_value(S, e);
            if (t.kind != TY_ERROR && e->ref != REF_LOCAL && e->ref != REF_FIELD) {
                error(S, e->span, "a resource must be declared here (R r = ...) or be a variable");
                continue;
            }
        }
        if (t.kind == TY_ERROR) continue;
        Type up;
        if (t.kind != TY_OBJECT || !S->autocloseable_cls || !as_super(t, S->autocloseable_cls, &up)) {
            error(S, r->span, "'%s' cannot be a resource: it does not implement AutoCloseable", type_name(t));
            continue;
        }
        size_t count;
        MethodSym **ms = class_methods(t.cls, &count);
        for (size_t k = 0; k < count; k++) {
            if (sv_eq_cstr(ms[k]->name, "close") && ms[k]->param_count == 0 && ms[k]->kind != MK_BRIDGE) {
                s->as.try_.closers[i] = ms[k];
                break;
            }
        }
        if (s->as.try_.closers[i]) note_throws(S, s->as.try_.closers[i], r->span);
    }
}

static void check_try(Sema *S, Stmt *s) {
    size_t mark = S->thrown.len, errors = S->diag->errors, locals = S->locals.len;
    check_resources(S, s);
    check_stmt(S, s->as.try_.body);
    S->locals.len = locals;
    bool body_ok = S->diag->errors == errors; /* else a throw may be missing */
    size_t n = S->thrown.len - mark;
    ThrowSite *sites = zalloc(S, (n + 1) * sizeof *sites);
    for (size_t i = 0; i < n; i++) sites[i] = S->thrown.items[mark + i];
    bool *caught = zalloc(S, n + 1);
    S->thrown.len = mark;
    Vec(Type) seen = {0};
    for (size_t i = 0; i < s->as.try_.catch_count; i++) {
        CatchClause *c = &s->as.try_.catches[i];
        c->resolved = zalloc(S, c->type_count * sizeof *c->resolved);
        Vec(Type) rethrow = {0};
        bool ok = true;
        for (size_t k = 0; k < c->type_count; k++) {
            Type t = c->resolved[k] = check_catch_type(S, c->types[k]);
            Span at = c->types[k]->span;
            if (t.kind == TY_ERROR) {
                ok = false;
                continue;
            }
            for (size_t j = 0; j < k; j++) {
                Type o = c->resolved[j];
                if (o.kind != TY_ERROR && (is_subtype(t, o) || is_subtype(o, t) || is_object_type(o) || is_object_type(t))) {
                    error(S, at, "alternatives '%s' and '%s' of a catch clause overlap", type_name(o), type_name(t));
                    break;
                }
            }
            for (size_t j = 0; j < seen.len; j++) {
                if (is_object_type(seen.items[j]) || is_subtype(t, seen.items[j])) {
                    error(S, at, "'%s' is already caught by the clause for '%s'", type_name(t), type_name(seen.items[j]));
                    break;
                }
            }
            bool related = false;
            for (size_t j = 0; j < n; j++) {
                Type st = sites[j].type;
                bool all = is_object_type(t) || is_subtype(st, t);
                if (!all && !is_subtype(t, st)) continue;
                related = true;
                if (!caught[j]) vec_push(&rethrow, all ? st : t);
            }
            if (body_ok && !related && is_checked(S, t) && t.cls != S->exception_cls && t.cls != S->throwable_cls) {
                error(S, at, "exception '%s' is never thrown in the try block", type_name(t));
            }
        }
        for (size_t k = 0; k < c->type_count; k++) {
            if (c->resolved[k].kind == TY_ERROR) continue;
            vec_push(&seen, c->resolved[k]);
            for (size_t j = 0; j < n; j++) {
                caught[j] = caught[j] || is_object_type(c->resolved[k]) || is_subtype(sites[j].type, c->resolved[k]);
            }
        }
        c->var_type = ok ? c->resolved[0] : ty(TY_ERROR);
        if (ok && c->type_count > 1) {
            bool objects = true;
            for (size_t k = 0; k < c->type_count; k++) objects = objects && c->resolved[k].kind == TY_OBJECT;
            if (!objects || !common_class(c->resolved[0], c->resolved, c->type_count, &c->var_type)) {
                c->var_type = ty_cls(TY_OBJECT, S->object_cls);
            }
        }
        /* As in Java, a multi-catch parameter is final. */
        declare_local(S, c->name, c->name_span, c->var_type, c->is_final || c->type_count > 1);
        Local *l = &S->locals.items[S->locals.len - 1];
        l->is_caught = true;
        l->rethrow = rethrow.len ? arena_memdup(S->arena, rethrow.items, rethrow.len * sizeof *rethrow.items) : NULL;
        l->rethrow_count = rethrow.len;
        vec_free(&rethrow);
        check_stmt(S, c->body);
        S->locals.len = locals;
    }
    vec_free(&seen);
    for (size_t j = 0; j < n; j++) {
        if (!caught[j]) vec_push(&S->thrown, sites[j]);
    }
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
    case STMT_IF: {
        /* Pattern variables: in the branch where the test holds, and after
         * the if when the other branch cannot complete (if (!(o instanceof
         * T t)) return; t...). */
        Bindings t = {0}, f = {0};
        check_cond_flow(S, s->as.if_.cond, &t, &f);
        bind_all(S, &t);
        check_stmt(S, s->as.if_.then_branch);
        S->locals.len = mark;
        if (s->as.if_.else_branch) {
            bind_all(S, &f);
            check_stmt(S, s->as.if_.else_branch);
            S->locals.len = mark;
        }
        if (always_returns(s->as.if_.then_branch) && !s->as.if_.else_branch) bind_all(S, &f);
        else if (s->as.if_.else_branch && always_returns(s->as.if_.else_branch) &&
                 !always_returns(s->as.if_.then_branch)) bind_all(S, &t);
        vec_free(&t);
        vec_free(&f);
        return; /* keeps the bindings after the if */
    }
    case STMT_WHILE: {
        Bindings t = {0}, f = {0};
        check_cond_flow(S, s->as.while_.cond, &t, &f);
        bind_all(S, &t);
        S->loop_depth++;
        S->break_depth++;
        check_stmt(S, s->as.while_.body);
        S->loop_depth--;
        S->break_depth--;
        S->locals.len = mark;
        vec_free(&t);
        vec_free(&f);
        break;
    }
    case STMT_FOR:
        if (s->as.for_.init) check_stmt(S, s->as.for_.init);
        if (s->as.for_.cond) check_cond(S, s->as.for_.cond, "condition");
        if (s->as.for_.update) check_expr(S, s->as.for_.update);
        S->loop_depth++;
        S->break_depth++;
        check_stmt(S, s->as.for_.body);
        S->loop_depth--;
        S->break_depth--;
        S->locals.len = mark;
        break;
    case STMT_FOREACH: check_foreach(S, s); S->locals.len = mark; break;
    case STMT_DO:
        S->loop_depth++;
        S->break_depth++;
        check_stmt(S, s->as.do_.body);
        S->loop_depth--;
        S->break_depth--;
        S->locals.len = mark;
        check_cond(S, s->as.do_.cond, "condition");
        break;
    case STMT_SWITCH: check_switch(S, s->as.switch_, NULL); break;
    case STMT_LABELED: check_labeled(S, s); break;
    case STMT_YIELD: check_yield(S, s); break;
    case STMT_BREAK:
    case STMT_CONTINUE: check_jump(S, s); break;
    case STMT_THROW: check_throw(S, s); break;
    case STMT_TRY: check_try(S, s); break;
    case STMT_RETURN: {
        if (S->yield) {
            error(S, s->span, "cannot return from inside a switch expression; 'yield' gives it a value");
            if (s->as.ret) check_expr(S, s->as.ret);
            break;
        }
        if (!S->method) break;
        Type ret = S->method->kind == MK_CTOR ? ty(TY_VOID) : S->method->ret;
        LambdaInfo *li = S->method->kind == MK_LAMBDA ? S->method->lambda : NULL;
        if (li && li->infer_ret) {
            /* The result decides an open type parameter: take the first. */
            if (s->as.ret) {
                Type t = check_value(S, s->as.ret);
                if (li->inferred.kind == TY_VOID) li->inferred = t;
                else if (!assignable(t, li->inferred, s->as.ret)) {
                    error(S, s->as.ret->span, "lambda returns both '%s' and '%s'", type_name(li->inferred),
                          type_name(t));
                }
            }
            break;
        }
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

/* Does s contain a break that leaves the loop (or switch) around it? A
 * labeled break may leave it too. */
static bool has_labeled_break(const Stmt *s);

static bool has_break(const Stmt *s) {
    switch (s->kind) {
    case STMT_BREAK: return true;
    case STMT_LABELED: return has_break(s->as.labeled.body);
    case STMT_BLOCK:
        for (size_t i = 0; i < s->as.block.count; i++) {
            if (has_break(s->as.block.items[i])) return true;
        }
        return false;
    case STMT_IF:
        return has_break(s->as.if_.then_branch) || (s->as.if_.else_branch && has_break(s->as.if_.else_branch));
    case STMT_TRY:
        for (size_t i = 0; i < s->as.try_.catch_count; i++) {
            if (has_break(s->as.try_.catches[i].body)) return true;
        }
        return has_break(s->as.try_.body);
    case STMT_WHILE: return has_labeled_break(s->as.while_.body);
    case STMT_FOR: return has_labeled_break(s->as.for_.body);
    case STMT_FOREACH: return has_labeled_break(s->as.foreach.body);
    case STMT_DO: return has_labeled_break(s->as.do_.body);
    case STMT_SWITCH:
        for (size_t i = 0; i < s->as.switch_->case_count; i++) {
            if (has_labeled_break(s->as.switch_->cases[i].body)) return true;
        }
        return false;
    default: return false; /* a break in an inner loop leaves only that one */
    }
}

/* Any `break name;` in s: it may leave a statement around s. */
static bool has_labeled_break(const Stmt *s) {
    switch (s->kind) {
    case STMT_BREAK: return s->as.jump.label.len != 0;
    case STMT_BLOCK:
        for (size_t i = 0; i < s->as.block.count; i++) {
            if (has_labeled_break(s->as.block.items[i])) return true;
        }
        return false;
    case STMT_IF:
        return has_labeled_break(s->as.if_.then_branch) ||
               (s->as.if_.else_branch && has_labeled_break(s->as.if_.else_branch));
    case STMT_TRY:
        for (size_t i = 0; i < s->as.try_.catch_count; i++) {
            if (has_labeled_break(s->as.try_.catches[i].body)) return true;
        }
        return has_labeled_break(s->as.try_.body);
    case STMT_LABELED: return has_labeled_break(s->as.labeled.body);
    case STMT_WHILE: return has_labeled_break(s->as.while_.body);
    case STMT_FOR: return has_labeled_break(s->as.for_.body);
    case STMT_FOREACH: return has_labeled_break(s->as.foreach.body);
    case STMT_DO: return has_labeled_break(s->as.do_.body);
    case STMT_SWITCH:
        for (size_t i = 0; i < s->as.switch_->case_count; i++) {
            if (has_labeled_break(s->as.switch_->cases[i].body)) return true;
        }
        return false;
    default: return false;
    }
}

/* Conservative: does no path through s reach the statement after it (all
 * return, throw, or jump within the loop around s)? */
static bool always_returns(const Stmt *s) {
    switch (s->kind) {
    case STMT_RETURN:
    case STMT_THROW:
    case STMT_YIELD:
    case STMT_BREAK:
    case STMT_CONTINUE: return true;
    case STMT_LABELED: return always_returns(s->as.labeled.body) && !has_labeled_break(s->as.labeled.body);
    case STMT_DO: return is_true_literal(s->as.do_.cond) && !has_break(s->as.do_.body);
    case STMT_SWITCH: {
        /* Every value reaches a case, and none gets past the switch. */
        const SwitchBody *sw = s->as.switch_;
        bool has_default = false;
        for (size_t i = 0; i < sw->case_count; i++) {
            if (sw->cases[i].is_default) has_default = true;
            if (has_break(sw->cases[i].body)) return false;
            if (sw->arrow && !always_returns(sw->cases[i].body)) return false;
        }
        if (!has_default || !sw->case_count) return false;
        return sw->arrow || always_returns(sw->cases[sw->case_count - 1].body);
    }
    case STMT_TRY:
        for (size_t i = 0; i < s->as.try_.catch_count; i++) {
            if (!always_returns(s->as.try_.catches[i].body)) return false;
        }
        return always_returns(s->as.try_.body);
    case STMT_BLOCK:
        for (size_t i = 0; i < s->as.block.count; i++) {
            if (always_returns(s->as.block.items[i])) return true;
        }
        return false;
    case STMT_IF:
        return s->as.if_.else_branch && always_returns(s->as.if_.then_branch) &&
               always_returns(s->as.if_.else_branch);
    case STMT_WHILE: return is_true_literal(s->as.while_.cond) && !has_break(s->as.while_.body);
    case STMT_FOR:
        return (!s->as.for_.cond || is_true_literal(s->as.for_.cond)) && !has_break(s->as.for_.body);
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
    "Boolean addAll(Collection<T>)", "List<T> subList(Int, Int)", "void sort()", "void sort(Comparator<T>)",
    "void forEach(Consumer<T>)", "Boolean removeIf(Predicate<T>)",
    "String toString()", "Int hashCode()", "Boolean equals(List<T>)",
    "static List<T> of(T...)", NULL,
};
static const char *const set_members[] = {
    "Set()", "Set(Collection<T>)",
    "Int size()", "Boolean isEmpty()", "Boolean add(T)", "Boolean remove(T)", "Boolean contains(T)",
    "void clear()", "Boolean addAll(Collection<T>)", "void forEach(Consumer<T>)", "Boolean removeIf(Predicate<T>)",
    "String toString()", "Int hashCode()", "Boolean equals(Set<T>)",
    "static Set<T> of(T...)", NULL,
};
static const char *const map_members[] = {
    "Map()", "Map(Map<K, V>)",
    "Int size()", "Boolean isEmpty()", "V get(K)", "V getOrDefault(K, V)", "V put(K, V)",
    "V putIfAbsent(K, V)", "V remove(K)", "Boolean containsKey(K)", "Boolean containsValue(V)",
    "Set<K> keySet()", "Collection<V> values()", "Set<Map.Entry<K, V>> entrySet()", "void clear()",
    "void putAll(Map<K, V>)", "void forEach(BiConsumer<K, V>)", "String toString()", "Int hashCode()", "Boolean equals(Map<K, V>)", NULL,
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
    "static Duration ofNanos(Int)", "static Duration parse(String)", "static Duration between(Instant, Instant)",
    "static Duration between(DateTime, DateTime)",
    "Int toDays()", "Int toHours()", "Int toMinutes()", "Int toSeconds()", "Int toMillis()", "Int toNanos()",
    "Int getSeconds()", "Int getNano()",
    "Duration plus(Duration)", "Duration minus(Duration)", "Duration multipliedBy(Int)", "Duration negated()",
    "Duration abs()", "Boolean isZero()", "Boolean isNegative()",
    "Int compareTo(Duration)", "String toString()", "Int hashCode()", "Boolean equals(Duration)", NULL,
};
static const char *const duration_fields[] = {"Duration ZERO", NULL};

/* java.lang.Object (runtime/include/coil/lang/any.hpp). */
static const char *const object_members[] = {
    "String toString()", "Int hashCode()", "Boolean equals(Object)", NULL,
};

/* java.lang.Class: the type of X.class (runtime/include/coil/lang/class.hpp). */
static const char *const class_members[] = {
    "String getName()", "String getSimpleName()", "String toString()", "Int hashCode()", "Boolean equals(Class<T>)",
    NULL,
};

/* coil.boot (runtime/include/coil/boot/boot.hpp). */
static const char *const coil_application_members[] = {
    "static ApplicationContext run(Class<T>)", "static ApplicationContext run(Class<T>, List<String>)",
    "static ApplicationContext run(Class<T>, Int, List<String>)", "static Int exit(ApplicationContext)", NULL,
};
static const char *const context_members[] = {
    "String getId()", "Environment getEnvironment()", "Boolean isActive()", "Boolean isRunning()",
    "Int getStartupDate()", "void close()", "Boolean containsBean(String)", "Int getBeanDefinitionCount()",
    "List<String> getBeanDefinitionNames()", "<T> T getBean(Class<T>)", "<T> T getBean(String, Class<T>)",
    "String toString()", "Int hashCode()", "Boolean equals(ApplicationContext)", NULL,
};
static const char *const environment_members[] = {
    "String getProperty(String)", "String getProperty(String, String)", "Boolean containsProperty(String)",
    "String getRequiredProperty(String)", "String resolvePlaceholders(String)",
    "String resolveRequiredPlaceholders(String)",
    "List<String> getActiveProfiles()", "List<String> getDefaultProfiles()", "Boolean matchesProfiles(String...)",
    "String toString()", "Int hashCode()", "Boolean equals(Environment)", NULL,
};

typedef struct {
    const char *display, *name, *qualified, *cpp;
    const char *tparams[3];
    unsigned tparam_count;
    const char *super;
    bool is_abstract;
    const char *const *members; /* "abstract R apply(T)": an interface's abstract method */
    bool static_only;
    const char *const *fields; /* static final constants: "Double PI" */
    bool is_interface;
} LibDef;

/* java.lang.Runnable / Comparable, java.util.Comparator, java.util.function
 * (runtime/include/coil/util/function.hpp). */
static const char *const runnable_members[] = {"abstract void run()", NULL};
static const char *const comparable_members[] = {"abstract Int compareTo(T)", NULL};
static const char *const comparator_members[] = {
    "abstract Int compare(T, T)", "Comparator<T> reversed()", "Comparator<T> thenComparing(Comparator<T>)", NULL,
};
static const char *const supplier_members[] = {"abstract T get()", NULL};
static const char *const consumer_members[] = {"abstract void accept(T)", NULL};
static const char *const biconsumer_members[] = {"abstract void accept(T, U)", NULL};
static const char *const function_members[] = {"abstract R apply(T)", NULL};
static const char *const bifunction_members[] = {"abstract R apply(T, U)", NULL};
static const char *const predicate_members[] = {"abstract Boolean test(T)", "Predicate<T> negate()", NULL};

static const LibDef function_defs[] = {
    {"Runnable", "Runnable", "coil.lang.Runnable", "::coil::lang::Runnable", {0}, 0, NULL, true, runnable_members,
     false, NULL, true},
    {"Comparable", "Comparable", "coil.lang.Comparable", "::coil::lang::Comparable", {"T"}, 1, NULL, true,
     comparable_members, false, NULL, true},
    {"Comparator", "Comparator", "coil.util.Comparator", "::coil::util::Comparator", {"T"}, 1, NULL, true,
     comparator_members, false, NULL, true},
    {"Supplier", "Supplier", "coil.util.function.Supplier", "::coil::util::function::Supplier", {"T"}, 1, NULL,
     true, supplier_members, false, NULL, true},
    {"Consumer", "Consumer", "coil.util.function.Consumer", "::coil::util::function::Consumer", {"T"}, 1, NULL,
     true, consumer_members, false, NULL, true},
    {"BiConsumer", "BiConsumer", "coil.util.function.BiConsumer", "::coil::util::function::BiConsumer", {"T", "U"},
     2, NULL, true, biconsumer_members, false, NULL, true},
    {"Function", "Function", "coil.util.function.Function", "::coil::util::function::Function", {"T", "R"}, 2, NULL,
     true, function_members, false, NULL, true},
    {"BiFunction", "BiFunction", "coil.util.function.BiFunction", "::coil::util::function::BiFunction",
     {"T", "U", "R"}, 3, NULL, true, bifunction_members, false, NULL, true},
    {"Predicate", "Predicate", "coil.util.function.Predicate", "::coil::util::function::Predicate", {"T"}, 1, NULL,
     true, predicate_members, false, NULL, true},
};

/* coil.util.Optional (runtime/include/coil/util/optional.hpp). */
static const char *const optional_members[] = {
    "static Optional<T> of(T)", "static Optional<T> ofNullable(T)", "static Optional<T> empty()",
    "Boolean isPresent()", "Boolean isEmpty()", "T get()", "T orElse(T)", "T orElseGet(Supplier<T>)",
    "T orElseThrow()", "<X> T orElseThrow(Supplier<X>)", "void ifPresent(Consumer<T>)",
    "void ifPresentOrElse(Consumer<T>, Runnable)", "Optional<T> filter(Predicate<T>)",
    "<U> Optional<U> map(Function<T, U>)", "<U> Optional<U> flatMap(Function<T, Optional<U>>)",
    "String toString()", "Int hashCode()", "Boolean equals(Optional<T>)", NULL,
};

/* coil.data (runtime/include/coil/data/repository.hpp). A library class
 * lists the methods it inherits, too. */
static const char *const sort_members[] = {
    "static Sort by(String...)", "static Sort unsorted()", "Sort ascending()", "Sort descending()", "Sort and(Sort)",
    "Boolean isSorted()", "Boolean isUnsorted()",
    "String toString()", "Int hashCode()", "Boolean equals(Sort)", NULL,
};
#define PAGEABLE_MEMBERS                                                                                       \
    "Boolean isPaged()", "Boolean isUnpaged()", "Int getPageNumber()", "Int getPageSize()", "Int getOffset()", \
    "Sort getSort()", "Boolean hasPrevious()", "Pageable next()", "Pageable previousOrFirst()",                \
    "Pageable first()", "String toString()", "Int hashCode()", "Boolean equals(Pageable)"
static const char *const pageable_members[] = {"static Pageable unpaged()", PAGEABLE_MEMBERS, NULL};
static const char *const page_request_members[] = {
    "static PageRequest of(Int, Int)", "static PageRequest of(Int, Int, Sort)", "static PageRequest ofSize(Int)",
    "PageRequest withPage(Int)", "PageRequest withSort(Sort)", PAGEABLE_MEMBERS, NULL,
};
static const char *const page_members[] = {
    "List<T> getContent()", "Int getTotalElements()", "Int getTotalPages()", "Int getNumber()", "Int getSize()",
    "Int getNumberOfElements()", "Sort getSort()", "Pageable getPageable()", "Boolean hasContent()",
    "Boolean isEmpty()", "Boolean hasNext()", "Boolean hasPrevious()", "Boolean isFirst()", "Boolean isLast()",
    "Pageable nextPageable()", "Pageable previousPageable()", "void forEach(Consumer<T>)",
    "<U> Page<U> map(Function<T, U>)",
    "String toString()", "Int hashCode()", "Boolean equals(Page<T>)", NULL,
};
#define CRUD_MEMBERS                                                                                            \
    "abstract T save(T)", "abstract List<T> saveAll(Iterable<T>)", "abstract Optional<T> findById(ID)",         \
    "abstract Boolean existsById(ID)", "abstract List<T> findAll()",                                            \
    "abstract List<T> findAllById(Iterable<ID>)", "abstract Int count()", "abstract void deleteById(ID)",       \
    "abstract void delete(T)", "abstract void deleteAllById(Iterable<ID>)",                                     \
    "abstract void deleteAll(Iterable<T>)", "abstract void deleteAll()"
static const char *const crud_members[] = {CRUD_MEMBERS, NULL};
static const char *const jpa_members[] = {
    CRUD_MEMBERS, "abstract List<T> findAll(Sort)", "abstract Page<T> findAll(Pageable)", NULL,
};

#define RESULT_GETTER(T, N) T " get" N "(String)", T " get" N "(Int)"
static const char *const result_set_members[] = {
    RESULT_GETTER("String", "String"), RESULT_GETTER("Int", "Int"), RESULT_GETTER("Double", "Double"),
    RESULT_GETTER("Float", "Float"), RESULT_GETTER("Boolean", "Boolean"), RESULT_GETTER("Date", "Date"),
    RESULT_GETTER("DateTime", "DateTime"), RESULT_GETTER("Instant", "Instant"), RESULT_GETTER("UUID", "UUID"),
    RESULT_GETTER("Object", "Object"), "Int findColumn(String)", "Int getColumnCount()", "String getColumnLabel(Int)",
    "Int getRow()", "String toString()", "Int hashCode()", "Boolean equals(ResultSet)", NULL,
};
static const char *const row_mapper_members[] = {"abstract T mapRow(ResultSet, Int)", NULL};
static const char *const jdbc_members[] = {
    "void execute(String)", "Int update(String, Object...)", "<T> List<Int> batchUpdate(String, List<List<T>>)",
    "<T> List<T> query(String, RowMapper<T>, Object...)", "<T> T queryForObject(String, RowMapper<T>, Object...)",
    "<T> T queryForObject(String, Class<T>, Object...)", "<T> List<T> queryForList(String, Class<T>, Object...)",
    "List<Map<String, Object>> queryForList(String, Object...)", "Map<String, Object> queryForMap(String, Object...)",
    "String toString()", "Int hashCode()", "Boolean equals(JdbcTemplate)", NULL,
};
static const LibDef data_defs[] = {
    {"Sort", "Sort", "coil.data.Sort", "::coil::data::Sort", {0}, 0, NULL, false, sort_members, false, NULL, false},
    {"Pageable", "Pageable", "coil.data.Pageable", "::coil::data::Pageable", {0}, 0, NULL, false, pageable_members,
     false, NULL, false},
    {"PageRequest", "PageRequest", "coil.data.PageRequest", "::coil::data::PageRequest", {0}, 0, "Pageable", false,
     page_request_members, false, NULL, false},
    {"Page", "Page", "coil.data.Page", "::coil::data::Page", {"T"}, 1, NULL, false, page_members, false, NULL, false},
    {"CrudRepository", "CrudRepository", "coil.data.CrudRepository", "::coil::data::CrudRepository", {"T", "ID"}, 2,
     NULL, true, crud_members, false, NULL, true},
    {"JpaRepository", "JpaRepository", "coil.data.JpaRepository", "::coil::data::JpaRepository", {"T", "ID"}, 2,
     "CrudRepository<T, ID>", true, jpa_members, false, NULL, true},
    {"ResultSet", "ResultSet", "coil.data.ResultSet", "::coil::data::ResultSet", {0}, 0, NULL, false, result_set_members,
     false, NULL, false},
    {"RowMapper", "RowMapper", "coil.data.RowMapper", "::coil::data::RowMapper", {"T"}, 1, NULL, true, row_mapper_members,
     false, NULL, true},
    {"JdbcTemplate", "JdbcTemplate", "coil.data.JdbcTemplate", "::coil::data::JdbcTemplate", {0}, 0, NULL, false,
     jdbc_members, false, NULL, false},
};

/* coil.json (runtime/include/coil/json/mapper.hpp). */
#define OBJECT_MEMBERS(T) "String toString()", "Int hashCode()", "Boolean equals(" T ")"
#define NODE_MEMBERS                                                                                          \
    "JsonNode get(String)", "JsonNode get(Int)", "JsonNode path(String)", "JsonNode path(Int)",                 \
    "Boolean has(String)", "Boolean has(Int)", "Int size()", "Boolean isEmpty()", "Boolean isMissingNode()",     \
    "Boolean isNull()", "Boolean isObject()", "Boolean isArray()", "Boolean isTextual()", "Boolean isNumber()",  \
    "Boolean isBoolean()", "String asText()", "String asText(String)", "Int asInt()", "Int asInt(Int)",          \
    "Double asDouble()", "Double asDouble(Double)", "Boolean asBoolean()", "Boolean asBoolean(Boolean)",         \
    "List<String> fieldNames()", "List<JsonNode> elements()", "String toPrettyString()", OBJECT_MEMBERS("JsonNode")
static const char *const json_node_members[] = {NODE_MEMBERS, NULL};
static const char *const object_node_members[] = {
    NODE_MEMBERS, "void put(String, String)", "void put(String, Int)", "void put(String, Double)",
    "void put(String, Boolean)", "void putNull(String)", "void set(String, JsonNode)", "void remove(String)", NULL,
};
static const char *const array_node_members[] = {
    NODE_MEMBERS, "void add(String)", "void add(Int)", "void add(Double)", "void add(Boolean)", "void add(JsonNode)",
    "void addNull()", "void remove(Int)", NULL,
};
static const char *const object_mapper_members[] = {
    "ObjectMapper()", "String writeValueAsString(Object)", "ObjectWriter writerWithDefaultPrettyPrinter()",
    "<T> T readValue(String, Class<T>)", "<T> T readValue(String, TypeReference<T>)", "JsonNode readTree(String)",
    "JsonNode valueToTree(Object)", "<T> T treeToValue(JsonNode, Class<T>)", "ObjectNode createObjectNode()",
    "ArrayNode createArrayNode()", OBJECT_MEMBERS("ObjectMapper"), NULL,
};
static const char *const object_writer_members[] = {
    "String writeValueAsString(Object)", OBJECT_MEMBERS("ObjectWriter"), NULL,
};
static const char *const type_reference_members[] = {NULL};
static const LibDef json_defs[] = {
    {"TypeReference", "TypeReference", "coil.json.TypeReference", "::coil::json::TypeReference", {"T"}, 1, NULL, true,
     type_reference_members, false, NULL, true},
    {"JsonNode", "JsonNode", "coil.json.JsonNode", "::coil::json::JsonNode", {0}, 0, NULL, false, json_node_members,
     false, NULL, false},
    {"ObjectNode", "ObjectNode", "coil.json.ObjectNode", "::coil::json::ObjectNode", {0}, 0, "JsonNode", false,
     object_node_members, false, NULL, false},
    {"ArrayNode", "ArrayNode", "coil.json.ArrayNode", "::coil::json::ArrayNode", {0}, 0, "JsonNode", false,
     array_node_members, false, NULL, false},
    {"ObjectWriter", "ObjectWriter", "coil.json.ObjectWriter", "::coil::json::ObjectWriter", {0}, 0, NULL, false,
     object_writer_members, false, NULL, false},
    {"ObjectMapper", "ObjectMapper", "coil.json.ObjectMapper", "::coil::json::ObjectMapper", {0}, 0, NULL, false,
     object_mapper_members, false, NULL, false},
};

/* coil.security (runtime/include/coil/security/security.hpp). */
static const char *const digest_members[] = {
    "static String md5Hex(String)", "static String sha1Hex(String)", "static String sha224Hex(String)",
    "static String sha256Hex(String)", "static String sha384Hex(String)", "static String sha512Hex(String)",
    "static String sha3_224Hex(String)", "static String sha3_256Hex(String)", "static String sha3_384Hex(String)",
    "static String sha3_512Hex(String)", "static Boolean isEqual(String, String)", NULL,
};
static const char *const hmac_members[] = {
    "static String hmacMd5Hex(String, String)", "static String hmacSha1Hex(String, String)",
    "static String hmacSha256Hex(String, String)", "static String hmacSha384Hex(String, String)",
    "static String hmacSha512Hex(String, String)", "static String hmacSha256Base64(String, String)",
    "static String hmacSha512Base64(String, String)", NULL,
};
static const char *const base64_members[] = {
    "static String encode(String)", "static String decode(String)", "static String encodeUrlSafe(String)",
    "static String decodeUrlSafe(String)", NULL,
};
static const char *const hex_members[] = {"static String encode(String)", "static String decode(String)", NULL};
static const char *const secure_random_members[] = {
    "static Int nextInt()", "static Int nextInt(Int)", "static String nextHex(Int)", "static String nextToken(Int)", NULL,
};
static const char *const password_encoder_members[] = {
    "abstract String encode(String)", "abstract Boolean matches(String, String)", "Boolean upgradeEncoding(String)",
    NULL,
};
#define ENCODER_MEMBERS(C)                                                                                        \
    "String encode(String)", "Boolean matches(String, String)", "Boolean upgradeEncoding(String)",              \
        "String toString()", "Int hashCode()", "Boolean equals(" C ")"
static const char *const bcrypt_members[] = {
    "BCryptPasswordEncoder()", "BCryptPasswordEncoder(Int)", ENCODER_MEMBERS("BCryptPasswordEncoder"), NULL,
};
static const char *const pbkdf2_members[] = {
    "Pbkdf2PasswordEncoder()", "Pbkdf2PasswordEncoder(String)", "Pbkdf2PasswordEncoder(String, Int, Int)",
    "static Pbkdf2PasswordEncoder defaultsForSpringSecurity_v5_5()",
    "static Pbkdf2PasswordEncoder defaultsForSpringSecurity_v5_8()", ENCODER_MEMBERS("Pbkdf2PasswordEncoder"), NULL,
};
static const char *const scrypt_members[] = {
    "SCryptPasswordEncoder(Int, Int, Int, Int, Int)", "static SCryptPasswordEncoder defaultsForSpringSecurity_v4_1()",
    "static SCryptPasswordEncoder defaultsForSpringSecurity_v5_8()", ENCODER_MEMBERS("SCryptPasswordEncoder"), NULL,
};
static const char *const argon2_members[] = {
    "Argon2PasswordEncoder(Int, Int, Int, Int, Int)", "static Argon2PasswordEncoder defaultsForSpringSecurity_v5_2()",
    "static Argon2PasswordEncoder defaultsForSpringSecurity_v5_8()", ENCODER_MEMBERS("Argon2PasswordEncoder"), NULL,
};
static const char *const noop_encoder_members[] = {
    "static NoOpPasswordEncoder getInstance()", ENCODER_MEMBERS("NoOpPasswordEncoder"), NULL,
};
static const char *const delegating_encoder_members[] = {
    "DelegatingPasswordEncoder(String, Map<String, PasswordEncoder>)",
    "void setDefaultPasswordEncoderForMatches(PasswordEncoder)", ENCODER_MEMBERS("DelegatingPasswordEncoder"), NULL,
};
static const char *const encoder_factories_members[] = {"static PasswordEncoder createDelegatingPasswordEncoder()", NULL};
static const char *const text_encryptor_members[] = {
    "abstract String encrypt(String)", "abstract String decrypt(String)", NULL,
};
static const char *const encryptors_members[] = {
    "static TextEncryptor delux(String, String)", "static TextEncryptor text(String, String)",
    "static TextEncryptor noOpText()", NULL,
};
static const char *const string_key_generator_members[] = {"abstract String generateKey()", NULL};
static const char *const key_generators_members[] = {"static StringKeyGenerator string()", NULL};

static const LibDef security_defs[] = {
    {"DigestUtils", "DigestUtils", "coil.security.DigestUtils", "::coil::security::DigestUtils", {0}, 0, NULL, false,
     digest_members, true, NULL, false},
    {"HmacUtils", "HmacUtils", "coil.security.HmacUtils", "::coil::security::HmacUtils", {0}, 0, NULL, false,
     hmac_members, true, NULL, false},
    {"Base64", "Base64", "coil.security.Base64", "::coil::security::Base64", {0}, 0, NULL, false, base64_members, true,
     NULL, false},
    {"Hex", "Hex", "coil.security.Hex", "::coil::security::Hex", {0}, 0, NULL, false, hex_members, true, NULL, false},
    {"SecureRandom", "SecureRandom", "coil.security.SecureRandom", "::coil::security::SecureRandom", {0}, 0, NULL,
     false, secure_random_members, true, NULL, false},
    {"PasswordEncoder", "PasswordEncoder", "coil.security.PasswordEncoder", "::coil::security::PasswordEncoder", {0},
     0, NULL, true, password_encoder_members, false, NULL, true},
    {"BCryptPasswordEncoder", "BCryptPasswordEncoder", "coil.security.BCryptPasswordEncoder",
     "::coil::security::BCryptPasswordEncoder", {0}, 0, "PasswordEncoder", false, bcrypt_members, false, NULL, false},
    {"Pbkdf2PasswordEncoder", "Pbkdf2PasswordEncoder", "coil.security.Pbkdf2PasswordEncoder",
     "::coil::security::Pbkdf2PasswordEncoder", {0}, 0, "PasswordEncoder", false, pbkdf2_members, false, NULL, false},
    {"SCryptPasswordEncoder", "SCryptPasswordEncoder", "coil.security.SCryptPasswordEncoder",
     "::coil::security::SCryptPasswordEncoder", {0}, 0, "PasswordEncoder", false, scrypt_members, false, NULL, false},
    {"Argon2PasswordEncoder", "Argon2PasswordEncoder", "coil.security.Argon2PasswordEncoder",
     "::coil::security::Argon2PasswordEncoder", {0}, 0, "PasswordEncoder", false, argon2_members, false, NULL, false},
    {"NoOpPasswordEncoder", "NoOpPasswordEncoder", "coil.security.NoOpPasswordEncoder",
     "::coil::security::NoOpPasswordEncoder", {0}, 0, "PasswordEncoder", false, noop_encoder_members, false, NULL,
     false},
    {"DelegatingPasswordEncoder", "DelegatingPasswordEncoder", "coil.security.DelegatingPasswordEncoder",
     "::coil::security::DelegatingPasswordEncoder", {0}, 0, "PasswordEncoder", false, delegating_encoder_members,
     false, NULL, false},
    {"PasswordEncoderFactories", "PasswordEncoderFactories", "coil.security.PasswordEncoderFactories",
     "::coil::security::PasswordEncoderFactories", {0}, 0, NULL, false, encoder_factories_members, true, NULL, false},
    {"TextEncryptor", "TextEncryptor", "coil.security.TextEncryptor", "::coil::security::TextEncryptor", {0}, 0, NULL,
     true, text_encryptor_members, false, NULL, true},
    {"Encryptors", "Encryptors", "coil.security.Encryptors", "::coil::security::Encryptors", {0}, 0, NULL, false,
     encryptors_members, true, NULL, false},
    {"StringKeyGenerator", "StringKeyGenerator", "coil.security.StringKeyGenerator",
     "::coil::security::StringKeyGenerator", {0}, 0, NULL, true, string_key_generator_members, false, NULL, true},
    {"KeyGenerators", "KeyGenerators", "coil.security.KeyGenerators", "::coil::security::KeyGenerators", {0}, 0, NULL,
     false, key_generators_members, true, NULL, false},
};

/* Key pairs, signatures and key encapsulation (runtime/include/coil/security/keys.hpp). */
static const char *const named_parameter_spec_members[] = {
    "String getName()", "String toString()", "Int hashCode()", "Boolean equals(NamedParameterSpec)", NULL,
};
static const char *const public_key_members[] = {
    "String getAlgorithm()", "NamedParameterSpec getParams()", "String getFormat()", "String getEncoded()",
    "String toString()", "Int hashCode()", "Boolean equals(PublicKey)", NULL,
};
static const char *const private_key_members[] = {
    "String getAlgorithm()", "NamedParameterSpec getParams()", "String getFormat()", "String getEncoded()",
    "String toString()", "Int hashCode()", "Boolean equals(PrivateKey)", NULL,
};
static const char *const secret_key_members[] = {
    "String getAlgorithm()", "String getFormat()", "String getEncoded()", "String toString()", "Int hashCode()",
    "Boolean equals(SecretKey)", NULL,
};
static const char *const key_pair_members[] = {
    "KeyPair(PublicKey, PrivateKey)", "PublicKey getPublic()", "PrivateKey getPrivate()", "String toString()",
    "Int hashCode()", "Boolean equals(KeyPair)", NULL,
};
static const char *const key_pair_generator_members[] = {
    "static KeyPairGenerator getInstance(String)", "String getAlgorithm()", "void initialize(NamedParameterSpec)",
    "void initialize(ECGenParameterSpec)", "void initialize(Int)",
    "KeyPair generateKeyPair()", "String toString()", "Int hashCode()", "Boolean equals(KeyPairGenerator)", NULL,
};
static const char *const x509encoded_key_spec_members[] = {
    "X509EncodedKeySpec(String)", "String getEncoded()", "String getFormat()", "String toString()",
    "Int hashCode()", "Boolean equals(X509EncodedKeySpec)", NULL,
};
static const char *const pkcs8encoded_key_spec_members[] = {
    "PKCS8EncodedKeySpec(String)", "String getEncoded()", "String getFormat()", "String toString()",
    "Int hashCode()", "Boolean equals(PKCS8EncodedKeySpec)", NULL,
};
static const char *const key_factory_members[] = {
    "static KeyFactory getInstance(String)", "String getAlgorithm()",
    "PublicKey generatePublic(X509EncodedKeySpec)", "PrivateKey generatePrivate(PKCS8EncodedKeySpec)",
    "String toString()", "Int hashCode()", "Boolean equals(KeyFactory)", NULL,
};
static const char *const signature_members[] = {
    "static Signature getInstance(String)", "String getAlgorithm()", "void initSign(PrivateKey)",
    "void initVerify(PublicKey)", "void update(String)", "String sign()", "Boolean verify(String)",
    "String toString()", "Int hashCode()", "Boolean equals(Signature)", NULL,
};
static const char *const kem_members[] = {
    "static KEM getInstance(String)", "String getAlgorithm()", "KEM.Encapsulator newEncapsulator(PublicKey)",
    "KEM.Decapsulator newDecapsulator(PrivateKey)", "String toString()", "Int hashCode()", "Boolean equals(KEM)",
    NULL,
};
static const char *const kem_encapsulator_members[] = {
    "KEM.Encapsulated encapsulate()", "String toString()", "Int hashCode()", "Boolean equals(KEM.Encapsulator)",
    NULL,
};
static const char *const kem_encapsulated_members[] = {
    "SecretKey key()", "String encapsulation()", "String toString()", "Int hashCode()",
    "Boolean equals(KEM.Encapsulated)", NULL,
};
static const char *const kem_decapsulator_members[] = {
    "SecretKey decapsulate(String)", "String toString()", "Int hashCode()", "Boolean equals(KEM.Decapsulator)",
    NULL,
};
static const char *const ec_parameter_spec_members[] = {
    "ECGenParameterSpec(String)", "String getName()",
    "String toString()", "Int hashCode()", "Boolean equals(ECGenParameterSpec)", NULL,
};
static const char *const parameter_spec_fields[] = {
    "NamedParameterSpec ML_DSA_44", "NamedParameterSpec ML_DSA_65", "NamedParameterSpec ML_DSA_87",
    "NamedParameterSpec ML_KEM_512", "NamedParameterSpec ML_KEM_768", "NamedParameterSpec ML_KEM_1024", NULL,
};
#define KEY_CLASS(display, name, cpp, members, fields)                                                       \
    {display, name, "coil.security." display, "::coil::security::" cpp, {0}, 0, NULL, false, members, false, \
     fields, false}
static const LibDef key_defs[] = {
    KEY_CLASS("ECGenParameterSpec", "ECGenParameterSpec", "ECGenParameterSpec", ec_parameter_spec_members, NULL),
    KEY_CLASS("NamedParameterSpec", "NamedParameterSpec", "NamedParameterSpec", named_parameter_spec_members, parameter_spec_fields),
    KEY_CLASS("PublicKey", "PublicKey", "PublicKey", public_key_members, NULL),
    KEY_CLASS("PrivateKey", "PrivateKey", "PrivateKey", private_key_members, NULL),
    KEY_CLASS("SecretKey", "SecretKey", "SecretKey", secret_key_members, NULL),
    KEY_CLASS("KeyPair", "KeyPair", "KeyPair", key_pair_members, NULL),
    KEY_CLASS("KeyPairGenerator", "KeyPairGenerator", "KeyPairGenerator", key_pair_generator_members, NULL),
    KEY_CLASS("X509EncodedKeySpec", "X509EncodedKeySpec", "X509EncodedKeySpec", x509encoded_key_spec_members, NULL),
    KEY_CLASS("PKCS8EncodedKeySpec", "PKCS8EncodedKeySpec", "PKCS8EncodedKeySpec", pkcs8encoded_key_spec_members, NULL),
    KEY_CLASS("KeyFactory", "KeyFactory", "KeyFactory", key_factory_members, NULL),
    KEY_CLASS("Signature", "Signature", "Signature", signature_members, NULL),
    KEY_CLASS("KEM", "KEM", "KEM", kem_members, NULL),
    KEY_CLASS("KEM.Encapsulator", "Encapsulator", "KEMEncapsulator", kem_encapsulator_members, NULL),
    KEY_CLASS("KEM.Encapsulated", "Encapsulated", "KEMEncapsulated", kem_encapsulated_members, NULL),
    KEY_CLASS("KEM.Decapsulator", "Decapsulator", "KEMDecapsulator", kem_decapsulator_members, NULL),
};

/* coil.security.jwt (runtime/include/coil/security/jwt.hpp). */
static const char *const mac_algorithm_members[] = {
    "String getName()", "String toString()", "Int hashCode()", "Boolean equals(MacAlgorithm)", NULL,
};
static const char *const mac_algorithm_fields[] = {"MacAlgorithm HS256", "MacAlgorithm HS384", "MacAlgorithm HS512", NULL};
static const char *const signature_algorithm_members[] = {
    "String getName()", "static SignatureAlgorithm from(String)",
    "String toString()", "Int hashCode()", "Boolean equals(SignatureAlgorithm)", NULL,
};
static const char *const signature_algorithm_fields[] = {
    "SignatureAlgorithm RS256", "SignatureAlgorithm RS384", "SignatureAlgorithm RS512",
    "SignatureAlgorithm PS256", "SignatureAlgorithm PS384", "SignatureAlgorithm PS512",
    "SignatureAlgorithm ES256", "SignatureAlgorithm ES384", "SignatureAlgorithm ES512",
    "SignatureAlgorithm ML_DSA_44", "SignatureAlgorithm ML_DSA_65", "SignatureAlgorithm ML_DSA_87", NULL,
};
static const char *const jws_header_members[] = {
    "static JwsHeader.Builder with(MacAlgorithm)", "static JwsHeader.Builder with(SignatureAlgorithm)",
    "static JwsHeader.Builder from(JwsHeader)",
    "MacAlgorithm getAlgorithm()", "String getKeyId()", "String getType()", "String getContentType()",
    "Map<String, Object> getHeaders()", "Object getHeader(String)",
    "String toString()", "Int hashCode()", "Boolean equals(JwsHeader)", NULL,
};
static const char *const jws_header_builder_members[] = {
    "JwsHeader.Builder algorithm(MacAlgorithm)", "JwsHeader.Builder algorithm(SignatureAlgorithm)",
    "JwsHeader.Builder keyId(String)", "JwsHeader.Builder type(String)",
    "JwsHeader.Builder contentType(String)", "JwsHeader.Builder header(String, Object)", "JwsHeader build()",
    "String toString()", "Int hashCode()", "Boolean equals(JwsHeader.Builder)", NULL,
};
#define CLAIM_MEMBERS                                                                                           \
    "Map<String, Object> getClaims()", "String getIssuer()", "String getSubject()", "List<String> getAudience()", \
        "Instant getExpiresAt()", "Instant getNotBefore()", "Instant getIssuedAt()", "String getId()",           \
        "Object getClaim(String)", "Boolean hasClaim(String)", "String getClaimAsString(String)",                 \
        "Boolean getClaimAsBoolean(String)", "Instant getClaimAsInstant(String)",                                 \
        "List<String> getClaimAsStringList(String)", "Map<String, Object> getClaimAsMap(String)"
static const char *const jwt_claims_members[] = {
    "static JwtClaimsSet.Builder builder()", "static JwtClaimsSet.Builder from(JwtClaimsSet)", CLAIM_MEMBERS,
    "String toString()", "Int hashCode()", "Boolean equals(JwtClaimsSet)", NULL,
};
static const char *const jwt_claims_builder_members[] = {
    "JwtClaimsSet.Builder issuer(String)", "JwtClaimsSet.Builder subject(String)",
    "JwtClaimsSet.Builder audience(List<String>)", "JwtClaimsSet.Builder expiresAt(Instant)",
    "JwtClaimsSet.Builder notBefore(Instant)", "JwtClaimsSet.Builder issuedAt(Instant)",
    "JwtClaimsSet.Builder id(String)", "JwtClaimsSet.Builder claim(String, Object)",
    "JwtClaimsSet.Builder claims(Map<Object, Object>)", "JwtClaimsSet build()",
    "String toString()", "Int hashCode()", "Boolean equals(JwtClaimsSet.Builder)", NULL,
};
static const char *const jwt_parameters_members[] = {
    "static JwtEncoderParameters from(JwtClaimsSet)", "static JwtEncoderParameters from(JwsHeader, JwtClaimsSet)",
    "JwsHeader getJwsHeader()", "JwtClaimsSet getClaims()",
    "String toString()", "Int hashCode()", "Boolean equals(JwtEncoderParameters)", NULL,
};
static const char *const jwt_members[] = {
    "String getTokenValue()", "Map<String, Object> getHeaders()", CLAIM_MEMBERS,
    "String toString()", "Int hashCode()", "Boolean equals(Jwt)", NULL,
};
static const char *const jwt_encoder_members[] = {"abstract Jwt encode(JwtEncoderParameters)", NULL};
static const char *const jwt_decoder_members[] = {"abstract Jwt decode(String)", NULL};
static const char *const nimbus_encoder_members[] = {
    "static NimbusJwtEncoder.SecretKeyJwtEncoderBuilder withSecretKey(String)",
    "static NimbusJwtEncoder.KeyPairJwtEncoderBuilder withKeyPair(PublicKey, PrivateKey)",
    "NimbusJwtEncoder(JWKSource)", "Jwt encode(JwtEncoderParameters)",
    "String toString()", "Int hashCode()", "Boolean equals(NimbusJwtEncoder)", NULL,
};
static const char *const secret_encoder_builder_members[] = {
    "NimbusJwtEncoder.SecretKeyJwtEncoderBuilder algorithm(MacAlgorithm)", "NimbusJwtEncoder build()",
    "String toString()", "Int hashCode()", "Boolean equals(NimbusJwtEncoder.SecretKeyJwtEncoderBuilder)", NULL,
};
static const char *const key_encoder_builder_members[] = {
    "NimbusJwtEncoder.KeyPairJwtEncoderBuilder algorithm(SignatureAlgorithm)", "NimbusJwtEncoder build()",
    "String toString()", "Int hashCode()", "Boolean equals(NimbusJwtEncoder.KeyPairJwtEncoderBuilder)", NULL,
};
static const char *const key_decoder_builder_members[] = {
    "NimbusJwtDecoder.PublicKeyJwtDecoderBuilder signatureAlgorithm(SignatureAlgorithm)", "NimbusJwtDecoder build()",
    "String toString()", "Int hashCode()", "Boolean equals(NimbusJwtDecoder.PublicKeyJwtDecoderBuilder)", NULL,
};
static const char *const nimbus_decoder_members[] = {
    "static NimbusJwtDecoder.SecretKeyJwtDecoderBuilder withSecretKey(String)",
    "static NimbusJwtDecoder.PublicKeyJwtDecoderBuilder withPublicKey(PublicKey)", "Jwt decode(String)",
    "static NimbusJwtDecoder.JwkSourceJwtDecoderBuilder withJwkSource(JWKSource)",
    "static NimbusJwtDecoder.JwkSourceJwtDecoderBuilder withJwkSetUri(String)",
    "static NimbusJwtDecoder.JwkSourceJwtDecoderBuilder withIssuerLocation(String)",
    "void setJwtValidator(OAuth2TokenValidator<Jwt>)",
    "String toString()", "Int hashCode()", "Boolean equals(NimbusJwtDecoder)", NULL,
};
static const char *const secret_decoder_builder_members[] = {
    "NimbusJwtDecoder.SecretKeyJwtDecoderBuilder macAlgorithm(MacAlgorithm)", "NimbusJwtDecoder build()",
    "String toString()", "Int hashCode()", "Boolean equals(NimbusJwtDecoder.SecretKeyJwtDecoderBuilder)", NULL,
};

static const char *const source_decoder_builder_members[] = {
    "NimbusJwtDecoder.JwkSourceJwtDecoderBuilder jwsAlgorithm(SignatureAlgorithm)", "NimbusJwtDecoder build()",
    "String toString()", "Int hashCode()", "Boolean equals(NimbusJwtDecoder.JwkSourceJwtDecoderBuilder)", NULL,
};
/* Validators and JSON Web Keys (runtime/include/coil/security/jwk.hpp). */
#define JWT_VALIDATE(C)                                                                                    \
    "OAuth2TokenValidatorResult validate(Jwt)", "String toString()", "Int hashCode()", "Boolean equals(" C ")", NULL
static const char *const timestamp_validator_members[] = {
    "JwtTimestampValidator()", "JwtTimestampValidator(Duration)", JWT_VALIDATE("JwtTimestampValidator"),
};
static const char *const issuer_validator_members[] = {"JwtIssuerValidator(String)", JWT_VALIDATE("JwtIssuerValidator")};
static const char *const audience_validator_members[] = {
    "JwtAudienceValidator(String)", JWT_VALIDATE("JwtAudienceValidator"),
};
static const char *const claim_validator_members[] = {
    "JwtClaimValidator(String, Predicate<T>)", JWT_VALIDATE("JwtClaimValidator<T>"),
};
static const char *const jwt_validators_members[] = {
    "static OAuth2TokenValidator<Jwt> createDefault()", "static OAuth2TokenValidator<Jwt> createDefaultWithIssuer(String)",
    "static OAuth2TokenValidator<Jwt> createDefaultWithValidators(OAuth2TokenValidator<Jwt>...)", NULL,
};
#define JWK_MEMBERS                                                                                        \
    "String getKeyID()", "String getKeyUse()", "SignatureAlgorithm getAlgorithm()", "String getKeyType()",  \
        "Boolean isPrivate()", "PublicKey toPublicKey()", "PrivateKey toPrivateKey()", "JWK toPublicJWK()", \
        "Map<String, Object> toJSONObject()", "String toJSONString()"
static const char *const jwk_members[] = {"static JWK parse(String)", JWK_MEMBERS, NULL};
#define JWK_KEY(C) {JWK_MEMBERS, "String toString()", "Int hashCode()", "Boolean equals(" C ")", NULL}
#define JWK_BUILDER(C)                                                                                     \
    {"Builder(PublicKey)", C ".Builder privateKey(PrivateKey)", C ".Builder keyID(String)",                \
     C ".Builder algorithm(SignatureAlgorithm)", C ".Builder keyUse(String)", C " build()",               \
     "String toString()", "Int hashCode()", "Boolean equals(" C ".Builder)", NULL}
static const char *const rsa_key_members[] = JWK_KEY("RSAKey");
static const char *const ec_key_members[] = JWK_KEY("ECKey");
static const char *const akp_key_members[] = JWK_KEY("AKPKey");
static const char *const rsa_key_builder_members[] = JWK_BUILDER("RSAKey");
static const char *const ec_key_builder_members[] = JWK_BUILDER("ECKey");
static const char *const akp_key_builder_members[] = JWK_BUILDER("AKPKey");
static const char *const jwk_set_members[] = {
    "JWKSet(JWK...)", "static JWKSet parse(String)", "List<JWK> getKeys()", "JWK getKeyByKeyId(String)",
    "JWKSet toPublicJWKSet()", "Map<String, Object> toJSONObject()", "Map<String, Object> toJSONObject(Boolean)",
    "String toString()", "Int hashCode()", "Boolean equals(JWKSet)", NULL,
};
static const char *const no_jwk_members[] = {NULL};
static const char *const jwt_decoders_members[] = {"static JwtDecoder fromIssuerLocation(String)", NULL};
static const char *const immutable_jwk_set_members[] = {
    "ImmutableJWKSet(JWKSet)", "JWKSet getJWKSet()", "String toString()", "Int hashCode()",
    "Boolean equals(ImmutableJWKSet)", NULL,
};

/* coil.security.oauth2: what JWTs, resource servers and logins share. */
static const char *const oauth2_error_members[] = {
    "OAuth2Error(String)", "OAuth2Error(String, String, String)", "String getErrorCode()", "String getDescription()",
    "String getUri()", "String toString()", "Int hashCode()", "Boolean equals(OAuth2Error)", NULL,
};
static const char *const validator_result_members[] = {
    "static OAuth2TokenValidatorResult success()", "static OAuth2TokenValidatorResult failure(OAuth2Error...)",
    "Boolean hasErrors()", "List<OAuth2Error> getErrors()", "String toString()", "Int hashCode()",
    "Boolean equals(OAuth2TokenValidatorResult)", NULL,
};
static const char *const token_validator_members[] = {"abstract OAuth2TokenValidatorResult validate(T)", NULL};
static const char *const delegating_validator_members[] = {
    "DelegatingOAuth2TokenValidator(OAuth2TokenValidator<T>...)", "OAuth2TokenValidatorResult validate(T)",
    "String toString()", "Int hashCode()", "Boolean equals(DelegatingOAuth2TokenValidator<T>)", NULL,
};
#define OAUTH2_CLASS(display, name, cpp, super, members, fields, iface)                                     \
    {display, name, "coil.security.oauth2." display, "::coil::security::oauth2::" cpp, {0}, 0, super, iface, members, \
     false, fields, iface}
static const LibDef oauth2_defs[] = {
    OAUTH2_CLASS("OAuth2Error", "OAuth2Error", "OAuth2Error", NULL, oauth2_error_members, NULL, false),
    OAUTH2_CLASS("OAuth2TokenValidatorResult", "OAuth2TokenValidatorResult", "OAuth2TokenValidatorResult", NULL,
                 validator_result_members, NULL, false),
    {"OAuth2TokenValidator", "OAuth2TokenValidator", "coil.security.oauth2.OAuth2TokenValidator",
     "::coil::security::oauth2::OAuth2TokenValidator", {"T"}, 1, NULL, true, token_validator_members, false, NULL, true},
    {"DelegatingOAuth2TokenValidator", "DelegatingOAuth2TokenValidator",
     "coil.security.oauth2.DelegatingOAuth2TokenValidator", "::coil::security::oauth2::DelegatingOAuth2TokenValidator",
     {"T"}, 1, "OAuth2TokenValidator<T>", false, delegating_validator_members, false, NULL, false},
};

#define JWT_CLASS(display, name, cpp, super, members, fields, iface)                                             \
    {display, name, "coil.security.jwt." display, "::coil::security::jwt::" cpp, {0}, 0, super, iface, members, \
     false, fields, iface}
static const LibDef jwt_defs[] = {
    JWT_CLASS("MacAlgorithm", "MacAlgorithm", "MacAlgorithm", NULL, mac_algorithm_members, mac_algorithm_fields, false),
    JWT_CLASS("SignatureAlgorithm", "SignatureAlgorithm", "SignatureAlgorithm", NULL, signature_algorithm_members,
              signature_algorithm_fields, false),
    JWT_CLASS("NimbusJwtEncoder.KeyPairJwtEncoderBuilder", "KeyPairJwtEncoderBuilder", "KeyPairJwtEncoderBuilder", NULL,
              key_encoder_builder_members, NULL, false),
    JWT_CLASS("NimbusJwtDecoder.PublicKeyJwtDecoderBuilder", "PublicKeyJwtDecoderBuilder", "PublicKeyJwtDecoderBuilder",
              NULL, key_decoder_builder_members, NULL, false),
    JWT_CLASS("JwsHeader", "JwsHeader", "JwsHeader", NULL, jws_header_members, NULL, false),
    JWT_CLASS("JwsHeader.Builder", "Builder", "JwsHeaderBuilder", NULL, jws_header_builder_members, NULL, false),
    JWT_CLASS("JwtClaimsSet", "JwtClaimsSet", "JwtClaimsSet", NULL, jwt_claims_members, NULL, false),
    JWT_CLASS("JwtClaimsSet.Builder", "Builder", "JwtClaimsSetBuilder", NULL, jwt_claims_builder_members, NULL, false),
    JWT_CLASS("JwtEncoderParameters", "JwtEncoderParameters", "JwtEncoderParameters", NULL, jwt_parameters_members,
              NULL, false),
    JWT_CLASS("Jwt", "Jwt", "Jwt", NULL, jwt_members, NULL, false),
    JWT_CLASS("JwtEncoder", "JwtEncoder", "JwtEncoder", NULL, jwt_encoder_members, NULL, true),
    JWT_CLASS("JwtDecoder", "JwtDecoder", "JwtDecoder", NULL, jwt_decoder_members, NULL, true),
    JWT_CLASS("NimbusJwtEncoder", "NimbusJwtEncoder", "NimbusJwtEncoder", "JwtEncoder", nimbus_encoder_members, NULL,
              false),
    JWT_CLASS("NimbusJwtEncoder.SecretKeyJwtEncoderBuilder", "SecretKeyJwtEncoderBuilder", "SecretKeyJwtEncoderBuilder",
              NULL, secret_encoder_builder_members, NULL, false),
    JWT_CLASS("NimbusJwtDecoder", "NimbusJwtDecoder", "NimbusJwtDecoder", "JwtDecoder", nimbus_decoder_members, NULL,
              false),
    JWT_CLASS("NimbusJwtDecoder.SecretKeyJwtDecoderBuilder", "SecretKeyJwtDecoderBuilder", "SecretKeyJwtDecoderBuilder",
              NULL, secret_decoder_builder_members, NULL, false),
    JWT_CLASS("NimbusJwtDecoder.JwkSourceJwtDecoderBuilder", "JwkSourceJwtDecoderBuilder", "JwkSourceJwtDecoderBuilder",
              NULL, source_decoder_builder_members, NULL, false),
    JWT_CLASS("JwtTimestampValidator", "JwtTimestampValidator", "JwtTimestampValidator", "OAuth2TokenValidator<Jwt>",
              timestamp_validator_members, NULL, false),
    JWT_CLASS("JwtIssuerValidator", "JwtIssuerValidator", "JwtIssuerValidator", "OAuth2TokenValidator<Jwt>",
              issuer_validator_members, NULL, false),
    JWT_CLASS("JwtAudienceValidator", "JwtAudienceValidator", "JwtAudienceValidator", "OAuth2TokenValidator<Jwt>",
              audience_validator_members, NULL, false),
    {"JwtClaimValidator", "JwtClaimValidator", "coil.security.jwt.JwtClaimValidator",
     "::coil::security::jwt::JwtClaimValidator", {"T"}, 1, "OAuth2TokenValidator<Jwt>", false, claim_validator_members,
     false, NULL, false},
    {"JwtValidators", "JwtValidators", "coil.security.jwt.JwtValidators", "::coil::security::jwt::JwtValidators", {0}, 0,
     NULL, false, jwt_validators_members, true, NULL, false},
    {"JwtDecoders", "JwtDecoders", "coil.security.jwt.JwtDecoders", "::coil::security::jwt::JwtDecoders", {0}, 0, NULL,
     false, jwt_decoders_members, true, NULL, false},
    JWT_CLASS("JWK", "JWK", "JWK", NULL, jwk_members, NULL, true),
    JWT_CLASS("RSAKey", "RSAKey", "RSAKey", "JWK", rsa_key_members, NULL, false),
    JWT_CLASS("ECKey", "ECKey", "ECKey", "JWK", ec_key_members, NULL, false),
    JWT_CLASS("AKPKey", "AKPKey", "AKPKey", "JWK", akp_key_members, NULL, false),
    JWT_CLASS("RSAKey.Builder", "Builder", "RSAKeyBuilder", NULL, rsa_key_builder_members, NULL, false),
    JWT_CLASS("ECKey.Builder", "Builder", "ECKeyBuilder", NULL, ec_key_builder_members, NULL, false),
    JWT_CLASS("AKPKey.Builder", "Builder", "AKPKeyBuilder", NULL, akp_key_builder_members, NULL, false),
    JWT_CLASS("JWKSet", "JWKSet", "JWKSet", NULL, jwk_set_members, NULL, false),
    JWT_CLASS("JWKSource", "JWKSource", "JWKSource", NULL, no_jwk_members, NULL, true),
    JWT_CLASS("ImmutableJWKSet", "ImmutableJWKSet", "ImmutableJWKSet", "JWKSource", immutable_jwk_set_members, NULL,
              false),
};

static const LibDef util_defs[] = {
    {"Optional", "Optional", "coil.util.Optional", "::coil::util::Optional", {"T"}, 1, NULL, false, optional_members,
     false, NULL, false},
    {"Iterable", "Iterable", "coil.util.Iterable", "::coil::util::Iterable", {"T"}, 1, NULL, true, iterable_members, false, NULL, false},
    {"Collection", "Collection", "coil.util.Collection", "::coil::util::Collection", {"T"}, 1, "Iterable<T>", true,
     collection_members, false, NULL, false},
    {"List", "List", "coil.util.List", "::coil::util::List", {"T"}, 1, "Collection<T>", false, list_members, false, NULL, false},
    {"Set", "Set", "coil.util.Set", "::coil::util::Set", {"T"}, 1, "Collection<T>", false, set_members, false, NULL, false},
    {"Map", "Map", "coil.util.Map", "::coil::util::Map", {"K", "V"}, 2, NULL, false, map_members, false, NULL, false},
    {"Map.Entry", "Entry", "coil.util.Map.Entry", "::coil::util::MapEntry", {"K", "V"}, 2, NULL, true,
     entry_members, false, NULL, false},
    {"Math", "Math", "coil.util.Math", "::coil::util::Math", {0}, 0, NULL, false, math_members, true, math_fields, false},
    {"Objects", "Objects", "coil.util.Objects", "::coil::util::Objects", {"T"}, 1, NULL, false, objects_members,
     true, NULL, false},
    {"Random", "Random", "coil.util.Random", "::coil::util::Random", {0}, 0, NULL, false, random_members, false, NULL, false},
    {"UUID", "UUID", "coil.util.UUID", "::coil::util::UUID", {0}, 0, NULL, false, uuid_members, false, NULL, false},
    {"Date", "Date", "coil.util.Date", "::coil::util::Date", {0}, 0, NULL, false, date_members, false, NULL, false},
    {"DateTime", "DateTime", "coil.util.DateTime", "::coil::util::DateTime", {0}, 0, NULL, false, datetime_members,
     false, NULL, false},
    {"Instant", "Instant", "coil.util.Instant", "::coil::util::Instant", {0}, 0, NULL, false, instant_members, false,
     instant_fields, false},
    {"Duration", "Duration", "coil.util.Duration", "::coil::util::Duration", {0}, 0, NULL, false, duration_members,
     false, duration_fields, false},
};

/* T[]: Array<T> in library signatures; code names it only as T[]
 * (runtime/include/coil/lang/array.hpp). Its `length` is added by hand. */
static const char *const array_members[] = {
    "Array<T> clone()", "String toString()", "Int hashCode()", "Boolean equals(Object)", NULL,
};
static const char *const autocloseable_members[] = {"abstract void close()", NULL};
static const char *const arrays_members[] = {
    "static String toString(Array<T>)", "static String deepToString(Array<T>)", "static void sort(Array<T>)",
    "static void sort(Array<T>, Comparator<T>)", "static void fill(Array<T>, T)", "static List<T> asList(Array<T>)",
    "static Array<T> copyOf(Array<T>, Int)", "static Array<T> copyOfRange(Array<T>, Int, Int)",
    "static Boolean equals(Array<T>, Array<T>)", "static Int hashCode(Array<T>)", NULL,
};

static const LibDef lang_defs[] = {
    {"Object", "Object", "coil.lang.Object", "::coil::Any", {0}, 0, NULL, false, object_members, false, NULL, false},
    {"Class", "Class", "coil.lang.Class", "::coil::lang::Class", {"T"}, 1, NULL, false, class_members, false, NULL, false},
    {"Array", "T[]", "coil.lang.Array", "::coil::lang::Array", {"T"}, 1, NULL, false, array_members, false, NULL, false},
    {"AutoCloseable", "AutoCloseable", "coil.lang.AutoCloseable", "::coil::lang::AutoCloseable", {0}, 0, NULL, true,
     autocloseable_members, false, NULL, true},
    {"Arrays", "Arrays", "coil.util.Arrays", "::coil::util::Arrays", {"T"}, 1, NULL, false, arrays_members, true, NULL,
     false},
};

/* coil.util.concurrent (runtime/include/coil/util/concurrent.hpp and
 * coil/boot/scheduling.hpp). */
static const char *const completable_future_members[] = {
    "static CompletableFuture<T> completedFuture(T)", "T get()", "T get(Duration)", "T join()", "Boolean isDone()",
    "Boolean isCompletedExceptionally()", "void thenAccept(Consumer<T>)", "String toString()", "Int hashCode()",
    "Boolean equals(CompletableFuture<T>)", NULL,
};
static const char *const scheduled_future_members[] = {
    "Boolean cancel(Boolean)", "Boolean isDone()", "Boolean isCancelled()", "String toString()", "Int hashCode()",
    "Boolean equals(ScheduledFuture)", NULL,
};
static const LibDef concurrent_defs[] = {
    {"CompletableFuture", "CompletableFuture", "coil.util.concurrent.CompletableFuture",
     "::coil::util::concurrent::CompletableFuture", {"T"}, 1, NULL, false, completable_future_members, false, NULL,
     false},
    {"ScheduledFuture", "ScheduledFuture", "coil.util.concurrent.ScheduledFuture",
     "::coil::util::concurrent::ScheduledFuture", {0}, 0, NULL, false, scheduled_future_members, false, NULL, false},
};

/* TaskScheduler and CronTrigger (runtime/include/coil/boot/tasks.hpp). */
static const char *const task_scheduler_members[] = {
    "ScheduledFuture schedule(Runnable, Instant)", "ScheduledFuture schedule(Runnable, CronTrigger)",
    "ScheduledFuture scheduleAtFixedRate(Runnable, Duration)",
    "ScheduledFuture scheduleAtFixedRate(Runnable, Instant, Duration)",
    "ScheduledFuture scheduleWithFixedDelay(Runnable, Duration)",
    "ScheduledFuture scheduleWithFixedDelay(Runnable, Instant, Duration)",
    "String toString()", "Int hashCode()", "Boolean equals(TaskScheduler)", NULL,
};
static const char *const cron_trigger_members[] = {
    "CronTrigger(String)", "String toString()", "Int hashCode()", "Boolean equals(CronTrigger)", NULL,
};
static const LibDef task_defs[] = {
    {"TaskScheduler", "TaskScheduler", "coil.boot.TaskScheduler", "::coil::boot::TaskScheduler", {0}, 0, NULL, false,
     task_scheduler_members, false, NULL, false},
    {"CronTrigger", "CronTrigger", "coil.boot.CronTrigger", "::coil::boot::CronTrigger", {0}, 0, NULL, false,
     cron_trigger_members, false, NULL, false},
};

/* coil.web.RestClient (runtime/include/coil/web/client.hpp). */
#define CLIENT "RestClient"
#define SPEC_MEMBERS(T)                                                                                      \
    T " uri(String, Object...)", T " header(String, String...)", T " accept(String)",                        \
    "RestClient.ResponseSpec retrieve()", "String toString()", "Int hashCode()", "Boolean equals(" T ")"
static const char *const rest_client_members[] = {
    "static RestClient create()", "static RestClient create(String)", "static RestClient.Builder builder()",
    "RestClient.RequestHeadersSpec get()", "RestClient.RequestHeadersSpec head()",
    "RestClient.RequestHeadersSpec delete()", "RestClient.RequestBodySpec post()", "RestClient.RequestBodySpec put()",
    "RestClient.RequestBodySpec patch()", "RestClient.RequestBodySpec method(HttpMethod)", "String toString()",
    "Int hashCode()", "Boolean equals(RestClient)", NULL,
};
static const char *const rest_builder_members[] = {
    "RestClient.Builder baseUrl(String)", "RestClient.Builder defaultHeader(String, String...)",
    "RestClient.Builder connectTimeout(Duration)", "RestClient.Builder readTimeout(Duration)",
    "RestClient.Builder maxResponseSize(Int)", "RestClient build()", "String toString()", "Int hashCode()",
    "Boolean equals(RestClient.Builder)", NULL,
};
static const char *const headers_spec_members[] = {SPEC_MEMBERS("RestClient.RequestHeadersSpec"), NULL};
static const char *const body_spec_members[] = {
    SPEC_MEMBERS("RestClient.RequestBodySpec"), "RestClient.RequestBodySpec contentType(String)",
    "RestClient.RequestBodySpec body(Object)", NULL,
};
static const char *const response_spec_members[] = {
    "RestClient.ResponseSpec onStatus(Predicate<Int>, Consumer<ResponseEntity<String>>)", "<T> T body(Class<T>)",
    "<T> T body(TypeReference<T>)", "<T> ResponseEntity<T> toEntity(Class<T>)",
    "<T> ResponseEntity<T> toEntity(TypeReference<T>)", "ResponseEntity<Object> toBodilessEntity()",
    "String toString()", "Int hashCode()", "Boolean equals(RestClient.ResponseSpec)", NULL,
};
#define CLIENT_CLASS(display, name, cpp, members)                                              \
    {display, name, "coil.web." display, "::coil::web::" cpp, {0}, 0, NULL, false, members, false, \
     NULL, false}
static const LibDef client_defs[] = {
    CLIENT_CLASS(CLIENT, CLIENT, "RestClient", rest_client_members),
    CLIENT_CLASS(CLIENT ".Builder", "Builder", "RestClientBuilder", rest_builder_members),
    CLIENT_CLASS(CLIENT ".RequestHeadersSpec", "RequestHeadersSpec", "RequestHeadersSpec", headers_spec_members),
    CLIENT_CLASS(CLIENT ".RequestBodySpec", "RequestBodySpec", "RequestBodySpec", body_spec_members),
    CLIENT_CLASS(CLIENT ".ResponseSpec", "ResponseSpec", "ResponseSpec", response_spec_members),
};
#undef CLIENT_CLASS
#undef SPEC_MEMBERS
#undef CLIENT

/* coil.relay (runtime/include/coil/relay/relay.hpp), after OkHttp's. Their
 * display names tell Request and Response apart from coil.http's. */
#define RELAY_MEMBERS(T) "String toString()", "Int hashCode()", "Boolean equals(" T ")"
static const char *const relay_client_members[] = {
    "RelayClient()", "Call newCall(relay.Request)", "RelayClient.Builder newBuilder()", RELAY_MEMBERS("RelayClient"), NULL,
};
static const char *const relay_client_builder_members[] = {
    "Builder()", "RelayClient.Builder connectTimeout(Duration)", "RelayClient.Builder readTimeout(Duration)",
    "RelayClient.Builder followRedirects(Boolean)", "RelayClient.Builder maxResponseSize(Int)",
    "RelayClient.Builder addInterceptor(Interceptor)", "RelayClient build()", RELAY_MEMBERS("RelayClient.Builder"), NULL,
};
static const char *const relay_request_members[] = {
    "String url()", "String method()", "String header(String)", "List<String> headers(String)",
    "relay.RequestBody body()", "relay.Request.Builder newBuilder()", RELAY_MEMBERS("relay.Request"), NULL,
};
#define RELAY_RB "relay.Request.Builder"
static const char *const relay_request_builder_members[] = {
    "Builder()", RELAY_RB " url(String)", RELAY_RB " header(String, String)", RELAY_RB " addHeader(String, String)",
    RELAY_RB " removeHeader(String)", RELAY_RB " get()", RELAY_RB " head()", RELAY_RB " delete()",
    RELAY_RB " post(relay.RequestBody)", RELAY_RB " put(relay.RequestBody)", RELAY_RB " patch(relay.RequestBody)",
    RELAY_RB " method(String, relay.RequestBody)", "relay.Request build()", RELAY_MEMBERS(RELAY_RB), NULL,
};
static const char *const relay_request_body_members[] = {
    "static relay.RequestBody create(String, String)", "String contentType()", "Int contentLength()",
    RELAY_MEMBERS("relay.RequestBody"), NULL,
};
static const char *const relay_form_members[] = {NULL};
static const char *const relay_form_builder_members[] = {
    "Builder()", "FormBody.Builder add(String, String)", "relay.RequestBody build()", RELAY_MEMBERS("FormBody.Builder"), NULL,
};
static const char *const relay_response_members[] = {
    "Int code()", "String message()", "Boolean isSuccessful()", "String header(String)", "List<String> headers(String)",
    "ResponseBody body()", "relay.Request request()", "void close()", RELAY_MEMBERS("relay.Response"), NULL,
};
static const char *const relay_response_body_members[] = {
    "String string()", "String contentType()", "Int contentLength()", "void close()", RELAY_MEMBERS("ResponseBody"), NULL,
};
static const char *const relay_call_members[] = {
    "relay.Response execute() throws IOException", "relay.Request request()", RELAY_MEMBERS("Call"), NULL,
};
static const char *const relay_interceptor_members[] = {
    "abstract relay.Response intercept(Interceptor.Chain) throws IOException", NULL,
};
static const char *const relay_chain_members[] = {
    "relay.Request request()", "relay.Response proceed(relay.Request) throws IOException",
    RELAY_MEMBERS("Interceptor.Chain"), NULL,
};
#define RELAY_CLASS(display, name, path, members, is_interface)                                        \
    {display, name, "coil.relay." path, "::coil::relay::" name, {0}, 0, NULL, is_interface, members, \
     false, NULL, is_interface}
#define RELAY_CLOSEABLE(display, name, members)                                                     \
    {display, name, "coil.relay." name, "::coil::relay::" name, {0}, 0, "AutoCloseable", false, members, false, \
     NULL, false}
#define RELAY_NESTED(outer, name, members)                                                                  \
    {outer "." name, name, "coil.relay." outer "." name, "::coil::relay::" outer "::" name, {0}, 0, NULL, \
     false, members, false, NULL, false}
static const LibDef relay_defs[] = {
    RELAY_CLASS("RelayClient", "RelayClient", "RelayClient", relay_client_members, false),
    RELAY_NESTED("RelayClient", "Builder", relay_client_builder_members),
    RELAY_CLASS("relay.Request", "Request", "Request", relay_request_members, false),
    {RELAY_RB, "Builder", "coil." RELAY_RB, "::coil::relay::Request::Builder", {0}, 0, NULL, false,
     relay_request_builder_members, false, NULL, false},
    RELAY_CLASS("relay.RequestBody", "RequestBody", "RequestBody", relay_request_body_members, false),
    RELAY_CLASS("FormBody", "FormBody", "FormBody", relay_form_members, false),
    RELAY_NESTED("FormBody", "Builder", relay_form_builder_members),
    RELAY_CLOSEABLE("relay.Response", "Response", relay_response_members),
    RELAY_CLOSEABLE("ResponseBody", "ResponseBody", relay_response_body_members),
    RELAY_CLASS("Call", "Call", "Call", relay_call_members, false),
    RELAY_CLASS("Interceptor", "Interceptor", "Interceptor", relay_interceptor_members, true),
    RELAY_NESTED("Interceptor", "Chain", relay_chain_members),
};
#undef RELAY_NESTED
#undef RELAY_CLOSEABLE
#undef RELAY_CLASS
#undef RELAY_RB
#undef RELAY_MEMBERS

/* coil.test (runtime/include/coil/test/): JUnit's assertions, Mockito, and
 * Spring's RestTestClient. */
#define TEST_CLASS(NAME, MEMBERS) \
    {NAME, NAME, "coil.test." NAME, "::coil::test::" NAME, {0}, 0, NULL, false, MEMBERS, false, NULL, false}
#define TEST_STATIC(NAME, MEMBERS) \
    {NAME, NAME, "coil.test." NAME, "::coil::test::" NAME, {0}, 0, NULL, true, MEMBERS, true, NULL, false}
static const char *const executable_members[] = {"abstract void execute() throws Throwable", NULL};
static const char *const assertions_members[] = {
    "static void assertEquals(Object, Object)", "static void assertEquals(Object, Object, String)",
    "static void assertEquals(Double, Double, Double)", "static void assertEquals(Double, Double, Double, String)",
    "static void assertNotEquals(Object, Object)", "static void assertNotEquals(Object, Object, String)",
    "static <T> void assertArrayEquals(Array<T>, Array<T>)",
    "static void assertTrue(Boolean)", "static void assertTrue(Boolean, String)",
    "static void assertFalse(Boolean)", "static void assertFalse(Boolean, String)",
    "static void assertNull(Object)", "static void assertNull(Object, String)",
    "static void assertNotNull(Object)", "static void assertNotNull(Object, String)",
    "static <T> T assertInstanceOf(Class<T>, Object)",
    "static <T> T assertThrows(Class<T>, Executable)", "static <T> T assertThrows(Class<T>, Executable, String)",
    "static void assertDoesNotThrow(Executable)", "static void assertDoesNotThrow(Executable, String)",
    "static void assertAll(Executable...)", "static void fail()", "static void fail(String)", NULL,
};
static const char *const answer_members[] = {"abstract Object answer(InvocationOnMock) throws Throwable", NULL};
static const char *const invocation_members[] = {
    "Object getArgument(Int)", "<T> T getArgument(Int, Class<T>)", "List<Object> getArguments()", "String getMethodName()", NULL,
};
static const char *const stubbing_members[] = {
    "OngoingStubbing<T> thenReturn(T)", "OngoingStubbing<T> thenReturn(T, T...)", "OngoingStubbing<T> thenThrow(Throwable)",
    "OngoingStubbing<T> thenAnswer(Answer)", NULL,
};
static const char *const stubber_members[] = {
    "<T> T when(T)", "Stubber doReturn(Object)", "Stubber doNothing()", "Stubber doThrow(Throwable)", "Stubber doAnswer(Answer)",
    NULL,
};
static const char *const verification_members[] = {NULL};
#define MATCHER_MEMBERS                                                                                              \
    "static null any()", "static <T> T any(Class<T>)", "static Int anyInt()", "static Double anyDouble()",           \
        "static Float anyFloat()", "static Boolean anyBoolean()", "static Char anyChar()", "static String anyString()", \
        "static null isNull()", "static null notNull()", "static <T> T eq(T)",                                       \
        "static <T> T argThat(Class<T>, Predicate<T>)", "static String startsWith(String)",                          \
        "static String endsWith(String)", "static String contains(String)"
static const char *const matchers_members[] = {MATCHER_MEMBERS, NULL};
static const char *const mockito_members[] = {
    "static <T> T mock(Class<T>)", "static <T> OngoingStubbing<T> when(T)", "static Stubber doReturn(Object)",
    "static Stubber doNothing()", "static Stubber doThrow(Throwable)", "static Stubber doAnswer(Answer)",
    "static <T> T verify(T)", "static <T> T verify(T, VerificationMode)", "static VerificationMode times(Int)",
    "static VerificationMode never()", "static VerificationMode atLeastOnce()", "static VerificationMode atLeast(Int)",
    "static VerificationMode atMost(Int)", "static <T> void verifyNoInteractions(T)",
    "static <T> void verifyNoMoreInteractions(T)", "static <T> void reset(T)", MATCHER_MEMBERS, NULL,
};
static const char *const captor_members[] = {
    "static ArgumentCaptor<T> forClass(Class<T>)", "T capture()", "T getValue()", "List<T> getAllValues()", NULL,
};
static const LibDef test_defs[] = {
    {"Executable", "Executable", "coil.test.Executable", "::coil::test::Executable", {0}, 0, NULL, true, executable_members,
     false, NULL, true},
    TEST_STATIC("Assertions", assertions_members),
    TEST_CLASS("InvocationOnMock", invocation_members),
    {"Answer", "Answer", "coil.test.Answer", "::coil::test::Answer", {0}, 0, NULL, true, answer_members, false, NULL, true},
    {"OngoingStubbing", "OngoingStubbing", "coil.test.OngoingStubbing", "::coil::test::OngoingStubbing", {"T"}, 1, NULL,
     false, stubbing_members, false, NULL, false},
    TEST_CLASS("Stubber", stubber_members),
    TEST_CLASS("VerificationMode", verification_members),
    TEST_STATIC("ArgumentMatchers", matchers_members),
    {"ArgumentCaptor", "ArgumentCaptor", "coil.test.ArgumentCaptor", "::coil::test::ArgumentCaptor", {"T"}, 1, NULL, false,
     captor_members, false, NULL, false},
    TEST_STATIC("Mockito", mockito_members),
};

#define TC "RestTestClient"
static const char *const test_client_members[] = {
    TC ".RequestSpec get()", TC ".RequestSpec head()", TC ".RequestSpec post()", TC ".RequestSpec put()",
    TC ".RequestSpec patch()", TC ".RequestSpec delete()", TC ".RequestSpec options()", NULL,
};
static const char *const test_request_members[] = {
    TC ".RequestSpec uri(String, Object...)", TC ".RequestSpec header(String, String...)", TC ".RequestSpec accept(String)",
    TC ".RequestSpec contentType(String)", TC ".RequestSpec cookie(String, String)", TC ".RequestSpec basicAuth(String, String)",
    TC ".RequestSpec body(Object)", TC ".ResponseSpec exchange()", NULL,
};
static const char *const test_response_members[] = {
    TC ".StatusAssertions expectStatus()", TC ".HeaderAssertions expectHeader()", TC ".BodyContentSpec expectBody()",
    "<T> " TC ".BodySpec<T> expectBody(Class<T>)", "<T> " TC ".BodySpec<List<T>> expectBodyList(Class<T>)", NULL,
};
static const char *const test_status_members[] = {
    TC ".ResponseSpec isEqualTo(Int)", TC ".ResponseSpec isOk()", TC ".ResponseSpec isCreated()", TC ".ResponseSpec isAccepted()",
    TC ".ResponseSpec isNoContent()", TC ".ResponseSpec isBadRequest()", TC ".ResponseSpec isUnauthorized()",
    TC ".ResponseSpec isForbidden()", TC ".ResponseSpec isNotFound()", TC ".ResponseSpec is2xxSuccessful()",
    TC ".ResponseSpec is3xxRedirection()", TC ".ResponseSpec is4xxClientError()", TC ".ResponseSpec is5xxServerError()", NULL,
};
static const char *const test_header_members[] = {
    TC ".ResponseSpec valueEquals(String, String)", TC ".ResponseSpec exists(String)", TC ".ResponseSpec doesNotExist(String)",
    TC ".ResponseSpec contentType(String)", NULL,
};
static const char *const test_body_members[] = {
    TC ".BodySpec<T> isEqualTo(T)", TC ".ExchangeResult<T> returnResult()", NULL,
};
static const char *const test_content_members[] = {
    TC ".ExchangeResult<String> isEmpty()", TC ".BodyContentSpec json(String)", TC ".BodyContentSpec json(String, Boolean)",
    TC ".JsonPathAssertions jsonPath(String)", TC ".ExchangeResult<String> returnResult()", NULL,
};
static const char *const test_json_members[] = {
    TC ".BodyContentSpec isEqualTo(Object)", TC ".BodyContentSpec exists()", TC ".BodyContentSpec doesNotExist()",
    TC ".BodyContentSpec isArray()", TC ".BodyContentSpec isEmpty()", TC ".BodyContentSpec isNotEmpty()",
    TC ".BodyContentSpec hasSize(Int)", NULL,
};
static const char *const test_result_members[] = {
    "Int getStatus()", "String getResponseHeader(String)", "T getResponseBody()", NULL,
};
#define TEST_PART(NAME, MEMBERS) \
    {TC "." NAME, NAME, "coil.test." TC "." NAME, "::coil::test::" NAME, {0}, 0, NULL, false, MEMBERS, false, NULL, false}
#define TEST_PART_OF(NAME, MEMBERS) \
    {TC "." NAME, NAME, "coil.test." TC "." NAME, "::coil::test::" NAME, {"T"}, 1, NULL, false, MEMBERS, false, NULL, false}
static const LibDef test_client_defs[] = {
    TEST_CLASS(TC, test_client_members),
    TEST_PART("RequestSpec", test_request_members),
    TEST_PART("ResponseSpec", test_response_members),
    TEST_PART("StatusAssertions", test_status_members),
    TEST_PART("HeaderAssertions", test_header_members),
    TEST_PART_OF("BodySpec", test_body_members),
    TEST_PART("BodyContentSpec", test_content_members),
    TEST_PART("JsonPathAssertions", test_json_members),
    TEST_PART_OF("ExchangeResult", test_result_members),
};
#undef TEST_PART
#undef TEST_PART_OF
#undef TEST_CLASS
#undef TEST_STATIC
#undef TC

/* coil.web.socket (runtime/include/coil/web/websocket.hpp). A "shared"
 * parameter takes the bean itself, not a copy. */
#define WS_OBJECT_MEMBERS(C) "String toString()", "Int hashCode()", "Boolean equals(" C ")"
static const char *const ws_handler_members[] = {
    "abstract void afterConnectionEstablished(WebSocketSession) throws Exception",
    "abstract void handleMessage(WebSocketSession, TextMessage) throws Exception",
    "abstract void handleTransportError(WebSocketSession, Exception) throws Exception",
    "abstract void afterConnectionClosed(WebSocketSession, CloseStatus) throws Exception", NULL,
};
static const char *const ws_text_handler_members[] = {
    "virtual void afterConnectionEstablished(WebSocketSession) throws Exception",
    "virtual void handleMessage(WebSocketSession, TextMessage) throws Exception",
    "protected virtual void handleTextMessage(WebSocketSession, TextMessage) throws Exception",
    "protected virtual void handlePongMessage(WebSocketSession, PongMessage) throws Exception",
    "virtual void handleTransportError(WebSocketSession, Exception) throws Exception",
    "virtual void afterConnectionClosed(WebSocketSession, CloseStatus) throws Exception", NULL,
};
#define WS_SESSION_MEMBERS                                                                                   \
    "String getId()", "String getUri()", "WebSocketAttributes getAttributes()", "Principal getPrincipal()",  \
    "String getRemoteAddress()", "String getAcceptedProtocol()", "Map<String, String> getHandshakeHeaders()", \
    "String getHandshakeHeader(String)", "Boolean isOpen()", "void sendMessage(TextMessage) throws IOException", \
    "void sendMessage(PingMessage) throws IOException", "void sendMessage(PongMessage) throws IOException",  \
    "void close() throws IOException", "void close(CloseStatus) throws IOException",                         \
    "void setTextMessageSizeLimit(Int)", "Int getTextMessageSizeLimit()", "String toString()", "Int hashCode()", \
    "Boolean equals(WebSocketSession)"
static const char *const ws_session_members[] = {WS_SESSION_MEMBERS, NULL};
#define WS_DECORATOR "ConcurrentWebSocketSessionDecorator"
static const char *const ws_decorator_members[] = {
    WS_DECORATOR "(WebSocketSession, Int, Int)",
    WS_DECORATOR "(WebSocketSession, Int, Int, ConcurrentWebSocketSessionDecorator.OverflowStrategy)",
    "Int getSendTimeLimit()", "Int getBufferSizeLimit()", "Int getBufferSize()", "Int getTimeSinceSendStarted()",
    WS_SESSION_MEMBERS, NULL, /* a library class doesn't inherit them by itself */
};
static const char *const ws_overflow_members[] = {
    "String name()", WS_OBJECT_MEMBERS("ConcurrentWebSocketSessionDecorator.OverflowStrategy"), NULL,
};
static const char *const ws_overflow_fields[] = {
    "ConcurrentWebSocketSessionDecorator.OverflowStrategy TERMINATE",
    "ConcurrentWebSocketSessionDecorator.OverflowStrategy DROP", NULL,
};
#define WS_MESSAGE_MEMBERS(C) "String getPayload()", "Int getPayloadLength()", WS_OBJECT_MEMBERS(C)
static const char *const ws_text_message_members[] = {"TextMessage(String)", WS_MESSAGE_MEMBERS("TextMessage"), NULL};
static const char *const ws_ping_members[] = {"PingMessage()", "PingMessage(String)", WS_MESSAGE_MEMBERS("PingMessage"), NULL};
static const char *const ws_pong_members[] = {"PongMessage()", "PongMessage(String)", WS_MESSAGE_MEMBERS("PongMessage"), NULL};
static const char *const close_status_members[] = {
    "CloseStatus(Int)", "CloseStatus(Int, String)", "Int getCode()", "String getReason()",
    "CloseStatus withReason(String)", "Boolean equalsCode(CloseStatus)", WS_OBJECT_MEMBERS("CloseStatus"), NULL,
};
static const char *const close_status_fields[] = {
    "CloseStatus NORMAL", "CloseStatus GOING_AWAY", "CloseStatus PROTOCOL_ERROR", "CloseStatus NOT_ACCEPTABLE",
    "CloseStatus NO_STATUS_CODE", "CloseStatus NO_CLOSE_FRAME", "CloseStatus BAD_DATA",
    "CloseStatus POLICY_VIOLATION", "CloseStatus TOO_BIG_TO_PROCESS", "CloseStatus REQUIRED_EXTENSION",
    "CloseStatus SERVER_ERROR", "CloseStatus SERVICE_RESTARTED", "CloseStatus SERVICE_OVERLOAD",
    "CloseStatus TLS_HANDSHAKE_FAILURE", "CloseStatus SESSION_NOT_RELIABLE", NULL,
};
static const char *const ws_attributes_members[] = {
    "Object get(String)", "Object getOrDefault(String, Object)", "Object put(String, Object)",
    "Object remove(String)", "Boolean containsKey(String)", "Int size()", "Boolean isEmpty()",
    "Set<String> keySet()", WS_OBJECT_MEMBERS("WebSocketAttributes"), NULL,
};
static const char *const ws_configurer_members[] = {
    "abstract void registerWebSocketHandlers(WebSocketHandlerRegistry)", NULL,
};
static const char *const ws_registry_members[] = {
    "WebSocketHandlerRegistration addHandler(shared WebSocketHandler, String, String...)",
    WS_OBJECT_MEMBERS("WebSocketHandlerRegistry"), NULL,
};
static const char *const ws_registration_members[] = {
    "WebSocketHandlerRegistration addHandler(shared WebSocketHandler, String, String...)",
    "WebSocketHandlerRegistration addInterceptors(shared HandshakeInterceptor)",
    "WebSocketHandlerRegistration addInterceptors(shared HandshakeInterceptor, shared HandshakeInterceptor)",
    "WebSocketHandlerRegistration addInterceptors(shared HandshakeInterceptor, shared HandshakeInterceptor, "
    "shared HandshakeInterceptor)",
    "WebSocketHandlerRegistration addInterceptors(shared HandshakeInterceptor, shared HandshakeInterceptor, "
    "shared HandshakeInterceptor, shared HandshakeInterceptor)",
    "WebSocketHandlerRegistration setAllowedOrigins(String, String...)",
    "WebSocketHandlerRegistration setAllowedOriginPatterns(String, String...)",
    WS_OBJECT_MEMBERS("WebSocketHandlerRegistration"), NULL,
};
static const char *const handshake_interceptor_members[] = {
    "abstract Boolean beforeHandshake(Request, Response, WebSocketHandler, WebSocketAttributes) throws Exception",
    "abstract void afterHandshake(Request, Response, WebSocketHandler, Exception) throws Exception", NULL,
};
static const char *const sub_protocol_members[] = {"abstract List<String> getSubProtocols()", NULL};
#undef WS_MESSAGE_MEMBERS
#undef WS_SESSION_MEMBERS
#undef WS_OBJECT_MEMBERS

#define WS_CLASS(name, super, abstract, members, fields, iface) \
    {name, name, "coil.web.socket." name, "::coil::web::socket::" name, {0}, 0, super, abstract, members, false, fields, iface}
static const LibDef socket_defs[] = {
    WS_CLASS("TextMessage", NULL, false, ws_text_message_members, NULL, false),
    WS_CLASS("PingMessage", NULL, false, ws_ping_members, NULL, false),
    WS_CLASS("PongMessage", NULL, false, ws_pong_members, NULL, false),
    WS_CLASS("CloseStatus", NULL, false, close_status_members, close_status_fields, false),
    WS_CLASS("WebSocketAttributes", NULL, false, ws_attributes_members, NULL, false),
    WS_CLASS("WebSocketSession", NULL, false, ws_session_members, NULL, false),
    {WS_DECORATOR ".OverflowStrategy", "OverflowStrategy", "coil.web.socket." WS_DECORATOR ".OverflowStrategy",
     "::coil::web::socket::OverflowStrategy", {0}, 0, NULL, false, ws_overflow_members, false, ws_overflow_fields, false},
    WS_CLASS(WS_DECORATOR, "WebSocketSession", false, ws_decorator_members, NULL, false),
    WS_CLASS("WebSocketHandler", NULL, true, ws_handler_members, NULL, true),
    WS_CLASS("TextWebSocketHandler", "WebSocketHandler", true, ws_text_handler_members, NULL, true),
    WS_CLASS("SubProtocolCapable", NULL, true, sub_protocol_members, NULL, true),
    WS_CLASS("HandshakeInterceptor", NULL, true, handshake_interceptor_members, NULL, true),
    WS_CLASS("WebSocketHandlerRegistry", NULL, false, ws_registry_members, NULL, false),
    WS_CLASS("WebSocketHandlerRegistration", NULL, false, ws_registration_members, NULL, false),
    WS_CLASS("WebSocketConfigurer", NULL, true, ws_configurer_members, NULL, true),
};
#undef WS_CLASS
#undef WS_DECORATOR

static const LibDef boot_defs[] = {
    {"CoilApplication", "CoilApplication", "coil.boot.CoilApplication", "::coil::boot::CoilApplication", {"T"}, 1,
     NULL, false, coil_application_members, true, NULL, false},
    {"ApplicationContext", "ApplicationContext", "coil.boot.ApplicationContext", "::coil::boot::ApplicationContext",
     {0}, 0, NULL, false, context_members, false, NULL, false},
    {"Environment", "Environment", "coil.boot.Environment", "::coil::boot::Environment", {0}, 0, NULL, false,
     environment_members, false, NULL, false},
};

/* coil.web and coil.http (runtime/include/coil/web/web.hpp). */
static const char *const request_members[] = {
    "String getMethod()", "String getRequestURI()", "String getQueryString()", "String getParameter(String)",
    "List<String> getParameterValues(String)", "List<String> getParameterNames()", "String getHeader(String)",
    "List<String> getHeaderNames()", "String getContentType()", "Int getContentLength()", "String getRemoteAddr()",
    "String getBody()", "String getServletPath()", "Object getAttribute(String)", "void setAttribute(String, Object)",
    "void removeAttribute(String)", "String toString()", "Int hashCode()", "Boolean equals(Request)", NULL,
};
static const char *const response_members[] = {
    "void setStatus(Int)", "Int getStatus()", "void setHeader(String, String)", "void addHeader(String, String)",
    "String getHeader(String)", "Boolean containsHeader(String)", "void setContentType(String)",
    "String getContentType()", "void setCharacterEncoding(String)", "void sendError(Int)",
    "void sendError(Int, String)", "void sendRedirect(String)", "PrintWriter getWriter()", "Boolean isCommitted()",
    "String toString()", "Int hashCode()", "Boolean equals(Response)", NULL,
};
static const char *const print_writer_members[] = {
    "void write(String)", "void print(String)", "void println(String)", "void println()", "void flush()",
    "void close()", "String toString()", "Int hashCode()", "Boolean equals(PrintWriter)", NULL,
};
static const char *const http_method_members[] = {
    "static HttpMethod valueOf(String)", "String name()", "Boolean matches(String)",
    "String toString()", "Int hashCode()", "Boolean equals(HttpMethod)", NULL,
};
static const char *const http_method_fields[] = {
    "HttpMethod GET", "HttpMethod HEAD", "HttpMethod POST", "HttpMethod PUT", "HttpMethod PATCH",
    "HttpMethod DELETE", "HttpMethod OPTIONS", "HttpMethod TRACE", NULL,
};
static const char *const filter_chain_members[] = {
    "void doFilter(Request, Response)", "String toString()", "Int hashCode()", "Boolean equals(FilterChain)", NULL,
};
static const char *const filter_members[] = {"abstract void doFilter(Request, Response, FilterChain)", NULL};
static const char *const once_filter_members[] = {
    "void doFilter(Request, Response, FilterChain)",
    "protected abstract void doFilterInternal(Request, Response, FilterChain)",
    "protected Boolean shouldNotFilter(Request)", NULL,
};
static const char *const response_entity_members[] = {
    "ResponseEntity(Int)", "ResponseEntity(T, Int)", "static ResponseEntity<T> pending()", /* for RestClient's exceptions */
    "static ResponseEntity<T> ok(T)", "static ResponseEntity<T> ok()", "static ResponseEntity<T> status(Int)",
    "static ResponseEntity<T> noContent()", "static ResponseEntity<T> notFound()",
    "static ResponseEntity<T> badRequest()", "static ResponseEntity<T> internalServerError()",
    "Int getStatusCode()", "T getBody()", "Boolean hasBody()", "Map<String, String> getHeaders()",
    "ResponseEntity<T> header(String, String)", "ResponseEntity<T> body(T)", "ResponseEntity<T> eTag(String)",
    "ResponseEntity<T> lastModified(Instant)",
    "String toString()", "Int hashCode()", "Boolean equals(ResponseEntity<T>)", NULL,
};
static const char *const no_members[] = {NULL};
static const char *const http_status_fields[] = {
    "Int CONTINUE", "Int OK", "Int CREATED", "Int ACCEPTED", "Int NO_CONTENT", "Int PARTIAL_CONTENT", "Int MOVED_PERMANENTLY", "Int FOUND",
    "Int SEE_OTHER", "Int NOT_MODIFIED", "Int TEMPORARY_REDIRECT", "Int PERMANENT_REDIRECT", "Int BAD_REQUEST",
    "Int UNAUTHORIZED", "Int FORBIDDEN", "Int NOT_FOUND", "Int METHOD_NOT_ALLOWED", "Int NOT_ACCEPTABLE",
    "Int CONFLICT", "Int GONE", "Int PAYLOAD_TOO_LARGE", "Int UNSUPPORTED_MEDIA_TYPE", "Int REQUESTED_RANGE_NOT_SATISFIABLE", "Int UNPROCESSABLE_ENTITY",
    "Int TOO_MANY_REQUESTS", "Int INTERNAL_SERVER_ERROR", "Int NOT_IMPLEMENTED", "Int BAD_GATEWAY",
    "Int SERVICE_UNAVAILABLE", "Int GATEWAY_TIMEOUT", NULL,
};
/* Constants with their values: annotation arguments fold them. */
static const char *const media_type_fields[] = {
    "String ALL_VALUE = */*",
    "String APPLICATION_JSON_VALUE = application/json",
    "String APPLICATION_XML_VALUE = application/xml",
    "String APPLICATION_FORM_URLENCODED_VALUE = application/x-www-form-urlencoded",
    "String APPLICATION_OCTET_STREAM_VALUE = application/octet-stream",
    "String TEXT_PLAIN_VALUE = text/plain",
    "String TEXT_HTML_VALUE = text/html",
    "String TEXT_XML_VALUE = text/xml",
    NULL,
};

/* CORS (runtime/include/coil/web/cors.hpp). */
#define WEB_OBJECT_MEMBERS(C) "String toString()", "Int hashCode()", "Boolean equals(" C ")"
static const char *const cors_configuration_members[] = {
    "CorsConfiguration()", "CorsConfiguration(CorsConfiguration)",
    "void setAllowedOrigins(List<String>)", "List<String> getAllowedOrigins()", "void addAllowedOrigin(String)",
    "CorsConfiguration setAllowedOriginPatterns(List<String>)", "List<String> getAllowedOriginPatterns()",
    "void addAllowedOriginPattern(String)", "void setAllowedMethods(List<String>)", "List<String> getAllowedMethods()",
    "void addAllowedMethod(String)", "void addAllowedMethod(HttpMethod)", "void setAllowedHeaders(List<String>)",
    "List<String> getAllowedHeaders()", "void addAllowedHeader(String)", "void setExposedHeaders(List<String>)",
    "List<String> getExposedHeaders()", "void addExposedHeader(String)", "void setAllowCredentials(Boolean)",
    "Boolean getAllowCredentials()", "void setMaxAge(Int)", "Int getMaxAge()",
    "CorsConfiguration applyPermitDefaultValues()", "CorsConfiguration combine(CorsConfiguration)",
    "String checkOrigin(String)", "void validateAllowCredentials()", WEB_OBJECT_MEMBERS("CorsConfiguration"), NULL,
};
static const char *const cors_source_members[] = {"abstract CorsConfiguration getCorsConfiguration(Request)", NULL};
static const char *const url_cors_source_members[] = {
    "UrlBasedCorsConfigurationSource()", "void registerCorsConfiguration(String, CorsConfiguration)",
    "void setCorsConfigurations(Map<String, CorsConfiguration>)", "Map<String, CorsConfiguration> getCorsConfigurations()",
    "CorsConfiguration getCorsConfiguration(Request)", WEB_OBJECT_MEMBERS("UrlBasedCorsConfigurationSource"), NULL,
};
static const char *const cors_registry_members[] = {
    "CorsRegistration addMapping(String)", WEB_OBJECT_MEMBERS("CorsRegistry"), NULL,
};
static const char *const cors_registration_members[] = {
    "CorsRegistration allowedOrigins(String...)", "CorsRegistration allowedOriginPatterns(String...)",
    "CorsRegistration allowedMethods(String...)", "CorsRegistration allowedHeaders(String...)",
    "CorsRegistration exposedHeaders(String...)", "CorsRegistration allowCredentials(Boolean)",
    "CorsRegistration maxAge(Int)", "CorsRegistration combine(CorsConfiguration)",
    WEB_OBJECT_MEMBERS("CorsRegistration"), NULL,
};
static const char *const resource_handler_registry_members[] = {
    "ResourceHandlerRegistration addResourceHandler(String...)", WEB_OBJECT_MEMBERS("ResourceHandlerRegistry"), NULL,
};
static const char *const resource_handler_registration_members[] = {
    "ResourceHandlerRegistration addResourceLocations(String...)", "ResourceHandlerRegistration setCachePeriod(Int)",
    WEB_OBJECT_MEMBERS("ResourceHandlerRegistration"), NULL,
};
static const char *const web_mvc_configurer_members[] = {
    "virtual void addCorsMappings(CorsRegistry)", "virtual void addResourceHandlers(ResourceHandlerRegistry)", NULL,
};
#undef WEB_OBJECT_MEMBERS

static const LibDef web_defs[] = {
    {"Request", "Request", "coil.http.Request", "::coil::http::Request", {0}, 0, NULL, false, request_members, false,
     NULL, false},
    {"ResponseEntity", "ResponseEntity", "coil.http.ResponseEntity", "::coil::http::ResponseEntity", {"T"}, 1, NULL,
     false, response_entity_members, false, NULL, false},
    {"HttpStatus", "HttpStatus", "coil.http.HttpStatus", "::coil::http::HttpStatus", {0}, 0, NULL, false, no_members,
     true, http_status_fields, false},
    {"MediaType", "MediaType", "coil.web.MediaType", "::coil::web::MediaType", {0}, 0, NULL, false, no_members, true,
     media_type_fields, false},
    {"Response", "Response", "coil.http.Response", "::coil::http::Response", {0}, 0, NULL, false, response_members,
     false, NULL, false},
    {"PrintWriter", "PrintWriter", "coil.http.PrintWriter", "::coil::http::PrintWriter", {0}, 0, NULL, false,
     print_writer_members, false, NULL, false},
    {"HttpMethod", "HttpMethod", "coil.http.HttpMethod", "::coil::http::HttpMethod", {0}, 0, NULL, false,
     http_method_members, false, http_method_fields, false},
    {"FilterChain", "FilterChain", "coil.http.FilterChain", "::coil::http::FilterChain", {0}, 0, NULL, false,
     filter_chain_members, false, NULL, false},
    {"Filter", "Filter", "coil.http.Filter", "::coil::http::Filter", {0}, 0, NULL, true, filter_members, false, NULL,
     true},
    {"OncePerRequestFilter", "OncePerRequestFilter", "coil.web.OncePerRequestFilter", "::coil::web::OncePerRequestFilter",
     {0}, 0, "Filter", true, once_filter_members, false, NULL, true},
    {"CorsConfiguration", "CorsConfiguration", "coil.web.CorsConfiguration", "::coil::web::CorsConfiguration", {0}, 0,
     NULL, false, cors_configuration_members, false, NULL, false},
    {"CorsConfigurationSource", "CorsConfigurationSource", "coil.web.CorsConfigurationSource",
     "::coil::web::CorsConfigurationSource", {0}, 0, NULL, true, cors_source_members, false, NULL, true},
    {"UrlBasedCorsConfigurationSource", "UrlBasedCorsConfigurationSource", "coil.web.UrlBasedCorsConfigurationSource",
     "::coil::web::UrlBasedCorsConfigurationSource", {0}, 0, "CorsConfigurationSource", false, url_cors_source_members,
     false, NULL, false},
    {"CorsRegistry", "CorsRegistry", "coil.web.CorsRegistry", "::coil::web::CorsRegistry", {0}, 0, NULL, false,
     cors_registry_members, false, NULL, false},
    {"CorsRegistration", "CorsRegistration", "coil.web.CorsRegistration", "::coil::web::CorsRegistration", {0}, 0, NULL,
     false, cors_registration_members, false, NULL, false},
    {"ResourceHandlerRegistry", "ResourceHandlerRegistry", "coil.web.ResourceHandlerRegistry",
     "::coil::web::ResourceHandlerRegistry", {0}, 0, NULL, false, resource_handler_registry_members, false, NULL, false},
    {"ResourceHandlerRegistration", "ResourceHandlerRegistration", "coil.web.ResourceHandlerRegistration",
     "::coil::web::ResourceHandlerRegistration", {0}, 0, NULL, false, resource_handler_registration_members, false, NULL,
     false},
    {"WebMvcConfigurer", "WebMvcConfigurer", "coil.web.WebMvcConfigurer", "::coil::web::WebMvcConfigurer", {0}, 0, NULL,
     true, web_mvc_configurer_members, false, NULL, true},
};

/* coil.io (runtime/include/coil/io/io.hpp) and coil.web.StreamingResponseBody.
 * Streams and readers are handles, which only_reads need not list. */
#define IO_OBJECT_MEMBERS(C) "String toString()", "Int hashCode()", "Boolean equals(" C ")"
static const char *const input_stream_members[] = {
    "Int read() throws IOException", "Int transferTo(OutputStream) throws IOException",
    "void close() throws IOException", IO_OBJECT_MEMBERS("InputStream"), NULL,
};
static const char *const output_stream_members[] = {
    "void write(Int) throws IOException", "void write(String) throws IOException", "void flush() throws IOException",
    "void close() throws IOException", IO_OBJECT_MEMBERS("OutputStream"), NULL,
};
static const char *const buffered_reader_members[] = {
    "BufferedReader(InputStream)", "String readLine() throws IOException", "String readAllAsString() throws IOException",
    "void close() throws IOException", IO_OBJECT_MEMBERS("BufferedReader"), NULL,
};
static const char *const path_members[] = {
    "static Path of(String, String...)", "Path resolve(String)", "Path resolve(Path)", "Path getParent()",
    "Path getFileName()", "Path toAbsolutePath()", "Path normalize()", "Boolean startsWith(Path)",
    "Int compareTo(Path)", IO_OBJECT_MEMBERS("Path"), NULL,
};
static const char *const files_members[] = {
    "static Boolean exists(Path)", "static Boolean isDirectory(Path)", "static Boolean isRegularFile(Path)",
    "static Int size(Path) throws IOException", "static Instant getLastModifiedTime(Path) throws IOException",
    "static String readString(Path) throws IOException", "static List<String> readAllLines(Path) throws IOException",
    "static Path writeString(Path, String) throws IOException",
    "static InputStream newInputStream(Path) throws IOException",
    "static OutputStream newOutputStream(Path) throws IOException",
    "static Path createDirectory(Path) throws IOException", "static Path createDirectories(Path) throws IOException",
    "static void delete(Path) throws IOException", "static Boolean deleteIfExists(Path) throws IOException",
    "static Path move(Path, Path) throws IOException", "static Path copy(Path, Path) throws IOException",
    "static Int copy(InputStream, Path) throws IOException", "static List<Path> list(Path) throws IOException",
    "static List<Path> walk(Path) throws IOException", NULL,
};
static const char *const resource_members[] = {
    "abstract Boolean exists()", "abstract Int contentLength() throws IOException",
    "abstract Instant lastModified() throws IOException", "abstract String getFilename()",
    "abstract InputStream getInputStream() throws IOException", NULL,
};
static const char *const file_system_resource_members[] = {
    "FileSystemResource(String)", "FileSystemResource(Path)", "Boolean exists()",
    "Int contentLength() throws IOException", "Instant lastModified() throws IOException", "String getFilename()",
    "InputStream getInputStream() throws IOException", IO_OBJECT_MEMBERS("FileSystemResource"), NULL,
};
static const char *const streaming_response_body_members[] = {
    "abstract void writeTo(OutputStream) throws IOException", NULL,
};
static const char *const multipart_file_members[] = {
    "String getName()", "String getOriginalFilename()", "String getContentType()", "Boolean isEmpty()",
    "Int getSize()", "InputStream getInputStream() throws IOException", "void transferTo(Path) throws IOException",
    IO_OBJECT_MEMBERS("MultipartFile"), NULL,
};
#undef IO_OBJECT_MEMBERS

#define IO_CLASS(name, super, abstract, members, static_only, iface) \
    {name, name, "coil.io." name, "::coil::io::" name, {0}, 0, super, abstract, members, static_only, NULL, iface}
static const LibDef io_defs[] = {
    IO_CLASS("InputStream", "AutoCloseable", false, input_stream_members, false, false),
    IO_CLASS("OutputStream", "AutoCloseable", false, output_stream_members, false, false),
    IO_CLASS("BufferedReader", "AutoCloseable", false, buffered_reader_members, false, false),
    IO_CLASS("Path", NULL, false, path_members, false, false),
    IO_CLASS("Files", NULL, false, files_members, true, false),
    IO_CLASS("Resource", NULL, true, resource_members, false, true),
    IO_CLASS("FileSystemResource", "Resource", false, file_system_resource_members, false, false),
    {"StreamingResponseBody", "StreamingResponseBody", "coil.web.StreamingResponseBody",
     "::coil::web::StreamingResponseBody", {0}, 0, NULL, true, streaming_response_body_members, false, NULL, true},
    {"MultipartFile", "MultipartFile", "coil.web.MultipartFile", "::coil::web::MultipartFile", {0}, 0, NULL, false,
     multipart_file_members, false, NULL, false},
};
#undef IO_CLASS

/* coil.lang.ProcessBuilder and Process (runtime/include/coil/lang/process.hpp), and
 * coil.util.concurrent (runtime/include/coil/util/semaphore.hpp). */
#define HANDLE_MEMBERS(C) "String toString()", "Int hashCode()", "Boolean equals(" C ")"
static const char *const process_builder_members[] = {
    "ProcessBuilder(String...)", "ProcessBuilder command(String...)", "List<String> command()",
    "ProcessBuilder directory(Path)", "Path directory()", "ProcessBuilder putEnvironment(String, String)",
    "ProcessBuilder removeEnvironment(String)", "ProcessBuilder clearEnvironment()",
    "ProcessBuilder redirectErrorStream(Boolean)", "Boolean redirectErrorStream()",
    "ProcessBuilder redirectOutput(ProcessBuilder.Redirect)", "ProcessBuilder redirectError(ProcessBuilder.Redirect)",
    "Process start() throws IOException", HANDLE_MEMBERS("ProcessBuilder"), NULL,
};
static const char *const redirect_members[] = {HANDLE_MEMBERS("ProcessBuilder.Redirect"), NULL};
static const char *const redirect_fields[] = {"ProcessBuilder.Redirect PIPE", "ProcessBuilder.Redirect INHERIT",
                                              "ProcessBuilder.Redirect DISCARD", NULL};
static const char *const process_members[] = {
    "InputStream getInputStream()", "InputStream getErrorStream()", "OutputStream getOutputStream()",
    "BufferedReader inputReader()", "BufferedReader errorReader()", "Int waitFor() throws InterruptedException",
    "Boolean waitFor(Duration) throws InterruptedException", "Int exitValue()", "Boolean isAlive()", "Int pid()",
    "void destroy()", "Process destroyForcibly()", "void close()", HANDLE_MEMBERS("Process"), NULL,
};
static const char *const semaphore_members[] = {
    "Semaphore(Int)", "Semaphore(Int, Boolean)", "void acquire() throws InterruptedException",
    "void acquire(Int) throws InterruptedException", "Boolean tryAcquire()", "Boolean tryAcquire(Int)",
    "Boolean tryAcquire(Duration) throws InterruptedException", "void release()", "void release(Int)",
    "Permit acquirePermit() throws InterruptedException", "Permit tryAcquirePermit()",
    "Permit tryAcquirePermit(Duration) throws InterruptedException", "Int availablePermits()", "Int getQueueLength()",
    "Boolean hasQueuedThreads()", "Boolean isFair()", HANDLE_MEMBERS("Semaphore"), NULL,
};
static const char *const permit_members[] = {"void close()", HANDLE_MEMBERS("Permit"), NULL};
#undef HANDLE_MEMBERS

static const LibDef concurrency_defs[] = {
    {"ProcessBuilder", "ProcessBuilder", "coil.lang.ProcessBuilder", "::coil::lang::ProcessBuilder", {0}, 0, NULL,
     false, process_builder_members, false, NULL, false},
    {"ProcessBuilder.Redirect", "Redirect", "coil.lang.ProcessBuilder.Redirect", "::coil::lang::ProcessRedirect", {0},
     0, NULL, false, redirect_members, false, redirect_fields, false},
    {"Process", "Process", "coil.lang.Process", "::coil::lang::Process", {0}, 0, "AutoCloseable", false,
     process_members, false, NULL, false},
    {"Semaphore", "Semaphore", "coil.util.concurrent.Semaphore", "::coil::util::concurrent::Semaphore", {0}, 0, NULL,
     false, semaphore_members, false, NULL, false},
    {"Permit", "Permit", "coil.util.concurrent.Permit", "::coil::util::concurrent::Permit", {0}, 0, "AutoCloseable",
     false, permit_members, false, NULL, false},
};

/* coil.security's users, authentication and context (runtime/include/coil/security/web.hpp). */
#define LIB_OBJECT_MEMBERS(C) "String toString()", "Int hashCode()", "Boolean equals(" C ")"
static const char *const principal_members[] = {"abstract String getName()", NULL};
static const char *const granted_authority_members[] = {"abstract String getAuthority()", NULL};
static const char *const simple_authority_members[] = {
    "SimpleGrantedAuthority(String)", "String getAuthority()", LIB_OBJECT_MEMBERS("SimpleGrantedAuthority"), NULL,
};
static const char *const user_details_members[] = {
    "abstract Collection<GrantedAuthority> getAuthorities()", "abstract String getPassword()",
    "abstract String getUsername()", "Boolean isAccountNonExpired()", "Boolean isAccountNonLocked()",
    "Boolean isCredentialsNonExpired()", "Boolean isEnabled()", NULL,
};
static const char *const authentication_members[] = {
    "abstract String getName()", "abstract Collection<GrantedAuthority> getAuthorities()", "abstract Object getCredentials()",
    "abstract Object getDetails()", "abstract Object getPrincipal()", "abstract Boolean isAuthenticated()",
    "abstract void setAuthenticated(Boolean)", NULL,
};
static const char *const user_details_service_members[] = {"abstract UserDetails loadUserByUsername(String)", NULL};
static const char *const authenticate_members[] = {"abstract Authentication authenticate(Authentication)", NULL};
static const char *const marker_members[] = {NULL};
#define TOKEN_MEMBERS(C)                                                                                          \
    "Collection<GrantedAuthority> getAuthorities()", "Object getCredentials()", "Object getDetails()",           \
        "Object getPrincipal()", "Boolean isAuthenticated()", "void setAuthenticated(Boolean)", "String getName()", \
        "void setDetails(Object)", "void eraseCredentials()", LIB_OBJECT_MEMBERS(C)
static const char *const password_token_members[] = {
    "UsernamePasswordAuthenticationToken(Object, Object)",
    "UsernamePasswordAuthenticationToken(Object, Object, Collection<GrantedAuthority>)",
    "static UsernamePasswordAuthenticationToken unauthenticated(Object, Object)",
    "static UsernamePasswordAuthenticationToken authenticated(Object, Object, Collection<GrantedAuthority>)",
    TOKEN_MEMBERS("UsernamePasswordAuthenticationToken"), NULL,
};
static const char *const anonymous_token_members[] = {
    "AnonymousAuthenticationToken(String, Object, Collection<GrantedAuthority>)", "Int getKeyHash()",
    TOKEN_MEMBERS("AnonymousAuthenticationToken"), NULL,
};
static const char *const remember_me_token_members[] = {
    "RememberMeAuthenticationToken(String, Object, Collection<GrantedAuthority>)", "Int getKeyHash()",
    TOKEN_MEMBERS("RememberMeAuthenticationToken"), NULL,
};
static const char *const user_members[] = {
    "User(String, String, Collection<GrantedAuthority>)",
    "User(String, String, Boolean, Boolean, Boolean, Boolean, Collection<GrantedAuthority>)",
    "static User.UserBuilder withUsername(String)", "static User.UserBuilder builder()",
    "static User.UserBuilder withDefaultPasswordEncoder()", "static User.UserBuilder withUserDetails(UserDetails)",
    "Collection<GrantedAuthority> getAuthorities()", "String getPassword()", "String getUsername()",
    "Boolean isAccountNonExpired()", "Boolean isAccountNonLocked()", "Boolean isCredentialsNonExpired()",
    "Boolean isEnabled()", "void eraseCredentials()", LIB_OBJECT_MEMBERS("User"), NULL,
};
static const char *const user_builder_members[] = {
    "User.UserBuilder username(String)", "User.UserBuilder password(String)",
    "User.UserBuilder passwordEncoder(Function<String, String>)", "User.UserBuilder roles(String...)",
    "User.UserBuilder authorities(String...)", "User.UserBuilder authorities(Collection<GrantedAuthority>)",
    "User.UserBuilder accountExpired(Boolean)", "User.UserBuilder accountLocked(Boolean)",
    "User.UserBuilder credentialsExpired(Boolean)", "User.UserBuilder disabled(Boolean)", "UserDetails build()",
    LIB_OBJECT_MEMBERS("User.UserBuilder"), NULL,
};
static const char *const in_memory_users_members[] = {
    "InMemoryUserDetailsManager()", "InMemoryUserDetailsManager(UserDetails...)",
    "UserDetails loadUserByUsername(String)", "void createUser(UserDetails)", "void updateUser(UserDetails)",
    "void deleteUser(String)", "Boolean userExists(String)", "void changePassword(String, String)",
    LIB_OBJECT_MEMBERS("InMemoryUserDetailsManager"), NULL,
};
static const char *const security_context_members[] = {
    "Authentication getAuthentication()", "void setAuthentication(Authentication)",
    LIB_OBJECT_MEMBERS("SecurityContext"), NULL,
};
static const char *const context_holder_members[] = {
    "static SecurityContext getContext()", "static void setContext(SecurityContext)", "static void clearContext()",
    "static SecurityContext createEmptyContext()", NULL,
};
static const char *const dao_provider_members[] = {
    "DaoAuthenticationProvider()", "DaoAuthenticationProvider(PasswordEncoder)",
    "void setUserDetailsService(UserDetailsService)", "void setPasswordEncoder(PasswordEncoder)",
    "Authentication authenticate(Authentication)", LIB_OBJECT_MEMBERS("DaoAuthenticationProvider"), NULL,
};
static const char *const provider_manager_members[] = {
    "ProviderManager(AuthenticationProvider...)", "Authentication authenticate(Authentication)",
    LIB_OBJECT_MEMBERS("ProviderManager"), NULL,
};
static const char *const web_details_members[] = {
    "String getRemoteAddress()", "String getSessionId()", LIB_OBJECT_MEMBERS("WebAuthenticationDetails"), NULL,
};
static const char *const web_details_source_members[] = {
    "WebAuthenticationDetailsSource()", "WebAuthenticationDetails buildDetails(Request)",
    LIB_OBJECT_MEMBERS("WebAuthenticationDetailsSource"), NULL,
};
static const char *const auth_configuration_members[] = {
    "AuthenticationManager getAuthenticationManager()", LIB_OBJECT_MEMBERS("AuthenticationConfiguration"), NULL,
};
static const char *const csrf_token_members[] = {
    "String getHeaderName()", "String getParameterName()", "String getToken()", LIB_OBJECT_MEMBERS("CsrfToken"), NULL,
};
static const char *const session_csrf_repo_members[] = {
    "HttpSessionCsrfTokenRepository()", LIB_OBJECT_MEMBERS("HttpSessionCsrfTokenRepository"), NULL,
};
static const char *const cookie_csrf_repo_members[] = {
    "CookieCsrfTokenRepository()", "static CookieCsrfTokenRepository withHttpOnlyFalse()",
    "void setCookieName(String)", "void setHeaderName(String)", "void setParameterName(String)",
    "void setCookiePath(String)", LIB_OBJECT_MEMBERS("CookieCsrfTokenRepository"), NULL,
};
static const char *const session_policy_members[] = {"String name()", LIB_OBJECT_MEMBERS("SessionCreationPolicy"), NULL};
static const char *const session_policy_fields[] = {
    "SessionCreationPolicy ALWAYS", "SessionCreationPolicy NEVER", "SessionCreationPolicy IF_REQUIRED",
    "SessionCreationPolicy STATELESS", NULL,
};

#define SEC_CLASS(display, name, cpp, super, iface, members, static_only, fields)                                 \
    {display, name, "coil.security." display, "::coil::security::" cpp, {0}, 0, super, iface, members, static_only, \
     fields, iface}
/* coil.validation's results (runtime/include/coil/validation/validation.hpp). */
static const char *const field_error_members[] = {
    "String getObjectName()", "String getField()", "Object getRejectedValue()", "String getCode()",
    "String getDefaultMessage()", LIB_OBJECT_MEMBERS("FieldError"), NULL,
};
static const char *const binding_result_members[] = {
    "String getObjectName()", "Boolean hasErrors()", "Boolean hasFieldErrors()", "Boolean hasFieldErrors(String)",
    "Int getErrorCount()", "Int getFieldErrorCount()", "List<FieldError> getAllErrors()",
    "List<FieldError> getFieldErrors()", "List<FieldError> getFieldErrors(String)", "FieldError getFieldError()",
    "FieldError getFieldError(String)", "static BindingResult pending()", LIB_OBJECT_MEMBERS("BindingResult"), NULL,
};
static const char *const violation_members[] = {
    "String getPropertyPath()", "Object getInvalidValue()", "String getMessage()",
    "static Set<ConstraintViolation> pending()", LIB_OBJECT_MEMBERS("ConstraintViolation"), NULL,
};
static const LibDef validation_defs[] = {
    {"FieldError", "FieldError", "coil.validation.FieldError", "::coil::validation::FieldError", {0}, 0, NULL, false,
     field_error_members, false, NULL, false},
    {"BindingResult", "BindingResult", "coil.validation.BindingResult", "::coil::validation::BindingResult", {0}, 0,
     NULL, false, binding_result_members, false, NULL, false},
    {"ConstraintViolation", "ConstraintViolation", "coil.validation.ConstraintViolation",
     "::coil::validation::ConstraintViolation", {0}, 0, NULL, false, violation_members, false, NULL, false},
};

static const LibDef security_auth_defs[] = {
    SEC_CLASS("Principal", "Principal", "Principal", NULL, true, principal_members, false, NULL),
    SEC_CLASS("GrantedAuthority", "GrantedAuthority", "GrantedAuthority", NULL, true, granted_authority_members, false,
              NULL),
    SEC_CLASS("SimpleGrantedAuthority", "SimpleGrantedAuthority", "SimpleGrantedAuthority", "GrantedAuthority", false,
              simple_authority_members, false, NULL),
    SEC_CLASS("UserDetails", "UserDetails", "UserDetails", NULL, true, user_details_members, false, NULL),
    SEC_CLASS("Authentication", "Authentication", "Authentication", "Principal", true, authentication_members, false,
              NULL),
    SEC_CLASS("UserDetailsService", "UserDetailsService", "UserDetailsService", NULL, true,
              user_details_service_members, false, NULL),
    SEC_CLASS("AuthenticationManager", "AuthenticationManager", "AuthenticationManager", NULL, true,
              authenticate_members, false, NULL),
    SEC_CLASS("AuthenticationProvider", "AuthenticationProvider", "AuthenticationProvider", NULL, true,
              authenticate_members, false, NULL),
    SEC_CLASS("UsernamePasswordAuthenticationToken", "UsernamePasswordAuthenticationToken",
              "UsernamePasswordAuthenticationToken", "Authentication", false, password_token_members, false, NULL),
    SEC_CLASS("AnonymousAuthenticationToken", "AnonymousAuthenticationToken", "AnonymousAuthenticationToken",
              "Authentication", false, anonymous_token_members, false, NULL),
    SEC_CLASS("RememberMeAuthenticationToken", "RememberMeAuthenticationToken", "RememberMeAuthenticationToken",
              "Authentication", false, remember_me_token_members, false, NULL),
    SEC_CLASS("User", "User", "User", "UserDetails", false, user_members, false, NULL),
    SEC_CLASS("User.UserBuilder", "UserBuilder", "UserBuilder", NULL, false, user_builder_members, false, NULL),
    SEC_CLASS("InMemoryUserDetailsManager", "InMemoryUserDetailsManager", "InMemoryUserDetailsManager",
              "UserDetailsService", false, in_memory_users_members, false, NULL),
    SEC_CLASS("SecurityContext", "SecurityContext", "SecurityContext", NULL, false, security_context_members, false,
              NULL),
    SEC_CLASS("SecurityContextHolder", "SecurityContextHolder", "SecurityContextHolder", NULL, false,
              context_holder_members, true, NULL),
    SEC_CLASS("DaoAuthenticationProvider", "DaoAuthenticationProvider", "DaoAuthenticationProvider",
              "AuthenticationProvider", false, dao_provider_members, false, NULL),
    SEC_CLASS("ProviderManager", "ProviderManager", "ProviderManager", "AuthenticationManager", false,
              provider_manager_members, false, NULL),
    SEC_CLASS("WebAuthenticationDetails", "WebAuthenticationDetails", "WebAuthenticationDetails", NULL, false,
              web_details_members, false, NULL),
    SEC_CLASS("WebAuthenticationDetailsSource", "WebAuthenticationDetailsSource", "WebAuthenticationDetailsSource",
              NULL, false, web_details_source_members, false, NULL),
    SEC_CLASS("AuthenticationConfiguration", "AuthenticationConfiguration", "AuthenticationConfiguration", NULL, false,
              auth_configuration_members, false, NULL),
    SEC_CLASS("CsrfToken", "CsrfToken", "CsrfToken", NULL, false, csrf_token_members, false, NULL),
    SEC_CLASS("CsrfTokenRepository", "CsrfTokenRepository", "CsrfTokenRepository", NULL, true, marker_members, false,
              NULL),
    SEC_CLASS("HttpSessionCsrfTokenRepository", "HttpSessionCsrfTokenRepository", "HttpSessionCsrfTokenRepository",
              "CsrfTokenRepository", false, session_csrf_repo_members, false, NULL),
    SEC_CLASS("CookieCsrfTokenRepository", "CookieCsrfTokenRepository", "CookieCsrfTokenRepository",
              "CsrfTokenRepository", false, cookie_csrf_repo_members, false, NULL),
    SEC_CLASS("SessionCreationPolicy", "SessionCreationPolicy", "SessionCreationPolicy", NULL, false,
              session_policy_members, false, session_policy_fields),
};

/* coil.security.jwt's authentication (runtime/include/coil/security/websecurity.hpp). */
static const char *const jwt_authorities_converter_members[] = {
    "JwtGrantedAuthoritiesConverter()", "void setAuthoritiesClaimName(String)", "void setAuthorityPrefix(String)",
    "void setAuthoritiesClaimDelimiter(String)", "Collection<GrantedAuthority> convert(Jwt)",
    LIB_OBJECT_MEMBERS("JwtGrantedAuthoritiesConverter"), NULL,
};
static const char *const jwt_token_members[] = {
    "JwtAuthenticationToken(Jwt)", "JwtAuthenticationToken(Jwt, Collection<GrantedAuthority>)",
    "JwtAuthenticationToken(Jwt, Collection<GrantedAuthority>, String)", "Jwt getToken()",
    "Map<String, Object> getTokenAttributes()", TOKEN_MEMBERS("JwtAuthenticationToken"), NULL,
};
static const char *const jwt_converter_members[] = {
    "JwtAuthenticationConverter()", "void setJwtGrantedAuthoritiesConverter(JwtGrantedAuthoritiesConverter)",
    "void setPrincipalClaimName(String)", "JwtAuthenticationToken convert(Jwt)",
    LIB_OBJECT_MEMBERS("JwtAuthenticationConverter"), NULL,
};
static const LibDef jwt_auth_defs[] = {
    JWT_CLASS("JwtGrantedAuthoritiesConverter", "JwtGrantedAuthoritiesConverter", "JwtGrantedAuthoritiesConverter",
              NULL, jwt_authorities_converter_members, NULL, false),
    JWT_CLASS("JwtAuthenticationToken", "JwtAuthenticationToken", "JwtAuthenticationToken", "Authentication",
              jwt_token_members, NULL, false),
    JWT_CLASS("JwtAuthenticationConverter", "JwtAuthenticationConverter", "JwtAuthenticationConverter", NULL,
              jwt_converter_members, NULL, false),
};

/* OAuth2 and OpenID Connect logins (runtime/include/coil/security/oauth2.hpp). */
static const char *const client_auth_method_members[] = {
    "ClientAuthenticationMethod(String)", "String getValue()", LIB_OBJECT_MEMBERS("ClientAuthenticationMethod"), NULL,
};
static const char *const client_auth_method_fields[] = {
    "ClientAuthenticationMethod CLIENT_SECRET_BASIC", "ClientAuthenticationMethod CLIENT_SECRET_POST",
    "ClientAuthenticationMethod NONE", NULL,
};
static const char *const grant_type_members[] = {
    "AuthorizationGrantType(String)", "String getValue()", LIB_OBJECT_MEMBERS("AuthorizationGrantType"), NULL,
};
static const char *const grant_type_fields[] = {"AuthorizationGrantType AUTHORIZATION_CODE", NULL};
static const char *const client_registration_members[] = {
    "static ClientRegistration.Builder withRegistrationId(String)", "String getRegistrationId()", "String getClientId()",
    "String getClientName()", "String getRedirectUri()", "Set<String> getScopes()",
    LIB_OBJECT_MEMBERS("ClientRegistration"), NULL,
};
#define CLIENT(M) "ClientRegistration.Builder " M
static const char *const client_builder_members[] = {
    CLIENT("registrationId(String)"), CLIENT("clientId(String)"), CLIENT("clientSecret(String)"),
    CLIENT("clientName(String)"), CLIENT("redirectUri(String)"), CLIENT("authorizationUri(String)"),
    CLIENT("tokenUri(String)"), CLIENT("userInfoUri(String)"), CLIENT("userNameAttributeName(String)"),
    CLIENT("jwkSetUri(String)"), CLIENT("issuerUri(String)"), CLIENT("scope(String...)"),
    CLIENT("clientAuthenticationMethod(ClientAuthenticationMethod)"), CLIENT("authorizationGrantType(AuthorizationGrantType)"),
    "ClientRegistration build()", LIB_OBJECT_MEMBERS("ClientRegistration.Builder"), NULL,
};
#undef CLIENT
static const char *const client_registrations_members[] = {
    "static ClientRegistration.Builder fromIssuerLocation(String)", NULL,
};
static const char *const common_provider_members[] = {
    "ClientRegistration.Builder getBuilder(String)", LIB_OBJECT_MEMBERS("CommonOAuth2Provider"), NULL,
};
static const char *const common_provider_fields[] = {"CommonOAuth2Provider GOOGLE", "CommonOAuth2Provider GITHUB", NULL};
static const char *const client_repository_members[] = {"abstract ClientRegistration findByRegistrationId(String)", NULL};
static const char *const in_memory_clients_members[] = {
    "InMemoryClientRegistrationRepository(ClientRegistration...)", "ClientRegistration findByRegistrationId(String)",
    LIB_OBJECT_MEMBERS("InMemoryClientRegistrationRepository"), NULL,
};
static const char *const oauth2_user_members[] = {
    "abstract String getName()", "abstract Map<String, Object> getAttributes()",
    "abstract Collection<GrantedAuthority> getAuthorities()", "Object getAttribute(String)", NULL,
};
#define OIDC_CLAIMS                                                                                               \
    "Object getAttribute(String)", "Map<String, Object> getClaims()", "String getSubject()", "String getEmail()", \
        "String getFullName()", "String getPreferredUsername()", "String getPicture()"
static const char *const oidc_user_members[] = {
    "abstract String getName()", "abstract Map<String, Object> getAttributes()",
    "abstract Collection<GrantedAuthority> getAuthorities()", "abstract Jwt getIdToken()", OIDC_CLAIMS, NULL,
};
static const char *const default_oauth2_user_members[] = {
    "DefaultOAuth2User(Collection<GrantedAuthority>, Map<String, Object>, String)", "String getName()",
    "Map<String, Object> getAttributes()", "Collection<GrantedAuthority> getAuthorities()", "Object getAttribute(String)",
    LIB_OBJECT_MEMBERS("DefaultOAuth2User"), NULL,
};
static const char *const default_oidc_user_members[] = {
    "DefaultOidcUser(Collection<GrantedAuthority>, Jwt)", "String getName()", "Map<String, Object> getAttributes()",
    "Collection<GrantedAuthority> getAuthorities()", "Jwt getIdToken()", OIDC_CLAIMS,
    LIB_OBJECT_MEMBERS("DefaultOidcUser"), NULL,
};
static const char *const access_token_members[] = {
    "String getTokenValue()", "Instant getExpiresAt()", "Set<String> getScopes()", LIB_OBJECT_MEMBERS("OAuth2AccessToken"), NULL,
};
static const char *const oauth2_request_members[] = {
    "ClientRegistration getClientRegistration()", "OAuth2AccessToken getAccessToken()",
    LIB_OBJECT_MEMBERS("OAuth2UserRequest"), NULL,
};
static const char *const oidc_request_members[] = {
    "ClientRegistration getClientRegistration()", "OAuth2AccessToken getAccessToken()", "Jwt getIdToken()",
    LIB_OBJECT_MEMBERS("OidcUserRequest"), NULL,
};
static const char *const user_service_members[] = {"abstract U loadUser(R)", NULL};
static const char *const default_user_service_members[] = {
    "DefaultOAuth2UserService()", "OAuth2User loadUser(OAuth2UserRequest)", LIB_OBJECT_MEMBERS("DefaultOAuth2UserService"), NULL,
};
static const char *const oidc_user_service_members[] = {
    "OidcUserService()", "OidcUser loadUser(OidcUserRequest)", LIB_OBJECT_MEMBERS("OidcUserService"), NULL,
};
static const char *const oauth2_token_members[] = {
    "OAuth2AuthenticationToken(Object, Collection<GrantedAuthority>, String)", "String getAuthorizedClientRegistrationId()",
    TOKEN_MEMBERS("OAuth2AuthenticationToken"), NULL,
};
static const LibDef oauth2_client_defs[] = {
    OAUTH2_CLASS("ClientAuthenticationMethod", "ClientAuthenticationMethod", "ClientAuthenticationMethod", NULL,
                 client_auth_method_members, client_auth_method_fields, false),
    OAUTH2_CLASS("AuthorizationGrantType", "AuthorizationGrantType", "AuthorizationGrantType", NULL, grant_type_members,
                 grant_type_fields, false),
    OAUTH2_CLASS("ClientRegistration", "ClientRegistration", "ClientRegistration", NULL, client_registration_members, NULL,
                 false),
    OAUTH2_CLASS("ClientRegistration.Builder", "Builder", "ClientRegistrationBuilder", NULL, client_builder_members, NULL,
                 false),
    {"ClientRegistrations", "ClientRegistrations", "coil.security.oauth2.ClientRegistrations",
     "::coil::security::oauth2::ClientRegistrations", {0}, 0, NULL, false, client_registrations_members, true, NULL, false},
    OAUTH2_CLASS("CommonOAuth2Provider", "CommonOAuth2Provider", "CommonOAuth2Provider", NULL, common_provider_members,
                 common_provider_fields, false),
    OAUTH2_CLASS("ClientRegistrationRepository", "ClientRegistrationRepository", "ClientRegistrationRepository", NULL,
                 client_repository_members, NULL, true),
    OAUTH2_CLASS("InMemoryClientRegistrationRepository", "InMemoryClientRegistrationRepository",
                 "InMemoryClientRegistrationRepository", "ClientRegistrationRepository", in_memory_clients_members, NULL, false),
    OAUTH2_CLASS("OAuth2User", "OAuth2User", "OAuth2User", "Principal", oauth2_user_members, NULL, true),
    OAUTH2_CLASS("OidcUser", "OidcUser", "OidcUser", "OAuth2User", oidc_user_members, NULL, true),
    OAUTH2_CLASS("DefaultOAuth2User", "DefaultOAuth2User", "DefaultOAuth2User", "OAuth2User", default_oauth2_user_members,
                 NULL, false),
    OAUTH2_CLASS("DefaultOidcUser", "DefaultOidcUser", "DefaultOidcUser", "OidcUser", default_oidc_user_members, NULL, false),
    OAUTH2_CLASS("OAuth2AccessToken", "OAuth2AccessToken", "OAuth2AccessToken", NULL, access_token_members, NULL, false),
    OAUTH2_CLASS("OAuth2UserRequest", "OAuth2UserRequest", "OAuth2UserRequest", NULL, oauth2_request_members, NULL, false),
    OAUTH2_CLASS("OidcUserRequest", "OidcUserRequest", "OidcUserRequest", NULL, oidc_request_members, NULL, false),
    {"OAuth2UserService", "OAuth2UserService", "coil.security.oauth2.OAuth2UserService",
     "::coil::security::oauth2::OAuth2UserService", {"R", "U"}, 2, NULL, true, user_service_members, false, NULL, true},
    OAUTH2_CLASS("DefaultOAuth2UserService", "DefaultOAuth2UserService", "DefaultOAuth2UserService",
                 "OAuth2UserService<OAuth2UserRequest, OAuth2User>", default_user_service_members, NULL, false),
    OAUTH2_CLASS("OidcUserService", "OidcUserService", "OidcUserService", "OAuth2UserService<OidcUserRequest, OidcUser>",
                 oidc_user_service_members, NULL, false),
    OAUTH2_CLASS("OAuth2AuthenticationToken", "OAuth2AuthenticationToken", "OAuth2AuthenticationToken", "Authentication",
                 oauth2_token_members, NULL, false),
};

/* What a program can answer itself (runtime/include/coil/security/handlers.hpp). */
static const char *const entry_point_members[] = {"abstract void commence(Request, Response, AuthenticationException)", NULL};
static const char *const denied_handler_members[] = {"abstract void handle(Request, Response, AccessDeniedException)", NULL};
static const char *const success_handler_members[] = {
    "abstract void onAuthenticationSuccess(Request, Response, Authentication)", NULL,
};
static const char *const failure_handler_members[] = {
    "abstract void onAuthenticationFailure(Request, Response, AuthenticationException)", NULL,
};
static const char *const logout_success_handler_members[] = {
    "abstract void onLogoutSuccess(Request, Response, Authentication)", NULL,
};
static const char *const logout_handler_members[] = {"abstract void logout(Request, Response, Authentication)", NULL};
static const char *const status_entry_point_members[] = {
    "HttpStatusEntryPoint(Int)", "void commence(Request, Response, AuthenticationException)",
    LIB_OBJECT_MEMBERS("HttpStatusEntryPoint"), NULL,
};
static const char *const login_entry_point_members[] = {
    "LoginUrlAuthenticationEntryPoint(String)", "void commence(Request, Response, AuthenticationException)",
    LIB_OBJECT_MEMBERS("LoginUrlAuthenticationEntryPoint"), NULL,
};
static const char *const status_logout_handler_members[] = {
    "HttpStatusReturningLogoutSuccessHandler()", "HttpStatusReturningLogoutSuccessHandler(Int)",
    "void onLogoutSuccess(Request, Response, Authentication)",
    LIB_OBJECT_MEMBERS("HttpStatusReturningLogoutSuccessHandler"), NULL,
};
#define HANDLER(N, members) SEC_CLASS(N, N, N, NULL, true, members, false, NULL)
#define HANDLER_CLASS(N, iface, members) SEC_CLASS(N, N, N, iface, false, members, false, NULL)
static const LibDef handler_defs[] = {
    HANDLER("AuthenticationEntryPoint", entry_point_members),
    HANDLER("AccessDeniedHandler", denied_handler_members),
    HANDLER("AuthenticationSuccessHandler", success_handler_members),
    HANDLER("AuthenticationFailureHandler", failure_handler_members),
    HANDLER("LogoutSuccessHandler", logout_success_handler_members),
    HANDLER("LogoutHandler", logout_handler_members),
    HANDLER_CLASS("HttpStatusEntryPoint", "AuthenticationEntryPoint", status_entry_point_members),
    HANDLER_CLASS("LoginUrlAuthenticationEntryPoint", "AuthenticationEntryPoint", login_entry_point_members),
    HANDLER_CLASS("HttpStatusReturningLogoutSuccessHandler", "LogoutSuccessHandler", status_logout_handler_members),
};
#undef HANDLER
#undef HANDLER_CLASS

/* HttpSecurity and its configurers (runtime/include/coil/security/websecurity.hpp). */
static const char *const customizer_members[] = {"abstract void customize(T)", "static Customizer<T> withDefaults()", NULL};
#define CONFIGURER_MEMBERS(C) "HttpSecurity disable()", LIB_OBJECT_MEMBERS(C)
static const char *const abstract_configurer_members[] = {CONFIGURER_MEMBERS("AbstractHttpConfigurer"), NULL};
static const char *const csrf_configurer_members[] = {
    "CsrfConfigurer ignoringRequestMatchers(String...)", "CsrfConfigurer csrfTokenRepository(CsrfTokenRepository)",
    CONFIGURER_MEMBERS("CsrfConfigurer"), NULL,
};
static const char *const cors_configurer_members[] = {
    "CorsConfigurer configurationSource(CorsConfigurationSource)", CONFIGURER_MEMBERS("CorsConfigurer"), NULL,
};
static const char *const basic_configurer_members[] = {
    "HttpBasicConfigurer realmName(String)", "HttpBasicConfigurer authenticationEntryPoint(AuthenticationEntryPoint)",
    CONFIGURER_MEMBERS("HttpBasicConfigurer"), NULL,
};
static const char *const form_configurer_members[] = {
    "FormLoginConfigurer loginPage(String)", "FormLoginConfigurer loginProcessingUrl(String)",
    "FormLoginConfigurer defaultSuccessUrl(String)", "FormLoginConfigurer defaultSuccessUrl(String, Boolean)",
    "FormLoginConfigurer failureUrl(String)", "FormLoginConfigurer successHandler(AuthenticationSuccessHandler)",
    "FormLoginConfigurer failureHandler(AuthenticationFailureHandler)", "FormLoginConfigurer usernameParameter(String)",
    "FormLoginConfigurer passwordParameter(String)", "FormLoginConfigurer permitAll()",
    "FormLoginConfigurer permitAll(Boolean)", CONFIGURER_MEMBERS("FormLoginConfigurer"), NULL,
};
static const char *const logout_configurer_members[] = {
    "LogoutConfigurer logoutSuccessHandler(LogoutSuccessHandler)", "LogoutConfigurer addLogoutHandler(LogoutHandler)",
    "LogoutConfigurer logoutUrl(String)", "LogoutConfigurer logoutSuccessUrl(String)",
    "LogoutConfigurer invalidateHttpSession(Boolean)", "LogoutConfigurer clearAuthentication(Boolean)",
    "LogoutConfigurer deleteCookies(String...)", "LogoutConfigurer permitAll()", "LogoutConfigurer permitAll(Boolean)",
    CONFIGURER_MEMBERS("LogoutConfigurer"), NULL,
};
static const char *const headers_configurer_members[] = {
    "HeadersConfigurer frameOptions(Customizer<HeadersConfigurer.FrameOptionsConfig>)",
    "HeadersConfigurer cacheControl(Customizer<HeadersConfigurer.CacheControlConfig>)",
    CONFIGURER_MEMBERS("HeadersConfigurer"), NULL,
};
static const char *const frame_options_members[] = {
    "HeadersConfigurer sameOrigin()", "HeadersConfigurer deny()", "HeadersConfigurer disable()",
    LIB_OBJECT_MEMBERS("HeadersConfigurer.FrameOptionsConfig"), NULL,
};
static const char *const cache_control_members[] = {
    "HeadersConfigurer disable()", LIB_OBJECT_MEMBERS("HeadersConfigurer.CacheControlConfig"), NULL,
};
static const char *const session_configurer_members[] = {
    "SessionManagementConfigurer sessionCreationPolicy(SessionCreationPolicy)",
    CONFIGURER_MEMBERS("SessionManagementConfigurer"), NULL,
};
static const char *const exception_configurer_members[] = {
    "ExceptionHandlingConfigurer accessDeniedPage(String)",
    "ExceptionHandlingConfigurer accessDeniedHandler(AccessDeniedHandler)",
    "ExceptionHandlingConfigurer authenticationEntryPoint(AuthenticationEntryPoint)",
    CONFIGURER_MEMBERS("ExceptionHandlingConfigurer"), NULL,
};
static const char *const remember_me_members[] = {
    "RememberMeConfigurer key(String)", "RememberMeConfigurer tokenValiditySeconds(Int)",
    "RememberMeConfigurer rememberMeParameter(String)", "RememberMeConfigurer rememberMeCookieName(String)",
    "RememberMeConfigurer rememberMeCookieDomain(String)", "RememberMeConfigurer useSecureCookie(Boolean)",
    "RememberMeConfigurer alwaysRemember(Boolean)", "RememberMeConfigurer userDetailsService(UserDetailsService)",
    CONFIGURER_MEMBERS("RememberMeConfigurer"), NULL,
};
static const char *const user_info_config_members[] = {
    "OAuth2LoginConfigurer.UserInfoEndpointConfig userService(OAuth2UserService<OAuth2UserRequest, OAuth2User>)",
    "OAuth2LoginConfigurer.UserInfoEndpointConfig oidcUserService(OAuth2UserService<OidcUserRequest, OidcUser>)",
    LIB_OBJECT_MEMBERS("OAuth2LoginConfigurer.UserInfoEndpointConfig"), NULL,
};
static const char *const oauth2_login_members[] = {
    "OAuth2LoginConfigurer clientRegistrationRepository(ClientRegistrationRepository)",
    "OAuth2LoginConfigurer userInfoEndpoint(Customizer<OAuth2LoginConfigurer.UserInfoEndpointConfig>)",
    "OAuth2LoginConfigurer loginPage(String)", "OAuth2LoginConfigurer defaultSuccessUrl(String)",
    "OAuth2LoginConfigurer defaultSuccessUrl(String, Boolean)", "OAuth2LoginConfigurer failureUrl(String)",
    "OAuth2LoginConfigurer successHandler(AuthenticationSuccessHandler)",
    "OAuth2LoginConfigurer failureHandler(AuthenticationFailureHandler)", "OAuth2LoginConfigurer permitAll()",
    CONFIGURER_MEMBERS("OAuth2LoginConfigurer"), NULL,
};
static const char *const anonymous_configurer_members[] = {CONFIGURER_MEMBERS("AnonymousConfigurer"), NULL};
static const char *const jwt_configurer_members[] = {
    "OAuth2ResourceServerConfigurer.JwtConfigurer decoder(JwtDecoder)",
    "OAuth2ResourceServerConfigurer.JwtConfigurer jwtAuthenticationConverter(JwtAuthenticationConverter)",
    CONFIGURER_MEMBERS("OAuth2ResourceServerConfigurer.JwtConfigurer"), NULL,
};
static const char *const resource_server_members[] = {
    "OAuth2ResourceServerConfigurer jwt(Customizer<OAuth2ResourceServerConfigurer.JwtConfigurer>)",
    "OAuth2ResourceServerConfigurer authenticationEntryPoint(AuthenticationEntryPoint)",
    "OAuth2ResourceServerConfigurer accessDeniedHandler(AccessDeniedHandler)",
    CONFIGURER_MEMBERS("OAuth2ResourceServerConfigurer"), NULL,
};
#define REGISTRY "AuthorizeHttpRequestsConfigurer.AuthorizationManagerRequestMatcherRegistry"
static const char *const authorized_url_members[] = {
    REGISTRY " permitAll()", REGISTRY " denyAll()", REGISTRY " authenticated()", REGISTRY " fullyAuthenticated()",
    REGISTRY " rememberMe()", REGISTRY " anonymous()", REGISTRY " hasRole(String)", REGISTRY " hasAnyRole(String...)",
    REGISTRY " hasAuthority(String)", REGISTRY " hasAnyAuthority(String...)",
    LIB_OBJECT_MEMBERS("AuthorizeHttpRequestsConfigurer.AuthorizedUrl"), NULL,
};
static const char *const registry_members[] = {
    "AuthorizeHttpRequestsConfigurer.AuthorizedUrl requestMatchers(String...)",
    "AuthorizeHttpRequestsConfigurer.AuthorizedUrl requestMatchers(HttpMethod, String...)",
    "AuthorizeHttpRequestsConfigurer.AuthorizedUrl requestMatchers(HttpMethod)",
    "AuthorizeHttpRequestsConfigurer.AuthorizedUrl anyRequest()", LIB_OBJECT_MEMBERS(REGISTRY), NULL,
};
static const char *const filter_chain_bean_members[] = {LIB_OBJECT_MEMBERS("SecurityFilterChain"), NULL};
static const char *const http_security_members[] = {
    "HttpSecurity authorizeHttpRequests(Customizer<" REGISTRY ">)",
    "HttpSecurity httpBasic(Customizer<HttpBasicConfigurer>)", "HttpSecurity formLogin(Customizer<FormLoginConfigurer>)",
    "HttpSecurity logout(Customizer<LogoutConfigurer>)", "HttpSecurity csrf(Customizer<CsrfConfigurer>)",
    "HttpSecurity cors(Customizer<CorsConfigurer>)",
    "HttpSecurity headers(Customizer<HeadersConfigurer>)",
    "HttpSecurity sessionManagement(Customizer<SessionManagementConfigurer>)",
    "HttpSecurity exceptionHandling(Customizer<ExceptionHandlingConfigurer>)",
    "HttpSecurity oauth2Login(Customizer<OAuth2LoginConfigurer>)",
    "HttpSecurity rememberMe(Customizer<RememberMeConfigurer>)",
    "HttpSecurity anonymous(Customizer<AnonymousConfigurer>)",
    "HttpSecurity oauth2ResourceServer(Customizer<OAuth2ResourceServerConfigurer>)",
    "HttpSecurity securityMatcher(String...)", "HttpSecurity userDetailsService(UserDetailsService)",
    "HttpSecurity authenticationProvider(AuthenticationProvider)",
    "HttpSecurity authenticationManager(AuthenticationManager)", "<C> HttpSecurity addFilterBefore(Filter, Class<C>)",
    "<C> HttpSecurity addFilterAfter(Filter, Class<C>)", "<C> HttpSecurity addFilterAt(Filter, Class<C>)",
    "SecurityFilterChain build()", LIB_OBJECT_MEMBERS("HttpSecurity"), NULL,
};
#define FILTER_CLASS(N) SEC_CLASS(#N, #N, #N, NULL, false, filter_class_members, false, NULL)
static const char *const filter_class_members[] = {"String toString()", "Int hashCode()", NULL};
static const LibDef security_config_defs[] = {
    {"Customizer", "Customizer", "coil.security.Customizer", "::coil::security::Customizer", {"T"}, 1, NULL, true,
     customizer_members, false, NULL, true},
    SEC_CLASS("AbstractHttpConfigurer", "AbstractHttpConfigurer", "AbstractHttpConfigurer", NULL, false,
              abstract_configurer_members, false, NULL),
    SEC_CLASS("CsrfConfigurer", "CsrfConfigurer", "CsrfConfigurer", "AbstractHttpConfigurer", false,
              csrf_configurer_members, false, NULL),
    SEC_CLASS("CorsConfigurer", "CorsConfigurer", "CorsConfigurer", "AbstractHttpConfigurer", false,
              cors_configurer_members, false, NULL),
    SEC_CLASS("HttpBasicConfigurer", "HttpBasicConfigurer", "HttpBasicConfigurer", "AbstractHttpConfigurer", false,
              basic_configurer_members, false, NULL),
    SEC_CLASS("FormLoginConfigurer", "FormLoginConfigurer", "FormLoginConfigurer", "AbstractHttpConfigurer", false,
              form_configurer_members, false, NULL),
    SEC_CLASS("LogoutConfigurer", "LogoutConfigurer", "LogoutConfigurer", "AbstractHttpConfigurer", false,
              logout_configurer_members, false, NULL),
    SEC_CLASS("HeadersConfigurer", "HeadersConfigurer", "HeadersConfigurer", "AbstractHttpConfigurer", false,
              headers_configurer_members, false, NULL),
    SEC_CLASS("HeadersConfigurer.FrameOptionsConfig", "FrameOptionsConfig", "FrameOptionsConfig", NULL, false,
              frame_options_members, false, NULL),
    SEC_CLASS("HeadersConfigurer.CacheControlConfig", "CacheControlConfig", "CacheControlConfig", NULL, false,
              cache_control_members, false, NULL),
    SEC_CLASS("SessionManagementConfigurer", "SessionManagementConfigurer", "SessionManagementConfigurer",
              "AbstractHttpConfigurer", false, session_configurer_members, false, NULL),
    SEC_CLASS("ExceptionHandlingConfigurer", "ExceptionHandlingConfigurer", "ExceptionHandlingConfigurer",
              "AbstractHttpConfigurer", false, exception_configurer_members, false, NULL),
    SEC_CLASS("OAuth2LoginConfigurer.UserInfoEndpointConfig", "UserInfoEndpointConfig", "UserInfoEndpointConfig", NULL, false,
              user_info_config_members, false, NULL),
    SEC_CLASS("OAuth2LoginConfigurer", "OAuth2LoginConfigurer", "OAuth2LoginConfigurer", "AbstractHttpConfigurer", false,
              oauth2_login_members, false, NULL),
    SEC_CLASS("RememberMeConfigurer", "RememberMeConfigurer", "RememberMeConfigurer", "AbstractHttpConfigurer", false,
              remember_me_members, false, NULL),
    SEC_CLASS("AnonymousConfigurer", "AnonymousConfigurer", "AnonymousConfigurer", "AbstractHttpConfigurer", false,
              anonymous_configurer_members, false, NULL),
    SEC_CLASS("OAuth2ResourceServerConfigurer.JwtConfigurer", "JwtConfigurer", "JwtConfigurer",
              "AbstractHttpConfigurer", false, jwt_configurer_members, false, NULL),
    SEC_CLASS("OAuth2ResourceServerConfigurer", "OAuth2ResourceServerConfigurer", "OAuth2ResourceServerConfigurer",
              "AbstractHttpConfigurer", false, resource_server_members, false, NULL),
    SEC_CLASS("AuthorizeHttpRequestsConfigurer.AuthorizedUrl", "AuthorizedUrl", "AuthorizedUrl", NULL, false,
              authorized_url_members, false, NULL),
    SEC_CLASS(REGISTRY, "AuthorizationManagerRequestMatcherRegistry", "AuthorizationManagerRequestMatcherRegistry",
              NULL, false, registry_members, false, NULL),
    SEC_CLASS("SecurityFilterChain", "SecurityFilterChain", "SecurityFilterChain", NULL, false,
              filter_chain_bean_members, false, NULL),
    SEC_CLASS("HttpSecurity", "HttpSecurity", "HttpSecurity", NULL, false, http_security_members, false, NULL),
    FILTER_CLASS(SecurityContextHolderFilter),
    FILTER_CLASS(CorsFilter),
    FILTER_CLASS(CsrfFilter),
    FILTER_CLASS(LogoutFilter),
    FILTER_CLASS(OAuth2AuthorizationRequestRedirectFilter),
    FILTER_CLASS(OAuth2LoginAuthenticationFilter),
    FILTER_CLASS(UsernamePasswordAuthenticationFilter),
    FILTER_CLASS(BearerTokenAuthenticationFilter),
    FILTER_CLASS(BasicAuthenticationFilter),
    FILTER_CLASS(RememberMeAuthenticationFilter),
    FILTER_CLASS(AnonymousAuthenticationFilter),
    FILTER_CLASS(ExceptionTranslationFilter),
    FILTER_CLASS(AuthorizationFilter),
};
#undef FILTER_CLASS
#undef REGISTRY

/* Library annotations beyond coil.Logger/Getter/Setter. */
static const struct {
    const char *qualified;
    LibraryKind kind;
} annotation_defs[] = {
    {"coil.boot.Application", LIB_APPLICATION},
    {"coil.boot.Value", LIB_VALUE},
    {"coil.boot.PostConstruct", LIB_POST_CONSTRUCT},
    {"coil.boot.PreDestroy", LIB_PRE_DESTROY},
    {"coil.boot.Scheduled", LIB_SCHEDULED},
    {"coil.boot.Async", LIB_ASYNC},
    {"coil.boot.Component", LIB_COMPONENT},
    {"coil.boot.Service", LIB_COMPONENT},
    {"coil.boot.Repository", LIB_COMPONENT},
    {"coil.boot.Autowired", LIB_AUTOWIRED},
    {"coil.boot.Configuration", LIB_COMPONENT},
    {"coil.boot.Bean", LIB_BEAN},
    {"coil.boot.Primary", LIB_PRIMARY},
    {"coil.boot.Qualifier", LIB_QUALIFIER},
    {"coil.boot.Profile", LIB_PROFILE},
    {"coil.boot.ConfigurationProperties", LIB_CONFIG_PROPERTIES},
    {"coil.ipc.IpcService", LIB_IPC_SERVICE},
    {"coil.boot.Retryable", LIB_RETRYABLE},
    {"coil.boot.Recover", LIB_RECOVER},
    {"coil.test.Test", LIB_TEST},
    {"coil.test.BeforeEach", LIB_TEST},
    {"coil.test.AfterEach", LIB_TEST},
    {"coil.test.BeforeAll", LIB_TEST},
    {"coil.test.AfterAll", LIB_TEST},
    {"coil.test.DisplayName", LIB_DISPLAY_NAME},
    {"coil.test.Disabled", LIB_DISABLED},
    {"coil.test.CoilBootTest", LIB_BOOT_TEST},
    {"coil.test.ActiveProfiles", LIB_ACTIVE_PROFILES},
    {"coil.test.MockBean", LIB_MOCK_BEAN},
    {"coil.web.RestController", LIB_REST_CONTROLLER},
    {"coil.web.RouteMapping", LIB_ROUTE},
    {"coil.web.CrossOrigin", LIB_CROSS_ORIGIN},
    {"coil.web.httpMethod.Get", LIB_ROUTE},
    {"coil.web.httpMethod.Post", LIB_ROUTE},
    {"coil.web.httpMethod.Put", LIB_ROUTE},
    {"coil.web.httpMethod.Delete", LIB_ROUTE},
    {"coil.web.httpMethod.Patch", LIB_ROUTE},
    {"coil.web.PathVariable", LIB_WEB_PARAM},
    {"coil.web.RequestParam", LIB_WEB_PARAM},
    {"coil.web.RequestPart", LIB_WEB_PARAM},
    {"coil.web.RequestHeader", LIB_WEB_PARAM},
    {"coil.web.RequestBody", LIB_WEB_PARAM},
    {"coil.data.Entity", LIB_ENTITY},
    {"coil.data.Table", LIB_TABLE},
    {"coil.data.Id", LIB_ID},
    {"coil.data.GeneratedValue", LIB_GENERATED},
    {"coil.data.Column", LIB_COLUMN},
    {"coil.data.Transient", LIB_TRANSIENT},
    {"coil.data.ManyToOne", LIB_RELATION},
    {"coil.data.OneToOne", LIB_RELATION},
    {"coil.data.OneToMany", LIB_RELATION},
    {"coil.data.ManyToMany", LIB_RELATION},
    {"coil.data.JoinColumn", LIB_JOIN_COLUMN},
    {"coil.data.JoinTable", LIB_JOIN_TABLE},
    {"coil.data.UniqueConstraint", LIB_UNIQUE_CONSTRAINT},
    {"coil.data.Index", LIB_INDEX},
    {"coil.data.Embedded", LIB_EMBEDDED},
    {"coil.data.AttributeOverride", LIB_OVERRIDES},
    {"coil.data.AttributeOverrides", LIB_OVERRIDES},
    {"coil.data.JdbcTypeCode", LIB_JDBC_TYPE},
    {"coil.data.Embeddable", LIB_ENTITY_CLASS},
    {"coil.data.MappedSuperclass", LIB_ENTITY_CLASS},
    {"coil.data.Inheritance", LIB_ENTITY_CLASS},
    {"coil.data.DiscriminatorColumn", LIB_ENTITY_CLASS},
    {"coil.data.DiscriminatorValue", LIB_ENTITY_CLASS},
    {"coil.json.JsonIgnore", LIB_JSON_IGNORE},
    {"coil.json.JsonProperty", LIB_JSON_PROPERTY},
    {"coil.json.JsonAlias", LIB_JSON_ALIAS},
    {"coil.data.Query", LIB_QUERY},
    {"coil.data.Modifying", LIB_MODIFYING},
    {"coil.data.Param", LIB_PARAM},
    {"coil.data.PageableDefault", LIB_PAGEABLE_DEFAULT},
    {"coil.data.SortDefault", LIB_PAGEABLE_DEFAULT},
    {"coil.data.Transactional", LIB_TRANSACTIONAL},
    {"coil.security.EnableWebSecurity", LIB_ENABLE_WEB_SECURITY},
    {"coil.security.EnableMethodSecurity", LIB_ENABLE_METHOD_SECURITY},
    {"coil.security.PreAuthorize", LIB_METHOD_SECURITY},
    {"coil.security.PostAuthorize", LIB_METHOD_SECURITY},
    {"coil.security.Secured", LIB_METHOD_SECURITY},
    {"coil.security.RolesAllowed", LIB_METHOD_SECURITY},
    {"coil.security.AuthenticationPrincipal", LIB_AUTH_PRINCIPAL},
    {"coil.web.RestControllerAdvice", LIB_ADVICE},
    {"coil.web.ControllerAdvice", LIB_ADVICE},
    {"coil.web.ExceptionHandler", LIB_EXCEPTION_HANDLER},
    {"coil.web.ResponseStatus", LIB_RESPONSE_STATUS},
    {"coil.validation.Valid", LIB_VALID},
    {"coil.validation.Validated", LIB_VALID},
    {"coil.validation.NotNull", LIB_CONSTRAINT},
    {"coil.validation.Null", LIB_CONSTRAINT},
    {"coil.validation.NotBlank", LIB_CONSTRAINT},
    {"coil.validation.NotEmpty", LIB_CONSTRAINT},
    {"coil.validation.Size", LIB_CONSTRAINT},
    {"coil.validation.Min", LIB_CONSTRAINT},
    {"coil.validation.Max", LIB_CONSTRAINT},
    {"coil.validation.DecimalMin", LIB_CONSTRAINT},
    {"coil.validation.DecimalMax", LIB_CONSTRAINT},
    {"coil.validation.Positive", LIB_CONSTRAINT},
    {"coil.validation.PositiveOrZero", LIB_CONSTRAINT},
    {"coil.validation.Negative", LIB_CONSTRAINT},
    {"coil.validation.NegativeOrZero", LIB_CONSTRAINT},
    {"coil.validation.Digits", LIB_CONSTRAINT},
    {"coil.validation.Email", LIB_CONSTRAINT},
    {"coil.validation.Pattern", LIB_CONSTRAINT},
    {"coil.validation.Past", LIB_CONSTRAINT},
    {"coil.validation.PastOrPresent", LIB_CONSTRAINT},
    {"coil.validation.Future", LIB_CONSTRAINT},
    {"coil.validation.FutureOrPresent", LIB_CONSTRAINT},
    {"coil.validation.AssertTrue", LIB_CONSTRAINT},
    {"coil.validation.AssertFalse", LIB_CONSTRAINT},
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
    {"String", "String", "String", "::coil::lang::StringOps", {"T"}, 1, NULL, false, string_members, true, NULL, false},
    {"Int", "Int", "Int", "::coil::lang::IntOps", {0}, 0, NULL, false, int_members, true, int_fields, false},
    {"Double", "Double", "Double", "::coil::lang::DoubleOps", {0}, 0, NULL, false, double_members, true,
     double_fields, false},
    {"Float", "Float", "Float", "::coil::lang::FloatOps", {0}, 0, NULL, false, float_members, true, float_fields, false},
    {"Boolean", "Boolean", "Boolean", "::coil::lang::BooleanOps", {0}, 0, NULL, false, boolean_members, true,
     NULL, false},
    {"Char", "Char", "Char", "::coil::lang::CharOps", {0}, 0, NULL, false, char_members, true, NULL, false},
};

typedef struct {
    Sema *S;
    ClassSym *owner;
    const char *p;
    MethodSym *method; /* whose type parameters are in scope, or NULL */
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
    for (unsigned i = 0; sp->method && i < sp->method->tparam_count; i++) {
        if (!sv_eq_cstr(w, sp->method->tparams[i])) continue;
        t = ty_cls(TY_PARAM, NULL);
        t.meth = sp->method;
        t.param = i;
        return t;
    }
    for (unsigned i = 0; i < sp->owner->tparam_count; i++) {
        if (sv_eq_cstr(w, sp->owner->tparams[i])) {
            t = ty_cls(TY_PARAM, sp->owner);
            t.param = i;
            return t;
        }
    }
    if (sv_eq_cstr(w, "void")) return ty(TY_VOID);
    if (sv_eq_cstr(w, "null")) return ty(TY_NULL); /* any(): goes with every type */
    if (builtin_type(w, &t)) return t;
    ClassSym *c = sv_eq_cstr(w, "Array") ? array_class : NULL;
    for (size_t i = 0; i < sp->S->libs.len && !c; i++) {
        ClassSym *l = sp->S->libs.items[i];
        if (l->display && sv_eq_cstr(w, l->display)) c = l;
    }
    for (size_t i = 0; i < sp->S->classes.len && !c; i++) { /* an exception class: AuthenticationException */
        ClassSym *l = sp->S->classes.items[i];
        if (l->prelude && l->display && sv_eq_cstr(w, l->display)) c = l;
    }
    if (!c) {
        print_tag(stderr, TAG_ERROR);
        fprintf(stderr, "internal error: unknown type '%.*s' in library signature\n", (int)w.len, w.ptr);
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

/* "static List<T> of(T...)", "T get(Int)", "List(Collection<T>)",
 * "<U> Optional<U> map(Function<T, U>)" */
static MethodSym *sig_method(Sema *S, ClassSym *owner, const char *sig) {
    MethodSym *m = ZNEW(S, MethodSym);
    SigParser sp = {S, owner, sig, m};
    m->owner = owner;
    m->modifiers = MOD_PUBLIC;
    m->kind = MK_USER;
    if (strncmp(sig, "protected ", 10) == 0) {
        m->modifiers = MOD_PROTECTED;
        sp.p += 10;
        sig += 10;
    }
    if (strncmp(sig, "static ", 7) == 0) {
        m->modifiers |= MOD_STATIC;
        sp.p += 7;
    } else if (strncmp(sig, "abstract ", 9) == 0) {
        m->is_abstract = m->is_virtual = true;
        sp.p += 9;
    } else if (strncmp(sig, "virtual ", 8) == 0) {
        m->is_virtual = true; /* a default a class may override (a C++ virtual function) */
        sp.p += 8;
    }
    if (*sp.p == '<') {
        sp.p++;
        StrView n = sig_word(&sp); /* one is enough so far */
        m->tparams = arena_alloc(S->arena, sizeof *m->tparams);
        m->tparams[0] = arena_strndup(S->arena, n.ptr, n.len);
        m->tparam_count = 1;
        sp.p++; /* '>' */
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
        if (strncmp(sp.p, "shared ", 7) == 0) { /* the bean itself, not a copy of it */
            sp.p += 7;
            if (!m->shared_params) m->shared_params = zalloc(S, 24 * sizeof *m->shared_params);
            m->shared_params[n] = true;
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
    if (*sp.p == ')') sp.p++;
    sig_ws(&sp);
    if (strncmp(sp.p, "throws ", 7) == 0) { /* one checked exception */
        sp.p += 7;
        m->throws = ZNEW(S, Type);
        m->throws[0] = sig_type(&sp);
        m->throws_count = 1;
    }
    return m;
}

/* "Double PI": a public static final constant of a library class.
 * "String X = text" also records a String constant's value. */
static FieldSym *sig_field(Sema *S, ClassSym *owner, const char *sig, size_t index) {
    SigParser sp = {S, owner, sig, NULL};
    FieldSym *f = ZNEW(S, FieldSym);
    f->type = sig_type(&sp);
    StrView name = sig_word(&sp);
    f->name.ptr = arena_strndup(S->arena, name.ptr, name.len);
    f->name.len = name.len;
    sig_ws(&sp);
    if (sp.p[0] == '=' && sp.p[1] == ' ') f->const_text = arena_strdup(S->arena, sp.p + 2);
    f->modifiers = MOD_PUBLIC | MOD_STATIC | MOD_FINAL;
    f->owner = owner;
    f->index = index;
    return f;
}

static void make_lib_classes(Sema *S, const LibDef *defs, size_t n, LibraryKind kind) {
    ClassSym *cls[64];
    if (n > 64) abort(); /* raise the bound */
    for (size_t i = 0; i < n; i++) {
        const LibDef *d = &defs[i];
        ClassSym *c = make_library_class(S, d->name, d->qualified, kind);
        if (kind == LIB_UTIL) {
            /* "coil.util.Map.Entry" with display "Map.Entry" -> "coil.util" */
            c->package = arena_strndup(S->arena, d->qualified, strlen(d->qualified) - strlen(d->display) - 1);
        } else {
            c->package = "coil";
        }
        c->display = d->display;
        c->cpp_name = d->cpp;
        c->tparams = d->tparams;
        c->tparam_count = d->tparam_count;
        c->is_abstract = d->is_abstract;
        c->static_only = d->static_only;
        c->is_interface = c->in_hierarchy = c->is_poly = d->is_interface;
        Type bt;
        if (kind == LIB_BUILTIN && builtin_type(c->name, &bt)) {
            S->builtin_cls[bt.kind] = c; /* not importable: reached through the type */
        } else if (strcmp(d->qualified, "coil.lang.Array") == 0) {
            c->package = "coil.lang";
            array_class = c; /* not importable: reached through T[] */
        } else {
            vec_push(&S->libs, c);
        }
        cls[i] = c;
        if (strcmp(d->display, "List") == 0) S->list_cls = c;
        if (strcmp(d->display, "Set") == 0) S->set_cls = c;
        if (strcmp(d->display, "Map") == 0) S->map_cls = c;
        if (strcmp(d->display, "Iterable") == 0) S->iterable_cls = c;
        if (strcmp(d->display, "Class") == 0) S->class_cls = c;
        if (strcmp(d->display, "Object") == 0) S->object_cls = object_class = c;
        if (strcmp(d->display, "Comparable") == 0) S->comparable_cls = comparable_class = c;
        if (strcmp(d->display, "AutoCloseable") == 0) S->autocloseable_cls = c;
        if (strcmp(d->display, "CoilApplication") == 0) S->coil_app_cls = c;
        if (strcmp(d->qualified, "coil.http.Request") == 0) S->request_cls = c;
        if (strcmp(d->display, "Optional") == 0) S->optional_cls = c;
        if (strcmp(d->display, "CrudRepository") == 0) S->crud_cls = c;
        if (strcmp(d->display, "JpaRepository") == 0) S->jpa_cls = c;
        if (strcmp(d->display, "Page") == 0) S->page_cls = c;
        if (strcmp(d->display, "Sort") == 0) S->sort_cls = c;
        if (strcmp(d->display, "Pageable") == 0) S->pageable_cls = c;
        c->needs_data = defs == data_defs && (strcmp(d->display, "JdbcTemplate") == 0 || strcmp(d->display, "RowMapper") == 0 ||
                                              strcmp(d->display, "ResultSet") == 0);
        c->needs_json = defs == json_defs;
        c->needs_client = defs == client_defs || defs == test_client_defs;
        c->needs_relay = defs == relay_defs;
        if (defs == relay_defs) c->package = "coil.relay";
        c->needs_tasks = defs == task_defs;
        c->needs_websocket = defs == socket_defs;
        c->needs_concurrent = defs == concurrent_defs && strcmp(d->display, "CompletableFuture") == 0;
        if (strcmp(d->qualified, "coil.web.OncePerRequestFilter") == 0 ||
            strcmp(d->qualified, "coil.web.socket.TextWebSocketHandler") == 0) {
            c->lib_extendable = true;
        }
        c->takes_security_errors = defs == handler_defs || strcmp(d->qualified, "coil.security.HttpSecurity") == 0;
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
            SigParser sp = {S, c, d->super, NULL};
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
        if (d->is_interface) {
            /* A functional interface: one abstract method (lambdas implement it). */
            size_t abstracts = 0;
            for (size_t k = 0; k < methods.len; k++) {
                if (methods.items[k]->is_abstract) {
                    abstracts++;
                    c->sam = methods.items[k];
                }
            }
            c->is_functional = abstracts == 1;
            if (!c->is_functional) c->sam = NULL;
        }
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

/* ---- Enums and records: what they declare, written out as members ---------- */

static TypeRef *type_named(Sema *S, StrView name, Span sp) {
    TypeRef *t = ZNEW(S, TypeRef);
    t->name.parts = arena_memdup(S->arena, &name, sizeof name);
    t->name.count = 1;
    t->name.span = sp;
    t->span = sp;
    return t;
}

static Expr *new_expr(Sema *S, ExprKind k, Span sp) {
    Expr *e = ZNEW(S, Expr);
    e->kind = k;
    e->span = sp;
    return e;
}

static Stmt *new_stmt(Sema *S, StmtKind k, Span sp) {
    Stmt *s = ZNEW(S, Stmt);
    s->kind = k;
    s->span = sp;
    return s;
}

/* this.name = name; */
static Stmt *assign_component(Sema *S, StrView name, Span sp) {
    Expr *self = new_expr(S, EXPR_THIS, sp);
    Expr *target = new_expr(S, EXPR_MEMBER, sp);
    target->as.member.object = self;
    target->as.member.name = name;
    target->as.member.name_span = sp;
    Expr *value = new_expr(S, EXPR_NAME, sp);
    value->as.name = name;
    Expr *assign = new_expr(S, EXPR_ASSIGN, sp);
    assign->as.assign.target = target;
    assign->as.assign.value = value;
    Stmt *st = new_stmt(S, STMT_EXPR, sp);
    st->as.expr = assign;
    return st;
}

static bool same_typeref(const TypeRef *a, const TypeRef *b) {
    if (a->name.count != b->name.count || a->arg_count != b->arg_count || a->dims != b->dims) return false;
    for (size_t i = 0; i < a->name.count; i++) {
        if (!sv_eq(a->name.parts[i], b->name.parts[i])) return false;
    }
    for (size_t i = 0; i < a->arg_count; i++) {
        if (!same_typeref(a->args[i], b->args[i])) return false;
    }
    return true;
}

/* An enum's constants become its first fields: public static final E RED =
 * new E(args). A record's components become private final fields, with a
 * canonical constructor (or the compact one, which then assigns them) and
 * an accessor per component. */
static void desugar_class(Sema *S, ClassDecl *d) {
    Vec(Member) out = {0};
    if (d->kind == CLASS_ENUM) {
        for (size_t i = 0; i < d->constant_count; i++) {
            const EnumConstant *k = &d->constants[i];
            Member m = {0};
            m.kind = MEMBER_FIELD;
            m.modifiers = MOD_PUBLIC | MOD_STATIC | MOD_FINAL;
            m.type = type_named(S, d->name, k->span);
            m.name = k->name;
            m.name_span = k->span;
            m.span = k->span;
            Expr *init = new_expr(S, EXPR_NEW, k->span);
            init->as.new_obj.type = m.type;
            init->as.new_obj.args = k->args;
            m.init = init;
            m.constant = k;
            vec_push(&out, m);
        }
    }
    if (d->kind == CLASS_RECORD) {
        for (size_t i = 0; i < d->component_count; i++) {
            const Param *p = &d->components[i];
            Member m = {0};
            m.kind = MEMBER_FIELD;
            m.modifiers = MOD_PRIVATE | MOD_FINAL;
            m.annotations = p->annotations; /* @JsonProperty and the like, as Java passes them on */
            m.annotation_count = p->annotation_count;
            m.type = p->type;
            m.name = p->name;
            m.name_span = p->span;
            m.span = p->span;
            m.synthetic = true;
            vec_push(&out, m);
        }
    }
    bool canonical = false;
    for (size_t i = 0; i < d->member_count; i++) {
        Member m = d->members[i];
        if (d->kind == CLASS_RECORD && m.kind == MEMBER_CONSTRUCTOR) {
            if (m.compact) {
                /* Point { checks }: the parameters are the components; the
                 * fields are assigned after the body. */
                Param *ps = arena_alloc(S->arena, (d->component_count ? d->component_count : 1) * sizeof *ps);
                for (size_t k = 0; k < d->component_count; k++) {
                    ps[k] = d->components[k];
                    ps[k].annotations = NULL;
                    ps[k].annotation_count = 0;
                }
                m.params = ps;
                m.param_count = d->component_count;
                Stmt *body = m.body;
                size_t n = body->as.block.count + d->component_count;
                Stmt **items = arena_alloc(S->arena, (n ? n : 1) * sizeof *items);
                memcpy(items, body->as.block.items, body->as.block.count * sizeof *items);
                for (size_t k = 0; k < d->component_count; k++) {
                    items[body->as.block.count + k] = assign_component(S, d->components[k].name, m.name_span);
                }
                Stmt *nb = new_stmt(S, STMT_BLOCK, body->span);
                nb->as.block.items = items;
                nb->as.block.count = n;
                m.body = nb;
                canonical = true;
            } else if (m.param_count == d->component_count) {
                bool same = true;
                for (size_t k = 0; k < m.param_count && same; k++) same = same_typeref(m.params[k].type, d->components[k].type);
                if (same) canonical = true;
            }
        }
        vec_push(&out, m);
    }
    if (d->kind == CLASS_RECORD) {
        if (!canonical) {
            Member m = {0};
            m.kind = MEMBER_CONSTRUCTOR;
            m.modifiers = d->modifiers & (MOD_PUBLIC | MOD_PROTECTED | MOD_PRIVATE);
            m.name = d->name;
            m.name_span = d->name_span;
            m.span = d->name_span;
            Param *ps = arena_alloc(S->arena, (d->component_count ? d->component_count : 1) * sizeof *ps);
            Stmt **items = arena_alloc(S->arena, (d->component_count ? d->component_count : 1) * sizeof *items);
            for (size_t k = 0; k < d->component_count; k++) {
                ps[k] = d->components[k];
                ps[k].annotations = NULL;
                ps[k].annotation_count = 0;
                items[k] = assign_component(S, d->components[k].name, d->name_span);
            }
            m.params = ps;
            m.param_count = d->component_count;
            Stmt *body = new_stmt(S, STMT_BLOCK, d->name_span);
            body->as.block.items = items;
            body->as.block.count = d->component_count;
            m.body = body;
            m.synthetic = true;
            vec_push(&out, m);
        }
        for (size_t k = 0; k < d->component_count; k++) {
            const Param *p = &d->components[k];
            bool declared = false;
            for (size_t i = 0; i < d->member_count && !declared; i++) {
                declared = d->members[i].kind == MEMBER_METHOD && sv_eq(d->members[i].name, p->name) &&
                           d->members[i].param_count == 0;
            }
            if (declared) continue;
            /* public T x() { return this.x; } */
            Member m = {0};
            m.kind = MEMBER_METHOD;
            m.modifiers = MOD_PUBLIC;
            m.type = p->type;
            m.name = p->name;
            m.name_span = p->span;
            m.span = p->span;
            Expr *self = new_expr(S, EXPR_THIS, p->span);
            Expr *field = new_expr(S, EXPR_MEMBER, p->span);
            field->as.member.object = self;
            field->as.member.name = p->name;
            field->as.member.name_span = p->span;
            Stmt *ret = new_stmt(S, STMT_RETURN, p->span);
            ret->as.ret = field;
            Stmt *body = new_stmt(S, STMT_BLOCK, p->span);
            body->as.block.items = arena_memdup(S->arena, &ret, sizeof ret);
            body->as.block.count = 1;
            m.body = body;
            m.synthetic = true;
            vec_push(&out, m);
        }
    }
    if (out.len != d->member_count) {
        d->members = arena_memdup(S->arena, out.items, out.len * sizeof *out.items);
        d->member_count = out.len;
    }
    vec_free(&out);
}

static void declare_class(Sema *S, FileScope *f, ClassDecl *d, ClassSym *outer, StrView *entry_class);
static void find_anon_classes(Sema *S, FileScope *f, ClassSym *c);

/* new X(...) { ... } in class `outer`: the class pkg.Outer$1. */
static void declare_anon(Sema *S, FileScope *f, Expr *e, ClassSym *outer) {
    ClassDecl *d = e->as.new_obj.body;
    d->name = sv_from_cstr("");
    d->extends = arena_memdup(S->arena, &e->as.new_obj.type, sizeof e->as.new_obj.type);
    d->extend_count = 1;
    ClassSym *c = ZNEW(S, ClassSym);
    unsigned n = ++outer->anon_count;
    c->name = d->name;
    c->package = f->package;
    c->outer = c->anon_scope = outer;
    c->is_anon = true;
    c->anon_expr = e;
    StrBuf b = {0};
    sb_printf(&b, "%s$%u", outer->binary ? outer->binary : outer->qualified, n);
    c->qualified = c->binary = arena_strdup(S->arena, b.data);
    sb_free(&b);
    StrBuf fl = {0};
    if (outer->flat) sb_append(&fl, outer->flat);
    else sb_append_sv(&fl, outer->name);
    sb_printf(&fl, "_coila_%u", n);
    c->flat = arena_strdup(S->arena, fl.data);
    sb_free(&fl);
    c->decl = d;
    c->file = f;
    c->src = f->unit->src;
    c->is_final = true;
    if (outer->tparam_count) {
        error(S, e->span, "anonymous classes inside generic class '%s' are not supported yet; use a lambda or a "
              "nested class", outer->qualified);
    }
    vec_push(&S->classes, c);
    find_anon_classes(S, f, c);
}

typedef struct {
    Sema *S;
    FileScope *f;
    ClassSym *outer;
} AnonWalk;

static void walk_anon_stmt(AnonWalk *w, Stmt *s);

static void walk_anon_expr(AnonWalk *w, Expr *e) {
    if (!e) return;
    switch (e->kind) {
    case EXPR_MEMBER: walk_anon_expr(w, e->as.member.object); break;
    case EXPR_CALL:
        walk_anon_expr(w, e->as.call.callee);
        for (size_t i = 0; i < e->as.call.args.count; i++) walk_anon_expr(w, e->as.call.args.items[i]);
        break;
    case EXPR_INDEX:
        walk_anon_expr(w, e->as.index.object);
        walk_anon_expr(w, e->as.index.index);
        break;
    case EXPR_NEW:
        for (size_t i = 0; i < e->as.new_obj.args.count; i++) walk_anon_expr(w, e->as.new_obj.args.items[i]);
        if (e->as.new_obj.body) declare_anon(w->S, w->f, e, w->outer);
        break;
    case EXPR_NEW_ARRAY:
        for (size_t i = 0; i < e->as.new_array.sizes.count; i++) walk_anon_expr(w, e->as.new_array.sizes.items[i]);
        walk_anon_expr(w, e->as.new_array.init);
        break;
    case EXPR_ARRAY_INIT:
        for (size_t i = 0; i < e->as.array_init.count; i++) walk_anon_expr(w, e->as.array_init.items[i]);
        break;
    case EXPR_SWITCH:
        walk_anon_expr(w, e->as.switch_->selector);
        for (size_t i = 0; i < e->as.switch_->case_count; i++) {
            for (size_t k = 0; k < e->as.switch_->cases[i].label_count; k++) {
                walk_anon_expr(w, e->as.switch_->cases[i].labels[k]);
            }
            walk_anon_stmt(w, e->as.switch_->cases[i].body);
        }
        break;
    case EXPR_UNARY: walk_anon_expr(w, e->as.unary.operand); break;
    case EXPR_BINARY:
        walk_anon_expr(w, e->as.binary.lhs);
        walk_anon_expr(w, e->as.binary.rhs);
        break;
    case EXPR_ASSIGN:
        walk_anon_expr(w, e->as.assign.target);
        if (!e->as.assign.compound) walk_anon_expr(w, e->as.assign.value);
        else walk_anon_expr(w, e->as.assign.value->kind == EXPR_BINARY ? e->as.assign.value->as.binary.rhs : NULL);
        break;
    case EXPR_INSTANCEOF: walk_anon_expr(w, e->as.instanceof_.object); break;
    case EXPR_CAST: walk_anon_expr(w, e->as.cast.operand); break;
    case EXPR_COND:
        walk_anon_expr(w, e->as.cond.cond);
        walk_anon_expr(w, e->as.cond.then);
        walk_anon_expr(w, e->as.cond.else_);
        break;
    case EXPR_LAMBDA:
        walk_anon_expr(w, e->as.lambda.expr);
        if (e->as.lambda.block) walk_anon_stmt(w, e->as.lambda.block);
        break;
    default: break;
    }
}

static void walk_anon_stmt(AnonWalk *w, Stmt *s) {
    if (!s) return;
    switch (s->kind) {
    case STMT_BLOCK:
        for (size_t i = 0; i < s->as.block.count; i++) walk_anon_stmt(w, s->as.block.items[i]);
        break;
    case STMT_VAR: walk_anon_expr(w, s->as.var.init); break;
    case STMT_EXPR: walk_anon_expr(w, s->as.expr); break;
    case STMT_IF:
        walk_anon_expr(w, s->as.if_.cond);
        walk_anon_stmt(w, s->as.if_.then_branch);
        walk_anon_stmt(w, s->as.if_.else_branch);
        break;
    case STMT_WHILE:
        walk_anon_expr(w, s->as.while_.cond);
        walk_anon_stmt(w, s->as.while_.body);
        break;
    case STMT_DO:
        walk_anon_stmt(w, s->as.do_.body);
        walk_anon_expr(w, s->as.do_.cond);
        break;
    case STMT_FOR:
        walk_anon_stmt(w, s->as.for_.init);
        walk_anon_expr(w, s->as.for_.cond);
        walk_anon_expr(w, s->as.for_.update);
        walk_anon_stmt(w, s->as.for_.body);
        break;
    case STMT_FOREACH:
        walk_anon_expr(w, s->as.foreach.iterable);
        walk_anon_stmt(w, s->as.foreach.body);
        break;
    case STMT_SWITCH:
        walk_anon_expr(w, s->as.switch_->selector);
        for (size_t i = 0; i < s->as.switch_->case_count; i++) walk_anon_stmt(w, s->as.switch_->cases[i].body);
        break;
    case STMT_LABELED: walk_anon_stmt(w, s->as.labeled.body); break;
    case STMT_YIELD: walk_anon_expr(w, s->as.yielded); break;
    case STMT_RETURN: walk_anon_expr(w, s->as.ret); break;
    case STMT_THROW: walk_anon_expr(w, s->as.thrown); break;
    case STMT_TRY:
        for (size_t i = 0; i < s->as.try_.resource_count; i++) walk_anon_stmt(w, s->as.try_.resources[i]);
        walk_anon_stmt(w, s->as.try_.body);
        for (size_t i = 0; i < s->as.try_.catch_count; i++) walk_anon_stmt(w, s->as.try_.catches[i].body);
        break;
    default: break;
    }
}

/* The anonymous classes in c's field initializers and bodies. */
static void find_anon_classes(Sema *S, FileScope *f, ClassSym *c) {
    AnonWalk w = {S, f, c};
    const ClassDecl *d = c->decl;
    for (size_t i = 0; i < d->member_count; i++) {
        const Member *m = &d->members[i];
        if (m->kind == MEMBER_FIELD) walk_anon_expr(&w, m->init);
        if (m->kind == MEMBER_METHOD || m->kind == MEMBER_CONSTRUCTOR) walk_anon_stmt(&w, m->body);
    }
}

/* A class and the classes declared inside it. */
static void declare_class(Sema *S, FileScope *f, ClassDecl *d, ClassSym *outer, StrView *entry_class) {
    const CompilationUnit *u = f->unit;
    desugar_class(S, d);
    ClassSym *c = ZNEW(S, ClassSym);
    c->name = d->name;
    c->package = f->package;
    c->outer = outer;
    StrBuf q = {0};
    if (outer) {
        sb_printf(&q, "%s." SV_FMT, outer->qualified, SV_ARG(d->name));
    } else {
        sb_printf(&q, "%s%s" SV_FMT, f->package, f->package[0] ? "." : "", SV_ARG(d->name));
    }
    c->qualified = arena_strdup(S->arena, q.data ? q.data : ""); /* "": no name, at the root */
    sb_free(&q);
    if (outer) {
        StrBuf b = {0};
        sb_printf(&b, "%s$" SV_FMT, outer->binary ? outer->binary : outer->qualified, SV_ARG(d->name));
        c->binary = arena_strdup(S->arena, b.data);
        sb_free(&b);
        StrBuf fl = {0};
        if (outer->flat) sb_append(&fl, outer->flat);
        else sb_append_sv(&fl, outer->name);
        sb_printf(&fl, "_coiln_" SV_FMT, SV_ARG(d->name));
        c->flat = arena_strdup(S->arena, fl.data);
        sb_free(&fl);
    }
    c->decl = d;
    c->file = f;
    c->src = u->src;
    c->prelude = f->prelude;
    if (c->prelude) c->display = arena_strndup(S->arena, d->name.ptr, d->name.len);
    c->is_public = (d->modifiers & MOD_PUBLIC) != 0;
    c->is_interface = d->kind == CLASS_INTERFACE;
    c->is_enum = d->kind == CLASS_ENUM;
    c->is_record = d->kind == CLASS_RECORD;
    c->is_anon = d->anonymous;
    c->is_abstract = c->is_interface || (d->modifiers & MOD_ABSTRACT);
    c->is_final = (d->modifiers & MOD_FINAL) != 0 || c->is_enum || c->is_record;
    const char *kind = c->is_interface ? "an interface" : c->is_enum ? "an enum" : c->is_record ? "a record" : "a class";
    if (c->is_interface && (d->modifiers & MOD_FINAL)) error(S, d->name_span, "an interface cannot be 'final'");
    if ((c->is_enum || c->is_record) && (d->modifiers & MOD_ABSTRACT)) {
        error(S, d->name_span, "%s cannot be 'abstract'", kind);
    }
    if (!c->is_interface && (d->modifiers & MOD_ABSTRACT) && (d->modifiers & MOD_FINAL)) {
        error(S, d->name_span, "a class cannot be both 'abstract' and 'final'");
    }
    if (d->modifiers & MOD_DEFAULT) error(S, d->name_span, "%s cannot be 'default'", kind);
    if (d->modifiers & MOD_SYNCHRONIZED) error(S, d->name_span, "%s cannot be 'synchronized'", kind);
    if (c->is_enum && d->tparam_count) error(S, d->name_span, "an enum cannot have type parameters");
    if (d->tparam_count && !c->is_enum) {
        if (d->tparam_count > 8) error(S, d->name_span, "a class can have at most 8 type parameters");
        c->tparam_count = d->tparam_count > 8 ? 8 : (unsigned)d->tparam_count;
        const char **names = arena_alloc(S->arena, c->tparam_count * sizeof *names);
        for (unsigned k = 0; k < c->tparam_count; k++) {
            names[k] = arena_strndup(S->arena, d->tparams[k].name.ptr, d->tparams[k].name.len);
            for (unsigned j = 0; j < k; j++) {
                if (strcmp(names[j], names[k]) == 0) {
                    error(S, d->tparams[k].span, "duplicate type parameter '%s'", names[k]);
                }
            }
        }
        c->tparams = names;
    }

    Type bt;
    if (builtin_type(d->name, &bt)) {
        error(S, d->name_span, "class name '" SV_FMT "' clashes with the builtin type", SV_ARG(d->name));
    }
    if (!outer) {
        if (d->modifiers & MOD_STATIC) error(S, d->name_span, "%s cannot be 'static'", kind);
        if (d->modifiers & (MOD_PRIVATE | MOD_PROTECTED)) {
            error(S, d->name_span, "a top-level %s cannot be private or protected",
                  c->is_interface ? "interface" : c->is_enum ? "enum" : c->is_record ? "record" : "class");
        }
        if (c->is_public && !f->prelude && !sv_eq(d->name, f->stem)) {
            error(S, d->name_span, "public %s '" SV_FMT "' must be declared in a file named '" SV_FMT ".cl'",
                  c->is_interface ? "interface" : c->is_enum ? "enum" : c->is_record ? "record" : "class",
                  SV_ARG(d->name), SV_ARG(d->name));
        }
    } else if (d->kind == CLASS_PLAIN && !(d->modifiers & MOD_STATIC) && !outer->is_interface) {
        /* An inner class: its objects keep the outer object they are created with. */
        c->is_inner = true;
        for (const ClassSym *o = outer; o; o = o->is_inner ? o->outer : NULL) {
            if (o->tparam_count) {
                error(S, d->name_span, "an inner class cannot be declared in generic class '%s'; make it 'static "
                      "class " SV_FMT "' and pass it what it needs", o->qualified, SV_ARG(d->name));
                break;
            }
        }
    }
    if (outer) {
        for (ClassSym *o = outer; o; o = o->outer) {
            if (sv_eq(o->name, d->name)) {
                error(S, d->name_span, "'" SV_FMT "' is already the name of a class it is declared in", SV_ARG(d->name));
                break;
            }
        }
    }
    ClassSym *dup = find_class(S, c->qualified);
    if (dup && dup->decl) {
        error(S, d->name_span, "duplicate class '%s' (also declared in %s/%s)", c->qualified,
              dup->file->is_test ? "test" : "src", dup->file->rel_path);
        return;
    }
    c->is_test = f->is_test;
    vec_push(&S->classes, c);

    if (!outer && entry_class->ptr && sv_eq(*entry_class, d->name)) {
        if (S->entry) {
            error(S, u->header_span, "multiple entry classes ('%s' is already the entry)", S->entry->qualified);
        } else {
            S->entry = c;
        }
        entry_class->ptr = NULL;
    }
    for (size_t i = 0; i < d->member_count; i++) {
        if (d->members[i].kind == MEMBER_CLASS) declare_class(S, f, d->members[i].nested, c, entry_class);
    }
    find_anon_classes(S, f, c);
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
        error(S, start_of_file(), "source files must be inside a package directory under %s/", f->is_test ? "test" : "src");
    } else if (f->prelude) {
        /* coil.lang itself */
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
                error(S, h->span, "package '%s' does not match the file's directory '%s/%s'",
                      declared, f->is_test ? "test" : "src", slash ? arena_strndup(S->arena, f->rel_path, (size_t)(slash - f->rel_path)) : "");
            }
        }
    }

    for (size_t i = 0; i < u->class_count; i++) declare_class(S, f, &u->classes[i], NULL, &entry_class);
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
        if (c->library != LIB_NONE && strncmp(q, "coil.test.", 10) == 0 && !f->is_test) {
            error(S, imp->name.span, "'%s' is only for tests: files under the project's test/ directory", q);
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

/* Pass 2b: the bounds of a class's type parameters. */
static Type *resolve_bounds(Sema *S, const TypeParam *tp, size_t n, unsigned **counts) {
    Type **out = arena_alloc(S->arena, n * sizeof *out);
    *counts = arena_alloc(S->arena, n * sizeof **counts);
    for (size_t i = 0; i < n; i++) {
        (*counts)[i] = (unsigned)tp[i].bound_count;
        out[i] = tp[i].bound_count ? arena_alloc(S->arena, tp[i].bound_count * sizeof **out) : NULL;
        for (size_t k = 0; k < tp[i].bound_count; k++) {
            Type b = resolve_type(S, tp[i].bounds[k]);
            if (b.kind != TY_ERROR && b.kind != TY_OBJECT) {
                error(S, tp[i].bounds[k]->span, "a type parameter's bound must be a class or interface, not '%s'",
                      type_name(b));
                b = ty(TY_ERROR);
            }
            out[i][k] = b;
        }
    }
    return (Type *)out;
}

static void resolve_class_bounds(Sema *S, ClassSym *c) {
    S->file = c->file;
    S->cls = c;
    S->tp_method = NULL;
    if (!c->tparam_count) return;
    c->tbounds = (Type **)resolve_bounds(S, c->decl->tparams, c->tparam_count, &c->tbound_counts);
}

/* Pass 2c: a class's superclass and interfaces. */
static void resolve_headers(Sema *S, ClassSym *c) {
    S->file = c->file;
    S->cls = c;
    S->tp_method = NULL;
    if (c->is_anon && c->decl->extend_count == 1) {
        /* new X() { ... }: X is its superclass, or the interface it implements. */
        ClassDecl *ad = (ClassDecl *)c->decl;
        if (ad->extends[0]->diamond) {
            error(S, ad->extends[0]->span, "'<>' cannot be used with an anonymous class; write the type arguments");
            ad->extend_count = 0;
        } else {
            size_t errors = S->diag->errors;
            Type t = resolve_type(S, ad->extends[0]);
            if (t.kind == TY_OBJECT && t.cls->is_interface) {
                ad->implements = ad->extends;
                ad->implement_count = 1;
                ad->extend_count = 0;
            } else if (S->diag->errors != errors) {
                ad->extend_count = 0; /* reported */
            }
        }
    }
    const ClassDecl *d = c->decl;
    Vec(Type) sup = {0}, lib_bases = {0};
    size_t nsuper = 0;
    for (size_t i = 0; i < d->extend_count; i++) {
        const TypeRef *ext = d->extends[i];
        Type t = resolve_type(S, ext);
        bool twice = false;
        for (size_t k = 0; k < nsuper; k++) twice = twice || (t.kind == TY_OBJECT && sup.items[k].cls == t.cls);
        if (t.kind == TY_OBJECT && t.cls == S->object_cls) {
            /* extends Object: what every class does */
        } else if (twice) {
            error(S, ext->span, "repeated superclass '%s'", class_label(t.cls));
        } else if (t.kind == TY_OBJECT && t.cls->lib_extendable && !c->is_interface) {
            /* An abstract library class (OncePerRequestFilter): in C++ an interface with code. */
            vec_push(&lib_bases, t);
        } else if (t.kind == TY_OBJECT && t.cls->library != LIB_NONE) {
            error(S, ext->span, "cannot extend library class '%s'", class_label(t.cls));
        } else if (t.kind == TY_OBJECT && t.cls->is_interface) {
            error(S, ext->span, "cannot extend interface '%s'; use 'implements'", t.cls->qualified);
        } else if (t.kind == TY_OBJECT && t.cls->is_final) {
            error(S, ext->span, "cannot extend final class '%s'", t.cls->qualified);
        } else if (t.kind == TY_OBJECT && t.cls == c) {
            error(S, ext->span, "class '%s' cannot extend itself", c->qualified);
        } else if (t.kind == TY_OBJECT) {
            vec_push(&sup, t);
            nsuper++;
        } else if (t.kind != TY_ERROR) {
            error(S, ext->span, "'%s' cannot be extended", type_name(t));
        }
    }
    for (size_t i = 0; i < d->implement_count; i++) {
        Type t = resolve_type(S, d->implements[i]);
        if (t.kind == TY_ERROR) continue;
        if (t.kind != TY_OBJECT || !t.cls->is_interface) {
            error(S, d->implements[i]->span, "'%s' is not an interface; %s", type_name(t),
                  c->is_interface ? "an interface can only extend interfaces" : "a class implements interfaces");
            continue;
        }
        if (t.cls == c) {
            error(S, d->implements[i]->span, "interface '%s' cannot extend itself", c->qualified);
            continue;
        }
        bool dup = false;
        for (size_t k = nsuper; k < sup.len && !dup; k++) dup = sup.items[k].cls == t.cls;
        if (dup) {
            error(S, d->implements[i]->span, "repeated interface '%s'", class_label(t.cls));
            continue;
        }
        vec_push(&sup, t);
    }
    for (size_t i = 0; i < lib_bases.len; i++) vec_push(&sup, lib_bases.items[i]);
    vec_free(&lib_bases);
    c->supers = sup.len ? arena_memdup(S->arena, sup.items, sup.len * sizeof *sup.items) : NULL;
    c->super_count = sup.len;
    c->superclass = nsuper ? &c->supers[0] : NULL;
    c->superclass_count = nsuper;
    if (c->superclass && c->superclass->cls->is_inner) {
        /* It shares the outer object its superclass keeps. */
        ClassSym *sc = c->superclass->cls;
        if (c->is_anon) {
            error(S, d->extends[0]->span, "an anonymous class cannot extend inner class '%s'; make '%s' static, or "
                  "extend it with an inner class of '%s'", sc->qualified, sc->qualified, sc->outer->qualified);
        } else if (!c->is_inner || c->outer != sc->outer) {
            error(S, d->extends[0]->span, "only an inner class of '%s' can extend inner class '%s'",
                  sc->outer->qualified, sc->qualified);
        }
    }
    for (size_t i = 0; i < sup.len; i++) {
        if (sup.items[i].cls->library == LIB_NONE) sup.items[i].cls->has_subclasses = true;
    }
    vec_free(&sup);
}

/* Inheritance must not loop: class A extends B, B extends A. */
static bool find_cycle(Sema *S, ClassSym *c) {
    if (c->library != LIB_NONE || c->cycle_visit == 2) return false;
    if (c->cycle_visit == 1) return true;
    c->cycle_visit = 1;
    for (size_t i = 0; i < c->super_count; i++) {
        if (find_cycle(S, c->supers[i].cls)) {
            if (c->cycle_visit == 1) {
                error_in(S, c->file, c->decl->name_span, "cyclic inheritance involving '%s'", c->qualified);
                c->super_count = c->superclass_count = 0;
                c->superclass = NULL;
                c->cycle_visit = 2;
            }
            return false;
        }
    }
    c->cycle_visit = 2;
    return false;
}

/* Pass 2d: which classes are exception classes. Only those can extend
 * several classes (C++ virtual bases hold what the superclasses share). */
static void check_throwable(Sema *S, ClassSym *c) {
    Type up;
    c->is_throwable = !c->is_interface && as_super(ty_cls(TY_OBJECT, c), S->throwable_cls, &up);
    if (c->is_throwable && c->tparam_count) {
        error_in(S, c->file, c->decl->name_span, "exception class '%s' cannot be generic", c->qualified);
    }
    for (size_t i = 1; i < c->superclass_count; i++) {
        if (as_super(c->supers[0], S->throwable_cls, &up) && as_super(c->supers[i], S->throwable_cls, &up)) continue;
        const TypeRef *ext = c->decl->extends[i];
        error_in(S, c->file, ext->span,
                 "only exception classes can extend several classes; use 'implements' for interfaces");
        c->superclass_count = c->super_count = 1;
    }
}

/* Resolves an annotation. Returns the library kind, or LIB_NONE after an error. */
static LibraryKind resolve_annotation(Sema *S, const Annotation *a) {
    ClassSym *c = lookup_qualname_class(S, &a->name);
    const char *name = qualname_str(S, &a->name);
    if (!c) {
        const char *hint = NULL;
        if (strcmp(name, "Logger") == 0 || strcmp(name, "Getter") == 0 || strcmp(name, "Setter") == 0) {
            hint = "coil.";
        }
        for (size_t i = 0; i < sizeof annotation_defs / sizeof annotation_defs[0] && !hint; i++) {
            const char *q = annotation_defs[i].qualified, *simple = strrchr(q, '.') + 1;
            if (strncmp(q, "coil.test.", 10) == 0 && !S->file->is_test) continue;
            if (strcmp(simple, name) == 0) hint = arena_strndup(S->arena, q, (size_t)(simple - q));
        }
        if (hint) {
            error(S, a->span, "cannot find annotation '@%s' (missing 'import %s%s;'?)", name, hint, name);
        } else {
            error(S, a->span, "cannot find annotation '@%s'", name);
        }
        return LIB_NONE;
    }
    if (c->library == LIB_NONE || c->library == LIB_ACCESS_LEVEL || c->library == LIB_GENERATION_TYPE ||
        c->library == LIB_UTIL || c->library == LIB_BUILTIN) {
        error(S, a->span, "'%s' is not an annotation", c->qualified);
        return LIB_NONE;
    }
    for (size_t i = 0; i < a->arg_count; i++) {
        const AnnotationArg *arg = &a->args[i];
        if (!arg->nested && !arg->is_list) continue;
        if (c->library == LIB_PAGEABLE_DEFAULT && !arg->nested) continue; /* fold_page_defaults */
        if (c->library == LIB_OVERRIDES) continue; /* fold_overrides */
        bool takes = c->library == LIB_RELATION ? sv_eq_cstr(arg->name, "cascade")
                     : c->library == LIB_TABLE  ? sv_eq_cstr(arg->name, "uniqueConstraints") || sv_eq_cstr(arg->name, "indexes")
                     : c->library == LIB_UNIQUE_CONSTRAINT
                         ? sv_eq_cstr(arg->name, "columnNames") && arg->is_list
                         : sv_eq_cstr(arg->name, "joinColumns") || sv_eq_cstr(arg->name, "inverseJoinColumns") ||
                               sv_eq_cstr(arg->name, "uniqueConstraints");
        if ((c->library == LIB_JSON_ALIAS || c->library == LIB_METHOD_SECURITY || c->library == LIB_CROSS_ORIGIN ||
             c->library == LIB_EXCEPTION_HANDLER || c->library == LIB_PROFILE || c->library == LIB_RETRYABLE ||
             c->library == LIB_BOOT_TEST || c->library == LIB_ACTIVE_PROFILES) &&
            arg->is_list) {
            continue;
        }
        if (takes && (c->library == LIB_RELATION || c->library == LIB_JOIN_TABLE || c->library == LIB_TABLE ||
                      c->library == LIB_UNIQUE_CONSTRAINT)) {
            continue;
        }
        error(S, arg->span, "@%s takes no %s here", name, arg->nested ? "annotation" : "list");
        return LIB_NONE;
    }
    return c->library;
}

/* The simple name of an annotation's class ("Get" for @coil.web.httpMethod.Get). */
static StrView annotation_simple(const Annotation *a) { return a->name.parts[a->name.count - 1]; }

/* Collects a constraint or @Valid. */
static void add_check(Sema *S, Checks *ck, const Annotation *a, LibraryKind k) {
    if (k == LIB_VALID) {
        if (ck->valid_ann) error(S, a->span, "duplicate annotation '@%s'", qualname_str(S, &a->name));
        if (a->arg_count) {
            error(S, a->span, "@%s takes no arguments: validation groups are not supported", qualname_str(S, &a->name));
        }
        ck->valid_ann = a;
        return;
    }
    const Annotation **n = arena_alloc(S->arena, (ck->ann_count + 1) * sizeof *n);
    if (ck->ann_count) memcpy(n, ck->anns, ck->ann_count * sizeof *n);
    n[ck->ann_count++] = a;
    ck->anns = n;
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
            if (c->is_record && fields[i]->decl->synthetic && m->kind == MEMBER_METHOD && m->param_count == 0) {
                fields[i]->renamed = true; /* a component and its accessor: x and x() */
                continue;
            }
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
    ms->decl = m;
    ms->owner = c;
    if (m->tparam_count) {
        if (m->tparam_count > 8) error(S, m->name_span, "a method can have at most 8 type parameters");
        ms->tparam_count = m->tparam_count > 8 ? 8 : (unsigned)m->tparam_count;
        const char **names = arena_alloc(S->arena, ms->tparam_count * sizeof *names);
        for (unsigned k = 0; k < ms->tparam_count; k++) {
            names[k] = arena_strndup(S->arena, m->tparams[k].name.ptr, m->tparams[k].name.len);
        }
        ms->tparams = names;
        S->tp_method = ms;
        ms->tbounds = (Type **)resolve_bounds(S, m->tparams, ms->tparam_count, &ms->tbound_counts);
    }
    if (m->kind == MEMBER_CONSTRUCTOR) {
        /* A generic class's constructor "returns" it, so new Box<>(x) infers like a generic method. */
        ms->ret = c->tparam_count ? self_type(c) : ty(TY_VOID);
    } else {
        ms->ret = m->type ? resolve_type(S, m->type) : ty(TY_VOID);
    }
    ms->modifiers = m->modifiers;
    ms->param_count = m->param_count;
    ms->params = m->param_count ? arena_alloc(S->arena, m->param_count * sizeof *ms->params) : NULL;
    for (size_t k = 0; k < m->param_count; k++) {
        const Param *p = &m->params[k];
        for (size_t a = 0; a < p->annotation_count; a++) {
            const Annotation *an = &p->annotations[a];
            LibraryKind lk = resolve_annotation(S, an);
            if (lk == LIB_WEB_PARAM || lk == LIB_AUTH_PRINCIPAL || lk == LIB_PAGEABLE_DEFAULT) {
                if (!ms->param_anns) {
                    ms->param_anns = arena_alloc(S->arena, m->param_count * sizeof *ms->param_anns);
                    for (size_t j = 0; j < m->param_count; j++) ms->param_anns[j] = NULL;
                }
                if (ms->param_anns[k]) {
                    error(S, an->span, "a parameter takes only one of @PathVariable, @RequestParam, @RequestPart, "
                                       "@RequestHeader, @RequestBody and @AuthenticationPrincipal");
                } else {
                    ms->param_anns[k] = an;
                }
            } else if ((lk == LIB_CONSTRAINT || lk == LIB_VALID) && m->kind == MEMBER_METHOD &&
                       !(m->modifiers & MOD_STATIC) && m->body) {
                if (!ms->param_checks) ms->param_checks = zalloc(S, m->param_count * sizeof *ms->param_checks);
                add_check(S, &ms->param_checks[k], an, lk);
            } else if (lk == LIB_CONSTRAINT || lk == LIB_VALID) {
                error(S, an->span, "@%s on a parameter is only checked for methods with a body that are not static",
                      qualname_str(S, &an->name));
            } else if (lk == LIB_PARAM && m->kind == MEMBER_METHOD && c->is_interface) {
                if (!ms->query_params) ms->query_params = zalloc(S, m->param_count * sizeof *ms->query_params);
                if (ms->query_params[k]) error(S, an->span, "duplicate annotation '@%s'", qualname_str(S, &an->name));
                ms->query_params[k] = an;
            } else if (lk == LIB_PARAM) {
                error(S, an->span, "@%s is only allowed on a parameter of a repository method",
                      qualname_str(S, &an->name));
            } else if (lk == LIB_QUALIFIER || lk == LIB_VALUE) {
                /* The container's: checked once constructors are chosen (prepare_injection). */
                if (!ms->wires) ms->wires = zalloc(S, m->param_count * sizeof *ms->wires);
                const Annotation **slot = lk == LIB_QUALIFIER ? &ms->wires[k].qualifier_ann : &ms->wires[k].value_ann;
                if (*slot) error(S, an->span, "duplicate annotation '@%s'", qualname_str(S, &an->name));
                *slot = an;
            } else if (lk != LIB_NONE) {
                error(S, an->span, "annotation '@%s' cannot be used on a parameter", qualname_str(S, &an->name));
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
    ms->throws = m->throws_count ? arena_alloc(S->arena, m->throws_count * sizeof *ms->throws) : NULL;
    for (size_t k = 0; k < m->throws_count; k++) {
        Type t = resolve_type(S, m->throws[k]);
        if (t.kind == TY_ERROR) continue;
        if (t.kind != TY_OBJECT || !t.cls->is_throwable) {
            error(S, m->throws[k]->span, "'throws' needs an exception class (a subclass of Throwable), not '%s'",
                  type_name(t));
            continue;
        }
        ms->throws[ms->throws_count++] = t;
    }
    S->tp_method = NULL;
    return ms;
}

static bool type_mentions_class_param(Type t, const ClassSym *c) {
    for (unsigned i = 0; i < c->tparam_count; i++) {
        if (mentions(t, c, NULL, i)) return true;
    }
    return false;
}

/* Where a method may lack a body, and the modifiers interface and abstract
 * methods allow. Sets is_abstract / is_default and the implied modifiers. */
static void check_method_shape(Sema *S, ClassSym *c, MethodSym *ms, const Member *m) {
    unsigned mods = m->modifiers;
    const char *n = signature(S, ms);
    if (c->is_interface) {
        if (mods & MOD_PROTECTED) error(S, m->name_span, "interface method '%s' cannot be protected", n);
        if (mods & MOD_FINAL) error(S, m->name_span, "interface method '%s' cannot be final", n);
        if (!(mods & MOD_PRIVATE)) ms->modifiers |= MOD_PUBLIC;
        if ((mods & MOD_DEFAULT) && (mods & (MOD_STATIC | MOD_PRIVATE | MOD_ABSTRACT))) {
            error(S, m->name_span, "a default method cannot also be static, private or abstract");
        }
        if (!m->body) {
            if (mods & (MOD_STATIC | MOD_PRIVATE | MOD_DEFAULT)) {
                error(S, m->name_span, "%s interface method '%s' needs a body",
                      mods & MOD_STATIC ? "static" : mods & MOD_PRIVATE ? "private" : "default", n);
            } else {
                ms->is_abstract = true;
            }
        } else if (!(mods & (MOD_STATIC | MOD_PRIVATE | MOD_DEFAULT))) {
            error(S, m->name_span, "interface method '%s' has a body; declare it 'default' (or static)", n);
        } else {
            ms->is_default = (mods & MOD_DEFAULT) != 0;
        }
    } else {
        if (mods & MOD_DEFAULT) error(S, m->name_span, "'default' is only allowed on interface methods");
        if (mods & MOD_ABSTRACT) {
            if (m->body) {
                error(S, m->name_span, "abstract method '%s' cannot have a body", n);
            } else if (!c->is_abstract) {
                error(S, m->name_span, "class '%s' must be declared abstract to have abstract method '%s'",
                      c->qualified, n);
            }
            if (mods & (MOD_STATIC | MOD_PRIVATE | MOD_FINAL)) {
                error(S, m->name_span, "abstract method '%s' cannot be static, private or final", n);
            }
            ms->is_abstract = true;
        } else if (!m->body) {
            error(S, m->name_span, "method '%s' needs a body, or declare it abstract", n);
            ms->is_abstract = true;
        }
    }
    if (ms->is_abstract && ms->tparam_count) {
        error(S, m->name_span, "abstract generic methods are not supported yet: '%s'", n);
    }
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
            if (setter && ((f->modifiers & MOD_FINAL) || f->autowired || f->shared)) {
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
        } else if (sv_eq_cstr(m->name, "equals") && m->param_count == 1 && is_object_type(m->params[0])) {
            slot = &equals, want = ty(TY_BOOL), sig = "Boolean equals(Object)";
            c->user_equals = true;
        } else if (sv_eq_cstr(m->name, "equals") && m->param_count == 1 && m->params[0].kind == TY_OBJECT &&
                   m->params[0].cls == c && !c->in_hierarchy) {
            slot = &equals, want = ty(TY_BOOL), sig = "Boolean equals(...)"; /* Coil before Object: equals(C) */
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
    /* A subclass inherits them; an interface's come from Object. */
    if (c->superclass || c->is_interface) {
        c->to_string = to_string;
        c->hash_code = hash_code;
        return;
    }
    if (!to_string) {
        to_string = new_method(S, c, "toString", MK_TO_STRING, ty(TY_STRING), MOD_PUBLIC, 0);
        vec_push(methods, to_string);
    }
    if (!equals) {
        equals = new_method(S, c, "equals", MK_EQUALS, ty(TY_BOOL), MOD_PUBLIC, 1);
        equals->params[0] = ty_cls(TY_OBJECT, S->object_cls);
        vec_push(methods, equals);
    }
    if (!hash_code) {
        hash_code = new_method(S, c, "hashCode", MK_HASH_CODE, ty(TY_INT), MOD_PUBLIC, 0);
        vec_push(methods, hash_code);
    }
    c->to_string = to_string;
    c->hash_code = hash_code;
}

/* values(), valueOf(String), name(), ordinal() and compareTo(E) of an enum,
 * and its constants in order. */
static void add_enum_methods(Sema *S, ClassSym *c, FieldVec *fields, MethodVec *methods) {
    Vec(FieldSym *) constants = {0};
    for (size_t i = 0; i < fields->len; i++) {
        if (fields->items[i]->enum_constant) vec_push(&constants, fields->items[i]);
    }
    c->constants = arena_memdup(S->arena, constants.items, constants.len * sizeof *constants.items);
    c->constant_count = constants.len;
    vec_free(&constants);
    Type self = ty_cls(TY_OBJECT, c);
    static const struct {
        const char *name;
        MethodKind kind;
        bool is_static;
        size_t params;
    } implicit[] = {
        {"values", MK_ENUM_VALUES, true, 0}, {"valueOf", MK_ENUM_VALUE_OF, true, 1},
        {"name", MK_ENUM_NAME, false, 0},    {"ordinal", MK_ENUM_ORDINAL, false, 0},
        {"compareTo", MK_ENUM_COMPARE, false, 1},
    };
    for (size_t i = 0; i < sizeof implicit / sizeof implicit[0]; i++) {
        MethodSym *declared = NULL;
        for (size_t k = 0; k < methods->len && !declared; k++) {
            if (sv_eq_cstr(methods->items[k]->name, implicit[i].name) &&
                methods->items[k]->param_count == implicit[i].params) {
                declared = methods->items[k];
            }
        }
        if (declared) {
            error(S, declared->decl->name_span, "an enum already has the method '%s'; it cannot declare it",
                  signature(S, declared));
            continue;
        }
        Type ret = implicit[i].kind == MK_ENUM_VALUES  ? array_of(self)
                   : implicit[i].kind == MK_ENUM_NAME  ? ty(TY_STRING)
                   : implicit[i].kind == MK_ENUM_VALUE_OF ? self
                                                       : ty(TY_INT);
        MethodSym *m = new_method(S, c, implicit[i].name, implicit[i].kind, ret,
                                  MOD_PUBLIC | MOD_FINAL | (implicit[i].is_static ? MOD_STATIC : 0), implicit[i].params);
        if (implicit[i].kind == MK_ENUM_VALUE_OF) m->params[0] = ty(TY_STRING);
        if (implicit[i].kind == MK_ENUM_COMPARE) m->params[0] = self;
        vec_push(methods, m);
    }
}

/* Classes whose objects the container creates, and repositories, which the
 * compiler implements. */
static bool is_bean_class(const ClassSym *c) { return c->is_application || c->is_component || c->is_repository; }

static bool needs_component(Sema *S, const ClassSym *c, const Annotation *a, const char *what) {
    if (is_bean_class(c)) return true;
    error(S, a->span,
          "@%s is only supported in a component: an @Application, @Component, @Service, @Repository or "
          "@RestController class (%s)",
          qualname_str(S, &a->name), what);
    return false;
}

static bool is_builtin_kind(Type t) {
    return t.kind == TY_BOOL || t.kind == TY_INT || t.kind == TY_FLOAT || t.kind == TY_DOUBLE ||
           t.kind == TY_CHAR || t.kind == TY_STRING;
}

/* Types @Value can convert a property to. */
static bool value_type_ok(Sema *S, Type t) {
    switch (t.kind) {
    case TY_STRING: case TY_INT: case TY_DOUBLE: case TY_FLOAT: case TY_BOOL: case TY_CHAR: case TY_ERROR: return true;
    case TY_OBJECT:
        if (t.cls->is_enum) return true; /* by a constant's name */
        return (t.cls == S->list_cls || t.cls == S->set_cls) && t.nargs == 1 &&
               (t.args[0].kind != TY_OBJECT || t.args[0].cls->is_enum);
    default: return false;
    }
}

/* What a @RequestBody can be read into from JSON: builtins, project classes
 * (not beans: those belong to the container), and List / Set / Map of those. */
static bool json_body_type_ok(Sema *S, Type t, int depth) {
    if (depth > 16) return false;
    switch (t.kind) {
    case TY_STRING: case TY_INT: case TY_DOUBLE: case TY_FLOAT: case TY_BOOL: case TY_CHAR: case TY_ERROR: return true;
    case TY_OBJECT:
        if (t.cls == S->list_cls || t.cls == S->set_cls || t.cls == array_class) {
            return t.nargs == 1 && json_body_type_ok(S, t.args[0], depth + 1);
        }
        if (t.cls == S->map_cls) {
            return t.nargs == 2 && t.args[0].kind != TY_OBJECT && json_body_type_ok(S, t.args[0], depth + 1) &&
                   json_body_type_ok(S, t.args[1], depth + 1);
        }
        static const char *const values[] = {"Object", "Date", "DateTime", "Instant", "Duration", "UUID",
                                             "JsonNode", "ObjectNode", "ArrayNode"};
        for (size_t i = 0; t.cls->library != LIB_NONE && i < sizeof values / sizeof *values; i++) {
            if (sv_eq_cstr(t.cls->name, values[i])) return true;
        }
        return t.cls->library == LIB_NONE && !t.cls->is_component && !t.cls->is_application;
    default: return false;
    }
}

static void check_value_field(Sema *S, ClassSym *c, FieldSym *f, const Annotation *a) {
    f->value_ann = a;
    if (!needs_component(S, c, a, "its bean receives the values")) {
        f->value_ann = NULL;
        return;
    }
    if (a->arg_count != 1 || (a->args[0].name.len && !sv_eq_cstr(a->args[0].name, "value"))) {
        error(S, a->span, "@Value takes one argument: a property expression such as \"${server.port}\"");
        f->value_ann = NULL;
    } else if (f->modifiers & MOD_STATIC) {
        error(S, a->span, "@Value cannot be used on a static field");
        f->value_ann = NULL;
    } else if (f->modifiers & MOD_FINAL) {
        error(S, a->span, "@Value cannot be used on a final field");
        f->value_ann = NULL;
    } else if (!value_type_ok(S, f->type)) {
        error(S, f->decl->type->span,
              "@Value cannot convert to '%s'; use String, Int, Double, Float, Boolean, Char, or a List or Set of those",
              type_name(f->type));
        f->value_ann = NULL;
    }
}

static bool check_lifecycle(Sema *S, ClassSym *c, MethodSym *m, const Annotation *a) {
    const char *an = qualname_str(S, &a->name);
    if (!needs_component(S, c, a, "it is called on its bean")) return false;
    bool ok = true;
    if (a->arg_count) {
        error(S, a->span, "@%s takes no arguments", an);
        ok = false;
    }
    if (m->modifiers & MOD_STATIC) {
        error(S, m->decl->name_span, "@%s method '" SV_FMT "' must not be static", an, SV_ARG(m->name));
        ok = false;
    }
    if (m->param_count) {
        error(S, m->decl->name_span, "@%s method '" SV_FMT "' must have no parameters", an, SV_ARG(m->name));
        ok = false;
    }
    return ok;
}

/* A @Scheduled method. Spring runs one that returns a value, too. */
static bool check_scheduled(Sema *S, ClassSym *c, const MethodSym *m, const Annotation *a) {
    if (!needs_component(S, c, a, "it is called on its bean")) return false;
    if ((m->modifiers & MOD_STATIC) || m->is_abstract) {
        error(S, m->decl->name_span, "@Scheduled method '" SV_FMT "' must not be %s", SV_ARG(m->name),
              m->is_abstract ? "abstract" : "static");
        return false;
    }
    if (m->param_count) {
        error(S, m->decl->name_span, "@Scheduled method '" SV_FMT "' must have no parameters", SV_ARG(m->name));
        return false;
    }
    return true;
}

/* An @Async method: its caller gets nothing, or a future. */
static bool check_async(Sema *S, const ClassSym *c, const MethodSym *m, const Annotation *a, bool other) {
    if (!needs_component(S, c, a, "the container gives it the threads")) return false;
    if ((m->modifiers & MOD_STATIC) || m->is_abstract) {
        error(S, m->decl->name_span, "@Async method '" SV_FMT "' must not be %s", SV_ARG(m->name),
              m->is_abstract ? "abstract" : "static");
        return false;
    }
    if (other) {
        error(S, a->span, "@Async cannot be used on a handler, @ExceptionHandler, @Bean, @PostConstruct or "
              "@PreDestroy method");
        return false;
    }
    bool future = m->ret.kind == TY_OBJECT && m->ret.cls->needs_concurrent;
    if (m->ret.kind != TY_VOID && m->ret.kind != TY_ERROR && !future) {
        error(S, m->decl->name_span, "@Async method '" SV_FMT "' must return void or CompletableFuture<T>, not '%s'",
              SV_ARG(m->name), type_name(m->ret));
        return false;
    }
    return true;
}

/* @Retryable, @Recover: on a component's methods, as Spring has it. */
static bool check_retry(Sema *S, const ClassSym *c, const MethodSym *m, const Annotation *a) {
    if (!needs_component(S, c, a, "as in Spring")) return false;
    if ((m->modifiers & MOD_STATIC) || m->is_abstract) {
        error(S, a->span, "@%s method '" SV_FMT "' must not be %s", qualname_str(S, &a->name), SV_ARG(m->name),
              m->is_abstract ? "abstract" : "static");
        return false;
    }
    return true;
}

/* @Transactional on a class, or on its method m. Repository methods are
 * atomic without it; there it is accepted as in Spring, and does nothing. */
static bool check_transactional(Sema *S, const ClassSym *c, const MethodSym *m, const Annotation *a) {
    Type up;
    if (c->is_interface && as_super(self_type((ClassSym *)c), S->crud_cls, &up)) return false;
    if (!needs_component(S, c, a, "the container gives it the database")) return false;
    if (m && ((m->modifiers & MOD_STATIC) || m->is_abstract)) {
        error(S, a->span, "@%s method '" SV_FMT "' must not be %s", qualname_str(S, &a->name), SV_ARG(m->name),
              m->is_abstract ? "abstract" : "static");
        return false;
    }
    return true;
}

/* @PreAuthorize, @Secured, @RolesAllowed: on a component's methods, as
 * Spring's proxies check them. */
static bool is_post_authorize(const Annotation *a) {
    return sv_eq_cstr(a->name.parts[a->name.count - 1], "PostAuthorize");
}

static bool check_method_security(Sema *S, const ClassSym *c, const MethodSym *m, const Annotation *a) {
    if (!needs_component(S, c, a, "the container checks its callers")) return false;
    if (m && ((m->modifiers & MOD_STATIC) || m->is_abstract)) {
        error(S, a->span, "@%s method '" SV_FMT "' must not be %s", qualname_str(S, &a->name), SV_ARG(m->name),
              m->is_abstract ? "abstract" : "static");
        return false;
    }
    return true;
}

/* @Test and the methods around tests, as JUnit checks them. */
static void check_test_method(Sema *S, const ClassSym *c, MethodSym *m, const Annotation *a) {
    static const char *const names[] = {"Test", "BeforeEach", "AfterEach", "BeforeAll", "AfterAll"};
    const char *an = arena_strndup(S->arena, annotation_simple(a).ptr, annotation_simple(a).len);
    TestRole role = TEST_NONE;
    for (int i = 0; i < 5; i++) role = strcmp(an, names[i]) == 0 ? (TestRole)(TEST_CASE + i) : role;
    bool all = role == TEST_BEFORE_ALL || role == TEST_AFTER_ALL;
    Span at = m->decl->name_span;
    if (c->is_interface || c->is_enum || c->is_record || c->is_inner || c->tparam_count) {
        error(S, at, "@%s method '" SV_FMT "' must be in a class of its own: not an interface, enum, record, generic or inner "
              "class", an, SV_ARG(m->name));
    } else if (all != is_static_method(m)) {
        error(S, at, "@%s method '" SV_FMT "' must %sbe static", an, SV_ARG(m->name), all ? "" : "not ");
    } else if (m->modifiers & MOD_PRIVATE) {
        error(S, at, "@%s method '" SV_FMT "' must not be private", an, SV_ARG(m->name));
    } else if (m->is_abstract) {
        error(S, at, "@%s method '" SV_FMT "' must not be abstract", an, SV_ARG(m->name));
    } else if (m->param_count) {
        error(S, at, "@%s method '" SV_FMT "' must have no parameters", an, SV_ARG(m->name));
    } else if (m->ret.kind != TY_VOID) {
        error(S, at, "@%s method '" SV_FMT "' must return void", an, SV_ARG(m->name));
    } else {
        m->test_role = role;
    }
}

static void check_autowired_field(Sema *S, ClassSym *c, FieldSym *f, const Annotation *a, bool has_value) {
    if (!needs_component(S, c, a, "the container injects its fields")) return;
    if (a->arg_count) {
        error(S, a->span, "@Autowired takes no arguments");
    } else if (has_value) {
        error(S, a->span, "a field cannot be both @Value and @Autowired");
    } else if (f->modifiers & MOD_STATIC) {
        error(S, a->span, "@Autowired cannot be used on a static field");
    } else if (f->modifiers & MOD_FINAL) {
        error(S, a->span, "@Autowired cannot be used on a final field (it is final once injected)");
    } else if (f->decl->init) {
        error(S, f->decl->init->span, "@Autowired field '" SV_FMT "' cannot have an initializer", SV_ARG(f->name));
    } else if (f->type.kind == TY_ERROR) {
        /* reported */
    } else if (f->type.kind != TY_OBJECT) {
        error(S, f->decl->type->span, "@Autowired field '" SV_FMT "' must have a bean's type, not '%s'",
              SV_ARG(f->name), type_name(f->type));
    } else {
        f->autowired = true;
    }
}

/* A @Bean method: its result is a bean of the application. Like Spring, any
 * component can have them, not only a @Configuration class. */
static void check_bean_method(Sema *S, ClassSym *c, MethodSym *m, const Annotation *a) {
    if (!needs_component(S, c, a, "the container calls its @Bean methods")) return;
    if (m->is_abstract || c->is_interface) {
        error(S, m->decl->name_span, "@Bean method '" SV_FMT "' needs a body", SV_ARG(m->name));
    } else if (m->tparam_count) {
        error(S, m->decl->name_span, "@Bean method '" SV_FMT "' cannot have type parameters", SV_ARG(m->name));
    } else if (m->varargs) {
        error(S, m->decl->name_span, "@Bean method '" SV_FMT "' cannot take a variable number of arguments",
              SV_ARG(m->name));
    } else if (m->ret.kind == TY_ERROR) {
        /* reported */
    } else if (m->ret.kind != TY_OBJECT) {
        error(S, m->decl->type ? m->decl->type->span : m->decl->name_span, /* NULL: void */
              "@Bean method '" SV_FMT "' must return an object, not '%s'", SV_ARG(m->name), type_name(m->ret));
    } else {
        m->bean_ann = a;
    }
}

/* A handler parameter of MultipartFile: PART_FILE, or PART_FILES for a List
 * of them. -1: files in another collection; PART_VALUE: none. */
static int multipart_type(Sema *S, Type t) {
    ClassSym *file = find_class(S, "coil.web.MultipartFile");
    if (t.kind != TY_OBJECT) return PART_VALUE;
    if (t.cls == file) return PART_FILE;
    if (t.nargs && t.args[t.nargs - 1].kind == TY_OBJECT && t.args[t.nargs - 1].cls == file) {
        return t.cls == S->list_cls ? PART_FILES : -1;
    }
    return PART_VALUE;
}

/* A @Get / @RouteMapping method of a @RestController: how each parameter
 * gets its value. Annotation arguments are folded later (fold_annotations). */
static void declare_handler(Sema *S, ClassSym *c, MethodSym *m, const Annotation *a, unsigned *count) {
    const char *an = qualname_str(S, &a->name);
    if (!c->is_controller) {
        error(S, a->span, "@%s is only supported in a @RestController class", an);
        return;
    }
    if (m->modifiers & MOD_STATIC) {
        error(S, m->decl->name_span, "handler method '" SV_FMT "' must not be static", SV_ARG(m->name));
        return;
    }
    static const char *const verbs[][2] = {
        {"Get", "GET"}, {"Post", "POST"}, {"Put", "PUT"}, {"Delete", "DELETE"}, {"Patch", "PATCH"},
    };
    StrView simple = annotation_simple(a);
    for (size_t i = 0; i < sizeof verbs / sizeof verbs[0]; i++) {
        if (sv_eq_cstr(simple, verbs[i][0])) m->http_method = verbs[i][1];
    }
    m->route_ann = a;
    m->route_index = ++*count;
    m->hparams = m->param_count ? arena_alloc(S->arena, m->param_count * sizeof *m->hparams) : NULL;
    for (size_t k = 0; k < m->param_count; k++) {
        HandlerParam *hp = &m->hparams[k];
        const Param *p = &m->decl->params[k];
        Type t = m->params[k];
        const Annotation *pa = m->param_anns ? m->param_anns[k] : NULL;
        memset(hp, 0, sizeof *hp);
        hp->ann = pa;
        hp->name = arena_strndup(S->arena, p->name.ptr, p->name.len);
        hp->required = true;
        bool pages = t.kind == TY_OBJECT && t.cls == S->pageable_cls, sorts = t.kind == TY_OBJECT && t.cls == S->sort_cls;
        bool defaults = pa && (sv_eq_cstr(annotation_simple(pa), "PageableDefault") ||
                               sv_eq_cstr(annotation_simple(pa), "SortDefault"));
        if (defaults && !pages && !sorts && t.kind != TY_ERROR) {
            error(S, pa->span, "@%s needs a Pageable or Sort parameter, not '%s'", qualname_str(S, &pa->name), type_name(t));
        }
        if (defaults || (!pa && (pages || sorts))) {
            hp->kind = pages ? HP_PAGEABLE : HP_SORT;
            hp->required = false;
            continue;
        }
        if (!pa) {
            if (t.kind == TY_OBJECT && t.cls == find_class(S, "coil.validation.BindingResult")) {
                hp->kind = HP_BINDING;
                const HandlerParam *before = k ? &m->hparams[k - 1] : NULL;
                if (!before || (before->kind != HP_BODY && (before->kind != HP_PART || before->part != PART_VALUE)) ||
                    !m->param_checks || !m->param_checks[k - 1].valid_ann) {
                    error(S, p->span, "a BindingResult parameter must come right after the @Valid @RequestBody whose "
                          "errors it gets");
                }
            } else if (t.kind == TY_OBJECT && t.cls == S->request_cls) {
                hp->kind = HP_REQUEST;
            } else if (t.kind == TY_OBJECT && t.cls == find_class(S, "coil.http.Response")) {
                hp->kind = HP_RESPONSE;
            } else if (t.kind == TY_OBJECT && is_subtype(t, ty_cls(TY_OBJECT, find_class(S, "coil.security.Principal")))) {
                hp->kind = HP_AUTHENTICATION; /* Spring: the request's user */
            } else if (t.kind == TY_OBJECT && t.cls == find_class(S, "coil.security.CsrfToken")) {
                hp->kind = HP_CSRF;
            } else if (is_builtin_kind(t)) {
                hp->kind = HP_PARAM; /* Spring: a simple type is an optional @RequestParam */
                hp->required = false;
            } else if (multipart_type(S, t) > 0) {
                hp->kind = HP_PART; /* Spring: a MultipartFile is a @RequestParam */
                hp->part = (PartKind)multipart_type(S, t);
            } else if (t.kind != TY_ERROR) {
                error(S, p->span,
                      "parameter '" SV_FMT "' of handler '" SV_FMT "' needs @PathVariable, @RequestParam, "
                      "@RequestPart, @RequestHeader, @RequestBody or @AuthenticationPrincipal",
                      SV_ARG(p->name), SV_ARG(m->name));
            }
            continue;
        }
        StrView ps = annotation_simple(pa);
        if (sv_eq_cstr(ps, "AuthenticationPrincipal")) {
            hp->kind = HP_PRINCIPAL;
            hp->required = false;
            if (t.kind != TY_OBJECT && t.kind != TY_STRING && t.kind != TY_ERROR) {
                error(S, p->type->span, "@AuthenticationPrincipal needs an object type, such as UserDetails, not '%s'",
                      type_name(t));
            }
            continue;
        }
        hp->kind = sv_eq_cstr(ps, "PathVariable")    ? HP_PATH
                   : sv_eq_cstr(ps, "RequestHeader") ? HP_HEADER
                   : sv_eq_cstr(ps, "RequestBody")   ? HP_BODY
                   : sv_eq_cstr(ps, "RequestPart")   ? HP_PART
                                                     : HP_PARAM;
        if (t.kind == TY_ERROR) continue;
        int files = multipart_type(S, t);
        if (files && (hp->kind == HP_PARAM || hp->kind == HP_PART)) {
            if (files < 0) {
                error(S, p->type->span, "@" SV_FMT " reads files into MultipartFile or List<MultipartFile>, not '%s'",
                      SV_ARG(ps), type_name(t));
            } else {
                hp->kind = HP_PART;
                hp->part = (PartKind)files;
            }
        } else if (hp->kind == HP_PART) {
            if (!json_body_type_ok(S, t, 0)) {
                error(S, p->type->span,
                      "@RequestPart cannot read a part into '%s'; use MultipartFile, List<MultipartFile>, String, a "
                      "builtin type, a class, or a List, Set or Map of those",
                      type_name(t));
            }
        } else if (hp->kind == HP_BODY) {
            if (files) {
                error(S, p->type->span, "@RequestBody cannot read a file; use @RequestParam or @RequestPart");
            } else if (!json_body_type_ok(S, t, 0)) {
                error(S, p->type->span,
                      "@RequestBody cannot read JSON into '%s'; use String, a builtin type, a class, or a List, Set "
                      "or Map of those",
                      type_name(t));
            }
        } else if (!value_type_ok(S, t)) {
            error(S, p->type->span,
                  "@" SV_FMT " cannot convert to '%s'; use String, Int, Double, Float, Boolean, Char, an enum, or a "
                  "List or Set of those",
                  SV_ARG(ps), type_name(t));
        }
    }
    bool body = false, part = false;
    for (size_t k = 0; k < m->param_count; k++) {
        body = body || m->hparams[k].kind == HP_BODY;
        part = part || m->hparams[k].kind == HP_PART;
    }
    if (body && part) {
        error(S, m->decl->name_span, "handler '" SV_FMT "' cannot take a @RequestBody and parts of a multipart body: "
              "there is one body", SV_ARG(m->name));
    }
}

/* An @ExceptionHandler method. Its exceptions are resolved later (fold_error_handlers). */
static void declare_error_handler(Sema *S, ClassSym *c, MethodSym *m, const Annotation *a, unsigned *count) {
    if (!c->is_controller && !c->is_advice) {
        error(S, a->span, "@ExceptionHandler is only supported in a @RestController or @RestControllerAdvice class");
        return;
    }
    if (m->modifiers & MOD_STATIC) {
        error(S, m->decl->name_span, "@ExceptionHandler method '" SV_FMT "' must not be static", SV_ARG(m->name));
        return;
    }
    m->handles_ann = a;
    m->route_index = ++*count;
    m->hparams = m->param_count ? zalloc(S, m->param_count * sizeof *m->hparams) : NULL;
    for (size_t k = 0; k < m->param_count; k++) {
        HandlerParam *hp = &m->hparams[k];
        const Param *p = &m->decl->params[k];
        Type t = m->params[k];
        if (t.kind == TY_ERROR) continue;
        if (m->param_anns && m->param_anns[k]) {
            error(S, m->param_anns[k]->span, "@%s cannot be used in an @ExceptionHandler method; use a Request parameter",
                  qualname_str(S, &m->param_anns[k]->name));
        } else if (t.kind == TY_OBJECT && t.cls->is_throwable) {
            hp->kind = HP_ERROR;
        } else if (t.kind == TY_OBJECT && t.cls == S->request_cls) {
            hp->kind = HP_REQUEST;
        } else if (t.kind == TY_OBJECT && t.cls == find_class(S, "coil.http.Response")) {
            hp->kind = HP_RESPONSE;
        } else if (t.kind == TY_OBJECT && is_subtype(t, ty_cls(TY_OBJECT, find_class(S, "coil.security.Principal")))) {
            hp->kind = HP_AUTHENTICATION;
        } else {
            error(S, p->span, "parameter '" SV_FMT "' of @ExceptionHandler method '" SV_FMT "' must be an exception, "
                  "Request, Response or Principal", SV_ARG(p->name), SV_ARG(m->name));
        }
    }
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
        if (k == LIB_APPLICATION) {
            if (a->arg_count) error(S, a->span, "@Application takes no arguments");
            if (c->is_application) error(S, a->span, "duplicate annotation '@Application'");
            c->is_application = true;
            continue;
        }
        if (k == LIB_IPC_SERVICE) {
            if (c->ipc_ann) error(S, a->span, "duplicate annotation '@%s'", qualname_str(S, &a->name));
            c->ipc_ann = a;
            continue;
        }
        if (k == LIB_VALID && sv_eq_cstr(annotation_simple(a), "Validated")) {
            if (c->validated_ann) error(S, a->span, "duplicate annotation '@%s'", qualname_str(S, &a->name));
            if (a->arg_count) error(S, a->span, "@Validated takes no arguments: validation groups are not supported");
            c->validated_ann = a;
            continue;
        }
        if (k == LIB_RESPONSE_STATUS) {
            if (c->status.ann) error(S, a->span, "duplicate annotation '@%s'", qualname_str(S, &a->name));
            if (!c->is_throwable) error(S, a->span, "@ResponseStatus on a class needs an exception class");
            else c->status.ann = a;
            continue;
        }
        if (k == LIB_ADVICE && a->arg_count) {
            error(S, a->span, "@%s takes no arguments: it applies to every controller", qualname_str(S, &a->name));
        }
        if (k == LIB_COMPONENT || k == LIB_REST_CONTROLLER || k == LIB_ADVICE) {
            if (c->component_ann) {
                error(S, a->span, "a class takes only one of @Component, @Service, @Repository, @Configuration and "
                                  "@RestController");
                continue;
            }
            c->component_ann = a;
            if (c->is_inner) {
                error(S, a->span, "an inner class cannot be a component; make it 'static class " SV_FMT "'",
                      SV_ARG(c->name));
                continue;
            }
            c->is_component = true;
            c->is_controller = k == LIB_REST_CONTROLLER;
            c->is_advice = k == LIB_ADVICE;
            c->is_configuration = sv_eq_cstr(annotation_simple(a), "Configuration");
            continue;
        }
        if (k == LIB_BOOT_TEST || k == LIB_ACTIVE_PROFILES || k == LIB_DISPLAY_NAME || k == LIB_DISABLED) {
            const Annotation **slot = k == LIB_BOOT_TEST         ? &c->boot_test_ann
                                      : k == LIB_ACTIVE_PROFILES ? &c->active_profiles_ann
                                      : k == LIB_DISPLAY_NAME    ? &c->test.name_ann
                                                                 : &c->test.disabled_ann;
            if (*slot) error(S, a->span, "duplicate annotation '@%s'", qualname_str(S, &a->name));
            *slot = a;
            continue;
        }
        if (k == LIB_PROFILE || k == LIB_CONFIG_PROPERTIES) {
            const Annotation **slot = k == LIB_PROFILE ? &c->profile_ann : &c->config_ann;
            if (*slot) error(S, a->span, "duplicate annotation '@%s'", qualname_str(S, &a->name));
            *slot = a;
            continue;
        }
        if (k == LIB_PRIMARY) {
            if (a->arg_count) error(S, a->span, "@Primary takes no arguments");
            if (c->primary_ann) error(S, a->span, "duplicate annotation '@Primary'");
            c->primary_ann = a;
            continue;
        }
        if (k == LIB_ROUTE) {
            if (!sv_eq_cstr(annotation_simple(a), "RouteMapping")) {
                error(S, a->span, "annotation '@%s' cannot be used on a class; use @RouteMapping for a path prefix",
                      qualname_str(S, &a->name));
            } else if (c->prefix_ann) {
                error(S, a->span, "duplicate annotation '@%s'", qualname_str(S, &a->name));
            } else {
                c->prefix_ann = a;
            }
            continue;
        }
        if (k == LIB_CROSS_ORIGIN) {
            if (c->cross_origin_ann) error(S, a->span, "duplicate annotation '@%s'", qualname_str(S, &a->name));
            c->cross_origin_ann = a;
            continue;
        }
        if (k == LIB_ENTITY || k == LIB_TABLE) {
            const Annotation **slot = k == LIB_ENTITY ? &c->entity_ann : &c->table_ann;
            if (*slot) error(S, a->span, "duplicate annotation '@%s'", qualname_str(S, &a->name));
            if (c->is_inner) {
                error(S, a->span, "an inner class cannot be an entity; make it 'static class " SV_FMT "'",
                      SV_ARG(c->name));
                continue;
            }
            *slot = a;
            continue;
        }
        if (k == LIB_ENTITY_CLASS) {
            static const char *const names[EA_COUNT] = {"Embeddable", "MappedSuperclass", "Inheritance",
                                                        "DiscriminatorColumn", "DiscriminatorValue"};
            for (size_t n = 0; n < EA_COUNT; n++) {
                if (!sv_eq_cstr(annotation_simple(a), names[n])) continue;
                if (c->entity_anns[n]) error(S, a->span, "duplicate annotation '@%s'", qualname_str(S, &a->name));
                if (n <= EA_MAPPED_SUPERCLASS && a->arg_count) error(S, a->span, "@%s takes no arguments", names[n]);
                c->entity_anns[n] = a;
            }
            continue;
        }
        if (k == LIB_TRANSACTIONAL) {
            if (c->transactional_ann) error(S, a->span, "duplicate annotation '@%s'", qualname_str(S, &a->name));
            c->transactional_ann = a;
            continue;
        }
        if (k == LIB_ENABLE_WEB_SECURITY || k == LIB_ENABLE_METHOD_SECURITY || k == LIB_METHOD_SECURITY) {
            const Annotation **slot = k == LIB_ENABLE_WEB_SECURITY      ? &c->enable_web_security_ann
                                      : k == LIB_ENABLE_METHOD_SECURITY ? &c->enable_method_security_ann
                                      : is_post_authorize(a)            ? &c->post_security_ann
                                                                        : &c->security_ann;
            if (*slot && slot == &c->security_ann) {
                error(S, a->span, "a class takes only one of @PreAuthorize, @Secured and @RolesAllowed");
            } else if (*slot) {
                error(S, a->span, "duplicate annotation '@%s'", qualname_str(S, &a->name));
            } else {
                *slot = a;
            }
            if (k == LIB_ENABLE_WEB_SECURITY && a->arg_count) error(S, a->span, "@EnableWebSecurity takes no arguments");
            continue;
        }
        if (k == LIB_VALUE || k == LIB_POST_CONSTRUCT || k == LIB_PRE_DESTROY || k == LIB_AUTOWIRED ||
            k == LIB_WEB_PARAM || k == LIB_ID || k == LIB_GENERATED || k == LIB_COLUMN || k == LIB_TRANSIENT ||
            k == LIB_QUERY || k == LIB_MODIFYING || k == LIB_PARAM || k == LIB_RELATION || k == LIB_JOIN_COLUMN ||
            k == LIB_JOIN_TABLE || k == LIB_EMBEDDED || k == LIB_OVERRIDES || k == LIB_JDBC_TYPE ||
            k == LIB_JSON_IGNORE || k == LIB_JSON_PROPERTY || k == LIB_JSON_ALIAS ||
            k == LIB_BEAN || k == LIB_QUALIFIER || k == LIB_AUTH_PRINCIPAL || k == LIB_PAGEABLE_DEFAULT || k == LIB_EXCEPTION_HANDLER ||
            k == LIB_CONSTRAINT || k == LIB_VALID || k == LIB_UNIQUE_CONSTRAINT || k == LIB_INDEX || k == LIB_ASYNC ||
            k == LIB_TEST || k == LIB_MOCK_BEAN) {
            error(S, a->span, "annotation '@%s' cannot be used on a class", qualname_str(S, &a->name));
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
    if (c->cross_origin_ann && !c->is_controller) {
        error(S, c->cross_origin_ann->span, "@CrossOrigin on a class needs @RestController");
    }
    if (c->prefix_ann && !c->is_controller) {
        error(S, c->prefix_ann->span, "@RouteMapping on a class needs @RestController");
    }
    if (c->boot_test_ann) {
        /* The container injects its fields, but it is a bean of no application. */
        if (c->is_abstract || c->is_enum || c->is_record || c->is_inner || c->tparam_count || c->is_application ||
            c->is_component || c->config_ann) {
            error(S, c->boot_test_ann->span, "@CoilBootTest needs a test class of its own: not abstract, generic, an inner "
                  "class, an enum, a record or a component");
            c->boot_test_ann = NULL;
        } else {
            c->is_component = true;
        }
    }
    if (c->active_profiles_ann && !c->boot_test_ann) {
        error(S, c->active_profiles_ann->span, "@ActiveProfiles needs @CoilBootTest");
        c->active_profiles_ann = NULL;
    }
    if (c->config_ann) {
        /* Its object is a bean, without @Component too, as Spring's
         * @ConfigurationPropertiesScan has it. */
        if (c->is_interface || c->is_enum || c->is_abstract || c->is_inner || c->tparam_count || c->is_application) {
            error(S, c->config_ann->span, "@ConfigurationProperties needs a class or a record whose objects the "
                  "container can create, and '%s' is %s", c->qualified,
                  c->is_interface     ? "an interface"
                  : c->is_enum        ? "an enum"
                  : c->is_abstract    ? "abstract"
                  : c->is_inner       ? "an inner class (make it static)"
                  : c->is_application ? "the @Application class"
                                      : "generic");
            c->config_ann = NULL;
        } else {
            c->is_component = true;
        }
    }
    if (c->ipc_ann && !c->is_application) {
        error(S, c->ipc_ann->span, "@IpcService is only supported on an @Application class");
        c->ipc_ann = NULL;
    }
    if (c->profile_ann && !c->is_component && !c->is_repository) {
        error(S, c->profile_ann->span, c->is_application
              ? "@Profile cannot be used on the @Application class: it always runs"
              : "@Profile is only supported on a component, or a @Bean method");
        c->profile_ann = NULL;
    }
    if (c->primary_ann && !c->is_component && !c->is_repository) {
        error(S, c->primary_ann->span, "@Primary is only supported on a component, or a @Bean method");
        c->primary_ann = NULL;
    }
    if (c->is_repository && (c->is_application || c->is_controller)) {
        error(S, d->name_span, "repository '%s' cannot be @%s", c->qualified,
              c->is_application ? "Application" : "RestController");
        c->is_application = c->is_component = c->is_controller = false;
    } else if (c->is_repository) {
        c->is_component = false; /* @Repository only names it */
    } else if (c->is_abstract && (c->is_application || c->is_component)) {
        error(S, d->name_span, "%s '%s' cannot be a component: the container must create it",
              c->is_interface ? "interface" : "abstract class", c->qualified);
        c->is_application = c->is_component = c->is_controller = false;
    }
    unsigned routes = 0;
    bool all_transactional = c->transactional_ann && check_transactional(S, c, NULL, c->transactional_ann);
    if (c->security_ann && !check_method_security(S, c, NULL, c->security_ann)) c->security_ann = NULL;
    if (c->post_security_ann && !check_method_security(S, c, NULL, c->post_security_ann)) c->post_security_ann = NULL;

    FieldVec fields = {0};
    MethodVec methods = {0}, ctors = {0};
    Vec(AccessorSpec) field_get = {0}, field_set = {0};
    size_t constants_seen = 0;
    for (size_t i = 0; i < d->member_count; i++) {
        const Member *m = &d->members[i];
        if (m->kind == MEMBER_CLASS) continue; /* a class of its own */
        AccessorSpec get = {0}, set = {0};
        const Annotation *value_ann = NULL, *post = NULL, *pre = NULL, *autowired = NULL, *route = NULL,
                         *override_ann = NULL, *id = NULL, *generated = NULL, *column = NULL, *transient = NULL,
                         *query = NULL, *modifying = NULL, *transactional = NULL, *relation = NULL,
                         *join_column = NULL, *join_table = NULL, *scheduled = NULL, *bean = NULL, *primary = NULL,
                         *qualifier = NULL, *ctor_autowired = NULL, *security = NULL, *post_security = NULL, *cross_origin = NULL,
                         *handles = NULL, *status = NULL, *async = NULL, *profile = NULL, *mock_bean = NULL, *test = NULL,
                         *retry = NULL, *recover = NULL;
        TestInfo test_info = {0};
        const Annotation *embedded = NULL, *json_type = NULL;
        Vec(const Annotation *) overrides = {0};
        JsonInfo json = {0};
        Checks checks = {0};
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
            } else if (lk == LIB_VALUE && m->kind == MEMBER_FIELD) {
                if (value_ann) error(S, a->span, "duplicate annotation '@%s'", an);
                value_ann = a;
            } else if ((lk == LIB_POST_CONSTRUCT || lk == LIB_PRE_DESTROY) && m->kind == MEMBER_METHOD) {
                const Annotation **slot = lk == LIB_POST_CONSTRUCT ? &post : &pre;
                if (*slot) error(S, a->span, "duplicate annotation '@%s'", an);
                *slot = a;
            } else if (lk == LIB_SCHEDULED && m->kind == MEMBER_METHOD) {
                if (scheduled) error(S, a->span, "duplicate annotation '@%s'", an);
                scheduled = a;
            } else if (lk == LIB_ASYNC && m->kind == MEMBER_METHOD) {
                if (async) error(S, a->span, "duplicate annotation '@%s'", an);
                if (a->arg_count) error(S, a->span, "@Async takes no arguments");
                async = a;
            } else if (lk == LIB_RETRYABLE && m->kind == MEMBER_METHOD) {
                if (retry) error(S, a->span, "duplicate annotation '@%s'", an);
                retry = a;
            } else if (lk == LIB_RECOVER && m->kind == MEMBER_METHOD) {
                if (recover) error(S, a->span, "duplicate annotation '@%s'", an);
                if (a->arg_count) error(S, a->span, "@Recover takes no arguments");
                recover = a;
            } else if (lk == LIB_MOCK_BEAN && m->kind == MEMBER_FIELD) {
                if (mock_bean) error(S, a->span, "duplicate annotation '@%s'", an);
                if (a->arg_count) error(S, a->span, "@MockBean takes no arguments; use @Qualifier to name the bean");
                mock_bean = a;
            } else if (lk == LIB_TEST && m->kind == MEMBER_METHOD) {
                if (test) error(S, a->span, "a method can be only one of @Test, @BeforeEach, @AfterEach, @BeforeAll and @AfterAll");
                if (a->arg_count) error(S, a->span, "@%s takes no arguments", an);
                test = a;
            } else if ((lk == LIB_DISPLAY_NAME || lk == LIB_DISABLED) && m->kind == MEMBER_METHOD) {
                const Annotation **slot = lk == LIB_DISPLAY_NAME ? &test_info.name_ann : &test_info.disabled_ann;
                if (*slot) error(S, a->span, "duplicate annotation '@%s'", an);
                *slot = a;
            } else if (lk == LIB_AUTOWIRED && m->kind == MEMBER_FIELD) {
                if (autowired) error(S, a->span, "duplicate annotation '@%s'", an);
                autowired = a;
            } else if (lk == LIB_AUTOWIRED && m->kind == MEMBER_CONSTRUCTOR) {
                if (ctor_autowired) error(S, a->span, "duplicate annotation '@%s'", an);
                if (a->arg_count) error(S, a->span, "@Autowired takes no arguments");
                ctor_autowired = a;
            } else if (lk == LIB_QUALIFIER && m->kind == MEMBER_FIELD) {
                if (qualifier) error(S, a->span, "duplicate annotation '@%s'", an);
                qualifier = a;
            } else if ((lk == LIB_BEAN || lk == LIB_PRIMARY) && m->kind == MEMBER_METHOD) {
                const Annotation **slot = lk == LIB_BEAN ? &bean : &primary;
                if (*slot) error(S, a->span, "duplicate annotation '@%s'", an);
                *slot = a;
            } else if (lk == LIB_PROFILE && m->kind == MEMBER_METHOD) {
                if (profile) error(S, a->span, "duplicate annotation '@%s'", an);
                profile = a;
            } else if (lk == LIB_OVERRIDE && m->kind == MEMBER_METHOD) {
                if (override_ann) error(S, a->span, "duplicate annotation '@%s'", an);
                if (a->arg_count) error(S, a->span, "@Override takes no arguments");
                override_ann = a;
            } else if (lk == LIB_ROUTE && m->kind == MEMBER_METHOD) {
                if (route) {
                    error(S, a->span, "a handler method takes only one of @RouteMapping, @Get, @Post, @Put, @Delete "
                                      "and @Patch");
                } else {
                    route = a;
                }
            } else if ((lk == LIB_ID || lk == LIB_GENERATED || lk == LIB_COLUMN || lk == LIB_TRANSIENT) &&
                       m->kind == MEMBER_FIELD) {
                const Annotation **slot = lk == LIB_ID          ? &id
                                          : lk == LIB_GENERATED ? &generated
                                          : lk == LIB_COLUMN    ? &column
                                                                : &transient;
                if (*slot) error(S, a->span, "duplicate annotation '@%s'", an);
                *slot = a;
            } else if ((lk == LIB_RELATION || lk == LIB_JOIN_COLUMN || lk == LIB_JOIN_TABLE) &&
                       m->kind == MEMBER_FIELD) {
                const Annotation **slot = lk == LIB_RELATION      ? &relation
                                          : lk == LIB_JOIN_COLUMN ? &join_column
                                                                  : &join_table;
                if (*slot && lk == LIB_RELATION) {
                    error(S, a->span, "a field takes only one of @ManyToOne, @OneToOne, @OneToMany and @ManyToMany");
                } else if (*slot) {
                    error(S, a->span, "duplicate annotation '@%s'", an);
                }
                *slot = a;
            } else if ((lk == LIB_EMBEDDED || lk == LIB_JDBC_TYPE) && m->kind == MEMBER_FIELD) {
                const Annotation **slot = lk == LIB_EMBEDDED ? &embedded : &json_type;
                if (*slot) error(S, a->span, "duplicate annotation '@%s'", an);
                if (lk == LIB_EMBEDDED && a->arg_count) error(S, a->span, "@Embedded takes no arguments");
                *slot = a;
            } else if (lk == LIB_OVERRIDES && m->kind == MEMBER_FIELD) {
                vec_push(&overrides, a);
            } else if ((lk == LIB_JSON_IGNORE || lk == LIB_JSON_PROPERTY || lk == LIB_JSON_ALIAS) &&
                       (m->kind == MEMBER_FIELD || m->kind == MEMBER_METHOD)) {
                const Annotation **slot = lk == LIB_JSON_IGNORE     ? &json.ignore_ann
                                          : lk == LIB_JSON_PROPERTY ? &json.property_ann
                                                                    : &json.alias_ann;
                if (*slot) error(S, a->span, "duplicate annotation '@%s'", an);
                if (m->modifiers & MOD_STATIC) {
                    error(S, a->span, "@%s cannot be used on a static member: JSON has the object's properties", an);
                }
                *slot = a;
                json.given = true;
            } else if (lk == LIB_METHOD_SECURITY && m->kind == MEMBER_METHOD) {
                if (is_post_authorize(a)) {
                    if (post_security) error(S, a->span, "duplicate annotation '@%s'", an);
                    post_security = a;
                } else if (security) {
                    error(S, a->span, "a method takes only one of @PreAuthorize, @Secured and @RolesAllowed");
                } else {
                    security = a;
                }
            } else if ((lk == LIB_CONSTRAINT || lk == LIB_VALID) && m->kind != MEMBER_CONSTRUCTOR) {
                add_check(S, &checks, a, lk);
            } else if ((lk == LIB_EXCEPTION_HANDLER || lk == LIB_RESPONSE_STATUS) && m->kind == MEMBER_METHOD) {
                const Annotation **slot = lk == LIB_EXCEPTION_HANDLER ? &handles : &status;
                if (*slot) error(S, a->span, "duplicate annotation '@%s'", an);
                *slot = a;
            } else if (lk == LIB_CROSS_ORIGIN && m->kind == MEMBER_METHOD) {
                if (cross_origin) error(S, a->span, "duplicate annotation '@%s'", an);
                cross_origin = a;
            } else if ((lk == LIB_QUERY || lk == LIB_MODIFYING || lk == LIB_TRANSACTIONAL) &&
                       m->kind == MEMBER_METHOD) {
                const Annotation **slot = lk == LIB_QUERY ? &query : lk == LIB_MODIFYING ? &modifying : &transactional;
                if (*slot) error(S, a->span, "duplicate annotation '@%s'", an);
                *slot = a;
            } else if (lk == LIB_VALUE || lk == LIB_POST_CONSTRUCT || lk == LIB_PRE_DESTROY || lk == LIB_AUTOWIRED ||
                       lk == LIB_ROUTE || lk == LIB_WEB_PARAM || lk == LIB_OVERRIDE || lk == LIB_ENTITY ||
                       lk == LIB_TABLE || lk == LIB_ID || lk == LIB_GENERATED || lk == LIB_COLUMN ||
                       lk == LIB_TRANSIENT || lk == LIB_QUERY || lk == LIB_MODIFYING || lk == LIB_PARAM ||
                       lk == LIB_TRANSACTIONAL || lk == LIB_RELATION || lk == LIB_JOIN_COLUMN ||
                       lk == LIB_JOIN_TABLE || lk == LIB_JSON_IGNORE || lk == LIB_JSON_PROPERTY ||
                       lk == LIB_JSON_ALIAS || lk == LIB_SCHEDULED || lk == LIB_BEAN || lk == LIB_PRIMARY ||
                       lk == LIB_QUALIFIER || lk == LIB_METHOD_SECURITY || lk == LIB_CROSS_ORIGIN ||
                       lk == LIB_EMBEDDED || lk == LIB_OVERRIDES || lk == LIB_JDBC_TYPE || lk == LIB_ENTITY_CLASS ||
                       lk == LIB_UNIQUE_CONSTRAINT || lk == LIB_INDEX || lk == LIB_PROFILE ||
                       lk == LIB_CONFIG_PROPERTIES || lk == LIB_IPC_SERVICE || lk == LIB_RETRYABLE || lk == LIB_RECOVER || lk == LIB_TEST || lk == LIB_DISPLAY_NAME || lk == LIB_DISABLED ||
                       lk == LIB_BOOT_TEST || lk == LIB_ACTIVE_PROFILES || lk == LIB_MOCK_BEAN) {
                error(S, a->span, "annotation '@%s' cannot be used on a %s", an,
                      m->kind == MEMBER_FIELD ? "field" : m->kind == MEMBER_METHOD ? "method" : "constructor");
            } else {
                error(S, a->span, "annotation '@%s' cannot be used on a member", an);
            }
        }

        if (m->kind == MEMBER_CONSTRUCTOR && c->is_interface) {
            error(S, m->name_span, "an interface cannot have constructors");
            continue;
        }
        if (m->kind != MEMBER_METHOD && (m->modifiers & (MOD_ABSTRACT | MOD_DEFAULT))) {
            error(S, m->name_span, "modifier '%s' is only allowed on methods",
                  m->modifiers & MOD_ABSTRACT ? "abstract" : "default");
        }
        if (m->kind != MEMBER_METHOD && (m->modifiers & MOD_SYNCHRONIZED)) {
            error(S, m->name_span, "modifier 'synchronized' is only allowed on methods");
        }
        if (m->kind == MEMBER_CONSTRUCTOR) {
            if (m->modifiers & (MOD_STATIC | MOD_FINAL)) {
                error(S, m->name_span, "modifier '%s' is not allowed on a constructor",
                      m->modifiers & MOD_STATIC ? "static" : "final");
            }
            if (c->is_enum && (m->modifiers & (MOD_PUBLIC | MOD_PROTECTED))) {
                error(S, m->name_span, "an enum's constructor is private: only its constants create objects");
            }
            if (m->compact && !c->is_record) error(S, m->name_span, "only a record has a compact constructor");
            MethodSym *ms = declare_method(S, c, m);
            if (ctor_autowired && needs_component(S, c, ctor_autowired, "the container calls its constructor")) {
                ms->autowired_ann = ctor_autowired;
            }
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
            if (c->is_interface) {
                /* Interface fields are constants: public static final. */
                if (m->modifiers & (MOD_PRIVATE | MOD_PROTECTED)) {
                    error(S, m->name_span, "interface field '" SV_FMT "' must be public", SV_ARG(m->name));
                }
                f->modifiers |= MOD_PUBLIC | MOD_STATIC | MOD_FINAL;
            }
            if ((f->modifiers & MOD_STATIC) && c->tparam_count) {
                error(S, m->name_span, "static field '" SV_FMT "' in generic class '%s' is not supported yet",
                      SV_ARG(m->name), c->qualified);
            }
            if (c->is_record && !m->synthetic && !(m->modifiers & MOD_STATIC)) {
                error(S, m->name_span, "a record cannot declare instance fields; add '" SV_FMT "' to its components",
                      SV_ARG(m->name));
            }
            if (c->is_enum && !(m->modifiers & MOD_STATIC)) {
                /* A copy of a constant is the constant (equals and switch go by
                 * which constant it is), so its fields cannot change. */
                f->modifiers |= MOD_FINAL;
            }
            if (m->constant) {
                f->enum_constant = true;
                f->constant = m->constant;
                f->ordinal = (unsigned)constants_seen++;
            }
            f->decl = m;
            f->owner = c;
            f->index = fields.len;
            f->id_ann = id;
            f->generated_ann = generated;
            f->column_ann = column;
            f->transient_ann = transient;
            f->relation_ann = relation;
            f->join_column_ann = join_column;
            f->join_table_ann = join_table;
            f->embedded_ann = embedded;
            f->json_type_ann = json_type;
            f->override_anns = arena_memdup(S->arena, overrides.items, overrides.len * sizeof *overrides.items);
            f->override_count = overrides.len;
            vec_free(&overrides);
            f->json = json;
            f->checks = checks;
            if ((checks.ann_count || checks.valid_ann) && (f->modifiers & MOD_STATIC)) {
                error(S, (checks.ann_count ? checks.anns[0] : checks.valid_ann)->span,
                      "constraints on a static field are never checked");
            }
            if (value_ann) check_value_field(S, c, f, value_ann);
            if (mock_bean && !c->boot_test_ann) {
                error(S, mock_bean->span, "@MockBean needs a @CoilBootTest class");
            } else if (mock_bean) {
                f->mock_ann = mock_bean;
                autowired = mock_bean;
            }
            if (autowired) check_autowired_field(S, c, f, autowired, value_ann != NULL);
            if (qualifier && !autowired) {
                error(S, qualifier->span, "@Qualifier on a field needs @Autowired");
            } else if (qualifier) {
                f->wire.qualifier_ann = qualifier;
            }
            vec_push(&fields, f);
            vec_push(&field_get, get);
            vec_push(&field_set, set);
        } else {
            MethodSym *ms = declare_method(S, c, m);
            check_method_shape(S, c, ms, m);
            ms->override_ann = override_ann;
            ms->json = json;
            if (checks.ann_count || checks.valid_ann) {
                const Annotation *first = checks.ann_count ? checks.anns[0] : checks.valid_ann;
                size_t prefix = m->name.len > 3 && strncmp(m->name.ptr, "get", 3) == 0  ? 3
                                : m->name.len > 2 && strncmp(m->name.ptr, "is", 2) == 0 ? 2
                                                                                        : 0;
                if (!prefix || ms->param_count || is_static_method(ms) || ms->is_abstract || ms->ret.kind == TY_VOID) {
                    error(S, first->span, "constraints on a method need a getter with a body, such as getName() or "
                          "isValid(), whose property they check");
                } else {
                    StrView rest = {m->name.ptr + prefix, m->name.len - prefix};
                    ms->checks = checks;
                    ms->checks_name = decapitalize(S, rest);
                }
            }
            if (is_static_method(ms) && c->tparam_count && !ms->tparam_count) {
                bool uses = type_mentions_class_param(ms->ret, c);
                for (size_t k = 0; k < ms->param_count; k++) uses = uses || type_mentions_class_param(ms->params[k], c);
                if (uses) {
                    error(S, m->name_span, "static method '%s' cannot use the class's type parameters; give it its "
                          "own: static <T> ...", signature(S, ms));
                }
            }
            if (post) ms->post_construct = check_lifecycle(S, c, ms, post);
            if (pre) ms->pre_destroy = check_lifecycle(S, c, ms, pre);
            if (scheduled && check_scheduled(S, c, ms, scheduled)) ms->scheduled_ann = scheduled;
            if (async && check_async(S, c, ms, async, route || handles || bean || post || pre)) {
                ms->async_ann = async;
                c->has_async = true;
                S->uses_tasks = true;
                mark_used(S, S->rejected_exc_cls);
            }
            if (retry && check_retry(S, c, ms, retry)) {
                ms->retry_ann = retry;
                S->uses_retry = true;
                mark_used(S, S->exception_cls); /* what is retried by default */
            }
            if (recover) {
                if (retry) error(S, recover->span, "a method cannot be both @Retryable and @Recover");
                else if (check_retry(S, c, ms, recover)) ms->recover_ann = recover;
            }
            if (test) check_test_method(S, c, ms, test);
            ms->test = test_info;
            if ((test_info.name_ann || test_info.disabled_ann) && ms->test_role != TEST_CASE && !test) {
                const Annotation *a = test_info.name_ann ? test_info.name_ann : test_info.disabled_ann;
                error(S, a->span, "@%s on a method needs @Test", qualname_str(S, &a->name));
            }
            if (bean) check_bean_method(S, c, ms, bean);
            if (primary && !ms->bean_ann) {
                if (bean) {
                    /* reported */
                } else {
                    error(S, primary->span, "@Primary on a method needs @Bean");
                }
            } else if (primary) {
                if (primary->arg_count) error(S, primary->span, "@Primary takes no arguments");
                ms->primary_ann = primary;
            }
            if (profile && ms->bean_ann) ms->profile_ann = profile;
            else if (profile && !bean) error(S, profile->span, "@Profile on a method needs @Bean");
            if ((m->modifiers & MOD_SYNCHRONIZED) && ms->is_abstract) {
                error(S, m->name_span, "%s method '" SV_FMT "' cannot be 'synchronized'",
                      c->is_interface ? "interface" : "abstract", SV_ARG(m->name));
            } else if ((m->modifiers & MOD_SYNCHRONIZED) && c->is_interface) {
                error(S, m->name_span, "interface method '" SV_FMT "' cannot be 'synchronized'", SV_ARG(m->name));
            }
            ms->query_ann = query;
            ms->modifying_ann = modifying;
            if (transactional) {
                if (check_transactional(S, c, ms, transactional)) ms->transactional_ann = transactional;
            } else if (all_transactional && ms->test_role == TEST_CASE) {
                ms->transactional_ann = c->transactional_ann;
            } else if (all_transactional && !ms->test_role && (ms->modifiers & MOD_PUBLIC) && !is_static_method(ms) && !ms->is_abstract &&
                       !post && !pre) {
                ms->transactional_ann = c->transactional_ann; /* like Spring's proxies: the public methods */
            }
            c->transactional = c->transactional || ms->transactional_ann;
            if (security) {
                if (check_method_security(S, c, ms, security)) ms->security_ann = security;
            } else if (c->security_ann && (ms->modifiers & MOD_PUBLIC) && !is_static_method(ms) && !ms->is_abstract &&
                       !post && !pre && !bean) {
                ms->security_ann = c->security_ann; /* like Spring's proxies: the public methods */
            }
            if (post_security) {
                if (check_method_security(S, c, ms, post_security)) ms->post_security_ann = post_security;
            } else if (c->post_security_ann && (ms->modifiers & MOD_PUBLIC) && !is_static_method(ms) &&
                       !ms->is_abstract && !post && !pre && !bean) {
                ms->post_security_ann = c->post_security_ann;
            }
            if (cross_origin && !route) {
                error(S, cross_origin->span, "@CrossOrigin on a method needs @Get, @Post, @Put, @Delete, @Patch or "
                      "@RouteMapping");
            }
            if (status && !route && !handles) {
                error(S, status->span, "@ResponseStatus on a method needs @Get, @Post, @Put, @Delete, @Patch, "
                      "@RouteMapping or @ExceptionHandler");
            } else {
                ms->status.ann = status;
            }
            if (route && handles) {
                error(S, handles->span, "a method cannot be both a handler of requests and an @ExceptionHandler");
            } else if (handles) {
                declare_error_handler(S, c, ms, handles, &routes);
            } else if (route) {
                declare_handler(S, c, ms, route, &routes);
                ms->cross_origin_ann = cross_origin;
            } else {
                for (size_t k = 0; ms->param_anns && k < ms->param_count; k++) {
                    if (!ms->param_anns[k]) continue;
                    error(S, ms->param_anns[k]->span,
                          "@%s is only allowed on a parameter of a handler method (@Get, @Post, ...)",
                          qualname_str(S, &ms->param_anns[k]->name));
                }
            }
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
        if (is_static_field(f) || ctors.len == 0 || c->is_interface) {
            error(S, f->decl->name_span, "final field '" SV_FMT "' must be initialized", SV_ARG(f->name));
        }
    }

    if (c->is_anon && ctors.len) {
        error(S, ctors.items[0]->decl->name_span, "an anonymous class cannot have constructors; its arguments go "
              "to its superclass's constructor");
        ctors.len = 0;
    }
    if (ctors.len == 0 && !c->is_interface && !c->is_anon) {
        /* Implicit no-argument constructor, with the class's access. */
        MethodSym *m = new_method(S, c, "", MK_DEFAULT_CTOR, c->tparam_count ? self_type(c) : ty(TY_VOID),
                                  c->is_public ? MOD_PUBLIC : 0, 0);
        m->name = c->name;
        vec_push(&ctors, m);
    }
    for (size_t k = 0; k < ctors.len; k++) ctors.items[k]->overload = (unsigned)k + 1;
    if (is_bean_class(c) && !c->is_repository && !(c->config_ann && c->is_record)) { /* those: from the settings */
        /* Like Spring: the @Autowired constructor, else the only one, else
         * the no-argument one. The application class is a bean too. */
        for (size_t k = 0; k < ctors.len; k++) {
            if (!ctors.items[k]->autowired_ann) continue;
            if (c->boot_ctor) {
                error(S, ctors.items[k]->autowired_ann->span,
                      "class '%s' has more than one @Autowired constructor; the container calls one", c->qualified);
            } else {
                c->boot_ctor = ctors.items[k];
            }
        }
        if (!c->boot_ctor && ctors.len == 1) c->boot_ctor = ctors.items[0];
        for (size_t k = 0; k < ctors.len && !c->boot_ctor; k++) {
            if (ctors.items[k]->param_count == 0) c->boot_ctor = ctors.items[k];
        }
        if (!c->boot_ctor) {
            error(S, d->name_span, "%s '%s' has several constructors and none without parameters; mark the one the "
                  "container calls with @Autowired",
                  c->is_application ? "@Application class" : "component", c->qualified);
        }
    }

    generate_accessors(S, c, &fields, &methods, &class_get, &class_set, field_get.items, field_set.items);
    if (c->is_enum) add_enum_methods(S, c, &fields, &methods);
    add_object_methods(S, c, &fields, &methods);

    /* Number overloads so codegen can give each a distinct C++ name (classes
     * in a hierarchy: when linking, program-wide). */
    for (size_t k = 0; k < methods.len && !c->in_hierarchy; k++) {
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

/* ---- Pass 3b: linking hierarchies --------------------------------------------- */

static unsigned next_slot(Sema *S, StrView name) {
    for (size_t i = 0; i < S->slots.len; i++) {
        if (sv_eq(S->slots.items[i].name, name)) return ++S->slots.items[i].n;
    }
    struct SlotCount sc = {name, 1};
    vec_push(&S->slots, sc);
    return 1;
}

/* m's parameter or result types as seen from class c. */
static Type seen_from(Type t, const MethodSym *m, Type self) { return subst(t, m->owner, owner_args(self, m->owner)); }

static bool overridable(const MethodSym *s) {
    return s->kind != MK_CTOR && s->kind != MK_DEFAULT_CTOR && s->kind != MK_BRIDGE && s->kind != MK_LAMBDA &&
           !(s->modifiers & (MOD_PRIVATE | MOD_STATIC));
}

/* Same name and parameter types (as seen from c): an override. */
static bool same_sig(const MethodSym *a, const MethodSym *b, Type self) {
    if (!sv_eq(a->name, b->name) || a->param_count != b->param_count) return false;
    if (a->tparam_count || b->tparam_count) return a->tparam_count == b->tparam_count;
    for (size_t i = 0; i < a->param_count; i++) {
        if (!type_eq(seen_from(a->params[i], a, self), seen_from(b->params[i], b, self))) return false;
    }
    return true;
}

/* Could `a` take b's C++ name and override it: identical types? */
static bool same_cpp_shape(const MethodSym *a, const MethodSym *b, Type self) {
    return same_sig(a, b, self) && type_eq(seen_from(a->ret, a, self), seen_from(b->ret, b, self)) &&
           b->owner->library == LIB_NONE && !b->tparam_count && b->kind != MK_EQUALS;
}

/* Would C++ see `a` as overriding `b`: the same name, and identical types? */
static bool same_cpp(const MethodSym *a, const MethodSym *b, Type self) {
    return a->overload == b->overload && same_sig(a, b, self) &&
           type_eq(seen_from(a->ret, a, self), seen_from(b->ret, b, self)) && b->owner->library == LIB_NONE &&
           !b->tparam_count;
}

static unsigned access_rank(unsigned mods) {
    return (mods & MOD_PUBLIC) ? 3 : (mods & MOD_PROTECTED) ? 2 : (mods & MOD_PRIVATE) ? 0 : 1;
}

/* c's method `impl` also implements `s` (another C++ name or signature):
 * a bridge forwards s's name to impl. */
static void add_bridge(Sema *S, ClassSym *c, MethodVec *bridges, MethodSym *s, MethodSym *impl, Type self) {
    if (s->owner->library != LIB_NONE && !s->is_virtual) return; /* nothing to override in C++ */
    for (size_t i = 0; i < bridges->len; i++) {
        MethodSym *b = bridges->items[i];
        if (!sv_eq(b->name, s->name) || b->overload != s->overload || b->param_count != s->param_count) continue;
        bool same = true; /* a library class's overloads share their C++ name */
        for (size_t k = 0; k < s->param_count; k++) same = same && type_eq(b->params[k], seen_from(s->params[k], s, self));
        if (same) return;
    }
    MethodSym *b = new_method(S, c, "", MK_BRIDGE, seen_from(s->ret, s, self), MOD_PUBLIC, s->param_count);
    b->name = s->name;
    b->overload = s->overload;
    for (size_t i = 0; i < s->param_count; i++) b->params[i] = seen_from(s->params[i], s, self);
    b->target = impl;
    b->is_virtual = true;
    b->overrides = s;
    vec_push(bridges, b);
}

/* m may replace s only if callers of s stay safe: no new checked exceptions. */
static void check_override_throws(Sema *S, Span at, const MethodSym *m, const MethodSym *s) {
    for (size_t i = 0; i < m->throws_count; i++) {
        if (!is_checked(S, m->throws[i]) || covered_by(m->throws[i], s->throws, s->throws_count)) continue;
        error(S, at, "'%s' cannot throw '%s': the method it overrides in '%s' does not declare it", signature(S, m),
              type_name(m->throws[i]), class_label(s->owner));
        return;
    }
}

/* Is class a a proper subclass of b? */
static bool below(const ClassSym *a, const ClassSym *b) {
    Type up;
    return a != b && as_super(self_type((ClassSym *)a), b, &up);
}

/* A field that c inherits from two of its superclasses has no single meaning. */
static void check_field_clash(Sema *S, ClassSym *c, ClassSym *from, ClassSym *other) {
    for (size_t i = 0; i < from->field_count; i++) {
        FieldSym *f = from->fields[i], *g = find_field(other, f->name), *own = find_field(c, f->name);
        if (!g || g == f || ((f->modifiers | g->modifiers) & MOD_PRIVATE) || (own && own->owner == c)) continue;
        if (below(f->owner, g->owner) || below(g->owner, f->owner)) continue;
        error(S, c->decl->name_span, "'%s' inherits a field '" SV_FMT "' from both '%s' and '%s'", c->qualified,
              SV_ARG(f->name), class_label(f->owner), class_label(g->owner));
    }
    for (size_t i = 0; i < from->superclass_count; i++) check_field_clash(S, c, from->supers[i].cls, other);
}

/* A repository interface may declare a method that CrudRepository or
 * JpaRepository has (List<User> findAll();). It stays the library's. */
static void drop_redeclared(Sema *S, ClassSym *c, Type self) {
    size_t kept = 0;
    for (size_t i = 0; i < c->method_count; i++) {
        MethodSym *m = c->methods[i], *same = NULL;
        for (size_t k = 0; k < c->super_count && m->decl && !is_static_method(m); k++) {
            size_t n;
            MethodSym **sm = class_methods(c->supers[k].cls, &n);
            for (size_t j = 0; j < n; j++) {
                if ((sm[j]->owner == S->crud_cls || sm[j]->owner == S->jpa_cls) && same_sig(m, sm[j], self)) same = sm[j];
            }
        }
        if (!same) {
            c->methods[kept++] = m;
            continue;
        }
        const char *sig = signature(S, m);
        Type ret = seen_from(same->ret, same, self);
        if (m->decl->body || m->query_ann) {
            error(S, m->decl->name_span, "'%s' is a method of '%s', which cannot be replaced; use another name", sig,
                  class_label(same->owner));
        } else if (!type_eq(m->ret, ret) && m->ret.kind != TY_ERROR && ret.kind != TY_ERROR) {
            error(S, m->decl->name_span, "'%s' must return '%s', as it does in '%s'", sig, type_name(ret),
                  class_label(same->owner));
        }
    }
    c->method_count = kept;
}

static void link_class(Sema *S, ClassSym *c) {
    if (c->library != LIB_NONE || c->link_visit) return;
    c->link_visit = 1;
    for (size_t i = 0; i < c->super_count; i++) link_class(S, c->supers[i].cls);
    S->file = c->file;
    S->cls = c;
    Type self = self_type(c);
    MethodVec vis = {0}, bridges = {0};
    Type crud;
    if (c->is_interface && as_super(self, S->crud_cls, &crud)) drop_redeclared(S, c, self);
    for (size_t i = 0; i < c->method_count; i++) vec_push(&vis, c->methods[i]);

    /* Overrides of the own methods. */
    for (size_t i = 0; i < c->method_count; i++) {
        MethodSym *m = c->methods[i];
        bool named = false;
        if (m->kind == MK_EQUALS) continue;
        for (size_t k = 0; k < c->super_count; k++) {
            size_t n;
            MethodSym **sm = class_methods(c->supers[k].cls, &n);
            for (size_t j = 0; j < n; j++) {
                MethodSym *s = sm[j];
                if (!overridable(s) || !same_sig(m, s, self)) continue;
                const char *ms = signature(S, m);
                Span at = m->decl ? m->decl->name_span : c->decl->name_span;
                if (is_static_method(m)) {
                    error(S, at, "static method '%s' cannot hide instance method of '%s'", ms, class_label(s->owner));
                    continue;
                }
                if (m->modifiers & MOD_PRIVATE) continue; /* private: a new method, not an override */
                if (s->modifiers & MOD_FINAL) {
                    error(S, at, "'%s' cannot override final method of '%s'", ms, class_label(s->owner));
                    continue;
                }
                if (m->tparam_count || s->tparam_count) {
                    error(S, at, "generic method '%s' cannot override or be overridden yet", ms);
                    continue;
                }
                if (access_rank(m->modifiers) < access_rank(s->modifiers)) {
                    error(S, at, "'%s' cannot reduce the access of the method it overrides in '%s' (it is %s)", ms,
                          class_label(s->owner),
                          (s->modifiers & MOD_PUBLIC) ? "public" : (s->modifiers & MOD_PROTECTED) ? "protected"
                                                                                                    : "package-private");
                    continue;
                }
                Type sret = seen_from(s->ret, s, self);
                bool ret_ok = m->ret.kind == TY_VOID ? sret.kind == TY_VOID
                                                     : sret.kind != TY_VOID && (type_eq(m->ret, sret) ||
                                                                                (m->ret.kind == TY_OBJECT &&
                                                                                 is_subtype(m->ret, sret)) ||
                                                                                is_object_type(sret));
                if (sret.kind == TY_ERROR || m->ret.kind == TY_ERROR) ret_ok = true;
                if (!ret_ok) {
                    error(S, at, "'%s' overrides a method of '%s' with incompatible return type: '%s' is not a '%s'",
                          ms, class_label(s->owner), type_name(m->ret), type_name(sret));
                    continue;
                }
                check_override_throws(S, at, m, s);
                if (!m->overrides) m->overrides = s;
                if (c->in_hierarchy && !named && same_cpp_shape(m, s, self)) {
                    m->overload = s->overload;
                    named = true;
                }
            }
        }
        if (!m->overrides && !is_static_method(m) && !c->is_interface) {
            /* Object's toString(), hashCode() and equals(Object). */
            for (size_t k = 0; k < S->object_cls->method_count; k++) {
                if (same_sig(m, S->object_cls->methods[k], self)) m->overrides = S->object_cls->methods[k];
            }
            if (m->overrides) {
                check_override_throws(S, m->decl ? m->decl->name_span : c->decl->name_span, m, m->overrides);
            }
        }
        if (m->override_ann && !m->overrides) {
            error(S, m->decl->name_span, "method '%s' does not override or implement a method from a supertype",
                  signature(S, m));
        }
        m->cpp_override = named;
        if (c->in_hierarchy && !named && m->kind != MK_CTOR && m->kind != MK_DEFAULT_CTOR) {
            m->overload = next_slot(S, m->name);
        }
    }
    /* Bridges for overridden methods known under other C++ names. */
    for (size_t i = 0; i < c->method_count && c->in_hierarchy; i++) {
        MethodSym *m = c->methods[i];
        if (!m->overrides || (m->modifiers & (MOD_STATIC | MOD_PRIVATE))) continue;
        for (size_t k = 0; k < c->super_count; k++) {
            size_t n;
            MethodSym **sm = class_methods(c->supers[k].cls, &n);
            for (size_t j = 0; j < n; j++) {
                MethodSym *s = sm[j];
                if (overridable(s) && same_sig(m, s, self) && !same_cpp(m, s, self) && !s->tparam_count &&
                    s->kind != MK_EQUALS && m->kind != MK_EQUALS) {
                    add_bridge(S, c, &bridges, s, m, self);
                }
            }
        }
    }

    /* Inherited methods. */
    for (size_t k = 0; k < c->super_count; k++) {
        ClassSym *sc = c->supers[k].cls;
        size_t n;
        MethodSym **sm = class_methods(sc, &n);
        for (size_t j = 0; j < n; j++) {
            MethodSym *s = sm[j];
            if (s->kind == MK_CTOR || s->kind == MK_DEFAULT_CTOR || s->kind == MK_BRIDGE) continue;
            if (s->modifiers & MOD_PRIVATE) continue;
            if (is_static_method(s) && (sc->is_interface || s->owner->is_interface)) continue;
            if (s->owner == S->object_cls && !c->is_interface) continue; /* classes have their own */
            MethodSym *e = NULL;
            size_t at = 0;
            for (size_t v = 0; v < vis.len && !e; v++) {
                if (vis.items[v] == s) {
                    e = s;
                } else if (same_sig(vis.items[v], s, self) && is_static_method(vis.items[v]) == is_static_method(s)) {
                    e = vis.items[v];
                    at = v;
                }
            }
            if (!e) {
                vec_push(&vis, s);
                continue;
            }
            if (e == s || e->owner == c || is_static_method(s)) continue;
            if (e->kind == MK_EQUALS || s->kind == MK_EQUALS) {
                /* equals(Object): the runtime dispatches it through coil_equals. */
                if (e->kind == MK_EQUALS && s->kind != MK_EQUALS) vis.items[at] = s;
                continue;
            }
            /* Two inherited methods with one signature. */
            bool e_iface = e->owner->is_interface, s_iface = s->owner->is_interface;
            if (!e_iface && !s_iface) {
                /* From two superclasses: the one that overrides the other,
                 * which is also what C++ picks for virtual bases. */
                if (below(e->owner, s->owner)) continue;
                if (below(s->owner, e->owner)) {
                    vis.items[at] = s;
                    continue;
                }
                if (!e->is_abstract && !s->is_abstract) {
                    error(S, c->decl->name_span, "'%s' inherits '%s' from both '%s' and '%s'; override it", c->qualified,
                          signature(S, s), class_label(e->owner), class_label(s->owner));
                    continue;
                }
            }
            if (s->is_abstract && !e->is_abstract) check_override_throws(S, c->decl->name_span, e, s);
            if (e->is_abstract && !s->is_abstract) {
                vis.items[at] = s;
                if (c->in_hierarchy && !same_cpp(s, e, self)) add_bridge(S, c, &bridges, e, s, self);
            } else if (!e->is_abstract && !s->is_abstract && e_iface && s_iface && e->owner != s->owner) {
                error(S, c->decl->name_span, "'%s' inherits unrelated defaults for '%s' from '%s' and '%s'; override it",
                      c->qualified, signature(S, s), class_label(e->owner), class_label(s->owner));
            } else if (c->in_hierarchy && !same_cpp(e, s, self) && s->owner->library == LIB_NONE) {
                add_bridge(S, c, &bridges, s, e, self);
            }
        }
    }

    for (size_t i = 0; i < c->superclass_count; i++) {
        for (size_t k = i + 1; k < c->superclass_count; k++) check_field_clash(S, c, c->supers[i].cls, c->supers[k].cls);
    }

    /* A concrete class implements every abstract method. */
    if (!c->is_abstract) {
        for (size_t v = 0; v < vis.len; v++) {
            MethodSym *m = vis.items[v];
            if (!m->is_abstract || m->owner == c) continue; /* its own: reported where declared */
            if (c->is_anon) {
                error(S, c->anon_expr->as.new_obj.type->span, "anonymous class '%s' must implement '%s' of '%s'",
                      c->qualified, signature(S, m), class_label(m->owner));
            } else {
                error(S, c->decl->name_span, "class '%s' must be declared abstract or implement '%s' of '%s'",
                      c->qualified, signature(S, m), class_label(m->owner));
            }
            break;
        }
    }
    /* A functional interface: exactly one abstract method. */
    if (c->is_interface) {
        size_t n = 0;
        for (size_t v = 0; v < vis.len; v++) {
            if (vis.items[v]->is_abstract) {
                n++;
                c->sam = vis.items[v];
            }
        }
        c->is_functional = n == 1;
        if (!c->is_functional) c->sam = NULL;
        /* Object's methods, on every interface type. */
        for (size_t i = 0; i < S->object_cls->method_count; i++) {
            MethodSym *om = S->object_cls->methods[i];
            bool have = false;
            for (size_t v = 0; v < vis.len && !have; v++) have = sv_eq(vis.items[v]->name, om->name) && vis.items[v]->param_count == om->param_count;
            if (!have) vec_push(&vis, om);
        }
    }
    for (size_t v = 0; v < vis.len; v++) {
        MethodSym *m = vis.items[v];
        if (m->param_count == 0 && sv_eq_cstr(m->name, "toString") && !c->to_string) c->to_string = m;
        if (m->param_count == 0 && sv_eq_cstr(m->name, "hashCode") && !c->hash_code) c->hash_code = m;
    }
    for (size_t i = 0; i < c->method_count; i++) {
        MethodSym *m = c->methods[i];
        m->is_virtual = c->in_hierarchy && !is_static_method(m) && !(m->modifiers & MOD_PRIVATE) &&
                        !m->tparam_count && m->kind != MK_EQUALS;
    }
    if (bridges.len) {
        MethodSym **all = arena_alloc(S->arena, (c->method_count + bridges.len) * sizeof *all);
        if (c->method_count) memcpy(all, c->methods, c->method_count * sizeof *all);
        memcpy(all + c->method_count, bridges.items, bridges.len * sizeof *all);
        c->methods = all;
        c->method_count += bridges.len;
    }
    c->vis = arena_memdup(S->arena, vis.items, vis.len * sizeof *vis.items);
    c->vis_count = vis.len;
    vec_free(&vis);
    vec_free(&bridges);
    c->link_visit = 2;
}

/* Instance fields of class type hold their objects by value, so a class may
 * not contain itself, directly or through other classes. Also orders the
 * classes so each comes after the classes it contains (C++ needs that). */
static void order_containment(Sema *S, ClassSym *c, ClassVec *out);

/* The classes a field of type t needs defined first: a project class held
 * by value (not a hierarchy class: those live on the heap), and the type
 * arguments of a project generic class or of Optional. */
static void order_field_type(Sema *S, ClassSym *c, FieldSym *f, Type t, ClassVec *out) {
    if (t.kind == TY_OBJECT && t.cls == S->optional_cls) {
        for (unsigned i = 0; i < t.nargs; i++) order_field_type(S, c, f, t.args[i], out); /* holds it by value */
        return;
    }
    if (t.kind != TY_OBJECT || t.cls->library != LIB_NONE) return;
    for (unsigned i = 0; i < t.nargs; i++) order_field_type(S, c, f, t.args[i], out);
    ClassSym *d = t.cls;
    if (d->is_poly) return;
    if (d->visit == 1) {
        error_in(S, c->file, f->decl->name_span,
                 "field '" SV_FMT "' makes '%s' contain itself; objects are values, so a class "
                 "cannot contain an instance of itself%s",
                 SV_ARG(f->name), d->qualified, f->relation_ann ? " (store the other's id in a field instead)" : "");
        return;
    }
    order_containment(S, d, out);
}

static void order_containment(Sema *S, ClassSym *c, ClassVec *out) {
    if (c->visit == 2) return;
    c->visit = 1;
    /* C++ needs base classes defined first. */
    for (size_t i = 0; i < c->super_count; i++) {
        if (c->supers[i].cls->library == LIB_NONE) order_containment(S, c->supers[i].cls, out);
    }
    for (size_t i = 0; i < c->field_count; i++) {
        FieldSym *f = c->fields[i];
        if (is_static_field(f) || f->type.kind != TY_OBJECT || f->is_logger) continue;
        if (f->autowired || f->shared) continue; /* a shared reference, not contained */
        order_field_type(S, c, f, f->type, out);
    }
    c->visit = 2;
    vec_push(out, c);
}

/* Does this top-level statement of a constructor assign field f? */
static bool assigns_field(const Stmt *s, const FieldSym *f) {
    if (s->kind != STMT_EXPR || s->as.expr->kind != EXPR_ASSIGN || s->as.expr->as.assign.compound) return false;
    const Expr *t = s->as.expr->as.assign.target;
    if (t->ref != REF_FIELD || t->sym.field != f) return false;
    return t->kind == EXPR_NAME || t->as.member.object->kind == EXPR_THIS;
}

/* this(...) or super(...) as a statement: its callee's kind, else EXPR_ERROR. */
static ExprKind ctor_call_kind(const Stmt *s) {
    if (s->kind != STMT_EXPR || s->as.expr->kind != EXPR_CALL) return EXPR_ERROR;
    ExprKind k = s->as.expr->as.call.callee->kind;
    return k == EXPR_THIS || k == EXPR_SUPER ? k : EXPR_ERROR;
}

static void check_method_body(Sema *S, MethodSym *m) {
    S->method = m;
    S->loop_depth = S->break_depth = 0;
    S->labels.len = S->label_base = 0;
    S->yield = NULL;
    S->thrown.len = 0;
    S->tp_method = m; /* its type parameters are in scope in the body */
    S->is_static = is_static_method(m);
    S->locals.len = 0;
    for (size_t k = 0; k < m->param_count; k++) {
        const Param *p = &m->decl->params[k];
        Local l = {0};
        l.name = p->name;
        l.type = m->params[k];
        l.is_final = p->is_final;
        l.shared = m->shared_params && m->shared_params[k];
        vec_push(&S->locals, l);
    }
    const Stmt *body = m->decl->body;
    if (m->kind == MK_CTOR && body->as.block.count) {
        /* One this(...), or a super(...) per superclass. */
        const StmtList *list = &body->as.block;
        if (ctor_call_kind(list->items[0]) == EXPR_THIS) {
            m->lead = 1;
            m->this_call = list->items[0]->as.expr;
        } else {
            size_t max = S->cls->superclass_count > 1 ? S->cls->superclass_count : 1;
            while (m->lead < list->count && m->lead < max && ctor_call_kind(list->items[m->lead]) == EXPR_SUPER) m->lead++;
        }
    }
    check_stmt(S, m->decl->body);
    check_thrown(S, 0, m->throws, m->throws_count,
                 m->kind == MK_CTOR ? "catch it, or declare it with 'throws' on the constructor"
                                    : "catch it, or declare it with 'throws' on the method");
    S->tp_method = NULL;
    if (m->kind != MK_CTOR && m->ret.kind != TY_VOID && m->ret.kind != TY_ERROR && !always_returns(m->decl->body)) {
        error(S, m->decl->name_span, "missing return statement in method '" SV_FMT "'", SV_ARG(m->name));
    }
}

/* Pass 4: field initializers, constructor and method bodies of one class. */
static void check_bodies(Sema *S, ClassSym *c) {
    if (c->is_anon) return; /* checked where it is created, with the locals it can see */
    S->file = c->file;
    S->cls = c;
    for (size_t i = 0; i < c->field_count; i++) {
        FieldSym *f = c->fields[i];
        if (!f->decl->init) continue;
        S->method = NULL;
        S->field = f;
        S->is_static = is_static_field(f);
        S->locals.len = 0;
        if (f->decl->init->kind == EXPR_ARRAY_INIT) {
            check_array_init(S, f->decl->init, f->type);
        } else {
            Type t = check_value_to(S, f->decl->init, f->type);
            check_assignable(S, t, f->type, f->decl->init, "");
        }
        check_thrown(S, 0, NULL, 0, "a field initializer cannot throw it; assign the field in a constructor or method");
        S->field = NULL;
    }
    for (size_t i = 0; i < c->ctor_count; i++) {
        MethodSym *m = c->ctors[i];
        if (c->superclass_count) {
            m->super_calls = zalloc(S, c->superclass_count * sizeof *m->super_calls);
            m->super_ctors = zalloc(S, c->superclass_count * sizeof *m->super_ctors);
        }
        if (m->kind == MK_CTOR) check_method_body(S, m);
        if (m->delegate) continue;
        for (size_t s = 0; s < c->superclass_count; s++) {
            if (m->super_ctors[s] || m->super_calls[s]) continue;
            /* Implicit super(): the superclass's no-argument constructor. */
            ClassSym *sc = c->supers[s].cls;
            Span at = m->decl ? m->decl->name_span : c->decl->name_span;
            MethodSym *found = NULL;
            for (size_t k = 0; k < sc->ctor_count && !found; k++) {
                if (sc->ctors[k]->param_count == 0) found = sc->ctors[k];
            }
            if (!found) {
                StrBuf call = {0};
                if (s) sb_printf(&call, SV_FMT ".", SV_ARG(sc->name));
                error(S, at, "'%s' has no no-argument constructor; %s must call %ssuper(...) first", sc->qualified,
                      m->decl ? "this constructor" : "declare a constructor that", call.data ? call.data : "");
                sb_free(&call);
            } else if ((found->modifiers & MOD_PRIVATE) ||
                       (!(found->modifiers & (MOD_PUBLIC | MOD_PROTECTED)) && strcmp(sc->package, c->package) != 0)) {
                error(S, at, "constructor '%s' is not accessible here", signature(S, found));
            } else {
                m->super_ctors[s] = found;
                note_throws(S, found, at);
                check_thrown(S, 0, m->throws, m->throws_count,
                             m->decl ? "declare it with 'throws' on this constructor, which calls super() first"
                                     : "declare a constructor with 'throws', which calls super() first");
            }
        }
        if (m->kind != MK_CTOR) continue;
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
        if (c->methods[i]->kind == MK_USER && c->methods[i]->decl->body) check_method_body(S, c->methods[i]);
    }
    /* this(...) chains must end in a constructor that does not delegate. */
    for (size_t i = 0; i < c->ctor_count; i++) {
        MethodSym *m = c->ctors[i], *p = m->delegate;
        for (size_t steps = 0; p && p != m && steps < c->ctor_count; steps++) p = p->delegate;
        if (p == m) error(S, m->this_call->span, "recursive constructor invocation");
    }
    S->method = NULL;
}

/* Decodes a string literal's lexeme (quotes included). */
static void decode_string(StrBuf *out, StrView lit) {
    for (size_t i = 1; i + 1 < lit.len; i++) {
        char c = lit.ptr[i];
        if (c == '\\' && i + 2 < lit.len) {
            char n = lit.ptr[++i];
            c = n == 'n' ? '\n' : n == 't' ? '\t' : n == 'r' ? '\r' : n == '0' ? '\0' : n;
        }
        sb_append_n(out, &c, 1);
    }
}

/* A constant String expression (Java's compile-time constants, for
 * annotation arguments): a literal, a static final String field with a
 * constant initializer, or '+' of constants. Appends it to `out`. */
static bool const_string(Sema *S, const Expr *e, StrBuf *out, int depth) {
    if (depth > 32) return false;
    switch (e->kind) {
    case EXPR_STRING: decode_string(out, e->as.literal); return true;
    case EXPR_BINARY:
        return e->as.binary.op == TOK_PLUS && e->type.kind == TY_STRING &&
               const_string(S, e->as.binary.lhs, out, depth + 1) && const_string(S, e->as.binary.rhs, out, depth + 1);
    case EXPR_NAME:
    case EXPR_MEMBER: {
        if (e->ref != REF_FIELD) return false;
        const FieldSym *f = e->sym.field;
        if (f->const_text) {
            sb_append(out, f->const_text); /* MediaType.TEXT_PLAIN_VALUE */
            return true;
        }
        unsigned need = MOD_STATIC | MOD_FINAL;
        if ((f->modifiers & need) != need || f->type.kind != TY_STRING || !f->decl || !f->decl->init) return false;
        return const_string(S, f->decl->init, out, depth + 1);
    }
    default: return false;
    }
}

/* A constant String annotation argument, or NULL after an error. */
static const char *fold_string(Sema *S, const Annotation *a, Expr *v) {
    Type t = check_value(S, v);
    if (t.kind == TY_ERROR) return NULL;
    StrBuf b = {0};
    const char *out = NULL;
    if (t.kind != TY_STRING || !const_string(S, v, &b, 0)) {
        error(S, v->span, "@%s argument must be a constant String (a literal or a static final String)",
              qualname_str(S, &a->name));
    } else {
        out = arena_strdup(S->arena, b.data ? b.data : "");
    }
    sb_free(&b);
    return out;
}

/* An annotation argument a spec accepts: `name` (or `alias`). A positional
 * argument is the first spec's, when that is "value". */
typedef struct {
    const char *name;
    const char *alias;
    Expr *value; /* out */
} ArgSpec;

static bool annotation_args(Sema *S, const Annotation *a, ArgSpec *spec, size_t n) {
    bool ok = true;
    for (size_t i = 0; i < a->arg_count; i++) {
        const AnnotationArg *arg = &a->args[i];
        size_t k = n;
        if (!arg->name.len) {
            if (strcmp(spec[0].name, "value") == 0) k = 0;
        } else {
            for (size_t j = 0; j < n && k == n; j++) {
                if (sv_eq_cstr(arg->name, spec[j].name) || (spec[j].alias && sv_eq_cstr(arg->name, spec[j].alias))) {
                    k = j;
                }
            }
        }
        if (k == n) {
            StrBuf names = {0};
            for (size_t j = 0; j < n; j++) {
                sb_printf(&names, "%s%s", j ? (j + 1 == n ? " or " : ", ") : "", spec[j].name);
                if (spec[j].alias) sb_printf(&names, "/%s", spec[j].alias);
            }
            if (arg->name.len) {
                error(S, arg->span, "@%s has no argument '" SV_FMT "' (it takes %s)", qualname_str(S, &a->name),
                      SV_ARG(arg->name), names.data);
            } else {
                error(S, arg->span, "@%s needs named arguments (it takes %s)", qualname_str(S, &a->name), names.data);
            }
            sb_free(&names);
            ok = false;
        } else if (spec[k].value) {
            error(S, arg->span, "duplicate argument '%s' in @%s", spec[k].name, qualname_str(S, &a->name));
            ok = false;
        } else {
            spec[k].value = arg->value;
        }
    }
    return ok;
}

/* java.beans.Introspector.decapitalize: "UserService" -> "userService"; "URL" stays. */
static const char *decapitalize(Sema *S, StrView n) {
    char *s = arena_strndup(S->arena, n.ptr, n.len);
    bool acronym = n.len > 1 && n.ptr[0] >= 'A' && n.ptr[0] <= 'Z' && n.ptr[1] >= 'A' && n.ptr[1] <= 'Z';
    if (n.len && !acronym && s[0] >= 'A' && s[0] <= 'Z') s[0] = (char)(s[0] - 'A' + 'a');
    return s;
}

/* A segment of a route: literal text and {name} variables, not two in a row.
 * Adds the names to those seen. False after an error. */
static bool route_segment(Sema *S, Span sp, const char *full, const char *seg, size_t len, const char **names,
                          size_t *nnames) {
    size_t after = 0; /* where the previous variable ended */
    for (size_t i = 0; i < len; i++) {
        if (seg[i] == '*' || seg[i] == '}') goto bad;
        if (seg[i] != '{') continue;
        size_t end = i + 1;
        while (end < len && (isalnum((unsigned char)seg[end]) || seg[end] == '_')) end++;
        if (end > i + 1 && end < len && seg[end] == ':') {
            error(S, sp, "unsupported path pattern '%s': regular expressions in path variables, such as {%.*s:...}, "
                         "are not supported", full, (int)(end - i - 1), seg + i + 1);
            return false;
        }
        if (end == i + 1 || end == len || seg[end] != '}') goto bad;
        const char *name = arena_strndup(S->arena, seg + i + 1, end - i - 1);
        if (after && i == after) {
            error(S, sp, "unsupported path pattern '%s': variables '{%s}' and '{%s}' need text between them", full,
                  names[*nnames - 1], name);
            return false;
        }
        for (size_t k = 0; k < *nnames; k++) {
            if (strcmp(names[k], name) == 0) {
                error(S, sp, "path '%s' declares variable '%s' twice", full, name);
                return false;
            }
        }
        if (*nnames == 32) {
            error(S, sp, "path '%s' has more than 32 variables", full);
            return false;
        }
        names[(*nnames)++] = name;
        i = end;
        after = end + 1;
    }
    return true;
bad:
    error(S, sp, "unsupported path pattern '%s': use literal segments and {name} variables", full);
    return false;
}

/* "/a" + "b" -> "/a/b", checking the pattern. NULL after an error. */
static const char *join_route(Sema *S, Span sp, const char *prefix, const char *path) {
    StrBuf b = {0};
    if (prefix[0] && prefix[0] != '/') sb_append(&b, "/");
    sb_append(&b, prefix);
    if (path[0] && path[0] != '/') sb_append(&b, "/");
    sb_append(&b, path);
    if (!b.data || !b.data[0]) sb_append(&b, "/");
    const char *full = arena_strdup(S->arena, b.data);
    sb_free(&b);
    const char *names[32];
    size_t nnames = 0;
    for (const char *seg = full + 1; seg;) {
        const char *end = strchr(seg, '/');
        size_t len = end ? (size_t)(end - seg) : strlen(seg);
        if (!route_segment(S, sp, full, seg, len, names, &nnames)) return NULL;
        seg = end ? end + 1 : NULL;
    }
    return full;
}

static bool route_has_var(const char *path, const char *name) {
    size_t n = strlen(name);
    for (const char *p = strchr(path, '{'); p; p = strchr(p + 1, '{')) {
        if (strncmp(p + 1, name, n) == 0 && p[1 + n] == '}') return true;
    }
    return false;
}

static void fold_bool(Sema *S, const Annotation *a, const ArgSpec *arg, bool *out);

static const AnnotationArg *find_arg(const Annotation *a, const char *name);
static int enum_constant(Sema *S, const Annotation *a, const Expr *v, const char *type, const char *const *names);

/* @PageableDefault(size = 10, sort = "name", direction = Direction.DESC) */
static void fold_page_defaults(Sema *S, HandlerParam *hp) {
    const Annotation *a = hp->ann;
    const char *an = qualname_str(S, &a->name);
    bool sort_only = sv_eq_cstr(annotation_simple(a), "SortDefault");
    for (size_t i = 0; i < a->arg_count; i++) {
        const AnnotationArg *arg = &a->args[i];
        const char *n = arena_strndup(S->arena, arg->name.ptr, arg->name.len);
        bool number = !sort_only && (strcmp(n, "size") == 0 || strcmp(n, "page") == 0 || !n[0] || strcmp(n, "value") == 0);
        bool sort = strcmp(n, "sort") == 0 || (sort_only && (!n[0] || strcmp(n, "value") == 0));
        if (number) {
            if (arg->is_list || arg->nested || check_value(S, arg->value).kind == TY_ERROR) continue;
            int64_t least = strcmp(n, "page") == 0 ? 0 : 1;
            if (arg->value->kind != EXPR_INT || arg->value->value.i < least) {
                error(S, arg->span, "@%s argument '%s' must be a whole number from %d", an, n[0] ? n : "size", (int)least);
            } else if (least) {
                hp->page_size = arg->value->value.i;
            } else {
                hp->page = arg->value->value.i;
            }
        } else if (sort) {
            size_t count = arg->is_list ? arg->list_count : 1;
            hp->sort = zalloc(S, (count + 1) * sizeof *hp->sort);
            for (size_t k = 0; k < count; k++) {
                const AnnotationArg *one = arg->is_list ? &arg->list[k] : arg;
                const char *text = one->nested ? NULL : fold_string(S, a, one->value);
                if (text) hp->sort[hp->sort_count++] = text;
            }
        } else if (strcmp(n, "direction") == 0 && !arg->is_list && !arg->nested) {
            static const char *const names[] = {"ASC", "DESC", NULL};
            hp->sort_descending = enum_constant(S, a, arg->value, "Direction", names) == 1;
        } else {
            error(S, arg->span, "@%s has no argument '%s' (it takes %ssort and direction)", an, n,
                  sort_only ? "" : "size, page, ");
        }
    }
}

static void fold_handler(Sema *S, ClassSym *c, MethodSym *m) {
    ArgSpec rs[] = {{"value", "path", NULL}, {"produces", NULL, NULL}};
    if (!annotation_args(S, m->route_ann, rs, 2)) return;
    const char *path = rs[0].value ? fold_string(S, m->route_ann, rs[0].value) : "";
    if (rs[1].value) m->produces = fold_string(S, m->route_ann, rs[1].value);
    if (!path || !c->route_prefix) return;
    m->route_path = join_route(S, m->route_ann->span, c->route_prefix, path);
    for (size_t k = 0; k < m->param_count; k++) {
        HandlerParam *hp = &m->hparams[k];
        if (!hp->ann) continue;
        const Annotation *pa = hp->ann;
        if (hp->kind == HP_PRINCIPAL) {
            ArgSpec none[] = {{"errorOnInvalidType", NULL, NULL}};
            bool error_on_invalid;
            if (annotation_args(S, pa, none, 1)) fold_bool(S, pa, &none[0], &error_on_invalid);
            continue;
        }
        if (hp->kind == HP_PAGEABLE || hp->kind == HP_SORT) {
            fold_page_defaults(S, hp);
            continue;
        }
        /* name, required, defaultValue: as many as the annotation takes */
        ArgSpec ps[] = {{"value", "name", NULL}, {"required", NULL, NULL}, {"defaultValue", NULL, NULL}};
        Expr *name = NULL, *required = NULL, *def = NULL;
        if (hp->kind == HP_PART && sv_eq_cstr(annotation_simple(pa), "RequestParam")) {
            if (!annotation_args(S, pa, ps, 3)) continue;
            name = ps[0].value;
            required = ps[1].value;
            if (ps[2].value) error(S, ps[2].value->span, "a MultipartFile cannot have a defaultValue");
        } else if (hp->kind == HP_BODY) {
            ArgSpec bs[] = {{"required", NULL, NULL}};
            if (!annotation_args(S, pa, bs, 1)) continue;
            required = bs[0].value;
        } else {
            if (!annotation_args(S, pa, ps, hp->kind == HP_PATH ? 1 : hp->kind == HP_PART ? 2 : 3)) continue;
            name = ps[0].value;
            required = ps[1].value;
            def = ps[2].value;
        }
        if (name) {
            const char *v = fold_string(S, pa, name);
            if (v && v[0]) hp->name = v;
        }
        if (required) {
            Type t = check_value(S, required);
            if (t.kind != TY_ERROR && required->kind != EXPR_BOOL) {
                error(S, required->span, "@%s argument 'required' must be true or false", qualname_str(S, &pa->name));
            } else if (required->kind == EXPR_BOOL) {
                hp->required = required->as.boolean;
            }
        }
        if (def) {
            hp->default_value = fold_string(S, pa, def);
            hp->required = false; /* Spring: a default makes it optional */
        }
        if (hp->kind == HP_PATH && m->route_path && !route_has_var(m->route_path, hp->name)) {
            error(S, pa->span, "@PathVariable '%s' is not a variable of path '%s'", hp->name, m->route_path);
        }
    }
}

/* ---- Entities (coil.data) ---- */

/* Hibernate's snake-case naming strategy, Spring Boot's default, which also
 * applies to names given in annotations: "OrderItem" -> "order_item". */
static const char *snake_case(Sema *S, StrView n) {
    StrBuf b = {0};
    sb_append(&b, "");
    for (size_t i = 0; i < n.len; i++) {
        unsigned char c = (unsigned char)n.ptr[i];
        if (i > 0 && i + 1 < n.len && isupper(c)) {
            unsigned char before = (unsigned char)n.ptr[i - 1], after = (unsigned char)n.ptr[i + 1];
            if ((islower(before) || isdigit(before)) && (islower(after) || isdigit(after))) sb_append(&b, "_");
        }
        char out = c == '.' ? '_' : (char)tolower(c);
        sb_append_n(&b, &out, 1);
    }
    const char *s = arena_strdup(S->arena, b.data);
    sb_free(&b);
    return s;
}

/* The ::coil::data::ColumnType that stores a t, or NULL. */
static const char *column_type(Type t) {
    switch (t.kind) {
    case TY_STRING: return "String";
    case TY_INT: return "Int";
    case TY_DOUBLE: return "Double";
    case TY_FLOAT: return "Float";
    case TY_BOOL: return "Boolean";
    case TY_CHAR: return "Char";
    case TY_OBJECT: {
        static const char *const names[] = {"Date", "DateTime", "Instant", "UUID"};
        if (t.cls->library != LIB_UTIL || strcmp(t.cls->package, "coil.util") != 0) return NULL;
        for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
            if (sv_eq_cstr(t.cls->name, names[i])) return names[i];
        }
        return NULL;
    }
    default: return NULL;
    }
}

static void fold_bool(Sema *S, const Annotation *a, const ArgSpec *arg, bool *out) {
    if (!arg->value || check_value(S, arg->value).kind == TY_ERROR) return;
    if (arg->value->kind == EXPR_BOOL) {
        *out = arg->value->as.boolean;
    } else {
        error(S, arg->value->span, "@%s argument '%s' must be true or false", qualname_str(S, &a->name), arg->name);
    }
}

/* @GeneratedValue, with strategy = GenerationType.IDENTITY or AUTO: the same here. */
static void check_generated(Sema *S, const FieldSym *f) {
    const Annotation *a = f->generated_ann;
    if (!f->id_ann) {
        error(S, a->span, "@GeneratedValue is only allowed on the @Id field");
    } else if (f->type.kind != TY_INT && f->type.kind != TY_ERROR) {
        error(S, a->span, "a generated @Id must be an Int, not '%s'", type_name(f->type));
    }
    ArgSpec spec[] = {{"strategy", NULL, NULL}};
    if (!annotation_args(S, a, spec, 1) || !spec[0].value) return;
    const Expr *v = spec[0].value;
    const char *owner = v->kind == EXPR_MEMBER ? expr_path(S, v->as.member.object) : NULL;
    ClassSym *c = NULL;
    if (owner) c = strchr(owner, '.') ? find_class(S, owner) : lookup_class_name(S, S->file, sv_from_cstr(owner));
    if (!c && owner && strcmp(owner, "GenerationType") == 0) {
        error(S, v->as.member.object->span,
              "cannot find symbol 'GenerationType' (missing 'import coil.data.GenerationType;'?)");
    } else if (!c || c->library != LIB_GENERATION_TYPE ||
               !(sv_eq_cstr(v->as.member.name, "IDENTITY") || sv_eq_cstr(v->as.member.name, "AUTO"))) {
        error(S, v->span, "@GeneratedValue supports only GenerationType.IDENTITY and GenerationType.AUTO, which both "
                          "let the database number the rows");
    }
}

/* Two fields of an entity can't share a column. */
static void check_column_free(Sema *S, const ClassSym *c, const FieldSym *f) {
    for (size_t i = 0; i < c->field_count; i++) {
        const FieldSym *o = c->fields[i];
        if (o == f || !o->column || strcmp(o->column, f->column) != 0) continue;
        error(S, f->decl->name_span, "column '%s' of entity '%s' is already mapped by field '" SV_FMT "'", f->column,
              c->qualified, SV_ARG(o->name));
        break;
    }
}

static bool element_type(const Sema *S, Type t, Type *out);
static const AnnotationArg *find_arg(const Annotation *a, const char *name);
static int enum_constant(Sema *S, const Annotation *a, const Expr *v, const char *type, const char *const *names);

/* @Column's arguments: those given replace what is there. */
static void fold_column_args(Sema *S, const Annotation *a, const char **name, int64_t *length, bool *nullable,
                             bool *unique) {
    ArgSpec spec[] = {{"name", NULL, NULL}, {"nullable", NULL, NULL}, {"unique", NULL, NULL}, {"length", NULL, NULL}};
    if (!annotation_args(S, a, spec, 4)) return;
    const char *given = spec[0].value ? fold_string(S, a, spec[0].value) : NULL;
    if (given && given[0]) *name = snake_case(S, sv_from_cstr(given));
    fold_bool(S, a, &spec[1], nullable);
    fold_bool(S, a, &spec[2], unique);
    Expr *len = spec[3].value;
    if (!len || check_value(S, len).kind == TY_ERROR) return;
    if (len->kind != EXPR_INT || len->value.i < 1 || len->value.i > INT32_MAX) {
        error(S, len->span, "@%s argument 'length' must be a positive whole number", qualname_str(S, &a->name));
    } else {
        *length = len->value.i;
    }
}

static bool is_embeddable(Type t) {
    return t.kind == TY_OBJECT && t.cls->library == LIB_NONE && t.cls->entity_anns[EA_EMBEDDABLE];
}

static void fold_column(Sema *S, ClassSym *c, FieldSym *f) {
    const char *type = column_type(f->type);
    if (is_embeddable(f->type) && !f->json_type_ann) {
        if (f->column_ann || f->id_ann) {
            const Annotation *a = f->id_ann ? f->id_ann : f->column_ann;
            error(S, a->span, f->id_ann ? "@%s cannot be used on an embedded object: composite keys are not supported yet"
                                        : "@%s cannot be used on an embedded object; use @AttributeOverride",
                  qualname_str(S, &a->name));
        }
        f->embedded = true;
        return;
    }
    if (f->embedded_ann || f->override_count) {
        const Annotation *a = f->embedded_ann ? f->embedded_ann : f->override_anns[0];
        error(S, a->span, "@%s needs a field of an @Embeddable class, not '%s'", qualname_str(S, &a->name), type_name(f->type));
        return;
    }
    if (f->json_type_ann) {
        static const char *const names[] = {"JSON", NULL};
        const Annotation *a = f->json_type_ann;
        ArgSpec spec[] = {{"value", NULL, NULL}};
        if (!annotation_args(S, a, spec, 1)) return;
        if (!spec[0].value) {
            error(S, a->span, "@JdbcTypeCode needs a type: @JdbcTypeCode(SqlTypes.JSON)");
            return;
        }
        if (enum_constant(S, a, spec[0].value, "SqlTypes", names) < 0) return;
        if (f->id_ann) {
            error(S, a->span, "the @Id field cannot be JSON");
            return;
        }
        if (f->type.kind == TY_ERROR) return;
        if (!json_body_type_ok(S, f->type, 0)) {
            error(S, f->decl->type->span, "field '" SV_FMT "' of type '%s' cannot be read from JSON; use a builtin type, a "
                                          "class, or a List, Set or Map of those",
                  SV_ARG(f->name), type_name(f->type));
            return;
        }
        type = "Json";
        S->uses_json = true;
    }
    if (!type) {
        Type el;
        bool many = element_type(S, f->type, &el);
        if (!many) el = f->type;
        if (el.kind == TY_OBJECT && el.cls->entity_ann) {
            error(S, f->decl->type->span, "field '" SV_FMT "' of entity '%s' refers to entity '%s': say how with %s, or "
                                          "leave it out with @Transient",
                  SV_ARG(f->name), c->qualified, el.cls->qualified,
                  many ? "@OneToMany or @ManyToMany" : "@ManyToOne or @OneToOne");
        } else if (f->type.kind != TY_ERROR) {
            error(S, f->decl->type->span,
                  "field '" SV_FMT "' of entity '%s' has type '%s', which has no column type; store it as JSON "
                  "with @JdbcTypeCode(SqlTypes.JSON), make its class @Embeddable, or leave it out with @Transient",
                  SV_ARG(f->name), c->qualified, type_name(f->type));
        }
        return;
    }
    f->column = snake_case(S, f->name);
    f->column_type = type;
    f->column_length = 255;
    f->column_nullable = true;
    if (f->column_ann) {
        fold_column_args(S, f->column_ann, &f->column, &f->column_length, &f->column_nullable, &f->column_unique);
    }
    if (f->id_ann) f->column_nullable = false;
    check_column_free(S, c, f);
}

/* ---- Relations between entities ---- */

/* @ManyToOne, @OneToMany, ...: the kind, and the entity it leads to. */
static void find_relation(Sema *S, ClassSym *c, FieldSym *f) {
    const Annotation *a = f->relation_ann;
    const char *an = qualname_str(S, &a->name);
    StrView simple = annotation_simple(a);
    bool many = sv_eq_cstr(simple, "OneToMany") || sv_eq_cstr(simple, "ManyToMany");
    if (f->id_ann || f->generated_ann || f->column_ann) {
        error(S, a->span, "a @%s field cannot have @%s%s", an, f->id_ann ? "Id" : f->generated_ann ? "GeneratedValue" : "Column",
              f->column_ann && !many ? "; use @JoinColumn" : "");
        return;
    }
    if ((f->join_column_ann && many) || (f->join_table_ann && !sv_eq_cstr(simple, "ManyToMany"))) {
        const Annotation *j = f->join_column_ann && many ? f->join_column_ann : f->join_table_ann;
        error(S, j->span, "@%s cannot be used with @%s%s", qualname_str(S, &j->name), an,
              sv_eq_cstr(simple, "OneToMany") ? "; the other entity's @ManyToOne field has the column" : "");
        return;
    }
    if (f->type.kind == TY_ERROR) return;
    Type el = f->type;
    bool holds = !many || (f->type.kind == TY_OBJECT && (f->type.cls == S->list_cls || f->type.cls == S->set_cls) &&
                           element_type(S, f->type, &el));
    if (!holds || el.kind != TY_OBJECT || !el.cls->entity_ann) {
        error(S, f->decl->type->span, "a @%s field must be %s, not '%s'", an,
              many ? "a List or Set of an @Entity class" : "an @Entity class", type_name(f->type));
        return;
    }
    f->relation = !many ? REL_TO_ONE : sv_eq_cstr(simple, "OneToMany") ? REL_ONE_TO_MANY : REL_MANY_TO_MANY;
    f->target = el.cls;
    (void)c;
}

static const AnnotationArg *find_arg(const Annotation *a, const char *name) {
    for (size_t i = 0; i < a->arg_count; i++) {
        if (sv_eq_cstr(a->args[i].name, name)) return &a->args[i];
    }
    return NULL;
}

/* An argument such as CascadeType.ALL: its index in names, or -1 after an error. */
static int enum_constant(Sema *S, const Annotation *a, const Expr *v, const char *type, const char *const *names) {
    const char *owner = v->kind == EXPR_MEMBER ? expr_path(S, v->as.member.object) : NULL;
    ClassSym *c = NULL;
    if (owner) c = strchr(owner, '.') ? find_class(S, owner) : lookup_class_name(S, S->file, sv_from_cstr(owner));
    if (!c && owner && strcmp(owner, type) == 0) {
        error(S, v->as.member.object->span, "cannot find symbol '%s' (missing 'import coil.data.%s;'?)", type, type);
        return -1;
    }
    if (c && c->library == LIB_GENERATION_TYPE && sv_eq_cstr(c->name, type)) {
        for (int i = 0; names[i]; i++) {
            if (sv_eq_cstr(v->as.member.name, names[i])) return i;
        }
    }
    StrBuf b = {0};
    for (int i = 0; names[i]; i++) sb_printf(&b, "%s%s", i ? ", " : "", names[i]);
    if (v->kind != EXPR_ERROR) {
        error(S, v->span, "@%s needs a constant of %s here: %s", qualname_str(S, &a->name), type, b.data);
    }
    sb_free(&b);
    return -1;
}

static void fold_cascade(Sema *S, FieldSym *f) {
    static const char *const names[] = {"ALL", "PERSIST", "MERGE", "REMOVE", "REFRESH", "DETACH", NULL};
    /* Nothing is ever refreshed or detached: entities are values. */
    static const unsigned bits[] = {CASCADE_PERSIST | CASCADE_MERGE | CASCADE_REMOVE, CASCADE_PERSIST, CASCADE_MERGE,
                                    CASCADE_REMOVE, 0, 0};
    const AnnotationArg *arg = find_arg(f->relation_ann, "cascade");
    if (!arg) return;
    size_t n = arg->is_list ? arg->list_count : 1;
    for (size_t i = 0; i < n; i++) {
        const AnnotationArg *one = arg->is_list ? &arg->list[i] : arg;
        if (one->nested) {
            error(S, one->span, "@%s needs a constant of CascadeType here", qualname_str(S, &f->relation_ann->name));
            continue;
        }
        int k = enum_constant(S, f->relation_ann, one->value, "CascadeType", names);
        if (k >= 0) f->cascade |= bits[k];
    }
}

/* @JoinColumn's name, if given. */
static const char *join_column_name(Sema *S, const Annotation *a, FieldSym *details) {
    ArgSpec spec[] = {{"name", NULL, NULL}, {"nullable", NULL, NULL}, {"unique", NULL, NULL}};
    if (!annotation_args(S, a, spec, details ? 3 : 1)) return NULL;
    if (details) {
        fold_bool(S, a, &spec[1], &details->column_nullable);
        fold_bool(S, a, &spec[2], &details->column_unique);
    }
    const char *name = spec[0].value ? fold_string(S, a, spec[0].value) : NULL;
    return name && name[0] ? snake_case(S, sv_from_cstr(name)) : NULL;
}

/* joinColumns = @JoinColumn(name = "..."), of a @JoinTable. */
static const char *join_table_column(Sema *S, const Annotation *a, const char *arg_name) {
    const AnnotationArg *arg = find_arg(a, arg_name);
    if (!arg) return NULL;
    if (arg->is_list && arg->list_count == 1) arg = &arg->list[0];
    if (!arg->nested) {
        error(S, arg->span, "@%s argument '%s' must be one @JoinColumn(name = \"...\")", qualname_str(S, &a->name),
              arg_name);
        return NULL;
    }
    LibraryKind k = resolve_annotation(S, arg->nested);
    if (k == LIB_JOIN_COLUMN) return join_column_name(S, arg->nested, NULL);
    if (k != LIB_NONE) error(S, arg->span, "@%s argument '%s' must be a @JoinColumn", qualname_str(S, &a->name), arg_name);
    return NULL;
}

/* Does an entity that extends c get c's fields? */
static bool is_persistent(const ClassSym *c) { return c->entity_ann || c->entity_anns[EA_MAPPED_SUPERCLASS]; }

static const FieldSym *id_field(const ClassSym *c) {
    for (; c; c = c->superclass ? c->superclass->cls : NULL) {
        for (size_t i = 0; is_persistent(c) && i < c->field_count; i++) {
            if (c->fields[i]->id_ann) return c->fields[i];
        }
    }
    return NULL;
}

static const char *join_words(Sema *S, const char *a, const char *b) {
    StrBuf s = {0};
    sb_printf(&s, "%s_%s", a, b);
    const char *r = arena_strdup(S->arena, s.data);
    sb_free(&s);
    return r;
}

/* ---- @UniqueConstraint and @Index ---- */

/* A column that one may name. */
typedef struct {
    const char *name, *property;
    const char *table; /* JOINED: which of the tables has it */
    bool id;           /* which all of them have */
} Named;
typedef Vec(Named) NamedVec;
typedef Vec(TableIndex) IndexVec;
typedef Vec(const char *) TargetVec;

/* SQL names don't differ by case. */
static bool same_name(const char *a, const char *b) {
    while (*a && tolower((unsigned char)*a) == tolower((unsigned char)*b)) a++, b++;
    return !*a && !*b;
}

/* Hibernate's kind of name: a prefix and a hash of what it is of. */
static const char *index_name(Sema *S, const char *table, const TableIndex *x) {
    StrBuf b = {0};
    sb_printf(&b, "%s", table);
    for (size_t i = 0; i < x->column_count; i++) sb_printf(&b, ",%s%s", x->columns[i], x->descending[i] ? " desc" : "");
    uint64_t hash = 14695981039346656037u; /* FNV-1a */
    for (size_t i = 0; i < b.len; i++) hash = (hash ^ (unsigned char)b.data[i]) * 1099511628211u;
    b.len = 0;
    sb_printf(&b, "%s%016" PRIx64, x->constraint ? "UK" : "IDX", hash);
    const char *name = arena_strdup(S->arena, b.data);
    sb_free(&b);
    return name;
}

static const Named *find_named(Sema *S, const Annotation *a, const char *table, const NamedVec *cols, const char *text) {
    for (size_t i = 0; i < cols->len; i++) {
        if (same_name(cols->items[i].name, text)) return &cols->items[i];
    }
    /* A field's name, or an embedded object's, is a likely mistake. */
    StrBuf b = {0};
    size_t n = strlen(text), found = 0;
    for (size_t i = 0; i < cols->len; i++) {
        const char *p = cols->items[i].property;
        if (strncmp(p, text, n) != 0 || (p[n] != '\0' && p[n] != '.')) continue;
        sb_printf(&b, "%s'%s'", found++ ? ", " : "", cols->items[i].name);
    }
    const char *what = a->name.parts[a->name.count - 1].ptr[0] == 'I' ? "index" : "unique constraint";
    if (found) {
        error(S, a->span, "Unable to create %s on table '%s': database column '%s' not found; the column%s of field '%s' %s %s",
              what, table, text, found > 1 ? "s" : "", text, found > 1 ? "are" : "is", b.data);
    } else {
        for (size_t i = 0; i < cols->len; i++) sb_printf(&b, "%s%s", i ? ", " : "", cols->items[i].name);
        error(S, a->span, "Unable to create %s on table '%s': database column '%s' not found (it has %s)", what, table, text,
              b.data ? b.data : "none");
    }
    sb_free(&b);
    return NULL;
}

/* Adds a column, such as "name DESC" of a columnList, to x. */
static bool index_column(Sema *S, const Annotation *a, const char *table, const NamedVec *cols, const char *text,
                         bool descending, TableIndex *x, const char **target) {
    const Named *c = find_named(S, a, table, cols, text);
    if (!c) return false;
    for (size_t i = 0; i < x->column_count; i++) {
        if (strcmp(x->columns[i], c->name) != 0) continue;
        error(S, a->span, "@%s names column '%s' twice", qualname_str(S, &a->name), c->name);
        return false;
    }
    if (c->table && !c->id) {
        if (*target && strcmp(*target, c->table) != 0) {
            error(S, a->span, "@%s names columns of the tables '%s' and '%s': with InheritanceType.JOINED they are in "
                              "different tables", qualname_str(S, &a->name), *target, c->table);
            return false;
        }
        *target = c->table;
    }
    const char **names = arena_alloc(S->arena, (x->column_count + 1) * sizeof *names);
    bool *desc = arena_alloc(S->arena, (x->column_count + 1) * sizeof *desc);
    if (x->column_count) {
        memcpy(names, x->columns, x->column_count * sizeof *names);
        memcpy(desc, x->descending, x->column_count * sizeof *desc);
    }
    names[x->column_count] = c->name;
    desc[x->column_count++] = descending;
    x->columns = names;
    x->descending = desc;
    return true;
}

/* "a, b DESC" */
static bool column_list(Sema *S, const Annotation *a, const char *table, const NamedVec *cols, const char *list,
                        TableIndex *x, const char **target) {
    for (const char *p = list;;) {
        size_t len = strcspn(p, ",");
        char *part = arena_strndup(S->arena, p, len), *word[3] = {0};
        size_t words = 0;
        for (char *q = part; *q && words < 3;) {
            while (isspace((unsigned char)*q)) *q++ = '\0';
            if (!*q) break;
            word[words++] = q;
            while (*q && !isspace((unsigned char)*q)) q++;
        }
        if (!words) {
            error(S, a->span, "@%s has an empty column in columnList \"%s\"", qualname_str(S, &a->name), list);
            return false;
        }
        bool descending = words > 1 && same_name(word[1], "desc");
        if (words > 2 || (words > 1 && !descending && !same_name(word[1], "asc"))) {
            error(S, a->span, "@%s columnList \"%s\": only ASC or DESC can follow column '%s'", qualname_str(S, &a->name), list,
                  word[0]);
            return false;
        }
        if (!index_column(S, a, table, cols, word[0], descending, x, target)) return false;
        if (!p[len]) return true;
        p += len + 1;
    }
}

/* One @UniqueConstraint or @Index. `target` becomes the JOINED table that has its columns. */
static bool fold_index(Sema *S, const Annotation *a, bool constraint, const char *table, const NamedVec *cols,
                       TableIndex *x, const char **target) {
    ArgSpec spec[] = {{"name", NULL, NULL}, {constraint ? "columnNames" : "columnList", NULL, NULL}, {"unique", NULL, NULL}};
    if (!annotation_args(S, a, spec, constraint ? 2 : 3)) return false;
    x->constraint = x->unique = constraint;
    x->span = a->span;
    x->file = S->file;
    if (!constraint) fold_bool(S, a, &spec[2], &x->unique);
    if (spec[0].value) {
        x->name = fold_string(S, a, spec[0].value);
        if (!x->name) return false;
        if (strlen(x->name) > 63) { /* PostgreSQL's limit; MySQL's is 64 */
            error(S, a->span, "@%s name '%s' is longer than 63 characters", qualname_str(S, &a->name), x->name);
            return false;
        }
    }
    const AnnotationArg *arg = find_arg(a, spec[1].name);
    if (!arg) {
        error(S, a->span, "@%s needs %s", qualname_str(S, &a->name), constraint ? "columnNames = {...}" : "columnList = \"...\"");
        return false;
    }
    if (!constraint) {
        const char *list = fold_string(S, a, arg->value);
        if (!list || !column_list(S, a, table, cols, list, x, target)) return false;
    } else {
        size_t n = arg->is_list ? arg->list_count : 1;
        for (size_t i = 0; i < n; i++) {
            const char *name = fold_string(S, a, arg->is_list ? arg->list[i].value : arg->value);
            if (!name || !index_column(S, a, table, cols, name, false, x, target)) return false;
        }
        if (!n) {
            error(S, a->span, "@%s needs at least one column", qualname_str(S, &a->name));
            return false;
        }
    }
    return true;
}

static void add_index(Sema *S, TableIndex **list, size_t *count, const char *table, TableIndex x) {
    if (!x.name || !x.name[0]) x.name = index_name(S, table, &x);
    TableIndex *all = arena_alloc(S->arena, (*count + 1) * sizeof *all);
    if (*count) memcpy(all, *list, *count * sizeof *all);
    all[(*count)++] = x;
    *list = all;
}

/* The annotations of an argument, one or several in braces; `out` gets those without mistakes. */
static void fold_index_arg(Sema *S, const Annotation *a, bool constraint, const char *table, const NamedVec *cols,
                           IndexVec *out, TargetVec *targets) {
    const char *arg_name = constraint ? "uniqueConstraints" : "indexes";
    const AnnotationArg *arg = find_arg(a, arg_name);
    if (!arg) return;
    size_t n = arg->is_list ? arg->list_count : 1;
    for (size_t i = 0; i < n; i++) {
        const AnnotationArg *one = arg->is_list ? &arg->list[i] : arg;
        LibraryKind k = one->nested ? resolve_annotation(S, one->nested) : LIB_NONE;
        if (one->nested && k == LIB_NONE) continue;
        if (k != (constraint ? LIB_UNIQUE_CONSTRAINT : LIB_INDEX)) {
            error(S, one->span, "@%s argument '%s' must be %s", qualname_str(S, &a->name), arg_name,
                  constraint ? "a @UniqueConstraint" : "an @Index");
            continue;
        }
        TableIndex x = {0};
        const char *target = NULL;
        if (!fold_index(S, one->nested, constraint, table, cols, &x, &target)) continue;
        vec_push(out, x);
        vec_push(targets, target);
    }
}

/* @Table's uniqueConstraints and indexes. Needs every entity's columns. */
static void fold_table_indexes(Sema *S, ClassSym *c) {
    const Annotation *a = c->table_ann;
    if (!c->table || !a || (!find_arg(a, "uniqueConstraints") && !find_arg(a, "indexes"))) return;
    S->file = c->file;
    S->cls = c;
    S->method = NULL;
    S->field = NULL;
    S->is_static = true;
    S->locals.len = 0;
    if (c->inheritance == INHERIT_TABLE_PER_CLASS && c->is_abstract) {
        error(S, a->span, "'%s' has no table for constraints and indexes: with InheritanceType.TABLE_PER_CLASS, declare "
                          "them on its subclasses", c->qualified);
        return;
    }
    NamedVec cols = {0};
    bool single = c->inheritance == INHERIT_SINGLE_TABLE;
    if (single) {
        Named kind = {c->discriminator, c->discriminator, NULL, false};
        vec_push(&cols, kind);
    }
    /* In a single table, the columns of subclasses too. */
    size_t classes = single ? c->family_count : 1;
    for (size_t i = 0; i < classes; i++) {
        const ClassSym *e = single ? c->family[i] : c;
        for (size_t k = 0; k < e->column_count; k++) {
            const EntityColumn *col = &e->columns[k];
            bool have = false;
            for (size_t j = 0; j < cols.len && !have; j++) have = strcmp(cols.items[j].name, col->name) == 0;
            if (have) continue;
            Named named = {col->name, col->property, c->inheritance == INHERIT_JOINED ? col->table : NULL,
                           col->path[col->depth - 1]->id_ann != NULL};
            vec_push(&cols, named);
        }
    }
    IndexVec found = {0};
    TargetVec targets = {0};
    fold_index_arg(S, a, true, c->table, &cols, &found, &targets);
    fold_index_arg(S, a, false, c->table, &cols, &found, &targets);
    for (size_t i = 0; i < found.len; i++) {
        ClassSym *owner = c;
        while (targets.items[i] && owner->entity_parent && strcmp(owner->table, targets.items[i]) != 0) {
            owner = owner->entity_parent;
        }
        add_index(S, &owner->indexes, &owner->index_count, owner->table, found.items[i]);
    }
    vec_free(&cols);
    vec_free(&found);
    vec_free(&targets);
}

/* Columns and tables of a relation. Needs every entity's own columns. */
static void fold_relation(Sema *S, ClassSym *c, FieldSym *f) {
    const Annotation *a = f->relation_ann;
    const char *an = qualname_str(S, &a->name);
    const FieldSym *own_id = id_field(c), *id = id_field(f->target);
    bool many = f->relation != REL_TO_ONE, one_to_many = f->relation == REL_ONE_TO_MANY;
    if (many && !c->entity_ann) {
        error(S, a->span, "a @%s field cannot be in a @MappedSuperclass; declare it in the entities", an);
        return;
    }
    if ((many && (!own_id || !own_id->column)) || !id || !id->column) return; /* reported */

    /* fetch, cascade, then optional / mappedBy, orphanRemoval */
    ArgSpec spec[] = {{"fetch", NULL, NULL}, {"cascade", NULL, NULL}, {many ? "mappedBy" : "optional", NULL, NULL},
                      {"orphanRemoval", NULL, NULL}};
    if (!many && find_arg(a, "mappedBy")) {
        error(S, a->span, "@%s cannot have 'mappedBy': objects are values, so '%s' and '%s' cannot contain each other; "
                          "declare the relation on one side, and find the other with a repository query",
              an, c->qualified, f->target->qualified);
        return;
    }
    if (!annotation_args(S, a, spec, one_to_many ? 4 : 3)) return;
    static const char *const fetch_types[] = {"LAZY", "EAGER", NULL};
    if (spec[0].value) enum_constant(S, a, spec[0].value, "FetchType", fetch_types);
    fold_cascade(S, f);

    if (!many) {
        bool optional = true;
        fold_bool(S, a, &spec[2], &optional);
        const char *type = id->column_type;
        f->column_nullable = true;
        f->column_unique = sv_eq_cstr(annotation_simple(a), "OneToOne");
        const char *name = f->join_column_ann ? join_column_name(S, f->join_column_ann, f) : NULL;
        f->column = name ? name : join_words(S, snake_case(S, f->name), id->column);
        f->column_type = type;
        f->column_length = id->column_length;
        if (!optional) f->column_nullable = false;
        check_column_free(S, c, f);
        return;
    }

    const char *mapped = spec[2].value ? fold_string(S, a, spec[2].value) : NULL;
    if (spec[2].value && !mapped) return;
    if (mapped) {
        RelationKind want = one_to_many ? REL_TO_ONE : REL_MANY_TO_MANY;
        for (const ClassSym *t = f->target; t && !f->mapped_by; t = t->superclass ? t->superclass->cls : NULL) {
            for (size_t i = 0; is_persistent(t) && i < t->field_count; i++) {
                const FieldSym *o = t->fields[i];
                if (!sv_eq_cstr(o->name, mapped) || o->relation != want) continue;
                for (const ClassSym *up = c; up; up = up->entity_parent) {
                    if (o->target == up) f->mapped_by = o; /* or it refers to a superclass */
                }
            }
        }
        if (!f->mapped_by || (f->mapped_by->relation_ann && find_arg(f->mapped_by->relation_ann, "mappedBy"))) {
            error(S, spec[2].value->span, "'%s' is not a @%s field of '%s' that refers to '%s'", mapped,
                  one_to_many ? "ManyToOne" : "ManyToMany", f->target->qualified, c->qualified);
            f->mapped_by = NULL;
            f->relation = REL_NONE;
            return;
        }
    }
    if (one_to_many) {
        if (!mapped) {
            error(S, a->span, "@%s needs mappedBy = \"...\", the @ManyToOne field of '%s' that refers to '%s'", an,
                  f->target->qualified, c->qualified);
            f->relation = REL_NONE;
        }
        fold_bool(S, a, &spec[3], &f->orphan_removal);
        return;
    }
    if (mapped) {
        if (f->join_table_ann) error(S, f->join_table_ann->span, "@JoinTable belongs on the field that 'mappedBy' names");
        return;
    }
    /* Spring Boot's names: table student_courses (student_id, courses_id). */
    f->join_table = join_words(S, c->table, snake_case(S, f->name));
    f->join_owner = join_words(S, snake_case(S, c->name), own_id->column);
    f->join_target = join_words(S, snake_case(S, f->name), id->column);
    if (f->join_table_ann) {
        const Annotation *j = f->join_table_ann;
        ArgSpec js[] = {{"name", NULL, NULL}, {"joinColumns", NULL, NULL}, {"inverseJoinColumns", NULL, NULL},
                        {"uniqueConstraints", NULL, NULL}};
        if (!annotation_args(S, j, js, 4)) return;
        const char *name = js[0].value ? fold_string(S, j, js[0].value) : NULL;
        if (name && name[0]) f->join_table = snake_case(S, sv_from_cstr(name));
        const char *owner = join_table_column(S, j, "joinColumns"), *target = join_table_column(S, j, "inverseJoinColumns");
        if (owner) f->join_owner = owner;
        if (target) f->join_target = target;
        NamedVec cols = {0};
        Named both[] = {{f->join_owner, f->join_owner, NULL, false}, {f->join_target, f->join_target, NULL, false}};
        vec_push(&cols, both[0]);
        vec_push(&cols, both[1]);
        IndexVec found = {0};
        TargetVec targets = {0};
        fold_index_arg(S, j, true, f->join_table, &cols, &found, &targets);
        for (size_t i = 0; i < found.len; i++) {
            add_index(S, &f->join_indexes, &f->join_index_count, f->join_table, found.items[i]);
        }
        vec_free(&cols);
        vec_free(&found);
        vec_free(&targets);
    }
    if (strcmp(f->join_owner, f->join_target) == 0) {
        error(S, a->span, "both columns of table '%s' are called '%s'; name them with @JoinTable", f->join_table,
              f->join_owner);
    }
}

static void fold_relations(Sema *S, ClassSym *c) {
    S->file = c->file;
    S->cls = c;
    S->method = NULL;
    S->field = NULL;
    S->is_static = true;
    S->locals.len = 0;
    for (size_t i = 0; i < c->field_count; i++) {
        if (c->fields[i]->relation != REL_NONE) fold_relation(S, c, c->fields[i]);
    }
}

static MethodSym *find_no_arg_ctor(ClassSym *c);

/* A class whose fields become columns: which mistakes it has. */
static bool check_entity_class(Sema *S, ClassSym *c) {
    bool mapped = c->entity_anns[EA_MAPPED_SUPERCLASS] != NULL, embedded = c->entity_anns[EA_EMBEDDABLE] != NULL;
    const char *what = c->entity_ann ? "entity" : mapped ? "@MappedSuperclass" : "@Embeddable class";
    if ((c->entity_ann != NULL) + mapped + embedded > 1) {
        error(S, c->decl->name_span, "class '%s' can be only one of @Entity, @Embeddable and @MappedSuperclass", c->qualified);
        return false;
    }
    const char *bad = c->is_interface                      ? "an interface"
                      : c->is_enum                         ? "an enum"
                      : c->is_record                       ? "a record (its fields never change); make it a class"
                      : c->is_abstract && embedded         ? "an abstract class"
                      : c->tparam_count                    ? "a generic class"
                      : is_bean_class(c)                   ? "a component"
                      : c->superclass_count > 1            ? "a class with several superclasses"
                      : c->superclass_count && embedded    ? "a subclass"
                      : c->is_throwable                    ? "an exception"
                                                           : NULL;
    if (bad) {
        error(S, c->decl->name_span, "%s '%s' cannot be %s", what, c->qualified, bad);
        return false;
    }
    if (!c->is_abstract && !mapped && !find_no_arg_ctor(c)) {
        error(S, c->decl->name_span, "%s '%s' needs a no-argument constructor", what, c->qualified);
        return embedded ? false : true;
    }
    return true;
}

/* @Entity, @MappedSuperclass and @Embeddable: the table's name, and the
 * columns of the class's own fields. */
static void fold_entity(Sema *S, ClassSym *c) {
    if (!c->entity_ann && !c->entity_anns[EA_MAPPED_SUPERCLASS] && !c->entity_anns[EA_EMBEDDABLE]) {
        if (c->table_ann) error(S, c->table_ann->span, "@Table needs @Entity on the class");
        for (size_t i = 0; i < c->field_count; i++) {
            const FieldSym *f = c->fields[i];
            const Annotation *a = f->id_ann          ? f->id_ann
                                  : f->generated_ann ? f->generated_ann
                                  : f->column_ann    ? f->column_ann
                                  : f->relation_ann    ? f->relation_ann
                                  : f->join_column_ann ? f->join_column_ann
                                  : f->join_table_ann  ? f->join_table_ann
                                  : f->embedded_ann    ? f->embedded_ann
                                  : f->json_type_ann   ? f->json_type_ann
                                  : f->override_count  ? f->override_anns[0]
                                                       : f->transient_ann;
            if (a) error(S, a->span, "@%s is only allowed in an @Entity class", qualname_str(S, &a->name));
        }
    }
    for (size_t n = EA_INHERITANCE; n < EA_COUNT; n++) {
        const Annotation *a = c->entity_anns[n];
        if (a && !c->entity_ann) error(S, a->span, "@%s needs @Entity on the class", qualname_str(S, &a->name));
    }
    if (!is_persistent(c) && !c->entity_anns[EA_EMBEDDABLE]) return;
    if (!check_entity_class(S, c)) return;
    const char *name = NULL;
    if (c->entity_ann) {
        c->table = snake_case(S, c->name);
        c->entity_name = arena_strndup(S->arena, c->name.ptr, c->name.len);
        const Annotation *named[] = {c->entity_ann, c->table_ann}; /* @Table's name wins */
        for (size_t i = 0; i < 2; i++) {
            ArgSpec spec[] = {{"name", NULL, NULL}, {"uniqueConstraints", NULL, NULL}, {"indexes", NULL, NULL}};
            if (!named[i] || !annotation_args(S, named[i], spec, i ? 3 : 1) || !spec[0].value) continue;
            name = fold_string(S, named[i], spec[0].value);
            if (!name || !name[0]) continue;
            c->table = snake_case(S, sv_from_cstr(name));
            if (!i) c->entity_name = name;
        }
    } else if (c->table_ann) {
        error(S, c->table_ann->span, "@Table needs @Entity on the class");
    }

    const FieldSym *id = NULL;
    for (size_t i = 0; i < c->field_count; i++) {
        FieldSym *f = c->fields[i];
        const Annotation *simple[] = {f->id_ann, f->transient_ann};
        for (size_t k = 0; k < 2; k++) {
            if (simple[k] && simple[k]->arg_count) {
                error(S, simple[k]->span, "@%s takes no arguments", qualname_str(S, &simple[k]->name));
            }
        }
        if (c->entity_anns[EA_EMBEDDABLE] && (f->id_ann || f->relation_ann)) {
            const Annotation *a = f->id_ann ? f->id_ann : f->relation_ann;
            error(S, a->span, "@%s cannot be used in an @Embeddable class", qualname_str(S, &a->name));
            continue;
        }
        if (f->generated_ann) check_generated(S, f);
        if (f->id_ann) {
            if (is_static_field(f) || f->transient_ann) {
                error(S, f->id_ann->span, "the @Id field cannot be %s", is_static_field(f) ? "static" : "@Transient");
            } else if (id) {
                error(S, f->id_ann->span, "entity '%s' has more than one @Id; composite keys are not supported yet",
                      c->qualified);
            }
            id = f;
        }
        if (f->relation_ann && (is_static_field(f) || f->transient_ann)) {
            error(S, f->relation_ann->span, "a @%s field cannot be %s", qualname_str(S, &f->relation_ann->name),
                  is_static_field(f) ? "static" : "@Transient");
        } else if (f->relation_ann) {
            find_relation(S, c, f);
        } else if (f->join_column_ann || f->join_table_ann) {
            const Annotation *j = f->join_column_ann ? f->join_column_ann : f->join_table_ann;
            error(S, j->span, "@%s needs %s on the field", qualname_str(S, &j->name),
                  f->join_column_ann ? "@ManyToOne or @OneToOne" : "@ManyToMany");
        } else if (!is_static_field(f) && !f->transient_ann && !f->is_logger) {
            fold_column(S, c, f);
        }
    }
    if (c->entity_ann && !id && !id_field(c)) {
        error(S, c->decl->name_span, "entity '%s' has no identifier: mark a field with @Id", c->qualified);
    }
}

/* The entity that c extends, if any, and how the family is stored. */
static void link_entity(Sema *S, ClassSym *c) {
    if (!c->table) return;
    S->file = c->file;
    S->cls = c;
    for (ClassSym *p = c->superclass ? c->superclass->cls : NULL; p; p = p->superclass ? p->superclass->cls : NULL) {
        if (!p->entity_ann) continue;
        if (!p->table) return; /* reported */
        if (!c->entity_parent) c->entity_parent = p;
        c->entity_root = p;
    }
    if (!c->entity_root) c->entity_root = c;
    vec_push(&S->entity_kin, c);
    const Annotation *a = c->entity_anns[EA_DISCRIMINATOR_VALUE];
    c->kind = c->entity_name;
    if (a) {
        ArgSpec spec[] = {{"value", NULL, NULL}};
        const char *v = annotation_args(S, a, spec, 1) && spec[0].value ? fold_string(S, a, spec[0].value) : NULL;
        if (v) c->kind = v;
        else if (!spec[0].value) error(S, a->span, "@DiscriminatorValue needs a value: @DiscriminatorValue(\"...\")");
    }
    if (!c->entity_parent) return;
    static const int roots_only[] = {EA_INHERITANCE, EA_DISCRIMINATOR_COLUMN};
    for (size_t i = 0; i < 2; i++) {
        a = c->entity_anns[roots_only[i]];
        if (a) error(S, a->span, "@%s belongs on the root of the hierarchy, '%s'", qualname_str(S, &a->name), c->entity_root->qualified);
    }
    const FieldSym *id = id_field(c);
    if (id && id_field(c->entity_parent) != id) {
        error(S, id->id_ann->span, "entity '%s' inherits its @Id from '%s'", c->qualified, c->entity_parent->qualified);
    }
}

/* For the root of a hierarchy: its strategy, for all its classes. */
static void check_family(Sema *S, ClassSym *c) {
    if (!c->table || c->entity_root != c) return;
    S->file = c->file;
    S->cls = c;
    static const char *const names[] = {"SINGLE_TABLE", "JOINED", "TABLE_PER_CLASS", NULL};
    int strategy = 0;
    const Annotation *a = c->entity_anns[EA_INHERITANCE], *dc = c->entity_anns[EA_DISCRIMINATOR_COLUMN];
    if (a) {
        ArgSpec spec[] = {{"strategy", NULL, NULL}};
        if (annotation_args(S, a, spec, 1) && spec[0].value) strategy = enum_constant(S, a, spec[0].value, "InheritanceType", names);
        if (strategy < 0) strategy = 0;
    }
    const char *column = "dtype";
    if (dc) {
        ArgSpec spec[] = {{"name", NULL, NULL}};
        const char *given = annotation_args(S, dc, spec, 1) && spec[0].value ? fold_string(S, dc, spec[0].value) : NULL;
        if (given && given[0]) column = snake_case(S, sv_from_cstr(given));
        if (strategy) error(S, dc->span, "@DiscriminatorColumn is only for InheritanceType.SINGLE_TABLE: the other tables show the class");
    }
    ClassVec all = {0};
    vec_push(&all, c); /* superclasses first */
    for (size_t k = 0; k < all.len; k++) {
        for (size_t i = 0; i < S->entity_kin.len; i++) {
            if (S->entity_kin.items[i]->entity_parent == all.items[k]) vec_push(&all, S->entity_kin.items[i]);
        }
    }
    if (all.len == 1 && !c->is_abstract && !a) { /* not a hierarchy */
        c->family = arena_memdup(S->arena, all.items, sizeof *all.items);
        c->family_count = 1;
        vec_free(&all);
        return;
    }
    const FieldSym *id = id_field(c);
    if (strategy == 2 && id && id->generated_ann) {
        error_in(S, id->owner->file, id->generated_ann->span,
                 "InheritanceType.TABLE_PER_CLASS needs ids that the program assigns, such as UUIDs: each table would "
                 "number its rows for itself");
    }
    for (size_t i = 0; i < all.len; i++) {
        ClassSym *e = all.items[i];
        e->inheritance = INHERIT_SINGLE_TABLE + (InheritanceKind)strategy;
        e->discriminator = column;
        if (strategy == 0) {
            if (e != c && e->table_ann) {
                error_in(S, e->file, e->table_ann->span, "'%s' is stored in the table of '%s'; with @Table it needs "
                         "@Inheritance(strategy = InheritanceType.JOINED) on '%s'", e->qualified, c->qualified, c->qualified);
            }
            e->table = c->table;
        }
        for (size_t k = 0; k < i; k++) {
            if (strcmp(all.items[k]->kind, e->kind) != 0) continue;
            error_in(S, e->file, e->decl->name_span, "entities '%s' and '%s' have the same discriminator value '%s'; give one "
                     "a @DiscriminatorValue", all.items[k]->qualified, e->qualified, e->kind);
        }
        ClassVec below = {0};
        for (size_t k = 0; k < all.len; k++) {
            for (ClassSym *p = all.items[k]; p; p = p->entity_parent) {
                if (p != e) continue;
                vec_push(&below, all.items[k]);
                break;
            }
        }
        e->family = arena_memdup(S->arena, below.items, below.len * sizeof *below.items);
        e->family_count = below.len;
        vec_free(&below);
    }
    vec_free(&all);
}

typedef Vec(EntityColumn) ColumnVec;

/* Is this property one that the entity c has itself? Then its collision with
 * another was reported there. */
static bool is_subclass_column(const ClassSym *c, const char *property) {
    size_t n = strcspn(property, ".");
    for (; c; c = c->entity_parent) {
        for (size_t i = 0; i < c->field_count; i++) {
            if (c->fields[i]->name.len == n && memcmp(c->fields[i]->name.ptr, property, n) == 0) return true;
        }
    }
    return false;
}

/* What the @AttributeOverride annotations on one of the fields around a
 * column say about it. `rest` is its property, from that field on. */
static void apply_override(Sema *S, const Annotation *a, const char *rest, EntityColumn *col, bool *used) {
    if (sv_eq_cstr(annotation_simple(a), "AttributeOverrides")) {
        const AnnotationArg *arg = a->arg_count == 1 ? &a->args[0] : NULL;
        for (size_t i = 0; arg && i < (arg->is_list ? arg->list_count : 1); i++) {
            const AnnotationArg *one = arg->is_list ? &arg->list[i] : arg;
            if (one->nested && resolve_annotation(S, one->nested) == LIB_OVERRIDES) apply_override(S, one->nested, rest, col, used);
        }
        return;
    }
    const AnnotationArg *name = find_arg(a, "name"), *column = find_arg(a, "column");
    if (!name || !column || name->nested || name->is_list || !column->nested) return; /* check_overrides */
    const char *n = fold_string(S, a, name->value);
    if (!n || strcmp(n, rest) != 0 || resolve_annotation(S, column->nested) != LIB_COLUMN) return;
    *used = true;
    fold_column_args(S, column->nested, &col->name, &col->length, &col->nullable, &col->unique);
}

/* Each @AttributeOverride has to name a property. */
static void check_overrides(Sema *S, const Annotation *a, const FieldSym *f, const ColumnVec *out, size_t from, size_t depth) {
    if (sv_eq_cstr(annotation_simple(a), "AttributeOverrides")) {
        const AnnotationArg *arg = a->arg_count == 1 ? &a->args[0] : NULL;
        bool ok = arg != NULL;
        for (size_t i = 0; ok && i < (arg->is_list ? arg->list_count : 1); i++) {
            const AnnotationArg *one = arg->is_list ? &arg->list[i] : arg;
            ok = one->nested && sv_eq_cstr(annotation_simple(one->nested), "AttributeOverride");
            if (ok) check_overrides(S, one->nested, f, out, from, depth);
        }
        if (!ok) error(S, a->span, "@AttributeOverrides needs a list of @AttributeOverride annotations");
        return;
    }
    const AnnotationArg *name = find_arg(a, "name"), *column = find_arg(a, "column");
    if (a->arg_count != 2 || !name || !column || name->nested || name->is_list || !column->nested) {
        error(S, a->span, "@AttributeOverride needs the property and its column: @AttributeOverride(name = \"city\", column = "
                          "@Column(name = \"...\"))");
        return;
    }
    const char *n = fold_string(S, a, name->value);
    for (size_t i = from; n && i < out->len; i++) {
        const char *p = out->items[i].property;
        for (size_t k = 0; k < depth; k++) p = strchr(p, '.') + 1;
        if (strcmp(p, n) == 0) return;
    }
    if (n) error(S, name->span, "embedded class '%s' has no property '%s'", type_name(f->type), n);
}

/* The columns of c's own fields, which are inside the @Embedded fields of path. */
static void own_columns(Sema *S, const ClassSym *c, FieldSym **path, size_t depth, ColumnVec *out) {
    if (depth > 7) return;
    for (size_t i = 0; i < c->field_count; i++) {
        FieldSym *f = c->fields[i];
        path[depth] = f;
        if (f->embedded) {
            size_t from = out->len;
            own_columns(S, f->type.cls, path, depth + 1, out);
            FileScope *file = S->file;
            S->file = f->owner->file;
            for (size_t k = 0; k < f->override_count; k++) {
                check_overrides(S, f->override_anns[k], f, out, from, depth + 1);
            }
            for (size_t j = from; j < out->len; j++) {
                const char *rest = out->items[j].property;
                for (size_t k = 0; k <= depth; k++) rest = strchr(rest, '.') + 1;
                bool used = false;
                for (size_t k = 0; k < f->override_count; k++) apply_override(S, f->override_anns[k], rest, &out->items[j], &used);
            }
            S->file = file;
            continue;
        }
        if (!f->column) continue;
        StrBuf p = {0};
        for (size_t k = 0; k <= depth; k++) sb_printf(&p, "%s" SV_FMT, k ? "." : "", SV_ARG(path[k]->name));
        EntityColumn col = {arena_memdup(S->arena, path, (depth + 1) * sizeof *path), depth + 1, arena_strdup(S->arena, p.data),
                            f->column, f->column_type, f->column_length, f->column_nullable, f->column_unique, NULL};
        sb_free(&p);
        vec_push(out, col);
    }
}

/* An entity's columns and relations: first those it inherits. */
static void gather_columns(Sema *S, ClassSym *c) {
    S->file = c->file;
    S->cls = c;
    S->method = NULL;
    S->field = NULL;
    S->is_static = true;
    S->locals.len = 0;
    ClassVec chain = {0};
    for (ClassSym *p = c; p; p = p->superclass ? p->superclass->cls : NULL) {
        if (is_persistent(p)) vec_push(&chain, p);
    }
    ColumnVec cols = {0};
    FieldVec relations = {0};
    size_t done = 0;
    for (size_t i = chain.len; i-- > 0;) {
        const ClassSym *p = chain.items[i];
        FieldSym *path[9];
        own_columns(S, p, path, 0, &cols);
        for (size_t k = 0; k < p->field_count; k++) {
            if (p->fields[k]->relation != REL_NONE) vec_push(&relations, p->fields[k]);
        }
        if (!p->entity_ann) continue;
        for (; done < cols.len; done++) cols.items[done].table = p->table;
    }
    for (size_t i = 0; i < cols.len; i++) {
        const EntityColumn *col = &cols.items[i];
        if (c->discriminator && strcmp(col->name, c->discriminator) == 0) {
            error(S, c->decl->name_span, "column '%s' of entity '%s' is the one that tells the class of a row; name that with "
                                         "@DiscriminatorColumn(name = \"...\")", col->name, c->qualified);
        }
        for (size_t k = 0; k < i; k++) {
            const EntityColumn *o = &cols.items[k];
            if (strcmp(o->name, col->name) != 0) continue;
            if (o->depth == 1 && col->depth == 1 && o->path[0]->owner == col->path[0]->owner) break; /* reported */
            /* Reported for the class that inherits both only if no superclass has them. */
            if (c->entity_parent && col->path[0]->owner != c &&
                is_subclass_column(c->entity_parent, col->property)) break;
            error(S, c->decl->name_span, "column '%s' of entity '%s' is mapped by both '%s' and '%s'; name one with %s", col->name,
                  c->qualified, o->property, col->property, col->depth > 1 ? "@AttributeOverride" : "@Column");
            break;
        }
    }
    c->columns = arena_memdup(S->arena, cols.items, cols.len * sizeof *cols.items);
    c->column_count = cols.len;
    c->relations = arena_memdup(S->arena, relations.items, relations.len * sizeof *relations.items);
    c->relation_count = relations.len;
    vec_free(&cols);
    vec_free(&relations);
    vec_free(&chain);
}

/* Classes side by side may have a column of the same name, which queries on
 * the whole family read as one: so its type has to be the same. */
static void check_family_columns(Sema *S, ClassSym *c) {
    if (!c->table || c->entity_root != c) return;
    for (size_t i = 0; i < c->family_count; i++) {
        const ClassSym *a = c->family[i];
        for (size_t k = 0; k < i; k++) {
            const ClassSym *b = c->family[k];
            for (size_t x = 0; x < a->column_count; x++) {
                for (size_t y = 0; y < b->column_count; y++) {
                    const EntityColumn *p = &a->columns[x], *q = &b->columns[y];
                    if (strcmp(p->name, q->name) != 0 || strcmp(p->type, q->type) == 0) continue;
                    error_in(S, a->file, a->decl->name_span, "column '%s' has different types in the entities '%s' and '%s' of one "
                             "hierarchy; name one with @Column", p->name, b->qualified, a->qualified);
                }
            }
        }
    }
}

/* ---- Repositories (coil.data) ---- */

/* @Query, @Modifying, @Param and @Transactional of one method. */
static void fold_query(Sema *S, ClassSym *c, MethodSym *m) {
    if (m->transactional_ann && m->transactional_ann != c->transactional_ann) {
        ArgSpec spec[] = {{"readOnly", NULL, NULL}};
        bool read_only;
        if (annotation_args(S, m->transactional_ann, spec, 1)) fold_bool(S, m->transactional_ann, &spec[0], &read_only);
    }
    if (m->modifying_ann) {
        /* There is no persistence context to clear or flush. */
        ArgSpec spec[] = {{"clearAutomatically", NULL, NULL}, {"flushAutomatically", NULL, NULL}};
        bool ignored;
        if (annotation_args(S, m->modifying_ann, spec, 2)) {
            for (size_t i = 0; i < 2; i++) fold_bool(S, m->modifying_ann, &spec[i], &ignored);
        }
        if (!m->query_ann) error(S, m->modifying_ann->span, "@Modifying needs @Query on the method");
    }
    if (!m->query_ann && !m->query_params) return;
    Type up;
    const Annotation *a = m->query_ann;
    if (a && (!m->is_abstract || !as_super(self_type(c), S->crud_cls, &up))) {
        error(S, a->span, "@%s is only allowed on a method without a body in a repository interface "
                          "(one that extends CrudRepository or JpaRepository)",
              qualname_str(S, &a->name));
        return;
    }
    m->param_names = zalloc(S, (m->param_count + 1) * sizeof *m->param_names);
    for (size_t i = 0; i < m->param_count; i++) {
        StrView n = m->decl->params[i].name;
        m->param_names[i] = arena_strndup(S->arena, n.ptr, n.len);
        if (!m->query_params || !m->query_params[i]) continue;
        ArgSpec spec[] = {{"value", NULL, NULL}};
        const Annotation *p = m->query_params[i];
        if (!annotation_args(S, p, spec, 1)) continue;
        if (!spec[0].value) {
            error(S, p->span, "@%s needs a name: @Param(\"...\")", qualname_str(S, &p->name));
        } else {
            const char *name = fold_string(S, p, spec[0].value);
            if (name) m->param_names[i] = name;
        }
    }
    if (!a) return;
    ArgSpec spec[] = {{"value", NULL, NULL}, {"nativeQuery", NULL, NULL}};
    if (!annotation_args(S, a, spec, 2)) return;
    bool native = false;
    fold_bool(S, a, &spec[1], &native);
    const char *sql = spec[0].value ? fold_string(S, a, spec[0].value) : NULL;
    if (!spec[0].value) {
        error(S, a->span, "@%s needs the query: @Query(value = \"select ...\", nativeQuery = true)",
              qualname_str(S, &a->name));
    } else if (!native) {
        error(S, a->span, "JPQL is not supported yet: write SQL, with the names of tables and columns, and add "
                          "nativeQuery = true");
    } else {
        m->sql = sql;
    }
}

/* T of a collection type (List<T>, Set<T>, Iterable<T>). */
static bool element_type(const Sema *S, Type t, Type *out) {
    Type up;
    if (t.kind != TY_OBJECT || !as_super(t, S->iterable_cls, &up) || !up.nargs) return false;
    *out = up.args[0];
    return true;
}

/* Is t `cls`<arg>? */
static bool wraps(Type t, const ClassSym *cls, Type arg) {
    return t.kind == TY_OBJECT && t.cls == cls && t.nargs == 1 && type_eq(t.args[0], arg);
}

static bool has_type_error(const RepositoryQuery *q) {
    bool bad = q->ret.kind == TY_ERROR;
    for (size_t i = 0; i < q->method->param_count; i++) bad = bad || q->params[i].kind == TY_ERROR;
    return bad;
}

typedef Vec(EntityProp) PropVec;

/* The property "address.city" as a method name has it: "addressCity",
 * "address_city", after what leads to it. */
static void add_props(Sema *S, const EntityColumn *col, size_t at, const char *name, const char *path, int depth,
                      PropVec *out);

/* The properties that a method name can have: e's own, then those of the
 * entities it refers to, as "customerName" and "customer_name". */
static void collect_props(Sema *S, const ClassSym *e, const char *name, const char *path, int depth, PropVec *out) {
    for (size_t i = 0; i < e->column_count; i++) add_props(S, &e->columns[i], 0, name, path, 0, out);
    for (size_t i = 0; i < e->column_count && depth <= 5; i++) {
        const EntityColumn *col = &e->columns[i];
        if (col->path[col->depth - 1]->relation == REL_TO_ONE) add_props(S, col, 0, name, path, depth + 1, out);
    }
}

static void add_props(Sema *S, const EntityColumn *col, size_t at, const char *name, const char *path, int depth,
                      PropVec *out) {
    FieldSym *f = col->path[at], *leaf = col->path[col->depth - 1];
    for (int under = 0; under < (name[0] ? 2 : 1); under++) {
        StrBuf n = {0};
        sb_printf(&n, "%s%s" SV_FMT, name, under ? "_" : "", SV_ARG(f->name));
        if (name[0]) n.data[strlen(name) + (size_t)under] = (char)toupper((unsigned char)n.data[strlen(name) + (size_t)under]);
        const char *joined = arena_strdup(S->arena, n.data);
        sb_free(&n);
        if (at + 1 < col->depth) {
            add_props(S, col, at + 1, joined, path, depth, out);
            continue;
        }
        StrBuf p = {0};
        sb_printf(&p, "%s%s%s", path, path[0] ? "." : "", col->property);
        const char *full = arena_strdup(S->arena, p.data);
        sb_free(&p);
        if (depth) {
            collect_props(S, leaf->target, joined, full, depth, out);
        } else {
            EntityProp prop = {sv_from_cstr(joined), full, leaf->type, leaf->relation != REL_NONE,
                               strcmp(col->type, "Json") == 0};
            vec_push(out, prop);
        }
    }
}

/* findByNameAndAgeGreaterThan(...): the query that the method's name says. */
static bool derive_method(Sema *S, const ClassSym *repo, RepositoryQuery *q) {
    const MethodSym *m = q->method;
    const FileScope *file = m->owner->file;
    Span at = m->decl->name_span;
    const ClassSym *e = repo->entity_type.cls;
    PropVec found = {0};
    collect_props(S, e, "", "", 0, &found);
    StrView *names = zalloc(S, (found.len + 1) * sizeof *names);
    for (size_t i = 0; i < found.len; i++) names[i] = found.items[i].name;
    const EntityProp *all = q->props = arena_memdup(S->arena, found.items, found.len * sizeof *found.items);
    DerivedQuery *d = &q->derived;
    const char *err = derive_query(S->arena, m->name, names, found.len, d);
    vec_free(&found);
    if (err) {
        StrBuf props = {0};
        if (strncmp(err, "there is no property", 20) == 0) {
            sb_printf(&props, " in entity '%s' (it has ", e->qualified);
            const char *sep = "";
            for (size_t i = 0; i < e->column_count; i++) {
                sb_printf(&props, "%s%s", sep, e->columns[i].property);
                sep = ", ";
            }
            sb_append(&props, ")");
        }
        error_in(S, file, at, "no query for repository method '" SV_FMT "': %s%s", SV_ARG(m->name), err,
                 props.data ? props.data : "");
        sb_free(&props);
        return false;
    }

    size_t next = 0;
    for (size_t i = 0; i < d->cond_count; i++) {
        QueryCond *c = &d->conds[i];
        const EntityProp *f = &all[c->property];
        bool text = f->type.kind == TY_STRING && !f->is_json;
        if (f->is_json && c->operand != OPERAND_NONE) {
            error_in(S, file, at, "'%s' in '" SV_FMT "' cannot compare '" SV_FMT "', which is stored as JSON; use @Query",
                     c->op, SV_ARG(m->name), SV_ARG(f->name));
            return false;
        }
        bool can_ignore = text && (c->operand == OPERAND_VALUE || c->operand == OPERAND_TEXT || c->operand == OPERAND_LIST);
        if (c->ignore_case && !can_ignore) {
            error_in(S, file, at, "IgnoreCase cannot be used here in '" SV_FMT "': it compares String properties, and "
                                  "'" SV_FMT "' is '%s'",
                     SV_ARG(m->name), SV_ARG(f->name), type_name(f->type));
            return false;
        }
        c->ignore_case = c->ignore_case || (d->all_ignore_case && can_ignore);
        if ((c->operand == OPERAND_TEXT && !text) || (c->operand == OPERAND_BOOLEAN && f->type.kind != TY_BOOL)) {
            error_in(S, file, at, "'%s' in '" SV_FMT "' needs a %s property, and '" SV_FMT "' is '%s'", c->op,
                     SV_ARG(m->name), c->operand == OPERAND_TEXT ? "String" : "Boolean", SV_ARG(f->name),
                     type_name(f->type));
            return false;
        }
        if (f->is_entity && (c->operand == OPERAND_RANGE || (c->operand == OPERAND_VALUE && strcmp(c->op, "Is") != 0 &&
                                                            strcmp(c->op, "IsNot") != 0))) {
            error_in(S, file, at, "'%s' in '" SV_FMT "' cannot compare '" SV_FMT "', which is an entity", c->op,
                     SV_ARG(m->name), SV_ARG(f->name));
            return false;
        }
        size_t takes = c->operand == OPERAND_RANGE ? 2 : c->operand == OPERAND_NONE || c->operand == OPERAND_BOOLEAN ? 0 : 1;
        for (size_t k = 0; k < takes; k++, next++) {
            if (next >= m->param_count) {
                error_in(S, file, at, "'%s' has no parameter for the %scondition on '" SV_FMT "'", signature(S, m),
                         k ? "second value of the " : "", SV_ARG(f->name));
                return false;
            }
            Type t = q->params[next], el;
            bool list = c->operand == OPERAND_LIST;
            bool ok = list ? element_type(S, t, &el) && type_eq(el, f->type) : type_eq(t, f->type);
            if (!ok) {
                error_in(S, file, m->decl->params[next].span,
                         "parameter '" SV_FMT "' of '" SV_FMT "' must be %s%s%s for property '" SV_FMT "', not '%s'",
                         SV_ARG(m->decl->params[next].name), SV_ARG(m->name), list ? "a collection of '" : "'",
                         type_name(f->type), "'", SV_ARG(f->name), type_name(t));
                return false;
            }
        }
    }
    q->arg_count = next;
    bool pageable = false;
    if (next < m->param_count && d->action == QUERY_FIND) {
        Type up;
        pageable = q->params[next].kind == TY_OBJECT && as_super(q->params[next], S->pageable_cls, &up);
        if (pageable || (q->params[next].kind == TY_OBJECT && q->params[next].cls == S->sort_cls)) next++;
    }
    if (next < m->param_count) {
        error_in(S, file, m->decl->params[next].span, "parameter '" SV_FMT "' of '" SV_FMT "' belongs to no condition",
                 SV_ARG(m->decl->params[next].name), SV_ARG(m->name));
        return false;
    }

    Type entity = repo->entity_type;
    const char *want;
    switch (d->action) {
    case QUERY_COUNT:
        q->call = q->ret.kind == TY_INT ? "count" : NULL;
        want = "'Int'";
        break;
    case QUERY_EXISTS:
        q->call = q->ret.kind == TY_BOOL ? "exists" : NULL;
        want = "'Boolean'";
        break;
    case QUERY_DELETE:
        q->call = q->ret.kind == TY_INT || q->ret.kind == TY_VOID ? "remove" : NULL;
        want = "'void' or 'Int'";
        break;
    default: {
        q->call = type_eq(q->ret, entity)                   ? "find_one"
                  : wraps(q->ret, S->optional_cls, entity)  ? "find_optional"
                  : wraps(q->ret, S->list_cls, entity)      ? "find_list"
                  : wraps(q->ret, S->page_cls, entity)      ? "find_page"
                                                            : NULL;
        StrBuf b = {0};
        const char *n = type_name(entity);
        sb_printf(&b, "'%s', 'Optional<%s>', 'List<%s>' or 'Page<%s>'", n, n, n, n);
        want = arena_strdup(S->arena, b.data);
        sb_free(&b);
        if (q->call && strcmp(q->call, "find_page") == 0 && !pageable) {
            error_in(S, file, at, "'" SV_FMT "' returns a Page, so its last parameter must be a Pageable", SV_ARG(m->name));
            return false;
        }
    }
    }
    if (q->call) return true;
    error_in(S, file, at, "'" SV_FMT "' must return %s, not '%s'", SV_ARG(m->name), want, type_name(q->ret));
    return false;
}

/* @Query(value = "select ...", nativeQuery = true). */
static bool native_method(Sema *S, RepositoryQuery *q) {
    const MethodSym *m = q->method;
    const FileScope *file = m->owner->file;
    Span at = m->decl->name_span;
    size_t n = m->param_count;
    q->is_native = true;
    q->arg_count = n;
    StrView *names = zalloc(S, (n + 1) * sizeof *names);
    bool *lists = zalloc(S, (n + 1) * sizeof *lists), *used = zalloc(S, (n + 1) * sizeof *used);
    for (size_t i = 0; i < n; i++) {
        Type el = q->params[i];
        names[i] = sv_from_cstr(m->param_names[i]);
        lists[i] = element_type(S, q->params[i], &el);
        if (column_type(el)) continue;
        error_in(S, file, m->decl->params[i].span, "parameter '" SV_FMT "' of a @Query method cannot be '%s'%s",
                 SV_ARG(m->decl->params[i].name), type_name(q->params[i]),
                 el.kind == TY_OBJECT && (el.cls == S->sort_cls || el.cls == S->pageable_cls)
                     ? "; write 'order by' and 'limit' in the query"
                     : "");
        return false;
    }
    const char *err = split_sql(S->arena, m->sql, names, lists, n, &q->sql);
    if (err) {
        error_in(S, file, m->query_ann->span, "the query of '" SV_FMT "' is wrong: %s", SV_ARG(m->name), err);
        return false;
    }
    for (size_t i = 0; i < q->sql.slot_count; i++) used[q->sql.slots[i]] = true;
    for (size_t i = 0; i < n; i++) {
        if (used[i]) continue;
        error_in(S, file, m->decl->params[i].span, "the query of '" SV_FMT "' doesn't use parameter ':%s'",
                 SV_ARG(m->name), m->param_names[i]);
        return false;
    }

    if (m->modifying_ann) {
        q->call = "native_modify";
        if (q->ret.kind == TY_VOID || q->ret.kind == TY_INT) return true;
        error_in(S, file, at, "@Modifying method '" SV_FMT "' must return 'void' or 'Int', the number of rows, not '%s'",
                 SV_ARG(m->name), type_name(q->ret));
        return false;
    }
    const char *sql = m->sql;
    while (isspace((unsigned char)*sql)) sql++;
    static const char *const changes[] = {"insert", "update", "delete"};
    for (size_t i = 0; i < 3; i++) {
        size_t k = 0;
        while (k < 6 && tolower((unsigned char)sql[k]) == changes[i][k]) k++;
        if (k < 6 || !isspace((unsigned char)sql[6]) || strstr(sql, "returning") || strstr(sql, "RETURNING")) continue;
        error_in(S, file, at, "'" SV_FMT "' changes rows, so it needs @Modifying", SV_ARG(m->name));
        return false;
    }
    Type r = q->ret;
    q->call = "native_one";
    if (r.kind == TY_OBJECT && (r.cls == S->list_cls || r.cls == S->optional_cls) && r.nargs == 1) {
        q->call = r.cls == S->list_cls ? "native_list" : "native_optional";
        r = r.args[0];
    }
    q->result = r;
    if (column_type(r) || (r.kind == TY_OBJECT && r.cls->table)) return true;
    error_in(S, file, at, "@Query method '" SV_FMT "' cannot return '%s'; use an entity, a type that a column can have, "
                          "or an Optional or List of those",
             SV_ARG(m->name), type_name(q->ret));
    return false;
}

/* Checks a repository's entity, and implements its methods. Needs the folded
 * annotations of all classes. */
static void fold_repository(Sema *S, ClassSym *c) {
    Span at = c->decl->name_span;
    Type e = c->entity_type;
    if (e.kind == TY_ERROR || c->id_type.kind == TY_ERROR) return;
    if (e.kind != TY_OBJECT || !e.cls->entity_ann) {
        error_in(S, c->file, at, "repository '%s' is for '%s', which is not an @Entity class", c->qualified, type_name(e));
        return;
    }
    if (!e.cls->table) return; /* reported */
    const FieldSym *f = id_field(e.cls);
    if (f && f->type.kind != TY_ERROR && !type_eq(f->type, c->id_type)) {
        error_in(S, c->file, at, "repository '%s' has ids of type '%s', but the @Id of entity '%s' is '%s'", c->qualified,
                 type_name(c->id_type), e.cls->qualified, type_name(f->type));
        return;
    }
    Vec(RepositoryQuery) queries = {0};
    for (size_t i = 0; i < c->vis_count; i++) {
        MethodSym *m = c->vis[i];
        if (!m->is_abstract || m->owner->library != LIB_NONE || m->tparam_count) continue;
        RepositoryQuery q = {0};
        q.method = m;
        q.result = ty(TY_VOID);
        q.ret = type_in_class(m->ret, m->owner, c);
        q.params = zalloc(S, (m->param_count + 1) * sizeof *q.params);
        for (size_t k = 0; k < m->param_count; k++) q.params[k] = type_in_class(m->params[k], m->owner, c);
        if (has_type_error(&q) || (m->query_ann && !m->sql)) continue;
        if (m->query_ann ? native_method(S, &q) : derive_method(S, c, &q)) vec_push(&queries, q);
    }
    c->queries = arena_memdup(S->arena, queries.items, queries.len * sizeof *queries.items);
    c->query_count = queries.len;
    vec_free(&queries);
}

/* Pass 5: fold annotation arguments (@Value, bean names, routes, tables) to
 * their constant strings. */
static void fold_json_info(Sema *S, JsonInfo *j, const MethodSym *m) {
    if (!j->given) return;
    if (j->ignore_ann) {
        ArgSpec spec[] = {{"value", NULL, NULL}};
        j->ignore = true;
        if (annotation_args(S, j->ignore_ann, spec, 1)) fold_bool(S, j->ignore_ann, &spec[0], &j->ignore);
    }
    if (j->property_ann) {
        const Annotation *a = j->property_ann;
        ArgSpec spec[] = {{"value", NULL, NULL}, {"access", NULL, NULL}};
        j->property = true;
        if (annotation_args(S, a, spec, 2)) {
            const char *name = spec[0].value ? fold_string(S, a, spec[0].value) : NULL;
            if (name && name[0]) j->name = name;
            const char *access = spec[1].value ? expr_path(S, spec[1].value) : NULL;
            if (access && strncmp(access, "coil.json.", 10) == 0) access += 10;
            j->read_only = access && strcmp(access, "JsonProperty.Access.READ_ONLY") == 0;
            j->write_only = access && strcmp(access, "JsonProperty.Access.WRITE_ONLY") == 0;
            bool both = access && (strcmp(access, "JsonProperty.Access.READ_WRITE") == 0 ||
                                   strcmp(access, "JsonProperty.Access.AUTO") == 0);
            if (spec[1].value && spec[1].value->kind != EXPR_ERROR && !j->read_only && !j->write_only && !both) {
                error(S, spec[1].value->span, "the access of @%s must be JsonProperty.Access.READ_ONLY, WRITE_ONLY, "
                                              "READ_WRITE or AUTO", qualname_str(S, &a->name));
            }
        }
    }
    if (j->alias_ann) {
        const Annotation *a = j->alias_ann;
        ArgSpec spec[] = {{"value", NULL, NULL}};
        if (annotation_args(S, a, spec, 1)) {
            const AnnotationArg *arg = a->arg_count ? &a->args[0] : NULL;
            size_t n = !arg ? 0 : arg->is_list ? arg->list_count : 1;
            j->aliases = zalloc(S, (n + 1) * sizeof *j->aliases);
            for (size_t i = 0; i < n; i++) {
                const AnnotationArg *one = arg->is_list ? &arg->list[i] : arg;
                const char *name = NULL;
                if (one->nested) error(S, one->span, "@%s needs names, as Strings", qualname_str(S, &a->name));
                else name = fold_string(S, a, one->value);
                if (name) j->aliases[j->alias_count++] = name;
            }
            if (!n) error(S, a->span, "@%s needs a name", qualname_str(S, &a->name));
        }
    }
    const Annotation *a = j->property_ann ? j->property_ann : j->alias_ann;
    if (m && a && !(m->modifiers & MOD_STATIC) && !json_accessor_shape(m)) {
        error(S, a->span, "@%s needs a field, a getter or a setter", qualname_str(S, &a->name));
    }
}

/* @JsonProperty can give two properties the same name. */
static void check_json_names(Sema *S, ClassSym *c) {
    for (int reading = 0; reading < 2; reading++) {
        size_t n;
        bool reported = false;
        JsonProp *p = json_properties(c, reading, &n);
        for (size_t i = 1; i < n && !reported; i++) {
            for (size_t k = 0; k < i && !reported; k++) {
                if (strcmp(p[i].name, p[k].name) != 0) continue;
                const ClassSym *a = p[i].method ? p[i].method->owner : p[i].field->owner;
                const ClassSym *b = p[k].method ? p[k].method->owner : p[k].field->owner;
                reported = true;
                if (a != c && b != c) continue; /* reported for the superclass */
                const JsonProp *own = a == c ? &p[i] : &p[k];
                const Member *d = own->field ? own->field->decl : own->method->decl;
                if (!d && own->method->field) d = own->method->field->decl;
                error_in(S, c->file, d ? d->name_span : c->decl->name_span,
                         "class '%s' has two properties called '%s' in JSON", c->qualified, p[i].name);
            }
        }
        json_free(p, n);
        if (reported) return;
    }
}

/* A whole number that is known now: literals, + - * / and static final Ints. */
static bool const_int(const Expr *e, int64_t *out, int depth) {
    int64_t l, r;
    switch (e->kind) {
    case EXPR_INT: *out = e->value.i; return true;
    case EXPR_NAME:
    case EXPR_MEMBER: {
        const FieldSym *f = e->ref == REF_FIELD ? e->sym.field : NULL;
        if (!f || !is_static_field(f) || !(f->modifiers & MOD_FINAL) || !f->decl || !f->decl->init || depth > 16) return false;
        return f->type.kind == TY_INT && const_int(f->decl->init, out, depth + 1);
    }
    case EXPR_UNARY:
        if (e->as.unary.op != TOK_MINUS || !const_int(e->as.unary.operand, &l, depth)) return false;
        *out = (int64_t)(0 - (uint64_t)l);
        return true;
    case EXPR_BINARY:
        if (!const_int(e->as.binary.lhs, &l, depth) || !const_int(e->as.binary.rhs, &r, depth)) return false;
        switch (e->as.binary.op) {
        case TOK_PLUS: *out = (int64_t)((uint64_t)l + (uint64_t)r); return true;
        case TOK_MINUS: *out = (int64_t)((uint64_t)l - (uint64_t)r); return true;
        case TOK_STAR: *out = (int64_t)((uint64_t)l * (uint64_t)r); return true;
        case TOK_SLASH:
            if (r == 0 || r == -1) return false;
            *out = l / r;
            return true;
        default: return false;
        }
    default: return false;
    }
}

/* The milliseconds in fixedRate, fixedDelay or initialDelay, as text. */
static const char *fold_interval(Sema *S, const ArgSpec *arg, int64_t least) {
    if (check_value(S, arg->value).kind == TY_ERROR) return NULL;
    int64_t n;
    if (arg->value->type.kind != TY_INT || !const_int(arg->value, &n, 0)) {
        error(S, arg->value->span, "@Scheduled argument '%s' must be a constant number of milliseconds; '%sString' takes "
              "text such as \"30s\" or \"${key}\"", arg->name, arg->name);
        return NULL;
    }
    if (n < least || n > 1000000000000) {
        error(S, arg->value->span, "@Scheduled argument '%s' must be from %d to 1000000000000 milliseconds", arg->name,
              (int)least);
        return NULL;
    }
    char text[32];
    snprintf(text, sizeof text, "%" PRId64, n);
    return arena_strdup(S->arena, text);
}

static void fold_scheduled(Sema *S, MethodSym *m) {
    enum { CRON, RATE, RATE_TEXT, DELAY, DELAY_TEXT, INITIAL, INITIAL_TEXT, COUNT };
    const Annotation *a = m->scheduled_ann;
    if (!a) return;
    ArgSpec spec[COUNT] = {
        {"cron", NULL, NULL}, {"fixedRate", NULL, NULL}, {"fixedRateString", NULL, NULL}, {"fixedDelay", NULL, NULL},
        {"fixedDelayString", NULL, NULL}, {"initialDelay", NULL, NULL}, {"initialDelayString", NULL, NULL},
    };
    if (!annotation_args(S, a, spec, COUNT)) return;
    const ArgSpec *which = NULL;
    size_t given = 0;
    for (size_t i = CRON; i <= DELAY_TEXT; i++) {
        if (!spec[i].value) continue;
        which = &spec[i];
        given++;
    }
    if (given != 1) {
        error(S, a->span, "@Scheduled needs exactly one of 'cron', 'fixedRate', 'fixedRateString', 'fixedDelay' and "
              "'fixedDelayString'");
        return;
    }
    size_t k = (size_t)(which - spec);
    const char *text = k == RATE || k == DELAY ? fold_interval(S, which, 1) : fold_string(S, a, which->value);
    if (!text) return;
    if (k == CRON && !strstr(text, "${") && strcmp(text, "-") != 0) { /* else checked when the application starts */
        coil_cron cron;
        char why[256];
        if (!coil_cron_parse(text, &cron, why, sizeof why)) error(S, which->value->span, "%s", why);
    }
    const ArgSpec *initial = spec[INITIAL].value ? &spec[INITIAL] : spec[INITIAL_TEXT].value ? &spec[INITIAL_TEXT] : NULL;
    if (spec[INITIAL].value && spec[INITIAL_TEXT].value) {
        error(S, a->span, "@Scheduled takes only one of 'initialDelay' and 'initialDelayString'");
    } else if (initial && k == CRON) {
        error(S, initial->value->span, "@Scheduled argument '%s' cannot be used with 'cron'", initial->name);
    } else if (initial) {
        m->schedule_initial = initial == &spec[INITIAL] ? fold_interval(S, initial, 0) : fold_string(S, a, initial->value);
    }
    m->schedule_kind = k == CRON ? "Cron" : k <= RATE_TEXT ? "FixedRate" : "FixedDelay";
    m->schedule = text;
}

/* A class, or a list of them: retryFor = {A.class, B.class}. */
static bool fold_exception_classes(Sema *S, const Annotation *a, const AnnotationArg *arg, Type **out, size_t *count) {
    size_t n = arg->is_list ? arg->list_count : 1;
    *out = zalloc(S, (n + 1) * sizeof **out);
    *count = 0;
    bool ok = true;
    for (size_t k = 0; k < n; k++) {
        const AnnotationArg *one = arg->is_list ? &arg->list[k] : arg;
        Type t = one->nested || one->is_list ? ty(TY_VOID) : check_value(S, one->value);
        if (t.kind == TY_ERROR) {
            ok = false;
        } else if (t.kind != TY_OBJECT || t.cls != S->class_cls || one->value->kind != EXPR_CLASS_LIT ||
                   t.args[0].kind != TY_OBJECT || !t.args[0].cls->is_throwable) {
            error(S, one->span, "@%s takes exception classes, such as NoSuchOrder.class", qualname_str(S, &a->name));
            ok = false;
        } else {
            (*out)[(*count)++] = t.args[0];
        }
    }
    return ok;
}

static void fold_retry_count(Sema *S, const AnnotationArg *arg, int64_t least, int64_t most, int64_t *out) {
    Expr *e = arg->value;
    if (!e || check_value(S, e).kind == TY_ERROR) return;
    int64_t n;
    if (e->type.kind != TY_INT || !const_int(e, &n, 0) || n < least || n > most) {
        error(S, arg->span, "@Retryable argument must be a constant from %" PRId64 " to %" PRId64, least, most);
        return;
    }
    *out = n;
}

/* The @Retryable methods of c, and the @Recover method that each falls back on. */
static void fold_retries(Sema *S, ClassSym *c) {
    for (size_t i = 0; i < c->method_count; i++) {
        MethodSym *m = c->methods[i];
        const Annotation *a = m->retry_ann;
        if (!a || m->owner != c) continue;
        RetrySpec *r = zalloc(S, sizeof *r);
        r->attempts = 3;
        r->delay = 1000;
        r->max_delay = 30000;
        r->multiplier = 1;
        for (size_t k = 0; k < a->arg_count; k++) {
            const AnnotationArg *arg = &a->args[k];
            if (!arg->name.len || sv_eq_cstr(arg->name, "value") || sv_eq_cstr(arg->name, "retryFor")) {
                fold_exception_classes(S, a, arg, &r->retry_for, &r->retry_count);
            } else if (sv_eq_cstr(arg->name, "noRetryFor")) {
                fold_exception_classes(S, a, arg, &r->no_retry_for, &r->no_retry_count);
            } else if (sv_eq_cstr(arg->name, "maxAttempts")) {
                fold_retry_count(S, arg, 1, 100, &r->attempts);
            } else if (sv_eq_cstr(arg->name, "delay")) {
                fold_retry_count(S, arg, 0, 3600000, &r->delay);
            } else if (sv_eq_cstr(arg->name, "maxDelay")) {
                fold_retry_count(S, arg, 0, 3600000, &r->max_delay);
            } else if (sv_eq_cstr(arg->name, "multiplier")) {
                Expr *e = arg->value;
                if (!e || check_value(S, e).kind == TY_ERROR) continue;
                int64_t n = 0;
                double d = 0;
                if (e->kind == EXPR_FLOAT) {
                    char buf[64];
                    snprintf(buf, sizeof buf, SV_FMT, SV_ARG(e->as.literal));
                    d = strtod(buf, NULL);
                } else if (e->type.kind == TY_INT && const_int(e, &n, 0)) {
                    d = (double)n;
                }
                if (d >= 1 && d <= 100) r->multiplier = d;
                else error(S, arg->span, "@Retryable argument 'multiplier' must be a number from 1 to 100");
            } else {
                error(S, arg->span, "@Retryable has no argument '" SV_FMT "': it takes retryFor, noRetryFor, "
                      "maxAttempts, delay, multiplier and maxDelay", SV_ARG(arg->name));
            }
        }
        if (!r->retry_count) {
            r->retry_for = zalloc(S, sizeof *r->retry_for);
            r->retry_for[0] = ty_cls(TY_OBJECT, S->exception_cls);
            r->retry_count = 1;
        }
        r->recovers = zalloc(S, (c->method_count + 1) * sizeof *r->recovers);
        r->recover_types = zalloc(S, (c->method_count + 1) * sizeof *r->recover_types);
        m->retry = r;
    }
    for (size_t i = 0; i < c->method_count; i++) {
        MethodSym *rec = c->methods[i];
        if (!rec->recover_ann || rec->owner != c) continue;
        bool used = false;
        for (size_t j = 0; j < c->method_count; j++) {
            MethodSym *m = c->methods[j];
            RetrySpec *r = m->owner == c ? m->retry : NULL;
            if (!r || !type_eq(m->ret, rec->ret)) continue;
            /* The retried method's parameters, after the exception if it takes it. */
            size_t skip = rec->param_count == m->param_count + 1 && rec->params[0].kind == TY_OBJECT &&
                                  rec->params[0].cls->is_throwable
                              ? 1 : 0;
            bool fits = rec->param_count == m->param_count + skip;
            for (size_t k = 0; fits && k < m->param_count; k++) fits = type_eq(m->params[k], rec->params[k + skip]);
            if (!fits) continue;
            used = true;
            Type mine = skip ? rec->params[0] : ty(TY_VOID);
            size_t at = 0;
            for (; at < r->recover_count; at++) {
                Type other = r->recover_types[at];
                if (other.kind == mine.kind && (mine.kind == TY_VOID || type_eq(other, mine))) {
                    error(S, rec->recover_ann->span, "two @Recover methods take the same exception for '" SV_FMT "'",
                          SV_ARG(m->name));
                    break;
                }
                if (mine.kind != TY_VOID && (other.kind == TY_VOID || below(mine.cls, other.cls))) break;
            }
            for (size_t k = r->recover_count; k > at; k--) {
                r->recovers[k] = r->recovers[k - 1];
                r->recover_types[k] = r->recover_types[k - 1];
            }
            r->recovers[at] = rec;
            r->recover_types[at] = mine;
            r->recover_count++;
        }
        if (!used) {
            error(S, rec->recover_ann->span, "@Recover method '" SV_FMT "' recovers nothing: it needs the return type "
                  "of a @Retryable method of this class, and its parameters, after the exception if it takes it",
                  SV_ARG(rec->name));
        }
    }
}

static const char *fold_qualifier(Sema *S, const Annotation *a) {
    ArgSpec spec[] = {{"value", NULL, NULL}};
    if (!annotation_args(S, a, spec, 1)) return NULL;
    const char *name = spec[0].value ? fold_string(S, a, spec[0].value) : NULL;
    if (spec[0].value && !name) return NULL; /* reported */
    if (!name || !name[0]) {
        error(S, a->span, "@Qualifier takes the bean's name: @Qualifier(\"userService\")");
        return NULL;
    }
    return name;
}

/* The annotations of a bean's injection points, and @Bean's name. */
static void fold_injection(Sema *S, ClassSym *c) {
    for (size_t i = 0; i < c->field_count; i++) {
        Wire *w = &c->fields[i]->wire;
        if (w->qualifier_ann) w->qualifier = fold_qualifier(S, w->qualifier_ann);
    }
    for (size_t pass = 0; pass < 2; pass++) {
        size_t n = pass ? c->method_count : c->ctor_count;
        for (size_t j = 0; j < n; j++) {
            MethodSym *m = pass ? c->methods[j] : c->ctors[j];
            if (m->owner != c) continue;
            for (size_t k = 0; m->wires && k < m->param_count; k++) {
                Wire *w = &m->wires[k];
                if (w->qualifier_ann) w->qualifier = fold_qualifier(S, w->qualifier_ann);
                if (w->value_ann) {
                    w->value = fold_string(S, w->value_ann, w->value_ann->args[0].value);
                    if (!w->value) w->value_ann = NULL; /* reported */
                }
            }
            if (!m->bean_ann) continue;
            m->bean_name = arena_strndup(S->arena, m->name.ptr, m->name.len);
            ArgSpec spec[] = {{"value", "name", NULL}};
            if (annotation_args(S, m->bean_ann, spec, 1) && spec[0].value) {
                const char *name = fold_string(S, m->bean_ann, spec[0].value);
                if (name && name[0]) m->bean_name = name;
            }
        }
    }
}

/* @EnableMethodSecurity: which annotations it turns on, program-wide. */
static void fold_method_security_flags(Sema *S) {
    S->pre_post_enabled = true;
    for (size_t i = 0; i < S->classes.len; i++) {
        ClassSym *c = S->classes.items[i];
        const Annotation *a = c->enable_method_security_ann;
        if (!a) continue;
        S->file = c->file;
        S->cls = c;
        if (S->method_security_ann) {
            error(S, a->span, "@EnableMethodSecurity is already on class '%s'; one is enough",
                  S->method_security_cls->qualified);
            continue;
        }
        S->method_security_ann = a;
        S->method_security_cls = c;
        ArgSpec spec[] = {{"prePostEnabled", NULL, NULL}, {"securedEnabled", NULL, NULL}, {"jsr250Enabled", NULL, NULL}};
        if (!annotation_args(S, a, spec, 3)) continue;
        bool *flags[] = {&S->pre_post_enabled, &S->secured_enabled, &S->jsr250_enabled};
        for (size_t k = 0; k < 3; k++) {
            if (spec[k].value) fold_bool(S, a, &spec[k], flags[k]);
        }
    }
}

static size_t name_len(const char *s) {
    size_t n = 0;
    while ((s[n] >= 'a' && s[n] <= 'z') || (s[n] >= 'A' && s[n] <= 'Z') || (n && s[n] >= '0' && s[n] <= '9') ||
           s[n] == '_') {
        n++;
    }
    return n;
}

/* One name of a path: "owner" is getOwner(), isOwner(), owner() or the field
 * owner, and "owner()" that method. The type it has, or TY_ERROR. */
static Type path_step(Type t, StrView name, bool call, PathStep *out) {
    if (t.kind != TY_OBJECT) return ty(TY_ERROR);
    char getter[2][80];
    size_t tries = 0;
    StrView names[3];
    if (!call && name.len < 70) {
        static const char *const prefix[] = {"get", "is"};
        for (size_t i = 0; i < 2; i++) {
            snprintf(getter[i], sizeof getter[i], "%s" SV_FMT, prefix[i], SV_ARG(name));
            char *c = &getter[i][strlen(prefix[i])];
            if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 'a' + 'A');
            names[tries++] = sv_from_cstr(getter[i]);
        }
    }
    names[tries++] = name;
    size_t n;
    MethodSym **ms = class_methods(t.cls, &n);
    for (size_t k = 0; k < tries; k++) {
        for (size_t i = 0; i < n; i++) {
            MethodSym *m = ms[i];
            if (m->param_count || m->variadic || m->tparam_count || m->ret.kind == TY_VOID || is_static_method(m) ||
                m->kind == MK_CTOR || !sv_eq(m->name, names[k])) {
                continue;
            }
            out->method = m;
            return seen_from(m->ret, m, t);
        }
    }
    FieldSym *f = call || t.cls->library != LIB_NONE ? NULL : find_field(t.cls, name);
    if (!f || (f->modifiers & MOD_STATIC)) return ty(TY_ERROR);
    out->field = f;
    return field_type(f, t);
}

/* "#name.property" and "returnObject.property" in an expression: finds what
 * they are. */
static ExprPath *check_expression_paths(Sema *S, const MethodSym *m, const Annotation *a, const char *expr, bool post,
                                        size_t *count) {
    Vec(ExprPath) out = {0};
    const char *an = qualname_str(S, &a->name);
    for (const char *p = expr; *p;) {
        if (*p == '\'' || *p == '"') {
            const char *end = strchr(p + 1, *p);
            if (!end) break; /* reported when it is evaluated */
            p = end + 1;
            continue;
        }
        bool param = *p == '#';
        if (!param && !name_len(p)) {
            p++;
            continue;
        }
        const char *start = p + param, *s = start;
        size_t n = name_len(s);
        if (!param && !(n == 12 && strncmp(s, "returnObject", 12) == 0)) {
            p += n;
            while (*p == '.' && name_len(p + 1)) p += 1 + name_len(p + 1); /* authentication.name */
            continue;
        }
        ExprPath path = {0};
        path.param = -1;
        Type t = m->ret;
        if (param) {
            for (size_t k = 0; k < m->param_count && path.param < 0; k++) {
                if (!m->decl || m->decl->params[k].name.len != n || memcmp(m->decl->params[k].name.ptr, s, n) != 0) continue;
                path.param = (int)k;
                t = m->params[k];
            }
            if (path.param < 0) {
                error(S, a->span, "@%s refers to '#%.*s', which is not a parameter of method '" SV_FMT "'", an, (int)n, s,
                      SV_ARG(m->name));
                p = s + (n ? n : 1);
                continue;
            }
        } else if (!post) {
            error(S, a->span, "@%s cannot use 'returnObject': the method has not run yet; use @PostAuthorize", an);
            p = s + n;
            continue;
        } else if (t.kind == TY_VOID) {
            error(S, a->span, "@%s uses 'returnObject', but method '" SV_FMT "' returns nothing", an, SV_ARG(m->name));
            p = s + n;
            continue;
        }
        s += n;
        bool ok = true;
        while (ok && s[0] == '.' && name_len(s + 1)) {
            StrView name = {s + 1, name_len(s + 1)};
            const char *after = name.ptr + name.len;
            bool call = after[0] == '(' && after[1] == ')';
            Type next = ty(TY_ERROR);
            if (path.step_count == 8) error(S, a->span, "@%s: '%.*s' is too long", an, (int)(after - start), start);
            else if (t.kind != TY_ERROR) next = path_step(t, name, call, &path.steps[path.step_count]);
            if (next.kind == TY_ERROR) {
                if (t.kind != TY_ERROR && path.step_count < 8) {
                    error(S, a->span, "@%s: '%s' has no property '" SV_FMT "'", an, type_name(t), SV_ARG(name));
                }
                ok = false;
            }
            path.step_count++;
            t = next;
            s = after + (call ? 2 : 0);
        }
        p = s;
        if (!ok || t.kind == TY_ERROR) continue;
        path.text = arena_strndup(S->arena, start, (size_t)(s - start));
        bool seen = false;
        for (size_t i = 0; i < out.len && !seen; i++) seen = strcmp(out.items[i].text, path.text) == 0;
        if (!seen) vec_push(&out, path);
    }
    *count = out.len;
    ExprPath *r = out.len ? arena_memdup(S->arena, out.items, out.len * sizeof *out.items) : NULL;
    vec_free(&out);
    return r;
}

/* @CrossOrigin(origins = ..., methods = ..., ...): its arguments, checked
 * as Spring checks them when it maps the handlers. */
static CorsSpec *fold_cross_origin(Sema *S, const Annotation *a) {
    static const char *const names[][2] = {
        {"origins", "value"}, {"originPatterns", NULL}, {"methods", NULL}, {"allowedHeaders", NULL},
        {"exposedHeaders", NULL}, {"allowCredentials", NULL}, {"maxAge", NULL},
    };
    enum { CREDENTIALS = CORS_LISTS, MAX_AGE, COUNT };
    const char *an = qualname_str(S, &a->name);
    CorsSpec *spec = ZNEW(S, CorsSpec);
    spec->credentials = -1;
    spec->max_age = -1;
    const AnnotationArg *given[COUNT] = {0};
    for (size_t i = 0; i < a->arg_count; i++) {
        const AnnotationArg *arg = &a->args[i];
        size_t k = COUNT;
        for (size_t j = 0; j < COUNT && k == COUNT; j++) {
            if (arg->name.len ? sv_eq_cstr(arg->name, names[j][0]) || (names[j][1] && sv_eq_cstr(arg->name, names[j][1]))
                              : j == CORS_ORIGINS) {
                k = j;
            }
        }
        if (k == COUNT) {
            error(S, arg->span, "@%s has no argument '" SV_FMT "' (it takes origins/value, originPatterns, methods, "
                  "allowedHeaders, exposedHeaders, allowCredentials or maxAge)", an, SV_ARG(arg->name));
        } else if (given[k]) {
            error(S, arg->span, "duplicate argument '%s' in @%s", names[k][0], an);
        } else {
            given[k] = arg;
        }
    }
    for (int k = 0; k < CORS_LISTS; k++) {
        const AnnotationArg *arg = given[k];
        if (!arg) continue;
        size_t n = arg->is_list ? arg->list_count : 1;
        spec->lists[k] = arena_alloc(S->arena, (n ? n : 1) * sizeof *spec->lists[k]);
        for (size_t i = 0; i < n; i++) {
            const AnnotationArg *one = arg->is_list ? &arg->list[i] : arg;
            if (one->nested || one->is_list) {
                error(S, one->span, "@%s argument '%s' takes %s", an, names[k][0],
                      k == CORS_METHODS ? "HttpMethod constants" : "Strings");
                continue;
            }
            const char *v = NULL;
            if (k == CORS_METHODS) {
                /* methods = {HttpMethod.GET, ...}, as Spring's RequestMethod */
                Expr *e = one->value;
                Type t = check_value(S, e);
                if (t.kind == TY_ERROR) continue;
                if (t.kind == TY_OBJECT && t.cls->qualified && strcmp(t.cls->qualified, "coil.http.HttpMethod") == 0 &&
                    e->kind == EXPR_MEMBER && e->ref == REF_FIELD && is_static_field(e->sym.field)) {
                    v = arena_strndup(S->arena, e->as.member.name.ptr, e->as.member.name.len);
                } else {
                    error(S, e->span, "@%s argument 'methods' takes HttpMethod constants, such as HttpMethod.GET", an);
                }
            } else {
                v = fold_string(S, a, one->value);
            }
            if (v) spec->lists[k][spec->counts[k]++] = v;
        }
    }
    if (given[CREDENTIALS]) {
        Expr *e = given[CREDENTIALS]->value;
        Type t = given[CREDENTIALS]->is_list || given[CREDENTIALS]->nested ? ty(TY_ERROR) : check_value(S, e);
        if (t.kind == TY_BOOL && e->kind == EXPR_BOOL) {
            spec->credentials = e->as.boolean;
        } else if (t.kind == TY_STRING) {
            const char *v = fold_string(S, a, e);
            if (v && strcmp(v, "true") == 0) spec->credentials = 1;
            else if (v && strcmp(v, "false") == 0) spec->credentials = 0;
            else if (v && v[0]) {
                error(S, e->span, "@%s's allowCredentials value must be \"true\", \"false\", or an empty string "
                      "(\"\"): current value is [%s]", an, v);
            }
        } else if (t.kind != TY_ERROR || given[CREDENTIALS]->is_list) {
            error(S, given[CREDENTIALS]->span, "@%s argument 'allowCredentials' must be \"true\" or \"false\"", an);
        }
    }
    if (given[MAX_AGE]) {
        Expr *e = given[MAX_AGE]->value;
        int64_t n = 0;
        if (given[MAX_AGE]->is_list || given[MAX_AGE]->nested || check_value(S, e).kind == TY_ERROR) {
            if (given[MAX_AGE]->is_list || given[MAX_AGE]->nested) {
                error(S, given[MAX_AGE]->span, "@%s argument 'maxAge' must be a constant number of seconds", an);
            }
        } else if (e->type.kind != TY_INT || !const_int(e, &n, 0)) {
            error(S, e->span, "@%s argument 'maxAge' must be a constant number of seconds", an);
        } else {
            spec->max_age = n < 0 ? -1 : n;
        }
    }
    return spec;
}

/* A handler's @CrossOrigin, with its class's: credentials can't go to every
 * origin, which is what no origins means. */
static void check_cross_origin(Sema *S, const ClassSym *c, const MethodSym *m) {
    const CorsSpec *specs[2] = {c->cors, m->cors};
    int credentials = -1;
    size_t origins = 0, patterns = 0;
    bool any = false;
    for (int i = 0; i < 2; i++) {
        if (!specs[i]) continue;
        if (specs[i]->credentials >= 0) credentials = specs[i]->credentials;
        origins += specs[i]->counts[CORS_ORIGINS];
        patterns += specs[i]->counts[CORS_PATTERNS];
        for (size_t k = 0; k < specs[i]->counts[CORS_ORIGINS]; k++) any = any || !strcmp(specs[i]->lists[CORS_ORIGINS][k], "*");
    }
    if (credentials == 1 && (any || (!origins && !patterns))) {
        const Annotation *a = m->cross_origin_ann ? m->cross_origin_ann : c->cross_origin_ann;
        error(S, a->span, "@CrossOrigin with allowCredentials = \"true\" needs the origins listed (or originPatterns): "
              "browsers don't send credentials to the origin \"*\"%s", any ? "" : ", which is what no origins means");
    }
}

/* @ResponseStatus(HttpStatus.NOT_FOUND), (404), (code = ..., reason = "..."). */
static void fold_status(Sema *S, StatusSpec *st) {
    const Annotation *a = st->ann;
    ArgSpec spec[] = {{"value", "code", NULL}, {"reason", NULL, NULL}};
    if (!a || !annotation_args(S, a, spec, 2)) return;
    st->cpp = "::coil::Int(500)";
    if (spec[1].value) st->reason = fold_string(S, a, spec[1].value);
    Expr *e = spec[0].value;
    if (!e) return;
    Type t = check_value(S, e);
    int64_t n;
    if (t.kind == TY_ERROR) return;
    StrBuf b = {0};
    if (e->kind == EXPR_MEMBER && e->ref == REF_FIELD && e->sym.field->owner->library != LIB_NONE &&
        strcmp(e->sym.field->owner->qualified, "coil.http.HttpStatus") == 0) {
        sb_printf(&b, "::coil::http::HttpStatus::" SV_FMT ".unchecked()", SV_ARG(e->as.member.name));
    } else if (t.kind == TY_INT && const_int(e, &n, 0) && n >= 100 && n <= 999) {
        sb_printf(&b, "::coil::Int(%d)", (int)n);
    } else {
        error(S, e->span, "@ResponseStatus takes a constant status, such as HttpStatus.NOT_FOUND");
    }
    if (b.len) st->cpp = arena_strdup(S->arena, b.data);
    sb_free(&b);
}

/* The exceptions of a class's @ExceptionHandler methods, each before its
 * superclasses, so that the first that fits is the closest. */
static void fold_error_handlers(Sema *S, ClassSym *c) {
    Vec(HandledError) all = {0};
    for (size_t i = 0; i < c->method_count; i++) {
        MethodSym *m = c->methods[i];
        const Annotation *a = m->handles_ann;
        if (!a) continue;
        size_t before = all.len;
        const AnnotationArg *arg = a->arg_count ? &a->args[0] : NULL;
        if (a->arg_count > 1 || (arg && arg->name.len && !sv_eq_cstr(arg->name, "value") &&
                                 !sv_eq_cstr(arg->name, "exception"))) {
            error(S, a->span, "@ExceptionHandler takes exception classes: @ExceptionHandler(NoSuchOrder.class)");
            continue;
        }
        size_t n = !arg ? 0 : arg->is_list ? arg->list_count : 1;
        bool bad = false;
        for (size_t k = 0; k < n; k++) {
            const AnnotationArg *one = arg->is_list ? &arg->list[k] : arg;
            Type t = one->nested || one->is_list ? ty(TY_VOID) : check_value(S, one->value);
            if (t.kind == TY_ERROR) {
                bad = true;
            } else if (t.kind != TY_OBJECT || t.cls != S->class_cls || one->value->kind != EXPR_CLASS_LIT ||
                       t.args[0].kind != TY_OBJECT || !t.args[0].cls->is_throwable) {
                error(S, one->span, "@ExceptionHandler takes exception classes, such as NoSuchOrder.class");
                bad = true;
            } else {
                HandledError h = {t.args[0], m};
                vec_push(&all, h);
            }
        }
        /* Without classes: those of its parameters. */
        for (size_t k = 0; !n && k < m->param_count; k++) {
            if (m->hparams[k].kind != HP_ERROR) continue;
            HandledError h = {m->params[k], m};
            vec_push(&all, h);
        }
        if (all.len == before && !bad) {
            error(S, a->span, "@ExceptionHandler method '" SV_FMT "' names no exception: give it an argument or a "
                  "parameter with the exception's class", SV_ARG(m->name));
        }
        for (size_t k = 0; n && k < m->param_count; k++) {
            if (m->hparams[k].kind != HP_ERROR || m->params[k].kind == TY_ERROR) continue;
            for (size_t j = before; j < all.len; j++) {
                if (is_subtype(all.items[j].type, m->params[k])) continue;
                error(S, m->decl->params[k].span, "parameter '" SV_FMT "' cannot hold a '%s', which the method handles",
                      SV_ARG(m->decl->params[k].name), type_name(all.items[j].type));
                break;
            }
        }
        for (size_t j = before; j < all.len; j++) {
            for (size_t k = 0; k < j; k++) {
                if (!type_eq(all.items[k].type, all.items[j].type)) continue;
                error(S, a->span, "'%s' is already handled by @ExceptionHandler method '" SV_FMT "'",
                      type_name(all.items[j].type), SV_ARG(all.items[k].method->name));
            }
        }
    }
    c->handled = zalloc(S, (all.len + 1) * sizeof *c->handled);
    bool *done = zalloc(S, all.len + 1);
    while (c->handled_count < all.len) {
        for (size_t i = 0; i < all.len; i++) {
            bool blocked = done[i];
            for (size_t k = 0; k < all.len && !blocked; k++) {
                blocked = !done[k] && k != i && below(all.items[k].type.cls, all.items[i].type.cls);
            }
            if (blocked) continue;
            done[i] = true;
            c->handled[c->handled_count++] = all.items[i];
        }
    }
    vec_free(&all);
}

/* What a constraint can be on. */
typedef enum { ON_ANY, ON_TEXT, ON_SIZED, ON_NUMBER, ON_TIME, ON_BOOL } ConstraintTarget;

static bool constraint_fits(Sema *S, ConstraintTarget on, Type t) {
    const char *q = t.kind == TY_OBJECT && t.cls->library != LIB_NONE ? t.cls->qualified : "";
    switch (on) {
    case ON_ANY: return true;
    case ON_TEXT: return t.kind == TY_STRING;
    case ON_SIZED:
        return t.kind == TY_STRING || (t.kind == TY_OBJECT && (t.cls == S->list_cls || t.cls == S->set_cls ||
                                                               t.cls == S->map_cls || t.cls == array_class));
    case ON_NUMBER: return t.kind == TY_INT || t.kind == TY_DOUBLE || t.kind == TY_FLOAT;
    case ON_TIME:
        return !strcmp(q, "coil.util.Date") || !strcmp(q, "coil.util.DateTime") || !strcmp(q, "coil.util.Instant");
    case ON_BOOL: return t.kind == TY_BOOL;
    }
    return false;
}

static bool constraint_int(Sema *S, const Annotation *a, const ArgSpec *arg, int64_t *out) {
    if (!arg->value) return true;
    Type t = check_value(S, arg->value);
    if (t.kind == TY_ERROR) return false;
    if (t.kind == TY_INT && const_int(arg->value, out, 0)) return true;
    error(S, arg->value->span, "@%s argument '%s' must be a constant Int", qualname_str(S, &a->name), arg->name);
    return false;
}

/* The message with {min} and the like replaced by the arguments' values. */
static const char *constraint_message(Sema *S, const char *text, const char *const (*vars)[2], size_t n) {
    StrBuf b = {0};
    for (const char *p = text; *p;) {
        size_t i = 0, len = 0;
        for (; *p == '{' && i < n; i++) {
            len = strlen(vars[i][0]);
            if (strncmp(p + 1, vars[i][0], len) == 0 && p[1 + len] == '}') break;
        }
        if (*p == '{' && i < n) {
            sb_append(&b, vars[i][1]);
            p += len + 2;
        } else {
            sb_append_n(&b, p++, 1);
        }
    }
    const char *s = arena_strdup(S->arena, b.data ? b.data : "");
    sb_free(&b);
    return s;
}

static void fold_checks(Sema *S, Checks *ck, Type t) {
    static const struct {
        const char *name;
        ConstraintTarget on;
        const char *cpp; /* for those without arguments */
        const char *message;
    } defs[] = {
        {"NotNull", ON_ANY, "NotNull()", "must not be null"},
        {"Null", ON_ANY, "Null()", "must be null"},
        {"NotBlank", ON_TEXT, "NotBlank()", "must not be blank"},
        {"NotEmpty", ON_SIZED, "NotEmpty()", "must not be empty"},
        {"Size", ON_SIZED, NULL, "size must be between {min} and {max}"},
        {"Min", ON_NUMBER, NULL, "must be greater than or equal to {value}"},
        {"Max", ON_NUMBER, NULL, "must be less than or equal to {value}"},
        {"DecimalMin", ON_NUMBER, NULL, NULL},
        {"DecimalMax", ON_NUMBER, NULL, NULL},
        {"Positive", ON_NUMBER, "DecimalMin(0, false)", "must be greater than 0"},
        {"PositiveOrZero", ON_NUMBER, "DecimalMin(0, true)", "must be greater than or equal to 0"},
        {"Negative", ON_NUMBER, "DecimalMax(0, false)", "must be less than 0"},
        {"NegativeOrZero", ON_NUMBER, "DecimalMax(0, true)", "must be less than or equal to 0"},
        {"Digits", ON_NUMBER, NULL, "numeric value out of bounds (<{integer} digits>.<{fraction} digits> expected)"},
        {"Email", ON_TEXT, "Email()", "must be a well-formed email address"},
        {"Pattern", ON_TEXT, NULL, "must match \"{regexp}\""},
        {"Past", ON_TIME, "When(true, false)", "must be a past date"},
        {"PastOrPresent", ON_TIME, "When(true, true)", "must be a date in the past or in the present"},
        {"Future", ON_TIME, "When(false, false)", "must be a future date"},
        {"FutureOrPresent", ON_TIME, "When(false, true)", "must be a date in the present or in the future"},
        {"AssertTrue", ON_BOOL, "Asserts(true)", "must be true"},
        {"AssertFalse", ON_BOOL, "Asserts(false)", "must be false"},
    };
    static const char *const targets[] = {
        "", "a String", "a String, List, Set, Map or array", "an Int, Double or Float", "a Date, DateTime or Instant",
        "a Boolean",
    };
    if (ck->ann_count || ck->valid_ann) S->uses_validation = true;
    ck->items = zalloc(S, (ck->ann_count + 1) * sizeof *ck->items);
    for (size_t i = 0; i < ck->ann_count; i++) {
        const Annotation *a = ck->anns[i];
        StrView simple = annotation_simple(a);
        size_t d = 0;
        while (!sv_eq_cstr(simple, defs[d].name)) d++;
        const char *name = defs[d].name;
        if (t.kind == TY_ERROR) continue;
        if (!constraint_fits(S, defs[d].on, t)) {
            error(S, a->span, "@%s cannot check '%s': it needs %s", name, type_name(t), targets[defs[d].on]);
            continue;
        }
        ArgSpec spec[3] = {{"message", NULL, NULL}, {NULL, NULL, NULL}, {NULL, NULL, NULL}};
        size_t n = 1, msg = 0;
        bool size = !strcmp(name, "Size"), digits = !strcmp(name, "Digits"), pattern = !strcmp(name, "Pattern"),
             limit = !strcmp(name, "Min") || !strcmp(name, "Max"),
             decimal = !strcmp(name, "DecimalMin") || !strcmp(name, "DecimalMax");
        if (limit || decimal) {
            spec[0].name = "value";
            spec[1].name = "message";
            msg = 1;
            n = 2;
            if (decimal) spec[n++].name = "inclusive";
        } else if (size || digits) {
            spec[1].name = size ? "min" : "integer";
            spec[2].name = size ? "max" : "fraction";
            n = 3;
        } else if (pattern) {
            spec[1].name = "regexp";
            n = 2;
        }
        if (!annotation_args(S, a, spec, n)) continue;
        const char *text = defs[d].message, *regex = NULL, *cpp = defs[d].cpp;
        char code[160], first[32] = "", second[32] = "";
        const char *vars[3][2] = {{"", ""}, {"", ""}, {"", ""}};
        size_t var_count = 0;
        if (limit) {
            int64_t v = 0;
            if (!spec[0].value) {
                error(S, a->span, "@%s needs a value: @%s(1)", name, name);
                continue;
            }
            if (!constraint_int(S, a, &spec[0], &v)) continue;
            snprintf(first, sizeof first, "%" PRId64, v);
            if (v == INT64_MIN) snprintf(code, sizeof code, "%s(INT64_MIN)", name);
            else snprintf(code, sizeof code, "%s(INT64_C(%s))", name, first);
            cpp = code;
            vars[0][0] = "value", vars[0][1] = first;
            var_count = 1;
        } else if (decimal) {
            const char *v = spec[0].value ? fold_string(S, a, spec[0].value) : NULL;
            bool inclusive = true;
            if (!spec[0].value) error(S, a->span, "@%s needs a value: @%s(\"0.5\")", name, name);
            if (!v) continue;
            fold_bool(S, a, &spec[2], &inclusive);
            char *end;
            double num = strtod(v, &end);
            if (end == v || *end || strspn(v, "+-0123456789.eE") != strlen(v) || strlen(v) > 40 || num - num != 0) {
                error(S, spec[0].value->span, "@%s needs a number, not \"%s\"", name, v);
                continue;
            }
            snprintf(code, sizeof code, "%s(%.17g, %s)", name, num, inclusive ? "true" : "false");
            cpp = code;
            bool min = !strcmp(name, "DecimalMin");
            text = min ? inclusive ? "must be greater than or equal to {value}" : "must be greater than {value}"
                       : inclusive ? "must be less than or equal to {value}" : "must be less than {value}";
            vars[0][0] = "value", vars[0][1] = v;
            var_count = 1;
        } else if (size || digits) {
            int64_t lo = 0, hi = size ? INT32_MAX : 0;
            if (digits && (!spec[1].value || !spec[2].value)) {
                error(S, a->span, "@Digits needs 'integer' and 'fraction': @Digits(integer = 5, fraction = 2)");
                continue;
            }
            if (!constraint_int(S, a, &spec[1], &lo) || !constraint_int(S, a, &spec[2], &hi)) continue;
            if (lo < 0 || hi < 0 || (size && hi < lo)) {
                error(S, a->span, size ? "@Size needs 0 <= min <= max" : "@Digits cannot have negative arguments");
                continue;
            }
            snprintf(first, sizeof first, "%" PRId64, lo);
            snprintf(second, sizeof second, "%" PRId64, hi);
            snprintf(code, sizeof code, "%s(%s, %s)", name, first, second);
            cpp = code;
            vars[0][0] = spec[1].name, vars[0][1] = first;
            vars[1][0] = spec[2].name, vars[1][1] = second;
            var_count = 2;
        } else if (pattern) {
            if (!spec[1].value) {
                error(S, a->span, "@Pattern needs 'regexp': @Pattern(regexp = \"[a-z]+\")");
                continue;
            }
            regex = fold_string(S, a, spec[1].value);
            if (!regex) continue;
            coil_regex re;
            char why[256];
            if (!coil_regex_compile(regex, &re, why, sizeof why)) {
                error(S, spec[1].value->span, "invalid regular expression: %s", why);
                continue;
            }
            coil_regex_free(&re);
            vars[0][0] = "regexp", vars[0][1] = regex;
            var_count = 1;
        }
        if (spec[msg].value) text = fold_string(S, a, spec[msg].value);
        if (!text) continue;
        Constraint *out = &ck->items[ck->count++];
        out->code = name;
        out->regex = regex;
        out->cpp = cpp ? arena_strdup(S->arena, cpp) : NULL;
        out->message = constraint_message(S, text, (const char *const (*)[2])vars, var_count);
    }
}

static void fold_validation(Sema *S, ClassSym *c) {
    bool component = c->is_component || c->is_application;
    if (c->validated_ann && !component) {
        error(S, c->validated_ann->span, "@Validated on a class needs a component, whose methods it checks");
    }
    for (size_t i = 0; i < c->field_count; i++) fold_checks(S, &c->fields[i]->checks, c->fields[i]->type);
    for (size_t i = 0; i < c->method_count; i++) {
        MethodSym *m = c->methods[i];
        if (m->owner != c) continue;
        fold_checks(S, &m->checks, m->ret);
        if (!m->param_checks) continue;
        const Annotation *first = NULL;
        for (size_t k = 0; k < m->param_count; k++) {
            Checks *ck = &m->param_checks[k];
            fold_checks(S, ck, m->params[k]);
            if (!first) first = ck->ann_count ? ck->anns[0] : ck->valid_ann;
        }
        if (m->route_ann || !first) continue; /* handlers check theirs before the call */
        m->validated = c->validated_ann && component && (m->modifiers & MOD_PUBLIC);
        if (!m->validated) {
            warning_in(S, S->file, first->span, "@%s is not checked: it needs a public method of a component with "
                       "@Validated on its class", qualname_str(S, &first->name));
        }
    }
}

/* @PreAuthorize("expression"), @Secured({"ROLE_A", ...}), @RolesAllowed({"A", ...}). */
static void fold_method_security(Sema *S, MethodSym *m, const Annotation **slot) {
    const Annotation *a = *slot;
    if (!a) return;
    bool post = slot == &m->post_security_ann;
    StrView simple = annotation_simple(a);
    bool pre = post || sv_eq_cstr(simple, "PreAuthorize"), jsr = sv_eq_cstr(simple, "RolesAllowed");
    bool on = pre ? S->pre_post_enabled : jsr ? S->jsr250_enabled : S->secured_enabled;
    if (!S->method_security_ann || !on) {
        bool warned = false;
        for (size_t i = 0; i < S->security_warned.len && !warned; i++) warned = S->security_warned.items[i] == a;
        if (!warned) {
            vec_push(&S->security_warned, a);
            const char *how = pre ? "@EnableMethodSecurity" : jsr ? "@EnableMethodSecurity(jsr250Enabled = true)"
                                                                 : "@EnableMethodSecurity(securedEnabled = true)";
            warning_in(S, S->file, a->span, "@%s is not checked: it needs %s on a class", qualname_str(S, &a->name),
                       how);
        }
        *slot = NULL;
        return;
    }
    ArgSpec spec[] = {{"value", NULL, NULL}};
    if (!annotation_args(S, a, spec, 1)) {
        *slot = NULL;
        return;
    }
    if (pre) {
        const char *e = spec[0].value ? fold_string(S, a, spec[0].value) : NULL;
        if (!spec[0].value) error(S, a->span, "@%s needs an expression, such as \"hasRole('ADMIN')\"",
                  qualname_str(S, &a->name));
        if (!e) {
            *slot = NULL;
            return;
        }
        if (post) {
            m->post_authorize = e;
            m->post_paths = check_expression_paths(S, m, a, e, true, &m->post_path_count);
        } else {
            m->pre_authorize = e;
            m->pre_paths = check_expression_paths(S, m, a, e, false, &m->pre_path_count);
        }
        return;
    }
    const AnnotationArg *arg = a->arg_count ? &a->args[0] : NULL;
    size_t n = !arg ? 0 : arg->is_list ? arg->list_count : 1;
    m->secured = zalloc(S, (n + 1) * sizeof *m->secured);
    for (size_t i = 0; i < n; i++) {
        const AnnotationArg *one = arg->is_list ? &arg->list[i] : arg;
        const char *name = one->nested ? NULL : fold_string(S, a, one->value);
        if (one->nested) error(S, one->span, "@%s needs authorities, as Strings", qualname_str(S, &a->name));
        if (!name) continue;
        if (jsr && strncmp(name, "ROLE_", 5) != 0) {
            /* Jsr250AuthorizationManager: a role without the prefix gets it. */
            size_t len = strlen(name);
            char *r = arena_alloc(S->arena, len + 6);
            memcpy(r, "ROLE_", 5);
            memcpy(r + 5, name, len + 1);
            name = r;
        }
        m->secured[m->secured_count++] = name;
    }
    if (!n) error(S, a->span, "@%s needs at least one %s", qualname_str(S, &a->name), jsr ? "role" : "authority");
}

static bool any_profile(const void *ctx, const char *name, size_t length) {
    (void)ctx, (void)name, (void)length;
    return true;
}

/* @Profile("dev"), @Profile({"dev", "!eu"}): any of them. NULL after an error. */
static const char *fold_profile(Sema *S, const Annotation *a) {
    const AnnotationArg *arg = a->arg_count ? &a->args[0] : NULL;
    size_t n = !arg ? 0 : arg->is_list ? arg->list_count : 1;
    if (!n || a->arg_count > 1 || (arg->name.len && !sv_eq_cstr(arg->name, "value"))) {
        error(S, a->span, "@Profile takes profiles: @Profile(\"dev\"), @Profile(\"!prod\") or @Profile({\"dev\", \"test\"})");
        return NULL;
    }
    StrBuf all = {0};
    bool ok = true;
    for (size_t i = 0; i < n; i++) {
        const AnnotationArg *one = arg->is_list ? &arg->list[i] : arg;
        const char *e = one->nested || one->is_list ? NULL : fold_string(S, a, one->value);
        if (!e) {
            ok = false;
        } else if (coil_profile_matches(e, any_profile, NULL) < 0) {
            error(S, one->span, "malformed profile expression \"%s\": it has names, '!', '&', '|' and parentheses, "
                  "which '&' and '|' need to mix", e);
            ok = false;
        }
        if (ok) sb_printf(&all, n > 1 ? "%s(%s)" : "%s%s", i ? " | " : "", e);
    }
    const char *out = ok ? arena_strdup(S->arena, all.data) : NULL;
    sb_free(&all);
    return out;
}

bool sema_binds_field(const FieldSym *f) {
    return f->decl && !is_static_field(f) && (f->owner->is_record || !(f->modifiers & MOD_FINAL)) && !f->autowired &&
           !f->value_ann && !f->shared;
}

static bool has_accessor(const ClassSym *c, const FieldSym *f) {
    for (size_t i = 0; i < c->method_count; i++) {
        StrView n = c->methods[i]->name;
        size_t p = n.len > 3 && (!strncmp(n.ptr, "get", 3) || !strncmp(n.ptr, "set", 3)) ? 3
                   : n.len > 2 && !strncmp(n.ptr, "is", 2)                               ? 2
                                                                                         : 0;
        if (!p || n.len - p != f->name.len) continue;
        char first = f->name.ptr[0];
        if (first >= 'a' && first <= 'z') first = (char)(first - 'a' + 'A');
        if (n.ptr[p] == first && !strncmp(n.ptr + p + 1, f->name.ptr + 1, f->name.len - 1)) return true;
    }
    return false;
}

static void bind_class(Sema *S, ClassSym *c);

/* What a setting, or those below one, can be made into. */
static bool bindable(Sema *S, Type t, int depth) {
    if (is_builtin_kind(t) || t.kind == TY_ERROR) return true;
    if (t.kind != TY_OBJECT || depth > 8) return false;
    if (t.cls->is_enum || t.cls == find_class(S, "coil.util.Duration")) return true;
    if (t.cls == S->list_cls || t.cls == S->set_cls) return t.nargs == 1 && bindable(S, t.args[0], depth + 1);
    if (t.cls == S->map_cls) return t.nargs == 2 && t.args[0].kind == TY_STRING && bindable(S, t.args[1], depth + 1);
    ClassSym *c = t.cls;
    if (c->library != LIB_NONE || c->is_interface || c->is_abstract || c->is_inner || c->tparam_count || c->prelude ||
        (is_bean_class(c) && !c->config_ann)) {
        return false;
    }
    bool created = c->is_record;
    for (size_t i = 0; i < c->ctor_count; i++) created = created || c->ctors[i]->param_count == 0;
    if (created) bind_class(S, c);
    return created;
}

/* Marks a class that settings fill, and those that its fields have. */
static void bind_class(Sema *S, ClassSym *c) {
    if (c->binds) return;
    c->binds = S->uses_binding = true;
    if (c->superclass && c->superclass->cls->library == LIB_NONE) bind_class(S, c->superclass->cls);
    for (size_t i = 0; i < c->field_count; i++) {
        FieldSym *f = c->fields[i];
        f->bound = sema_binds_field(f) && bindable(S, f->type, 0);
        if (f->bound || !sema_binds_field(f)) continue;
        if (!c->is_record && !has_accessor(c, f)) continue; /* the class's own business */
        error_in(S, c->file, f->decl->type->span, "settings cannot be made into '%s'; use a builtin type, an enum, a "
                 "Duration, a class or record with a constructor to call, or a List, Set or Map<String, ...> of those",
                 type_name(f->type));
    }
}

/* @ConfigurationProperties("app.mail"), or prefix = "app.mail". */
static void fold_config_properties(Sema *S, ClassSym *c) {
    const Annotation *a = c->config_ann;
    ArgSpec spec[] = {{"value", "prefix", NULL}};
    if (!annotation_args(S, a, spec, 1)) return;
    const char *prefix = spec[0].value ? fold_string(S, a, spec[0].value) : NULL;
    if (spec[0].value && !prefix) return;
    bool ok = prefix && prefix[0] >= 'a' && prefix[0] <= 'z';
    for (const char *p = prefix; ok && *p; p++) {
        ok = (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') ||
             ((*p == '-' || *p == '.') && ((p[1] >= 'a' && p[1] <= 'z') || (p[1] >= '0' && p[1] <= '9')));
    }
    if (!ok) {
        error(S, spec[0].value ? spec[0].value->span : a->span, "@ConfigurationProperties needs the settings' prefix, in "
              "lower case with '-' between words: @ConfigurationProperties(\"app.mail-server\")");
        return;
    }
    c->config_prefix = prefix;
    bind_class(S, c);
}

/* @IpcService("auth-service"): the name in ipc://auth-service. It becomes a
 * file name at run time: net::valid_service_name() has the same rule. */
static void fold_ipc_service(Sema *S, ClassSym *c) {
    const Annotation *a = c->ipc_ann;
    ArgSpec spec[] = {{"value", "name", NULL}};
    if (!annotation_args(S, a, spec, 1)) return;
    const char *name = spec[0].value ? fold_string(S, a, spec[0].value) : NULL;
    if (spec[0].value && !name) return;
    size_t n = name ? strlen(name) : 0;
    bool ok = n > 0 && n <= 63 && name[0] >= 'a' && name[0] <= 'z' && name[n - 1] != '-';
    for (const char *p = name; ok && *p; p++) {
        ok = (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '-';
    }
    if (!ok) {
        error(S, spec[0].value ? spec[0].value->span : a->span, "@IpcService needs the service's name: up to 63 "
              "lower-case letters, digits and '-', starting with a letter: @IpcService(\"auth-service\")");
        return;
    }
    for (size_t i = 0; i < S->classes.len; i++) {
        const ClassSym *other = S->classes.items[i];
        if (other != c && other->ipc_service && strcmp(other->ipc_service, name) == 0) {
            error(S, spec[0].value->span, "the service name '%s' is already taken by '%s'", name, other->qualified);
            return;
        }
    }
    c->ipc_service = name;
    S->uses_ipc = true;
}

static void fold_annotations(Sema *S, ClassSym *c) {
    S->file = c->file;
    S->cls = c;
    S->method = NULL;
    S->field = NULL;
    S->is_static = true;
    S->locals.len = 0;
    for (size_t i = 0; i < c->field_count; i++) {
        FieldSym *f = c->fields[i];
        if (!f->value_ann) continue;
        const char *v = fold_string(S, f->value_ann, f->value_ann->args[0].value);
        if (v) f->value_text = v;
    }
    for (size_t i = 0; i < c->field_count; i++) fold_json_info(S, &c->fields[i]->json, NULL);
    for (size_t i = 0; i < c->method_count; i++) fold_json_info(S, &c->methods[i]->json, c->methods[i]);
    if (is_bean_class(c)) c->bean_name = decapitalize(S, c->name);
    fold_status(S, &c->status);
    fold_error_handlers(S, c);
    fold_retries(S, c);
    fold_validation(S, c);
    if (c->component_ann && !c->is_advice) {
        ArgSpec spec[] = {{"value", NULL, NULL}};
        if (annotation_args(S, c->component_ann, spec, 1) && spec[0].value) {
            const char *name = fold_string(S, c->component_ann, spec[0].value);
            if (name && name[0]) c->bean_name = name;
        }
    }
    fold_injection(S, c);
    c->route_prefix = "";
    if (c->profile_ann) c->profile = fold_profile(S, c->profile_ann);
    for (size_t i = 0; i < c->method_count; i++) {
        MethodSym *m = c->methods[i];
        if (m->owner == c && m->profile_ann) m->profile = fold_profile(S, m->profile_ann);
    }
    if (c->config_ann) fold_config_properties(S, c);
    if (c->ipc_ann) fold_ipc_service(S, c);
    if (c->cross_origin_ann && c->is_controller) c->cors = fold_cross_origin(S, c->cross_origin_ann);
    if (c->prefix_ann) {
        ArgSpec spec[] = {{"value", "path", NULL}};
        c->route_prefix = NULL;
        if (annotation_args(S, c->prefix_ann, spec, 1)) {
            c->route_prefix = spec[0].value ? fold_string(S, c->prefix_ann, spec[0].value) : "";
        }
    }
    for (size_t i = 0; i < c->method_count; i++) {
        if (c->methods[i]->route_ann) fold_handler(S, c, c->methods[i]);
        if (c->methods[i]->cross_origin_ann) c->methods[i]->cors = fold_cross_origin(S, c->methods[i]->cross_origin_ann);
        if (c->methods[i]->route_path && (c->cors || c->methods[i]->cors)) check_cross_origin(S, c, c->methods[i]);
        fold_status(S, &c->methods[i]->status);
        fold_query(S, c, c->methods[i]);
        fold_scheduled(S, c->methods[i]);
        if (c->methods[i]->owner != c) continue;
        fold_method_security(S, c->methods[i], &c->methods[i]->security_ann);
        fold_method_security(S, c->methods[i], &c->methods[i]->post_security_ann);
    }
    if (c->transactional_ann) {
        ArgSpec spec[] = {{"readOnly", NULL, NULL}};
        bool read_only;
        if (annotation_args(S, c->transactional_ann, spec, 1)) fold_bool(S, c->transactional_ann, &spec[0], &read_only);
    }
    fold_entity(S, c);
}

/* ---- Dependency injection: shared parameters and fields -------------------- */

/* Can a value of type t be a bean, so that a parameter of it shares one?
 * Project classes and interfaces that a component is, or that a @Bean method
 * returns. */
static bool is_component_type(Sema *S, Type t) {
    if (t.kind != TY_OBJECT || t.cls->library != LIB_NONE || t.cls->tparam_count) return false;
    for (size_t i = 0; i < S->classes.len; i++) {
        ClassSym *c = S->classes.items[i];
        if (is_bean_class(c) && !c->tparam_count && is_subtype(ty_cls(TY_OBJECT, c), t)) return true;
        for (size_t k = 0; is_bean_class(c) && k < c->method_count; k++) {
            const MethodSym *m = c->methods[k];
            if (m->bean_ann && is_subtype(m->ret, t)) return true;
        }
    }
    return false;
}

/* this.f = p, or f = p, as a top-level statement of a constructor: the
 * field's name, if p is the parameter. */
static bool sets_field_from(const Stmt *s, StrView param, const MethodSym *m, StrView *field) {
    if (s->kind != STMT_EXPR || s->as.expr->kind != EXPR_ASSIGN || s->as.expr->as.assign.compound) return false;
    const Expr *t = s->as.expr->as.assign.target, *v = s->as.expr->as.assign.value;
    if (v->kind != EXPR_NAME || !sv_eq(v->as.name, param)) return false;
    if (t->kind == EXPR_MEMBER && t->as.member.object->kind == EXPR_THIS && !t->as.member.object->outer) {
        *field = t->as.member.name;
        return true;
    }
    if (t->kind != EXPR_NAME) return false;
    for (size_t k = 0; k < m->param_count; k++) {
        if (sv_eq(m->decl->params[k].name, t->as.name)) return false; /* a parameter, not the field */
    }
    *field = t->as.name;
    return true;
}

static void check_injected_params(Sema *S, ClassSym *c, MethodSym *m) {
    bool injected = m->bean_ann || m == c->boot_ctor;
    for (size_t k = 0; m->wires && k < m->param_count; k++) {
        Wire *w = &m->wires[k];
        const Annotation *a = w->qualifier_ann ? w->qualifier_ann : w->value_ann;
        if (!a) continue;
        if (!injected) {
            error_in(S, c->file, a->span, "@%s on a parameter is only supported in the constructor that the container "
                     "calls, or a @Bean method", qualname_str(S, &a->name));
            w->qualifier_ann = w->value_ann = NULL;
            continue;
        }
        if (w->qualifier_ann && w->value_ann) {
            error_in(S, c->file, w->value_ann->span, "a parameter cannot be both @Value and @Qualifier");
            w->value_ann = NULL;
        }
        if (w->value_ann && (w->value_ann->arg_count != 1 ||
                             (w->value_ann->args[0].name.len && !sv_eq_cstr(w->value_ann->args[0].name, "value")))) {
            error_in(S, c->file, w->value_ann->span,
                     "@Value takes one argument: a property expression such as \"${server.port}\"");
            w->value_ann = NULL;
        } else if (w->value_ann && m->params[k].kind != TY_ERROR && !value_type_ok(S, m->params[k])) {
            error_in(S, c->file, m->decl->params[k].span,
                     "@Value cannot convert to '%s'; use String, Int, Double, Float, Boolean, Char, or a List or Set "
                     "of those", type_name(m->params[k]));
            w->value_ann = NULL;
        }
    }
    if (!injected) return;
    if (!m->wires) m->wires = zalloc(S, (m->param_count ? m->param_count : 1) * sizeof *m->wires);
    for (size_t k = 0; k < m->param_count; k++) {
        Type t = m->params[k];
        if (m->wires[k].value_ann || t.kind == TY_ERROR || t.kind == TY_OBJECT) continue;
        error_in(S, c->file, m->decl->params[k].span,
                 "parameter '" SV_FMT "' of type '%s' needs @Value(\"${...}\"): the container passes beans, which are "
                 "objects", SV_ARG(m->decl->params[k].name), type_name(t));
    }
}

/* Before bodies are checked: which constructor and @Bean parameters share a
 * bean, and which fields constructors set from them (those share it too). */
static void prepare_injection(Sema *S) {
    for (size_t i = 0; i < S->classes.len; i++) {
        ClassSym *c = S->classes.items[i];
        S->file = c->file;
        bool plain = !c->is_record && !c->is_enum && !c->is_interface && !c->is_anon && !c->tparam_count;
        for (size_t pass = 0; pass < 2; pass++) {
            size_t n = pass ? c->method_count : c->ctor_count;
            for (size_t j = 0; j < n; j++) {
                MethodSym *m = pass ? c->methods[j] : c->ctors[j];
                if (m->owner != c || !m->decl) continue;
                if (pass && !m->bean_ann) {
                    if (m->wires) check_injected_params(S, c, m); /* reports misplaced annotations */
                    continue;
                }
                check_injected_params(S, c, m);
                if (!plain && !m->bean_ann) continue;
                for (size_t k = 0; k < m->param_count; k++) {
                    if (m->wires && m->wires[k].value_ann) continue;
                    if (!is_component_type(S, m->params[k])) continue;
                    if (!m->shared_params) m->shared_params = zalloc(S, m->param_count * sizeof *m->shared_params);
                    m->shared_params[k] = true;
                }
                if (pass || !m->shared_params || !m->decl->body) continue;
                const Stmt *body = m->decl->body;
                for (size_t k = 0; k < m->param_count; k++) {
                    if (!m->shared_params[k]) continue;
                    for (size_t st = 0; st < body->as.block.count; st++) {
                        StrView name;
                        if (!sets_field_from(body->as.block.items[st], m->decl->params[k].name, m, &name)) continue;
                        for (size_t fi = 0; fi < c->field_count; fi++) {
                            FieldSym *f = c->fields[fi];
                            if (!sv_eq(f->name, name) || is_static_field(f) || f->autowired || f->value_ann || !f->decl ||
                                f->decl->init) {
                                continue;
                            }
                            if (is_component_type(S, f->type) && is_subtype(m->params[k], f->type)) f->shared = true;
                        }
                    }
                }
            }
        }
    }
}

/* ---- Pass 6: components and their wiring ------------------------------------ */

/* Spring's scan order: by path, as a sorted directory listing has it
 * ("Bar.class" before "b/"). */
static int scan_cmp(const void *pa, const void *pb) {
    const char *a = (*(ClassSym *const *)pa)->qualified, *b = (*(ClassSym *const *)pb)->qualified;
    for (;;) {
        const char *ea = strchr(a, '.'), *eb = strchr(b, '.');
        char sa[256], sb[256];
        snprintf(sa, sizeof sa, "%.*s%s", (int)(ea ? (size_t)(ea - a) : strlen(a)), a, ea ? "" : ".class");
        snprintf(sb, sizeof sb, "%.*s%s", (int)(eb ? (size_t)(eb - b) : strlen(b)), b, eb ? "" : ".class");
        int r = strcmp(sa, sb);
        if (r || !ea || !eb) return r;
        a = ea + 1;
        b = eb + 1;
    }
}

static bool in_package(const char *pkg, const char *base) {
    size_t n = strlen(base);
    return strncmp(pkg, base, n) == 0 && (pkg[n] == '\0' || pkg[n] == '.');
}

/* "/users/{id}" and "/users/{name}" map the same requests. */
static bool same_route_shape(const char *a, const char *b) {
    while (*a && *b) {
        if (*a == '{' && *b == '{') {
            a = strchr(a, '}');
            b = strchr(b, '}');
        } else if (*a != *b) {
            return false;
        }
        a++;
        b++;
    }
    return *a == *b;
}

/* The entities of an application: like its components, those in its package
 * and the packages below it. */
static void add_entity(Sema *S, ClassVec *out, ClassSym *c, const ClassVec *from) {
    for (size_t i = 0; i < out->len; i++) {
        if (out->items[i] == c) return;
    }
    bool ours = false;
    for (size_t i = 0; i < from->len; i++) ours = ours || from->items[i] == c;
    if (!ours || c->entity_visit) return;
    c->entity_visit = true;
    if (c->entity_parent) add_entity(S, out, c->entity_parent, from);
    /* SINGLE_TABLE: the root's table has the columns of all. */
    FieldVec refers = {0};
    size_t classes = c->inheritance == INHERIT_SINGLE_TABLE && !c->entity_parent ? c->family_count : 1;
    for (size_t k = 0; k < classes; k++) {
        const ClassSym *of = classes > 1 ? c->family[k] : c;
        for (size_t i = 0; i < of->relation_count; i++) vec_push(&refers, of->relations[i]);
    }
    for (size_t i = 0; i < refers.len; i++) {
        const FieldSym *f = refers.items[i];
        if (f->relation != REL_TO_ONE) continue;
        bool never = false;
        for (const ClassSym *t = f->target; t; t = t->entity_parent) never = never || (t->entity_visit && t->is_poly);
        if (never) { /* others: order_containment() */
            error_in(S, c->file, f->decl->name_span,
                     "field '" SV_FMT "' makes '%s' refer to itself, so loading one would never end "
                     "(store the other's id in a field instead)",
                     SV_ARG(f->name), f->target->qualified);
        }
        add_entity(S, out, f->target, from);
    }
    vec_free(&refers);
    c->entity_visit = false;
    vec_push(out, c);
}

/* Tables that others refer to must be created first. */
static void order_entities(Sema *S, ClassVec *entities) {
    ClassVec sorted = {0};
    for (size_t i = 0; i < entities->len; i++) add_entity(S, &sorted, entities->items[i], entities);
    for (size_t i = 0; i < entities->len; i++) entities->items[i] = sorted.items[i];
    vec_free(&sorted);
    for (size_t i = 0; i < entities->len; i++) {
        ClassSym *c = entities->items[i];
        for (size_t k = 0; k < c->field_count; k++) {
            const FieldSym *f = c->fields[k];
            bool known = f->relation == REL_NONE;
            for (size_t j = 0; j < entities->len && !known; j++) known = entities->items[j] == f->target;
            if (!known) {
                error_in(S, c->file, f->decl->name_span,
                         "field '" SV_FMT "' refers to entity '%s', which is not in the application's package, or below it",
                         SV_ARG(f->name), f->target->qualified);
            }
            for (size_t j = 0; f->join_table && j < entities->len; j++) {
                if (strcmp(entities->items[j]->table, f->join_table) != 0) continue;
                error_in(S, c->file, f->decl->name_span, "table '%s' for field '" SV_FMT "' is already the table of entity "
                                                         "'%s'; name one with @JoinTable(name = \"...\")",
                         f->join_table, SV_ARG(f->name), entities->items[j]->qualified);
            }
        }
    }
}

/* Indexes and tables share their names in PostgreSQL and SQLite. */
static void check_index_names(Sema *S, const ClassVec *entities) {
    Vec(const TableIndex *) all = {0};
    Vec(const char *) tables = {0};
    for (size_t i = 0; i < entities->len; i++) {
        const ClassSym *c = entities->items[i];
        vec_push(&tables, c->table);
        for (size_t k = 0; k < c->index_count; k++) vec_push(&all, &c->indexes[k]);
        for (size_t f = 0; f < c->field_count; f++) {
            if (!c->fields[f]->join_table) continue;
            vec_push(&tables, c->fields[f]->join_table);
            for (size_t k = 0; k < c->fields[f]->join_index_count; k++) vec_push(&all, &c->fields[f]->join_indexes[k]);
        }
    }
    for (size_t i = 0; i < all.len; i++) {
        const TableIndex *x = all.items[i];
        const char *taken = NULL;
        for (size_t k = 0; k < i && !taken; k++) {
            if (same_name(all.items[k]->name, x->name)) taken = "a unique constraint or index";
        }
        for (size_t k = 0; k < tables.len && !taken; k++) {
            if (same_name(tables.items[k], x->name)) taken = "a table";
        }
        if (taken) error_in(S, x->file, x->span, "there is already %s called '%s'; name this one otherwise", taken, x->name);
    }
    vec_free(&all);
    vec_free(&tables);
}

static void scan_entities(Sema *S, ClassSym *app) {
    ClassVec found = {0};
    for (size_t i = 0; i < S->classes.len; i++) {
        ClassSym *c = S->classes.items[i];
        if (c->table && in_package(c->package, app->package)) vec_push(&found, c);
    }
    if (found.len) qsort(found.items, found.len, sizeof *found.items, scan_cmp);
    for (size_t i = 0; i < found.len; i++) {
        ClassSym *c = found.items[i];
        for (size_t j = 0; j < i; j++) {
            if (strcmp(found.items[j]->table, c->table) != 0) continue;
            if (c->inheritance == INHERIT_SINGLE_TABLE && found.items[j]->entity_root == c->entity_root) continue;
            error_in(S, c->file, c->decl->name_span,
                     "entity '%s' uses table '%s', which entity '%s' already does; name one with @Table(name = \"...\")",
                     c->qualified, c->table, found.items[j]->qualified);
            break;
        }
    }
    order_entities(S, &found);
    check_index_names(S, &found);
    app->entities = arena_memdup(S->arena, found.items, found.len * sizeof *found.items);
    app->entity_count = found.len;
    vec_free(&found);
}

/* ---- Injection: which bean each injection point gets ------------------------ */

typedef struct {
    BeanDef *defs;
    size_t count;
    ClassSym *app;
} Beans;

/* Where profiles decide which beans there are: the program chooses. */
static void set_choices(Sema *S, const Beans *bs, Wire *w, const BeanDef *const *found, size_t n, const FileScope *file,
                        Span span, const char *what) {
    BeanDef *all = arena_alloc(S->arena, n * sizeof *all);
    size_t count = 0;
    for (size_t i = 0; i < n; i++) {
        bool same = false;
        for (size_t k = 0; k < count; k++) {
            same = same || (strcmp(all[k].name, found[i]->name) == 0 && type_eq(all[k].type, found[i]->type));
        }
        if (!same) all[count++] = *found[i];
    }
    bool differs = w->bean != NULL || (w->choices && w->choice_count != count);
    for (size_t i = 0; w->choices && !differs && i < count; i++) {
        differs = strcmp(w->choices[i].name, all[i].name) != 0 || !type_eq(w->choices[i].type, all[i].type);
    }
    if (differs) {
        error_in(S, file, span, "%s gets other beans in application '%s' than in another; the applications must agree",
                 what, bs->app->qualified);
        return;
    }
    w->choices = all;
    w->choice_count = count;
}

/* Resolves one injection point of type t, as Spring does: by @Qualifier name;
 * else the only bean of that type; else the @Primary one; else the one named
 * like the field or parameter. `what` says where it is, as Spring's messages do. */
static void resolve_wire(Sema *S, const Beans *bs, Wire *w, Type t, StrView name, const FileScope *file, Span span,
                         const char *what) {
    if (w->value_ann || t.kind != TY_OBJECT) return;
    if (!w->qualifier && t.cls == find_class(S, "coil.security.HttpSecurity")) {
        w->builtin = "::coil::security::HttpSecurity()"; /* a new one for each @Bean method */
        return;
    }
    if (!w->qualifier && t.cls->needs_data && strcmp(t.cls->display, "JdbcTemplate") == 0) {
        w->builtin = "::coil::boot::jdbc_template(coil_inject.state())";
        return;
    }
    if (!w->qualifier && t.cls == find_class(S, "coil.security.AuthenticationConfiguration")) {
        w->builtin = "::coil::security::AuthenticationConfiguration(coil_inject.state())";
        return;
    }
    if (!w->qualifier && t.cls->needs_json && strcmp(t.cls->display, "ObjectMapper") == 0) {
        /* Spring Boot's ObjectMapper, unless the application defines one. */
        bool defined = false;
        for (size_t i = 0; i < bs->count && !defined; i++) defined = is_subtype(bs->defs[i].type, t);
        if (!defined) {
            w->builtin = "::coil::json::ObjectMapper()";
            return;
        }
    }
    if (!w->qualifier && (t.cls->needs_tasks || t.cls->needs_client)) {
        /* Spring Boot's TaskScheduler and RestClient.Builder. */
        const char *builtin = strcmp(t.cls->display, "RestTestClient") == 0
                                  ? "::coil::test::RestTestClient(coil_inject.state())"
                              : strcmp(t.cls->display, "TaskScheduler") == 0
                                  ? "::coil::boot::detail::task_scheduler(coil_inject.state())"
                              : strcmp(t.cls->display, "RestClient.Builder") == 0 ? "::coil::web::RestClientBuilder()"
                                                                                 : NULL;
        bool defined = false;
        for (size_t i = 0; i < bs->count && !defined; i++) defined = is_subtype(bs->defs[i].type, t);
        if (builtin && !defined) {
            w->builtin = builtin;
            return;
        }
    }
    const char *tn = type_name(t);
    const BeanDef *chosen = NULL;
    if (w->qualifier) {
        Vec(const BeanDef *) same = {0};
        bool profiles = false;
        for (size_t i = 0; i < bs->count; i++) {
            if (strcmp(bs->defs[i].name, w->qualifier) != 0) continue;
            if (!chosen || !is_subtype(chosen->type, t)) chosen = &bs->defs[i];
            if (!is_subtype(bs->defs[i].type, t)) continue;
            vec_push(&same, &bs->defs[i]);
            profiles = profiles || bs->defs[i].profile;
        }
        if (profiles) set_choices(S, bs, w, same.items, same.len, file, span, what);
        vec_free(&same);
        if (profiles) return;
        if (!chosen) {
            error_in(S, file, span, "%s required a bean of type '%s' named '%s' that could not be found in "
                     "application '%s'", what, tn, w->qualifier, bs->app->qualified);
            return;
        }
        if (!is_subtype(chosen->type, t)) {
            error_in(S, file, span, "%s: bean '%s' is of type '%s', not '%s'", what, chosen->name,
                     type_name(chosen->type), tn);
            return;
        }
    } else {
        Vec(const BeanDef *) found = {0};
        bool profiles = false;
        for (size_t i = 0; i < bs->count; i++) {
            if (!is_subtype(bs->defs[i].type, t)) continue;
            vec_push(&found, &bs->defs[i]);
            profiles = profiles || bs->defs[i].profile;
        }
        if (profiles) {
            set_choices(S, bs, w, found.items, found.len, file, span, what);
            vec_free(&found);
            return;
        }
        if (found.len == 1) chosen = found.items[0];
        for (size_t i = 0; found.len > 1 && i < found.len; i++) {
            if (!found.items[i]->primary) continue;
            if (chosen) {
                error_in(S, file, span, "%s: more than one @Primary bean of type '%s' ('%s' and '%s')", what, tn,
                         chosen->name, found.items[i]->name);
                vec_free(&found);
                return;
            }
            chosen = found.items[i];
        }
        for (size_t i = 0; found.len > 1 && !chosen && i < found.len; i++) {
            if (sv_eq_cstr(name, found.items[i]->name)) chosen = found.items[i];
        }
        if (!found.len) {
            error_in(S, file, span, "%s required a bean of type '%s' that could not be found: application '%s' scans "
                     "package '%s' and its subpackages", what, tn, bs->app->qualified, bs->app->package);
        } else if (!chosen) {
            StrBuf names = {0};
            for (size_t i = 0; i < found.len; i++) sb_printf(&names, "%s'%s'", i ? ", " : "", found.items[i]->name);
            error_in(S, file, span, "%s required a single bean of type '%s', but %zu were found: %s; mark one with "
                     "@Primary, or choose one with @Qualifier(\"name\")", what, tn, found.len, names.data);
            sb_free(&names);
        }
        vec_free(&found);
        if (!chosen) return;
    }
    if (w->choices || (w->bean && (strcmp(w->bean, chosen->name) != 0 || !type_eq(w->type, chosen->type)))) {
        error_in(S, file, span, "%s gets bean '%s' in application '%s', but '%s' in another; the applications must "
                 "agree (choose one with @Qualifier(\"name\"))", what, chosen->name, bs->app->qualified,
                 w->choices ? w->choices[0].name : w->bean);
        return;
    }
    w->bean = chosen->name;
    w->type = chosen->type;
}

static const char *param_what(Sema *S, const MethodSym *m, size_t k) {
    StrBuf b = {0};
    if (m->bean_ann) {
        sb_printf(&b, "Parameter %zu of method '" SV_FMT "' in '%s'", k, SV_ARG(m->name), m->owner->qualified);
    } else {
        sb_printf(&b, "Parameter %zu of constructor in '%s'", k, m->owner->qualified);
    }
    const char *out = arena_strndup(S->arena, b.data, b.len);
    sb_free(&b);
    return out;
}

static void resolve_params(Sema *S, const Beans *bs, MethodSym *m) {
    for (size_t k = 0; m->wires && k < m->param_count; k++) {
        resolve_wire(S, bs, &m->wires[k], m->params[k], m->decl->params[k].name, m->owner->file,
                     m->decl->params[k].span, param_what(S, m, k));
    }
}

/* What a bean needs first: the beans of its injection points, and a @Bean
 * method's object. */
typedef struct {
    const char *bean;
    const FileScope *file;
    Span span;
} WireEdge;
typedef Vec(WireEdge) WireEdges;
typedef Vec(BeanDef *) BeanPath;

static void bean_edges(const BeanDef *d, WireEdges *out) {
    out->len = 0;
    const MethodSym *m = d->factory ? d->factory : d->cls->boot_ctor;
    for (size_t k = 0; m && m->wires && k < m->param_count; k++) {
        if (m->wires[k].bean) vec_push(out, ((WireEdge){m->wires[k].bean, m->owner->file, m->decl->params[k].span}));
    }
    if (d->factory && !is_static_method(d->factory) && d->cls->bean_name) {
        vec_push(out, ((WireEdge){d->cls->bean_name, d->cls->file, d->factory->decl->name_span}));
    }
    for (size_t k = 0; !d->factory && k < d->cls->field_count; k++) {
        const FieldSym *f = d->cls->fields[k];
        if (f->autowired && f->wire.bean) vec_push(out, ((WireEdge){f->wire.bean, d->cls->file, f->decl->name_span}));
    }
}

static BeanDef *bean_named(const Beans *bs, const char *name) {
    for (size_t i = 0; i < bs->count; i++) {
        if (strcmp(bs->defs[i].name, name) == 0) return &bs->defs[i];
    }
    return NULL;
}

/* Cycles between beans (Spring Boot 2.6+ refuses them at startup). */
static void check_bean_cycle(Sema *S, const Beans *bs, BeanDef *d, BeanPath *path) {
    if (d->visit == 2) return;
    d->visit = 1;
    vec_push(path, d);
    WireEdges edges = {0};
    bean_edges(d, &edges);
    for (size_t i = 0; i < edges.len; i++) {
        BeanDef *to = bean_named(bs, edges.items[i].bean);
        if (!to) continue;
        if (to->visit == 1) {
            StrBuf chain = {0};
            size_t from = 0;
            while (path->items[from] != to) from++;
            for (size_t k = from; k < path->len; k++) sb_printf(&chain, "%s -> ", path->items[k]->name);
            sb_append(&chain, to->name);
            error_in(S, edges.items[i].file, edges.items[i].span,
                     "circular dependency between beans of application '%s': %s", bs->app->qualified, chain.data);
            sb_free(&chain);
            continue;
        }
        check_bean_cycle(S, bs, to, path);
    }
    vec_free(&edges);
    path->len--;
    d->visit = 2;
}

/* The application's bean definitions: its classes, then their @Bean methods.
 * Then each injection point gets its bean. */
static void define_beans(Sema *S, ClassSym *app, const ClassVec *classes) {
    Vec(BeanDef) defs = {0};
    for (size_t i = 0; i < classes->len; i++) {
        ClassSym *c = classes->items[i];
        if (!c->bean_name) continue;
        BeanDef d = {c->bean_name, c, NULL, ty_cls(TY_OBJECT, c), c->primary_ann != NULL, c->profile, 0};
        vec_push(&defs, d);
    }
    for (size_t i = 0; i < classes->len; i++) {
        ClassSym *c = classes->items[i];
        for (size_t k = 0; k < c->method_count; k++) {
            MethodSym *m = c->methods[k];
            if (m->owner != c || !m->bean_ann || !m->bean_name) continue;
            const BeanDef *same = NULL;
            for (size_t j = 0; j < defs.len && !same; j++) {
                /* With @Profile there may be one at a time: the program checks. */
                if (strcmp(defs.items[j].name, m->bean_name) == 0 && !defs.items[j].profile && !m->profile && !c->profile) {
                    same = &defs.items[j];
                }
            }
            if (same) {
                error_in(S, c->file, m->bean_ann->span,
                         "bean name '%s' of @Bean method '%s." SV_FMT "' is already the name of %s '%s' in application "
                         "'%s'; name it with @Bean(\"...\")",
                         m->bean_name, c->qualified, SV_ARG(m->name), same->factory ? "@Bean method" : "class",
                         same->factory ? same->factory->owner->qualified : same->cls->qualified, app->qualified);
                continue;
            }
            const char *profile = m->profile ? m->profile : c->profile;
            if (m->profile && c->profile) {
                StrBuf both = {0};
                sb_printf(&both, "(%s) & (%s)", c->profile, m->profile);
                profile = arena_strdup(S->arena, both.data);
                sb_free(&both);
            }
            BeanDef d = {m->bean_name, c, m, m->ret, m->primary_ann != NULL, profile, 0};
            vec_push(&defs, d);
        }
    }
    Beans bs = {defs.items, defs.len, app};
    for (size_t i = 0; i < defs.len; i++) {
        BeanDef *d = &defs.items[i];
        if (d->factory) {
            resolve_params(S, &bs, d->factory);
            continue;
        }
        if (d->cls->boot_ctor && d->cls->boot_ctor->decl) resolve_params(S, &bs, d->cls->boot_ctor);
        for (size_t k = 0; k < d->cls->field_count; k++) {
            FieldSym *f = d->cls->fields[k];
            if (!f->autowired) continue;
            StrBuf what = {0};
            sb_printf(&what, "Field '" SV_FMT "' in '%s'", SV_ARG(f->name), d->cls->qualified);
            resolve_wire(S, &bs, &f->wire, f->type, f->name, d->cls->file, f->decl->type->span, what.data);
            sb_free(&what);
        }
    }
    /* coil.security guards the application's requests when it configures it. */
    static const char *const security_types[] = {
        "coil.security.SecurityFilterChain", "coil.security.UserDetailsService", "coil.security.AuthenticationProvider",
        "coil.security.AuthenticationManager", "coil.security.oauth2.ClientRegistrationRepository",
    };
    for (size_t i = 0; i < classes->len; i++) app->web_security = app->web_security || classes->items[i]->enable_web_security_ann;
    for (size_t i = 0; i < defs.len && !app->web_security; i++) {
        for (size_t k = 0; k < sizeof security_types / sizeof security_types[0]; k++) {
            ClassSym *sc = find_class(S, security_types[k]);
            if (sc && defs.items[i].type.kind == TY_OBJECT && is_subtype(defs.items[i].type, ty_cls(TY_OBJECT, sc))) {
                app->web_security = true;
            }
        }
    }
    ClassSym *sockets = find_class(S, "coil.web.socket.WebSocketConfigurer");
    for (size_t i = 0; i < defs.len && S->uses_websocket; i++) {
        if (defs.items[i].type.kind == TY_OBJECT && is_subtype(defs.items[i].type, ty_cls(TY_OBJECT, sockets))) {
            app->websocket = true;
        }
    }
    BeanPath path = {0};
    for (size_t i = 0; i < defs.len; i++) check_bean_cycle(S, &bs, &defs.items[i], &path);
    vec_free(&path);
    app->bean_defs = arena_memdup(S->arena, defs.items, defs.len * sizeof *defs.items);
    app->bean_def_count = defs.len;
    vec_free(&defs);
}

/* One application's context: the application class, then the components it
 * scans. Checks injection targets, bean names and mappings. */
static void wire_application(Sema *S, ClassSym *app) {
    ClassVec beans = {0}, scanned = {0};
    vec_push(&beans, app);
    for (size_t i = 0; i < S->classes.len; i++) {
        ClassSym *c = S->classes.items[i];
        if ((c->is_component || c->is_repository) && !c->is_application && !c->boot_test_ann && in_package(c->package, app->package)) {
            vec_push(&scanned, c);
        }
    }
    if (scanned.len) qsort(scanned.items, scanned.len, sizeof *scanned.items, scan_cmp);
    for (size_t i = 0; i < scanned.len; i++) vec_push(&beans, scanned.items[i]);
    vec_free(&scanned);

    for (size_t i = 0; i < beans.len; i++) {
        ClassSym *b = beans.items[i];
        for (size_t j = 0; j < i; j++) {
            ClassSym *o = beans.items[j];
            if (!b->bean_name || !o->bean_name || strcmp(b->bean_name, o->bean_name) != 0 || b->profile || o->profile) {
                continue;
            }
            error_in(S, b->file, b->component_ann ? b->component_ann->span : b->decl->name_span,
                     "bean name '%s' for class '%s' conflicts with class '%s' in application '%s'; name one "
                     "with @%s(\"...\")",
                     b->bean_name, b->qualified, o->qualified, app->qualified,
                     b->component_ann ? qualname_str(S, &b->component_ann->name)
                     : b->is_repository ? "Repository" : "Component");
            break;
        }
        if (b->is_repository && b->entity_type.kind == TY_OBJECT && b->entity_type.cls->table &&
            !in_package(b->entity_type.cls->package, app->package)) {
            error_in(S, b->file, b->decl->name_span,
                     "repository '%s' is for entity '%s', which is not in package '%s' of application '%s', or below it",
                     b->qualified, b->entity_type.cls->qualified, app->package, app->qualified);
        }
    }
    define_beans(S, app, &beans);

    /* Ambiguous mappings: the same method and path shape within this application. */
    Vec(MethodSym *) routes = {0};
    for (size_t i = 0; i < beans.len; i++) {
        ClassSym *b = beans.items[i];
        for (size_t k = 0; b->is_controller && k < b->method_count; k++) {
            MethodSym *m = b->methods[k];
            if (!m->route_path) continue;
            for (size_t j = 0; j < routes.len; j++) {
                MethodSym *o = routes.items[j];
                bool same_method = (!m->http_method && !o->http_method) ||
                                   (m->http_method && o->http_method && strcmp(m->http_method, o->http_method) == 0);
                if (!same_method || !same_route_shape(m->route_path, o->route_path) || b->profile || o->owner->profile) {
                    continue;
                }
                error_in(S, b->file, m->route_ann->span,
                         "ambiguous mapping: '%s %s' of '%s." SV_FMT "' is already mapped by '%s." SV_FMT "'",
                         m->http_method ? m->http_method : "*", m->route_path, b->qualified, SV_ARG(m->name),
                         o->owner->qualified, SV_ARG(o->name));
                break;
            }
            vec_push(&routes, m);
        }
    }
    vec_free(&routes);

    app->beans = arena_memdup(S->arena, beans.items, beans.len * sizeof *beans.items);
    app->bean_count = beans.len;
    vec_free(&beans);
}

/* Streams, processes and the like are neither JSON nor something the server
 * can send. */
static bool is_stream_type(Type t) {
    if (t.kind != TY_OBJECT || t.cls->library != LIB_UTIL) return false;
    static const char *const names[] = {"coil.io.InputStream", "coil.io.OutputStream", "coil.io.BufferedReader",
                                        "coil.lang.Process", "coil.lang.ProcessBuilder",
                                        "coil.lang.ProcessBuilder.Redirect", "coil.util.concurrent.Semaphore",
                                        "coil.util.concurrent.Permit"};
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        if (!strcmp(t.cls->qualified, names[i])) return true;
    }
    return false;
}

static void check_handler_types(Sema *S, const ClassSym *c) {
    for (size_t k = 0; k < c->method_count; k++) {
        const MethodSym *m = c->methods[k];
        if (!m->route_path && !m->handles_ann) continue;
        Type ret = m->ret;
        if (ret.kind == TY_OBJECT && ret.nargs == 1 && !strcmp(ret.cls->qualified, "coil.http.ResponseEntity")) {
            ret = ret.args[0];
        }
        if (is_stream_type(ret)) {
            error_in(S, c->file, m->decl->name_span,
                     "a handler method cannot return '%s'; return a Resource (such as a FileSystemResource) or a "
                     "StreamingResponseBody", type_name(ret));
        }
    }
}

static bool implements_library(Sema *S, const ClassSym *c, const char *qualified) {
    for (size_t i = 0; i < S->libs.len; i++) {
        ClassSym *l = S->libs.items[i];
        if (strcmp(l->qualified, qualified) == 0) return is_subtype(self_type((ClassSym *)c), ty_cls(TY_OBJECT, l));
    }
    return false;
}

/* A WebSocket handler or interceptor: sessions on several threads share it. */
static bool is_socket_shared(Sema *S, const ClassSym *c) {
    return S->uses_websocket && !c->is_interface && !c->tparam_count &&
           (implements_library(S, c, "coil.web.socket.WebSocketHandler") ||
            implements_library(S, c, "coil.web.socket.HandshakeInterceptor"));
}

/* Finds the classes whose methods lock: those with `synchronized` methods, and
 * components with fields that change, as threads share them. Their fields can
 * be a superclass's, so that locks, too. */
static void find_monitors(Sema *S) {
    for (size_t i = 0; i < S->classes.len; i++) {
        ClassSym *c = S->classes.items[i];
        for (size_t k = 0; k < c->method_count; k++) {
            const MethodSym *m = c->methods[k];
            if (!(m->modifiers & MOD_SYNCHRONIZED)) continue;
            if (is_static_method(m)) c->has_class_monitor = true;
            else c->has_monitor = true;
        }
        if (!(is_bean_class(c) || is_socket_shared(S, c)) || c->is_repository || c->boot_test_ann) continue;
        bool changes = false;
        for (const ClassSym *s = c; s; s = s->superclass ? s->superclass->cls : NULL) {
            for (size_t k = 0; k < s->field_count; k++) {
                const FieldSym *f = s->fields[k];
                changes = changes || (f->changes && !is_static_field(f) && !f->autowired && !f->shared);
            }
            for (size_t k = 0; k < s->method_count; k++) changes = changes || s->methods[k]->kind == MK_SETTER;
        }
        for (ClassSym *s = c; changes && s; s = s->superclass ? s->superclass->cls : NULL) {
            s->guarded = s->has_monitor = true;
        }
    }
}

static MethodSym *find_no_arg_ctor(ClassSym *c);

/* The strings of an annotation's list: @ActiveProfiles({"a", "b"}). */
static const char **fold_strings(Sema *S, const Annotation *a, const AnnotationArg *arg, size_t *count) {
    size_t n = arg->is_list ? arg->list_count : 1;
    const char **out = zalloc(S, (n + 1) * sizeof *out);
    *count = 0;
    for (size_t i = 0; i < n; i++) {
        const AnnotationArg *one = arg->is_list ? &arg->list[i] : arg;
        if (one->nested || one->is_list) {
            error(S, one->span, "@%s takes Strings here", qualname_str(S, &a->name));
            continue;
        }
        const char *s = fold_string(S, a, one->value);
        if (s) out[(*count)++] = s;
    }
    return out;
}

static void fold_test_info(Sema *S, TestInfo *t) {
    const Annotation *anns[] = {t->name_ann, t->disabled_ann};
    for (int i = 0; i < 2; i++) {
        if (!anns[i]) continue;
        ArgSpec spec[] = {{"value", NULL, NULL}};
        const char *s = NULL;
        if (!annotation_args(S, anns[i], spec, 1)) continue;
        if (spec[0].value) s = fold_string(S, anns[i], spec[0].value);
        if (i) t->disabled = s ? s : "";
        else if (s && s[0]) t->name = s;
        else if (!spec[0].value || s) error(S, anns[i]->span, "@DisplayName needs a name");
    }
}

/* @CoilBootTest: its application, and the settings to start it with. */
static void fold_boot_test(Sema *S, ClassSym *c) {
    const Annotation *a = c->boot_test_ann;
    const char **props = NULL, **profiles = NULL;
    size_t prop_count = 0, profile_count = 0;
    for (size_t i = 0; i < a->arg_count; i++) {
        const AnnotationArg *arg = &a->args[i];
        bool classes = sv_eq_cstr(arg->name, "classes");
        if (!arg->name.len || sv_eq_cstr(arg->name, "value") || sv_eq_cstr(arg->name, "properties")) {
            props = fold_strings(S, a, arg, &prop_count);
        } else if (sv_eq_cstr(arg->name, "args")) {
            c->test_args = fold_strings(S, a, arg, &c->test_arg_count);
        } else if (classes) {
            Type t = arg->is_list || arg->nested ? ty(TY_VOID) : check_value(S, arg->value);
            if (t.kind == TY_ERROR) return;
            if (t.kind != TY_OBJECT || t.cls != S->class_cls || arg->value->kind != EXPR_CLASS_LIT ||
                t.args[0].kind != TY_OBJECT || !t.args[0].cls->is_application) {
                error(S, arg->span, "@CoilBootTest(classes) takes the application's class, such as Main.class");
                return;
            }
            c->test_app = t.args[0].cls;
        } else {
            error(S, arg->span, "@CoilBootTest has no argument '" SV_FMT "' (it takes value/properties, args or classes)",
                  SV_ARG(arg->name));
        }
    }
    if (c->active_profiles_ann) {
        const Annotation *p = c->active_profiles_ann;
        if (p->arg_count != 1 || (p->args[0].name.len && !sv_eq_cstr(p->args[0].name, "value"))) {
            error(S, p->span, "@ActiveProfiles takes profiles: @ActiveProfiles(\"test\")");
        } else {
            profiles = fold_strings(S, p, &p->args[0], &profile_count);
        }
    }
    c->test_settings = zalloc(S, (prop_count + 1) * 2 * sizeof *c->test_settings);
    for (size_t i = 0; i < prop_count; i++) {
        const char *eq = strchr(props[i], '=');
        if (!eq || eq == props[i]) {
            error(S, a->span, "@CoilBootTest's properties are \"key=value\", not \"%s\"", props[i]);
            continue;
        }
        c->test_settings[2 * c->test_setting_count] = arena_strndup(S->arena, props[i], (size_t)(eq - props[i]));
        c->test_settings[2 * c->test_setting_count++ + 1] = arena_strdup(S->arena, eq + 1);
    }
    if (profile_count) {
        StrBuf all = {0};
        for (size_t i = 0; i < profile_count; i++) sb_printf(&all, "%s%s", i ? "," : "", profiles[i]);
        c->test_settings[2 * c->test_setting_count] = "coil.profiles.active";
        c->test_settings[2 * c->test_setting_count++ + 1] = arena_strdup(S->arena, all.data);
        sb_free(&all);
    }
    /* The application of the package, or of the nearest one around it. */
    size_t best = 0;
    for (size_t i = 0; i < S->classes.len && !c->test_app; i++) {
        ClassSym *app = S->classes.items[i];
        size_t n = strlen(app->package) + 1;
        if (app->is_application && in_package(c->package, app->package) && n > best) best = n;
    }
    for (size_t i = 0; i < S->classes.len && best && !c->test_app; i++) {
        ClassSym *app = S->classes.items[i];
        if (!app->is_application || strlen(app->package) + 1 != best || !in_package(c->package, app->package)) continue;
        c->test_app = app;
    }
    if (!c->test_app) {
        error(S, a->span, "@CoilBootTest finds no @Application class in package '%s' or those around it; name it with "
              "@CoilBootTest(classes = Main.class)", c->package);
    }
}

/* A test class: what its methods are, and its dependencies. */
static void fold_test_class(Sema *S, ClassSym *c) {
    S->file = c->file;
    S->cls = c;
    S->method = NULL;
    S->field = NULL;
    S->is_static = true;
    S->locals.len = 0;
    fold_test_info(S, &c->test);
    for (size_t i = 0; i < c->method_count; i++) {
        if (c->methods[i]->owner == c) fold_test_info(S, &c->methods[i]->test);
    }
    if (c->boot_test_ann) fold_boot_test(S, c);
    if (c->is_abstract) return; /* its methods are for its subclasses */

    ClassVec chain = {0};
    for (ClassSym *s = c; s && s->library == LIB_NONE; s = s->superclass ? s->superclass->cls : NULL) vec_push(&chain, s);
    MethodVec all = {0};
    bool tests = false;
    for (size_t k = chain.len; k-- > 0;) {
        for (size_t i = 0; i < chain.items[k]->method_count; i++) {
            MethodSym *m = chain.items[k]->methods[i];
            if (m->owner != chain.items[k] || !m->test_role) continue;
            bool overridden = false;
            for (size_t j = k; j-- > 0 && !overridden;) {
                for (size_t n = 0; n < chain.items[j]->method_count && !overridden; n++) {
                    const MethodSym *o = chain.items[j]->methods[n];
                    overridden = o->owner == chain.items[j] && sv_eq(o->name, m->name) && !o->param_count;
                }
            }
            if (overridden) continue;
            vec_push(&all, m);
            tests = tests || m->test_role == TEST_CASE;
        }
    }
    vec_free(&chain);
    if (tests) {
        c->test_methods = arena_memdup(S->arena, all.items, all.len * sizeof *all.items);
        c->test_method_count = all.len;
        if (!c->boot_test_ann && !find_no_arg_ctor(c)) {
            error(S, c->decl->name_span, "test class '%s' needs a constructor without parameters", c->qualified);
        }
    } else if (c->boot_test_ann || c->test.name_ann) {
        warning_in(S, c->file, c->decl->name_span, "test class '%s' has no @Test methods", c->qualified);
    }
    vec_free(&all);
    if (!c->test_app) return;
    Beans bs = {c->test_app->bean_defs, c->test_app->bean_def_count, c->test_app};
    if (c->boot_ctor && c->boot_ctor->decl) resolve_params(S, &bs, c->boot_ctor);
    for (size_t k = 0; k < c->field_count; k++) {
        FieldSym *f = c->fields[k];
        if (!f->autowired) continue;
        StrBuf what = {0};
        sb_printf(&what, "Field '" SV_FMT "' in '%s'", SV_ARG(f->name), c->qualified);
        resolve_wire(S, &bs, &f->wire, f->type, f->name, c->file, f->decl->type->span, what.data);
        sb_free(&what);
        if (!f->mock_ann) continue;
        if (f->wire.builtin) {
            error(S, f->mock_ann->span, "@MockBean cannot replace what the library provides ('%s')", type_name(f->type));
            continue;
        }
        if (f->wire.bean) mark_mocked(S, f->wire.type, c->file, f->decl->type->span);
        for (size_t i = 0; i < f->wire.choice_count; i++) mark_mocked(S, f->wire.choices[i].type, c->file, f->decl->type->span);
    }
}

static void check_wiring(Sema *S) {
    for (size_t i = 0; i < S->classes.len; i++) {
        if (!S->classes.items[i]->is_application) continue;
        wire_application(S, S->classes.items[i]);
        scan_entities(S, S->classes.items[i]);
    }
    for (size_t i = 0; i < S->classes.len; i++) {
        ClassSym *c = S->classes.items[i];
        if (!c->table) continue;
        bool found = false;
        for (size_t k = 0; k < S->classes.len && !found; k++) {
            const ClassSym *app = S->classes.items[k];
            found = app->is_application && in_package(c->package, app->package);
        }
        if (!found) {
            warning_in(S, c->file, c->decl->name_span,
                       "entity '%s' gets no table: it isn't in the package of an @Application class, or below it",
                       c->qualified);
        }
    }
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

/* The methods of coil.json that fail as Jackson's do. */
static void throws_json(Sema *S) {
    static const char *const names[] = {"writeValueAsString", "readValue", "readTree", "treeToValue"};
    for (size_t i = 0; i < S->libs.len; i++) {
        ClassSym *c = S->libs.items[i];
        for (size_t k = 0; c->needs_json && k < c->method_count; k++) {
            MethodSym *m = c->methods[k];
            bool fails = false;
            for (size_t n = 0; n < sizeof names / sizeof *names; n++) fails = fails || sv_eq_cstr(m->name, names[n]);
            if (!fails) continue;
            m->throws = ZNEW(S, Type);
            m->throws[0] = ty_cls(TY_OBJECT, S->json_exc_cls);
            m->throws_count = 1;
        }
    }
}

/* CompletableFuture.get() fails as Java's does. */
static void throws_future(Sema *S) {
    for (size_t i = 0; i < S->libs.len; i++) {
        ClassSym *c = S->libs.items[i];
        for (size_t k = 0; c->needs_concurrent && k < c->method_count; k++) {
            MethodSym *m = c->methods[k];
            if (!sv_eq_cstr(m->name, "get")) continue;
            ClassSym *thrown[] = {S->interrupted_exc_cls, S->execution_exc_cls, S->timeout_exc_cls};
            m->throws_count = m->param_count ? 3 : 2;
            m->throws = arena_alloc(S->arena, m->throws_count * sizeof *m->throws);
            for (size_t t = 0; t < m->throws_count; t++) m->throws[t] = ty_cls(TY_OBJECT, thrown[t]);
        }
    }
}

static void fill_world(Sema *S, SemaWorld *w) {
    w->arena = S->arena;
    w->classes = arena_memdup(S->arena, S->classes.items, S->classes.len * sizeof *S->classes.items);
    w->class_count = S->classes.len;
    w->libs = arena_memdup(S->arena, S->libs.items, S->libs.len * sizeof *S->libs.items);
    w->lib_count = S->libs.len;
    w->file_count = S->files.len;
    w->files = arena_alloc(S->arena, (S->files.len + 1) * sizeof *w->files);
    for (size_t i = 0; i < S->files.len; i++) {
        const FileScope *f = S->files.items[i];
        SemaFile *out = &w->files[i];
        out->unit = f->unit;
        out->package = f->package;
        out->prelude = f->prelude;
        out->import_count = f->import_count;
        out->imports = arena_alloc(S->arena, (f->import_count + 1) * sizeof *out->imports);
        for (size_t k = 0; k < f->import_count; k++) out->imports[k] = f->imports[k].cls;
    }
    memcpy(w->builtins, S->builtin_cls, sizeof w->builtins);
    w->object_cls = object_class;
    w->array_cls = array_class;
    w->comparable_cls = comparable_class;
}

void sema_use(const SemaWorld *w) {
    type_arena = w->arena;
    object_class = w->object_cls;
    array_class = w->array_cls;
    comparable_class = w->comparable_cls;
}

Type sema_type_in(Type t, const ClassSym *owner, Type recv, const MethodSym *m, const Type *margs) {
    const Type *cargs = owner && recv.kind != TY_ERROR ? owner_args(recv, owner) : NULL;
    return subst_in(t, owner, cargs, m, margs);
}

bool sema_assignable(Type from, Type to) { return assignable(from, to, NULL); }

bool sema_accessible(ClassSym *from, ClassSym *owner, unsigned mods) {
    if (owner == from || owner->library != LIB_NONE || (mods & MOD_PUBLIC)) return true;
    if (!from) return false;
    if (top_class(owner) == top_class(from)) return true;
    if (mods & MOD_PRIVATE) return false;
    Type up;
    if ((mods & MOD_PROTECTED) && as_super(self_type(from), owner, &up)) return true;
    return strcmp(owner->package, from->package) == 0;
}

static void free_sema(Sema *S) {
    for (size_t i = 0; i < S->classes.len; i++) {
        ClassSym *c = S->classes.items[i];
        for (size_t k = 0; k < c->field_count; k++) {
            free(c->fields[k]->deps);
            c->fields[k]->deps = NULL;
            c->fields[k]->dep_count = c->fields[k]->dep_cap = 0;
        }
    }
    vec_free(&S->classes);
    vec_free(&S->files);
    vec_free(&S->libs);
    vec_free(&S->locals);
    vec_free(&S->labels);
    vec_free(&S->slots);
    vec_free(&S->thrown);
    vec_free(&S->security_warned);
    vec_free(&S->entity_kin);
}

bool sema_check(const SemaInput *files, size_t count, Arena *arena, Diag *diag, Program *out) {
    return sema_check_ide(files, count, arena, diag, out, NULL);
}

bool sema_check_ide(const SemaInput *files, size_t count, Arena *arena, Diag *diag, Program *out, SemaWorld *world) {
    size_t errors_before = diag->errors;
    Sema S = {0};
    S.world = world;
    S.arena = arena;
    S.diag = diag;
    type_arena = arena;
    S.logger_cls = make_logger_class(&S);
    vec_push(&S.libs, S.logger_cls);
    vec_push(&S.libs, make_library_class(&S, "Getter", "coil.Getter", LIB_GETTER));
    vec_push(&S.libs, make_library_class(&S, "Setter", "coil.Setter", LIB_SETTER));
    vec_push(&S.libs, make_library_class(&S, "AccessLevel", "coil.AccessLevel", LIB_ACCESS_LEVEL));
    vec_push(&S.libs, make_library_class(&S, "GenerationType", "coil.data.GenerationType", LIB_GENERATION_TYPE));
    vec_push(&S.libs, make_library_class(&S, "CascadeType", "coil.data.CascadeType", LIB_GENERATION_TYPE));
    vec_push(&S.libs, make_library_class(&S, "InheritanceType", "coil.data.InheritanceType", LIB_GENERATION_TYPE));
    vec_push(&S.libs, make_library_class(&S, "SqlTypes", "coil.data.SqlTypes", LIB_GENERATION_TYPE));
    vec_push(&S.libs, make_library_class(&S, "Direction", "coil.data.Direction", LIB_GENERATION_TYPE));
    vec_push(&S.libs, make_library_class(&S, "FetchType", "coil.data.FetchType", LIB_GENERATION_TYPE));
    S.override_cls = make_library_class(&S, "Override", "coil.lang.Override", LIB_OVERRIDE);
    vec_push(&S.libs, S.override_cls);
    make_lib_classes(&S, function_defs, sizeof function_defs / sizeof function_defs[0], LIB_UTIL);
    make_lib_classes(&S, util_defs, sizeof util_defs / sizeof util_defs[0], LIB_UTIL);
    make_lib_classes(&S, lang_defs, sizeof lang_defs / sizeof lang_defs[0], LIB_UTIL);
    {
        /* T[]'s length: a final field, as in Java. */
        FieldSym *len = ZNEW(&S, FieldSym);
        len->name = sv_from_cstr("length");
        len->type = ty(TY_INT);
        len->modifiers = MOD_PUBLIC | MOD_FINAL;
        len->owner = array_class;
        array_class->fields = arena_memdup(S.arena, &len, sizeof len);
        array_class->field_count = 1;
    }
    make_lib_classes(&S, boot_defs, sizeof boot_defs / sizeof boot_defs[0], LIB_UTIL);
    make_lib_classes(&S, web_defs, sizeof web_defs / sizeof web_defs[0], LIB_UTIL);
    make_lib_classes(&S, validation_defs, sizeof validation_defs / sizeof validation_defs[0], LIB_UTIL);
    make_lib_classes(&S, data_defs, sizeof data_defs / sizeof data_defs[0], LIB_UTIL);
    make_lib_classes(&S, security_defs, sizeof security_defs / sizeof security_defs[0], LIB_UTIL);
    make_lib_classes(&S, key_defs, sizeof key_defs / sizeof key_defs[0], LIB_UTIL);
    make_lib_classes(&S, oauth2_defs, sizeof oauth2_defs / sizeof oauth2_defs[0], LIB_UTIL);
    make_lib_classes(&S, jwt_defs, sizeof jwt_defs / sizeof jwt_defs[0], LIB_UTIL);
    make_lib_classes(&S, security_auth_defs, sizeof security_auth_defs / sizeof security_auth_defs[0], LIB_UTIL);
    make_lib_classes(&S, oauth2_client_defs, sizeof oauth2_client_defs / sizeof oauth2_client_defs[0], LIB_UTIL);
    make_lib_classes(&S, jwt_auth_defs, sizeof jwt_auth_defs / sizeof jwt_auth_defs[0], LIB_UTIL);
    for (size_t i = 0; i < sizeof annotation_defs / sizeof annotation_defs[0]; i++) {
        const char *q = annotation_defs[i].qualified;
        vec_push(&S.libs, make_library_class(&S, strrchr(q, '.') + 1, q, annotation_defs[i].kind));
    }
    make_lib_classes(&S, builtin_defs, sizeof builtin_defs / sizeof builtin_defs[0], LIB_BUILTIN);

    for (size_t i = 0; i < count; i++) {
        FileScope *f = ZNEW(&S, FileScope);
        f->unit = files[i].unit;
        f->rel_path = files[i].rel_path;
        f->is_test = files[i].is_test;
        vec_push(&S.files, f);
        declare_file(&S, f);
    }

    FileScope *pf = ZNEW(&S, FileScope);
    pf->unit = prelude_unit(arena, diag);
    pf->rel_path = PRELUDE_PATH;
    pf->prelude = true;
    vec_push(&S.files, pf);
    declare_file(&S, pf);
    S.throwable_cls = find_class(&S, "coil.lang.Throwable");
    /* Their signatures have exception classes, so they come after the prelude. */
    S.authentication_exc_cls = find_class(&S, "coil.lang.AuthenticationException");
    S.access_denied_exc_cls = find_class(&S, "coil.lang.AccessDeniedException");
    S.json_exc_cls = find_class(&S, "coil.lang.JsonProcessingException");
    make_lib_classes(&S, json_defs, sizeof json_defs / sizeof json_defs[0], LIB_UTIL);
    throws_json(&S);
    make_lib_classes(&S, io_defs, sizeof io_defs / sizeof io_defs[0], LIB_UTIL);
    S.io_exc_cls = find_class(&S, "coil.lang.IOException");
    S.limit_exc_cls = find_class(&S, "coil.lang.SessionLimitExceededException");
    S.execution_exc_cls = find_class(&S, "coil.lang.ExecutionException");
    S.completion_exc_cls = find_class(&S, "coil.lang.CompletionException");
    S.rejected_exc_cls = find_class(&S, "coil.lang.TaskRejectedException");
    S.interrupted_exc_cls = find_class(&S, "coil.lang.InterruptedException");
    S.timeout_exc_cls = find_class(&S, "coil.lang.TimeoutException");
    make_lib_classes(&S, concurrent_defs, sizeof concurrent_defs / sizeof concurrent_defs[0], LIB_UTIL);
    make_lib_classes(&S, task_defs, sizeof task_defs / sizeof task_defs[0], LIB_UTIL);
    make_lib_classes(&S, client_defs, sizeof client_defs / sizeof client_defs[0], LIB_UTIL);
    make_lib_classes(&S, relay_defs, sizeof relay_defs / sizeof relay_defs[0], LIB_UTIL);
    make_lib_classes(&S, test_defs, sizeof test_defs / sizeof test_defs[0], LIB_UTIL);
    make_lib_classes(&S, test_client_defs, sizeof test_client_defs / sizeof test_client_defs[0], LIB_UTIL);
    make_lib_classes(&S, socket_defs, sizeof socket_defs / sizeof socket_defs[0], LIB_UTIL);
    throws_future(&S);
    make_lib_classes(&S, concurrency_defs, sizeof concurrency_defs / sizeof concurrency_defs[0], LIB_UTIL);
    make_lib_classes(&S, handler_defs, sizeof handler_defs / sizeof handler_defs[0], LIB_UTIL);
    make_lib_classes(&S, security_config_defs, sizeof security_config_defs / sizeof security_config_defs[0], LIB_UTIL);
    S.exception_cls = find_class(&S, "coil.lang.Exception");
    if (S.autocloseable_cls && S.exception_cls) {
        /* AutoCloseable: void close() throws Exception */
        MethodSym *close = S.autocloseable_cls->methods[0];
        close->throws = ZNEW(&S, Type);
        close->throws[0] = ty_cls(TY_OBJECT, S.exception_cls);
        close->throws_count = 1;
    }
    S.runtime_exc_cls = find_class(&S, "coil.lang.RuntimeException");
    S.error_cls = find_class(&S, "coil.lang.Error");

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
    for (size_t i = 0; i < S.classes.len; i++) resolve_class_bounds(&S, S.classes.items[i]);
    for (size_t i = 0; i < S.classes.len; i++) resolve_headers(&S, S.classes.items[i]);
    for (size_t i = 0; i < S.classes.len; i++) find_cycle(&S, S.classes.items[i]);
    for (size_t i = 0; i < S.classes.len; i++) check_throwable(&S, S.classes.items[i]);
    for (size_t i = 0; i < S.classes.len; i++) {
        ClassSym *c = S.classes.items[i];
        c->in_hierarchy = c->is_abstract || c->has_subclasses || c->super_count > 0; /* interfaces are abstract */
        c->is_poly = c->is_interface || c->is_abstract || c->has_subclasses || c->is_throwable;
        Type up;
        if (c->is_interface && !c->tparam_count && as_super(self_type(c), S.crud_cls, &up)) {
            c->is_repository = true;
            c->is_jpa = as_super(self_type(c), S.jpa_cls, &up);
            c->entity_type = up.args[0];
            c->id_type = up.args[1];
        }
    }
    for (size_t i = 0; i < S.classes.len; i++) declare_members(&S, S.classes.items[i]);
    for (size_t i = 0; i < S.classes.len; i++) link_class(&S, S.classes.items[i]);
    prepare_injection(&S);
    ClassVec def_order = {0};
    for (size_t i = 0; i < S.classes.len; i++) order_containment(&S, S.classes.items[i], &def_order);
    {
        /* Anonymous classes last: they hold copies of locals of any type. */
        ClassVec anon = {0};
        size_t n = 0;
        for (size_t i = 0; i < def_order.len; i++) {
            if (def_order.items[i]->is_anon) vec_push(&anon, def_order.items[i]);
            else def_order.items[n++] = def_order.items[i];
        }
        def_order.len = n;
        for (size_t i = 0; i < anon.len; i++) vec_push(&def_order, anon.items[i]);
        vec_free(&anon);
    }
    check_entry(&S);
    for (size_t i = 0; i < S.classes.len; i++) {
        if (world && world->only && S.classes.items[i]->src != world->only) continue;
        check_bodies(&S, S.classes.items[i]);
    }
    if (world && world->probe) { /* completion: what follows says nothing about it */
        fill_world(&S, world);
        vec_free(&def_order);
        free_sema(&S);
        return diag->errors == errors_before;
    }
    if (world) fill_world(&S, world);
    fold_method_security_flags(&S);
    for (size_t i = 0; i < S.classes.len; i++) fold_annotations(&S, S.classes.items[i]);
    for (size_t i = 0; i < S.classes.len; i++) link_entity(&S, S.classes.items[i]);
    for (size_t i = 0; i < S.classes.len; i++) check_family(&S, S.classes.items[i]);
    for (size_t i = 0; i < S.classes.len; i++) {
        ClassSym *c = S.classes.items[i];
        if (c->table || (c->entity_anns[EA_MAPPED_SUPERCLASS] && !c->entity_ann)) fold_relations(&S, c);
    }
    for (size_t i = 0; i < S.classes.len; i++) {
        if (S.classes.items[i]->table) gather_columns(&S, S.classes.items[i]);
    }
    for (size_t i = 0; i < S.classes.len; i++) check_family_columns(&S, S.classes.items[i]);
    for (size_t i = 0; i < S.classes.len; i++) fold_table_indexes(&S, S.classes.items[i]);
    for (size_t i = 0; i < S.classes.len; i++) {
        if (S.classes.items[i]->is_repository) fold_repository(&S, S.classes.items[i]);
    }
    for (size_t i = 0; i < S.classes.len; i++) check_json_names(&S, S.classes.items[i]);
    for (size_t i = 0; i < S.classes.len; i++) check_handler_types(&S, S.classes.items[i]);
    check_wiring(&S);
    find_monitors(&S);
    ClassVec tests = {0};
    for (size_t i = 0; i < S.classes.len; i++) {
        ClassSym *c = S.classes.items[i];
        if (!c->is_test) continue;
        fold_test_class(&S, c);
        if (c->test_method_count) vec_push(&tests, c);
    }
    if (tests.len) qsort(tests.items, tests.len, sizeof *tests.items, scan_cmp);

    FieldVec statics = {0};
    for (size_t i = 0; i < S.classes.len; i++) {
        ClassSym *c = S.classes.items[i];
        for (size_t k = 0; k < c->field_count; k++) {
            if (is_static_field(c->fields[k])) order_static(&S, c->fields[k], &statics);
        }
    }
    memset(out, 0, sizeof *out);
    ClassVec exceptions = {0};
    for (size_t i = 0; i < S.classes.len; i++) {
        ClassSym *c = S.classes.items[i];
        if (!c->prelude) continue;
        vec_push(&exceptions, c);
        if (c->used) mark_used(&S, c); /* its superclasses: it may have been named before they were known */
    }
    if (S.prelude_used) {
        out->throwable = S.throwable_cls;
        mark_used(&S, S.runtime_exc_cls); /* what other runtime errors become */
        mark_used(&S, S.error_cls);
    }
    out->exceptions = arena_memdup(arena, exceptions.items, exceptions.len * sizeof *exceptions.items);
    out->exception_count = exceptions.len;
    vec_free(&exceptions);
    ClassVec *lists[] = {&S.classes, &def_order};
    for (size_t k = 0; k < 2; k++) {
        size_t n = 0;
        for (size_t i = 0; i < lists[k]->len; i++) {
            ClassSym *c = lists[k]->items[i];
            if (!c->prelude || c->used) lists[k]->items[n++] = c;
        }
        lists[k]->len = n;
    }
    for (size_t i = 0; i < S.classes.len; i++) {
        out->multi_super = out->multi_super || S.classes.items[i]->superclass_count > 1;
    }
    out->classes = arena_memdup(arena, S.classes.items, S.classes.len * sizeof *S.classes.items);
    out->class_count = S.classes.len;
    out->entry = S.entry;
    out->def_order = arena_memdup(arena, def_order.items, def_order.len * sizeof *def_order.items);
    out->entry_main = S.entry ? find_main(S.entry) : NULL;
    out->entry_ctor = S.entry ? find_no_arg_ctor(S.entry) : NULL;
    for (size_t i = 0; i < S.classes.len; i++) {
        out->uses_boot = out->uses_boot || S.classes.items[i]->is_application;
        out->uses_jdbc = S.uses_jdbc;
        out->uses_json = S.uses_json;
        out->uses_mapper = S.uses_mapper;
        out->uses_client = S.uses_client;
        out->uses_ipc = S.uses_ipc;
        out->uses_retry = S.uses_retry;
        out->uses_relay = S.uses_relay;
        out->uses_tasks = S.uses_tasks;
        out->uses_websocket = S.uses_websocket;
        out->uses_concurrent = S.uses_concurrent;
        out->uses_web = out->uses_web || S.classes.items[i]->is_controller || S.classes.items[i]->is_advice ||
                        S.classes.items[i]->websocket;
    }
    {
        ClassSym *configurer = find_class(&S, "coil.web.WebMvcConfigurer");
        for (size_t i = 0; configurer && i < S.classes.len; i++) {
            Type up;
            out->mvc_configurer = out->mvc_configurer || as_super(self_type(S.classes.items[i]), configurer, &up);
        }
    }
    out->uses_validation = S.uses_validation;
    out->uses_binding = S.uses_binding;
    out->uses_test_client = S.uses_test_client;
    out->tests = arena_memdup(arena, tests.items, tests.len * sizeof *tests.items);
    out->test_count = tests.len;
    vec_free(&tests);
    for (size_t i = 0; i < count; i++) out->has_tests = out->has_tests || files[i].is_test;
    for (size_t i = 0; i < out->test_count; i++) out->uses_boot_tests = out->uses_boot_tests || out->tests[i]->boot_test_ann;
    vec_free(&def_order);
    out->static_fields = arena_memdup(arena, statics.items, statics.len * sizeof *statics.items);
    out->static_field_count = statics.len;

    vec_free(&statics);
    free_sema(&S);
    return diag->errors == errors_before;
}

/* What an editor asks about code (ide.h).
 *
 * A request parses every file and runs sema over it (also over partial
 * trees), then looks the answer up in the annotated trees. Completion puts a
 * made-up name at the cursor and has sema note what is in scope where it
 * checks that name, repairing the statement around it if need be. */
#include "coil/ide.h"

#include <stdio.h>
#include <string.h>

#include "coil/lexer.h"
#include "coil/parser.h"
#include "coil/sema.h"
#include "coil/source.h"

/* The name put at the cursor. */
#define PLACEHOLDER "zzCoilIde"

#define NONE ((size_t)-1)

/* ---- Analysis ------------------------------------------------------------- */

typedef struct {
    SourceFile *src;
    TokenList tokens;
    CompilationUnit *unit;
    bool broken; /* syntax errors: sema's messages about it are dropped */
} IFile;

/* A project parsed and checked. */
typedef struct {
    Arena arena;
    IFile *files;
    size_t count;
    SemaWorld world;
} Analysis;

struct IdeSnapshot {
    Analysis an;
};

typedef struct {
    Diag *to; /* NULL: nobody listens */
    const Analysis *an;
} Forward;

static void forward(void *ctx, DiagLevel level, const SourceFile *src, size_t offset, size_t length,
                    const char *message) {
    const Forward *f = ctx;
    if (!f->to) return;
    if (f->to->sink) {
        if (level == DIAG_ERROR) f->to->errors++;
        if (level == DIAG_WARNING) f->to->warnings++;
        f->to->sink(f->to->sink_ctx, level, src, offset, length, message);
    } else if (src) {
        diag_at(f->to, level, src, offset, length, "%s", message);
    } else {
        diag_plain(f->to, level, "%s", message);
    }
}

static void forward_checked(void *ctx, DiagLevel level, const SourceFile *src, size_t offset, size_t length,
                            const char *message) {
    const Forward *f = ctx;
    for (size_t i = 0; src && i < f->an->count; i++) {
        if (f->an->files[i].src == src && f->an->files[i].broken) return;
    }
    forward(ctx, level, src, offset, length, message);
}

/* Parses and checks `files`, with `text` in place of file `target`'s (NULL:
 * as it is). `probe` is an offset of a name to report on, or NONE. */
static void analyze(Analysis *a, const IdeFile *files, size_t count, Diag *diag, size_t target, const char *text,
                    size_t len, size_t probe) {
    memset(a, 0, sizeof *a);
    a->count = count;
    a->files = arena_alloc(&a->arena, (count + 1) * sizeof *a->files);
    memset(a->files, 0, (count + 1) * sizeof *a->files);
    SemaInput *inputs = arena_alloc(&a->arena, (count + 1) * sizeof *inputs);
    Forward fwd = {diag, a};
    Diag d;
    diag_init(&d, stderr);
    d.sink = forward;
    d.sink_ctx = &fwd;
    for (size_t i = 0; i < count; i++) {
        IFile *f = &a->files[i];
        f->src = arena_alloc(&a->arena, sizeof *f->src);
        bool replaced = i == target && text;
        source_from_text(f->src, &a->arena, files[i].path, replaced ? text : files[i].text,
                         replaced ? len : files[i].len);
        size_t before = d.errors;
        lex_source(f->src, &d, &f->tokens);
        parse_unit(f->src, &f->tokens, &a->arena, &d, &f->unit);
        f->broken = d.errors != before;
        inputs[i].unit = f->unit;
        inputs[i].rel_path = arena_strdup(&a->arena, files[i].rel_path);
        inputs[i].is_test = files[i].is_test;
    }
    if (probe != NONE && target < count) {
        a->world.probe = a->files[target].src->text + probe;
        a->world.only = a->files[target].src;
    }
    d.sink = forward_checked;
    Program program;
    sema_check_ide(inputs, count, &a->arena, &d, &program, &a->world);
}

static void analysis_free(Analysis *a) {
    for (size_t i = 0; i < a->count; i++) vec_free(&a->files[i].tokens);
    arena_free(&a->arena);
    memset(a, 0, sizeof *a);
}

/* ---- Names ---------------------------------------------------------------- */

static bool sv_same(StrView a, StrView b) { return a.len == b.len && (!a.len || memcmp(a.ptr, b.ptr, a.len) == 0); }

static char *dup_sv(Arena *arena, StrView s) { return arena_strndup(arena, s.len ? s.ptr : "", s.len); }

/* A library's member class, Map.Entry. coil.relay's "relay.Request" is not
 * one: that prefix only tells it from coil.http's. */
static bool is_member_display(const ClassSym *c) {
    const char *name = c->display;
    if (!name) return false;
    if (c->needs_relay && strncmp(name, "relay.", 6) == 0) name += 6;
    return strchr(name, '.') != NULL;
}

/* The package of a class: "shop", "coil.util". */
static const char *package_of(Analysis *a, const ClassSym *c) {
    if (c->library == LIB_NONE || c->needs_relay) return c->package;
    size_t n = strlen(c->qualified);
    if (c->display && n > strlen(c->display)) return arena_strndup(&a->arena, c->qualified, n - strlen(c->display) - 1);
    const char *dot = strrchr(c->qualified, '.');
    return dot ? arena_strndup(&a->arena, c->qualified, (size_t)(dot - c->qualified)) : "";
}

/* "User", "Map.Entry", "Outer.Inner". */
static void class_text(StrBuf *b, const ClassSym *c) {
    if (c->display) {
        sb_append(b, c->display);
        return;
    }
    if (c->is_anon) {
        if (c->super_count) class_text(b, c->supers[0].cls);
        else sb_append(b, "Object");
        return;
    }
    if (c->outer && !c->outer->is_anon) {
        class_text(b, c->outer);
        sb_append(b, ".");
    }
    sb_append_sv(b, c->name);
}

static void type_text(const Analysis *a, StrBuf *b, Type t) {
    switch (t.kind) {
    case TY_ERROR: sb_append(b, "?"); return;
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
        if (t.cls == a->world.array_cls && t.nargs == 1) {
            type_text(a, b, t.args[0]);
            sb_append(b, "[]");
            return;
        }
        class_text(b, t.cls);
        if (t.nargs) {
            sb_append(b, "<");
            for (unsigned i = 0; i < t.nargs; i++) {
                if (i) sb_append(b, ", ");
                type_text(a, b, t.args[i]);
            }
            sb_append(b, ">");
        }
        return;
    }
}

/* Takes a buffer's string into the arena. */
static const char *take(Analysis *a, StrBuf *b) {
    const char *s = arena_strdup(&a->arena, b->data ? b->data : "");
    sb_free(b);
    return s;
}

static const char *type_str(Analysis *a, Type t) {
    StrBuf b = {0};
    type_text(a, &b, t);
    return take(a, &b);
}

static Type ty_kind(TypeKind k) {
    Type t;
    memset(&t, 0, sizeof t);
    t.kind = k;
    return t;
}

static Type ty_class(TypeKind k, ClassSym *c) {
    Type t = ty_kind(k);
    t.cls = c;
    return t;
}

/* A class's own type, Box<T>. */
static Type self_of(Analysis *a, ClassSym *c) {
    Type t = ty_class(TY_OBJECT, c);
    if (c->tparam_count) {
        Type *args = arena_alloc(&a->arena, c->tparam_count * sizeof *args);
        for (unsigned i = 0; i < c->tparam_count; i++) {
            args[i] = ty_class(TY_PARAM, c);
            args[i].param = i;
        }
        t.args = args;
        t.nargs = c->tparam_count;
    }
    return t;
}

/* The class whose members a value of type t has. */
static ClassSym *type_class(const Analysis *a, Type t) {
    if (t.kind == TY_OBJECT || t.kind == TY_CLASS) return t.cls;
    if (t.kind == TY_PARAM) {
        const Type *bounds = NULL;
        unsigned n = 0;
        if (t.meth && t.meth->tbound_counts) {
            bounds = t.meth->tbounds[t.param];
            n = t.meth->tbound_counts[t.param];
        } else if (!t.meth && t.cls && t.cls->tbound_counts) {
            bounds = t.cls->tbounds[t.param];
            n = t.cls->tbound_counts[t.param];
        }
        return n && bounds[0].kind == TY_OBJECT ? bounds[0].cls : a->world.object_cls;
    }
    return (unsigned)t.kind <= TY_PARAM ? a->world.builtins[t.kind] : NULL;
}

static ClassSym *class_of_decl(const Analysis *a, const ClassDecl *d) {
    for (size_t i = 0; i < a->world.class_count; i++) {
        if (a->world.classes[i]->decl == d) return a->world.classes[i];
    }
    return NULL;
}

static ClassSym *find_qualified(const Analysis *a, const char *qualified) {
    for (size_t i = 0; i < a->world.lib_count; i++) {
        if (strcmp(a->world.libs[i]->qualified, qualified) == 0) return a->world.libs[i];
    }
    for (size_t i = 0; i < a->world.class_count; i++) {
        if (strcmp(a->world.classes[i]->qualified, qualified) == 0) return a->world.classes[i];
    }
    return NULL;
}

/* What a simple class name means in file `file`, inside class `cur` (or
 * NULL), as sema looks it up. */
static ClassSym *find_simple(const Analysis *a, size_t file, const ClassSym *cur, StrView name) {
    const SemaWorld *w = &a->world;
    const SemaFile *f = &w->files[file];
    for (const ClassSym *o = cur; o; o = o->outer) {
        for (size_t i = 0; i < w->class_count; i++) {
            ClassSym *c = w->classes[i];
            if (c->outer == o && !c->is_anon && sv_same(c->name, name)) return c;
        }
    }
    for (size_t i = 0; i < f->import_count; i++) {
        if (sv_same(f->imports[i]->name, name)) return f->imports[i];
    }
    for (size_t i = 0; i < w->class_count; i++) {
        ClassSym *c = w->classes[i];
        if (!c->outer && !c->prelude && strcmp(c->package, f->package) == 0 && sv_same(c->name, name)) return c;
    }
    for (size_t i = 0; i < w->class_count; i++) {
        ClassSym *c = w->classes[i];
        if (!c->outer && c->prelude && sv_same(c->name, name)) return c;
    }
    for (size_t i = 0; i < w->lib_count; i++) {
        ClassSym *l = w->libs[i];
        bool everywhere = l == w->object_cls || l->library == LIB_OVERRIDE ||
                          strcmp(l->qualified, "coil.lang.Class") == 0 ||
                          (l->package && strcmp(l->package, "coil.lang") == 0 && !(l->display && strchr(l->display, '.')));
        if (everywhere && sv_same(l->name, name)) return l;
    }
    return NULL;
}

/* The class that the first n parts of a dotted name mean, or NULL. */
static ClassSym *find_dotted(Analysis *a, size_t file, const ClassSym *cur, const StrView *parts, size_t n) {
    if (!n) return NULL;
    if (n == 1) return find_simple(a, file, cur, parts[0]);
    StrBuf b = {0};
    for (size_t i = 0; i < n; i++) {
        if (i) sb_append(&b, ".");
        sb_append_sv(&b, parts[i]);
    }
    ClassSym *c = find_qualified(a, b.data);
    sb_free(&b);
    if (c) return c;
    ClassSym *outer = find_simple(a, file, cur, parts[0]);
    if (!outer) return NULL;
    sb_append(&b, outer->qualified);
    for (size_t i = 1; i < n; i++) {
        sb_append(&b, ".");
        sb_append_sv(&b, parts[i]);
    }
    c = find_qualified(a, b.data);
    sb_free(&b);
    return c;
}

/* The parts of a NAME/MEMBER chain: how many, or 0 if it is something else. */
static size_t chain_parts(const Expr *e, StrView *parts, size_t max) {
    size_t n = 0;
    for (const Expr *x = e; x; x = x->kind == EXPR_MEMBER ? x->as.member.object : NULL) {
        if (x->kind != EXPR_NAME && x->kind != EXPR_MEMBER) return 0;
        n++;
    }
    if (n > max) return 0;
    size_t i = n;
    for (const Expr *x = e; x && i; x = x->kind == EXPR_MEMBER ? x->as.member.object : NULL) {
        parts[--i] = x->kind == EXPR_MEMBER ? x->as.member.name : x->as.name;
    }
    return n;
}

static bool is_ctor(const MethodSym *m) { return m->kind == MK_CTOR || m->kind == MK_DEFAULT_CTOR; }

static bool hidden_method(const MethodSym *m) { return m->kind == MK_BRIDGE || m->kind == MK_LAMBDA; }

static FieldSym *field_named_in(const ClassSym *c, StrView name, int depth) {
    if (!c || depth > 32) return NULL;
    if (c->logger && sv_same(c->logger->name, name)) return c->logger;
    for (size_t i = 0; i < c->field_count; i++) {
        if (sv_same(c->fields[i]->name, name)) return c->fields[i];
    }
    for (size_t i = 0; i < c->super_count; i++) {
        FieldSym *f = field_named_in(c->supers[i].cls, name, depth + 1);
        if (f) return f;
    }
    return NULL;
}

typedef Vec(MethodSym *) Methods;

static bool same_params(const MethodSym *x, const MethodSym *y) {
    if (x->param_count != y->param_count) return false;
    for (size_t i = 0; i < x->param_count; i++) {
        Type p = x->params[i], q = y->params[i];
        if (p.kind == TY_PARAM || q.kind == TY_PARAM) continue;
        if (!type_eq(p, q)) return false;
    }
    return true;
}

/* The methods named `name` of class c and what it inherits, the ones nearer
 * to c first; overridden ones are left out. */
static void methods_named(const Analysis *a, const ClassSym *c, StrView name, Methods *out, int depth) {
    if (!c || depth > 32) return;
    for (size_t i = 0; i < c->method_count; i++) {
        MethodSym *m = c->methods[i];
        if (hidden_method(m) || is_ctor(m) || !sv_same(m->name, name)) continue;
        bool overridden = false;
        for (size_t k = 0; k < out->len && !overridden; k++) overridden = same_params(out->items[k], m);
        if (!overridden) vec_push(out, m);
    }
    for (size_t i = 0; i < c->super_count; i++) methods_named(a, c->supers[i].cls, name, out, depth + 1);
    if (c != a->world.object_cls && !depth) methods_named(a, a->world.object_cls, name, out, 1);
}

/* ---- Walking the trees ---------------------------------------------------- */

typedef enum {
    D_CLASS,
    D_FIELD,
    D_METHOD,
    D_CONSTANT,
    D_PARAM,
    D_LOCAL,
    D_FOREACH,
    D_LAMBDA_PARAM,
    D_PATTERN,
    D_CATCH,
    D_TPARAM,
} DeclKind;

typedef struct {
    DeclKind kind;
    StrView name;
    Type type;         /* variables */
    ClassSym *cls;     /* D_CLASS */
    FieldSym *field;   /* D_FIELD, D_CONSTANT */
    MethodSym *method; /* D_METHOD */
    const TypeParam *tparam;
} Decl;

/* Visits the user's nodes of one file (not what sema wrote into them). The
 * callbacks may be NULL. */
typedef struct Walker Walker;
struct Walker {
    Analysis *an;
    size_t file;
    void *ctx;
    void (*expr)(Walker *w, Expr *e, Type expect);
    void (*type)(Walker *w, TypeRef *t);
    void (*decl)(Walker *w, const Decl *d);
    void (*annotation)(Walker *w, const Annotation *an);
    ClassSym *cls;          /* the class around the node */
    MethodSym *method;      /* the method or constructor around it, or NULL */
    MethodSym *tmethod;     /* a method whose type parameters are in scope */
    Type ret;               /* what `return` expects here */
};

static void walk_expr(Walker *w, Expr *e, Type expect);
static void walk_stmt(Walker *w, Stmt *s);
static void walk_class(Walker *w, ClassDecl *d);

static const char *walk_text(const Walker *w) { return w->an->files[w->file].src->text; }

static void walk_type(Walker *w, TypeRef *t) {
    if (!t) return;
    if (w->type) w->type(w, t);
    for (size_t i = 0; i < t->arg_count; i++) walk_type(w, t->args[i]);
}

static void walk_decl(Walker *w, DeclKind kind, StrView name, Type type) {
    Decl d = {0};
    d.kind = kind;
    d.name = name;
    d.type = type;
    if (w->decl) w->decl(w, &d);
}

static void walk_annotation(Walker *w, const Annotation *an);

static void walk_annotation_args(Walker *w, const AnnotationArg *args, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (args[i].nested) walk_annotation(w, args[i].nested);
        else if (args[i].is_list) walk_annotation_args(w, args[i].list, args[i].list_count);
        else walk_expr(w, args[i].value, ty_kind(TY_ERROR));
    }
}

static void walk_annotation(Walker *w, const Annotation *an) {
    if (w->annotation) w->annotation(w, an);
    walk_annotation_args(w, an->args, an->arg_count);
}

static void walk_annotations(Walker *w, const Annotation *list, size_t n) {
    for (size_t i = 0; i < n; i++) walk_annotation(w, &list[i]);
}

/* The methods a call may mean, and what it is called through. */
typedef struct {
    Methods list;
    Type recv;
    const Type *margs;
} Callees;

static void add_ctors(Callees *c, const ClassSym *k) {
    for (size_t i = 0; k && i < k->ctor_count; i++) vec_push(&c->list, k->ctors[i]);
}

/* `e` is a call or `new`; caller frees out->list. */
static void callees_of(Walker *w, Expr *e, Callees *out) {
    Analysis *a = w->an;
    memset(out, 0, sizeof *out);
    out->recv = ty_kind(TY_ERROR);
    if (e->kind == EXPR_NEW) {
        const TypeRef *t = e->as.new_obj.type;
        ClassSym *c = NULL;
        if (e->type.kind == TY_OBJECT && !e->as.new_obj.body) {
            c = e->type.cls;
            out->recv = e->type;
        } else if (t->name.count) {
            c = find_dotted(a, w->file, w->cls, t->name.parts, t->name.count);
        }
        add_ctors(out, c);
        return;
    }
    Expr *callee = e->as.call.callee;
    out->margs = e->margs;
    switch (callee->kind) {
    case EXPR_THIS:
        add_ctors(out, w->cls);
        break;
    case EXPR_SUPER:
        if (w->cls && w->cls->superclass) {
            ClassSym *sup = w->cls->superclass->cls;
            if (callee->ref == REF_METHOD) sup = callee->sym.method->owner;
            add_ctors(out, sup);
            out->recv = *w->cls->superclass;
        }
        break;
    case EXPR_NAME:
        for (ClassSym *o = w->cls; o && !out->list.len; o = o->outer) {
            methods_named(a, o, callee->as.name, &out->list, 0);
            if (out->list.len) out->recv = self_of(a, o);
        }
        break;
    case EXPR_MEMBER: {
        Type t = callee->as.member.object->type;
        if (t.kind == TY_ERROR) {
            /* Not checked: the receiver may still be a class name. */
            StrView parts[8];
            size_t n = chain_parts(callee->as.member.object, parts, 8);
            ClassSym *c = n ? find_dotted(a, w->file, w->cls, parts, n) : NULL;
            if (c) t = ty_class(TY_CLASS, c);
        }
        out->recv = t;
        if (t.kind != TY_ERROR) methods_named(a, type_class(a, t), callee->as.member.name, &out->list, 0);
        break;
    }
    default: break;
    }
}

static Type param_type(const Callees *c, const MethodSym *m, size_t i) {
    Type t = m->params[i];
    return sema_type_in(t, m->owner, c->recv, m, c->margs);
}

static void walk_args(Walker *w, Expr *call, ExprList *args) {
    Callees c;
    callees_of(w, call, &c);
    for (size_t i = 0; i < args->count; i++) {
        Type expect = ty_kind(TY_ERROR);
        const MethodSym *best = NULL;
        for (size_t k = 0; k < c.list.len; k++) {
            const MethodSym *m = c.list.items[k];
            if (m->param_count <= i && !m->varargs) continue;
            if (!best || (best->param_count != args->count && m->param_count == args->count)) best = m;
        }
        if (best && best->varargs && i + 1 >= best->param_count) {
            Type list = param_type(&c, best, best->param_count - 1);
            if (list.nargs) expect = list.args[0];
        } else if (best) {
            expect = param_type(&c, best, i);
        }
        walk_expr(w, args->items[i], expect);
    }
    vec_free(&c.list);
}

static void walk_switch(Walker *w, SwitchBody *sw, Type expect) {
    walk_expr(w, sw->selector, ty_kind(TY_ERROR));
    for (size_t i = 0; i < sw->case_count; i++) {
        SwitchCase *c = &sw->cases[i];
        for (size_t k = 0; k < c->label_count; k++) walk_expr(w, c->labels[k], sw->sel);
        Type saved = w->ret;
        if (c->body && c->body->kind == STMT_YIELD) walk_expr(w, c->body->as.yielded, expect);
        else walk_stmt(w, c->body);
        w->ret = saved;
    }
}

static void walk_expr(Walker *w, Expr *e, Type expect) {
    if (!e) return;
    if (w->expr) w->expr(w, e, expect);
    Type none = ty_kind(TY_ERROR);
    switch (e->kind) {
    case EXPR_MEMBER: walk_expr(w, e->as.member.object, none); break;
    case EXPR_CLASS_LIT: walk_expr(w, e->as.class_lit.type, none); break;
    case EXPR_CALL:
        walk_expr(w, e->as.call.callee, expect);
        walk_args(w, e, &e->as.call.args);
        break;
    case EXPR_INDEX:
        walk_expr(w, e->as.index.object, none);
        walk_expr(w, e->as.index.index, ty_kind(TY_INT));
        break;
    case EXPR_NEW: {
        Expr *o = e->as.new_obj.outer;
        /* sema gives an inner class's `new` the object around it. */
        if (o && !(o->kind == EXPR_THIS && strncmp(walk_text(w) + o->span.offset, "this", 4) != 0)) walk_expr(w, o, none);
        walk_type(w, e->as.new_obj.type);
        walk_args(w, e, &e->as.new_obj.args);
        if (e->as.new_obj.body) walk_class(w, e->as.new_obj.body);
        break;
    }
    case EXPR_NEW_ARRAY:
        walk_type(w, e->as.new_array.elem);
        for (size_t i = 0; i < e->as.new_array.sizes.count; i++) {
            walk_expr(w, e->as.new_array.sizes.items[i], ty_kind(TY_INT));
        }
        walk_expr(w, e->as.new_array.init, e->type);
        break;
    case EXPR_ARRAY_INIT: {
        Type item = expect.kind == TY_OBJECT && expect.cls == w->an->world.array_cls && expect.nargs ? expect.args[0] : none;
        for (size_t i = 0; i < e->as.array_init.count; i++) walk_expr(w, e->as.array_init.items[i], item);
        break;
    }
    case EXPR_SWITCH: walk_switch(w, e->as.switch_, expect); break;
    case EXPR_UNARY: walk_expr(w, e->as.unary.operand, e->as.unary.op == TOK_BANG ? ty_kind(TY_BOOL) : expect); break;
    case EXPR_BINARY: {
        TokenKind op = e->as.binary.op;
        Expr *l = e->as.binary.lhs, *r = e->as.binary.rhs;
        Type le = none, re = none;
        if (op == TOK_AND_AND || op == TOK_OR_OR) {
            le = re = ty_kind(TY_BOOL);
        } else if (op == TOK_EQ || op == TOK_NE) {
            le = r->type;
            re = l->type;
        } else if (expect.kind != TY_STRING) {
            le = r->type;
            re = l->type.kind == TY_STRING ? none : l->type;
        }
        walk_expr(w, l, le);
        walk_expr(w, r, re);
        break;
    }
    case EXPR_ASSIGN: {
        Expr *v = e->as.assign.value;
        walk_expr(w, e->as.assign.target, none);
        if (e->as.assign.compound) v = v->kind == EXPR_BINARY ? v->as.binary.rhs : NULL;
        walk_expr(w, v, e->as.assign.target->type);
        break;
    }
    case EXPR_INSTANCEOF:
        walk_expr(w, e->as.instanceof_.object, none);
        walk_type(w, e->as.instanceof_.type);
        if (e->as.instanceof_.binding.len) walk_decl(w, D_PATTERN, e->as.instanceof_.binding, e->inst);
        break;
    case EXPR_CAST:
        walk_type(w, e->as.cast.type);
        walk_expr(w, e->as.cast.operand, none);
        break;
    case EXPR_COND:
        walk_expr(w, e->as.cond.cond, ty_kind(TY_BOOL));
        walk_expr(w, e->as.cond.then, expect);
        walk_expr(w, e->as.cond.else_, expect);
        break;
    case EXPR_LAMBDA: {
        LambdaInfo *li = e->as.lambda.info;
        for (size_t i = 0; i < e->as.lambda.param_count; i++) {
            LambdaParam *p = &e->as.lambda.params[i];
            walk_type(w, p->type);
            walk_decl(w, D_LAMBDA_PARAM, p->name, li && i < li->param_count ? li->params[i] : none);
        }
        Type saved = w->ret;
        w->ret = li ? li->ret : none;
        walk_expr(w, e->as.lambda.expr, w->ret);
        walk_stmt(w, e->as.lambda.block);
        w->ret = saved;
        break;
    }
    case EXPR_METHOD_REF: walk_expr(w, e->as.mref.object, none); break;
    case EXPR_THIS: walk_expr(w, e->as.this_.qual, none); break;
    case EXPR_SUPER: walk_expr(w, e->as.super_.qual, none); break;
    default: break;
    }
}

static void walk_var(Walker *w, Stmt *s, DeclKind kind) {
    walk_type(w, s->as.var.type);
    walk_decl(w, kind, s->as.var.name, s->as.var.resolved);
    walk_expr(w, s->as.var.init, s->as.var.inferred ? ty_kind(TY_ERROR) : s->as.var.resolved);
}

static void walk_stmt(Walker *w, Stmt *s) {
    if (!s) return;
    Type none = ty_kind(TY_ERROR), boolean = ty_kind(TY_BOOL);
    switch (s->kind) {
    case STMT_BLOCK:
        for (size_t i = 0; i < s->as.block.count; i++) walk_stmt(w, s->as.block.items[i]);
        break;
    case STMT_VAR: walk_var(w, s, D_LOCAL); break;
    case STMT_EXPR: walk_expr(w, s->as.expr, none); break;
    case STMT_IF:
        walk_expr(w, s->as.if_.cond, boolean);
        walk_stmt(w, s->as.if_.then_branch);
        walk_stmt(w, s->as.if_.else_branch);
        break;
    case STMT_WHILE:
        walk_expr(w, s->as.while_.cond, boolean);
        walk_stmt(w, s->as.while_.body);
        break;
    case STMT_DO:
        walk_stmt(w, s->as.do_.body);
        walk_expr(w, s->as.do_.cond, boolean);
        break;
    case STMT_FOR:
        walk_stmt(w, s->as.for_.init);
        walk_expr(w, s->as.for_.cond, boolean);
        walk_expr(w, s->as.for_.update, none);
        walk_stmt(w, s->as.for_.body);
        break;
    case STMT_FOREACH:
        walk_var(w, s->as.foreach.var, D_FOREACH);
        walk_expr(w, s->as.foreach.iterable, none);
        walk_stmt(w, s->as.foreach.body);
        break;
    case STMT_RETURN: walk_expr(w, s->as.ret, w->ret); break;
    case STMT_THROW: walk_expr(w, s->as.thrown, none); break;
    case STMT_TRY:
        for (size_t i = 0; i < s->as.try_.resource_count; i++) walk_stmt(w, s->as.try_.resources[i]);
        walk_stmt(w, s->as.try_.body);
        for (size_t i = 0; i < s->as.try_.catch_count; i++) {
            CatchClause *c = &s->as.try_.catches[i];
            for (size_t k = 0; k < c->type_count; k++) walk_type(w, c->types[k]);
            walk_decl(w, D_CATCH, c->name, c->var_type);
            walk_stmt(w, c->body);
        }
        break;
    case STMT_SWITCH: walk_switch(w, s->as.switch_, none); break;
    case STMT_LABELED: walk_stmt(w, s->as.labeled.body); break;
    case STMT_YIELD: walk_expr(w, s->as.yielded, none); break;
    case STMT_BREAK:
    case STMT_CONTINUE: break;
    }
}

static void walk_tparams(Walker *w, const TypeParam *tp, size_t n) {
    for (size_t i = 0; i < n; i++) {
        Decl d = {0};
        d.kind = D_TPARAM;
        d.name = tp[i].name;
        d.tparam = &tp[i];
        if (w->decl) w->decl(w, &d);
        for (size_t k = 0; k < tp[i].bound_count; k++) walk_type(w, tp[i].bounds[k]);
    }
}

static void walk_method(Walker *w, const Member *m) {
    ClassSym *c = w->cls;
    MethodSym *ms = NULL;
    for (size_t i = 0; c && i < c->method_count && !ms; i++) {
        if (c->methods[i]->decl == m) ms = c->methods[i];
    }
    for (size_t i = 0; c && i < c->ctor_count && !ms; i++) {
        if (c->ctors[i]->decl == m) ms = c->ctors[i];
    }
    MethodSym *saved = w->method, *saved_t = w->tmethod;
    Type saved_ret = w->ret;
    w->method = ms;
    w->tmethod = ms;
    w->ret = ms && m->kind == MEMBER_METHOD ? ms->ret : ty_kind(TY_ERROR);
    walk_annotations(w, m->annotations, m->annotation_count);
    walk_tparams(w, m->tparams, m->tparam_count);
    walk_type(w, m->type);
    Decl d = {0};
    d.kind = D_METHOD;
    d.name = m->name;
    d.method = ms;
    if (w->decl) w->decl(w, &d);
    for (size_t i = 0; !m->compact && i < m->param_count; i++) {
        const Param *p = &m->params[i];
        walk_annotations(w, p->annotations, p->annotation_count);
        walk_type(w, p->type);
        walk_decl(w, D_PARAM, p->name, ms && i < ms->param_count ? ms->params[i] : ty_kind(TY_ERROR));
    }
    for (size_t i = 0; i < m->throws_count; i++) walk_type(w, m->throws[i]);
    if (m->compact && m->body && c && c->decl) {
        /* sema added the assignments of the components. */
        size_t n = m->body->as.block.count, added = c->decl->component_count;
        for (size_t i = 0; i + added < n; i++) walk_stmt(w, m->body->as.block.items[i]);
    } else {
        walk_stmt(w, m->body);
    }
    w->method = saved;
    w->tmethod = saved_t;
    w->ret = saved_ret;
}

static FieldSym *field_of_member(const ClassSym *c, StrView name) {
    for (size_t i = 0; c && i < c->field_count; i++) {
        if (c->fields[i]->name.ptr == name.ptr) return c->fields[i];
    }
    return NULL;
}

static void walk_class(Walker *w, ClassDecl *d) {
    ClassSym *saved = w->cls;
    MethodSym *saved_m = w->method;
    ClassSym *c = class_of_decl(w->an, d);
    if (c) w->cls = c;
    w->method = NULL;
    walk_annotations(w, d->annotations, d->annotation_count);
    if (!d->anonymous) {
        Decl decl = {0};
        decl.kind = D_CLASS;
        decl.name = d->name;
        decl.cls = c;
        if (w->decl) w->decl(w, &decl);
        walk_tparams(w, d->tparams, d->tparam_count);
        for (size_t i = 0; i < d->extend_count; i++) walk_type(w, d->extends[i]);
        for (size_t i = 0; i < d->implement_count; i++) walk_type(w, d->implements[i]);
    }
    for (size_t i = 0; i < d->component_count; i++) {
        const Param *p = &d->components[i];
        walk_annotations(w, p->annotations, p->annotation_count);
        walk_type(w, p->type);
        Decl decl = {0};
        decl.kind = D_FIELD;
        decl.name = p->name;
        decl.field = field_of_member(c, p->name);
        if (w->decl) w->decl(w, &decl);
    }
    for (size_t i = 0; i < d->constant_count; i++) {
        const EnumConstant *k = &d->constants[i];
        Decl decl = {0};
        decl.kind = D_CONSTANT;
        decl.name = k->name;
        decl.field = field_of_member(c, k->name);
        if (w->decl) w->decl(w, &decl);
        for (size_t n = 0; n < k->args.count; n++) walk_expr(w, k->args.items[n], ty_kind(TY_ERROR));
    }
    for (size_t i = 0; i < d->member_count; i++) {
        const Member *m = &d->members[i];
        if (m->constant || m->synthetic) continue;
        if (m->kind == MEMBER_CLASS) {
            walk_class(w, m->nested);
        } else if (m->kind == MEMBER_FIELD) {
            walk_annotations(w, m->annotations, m->annotation_count);
            walk_type(w, m->type);
            FieldSym *f = field_of_member(c, m->name);
            Decl decl = {0};
            decl.kind = D_FIELD;
            decl.name = m->name;
            decl.field = f;
            if (w->decl) w->decl(w, &decl);
            walk_expr(w, m->init, f ? f->type : ty_kind(TY_ERROR));
        } else {
            walk_method(w, m);
        }
    }
    w->cls = saved;
    w->method = saved_m;
}

static void walk_file(Walker *w) {
    CompilationUnit *u = w->an->files[w->file].unit;
    for (size_t i = 0; i < u->class_count; i++) walk_class(w, &u->classes[i]);
}

/* ---- Finding what a name refers to ---------------------------------------- */

typedef enum {
    SY_NONE,
    SY_LOCAL,
    SY_FIELD,
    SY_METHOD,
    SY_CLASS,
    SY_ANNOTATION,
    SY_PACKAGE,
    SY_TPARAM,
    SY_TYPE, /* a builtin type's name, or `var` */
} SymKind;

typedef struct {
    SymKind kind;
    FieldSym *field;
    MethodSym *method;
    ClassSym *cls;
    Type recv;         /* what a member is reached through */
    const Type *margs; /* a generic method's type arguments */
    const char *local; /* SY_LOCAL: the declared name */
    Type type;         /* SY_TYPE */
    const TypeParam *tparam;
    const char *text; /* SY_PACKAGE: its name */
} Sym;

typedef struct {
    const char *at; /* the token, in the file's text */
    size_t len;
    Sym sym;
    const char *var_type; /* a `var`: find the variable declared after it */
} Finder;

static bool is_at(const Finder *f, StrView name) { return name.ptr == f->at; }

static void found_class(Finder *f, ClassSym *c) {
    if (!c) return;
    f->sym.kind = SY_CLASS;
    f->sym.cls = c;
}

static void found_local(Finder *f, const char *decl) {
    f->sym.kind = SY_LOCAL;
    f->sym.local = decl;
}

static void found_field(Finder *f, FieldSym *field, Type recv) {
    if (!field) return;
    f->sym.kind = SY_FIELD;
    f->sym.field = field;
    f->sym.recv = recv;
}

static void found_method(Finder *f, MethodSym *m, Type recv, const Type *margs) {
    if (!m) return;
    f->sym.kind = SY_METHOD;
    f->sym.method = m;
    f->sym.recv = recv;
    f->sym.margs = margs;
}

static void found_package(Walker *w, const StrView *parts, size_t n) {
    Finder *f = w->ctx;
    StrBuf b = {0};
    for (size_t i = 0; i < n; i++) {
        if (i) sb_append(&b, ".");
        sb_append_sv(&b, parts[i]);
    }
    f->sym.kind = SY_PACKAGE;
    f->sym.text = take(w->an, &b);
}

/* The part of a dotted class or package name that is at the token. */
static void find_in_name(Walker *w, const QualName *q) {
    Finder *f = w->ctx;
    for (size_t i = 0; i < q->count && f->sym.kind == SY_NONE; i++) {
        if (!is_at(f, q->parts[i])) continue;
        ClassSym *c = find_dotted(w->an, w->file, w->cls, q->parts, i + 1);
        if (c) found_class(f, c);
        else found_package(w, q->parts, i + 1);
    }
}

static void find_type(Walker *w, TypeRef *t) {
    Finder *f = w->ctx;
    if (f->sym.kind != SY_NONE) return;
    for (size_t i = 0; i < t->name.count; i++) {
        if (!is_at(f, t->name.parts[i])) continue;
        StrView name = t->name.parts[i];
        static const char *const builtins[] = {"Int", "Float", "Double", "Boolean", "Char", "String"};
        static const TypeKind kinds[] = {TY_INT, TY_FLOAT, TY_DOUBLE, TY_BOOL, TY_CHAR, TY_STRING};
        if (t->name.count == 1 && sv_eq_cstr(name, "var")) {
            f->var_type = f->at;
            return;
        }
        for (size_t k = 0; t->name.count == 1 && k < 6; k++) {
            if (sv_eq_cstr(name, builtins[k])) {
                f->sym.kind = SY_TYPE;
                f->sym.type = ty_kind(kinds[k]);
                return;
            }
        }
        if (t->name.count == 1) {
            const TypeParam *tp = NULL;
            const MethodSym *m = w->tmethod;
            for (size_t k = 0; m && m->decl && k < m->decl->tparam_count; k++) {
                if (sv_same(m->decl->tparams[k].name, name)) tp = &m->decl->tparams[k];
            }
            for (const ClassSym *c = w->cls; !tp && c; c = c->outer) {
                for (size_t k = 0; c->decl && k < c->decl->tparam_count; k++) {
                    if (sv_same(c->decl->tparams[k].name, name)) tp = &c->decl->tparams[k];
                }
            }
            if (tp) {
                f->sym.kind = SY_TPARAM;
                f->sym.tparam = tp;
                return;
            }
        }
    }
    find_in_name(w, &t->name);
}

/* A name that sema did not annotate (code with errors, annotation values). */
static void find_unresolved_name(Walker *w, Expr *e) {
    Finder *f = w->ctx;
    StrView name = e->as.name;
    for (ClassSym *o = w->cls; o && f->sym.kind == SY_NONE; o = o->outer) {
        FieldSym *field = field_named_in(o, name, 0);
        if (field) found_field(f, field, self_of(w->an, o));
    }
    if (f->sym.kind == SY_NONE) found_class(f, find_simple(w->an, w->file, w->cls, name));
}

static void find_expr(Walker *w, Expr *e, Type expect) {
    (void)expect;
    Finder *f = w->ctx;
    Analysis *a = w->an;
    if (f->sym.kind != SY_NONE) return;
    const char *text = walk_text(w);
    switch (e->kind) {
    case EXPR_NAME:
        if (!is_at(f, e->as.name)) break;
        if (e->ref == REF_LOCAL && e->local_decl) found_local(f, e->local_decl);
        else if (e->ref == REF_FIELD) found_field(f, e->sym.field, self_of(a, e->sym.field->owner));
        else if (e->ref == REF_CLASS) found_class(f, e->sym.cls);
        else if (e->ref == REF_NONE) find_unresolved_name(w, e);
        break;
    case EXPR_MEMBER: {
        if (!is_at(f, e->as.member.name)) break;
        Expr *o = e->as.member.object;
        Type recv = o->type;
        if (e->ref == REF_FIELD) {
            found_field(f, e->sym.field, recv.kind == TY_ERROR ? self_of(a, e->sym.field->owner) : recv);
        } else if (e->ref == REF_CLASS) {
            found_class(f, e->sym.cls);
        } else {
            StrView parts[8];
            size_t n = chain_parts(e, parts, 8);
            ClassSym *c = n ? find_dotted(a, w->file, w->cls, parts, n) : NULL;
            if (c) found_class(f, c);
            else if (recv.kind != TY_ERROR) found_field(f, field_named_in(type_class(a, recv), e->as.member.name, 0), recv);
            else if (n) found_package(w, parts, n);
        }
        break;
    }
    case EXPR_CALL: {
        Expr *callee = e->as.call.callee;
        bool hit = false;
        if (callee->kind == EXPR_NAME) hit = is_at(f, callee->as.name);
        else if (callee->kind == EXPR_MEMBER) hit = is_at(f, callee->as.member.name);
        else if (callee->kind == EXPR_THIS || callee->kind == EXPR_SUPER) {
            hit = callee->span.offset + callee->span.length >= (size_t)(f->at - text) + f->len &&
                  callee->span.offset <= (size_t)(f->at - text) && (strncmp(f->at, "this", f->len) == 0 || strncmp(f->at, "super", f->len) == 0);
        }
        if (!hit) break;
        Callees c;
        callees_of(w, e, &c);
        MethodSym *m = callee->ref == REF_METHOD ? callee->sym.method : NULL;
        for (size_t i = 0; !m && i < c.list.len; i++) {
            if (c.list.items[i]->param_count == e->as.call.args.count) m = c.list.items[i];
        }
        if (!m && c.list.len) m = c.list.items[0];
        Type recv = c.recv;
        if (callee->kind == EXPR_MEMBER && callee->as.member.object->type.kind != TY_ERROR) recv = callee->as.member.object->type;
        found_method(f, m, recv, e->margs);
        vec_free(&c.list);
        break;
    }
    case EXPR_NEW: {
        TypeRef *t = e->as.new_obj.type;
        if (!t->name.count || !is_at(f, t->name.parts[t->name.count - 1])) break;
        if (e->sym.method && !e->as.new_obj.body) found_method(f, e->sym.method, e->type, NULL);
        break;
    }
    case EXPR_THIS:
        if (e->span.offset == (size_t)(f->at - text) && strncmp(f->at, "this", f->len) == 0) {
            found_class(f, e->type.kind == TY_OBJECT ? e->type.cls : w->cls);
        }
        break;
    case EXPR_SUPER:
        if (e->span.offset == (size_t)(f->at - text) && w->cls && w->cls->superclass) found_class(f, w->cls->superclass->cls);
        break;
    case EXPR_METHOD_REF: {
        /* The object of X::m may not be checked. */
        StrView parts[8];
        size_t n = chain_parts(e->as.mref.object, parts, 8);
        Expr *low = e->as.mref.lowered;
        Expr *body = low ? low->as.lambda.expr : NULL;
        if (is_at(f, e->as.mref.name) || (!e->as.mref.name.len && e->as.mref.name_span.offset == (size_t)(f->at - text))) {
            if (body && body->kind == EXPR_CALL && body->as.call.callee->ref == REF_METHOD) {
                found_method(f, body->as.call.callee->sym.method, body->as.call.callee->as.member.object->type, body->margs);
            } else if (body && body->kind == EXPR_NEW && body->sym.method) {
                found_method(f, body->sym.method, body->type, NULL);
            } else if (n) {
                ClassSym *c = find_dotted(a, w->file, w->cls, parts, n);
                Methods ms = {0};
                methods_named(a, c, e->as.mref.name, &ms, 0);
                if (ms.len) found_method(f, ms.items[0], c ? self_of(a, c) : ty_kind(TY_ERROR), NULL);
                vec_free(&ms);
            }
        } else if (e->as.mref.object->type.kind == TY_ERROR) {
            for (size_t i = 0; i < n; i++) {
                if (is_at(f, parts[i])) found_class(f, find_dotted(a, w->file, w->cls, parts, i + 1));
            }
        }
        break;
    }
    case EXPR_CLASS_LIT: {
        StrView parts[8];
        size_t n = chain_parts(e->as.class_lit.type, parts, 8);
        for (size_t i = 0; i < n; i++) {
            if (!is_at(f, parts[i])) continue;
            ClassSym *c = find_dotted(a, w->file, w->cls, parts, i + 1);
            if (c) found_class(f, c);
            else found_package(w, parts, i + 1);
        }
        break;
    }
    default: break;
    }
}

static void find_decl(Walker *w, const Decl *d) {
    Finder *f = w->ctx;
    if (f->var_type && f->sym.kind == SY_NONE &&
        (d->kind == D_LOCAL || d->kind == D_FOREACH) && d->name.ptr > f->var_type) {
        f->sym.kind = SY_TYPE;
        f->sym.type = d->type;
        return;
    }
    if (f->sym.kind != SY_NONE || !is_at(f, d->name)) return;
    switch (d->kind) {
    case D_CLASS: found_class(f, d->cls); break;
    case D_FIELD:
    case D_CONSTANT:
        if (d->field) found_field(f, d->field, self_of(w->an, d->field->owner));
        break;
    case D_METHOD:
        if (d->method) found_method(f, d->method, self_of(w->an, d->method->owner), NULL);
        break;
    case D_TPARAM:
        f->sym.kind = SY_TPARAM;
        f->sym.tparam = d->tparam;
        break;
    default: found_local(f, d->name.ptr); break;
    }
}

static void find_annotation(Walker *w, const Annotation *an) {
    Finder *f = w->ctx;
    if (f->sym.kind != SY_NONE) return;
    for (size_t i = 0; i < an->name.count; i++) {
        if (!is_at(f, an->name.parts[i])) continue;
        ClassSym *c = find_dotted(w->an, w->file, w->cls, an->name.parts, an->name.count);
        if (i + 1 == an->name.count && c) {
            f->sym.kind = SY_ANNOTATION;
            f->sym.cls = c;
        } else {
            found_package(w, an->name.parts, i + 1);
        }
    }
}

/* The identifier (or this, super) at `offset`, or just before it. */
static const Token *token_at(const IFile *f, size_t offset) {
    const Token *before = NULL;
    for (size_t i = 0; i < f->tokens.len; i++) {
        const Token *t = &f->tokens.items[i];
        if (t->offset > offset) break;
        if (t->kind != TOK_IDENT && t->kind != TOK_KW_THIS && t->kind != TOK_KW_SUPER) continue;
        if (offset < t->offset + t->length) return t;
        if (offset == t->offset + t->length) before = t;
    }
    return before;
}

static Sym find_symbol(Analysis *a, size_t file, const Token *t) {
    Finder f = {0};
    f.at = a->files[file].src->text + t->offset;
    f.len = t->length;
    Walker w = {0};
    w.an = a;
    w.file = file;
    w.ctx = &f;
    w.expr = find_expr;
    w.type = find_type;
    w.decl = find_decl;
    w.annotation = find_annotation;

    CompilationUnit *u = a->files[file].unit;
    if (u->header_kind != HEADER_NONE) {
        for (size_t i = 0; i < u->header.count && f.sym.kind == SY_NONE; i++) {
            if (!is_at(&f, u->header.parts[i])) continue;
            if (u->header_kind == HEADER_ENTRY && i + 1 == u->header.count) {
                found_class(&f, find_dotted(a, file, NULL, u->header.parts, i + 1));
            } else {
                found_package(&w, u->header.parts, i + 1);
            }
        }
    }
    for (size_t i = 0; i < u->import_count && f.sym.kind == SY_NONE; i++) find_in_name(&w, &u->imports[i].name);
    if (f.sym.kind == SY_NONE) walk_file(&w);
    return f.sym;
}

/* ---- Declarations as text ------------------------------------------------- */

static const char *param_name(const MethodSym *m, size_t i, Arena *arena) {
    if (m->decl && i < m->decl->param_count) return dup_sv(arena, m->decl->params[i].name);
    if (m->kind == MK_SETTER && m->field) return dup_sv(arena, m->field->name);
    return NULL;
}

/* "(Int id, String... names)"; `spans` (or NULL) gets each parameter's bytes,
 * counted from the start of b. */
static void params_text(Analysis *a, StrBuf *b, const MethodSym *m, Type recv, const Type *margs, IdeParam *spans) {
    sb_append(b, "(");
    for (size_t i = 0; i < m->param_count; i++) {
        if (i) sb_append(b, ", ");
        size_t start = b->len;
        Type t = sema_type_in(m->params[i], m->owner, recv, m, margs);
        bool va = m->varargs && i + 1 == m->param_count && t.nargs;
        type_text(a, b, va ? t.args[0] : t);
        if (va) sb_append(b, "...");
        const char *n = param_name(m, i, &a->arena);
        if (n && n[0]) sb_printf(b, " %s", n);
        if (spans) {
            spans[i].start = start;
            spans[i].end = b->len;
        }
    }
    if (m->variadic) sb_append(b, m->param_count ? ", Object..." : "Object...");
    sb_append(b, ")");
}

/* Drops inferred type arguments that are unknown. */
static const Type *known_margs(const MethodSym *m, const Type *margs) {
    for (unsigned i = 0; margs && i < m->tparam_count; i++) {
        if (margs[i].kind == TY_ERROR || margs[i].kind == TY_VOID) return NULL;
    }
    return margs;
}

/* "static List<T> of(T... values)", "User(String name)". */
static void method_text(Analysis *a, StrBuf *b, const MethodSym *m, Type recv, const Type *margs, IdeParam *spans) {
    margs = known_margs(m, margs);
    if (is_ctor(m)) {
        class_text(b, m->owner);
    } else {
        if (m->modifiers & MOD_STATIC) sb_append(b, "static ");
        if (m->tparam_count && !margs) {
            sb_append(b, "<");
            for (unsigned i = 0; i < m->tparam_count; i++) sb_printf(b, "%s%s", i ? ", " : "", m->tparams[i]);
            sb_append(b, "> ");
        }
        type_text(a, b, sema_type_in(m->ret, m->owner, recv, m, margs));
        sb_append(b, " ");
        sb_append_sv(b, m->name);
    }
    params_text(a, b, m, recv, margs, spans);
}

static const char *kind_word(const ClassSym *c) {
    return c->is_enum ? "enum" : c->is_record ? "record" : c->is_interface ? "interface" : "class";
}

/* "shop.User"; for an anonymous class "shop.Main (anonymous Task)". */
static void qualified_text(StrBuf *b, const ClassSym *c) {
    if (!c->is_anon) {
        sb_append(b, c->qualified);
        return;
    }
    const ClassSym *o = c->outer;
    while (o && o->is_anon) o = o->outer;
    if (o) sb_printf(b, "%s ", o->qualified);
    sb_append(b, "(anonymous ");
    class_text(b, c);
    sb_append(b, ")");
}

static const char *in_class(Analysis *a, const ClassSym *c, const char *before) {
    StrBuf b = {0};
    sb_printf(&b, "%s%s ", before, kind_word(c));
    qualified_text(&b, c);
    return take(a, &b);
}

/* "public abstract class Box<T> extends Base implements Shape" */
static void class_decl_text(Analysis *a, StrBuf *b, ClassSym *c) {
    if (c->is_abstract && !c->is_interface) sb_append(b, "abstract ");
    sb_printf(b, "%s ", kind_word(c));
    class_text(b, c);
    for (unsigned i = 0; i < c->tparam_count; i++) sb_printf(b, "%s%s", i ? ", " : "<", c->tparams[i]);
    if (c->tparam_count) sb_append(b, ">");
    if (c->is_record && c->decl) {
        sb_append(b, "(");
        for (size_t i = 0; i < c->decl->component_count; i++) {
            FieldSym *f = field_of_member(c, c->decl->components[i].name);
            if (i) sb_append(b, ", ");
            type_text(a, b, f ? f->type : ty_kind(TY_ERROR));
            sb_append(b, " ");
            sb_append_sv(b, c->decl->components[i].name);
        }
        sb_append(b, ")");
    }
    for (size_t i = 0; i < c->super_count; i++) {
        const char *before = ", ";
        if (i == 0 && c->superclass_count) before = " extends ";
        else if (i == c->superclass_count) before = c->is_interface ? " extends " : " implements ";
        sb_append(b, before);
        type_text(a, b, c->supers[i]);
    }
}

typedef struct {
    const char *name;
    DeclKind kind;
    Type type;
    const ClassSym *cls;
    const MethodSym *method;
    bool found;
} LocalInfo;

static void local_decl(Walker *w, const Decl *d) {
    LocalInfo *l = w->ctx;
    if (l->found || d->name.ptr != l->name) return;
    if (d->kind != D_PARAM && d->kind != D_LOCAL && d->kind != D_FOREACH && d->kind != D_LAMBDA_PARAM &&
        d->kind != D_PATTERN && d->kind != D_CATCH && !(d->kind == D_FIELD && d->field && d->field->component)) {
        return;
    }
    l->found = true;
    l->kind = d->kind;
    l->type = d->kind == D_FIELD ? d->field->type : d->type;
    l->cls = w->cls;
    l->method = w->method;
}

static bool local_info(Analysis *a, size_t file, const char *name, LocalInfo *out) {
    memset(out, 0, sizeof *out);
    out->name = name;
    Walker w = {0};
    w.an = a;
    w.file = file;
    w.ctx = out;
    w.decl = local_decl;
    walk_file(&w);
    return out->found;
}

static StrView ident_at(const char *p) {
    StrView v = {p, 0};
    while ((p[v.len] >= 'a' && p[v.len] <= 'z') || (p[v.len] >= 'A' && p[v.len] <= 'Z') ||
           (p[v.len] >= '0' && p[v.len] <= '9') || p[v.len] == '_') {
        v.len++;
    }
    return v;
}

/* Is the declaration of `name` in one of the files (not the library)? */
static bool locate(const Analysis *a, const char *name, size_t len, IdeLocation *out) {
    for (size_t i = 0; name && i < a->count; i++) {
        const SourceFile *s = a->files[i].src;
        if (name < s->text || name >= s->text + s->len) continue;
        out->file = i;
        out->offset = (size_t)(name - s->text);
        out->length = len;
        return true;
    }
    return false;
}

static bool locate_class(const Analysis *a, const ClassSym *c, IdeLocation *out) {
    return c && c->decl && !c->prelude && !c->is_anon && locate(a, c->decl->name.ptr, c->decl->name.len, out);
}

static bool locate_sym(Analysis *a, const Sym *s, IdeLocation *out) {
    switch (s->kind) {
    case SY_LOCAL: return locate(a, s->local, ident_at(s->local).len, out);
    case SY_CLASS: return locate_class(a, s->cls, out);
    case SY_TPARAM: return locate(a, s->tparam->name.ptr, s->tparam->name.len, out);
    case SY_FIELD:
        if (s->field->is_logger) return false;
        if (s->field->owner->prelude) return false;
        return locate(a, s->field->name.ptr, s->field->name.len, out);
    case SY_METHOD: {
        const MethodSym *m = s->method;
        if (m->owner->prelude || m->owner->library != LIB_NONE) return false;
        if (m->field) return locate(a, m->field->name.ptr, m->field->name.len, out);
        if (m->decl && !(m->decl->synthetic && is_ctor(m))) return locate(a, m->decl->name.ptr, m->decl->name.len, out);
        return locate_class(a, m->owner, out);
    }
    default: return false;
    }
}

/* ---- Hover ---------------------------------------------------------------- */

IdeSnapshot *ide_analyze(const IdeFile *files, size_t count, Diag *diag) {
    IdeSnapshot *s = xcalloc(1, sizeof *s);
    analyze(&s->an, files, count, diag, NONE, NULL, 0, NONE);
    return s;
}

void ide_free(IdeSnapshot *snap) {
    if (!snap) return;
    analysis_free(&snap->an);
    free(snap);
}

bool ide_hover(IdeSnapshot *snap, size_t file, size_t offset, IdeHover *out) {
    Analysis *a = &snap->an;
    if (file >= a->count) return false;
    sema_use(&a->world);
    const Token *t = token_at(&a->files[file], offset);
    if (!t) return false;
    Sym s = find_symbol(a, file, t);
    StrBuf code = {0};
    const char *note = NULL;
    switch (s.kind) {
    case SY_NONE: return false;
    case SY_LOCAL: {
        LocalInfo l;
        if (!local_info(a, file, s.local, &l)) {
            /* Declared in another file only if something is wrong. */
            return false;
        }
        type_text(a, &code, l.type);
        sb_append(&code, " ");
        sb_append_sv(&code, ident_at(s.local));
        StrBuf n = {0};
        sb_append(&n, l.kind == D_PARAM          ? "parameter"
                      : l.kind == D_LAMBDA_PARAM ? "lambda parameter"
                      : l.kind == D_PATTERN      ? "pattern variable"
                      : l.kind == D_CATCH        ? "caught exception"
                      : l.kind == D_FIELD        ? "record component"
                                                 : "local variable");
        if (l.cls) {
            sb_append(&n, " in ");
            qualified_text(&n, l.cls);
            if (l.method && !is_ctor(l.method)) {
                sb_append(&n, ".");
                sb_append_sv(&n, l.method->name);
            }
        }
        note = take(a, &n);
        break;
    }
    case SY_FIELD: {
        const FieldSym *f = s.field;
        if (f->enum_constant) {
            class_text(&code, f->owner);
            sb_printf(&code, " " SV_FMT, SV_ARG(f->name));
            note = in_class(a, f->owner, "constant of ");
            break;
        }
        if (f->modifiers & MOD_STATIC) sb_append(&code, "static ");
        if (f->modifiers & MOD_FINAL) sb_append(&code, "final ");
        type_text(a, &code, sema_type_in(f->type, f->owner, s.recv, NULL, NULL));
        sb_printf(&code, " " SV_FMT, SV_ARG(f->name));
        if (f->owner == a->world.array_cls) note = "of an array";
        else note = in_class(a, f->owner, "in ");
        break;
    }
    case SY_METHOD: {
        const MethodSym *m = s.method;
        method_text(a, &code, m, s.recv, s.margs, NULL);
        if (m->throws_count) {
            sb_append(&code, " throws ");
            for (size_t i = 0; i < m->throws_count; i++) {
                if (i) sb_append(&code, ", ");
                type_text(a, &code, m->throws[i]);
            }
        }
        if (m->kind == MK_GETTER) note = in_class(a, m->owner, "generated by @Getter in ");
        else if (m->kind == MK_SETTER) note = in_class(a, m->owner, "generated by @Setter in ");
        else if (is_ctor(m)) note = in_class(a, m->owner, "constructor of ");
        else note = in_class(a, m->owner, "in ");
        break;
    }
    case SY_CLASS: {
        ClassSym *c = s.cls;
        if (c->is_anon) {
            class_text(&code, c);
            note = "anonymous class";
            break;
        }
        if (c->library != LIB_NONE) {
            sb_printf(&code, "%s ", kind_word(c));
            type_text(a, &code, self_of(a, c));
        } else {
            class_decl_text(a, &code, c);
        }
        if (c->outer && !c->is_anon) note = in_class(a, c->outer, "nested in ");
        else {
            StrBuf n = {0};
            sb_printf(&n, "in package %s", package_of(a, c));
            note = take(a, &n);
        }
        break;
    }
    case SY_ANNOTATION: {
        sb_append(&code, "@");
        class_text(&code, s.cls);
        if (!s.cls->display) {
            code.len = 1;
            sb_append_sv(&code, s.cls->name);
        }
        StrBuf n = {0};
        sb_printf(&n, "annotation %s", s.cls->qualified);
        note = take(a, &n);
        break;
    }
    case SY_PACKAGE: sb_printf(&code, "package %s", s.text); break;
    case SY_TPARAM:
        sb_append_sv(&code, s.tparam->name);
        note = "type parameter";
        break;
    case SY_TYPE:
        type_text(a, &code, s.type);
        note = sv_eq_cstr(ident_at(a->files[file].src->text + t->offset), "var") ? "inferred type of 'var'" : "builtin type";
        break;
    }
    out->offset = t->offset;
    out->length = t->length;
    out->code = take(a, &code);
    out->note = note;
    return true;
}

bool ide_definition(IdeSnapshot *snap, size_t file, size_t offset, IdeLocation *out) {
    Analysis *a = &snap->an;
    if (file >= a->count) return false;
    sema_use(&a->world);
    const Token *t = token_at(&a->files[file], offset);
    if (!t) return false;
    Sym s = find_symbol(a, file, t);
    return locate_sym(a, &s, out);
}

/* ---- The text around the cursor ------------------------------------------- */

/* The tokens of one file's text, without messages. */
static void silent(void *ctx, DiagLevel level, const SourceFile *src, size_t offset, size_t length,
                   const char *message) {
    (void)ctx, (void)level, (void)src, (void)offset, (void)length, (void)message;
}

typedef struct {
    Arena arena;
    SourceFile src;
    TokenList tokens;
} Lexed;

static void lex_one(Lexed *l, const IdeFile *f) {
    memset(l, 0, sizeof *l);
    source_from_text(&l->src, &l->arena, f->path, f->text, f->len);
    Diag d;
    diag_init(&d, stderr);
    d.sink = silent;
    lex_source(&l->src, &d, &l->tokens);
}

static void lexed_free(Lexed *l) {
    vec_free(&l->tokens);
    arena_free(&l->arena);
}

static TokenKind tk(const Lexed *l, size_t i) { return i < l->tokens.len ? l->tokens.items[i].kind : TOK_EOF; }

static StrView tok_sv(const Lexed *l, size_t i) {
    StrView v = {"", 0};
    if (i >= l->tokens.len) return v;
    v.ptr = l->src.text + l->tokens.items[i].offset;
    v.len = l->tokens.items[i].length;
    return v;
}

static bool tok_is(const Lexed *l, size_t i, const char *s) { return tk(l, i) == TOK_IDENT && sv_eq_cstr(tok_sv(l, i), s); }

/* The number of tokens that end at or before `offset`. */
static size_t tokens_before(const Lexed *l, size_t offset) {
    size_t lo = 0, hi = l->tokens.len;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        const Token *t = &l->tokens.items[mid];
        if (t->kind != TOK_EOF && t->offset + t->length <= offset) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

/* Is `offset` inside a comment or a string, character or number literal? */
static bool in_trivia(const Lexed *l, size_t offset) {
    size_t n = tokens_before(l, offset);
    /* At the end of a number, or inside a literal. */
    if (n) {
        const Token *t = &l->tokens.items[n - 1];
        if (t->offset + t->length == offset) {
            if (t->kind == TOK_INT || t->kind == TOK_FLOAT) return true;
            char c = l->src.text[t->offset];
            if (t->kind == TOK_ERROR && (c == '"' || c == '\'' || (c >= '0' && c <= '9'))) return true;
        }
    }
    if (n < l->tokens.len) {
        const Token *t = &l->tokens.items[n];
        if (t->offset < offset && t->kind != TOK_EOF) {
            return t->kind == TOK_STRING || t->kind == TOK_CHAR || t->kind == TOK_INT || t->kind == TOK_FLOAT ||
                   t->kind == TOK_ERROR;
        }
    }
    /* In the space between tokens: a comment? */
    size_t i = n ? l->tokens.items[n - 1].offset + l->tokens.items[n - 1].length : 0;
    const char *s = l->src.text;
    while (i < offset) {
        if (s[i] == '/' && s[i + 1] == '/') {
            while (i < l->src.len && s[i] != '\n') i++;
            if (offset <= i) return true;
        } else if (s[i] == '/' && s[i + 1] == '*') {
            size_t k = i + 2;
            while (k < l->src.len && !(s[k] == '*' && s[k + 1] == '/')) k++;
            if (k >= l->src.len || offset < k + 2) return true;
            i = k + 2;
        } else {
            i++;
        }
    }
    return false;
}

static bool is_open(TokenKind k) { return k == TOK_LPAREN || k == TOK_LBRACKET || k == TOK_LBRACE; }
static bool is_close(TokenKind k) { return k == TOK_RPAREN || k == TOK_RBRACKET || k == TOK_RBRACE; }

typedef Vec(size_t) Stack;

/* The brackets that are open before token n. */
static void open_brackets(const Lexed *l, size_t n, Stack *out) {
    for (size_t i = 0; i < n; i++) {
        TokenKind k = tk(l, i);
        if (is_open(k)) {
            vec_push(out, i);
        } else if (is_close(k)) {
            TokenKind want = k == TOK_RPAREN ? TOK_LPAREN : k == TOK_RBRACKET ? TOK_LBRACKET : TOK_LBRACE;
            /* A '}' closes what was left open inside its block. */
            while (out->len && tk(l, out->items[out->len - 1]) != want && k == TOK_RBRACE) out->len--;
            if (out->len && tk(l, out->items[out->len - 1]) == want) out->len--;
        }
    }
}

/* The '(' that the ')' at token i closes, or NONE. */
static size_t matching_open(const Lexed *l, size_t i) {
    size_t depth = 0;
    for (size_t k = i + 1; k-- > 0;) {
        if (is_close(tk(l, k))) depth++;
        else if (is_open(tk(l, k)) && --depth == 0) return k;
    }
    return NONE;
}

/* The first token of the statement or member that token n continues. */
static size_t statement_start(const Lexed *l, size_t n) {
    size_t depth = 0;
    for (size_t k = n; k-- > 0;) {
        TokenKind t = tk(l, k);
        if (t == TOK_RPAREN || t == TOK_RBRACKET) depth++;
        else if ((t == TOK_LPAREN || t == TOK_LBRACKET) && depth) depth--;
        else if (!depth && (t == TOK_SEMI || t == TOK_LBRACE || t == TOK_RBRACE)) return k + 1;
    }
    return 0;
}

/* Is token k the `class`, `interface`, `enum` or `record` of a declaration? */
static bool declaration_word(const Lexed *l, size_t k) {
    TokenKind t = tk(l, k);
    if (t == TOK_KW_CLASS) return !k || tk(l, k - 1) != TOK_DOT; /* not X.class */
    if (t == TOK_KW_INTERFACE || t == TOK_KW_ENUM) return true;
    return tok_is(l, k, "record") && tk(l, k + 1) == TOK_IDENT && (tk(l, k + 2) == TOK_LPAREN || tk(l, k + 2) == TOK_LT);
}

/* Does the '{' at token i begin a class body? Sets *name to the class's name
 * token, or to i for an anonymous one. */
static bool class_brace(const Lexed *l, size_t i, size_t *name) {
    if (i && tk(l, i - 1) == TOK_RPAREN) {
        size_t open = matching_open(l, i - 1);
        if (open != NONE) {
            size_t k = open;
            while (k && (tk(l, k - 1) == TOK_IDENT || tk(l, k - 1) == TOK_DOT || tk(l, k - 1) == TOK_LT ||
                         tk(l, k - 1) == TOK_GT || tk(l, k - 1) == TOK_COMMA)) {
                k--;
            }
            if (k && tk(l, k - 1) == TOK_KW_NEW) {
                *name = i;
                return true;
            }
        }
    }
    for (size_t k = statement_start(l, i); k < i; k++) {
        if (declaration_word(l, k)) {
            *name = k + 1;
            return true;
        }
    }
    return false;
}

typedef enum {
    CTX_NOTHING,
    CTX_IMPORT,
    CTX_MODULE,
    CTX_ENTRY,
    CTX_ANNOTATION,
    CTX_NEW,
    CTX_TYPE,
    CTX_MEMBER_LEVEL, /* in a class body, where a member can start */
    CTX_DOT,
    CTX_CASE,
    CTX_NAME,
    CTX_HEADER,   /* after a class's name or supertypes: extends, implements */
    CTX_THROWS,   /* after a method's parameters */
    CTX_OPERATOR, /* after a value: instanceof */
    CTX_ARGUMENT, /* in an annotation's parentheses */
} Context;

typedef struct {
    Context kind;
    size_t n;            /* the tokens before the name */
    size_t class_name;   /* the enclosing class's name token (anonymous: '{'), or NONE */
    bool statement;      /* a statement can start here */
    bool in_loop, in_switch, after_try, after_if, switch_body;
    Stack open;          /* brackets open at the cursor */
    bool top;            /* only module, entry and import lines before */
    bool mref;           /* after "::" */
    bool can_extend, can_implement;
    size_t annotation;   /* CTX_ARGUMENT: the '(' of the annotation */
    bool names_argument; /* CTX_ARGUMENT: an argument's name fits */
} Where;

/* Do the tokens from the '<' at i up to n look like type arguments? */
static bool generic_open(const Lexed *l, size_t i) {
    if (!i || tk(l, i - 1) != TOK_IDENT) return false;
    StrView s = tok_sv(l, i - 1);
    return s.len && s.ptr[0] >= 'A' && s.ptr[0] <= 'Z';
}

/* Is token n - 1 inside an unclosed generic argument list? */
static bool in_generics(const Lexed *l, size_t n) {
    size_t depth = 0;
    for (size_t k = n; k-- > 0;) {
        TokenKind t = tk(l, k);
        if (t == TOK_GT) depth++;
        else if (t == TOK_LT) {
            if (!depth) return generic_open(l, k);
            depth--;
        } else if (t != TOK_IDENT && t != TOK_COMMA && t != TOK_DOT && t != TOK_LBRACKET && t != TOK_RBRACKET) {
            return false;
        }
    }
    return false;
}

/* The '(' of the annotation that the cursor's arguments are of, or NONE. */
static size_t annotation_paren(const Lexed *l, const Stack *open) {
    for (size_t i = open->len; i-- > 0;) {
        size_t at = open->items[i];
        if (tk(l, at) == TOK_LBRACE) continue; /* a list of values */
        if (tk(l, at) != TOK_LPAREN) return NONE;
        size_t k = at;
        while (k >= 2 && tk(l, k - 1) == TOK_IDENT && tk(l, k - 2) == TOK_DOT) k -= 2;
        return k >= 2 && tk(l, k - 1) == TOK_IDENT && tk(l, k - 2) == TOK_AT ? at : NONE;
    }
    return NONE;
}

/* Are the tokens before n only finished module, entry and import lines? */
static bool only_header(const Lexed *l, size_t n) {
    size_t i = 0;
    while (i < n) {
        TokenKind k = tk(l, i);
        if (k != TOK_KW_MODULE && k != TOK_KW_ENTRY && k != TOK_KW_IMPORT) return false;
        while (i < n && tk(l, i) != TOK_SEMI) i++;
        if (i >= n) return false;
        i++;
    }
    return true;
}

/* In a class's header, after its name or one of its supertypes: what else can
 * follow there. */
static bool in_header(const Lexed *l, size_t stmt, size_t n, Where *w) {
    TokenKind prev = n ? tk(l, n - 1) : TOK_EOF;
    if (prev != TOK_IDENT && prev != TOK_GT && prev != TOK_RPAREN) return false;
    size_t word = NONE, parens = 0, angles = 0;
    bool extends = false, implements = false;
    for (size_t i = stmt; i < n; i++) {
        TokenKind t = tk(l, i);
        if (t == TOK_LPAREN) parens++;
        if (t == TOK_RPAREN && parens) parens--;
        if (parens) continue;
        if (t == TOK_LT) angles++;
        if (t == TOK_GT && angles) angles--;
        if (angles) continue;
        if (word == NONE && declaration_word(l, i)) word = i;
        extends = extends || t == TOK_KW_EXTENDS;
        implements = implements || t == TOK_KW_IMPLEMENTS;
    }
    if (word == NONE || parens || angles || n <= word + 1 || tk(l, word + 1) != TOK_IDENT) return false;
    TokenKind kind = tk(l, word);
    w->can_extend = (kind == TOK_KW_CLASS || kind == TOK_KW_INTERFACE) && !extends && !implements;
    w->can_implement = kind != TOK_KW_INTERFACE && !implements;
    return true;
}

/* Is the name before token n a value, after which an operator can follow? */
static bool after_value(const Lexed *l, size_t n) {
    if (!n || tk(l, n - 1) != TOK_IDENT) return false;
    size_t k = n - 1;
    while (k >= 2 && tk(l, k - 1) == TOK_DOT && tk(l, k - 2) == TOK_IDENT) k -= 2;
    if (!k) return false;
    TokenKind p = tk(l, k - 1);
    if (p == TOK_KW_RETURN || p == TOK_AND_AND || p == TOK_OR_OR || p == TOK_BANG) return true;
    return p == TOK_LPAREN && k >= 2 && (tk(l, k - 2) == TOK_KW_IF || tk(l, k - 2) == TOK_KW_WHILE);
}

/* Is the name at token n (after `prev`) one that is being declared? */
static bool declaring(const Lexed *l, size_t n) {
    if (!n) return false;
    TokenKind p = tk(l, n - 1);
    if (p == TOK_KW_CLASS || p == TOK_KW_INTERFACE || p == TOK_KW_ENUM || p == TOK_KW_VOID) return true;
    if (p == TOK_RBRACKET) return n >= 2 && tk(l, n - 2) == TOK_LBRACKET;
    if (p == TOK_GT) {
        size_t depth = 0;
        for (size_t k = n; k-- > 0;) {
            TokenKind t = tk(l, k);
            if (t == TOK_GT) depth++;
            else if (t == TOK_LT) {
                if (!--depth) return generic_open(l, k);
            } else if (t != TOK_IDENT && t != TOK_COMMA && t != TOK_DOT && t != TOK_LBRACKET && t != TOK_RBRACKET) {
                return false;
            }
        }
        return false;
    }
    if (p == TOK_ELLIPSIS) return true;
    if (p != TOK_IDENT || tok_is(l, n - 1, "yield")) return false;
    /* `@Name` then a member is not a declaration of the member's name. */
    size_t k = n - 1;
    while (k >= 2 && tk(l, k - 1) == TOK_DOT && tk(l, k - 2) == TOK_IDENT) k -= 2;
    return !(k && tk(l, k - 1) == TOK_AT);
}

static void where_at(const Lexed *l, size_t name_start, Where *w) {
    memset(w, 0, sizeof *w);
    w->annotation = NONE;
    size_t n = tokens_before(l, name_start);
    w->n = n;
    w->class_name = NONE;
    open_brackets(l, n, &w->open);
    TokenKind prev = n ? tk(l, n - 1) : TOK_EOF;
    size_t stmt = statement_start(l, n);

    size_t brace = NONE; /* the innermost '{' */
    bool parens_inside = false;
    for (size_t i = w->open.len; i-- > 0;) {
        size_t at = w->open.items[i];
        if (tk(l, at) != TOK_LBRACE) {
            if (brace == NONE) parens_inside = true;
            continue;
        }
        if (brace == NONE) brace = at;
        size_t name;
        if (w->class_name == NONE && class_brace(l, at, &name)) w->class_name = name;
        size_t from = statement_start(l, at);
        for (size_t k = from; k < at; k++) {
            TokenKind t = tk(l, k);
            if (t == TOK_KW_FOR || t == TOK_KW_WHILE || t == TOK_KW_DO) w->in_loop = true;
            if (t == TOK_KW_SWITCH) w->in_switch = true;
        }
    }
    if (brace != NONE && brace) {
        for (size_t k = statement_start(l, brace); k < brace; k++) {
            if (tk(l, k) == TOK_KW_SWITCH) w->switch_body = true;
        }
    }
    size_t cname;
    bool class_body = brace != NONE && class_brace(l, brace, &cname);
    w->statement = n == 0 || prev == TOK_SEMI || prev == TOK_LBRACE || prev == TOK_RBRACE || prev == TOK_COLON ||
                   prev == TOK_KW_ELSE || prev == TOK_KW_DO;
    if (prev == TOK_RPAREN) {
        size_t open = matching_open(l, n - 1);
        if (open != NONE && open && (tk(l, open - 1) == TOK_KW_IF || tk(l, open - 1) == TOK_KW_WHILE ||
                                     tk(l, open - 1) == TOK_KW_FOR)) {
            w->statement = true;
        }
    }
    if (prev == TOK_RBRACE) {
        size_t open = matching_open(l, n - 1);
        if (open != NONE && open) {
            size_t from = statement_start(l, open);
            for (size_t k = from; k < open; k++) {
                if (tk(l, k) == TOK_KW_TRY || tk(l, k) == TOK_KW_CATCH) w->after_try = true;
                if (tk(l, k) == TOK_KW_IF) w->after_if = true;
            }
        }
    }

    w->top = brace == NONE && only_header(l, n);
    if (stmt < n && tk(l, stmt) == TOK_KW_IMPORT) {
        w->kind = CTX_IMPORT;
        return;
    }
    if (stmt < n && (tk(l, stmt) == TOK_KW_MODULE || tk(l, stmt) == TOK_KW_ENTRY)) {
        w->kind = tk(l, stmt) == TOK_KW_MODULE ? CTX_MODULE : CTX_ENTRY;
        return;
    }
    size_t k = n;
    while (k >= 2 && tk(l, k - 1) == TOK_DOT && tk(l, k - 2) == TOK_IDENT) k -= 2;
    if (k && tk(l, k - 1) == TOK_AT) {
        w->kind = CTX_ANNOTATION;
        return;
    }
    if (k && tk(l, k - 1) == TOK_KW_NEW) {
        w->kind = CTX_NEW;
        return;
    }
    if (prev == TOK_KW_EXTENDS || prev == TOK_KW_IMPLEMENTS || prev == TOK_KW_THROWS || prev == TOK_KW_INSTANCEOF) {
        w->kind = CTX_TYPE;
        return;
    }
    w->annotation = annotation_paren(l, &w->open);
    if (prev == TOK_DOT || prev == TOK_COLONCOLON) {
        w->kind = CTX_DOT;
        w->mref = prev == TOK_COLONCOLON;
        return;
    }
    if (w->annotation != NONE) {
        w->kind = CTX_ARGUMENT;
        w->names_argument = (prev == TOK_LPAREN || prev == TOK_COMMA) && w->open.items[w->open.len - 1] == w->annotation;
        return;
    }
    if (in_header(l, stmt, n, w)) {
        w->kind = CTX_HEADER;
        return;
    }
    if (class_body && prev == TOK_RPAREN) {
        size_t open = matching_open(l, n - 1);
        if (open != NONE && open && tk(l, open - 1) == TOK_IDENT &&
            (declaring(l, open - 1) || (w->class_name != NONE && sv_same(tok_sv(l, open - 1), tok_sv(l, w->class_name))))) {
            w->kind = CTX_THROWS;
            return;
        }
    }
    if (!class_body && brace != NONE && after_value(l, n)) {
        w->kind = CTX_OPERATOR;
        return;
    }
    if (declaring(l, n)) {
        w->kind = CTX_NOTHING;
        return;
    }
    if (prev == TOK_KW_CASE || (prev == TOK_COMMA && tk(l, stmt) == TOK_KW_CASE)) {
        w->kind = CTX_CASE;
        return;
    }
    if (prev == TOK_COMMA) {
        for (size_t i = n - 1; i-- > stmt;) {
            TokenKind t = tk(l, i);
            if (t == TOK_KW_EXTENDS || t == TOK_KW_IMPLEMENTS || t == TOK_KW_THROWS) {
                w->kind = CTX_TYPE;
                return;
            }
        }
    }
    if ((prev == TOK_LT && generic_open(l, n - 1)) || (prev == TOK_COMMA && in_generics(l, n))) {
        w->kind = CTX_TYPE;
        return;
    }
    if (class_body) {
        bool value = false; /* after a field's '=', not one in an annotation */
        size_t depth = 0;
        for (size_t i = stmt; i < n; i++) {
            if (tk(l, i) == TOK_LPAREN) depth++;
            else if (tk(l, i) == TOK_RPAREN && depth) depth--;
            else value = value || (tk(l, i) == TOK_ASSIGN && !depth);
        }
        if (parens_inside && !value) {
            w->kind = CTX_TYPE; /* a parameter list */
            return;
        }
        if (!value) {
            w->kind = CTX_MEMBER_LEVEL;
            return;
        }
    }
    if (brace == NONE) {
        /* Outside classes: or a record's components. */
        w->kind = parens_inside ? CTX_TYPE : CTX_MEMBER_LEVEL;
        return;
    }
    w->kind = CTX_NAME;
}

/* ---- Repairs -------------------------------------------------------------- */

/* `text` with `insert` at `offset`; then, by `how`: */
typedef enum {
    FIX_NONE,   /* nothing more */
    FIX_SEMI,   /* a ';' */
    FIX_CLOSE,  /* what closes the statement's brackets, and ';'; the rest of the line goes */
    FIX_CUT,    /* the same, and the rest of the file goes but for the blocks' '}' */
    FIX_ARROW,  /* a case: " -> {}" */
    FIX_COLON,  /* a case: ":" */
    FIX_GENERIC, /* ">...> zz;" */
} Fix;

static void repair(StrBuf *b, const Lexed *l, const Where *w, size_t offset, const char *insert, Fix how) {
    const char *text = l->src.text;
    size_t len = l->src.len;
    sb_append_n(b, text, offset);
    sb_append(b, insert);
    size_t rest = offset;
    if (how == FIX_SEMI) sb_append(b, ";");
    if (how == FIX_ARROW) sb_append(b, " -> {}");
    if (how == FIX_COLON) sb_append(b, ":");
    if (how == FIX_GENERIC) {
        size_t depth = 0;
        for (size_t i = statement_start(l, w->n); i < w->n; i++) {
            if (tk(l, i) == TOK_LT) depth++;
            else if (tk(l, i) == TOK_GT && depth) depth--;
        }
        for (size_t i = 0; i < depth && i < 16; i++) sb_append(b, ">");
        sb_append(b, " zz;");
    }
    if (how == FIX_CLOSE || how == FIX_CUT) {
        /* What is open since the statement began: parentheses, and the bodies
         * of lambdas and anonymous classes inside them. */
        size_t first_paren = NONE;
        for (size_t i = 0; i < w->open.len && first_paren == NONE; i++) {
            if (tk(l, w->open.items[i]) != TOK_LBRACE) first_paren = i;
        }
        size_t i = w->open.len;
        while (first_paren != NONE && i > first_paren) {
            TokenKind k = tk(l, w->open.items[--i]);
            sb_append(b, k == TOK_LPAREN ? ")" : k == TOK_LBRACKET ? "]" : ";}");
        }
        sb_append(b, ";");
        while (rest < len && text[rest] != '\n') rest++;
        if (how == FIX_CUT) {
            size_t braces = first_paren == NONE ? w->open.len : first_paren;
            for (size_t k = 0; k < braces; k++) {
                if (tk(l, w->open.items[k]) == TOK_LBRACE) sb_append(b, "\n}");
            }
            rest = len;
        }
    }
    sb_append_n(b, text + rest, len - rest);
}

/* The order to try repairs in: what keeps the most of the file first. */
static size_t fix_order(const Lexed *l, const Where *w, size_t offset, size_t name_end, Fix *out) {
    const char *s = l->src.text + name_end;
    (void)offset;
    while (*s == ' ' || *s == '\t') s++;
    bool line_ends = !*s || *s == '\r' || *s == '\n' || (*s == '/' && (s[1] == '/' || s[1] == '*')) || *s == '}';
    size_t n = 0;
    if (w->kind == CTX_CASE) {
        if (line_ends) out[n++] = FIX_ARROW, out[n++] = FIX_COLON;
        out[n++] = FIX_NONE;
    } else if (line_ends) {
        out[n++] = FIX_CLOSE;
        out[n++] = FIX_NONE;
    } else {
        out[n++] = FIX_NONE;
        out[n++] = FIX_CLOSE;
        out[n++] = FIX_SEMI;
    }
    if (w->kind == CTX_TYPE || w->kind == CTX_NAME) out[n++] = FIX_GENERIC;
    out[n++] = FIX_CUT;
    return n;
}

/* ---- Completion ----------------------------------------------------------- */

typedef struct {
    const ClassSym *cls; /* the class around the cursor */
    size_t file;
    Type expect;
    Analysis *an;
    Vec(IdeItem) items;
    size_t import_offset;
    bool import_blank; /* a blank line before the import */
    const char *eol;
    bool before_paren;
    bool in_test;       /* the file is under test/ */
    bool through_value; /* members of a value: static ones rank lower */
    bool mref;          /* after "::": method names alone */
    bool no_fields;     /* after "super.": a field is used without it */
} Completer;

/* Ranks: lower groups first; within one, what fits the expected type. */
enum { G_LOCAL, G_MEMBER, G_KEYWORD, G_CLASS, G_IMPORT };

static unsigned rank_of(const Completer *c, unsigned group, const Type *t) {
    bool fits = t && c->expect.kind != TY_ERROR && c->expect.kind != TY_VOID && t->kind != TY_ERROR &&
                t->kind != TY_VOID && sema_assignable(*t, c->expect);
    return group * 2 + (fits ? 0 : 1);
}

static IdeItem *add_item(Completer *c, IdeItemKind kind, const char *label, const char *insert, unsigned rank) {
    IdeItem it = {0};
    it.kind = kind;
    it.label = label;
    it.insert = insert;
    it.rank = rank;
    vec_push(&c->items, it);
    return &c->items.items[c->items.len - 1];
}

static bool have_item(const Completer *c, const char *label, const char *params) {
    for (size_t i = 0; i < c->items.len; i++) {
        const IdeItem *it = &c->items.items[i];
        if (strcmp(it->label, label) != 0) continue;
        if (!params && !it->params) return true;
        if (params && it->params && strcmp(params, it->params) == 0) return true;
    }
    return false;
}

static void add_keyword(Completer *c, const char *word) {
    add_item(c, IDE_KEYWORD, word, word, rank_of(c, G_KEYWORD, NULL));
}

static void add_keywords(Completer *c, const char *const *words) {
    for (; *words; words++) add_keyword(c, *words);
}

static void add_variable(Completer *c, StrView name, Type t) {
    const char *label = dup_sv(&c->an->arena, name);
    if (!name.len || have_item(c, label, NULL)) return;
    IdeItem *it = add_item(c, IDE_VARIABLE, label, label, rank_of(c, G_LOCAL, &t));
    it->type = t.kind == TY_ERROR ? NULL : type_str(c->an, t);
}

static void add_field(Completer *c, const FieldSym *f, Type recv, unsigned group) {
    const char *label = dup_sv(&c->an->arena, f->name);
    if (have_item(c, label, NULL)) return;
    Type t = sema_type_in(f->type, f->owner, recv, NULL, NULL);
    if (c->through_value && (f->modifiers & MOD_STATIC)) group++;
    IdeItem *it = add_item(c, f->enum_constant ? IDE_ENUM_CONSTANT : IDE_FIELD, label, label, rank_of(c, group, &t));
    it->type = type_str(c->an, t);
}

static void add_method(Completer *c, const MethodSym *m, Type recv, unsigned group) {
    Analysis *a = c->an;
    StrBuf p = {0};
    params_text(a, &p, m, recv, NULL, NULL);
    const char *params = take(a, &p);
    const char *label = dup_sv(&a->arena, m->name);
    /* Overridden: the same name and parameter types. */
    StrBuf key = {0};
    for (size_t i = 0; i < m->param_count; i++) {
        type_text(a, &key, sema_type_in(m->params[i], m->owner, recv, m, NULL));
        sb_append(&key, ",");
    }
    const char *types = take(a, &key);
    for (size_t i = 0; i < c->items.len; i++) {
        const IdeItem *it = &c->items.items[i];
        if (it->kind != IDE_METHOD || strcmp(it->label, label) != 0 || !it->params) continue;
        /* The other one's types: its parameters without the names. */
        StrBuf other = {0};
        const char *s = it->params + 1;
        int depth = 0;
        while (*s && !(*s == ')' && !depth)) {
            const char *start = s, *space = NULL;
            for (; *s && !((*s == ',' || *s == ')') && !depth); s++) {
                if (*s == '<') depth++;
                if (*s == '>') depth--;
                if (*s == ' ' && !depth) space = s;
            }
            sb_append_n(&other, start, (size_t)((space ? space : s) - start));
            sb_append(&other, ",");
            if (*s == ',') s += 2;
        }
        bool same = strcmp(other.data ? other.data : "", types) == 0;
        sb_free(&other);
        /* equals(Object) and the library's equals(List<T>) are one. */
        if (same || (strcmp(label, "equals") == 0 && m->param_count == 1 && m->owner->library != LIB_NONE)) return;
    }
    Type ret = sema_type_in(m->ret, m->owner, recv, m, NULL);
    StrBuf ins = {0};
    sb_append(&ins, label);
    if (!c->before_paren && !c->mref) sb_append(&ins, m->param_count || m->variadic ? "($0)" : "()");
    if (c->through_value && (m->modifiers & MOD_STATIC)) group++;
    IdeItem *it = add_item(c, IDE_METHOD, label, take(a, &ins), rank_of(c, group, &ret));
    it->params = params;
    it->type = type_str(a, ret);
}

static bool visible_member(const Completer *c, ClassSym *owner, unsigned mods) {
    ClassSym *from = (ClassSym *)c->cls;
    if (owner->library != LIB_NONE) {
        if (!(mods & MOD_PROTECTED)) return true;
        Type self = from ? self_of(c->an, from) : ty_kind(TY_ERROR);
        return from && sema_assignable(self, ty_class(TY_OBJECT, owner));
    }
    return sema_accessible(from, owner, mods);
}

/* Which members: all, only static ones, only instance ones. */
typedef enum { ALL_MEMBERS, STATIC_MEMBERS } Which;

static void add_members_of(Completer *c, ClassSym *k, Type recv, Which which, unsigned group, int depth,
                           bool inherited) {
    if (!k || depth > 32) return;
    Analysis *a = c->an;
    if (k->logger && !c->mref && !c->no_fields && visible_member(c, k, k->logger->modifiers)) add_field(c, k->logger, recv, group);
    for (size_t i = 0; !c->mref && !c->no_fields && i < k->field_count; i++) {
        FieldSym *f = k->fields[i];
        if (which == STATIC_MEMBERS && !(f->modifiers & MOD_STATIC)) continue;
        /* An enum's constants are picked from the enum, not from a value. */
        if (f->enum_constant && c->through_value) continue;
        if (visible_member(c, k, f->modifiers)) add_field(c, f, recv, group);
    }
    for (size_t i = 0; i < k->method_count; i++) {
        MethodSym *m = k->methods[i];
        if (hidden_method(m) || is_ctor(m)) continue;
        if (which == STATIC_MEMBERS && !(m->modifiers & MOD_STATIC)) continue;
        if (inherited && (m->modifiers & MOD_STATIC) && k->is_interface) continue;
        if (visible_member(c, k, m->modifiers)) add_method(c, m, recv, group);
    }
    for (size_t i = 0; i < k->super_count; i++) {
        add_members_of(c, k->supers[i].cls, recv, which, group, depth + 1, true);
    }
    /* A library's types have only the methods they declare. */
    if (!depth && k != a->world.object_cls && which == ALL_MEMBERS && k->library == LIB_NONE) {
        /* What every object has ranks below the class's own. */
        add_members_of(c, a->world.object_cls, recv, which, group + 1, 1, true);
    }
}

/* Where an import line goes. */
static void import_place(Completer *c, const Lexed *l) {
    const char *s = l->src.text;
    size_t after = NONE;
    bool header = false;
    for (size_t i = 0; i < l->tokens.len; i++) {
        TokenKind k = tk(l, i);
        if (k != TOK_KW_IMPORT && !((k == TOK_KW_MODULE || k == TOK_KW_ENTRY) && i == 0)) break;
        header = k != TOK_KW_IMPORT;
        while (i + 1 < l->tokens.len && tk(l, i) != TOK_SEMI && tk(l, i + 1) != TOK_KW_IMPORT && tk(l, i) != TOK_EOF) i++;
        after = l->tokens.items[i].offset + l->tokens.items[i].length;
    }
    c->eol = strstr(s, "\r\n") ? "\r\n" : "\n";
    if (after == NONE) {
        c->import_offset = 0;
        return;
    }
    while (after < l->src.len && s[after] != '\n') after++;
    if (after < l->src.len) after++;
    c->import_offset = after;
    c->import_blank = header;
}

/* A class by its simple name, with an import if it needs one. */
/* src/ has neither the tests' classes nor coil.test. */
static bool only_for_tests(const Completer *c, const ClassSym *k) {
    return !c->in_test && (k->is_test || (k->library != LIB_NONE && strncmp(k->qualified, "coil.test.", 10) == 0));
}

static void add_class(Completer *c, ClassSym *k, IdeItemKind kind, const char *insert_suffix) {
    Analysis *a = c->an;
    if (k->is_anon || !k->name.len || only_for_tests(c, k)) return;
    if (is_member_display(k)) return; /* Map.Entry: through Map */
    const char *label = dup_sv(&a->arena, k->name);
    ClassSym *meant = find_simple(a, c->file, c->cls, k->name);
    const char *pkg = package_of(a, k);
    const char *import = NULL;
    unsigned group = G_CLASS;
    if (meant != k) {
        if (meant) return; /* the name means another class here */
        if (k->outer) return;
        if (k->library == LIB_NONE && !k->is_public) return;
        if (strcmp(pkg, a->world.files[c->file].package) == 0) return;
        StrBuf b = {0};
        sb_printf(&b, "%simport %s;%s", c->import_blank ? c->eol : "", k->qualified, c->eol);
        import = take(a, &b);
        group = G_IMPORT;
    }
    if (!import && have_item(c, label, NULL)) return;
    for (size_t i = 0; import && i < c->items.len; i++) {
        const IdeItem *it = &c->items.items[i];
        if (strcmp(it->label, label) == 0 && it->type && strcmp(it->type, pkg) == 0) return;
    }
    Type t = ty_class(TY_OBJECT, k);
    StrBuf ins = {0};
    sb_append(&ins, label);
    sb_append(&ins, insert_suffix);
    IdeItem *it = add_item(c, kind, label, take(a, &ins), rank_of(c, group, k->tparam_count ? NULL : &t));
    it->type = pkg;
    it->import = import;
}

static bool is_annotation(const ClassSym *k) {
    switch (k->library) {
    case LIB_NONE:
    case LIB_UTIL:
    case LIB_BUILTIN:
    case LIB_ACCESS_LEVEL:
    case LIB_GENERATION_TYPE: return false;
    default: return true;
    }
}

static IdeItemKind class_kind(const ClassSym *k) {
    return k->is_enum ? IDE_ENUM : k->is_interface ? IDE_INTERFACE : IDE_CLASS;
}

/* Every class that names a type (or, with `annotations`, an annotation). */
static void add_classes(Completer *c, bool annotations) {
    const SemaWorld *w = &c->an->world;
    for (size_t i = 0; i < w->class_count; i++) {
        ClassSym *k = w->classes[i];
        if (!annotations) add_class(c, k, class_kind(k), "");
    }
    for (size_t i = 0; i < w->lib_count; i++) {
        ClassSym *k = w->libs[i];
        if (annotations) {
            if (is_annotation(k)) add_class(c, k, IDE_ANNOTATION, "");
        } else if (k->library == LIB_UTIL || k->library == LIB_GENERATION_TYPE || k->library == LIB_ACCESS_LEVEL) {
            add_class(c, k, class_kind(k), "");
        }
    }
}

static const char *const builtin_names[] = {"Int", "Float", "Double", "Boolean", "Char", "String"};

static void add_builtins(Completer *c) {
    for (size_t i = 0; i < 6; i++) add_item(c, IDE_CLASS, builtin_names[i], builtin_names[i], rank_of(c, G_CLASS, NULL));
}

static void add_tparams(Completer *c, const MethodSym *m) {
    for (unsigned i = 0; m && i < m->tparam_count; i++) add_item(c, IDE_CLASS, m->tparams[i], m->tparams[i], G_LOCAL * 2 + 1);
    for (const ClassSym *k = c->cls; k; k = k->outer) {
        for (unsigned i = 0; k->library == LIB_NONE && i < k->tparam_count; i++) {
            add_item(c, IDE_CLASS, k->tparams[i], k->tparams[i], G_LOCAL * 2 + 1);
        }
        if (!k->is_inner && !k->is_anon) break;
    }
}

/* What sits at the probed name in the tree. */
typedef struct {
    const char *probe;
    bool found;
    Type expect;
    ClassSym *cls;
    MethodSym *method;
} ProbeSpot;

static bool covers(const ProbeSpot *p, StrView name) {
    return name.ptr && p->probe >= name.ptr && p->probe < name.ptr + name.len;
}

static void spot_note(Walker *w, Type expect) {
    ProbeSpot *p = w->ctx;
    if (p->found) return;
    p->found = true;
    p->expect = expect;
    p->cls = w->cls;
    p->method = w->method;
}

static void spot_expr(Walker *w, Expr *e, Type expect) {
    ProbeSpot *p = w->ctx;
    if ((e->kind == EXPR_NAME && covers(p, e->as.name)) || (e->kind == EXPR_MEMBER && covers(p, e->as.member.name))) {
        spot_note(w, expect);
    } else if (e->kind == EXPR_NEW && e->as.new_obj.type->name.count &&
               covers(p, e->as.new_obj.type->name.parts[e->as.new_obj.type->name.count - 1])) {
        spot_note(w, expect);
    }
}

static void spot_type(Walker *w, TypeRef *t) {
    ProbeSpot *p = w->ctx;
    for (size_t i = 0; i < t->name.count; i++) {
        if (covers(p, t->name.parts[i])) spot_note(w, ty_kind(TY_ERROR));
    }
}

static ProbeSpot find_spot(Analysis *a, size_t file, size_t probe) {
    ProbeSpot p = {0};
    p.probe = a->files[file].src->text + probe;
    p.expect = ty_kind(TY_ERROR);
    Walker w = {0};
    w.an = a;
    w.file = file;
    w.ctx = &p;
    w.expr = spot_expr;
    w.type = spot_type;
    walk_file(&w);
    return p;
}

/* The class whose name token (or '{', if anonymous) is at `offset`. */
static ClassSym *class_at(const Analysis *a, size_t file, size_t offset) {
    const SourceFile *s = a->files[file].src;
    for (size_t i = 0; i < a->world.class_count; i++) {
        ClassSym *c = a->world.classes[i];
        if (c->src == s && c->decl && c->decl->name_span.offset == offset) return c;
    }
    return NULL;
}

/* The names before the cursor's: "a.b." gives a, b. */
static size_t chain_before(const Lexed *l, size_t n, StrView *parts, size_t max) {
    size_t k = n;
    while (k >= 2 && tk(l, k - 1) == TOK_DOT && tk(l, k - 2) == TOK_IDENT) k -= 2;
    size_t count = 0;
    for (size_t i = k; i + 1 < n && count < max; i += 2) parts[count++] = tok_sv(l, i);
    return count;
}

/* The classes and packages of package `prefix`. */
static bool add_package(Completer *c, const char *prefix, bool importing) {
    Analysis *a = c->an;
    const SemaWorld *w = &a->world;
    size_t plen = strlen(prefix);
    bool any = false;
    for (size_t i = 0; i < w->class_count + w->lib_count; i++) {
        ClassSym *k = i < w->class_count ? w->classes[i] : w->libs[i - w->class_count];
        if (k->is_anon || k->outer || (k->library == LIB_NONE && !k->is_public)) continue;
        if (k->library == LIB_BUILTIN || is_member_display(k) || only_for_tests(c, k)) continue;
        const char *pkg = package_of(a, k);
        if (strncmp(pkg, prefix, plen) != 0 || (plen && pkg[plen] != '\0' && pkg[plen] != '.')) continue;
        any = true;
        if (strcmp(pkg, prefix) == 0) {
            const char *label = dup_sv(&a->arena, k->name);
            if (have_item(c, label, NULL)) continue;
            IdeItem *it = add_item(c, is_annotation(k) && importing ? IDE_ANNOTATION : class_kind(k), label, label, G_CLASS * 2);
            it->type = pkg;
        } else {
            const char *seg = pkg + plen + (plen ? 1 : 0);
            const char *dot = strchr(seg, '.');
            const char *label = arena_strndup(&a->arena, seg, dot ? (size_t)(dot - seg) : strlen(seg));
            if (label[0] && !have_item(c, label, NULL)) add_item(c, IDE_PACKAGE, label, label, G_MEMBER * 2);
        }
    }
    return any;
}

/* The members of what is before the dot. */
static void add_dot(Completer *c, const Lexed *l, const Where *where, const SemaProbe *hit) {
    Analysis *a = c->an;
    Type t = hit->kind == PROBE_MEMBER ? hit->type : ty_kind(TY_ERROR);
    StrView parts[16];
    size_t n = chain_before(l, where->n, parts, 16);
    if (t.kind == TY_ERROR && n) {
        ClassSym *k = find_dotted(a, c->file, c->cls, parts, n);
        if (k) {
            t = ty_class(TY_CLASS, k);
        } else if (n == 1) {
            for (size_t i = 0; i < 6; i++) {
                static const TypeKind kinds[] = {TY_INT, TY_FLOAT, TY_DOUBLE, TY_BOOL, TY_CHAR, TY_STRING};
                if (sv_eq_cstr(parts[0], builtin_names[i])) t = ty_class(TY_CLASS, a->world.builtins[kinds[i]]);
            }
        }
    }
    /* coil.json.JsonProperty.Access has no class of its own. */
    if (n >= 2 && sv_eq_cstr(parts[n - 1], "Access") && sv_eq_cstr(parts[n - 2], "JsonProperty")) {
        static const char *const values[] = {"READ_ONLY", "WRITE_ONLY", "READ_WRITE", "AUTO"};
        for (size_t i = 0; i < 4; i++) add_item(c, IDE_ENUM_CONSTANT, values[i], values[i], G_MEMBER * 2);
        return;
    }
    if (t.kind == TY_ERROR) {
        /* A package: coil.util. */
        StrBuf b = {0};
        for (size_t i = 0; i < n; i++) {
            if (i) sb_append(&b, ".");
            sb_append_sv(&b, parts[i]);
        }
        if (n) add_package(c, b.data, false);
        sb_free(&b);
        return;
    }
    ClassSym *k = type_class(a, t);
    if (!k) return;
    if (c->mref) {
        add_members_of(c, k, t.kind == TY_CLASS ? self_of(a, k) : t, ALL_MEMBERS, G_MEMBER, 0, false);
        if (t.kind == TY_CLASS && k->library == LIB_NONE && !k->is_abstract && !k->is_interface) add_keyword(c, "new");
        return;
    }
    if (t.kind == TY_CLASS) {
        /* The values of annotations' enums are not real members. */
        static const struct {
            const char *name;
            const char *values[6];
        } constants[] = {{"coil.AccessLevel", {"PUBLIC", "PROTECTED", "PACKAGE", "PRIVATE", "NONE"}},
                         {"coil.data.GenerationType", {"AUTO", "IDENTITY"}},
                         {"coil.data.CascadeType", {"ALL", "PERSIST", "MERGE", "REMOVE"}},
                         {"coil.data.InheritanceType", {"SINGLE_TABLE", "JOINED", "TABLE_PER_CLASS"}},
                         {"coil.data.Direction", {"ASC", "DESC"}},
                         {"coil.data.FetchType", {"LAZY", "EAGER"}},
                         {"coil.data.SqlTypes", {"JSON"}}};
        for (size_t i = 0; i < sizeof constants / sizeof *constants; i++) {
            if (strcmp(k->qualified, constants[i].name) != 0) continue;
            for (size_t v = 0; v < 6 && constants[i].values[v]; v++) {
                add_item(c, IDE_ENUM_CONSTANT, constants[i].values[v], constants[i].values[v], G_MEMBER * 2);
            }
        }
        if (strcmp(k->qualified, "coil.json.JsonProperty") == 0) add_item(c, IDE_ENUM, "Access", "Access", G_CLASS * 2);
        add_members_of(c, k, self_of(a, k), STATIC_MEMBERS, G_MEMBER, 0, false);
        for (size_t i = 0; i < a->world.class_count + a->world.lib_count; i++) {
            ClassSym *x = i < a->world.class_count ? a->world.classes[i] : a->world.libs[i - a->world.class_count];
            const char *label = NULL;
            if (x->outer == k && !x->is_anon && sema_accessible((ClassSym *)c->cls, k, x->decl ? x->decl->modifiers : MOD_PUBLIC)) {
                label = dup_sv(&a->arena, x->name);
            } else if (x->library != LIB_NONE && x->display) {
                size_t len = strlen(k->qualified);
                if (strncmp(x->qualified, k->qualified, len) == 0 && x->qualified[len] == '.') label = x->qualified + len + 1;
            }
            if (label && label[0] && !have_item(c, label, NULL)) add_item(c, class_kind(x), label, label, G_CLASS * 2);
        }
        /* What a class literal can be of. */
        size_t len = strlen(k->qualified);
        /* In annotations, exceptions too: @ExceptionHandler(X.class). */
        bool thrown = where->annotation != NONE && len > 9 && strcmp(k->qualified + len - 9, "Exception") == 0;
        if (sema_class_literal(k) || thrown) add_keyword(c, "class");
        /* Which of two interfaces' defaults: A.super.f() */
        for (size_t i = 0; c->cls && i < c->cls->super_count; i++) {
            if (c->cls->supers[i].cls == k) add_keyword(c, "super");
        }
    } else {
        c->through_value = true;
        add_members_of(c, k, t, ALL_MEMBERS, G_MEMBER, 0, false);
    }
}

/* Locals, the members of this class and those around it, classes, keywords. */
static void add_names(Completer *c, const Where *where, const SemaProbe *hit, const MethodSym *method) {
    Analysis *a = c->an;
    for (size_t i = hit->local_count; i-- > 0;) add_variable(c, hit->locals[i].name, hit->locals[i].type);
    bool is_static = hit->kind != PROBE_NONE ? hit->is_static : method && (method->modifiers & MOD_STATIC);
    unsigned group = G_MEMBER;
    for (const ClassSym *k = c->cls; k; k = k->outer) {
        add_members_of(c, (ClassSym *)k, self_of(a, (ClassSym *)k), is_static ? STATIC_MEMBERS : ALL_MEMBERS, group, 0,
                       false);
        is_static = is_static || (!k->is_inner && !k->is_anon);
    }
    add_classes(c, false);
    add_builtins(c);
    add_tparams(c, method);
    static const char *const values[] = {"new", "true", "false", "null", "switch", NULL};
    add_keywords(c, values);
    bool static_method = hit->kind != PROBE_NONE ? hit->is_static : method && (method->modifiers & MOD_STATIC);
    if (!static_method) {
        add_keyword(c, "this");
        bool has_super = c->cls && c->cls->superclass;
        /* A library class made to be extended counts too. */
        for (size_t i = 0; c->cls && i < c->cls->super_count; i++) has_super = has_super || c->cls->supers[i].cls->lib_extendable;
        if (has_super) add_keyword(c, "super");
    }
    if (where->statement) {
        static const char *const starts[] = {"return", "if", "for", "while", "do", "try", "throw", "var", "final", NULL};
        add_keywords(c, starts);
        if (where->in_loop || where->in_switch) add_keyword(c, "break");
        if (where->in_loop) add_keyword(c, "continue");
        if (where->after_try) add_keyword(c, "catch");
        if (where->after_if) add_keyword(c, "else");
        if (where->switch_body) add_keyword(c, "case"), add_keyword(c, "default");
    }
}

/* What an annotation can be put on. */
typedef enum { ON_CLASS = 1, ON_FIELD = 2, ON_METHOD = 4, ON_PARAM = 8 } Target;

static unsigned annotation_targets(const ClassSym *k) {
    switch (k->library) {
    case LIB_GETTER:
    case LIB_SETTER: return ON_CLASS | ON_FIELD;
    case LIB_LOGGER:
    case LIB_APPLICATION:
    case LIB_COMPONENT:
    case LIB_REST_CONTROLLER:
    case LIB_ADVICE:
    case LIB_ENTITY:
    case LIB_TABLE:
    case LIB_ENTITY_CLASS:
    case LIB_ENABLE_WEB_SECURITY:
    case LIB_ENABLE_METHOD_SECURITY:
    case LIB_CONFIG_PROPERTIES:
    case LIB_IPC_SERVICE:
    case LIB_BOOT_TEST:
    case LIB_ACTIVE_PROFILES: return ON_CLASS;
    case LIB_TEST: return ON_METHOD;
    case LIB_PRIMARY: return ON_CLASS | ON_METHOD;
    case LIB_ROUTE:
    case LIB_CROSS_ORIGIN:
    case LIB_PROFILE:
    case LIB_DISPLAY_NAME:
    case LIB_DISABLED:
    case LIB_TRANSACTIONAL:
    case LIB_RESPONSE_STATUS:
    case LIB_METHOD_SECURITY: return ON_CLASS | ON_METHOD;
    case LIB_BEAN:
    case LIB_POST_CONSTRUCT:
    case LIB_PRE_DESTROY:
    case LIB_SCHEDULED:
    case LIB_ASYNC:
    case LIB_RETRYABLE:
    case LIB_RECOVER:
    case LIB_OVERRIDE:
    case LIB_QUERY:
    case LIB_MODIFYING:
    case LIB_EXCEPTION_HANDLER: return ON_METHOD;
    case LIB_AUTOWIRED: return ON_FIELD | ON_METHOD;
    case LIB_VALUE: return ON_FIELD | ON_PARAM;
    case LIB_QUALIFIER: return ON_FIELD | ON_PARAM | ON_METHOD;
    case LIB_WEB_PARAM:
    case LIB_PARAM:
    case LIB_PAGEABLE_DEFAULT:
    case LIB_AUTH_PRINCIPAL: return ON_PARAM;
    case LIB_CONSTRAINT:
    case LIB_VALID: return ON_FIELD | ON_PARAM | ON_METHOD;
    case LIB_JSON_IGNORE:
    case LIB_JSON_PROPERTY:
    case LIB_JSON_ALIAS: return ON_FIELD | ON_METHOD;
    default: return ON_FIELD;
    }
}

/* What the annotation at token n is on, from what follows. */
static unsigned annotated(const Lexed *l, const Where *where, size_t offset) {
    if (where->open.len && tk(l, where->open.items[where->open.len - 1]) == TOK_LPAREN) return ON_PARAM;
    size_t i = tokens_before(l, offset);
    while (tk(l, i) != TOK_EOF) {
        TokenKind k = tk(l, i);
        if (k == TOK_AT) {
            i += 2;
            while (tk(l, i) == TOK_DOT) i += 2;
            if (tk(l, i) == TOK_LPAREN) {
                size_t depth = 0;
                do {
                    if (tk(l, i) == TOK_LPAREN) depth++;
                    if (tk(l, i) == TOK_RPAREN) depth--;
                    i++;
                } while (depth && tk(l, i) != TOK_EOF);
            }
            continue;
        }
        if (k == TOK_KW_CLASS || k == TOK_KW_INTERFACE || k == TOK_KW_ENUM) return ON_CLASS;
        if (k == TOK_LPAREN) return ON_METHOD;
        if (k == TOK_SEMI || k == TOK_ASSIGN) return ON_FIELD;
        if (k == TOK_LBRACE || k == TOK_RBRACE) break;
        i++;
    }
    return ON_CLASS | ON_FIELD | ON_METHOD;
}

/* `module`, `entry` and `import`, where only those have come before. */
static void add_header(Completer *c, const Lexed *l, const Where *where, const IdeFile *file) {
    Analysis *a = c->an;
    add_keyword(c, "import");
    bool named = false;
    for (size_t i = 0; i < l->tokens.len; i++) named = named || tk(l, i) == TOK_KW_MODULE || tk(l, i) == TOK_KW_ENTRY;
    if (named || where->n) return;
    /* The package is the directory, the class the file's name. */
    const char *slash = strrchr(file->rel_path, '/');
    const char *name = slash ? slash + 1 : file->rel_path;
    StrBuf pkg = {0};
    for (const char *p = file->rel_path; slash && p < slash; p++) sb_append_n(&pkg, *p == '/' ? "." : p, 1);
    const char *package = take(a, &pkg);
    if (!package[0]) {
        add_keyword(c, "module");
        add_keyword(c, "entry");
        return;
    }
    StrBuf b = {0};
    sb_printf(&b, "module %s;", package);
    const char *line = take(a, &b);
    add_item(c, IDE_KEYWORD, line, line, rank_of(c, G_KEYWORD, NULL));
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name) return;
    sb_printf(&b, "entry %s.%.*s;", package, (int)(dot - name), name);
    line = take(a, &b);
    add_item(c, IDE_KEYWORD, line, line, rank_of(c, G_KEYWORD, NULL));
}

/* What each annotation takes, as sema checks it (tests/ide/args.py and
 * args.ide tell when the two disagree). "name:Type"; "a|b" are two names of
 * one argument. */
static const struct {
    const char *annotation, *arguments;
} annotation_arguments[] = {
    {"Get", "value|path:String produces:String"},
    {"Post", "value|path:String produces:String"},
    {"Put", "value|path:String produces:String"},
    {"Delete", "value|path:String produces:String"},
    {"Patch", "value|path:String produces:String"},
    {"RouteMapping", "value|path:String produces:String"},
    {"CrossOrigin", "origins|value:String originPatterns:String methods:String allowedHeaders:String "
                    "exposedHeaders:String allowCredentials:String maxAge:Int"},
    {"PathVariable", "value|name:String"},
    {"RequestParam", "value|name:String required:Boolean defaultValue:String"},
    {"RequestPart", "value|name:String required:Boolean"},
    {"RequestHeader", "value|name:String required:Boolean defaultValue:String"},
    {"RequestBody", "required:Boolean"},
    {"AuthenticationPrincipal", "errorOnInvalidType:Boolean"},
    {"PageableDefault", "size|value:Int page:Int sort:String direction:Direction"},
    {"SortDefault", "sort|value:String direction:Direction"},
    {"Entity", "name:String"},
    {"Table", "name:String uniqueConstraints:UniqueConstraint[] indexes:Index[]"},
    {"Column", "name:String nullable:Boolean unique:Boolean length:Int"},
    {"JoinColumn", "name:String nullable:Boolean unique:Boolean"},
    {"JoinTable", "name:String joinColumns:JoinColumn inverseJoinColumns:JoinColumn "
                  "uniqueConstraints:UniqueConstraint[]"},
    {"Index", "name:String columnList:String unique:Boolean"},
    {"UniqueConstraint", "name:String columnNames:String[]"},
    {"ManyToOne", "fetch:FetchType cascade:CascadeType optional:Boolean"},
    {"OneToOne", "fetch:FetchType cascade:CascadeType optional:Boolean"},
    {"OneToMany", "fetch:FetchType cascade:CascadeType mappedBy:String orphanRemoval:Boolean"},
    {"ManyToMany", "fetch:FetchType cascade:CascadeType mappedBy:String"},
    {"GeneratedValue", "strategy:GenerationType"},
    {"JdbcTypeCode", "value:SqlTypes"},
    {"Inheritance", "strategy:InheritanceType"},
    {"DiscriminatorColumn", "name:String"},
    {"DiscriminatorValue", "value:String"},
    {"AttributeOverride", "name:String column:Column"},
    {"AttributeOverrides", "value:AttributeOverride[]"},
    {"Query", "value:String nativeQuery:Boolean"},
    {"Modifying", "clearAutomatically:Boolean flushAutomatically:Boolean"},
    {"Param", "value:String"},
    {"Transactional", "readOnly:Boolean"},
    {"JsonIgnore", "value:Boolean"},
    {"JsonProperty", "value:String access:JsonProperty.Access"},
    {"JsonAlias", "value:String[]"},
    {"Scheduled", "cron:String fixedRate:Int fixedRateString:String fixedDelay:Int fixedDelayString:String "
                  "initialDelay:Int initialDelayString:String"},
    {"Value", "value:String"},
    {"Qualifier", "value:String"},
    {"Profile", "value:String[]"},
    {"ConfigurationProperties", "value|prefix:String"},
    {"CoilBootTest", "value|properties:String[] args:String[] classes:Class"},
    {"ActiveProfiles", "value:String[]"},
    {"DisplayName", "value:String"},
    {"Disabled", "value:String"},
    {"Bean", "value|name:String"},
    {"EnableMethodSecurity", "prePostEnabled:Boolean securedEnabled:Boolean jsr250Enabled:Boolean"},
    {"PreAuthorize", "value:String"},
    {"PostAuthorize", "value:String"},
    {"Secured", "value:String[]"},
    {"RolesAllowed", "value:String[]"},
    {"ResponseStatus", "value|code:HttpStatus reason:String"},
    {"ExceptionHandler", "value:Class[]"},
    {"NotNull", "message:String"},
    {"Null", "message:String"},
    {"NotBlank", "message:String"},
    {"NotEmpty", "message:String"},
    {"Email", "message:String"},
    {"Positive", "message:String"},
    {"PositiveOrZero", "message:String"},
    {"Negative", "message:String"},
    {"NegativeOrZero", "message:String"},
    {"Past", "message:String"},
    {"PastOrPresent", "message:String"},
    {"Future", "message:String"},
    {"FutureOrPresent", "message:String"},
    {"AssertTrue", "message:String"},
    {"AssertFalse", "message:String"},
    {"Min", "value:Int message:String"},
    {"Max", "value:Int message:String"},
    {"DecimalMin", "value:String message:String inclusive:Boolean"},
    {"DecimalMax", "value:String message:String inclusive:Boolean"},
    {"Size", "min:Int max:Int message:String"},
    {"Digits", "integer:Int fraction:Int message:String"},
    {"Pattern", "regexp:String message:String"},
};

/* In an annotation's parentheses: the names of the arguments it does not have
 * yet, and values. */
static void add_argument(Completer *c, const Lexed *l, const Where *where) {
    Analysis *a = c->an;
    StrView annotation = tok_sv(l, where->annotation - 1);
    const char *takes = NULL;
    for (size_t i = 0; i < sizeof annotation_arguments / sizeof *annotation_arguments; i++) {
        if (sv_eq_cstr(annotation, annotation_arguments[i].annotation)) takes = annotation_arguments[i].arguments;
    }
    /* The arguments given already, before or after the cursor. */
    Vec(StrView) given = {0};
    size_t depth = 0;
    for (size_t i = where->annotation; i < l->tokens.len && tk(l, i) != TOK_EOF; i++) {
        TokenKind k = tk(l, i);
        if (is_open(k)) depth++;
        else if (is_close(k) && !--depth) break;
        else if (depth == 1 && k == TOK_ASSIGN && tk(l, i - 1) == TOK_IDENT) vec_push(&given, tok_sv(l, i - 1));
        if (k == TOK_KW_CLASS && i && tk(l, i - 1) != TOK_DOT) break;
    }
    /* The value being typed is of the argument named before it. */
    StrView current = {"", 0};
    for (size_t i = where->n; i-- > where->annotation;) {
        if (tk(l, i) == TOK_ASSIGN && i && tk(l, i - 1) == TOK_IDENT) {
            current = tok_sv(l, i - 1);
            break;
        }
    }
    const char *value_type = NULL;
    /* Inside @JoinTable, a @JoinColumn has its name alone. */
    for (size_t i = 0; sv_eq_cstr(annotation, "JoinColumn") && i < where->open.len; i++) {
        size_t at = where->open.items[i];
        if (at < where->annotation && tk(l, at) == TOK_LPAREN && tok_is(l, at - 1, "JoinTable")) takes = "name:String";
    }
    for (const char *p = takes; p && *p;) {
        const char *colon = strchr(p, ':'), *end = strchr(p, ' ');
        if (!end) end = p + strlen(p);
        const char *type = arena_strndup(&a->arena, colon + 1, (size_t)(end - colon - 1));
        bool used = false;
        for (const char *n = p; n < colon;) {
            const char *bar = memchr(n, '|', (size_t)(colon - n));
            StrView name = {n, (size_t)((bar ? bar : colon) - n)};
            for (size_t g = 0; g < given.len; g++) used = used || sv_same(given.items[g], name);
            if (sv_same(current, name)) value_type = type;
            n = bar ? bar + 1 : colon;
        }
        for (const char *n = p; where->names_argument && !used && n < colon;) {
            const char *bar = memchr(n, '|', (size_t)(colon - n));
            const char *label = arena_strndup(&a->arena, n, (size_t)((bar ? bar : colon) - n));
            StrBuf ins = {0};
            sb_printf(&ins, "%s = $0", label);
            IdeItem *it = add_item(c, IDE_VARIABLE, label, take(a, &ins), 0);
            it->type = type;
            n = bar ? bar + 1 : colon;
        }
        p = *end ? end + 1 : end;
    }
    size_t given_count = given.len;
    vec_free(&given);

    /* Values: constants, classes for them, true and false. Where a name is
     * expected, only for an annotation that takes a value without one. */
    if (where->names_argument && (given_count || !takes || !(strncmp(takes, "value", 5) == 0 || strstr(takes, "|value")))) {
        return;
    }
    if (value_type && strcmp(value_type, "Boolean") == 0) c->expect = ty_kind(TY_BOOL);
    if (value_type && strcmp(value_type, "Int") == 0) c->expect = ty_kind(TY_INT);
    if (value_type && strcmp(value_type, "String") == 0) c->expect = ty_kind(TY_STRING);
    for (const ClassSym *k = c->cls; k; k = k->outer) {
        for (size_t i = 0; i < k->field_count; i++) {
            if (k->fields[i]->modifiers & MOD_STATIC) add_field(c, k->fields[i], self_of(a, (ClassSym *)k), G_LOCAL);
        }
    }
    add_keyword(c, "true");
    add_keyword(c, "false");
    add_classes(c, false);
}

static IdeCompletions *finish(Completer *c, IdeCompletions *out) {
    out->import_offset = c->import_offset;
    if (c->an) {
        /* The strings live in the analysis: they move to the result. */
        IdeItem *items = arena_alloc(&out->arena, (c->items.len + 1) * sizeof *items);
        for (size_t i = 0; i < c->items.len; i++) {
            IdeItem it = c->items.items[i];
            it.label = arena_strdup(&out->arena, it.label);
            it.insert = arena_strdup(&out->arena, it.insert);
            if (it.params) it.params = arena_strdup(&out->arena, it.params);
            if (it.type) it.type = arena_strdup(&out->arena, it.type);
            if (it.import) it.import = arena_strdup(&out->arena, it.import);
            items[i] = it;
        }
        out->items = items;
        out->count = c->items.len;
    }
    vec_free(&c->items);
    return out;
}

static bool name_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

IdeCompletions *ide_complete(const IdeFile *files, size_t count, size_t file, size_t offset) {
    IdeCompletions *out = xcalloc(1, sizeof *out);
    out->offset = offset;
    if (file >= count) return out;
    if (offset > files[file].len) offset = files[file].len;
    const char *text = files[file].text;
    size_t start = offset, end = offset;
    while (start && name_char(text[start - 1])) start--;
    while (end < files[file].len && name_char(text[end])) end++;
    out->offset = start;
    out->length = end - start;
    if (start < end && text[start] >= '0' && text[start] <= '9') return out;

    Lexed l;
    lex_one(&l, &files[file]);
    Where where = {0};
    if (in_trivia(&l, offset)) goto done;
    where_at(&l, start, &where);
    if (where.kind == CTX_NOTHING) goto done;

    Fix fixes[8];
    size_t nfix = fix_order(&l, &where, offset, end, fixes);
    /* Where nothing is to be probed, the file as it is will do. */
    bool lexical = where.kind == CTX_IMPORT || where.kind == CTX_MODULE || where.kind == CTX_ENTRY ||
                   where.kind == CTX_ANNOTATION || where.kind == CTX_MEMBER_LEVEL || where.kind == CTX_HEADER ||
                   where.kind == CTX_THROWS || where.kind == CTX_OPERATOR || where.kind == CTX_ARGUMENT;
    if (lexical) fixes[0] = FIX_NONE, nfix = 1;

    /* On the heap: what sema returns points into the analysis. */
    Analysis *best = NULL;
    int best_score = -1;
    ProbeSpot spot = {0};
    for (size_t i = 0; i < nfix; i++) {
        StrBuf b = {0};
        repair(&b, &l, &where, offset, PLACEHOLDER, fixes[i]);
        if (where.mref) memcpy(b.data + l.tokens.items[where.n - 1].offset, " .", 2); /* sema probes x.name */
        Analysis *a = xcalloc(1, sizeof *a);
        analyze(a, files, count, NULL, file, b.data, b.len, start);
        sb_free(&b);
        sema_use(&a->world);
        ProbeSpot s = find_spot(a, file, start);
        const SemaProbe *hit = &a->world.hit;
        int score;
        if (lexical) score = 9;
        else if (where.kind == CTX_DOT) score = hit->kind == PROBE_MEMBER ? (hit->type.kind != TY_ERROR ? 9 : 3) : hit->kind != PROBE_NONE ? 1 : 0;
        else if (where.kind == CTX_NAME) score = hit->kind == PROBE_NAME ? 9 : hit->kind != PROBE_NONE ? 3 : s.found ? 2 : 0;
        else if (where.kind == CTX_CASE) score = hit->kind == PROBE_CASE ? 9 : hit->kind == PROBE_MEMBER ? 8 : 0;
        else if (where.kind == CTX_NEW) score = s.found ? (s.expect.kind != TY_ERROR ? 9 : 5) : 0;
        else score = hit->kind == PROBE_TYPE ? 9 : s.found ? 5 : 0;
        if (score > best_score) {
            if (best) analysis_free(best), free(best);
            best = a;
            best_score = score;
            spot = s;
        } else {
            analysis_free(a);
            free(a);
        }
        if (best_score >= 9) break;
    }

    sema_use(&best->world);
    const SemaProbe *hit = &best->world.hit;
    Completer c = {0};
    c.an = best;
    c.file = file;
    c.in_test = files[file].is_test;
    c.expect = spot.expect;
    c.before_paren = end < files[file].len && text[end] == '(';
    c.mref = where.mref;
    c.no_fields = where.kind == CTX_DOT && where.n >= 2 && tk(&l, where.n - 2) == TOK_KW_SUPER;
    import_place(&c, &l);
    ClassSym *cls = NULL;
    if (where.class_name != NONE) cls = class_at(best, file, l.tokens.items[where.class_name].offset);
    c.cls = hit->kind != PROBE_NONE && hit->cls ? hit->cls : spot.cls ? spot.cls : cls;
    const MethodSym *method = spot.method;

    switch (where.kind) {
    case CTX_NOTHING: break;
    case CTX_IMPORT: {
        StrView parts[16];
        size_t n = chain_before(&l, where.n, parts, 16);
        StrBuf b = {0};
        for (size_t i = 0; i < n; i++) {
            if (i) sb_append(&b, ".");
            sb_append_sv(&b, parts[i]);
        }
        add_package(&c, b.data ? b.data : "", true);
        ClassSym *k = n ? find_qualified(best, b.data) : NULL;
        for (size_t i = 0; k && i < best->world.class_count; i++) {
            ClassSym *x = best->world.classes[i];
            if (x->outer != k || x->is_anon) continue;
            const char *label = dup_sv(&best->arena, x->name);
            add_item(&c, class_kind(x), label, label, G_CLASS * 2);
        }
        sb_free(&b);
        break;
    }
    case CTX_MODULE:
    case CTX_ENTRY: {
        /* The whole name, or what is left of it after what is typed. */
        const char *pkg = best->world.files[file].package;
        StrView parts[16];
        size_t n = chain_before(&l, where.n, parts, 16);
        StrBuf typed = {0};
        for (size_t i = 0; i < n; i++) {
            sb_append_sv(&typed, parts[i]);
            sb_append(&typed, ".");
        }
        const char *prefix = take(best, &typed);
        size_t plen = strlen(prefix);
        if (where.kind == CTX_MODULE) {
            if (pkg[0] && strncmp(pkg, prefix, plen) == 0 && pkg[plen]) {
                add_item(&c, IDE_PACKAGE, pkg + plen, pkg + plen, G_MEMBER * 2);
            }
            break;
        }
        CompilationUnit *u = best->files[file].unit;
        for (size_t i = 0; i < u->class_count; i++) {
            if (!u->classes[i].name.len || sv_eq_cstr(u->classes[i].name, PLACEHOLDER)) continue;
            StrBuf b = {0};
            sb_printf(&b, "%s%s", pkg, pkg[0] ? "." : "");
            sb_append_sv(&b, u->classes[i].name);
            const char *full = take(best, &b);
            if (strncmp(full, prefix, plen) != 0) continue;
            add_item(&c, IDE_CLASS, full + plen, full + plen, G_CLASS * 2);
        }
        if (!c.items.len) { /* no class yet: the one the file is named after */
            const char *slash = strrchr(files[file].rel_path, '/');
            const char *name = slash ? slash + 1 : files[file].rel_path, *dot = strrchr(name, '.');
            StrBuf b = {0};
            sb_printf(&b, "%s%s%.*s", pkg, pkg[0] ? "." : "", (int)(dot ? (size_t)(dot - name) : strlen(name)), name);
            const char *full = take(best, &b);
            if (dot != name && strncmp(full, prefix, plen) == 0) add_item(&c, IDE_CLASS, full + plen, full + plen, G_CLASS * 2);
        }
        break;
    }
    case CTX_ANNOTATION: {
        unsigned on = annotated(&l, &where, end);
        add_classes(&c, true);
        for (size_t i = 0; i < c.items.len; i++) {
            IdeItem *it = &c.items.items[i];
            for (size_t k = 0; k < best->world.lib_count; k++) {
                const ClassSym *x = best->world.libs[k];
                if (is_annotation(x) && it->type && sv_eq_cstr(x->name, it->label) && strcmp(package_of(best, x), it->type) == 0) {
                    it->rank = (annotation_targets(x) & on ? 0 : 10) + (it->import ? 1 : 0);
                }
            }
        }
        break;
    }
    case CTX_NEW: {
        const SemaWorld *w = &best->world;
        StrView parts[16];
        size_t n = chain_before(&l, where.n, parts, 16);
        if (n) {
            /* `new Outer.` or `new coil.util.` */
            ClassSym *outer = find_dotted(best, file, c.cls, parts, n);
            StrBuf b = {0};
            for (size_t i = 0; i < n; i++) {
                if (i) sb_append(&b, ".");
                sb_append_sv(&b, parts[i]);
            }
            const char *prefix = take(best, &b);
            for (size_t i = 0; i < w->class_count + w->lib_count; i++) {
                ClassSym *k = i < w->class_count ? w->classes[i] : w->libs[i - w->class_count];
                if (k->is_anon || k->is_enum || k->is_interface || k->is_abstract || !k->name.len) continue;
                if (outer ? k->outer != outer : k->outer || strcmp(package_of(best, k), prefix) != 0) continue;
                const char *label = dup_sv(&best->arena, k->name);
                StrBuf ins = {0};
                sb_printf(&ins, "%s%s", label, c.before_paren ? "" : k->tparam_count ? "<>($0)" : "($0)");
                add_item(&c, IDE_CLASS, label, take(best, &ins), G_CLASS * 2);
            }
            break;
        }
        for (size_t i = 0; i < w->class_count + w->lib_count; i++) {
            ClassSym *k = i < w->class_count ? w->classes[i] : w->libs[i - w->class_count];
            if (k->library != LIB_NONE && k->library != LIB_UTIL) continue;
            if (k->is_enum || k->is_anon || k->static_only) continue;
            /* An interface or abstract class needs a body: a library's
             * interfaces and the classes made to be extended, and a project's
             * where one is expected. */
            bool abstract = k->is_abstract || k->is_interface;
            bool expected = c.expect.kind == TY_OBJECT && c.expect.cls == k;
            if (k->library != LIB_NONE && !(abstract ? k->is_interface || k->lib_extendable : k->ctor_count)) continue;
            if (abstract && k->library == LIB_NONE && !expected) continue;
            const char *suffix = k->tparam_count ? "<>($0)" : "($0)";
            if (abstract) suffix = k->tparam_count ? "<$1>() {$0}" : "() {$0}";
            size_t before = c.items.len;
            add_class(&c, k, class_kind(k), c.before_paren ? "" : suffix);
            if (c.items.len == before) continue;
            IdeItem *it = &c.items.items[before];
            /* A generic class fits by its name: its arguments are inferred. */
            if (expected) it->rank &= ~1u;
            else if (abstract) it->rank += 4;
        }
        if (!c.before_paren) {
            for (size_t i = 0; i < 6; i++) {
                StrBuf b = {0};
                sb_printf(&b, "%s[$0]", builtin_names[i]);
                add_item(&c, IDE_CLASS, builtin_names[i], take(best, &b), G_CLASS * 2 + 1);
            }
        }
        break;
    }
    case CTX_TYPE: {
        add_classes(&c, false);
        /* A supertype is never a builtin or a type parameter; its arguments can be. */
        bool super = false;
        for (size_t i = where.n; i-- > statement_start(&l, where.n);) {
            super = super || tk(&l, i) == TOK_KW_EXTENDS || tk(&l, i) == TOK_KW_IMPLEMENTS;
        }
        if (super && !in_generics(&l, where.n)) break;
        add_builtins(&c);
        add_tparams(&c, method);
        break;
    }
    case CTX_HEADER:
        if (where.can_extend) add_keyword(&c, "extends");
        if (where.can_implement) add_keyword(&c, "implements");
        break;
    case CTX_THROWS: add_keyword(&c, "throws"); break;
    case CTX_OPERATOR: add_keyword(&c, "instanceof"); break;
    case CTX_ARGUMENT: add_argument(&c, &l, &where); break;
    case CTX_MEMBER_LEVEL: {
        if (where.top) add_header(&c, &l, &where, &files[file]);
        if (where.class_name == NONE) {
            static const char *const outside[] = {"public", "abstract", "final", "class", "interface", "enum", "record",
                                                  NULL};
            add_keywords(&c, outside);
            break;
        }
        static const char *const words[] = {"public", "private", "protected", "static", "final", "abstract",
                                            "synchronized", "void", "class", "interface", "enum", "record", NULL};
        add_keywords(&c, words);
        if (c.cls && c.cls->is_interface) add_keyword(&c, "default");
        add_classes(&c, false);
        add_builtins(&c);
        add_tparams(&c, method);
        break;
    }
    case CTX_DOT:
        if (hit->kind == PROBE_TYPE) {
            /* A qualified type name: Map. or coil.util. */
            StrView parts[16];
            size_t n = chain_before(&l, where.n, parts, 16);
            SemaProbe none = {0};
            if (n) add_dot(&c, &l, &where, &none);
            break;
        }
        add_dot(&c, &l, &where, hit);
        break;
    case CTX_CASE: {
        Type sel = hit->kind == PROBE_CASE ? hit->type : ty_kind(TY_ERROR);
        if (sel.kind == TY_OBJECT && sel.cls->is_enum) {
            for (size_t i = 0; i < sel.cls->constant_count; i++) add_field(&c, sel.cls->constants[i], sel, G_LOCAL);
        } else if (hit->kind == PROBE_CASE) {
            add_names(&c, &where, hit, method);
        }
        break;
    }
    case CTX_NAME:
        if (hit->kind == PROBE_TYPE && !where.statement) {
            add_classes(&c, false);
            add_builtins(&c);
            add_tparams(&c, method);
        } else {
            add_names(&c, &where, hit, method);
        }
        break;
    }
    finish(&c, out);
    analysis_free(best);
    free(best);
done:
    vec_free(&where.open);
    lexed_free(&l);
    return out;
}

void ide_free_completions(IdeCompletions *c) {
    if (c) arena_free(&c->arena);
    free(c);
}

/* ---- Signature help ------------------------------------------------------- */

/* The '(' of the innermost call or `new` whose arguments `offset` is in, as a
 * token; NONE. */
static size_t call_paren(const Lexed *l, size_t n) {
    size_t parens = 0, braces = 0;
    for (size_t i = n; i-- > 0;) {
        TokenKind k = tk(l, i);
        if (k == TOK_RPAREN || k == TOK_RBRACKET) parens++;
        else if (k == TOK_RBRACE) braces++;
        else if (k == TOK_LBRACKET && parens) parens--;
        else if (k == TOK_LBRACE) {
            if (braces) {
                braces--;
                continue;
            }
            /* Inside a lambda's or anonymous class's body, or an array's
             * elements: the call is further out. A block ends the search. */
            size_t name;
            TokenKind p = i ? tk(l, i - 1) : TOK_EOF;
            if (p != TOK_ARROW && p != TOK_LPAREN && p != TOK_COMMA && p != TOK_RBRACKET && p != TOK_ASSIGN &&
                !class_brace(l, i, &name)) {
                return NONE;
            }
        } else if (k == TOK_SEMI && !braces && !parens) {
            return NONE;
        } else if (k == TOK_LPAREN) {
            if (parens) {
                parens--;
                continue;
            }
            if (!i) return NONE;
            TokenKind p = tk(l, i - 1);
            if (p == TOK_KW_THIS || p == TOK_KW_SUPER) return i;
            /* name(, Name<...>( */
            size_t j = i - 1;
            if (p == TOK_GT) {
                size_t depth = 0;
                for (; j > 0; j--) {
                    if (tk(l, j) == TOK_GT) depth++;
                    else if (tk(l, j) == TOK_LT && !--depth) break;
                }
                if (!j) continue;
                j--;
            }
            if (tk(l, j) != TOK_IDENT) continue; /* if (, while (, a grouping */
            size_t q = j;
            while (q >= 2 && tk(l, q - 1) == TOK_DOT && tk(l, q - 2) == TOK_IDENT) q -= 2;
            if (q && tk(l, q - 1) == TOK_AT) return NONE; /* an annotation */
            /* A declaration: `Type name(`. */
            if (j && (tk(l, j - 1) == TOK_KW_VOID || tk(l, j - 1) == TOK_IDENT || tk(l, j - 1) == TOK_RBRACKET ||
                      tk(l, j - 1) == TOK_GT) && declaring(l, j)) {
                return NONE;
            }
            return i;
        }
    }
    return NONE;
}

typedef struct {
    size_t paren; /* the offset of the '(' */
    size_t n_tokens;
    const TokenList *tokens;
    Expr *call;
    Callees callees;
} CallFinder;

/* The first '(' at or after `offset`. */
static size_t next_paren(const TokenList *tokens, size_t offset) {
    size_t lo = 0, hi = tokens->len;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (tokens->items[mid].offset < offset) lo = mid + 1;
        else hi = mid;
    }
    for (; lo < tokens->len; lo++) {
        if (tokens->items[lo].kind == TOK_LPAREN) return tokens->items[lo].offset;
    }
    return NONE;
}

static void call_expr(Walker *w, Expr *e, Type expect) {
    (void)expect;
    CallFinder *f = w->ctx;
    if (f->call) return;
    size_t after = NONE;
    if (e->kind == EXPR_CALL) after = e->as.call.callee->span.offset + e->as.call.callee->span.length;
    else if (e->kind == EXPR_NEW) after = e->as.new_obj.type->span.offset + e->as.new_obj.type->span.length;
    if (after == NONE || after > f->paren || next_paren(f->tokens, after) != f->paren) return;
    f->call = e;
    callees_of(w, e, &f->callees);
}

/* An enum constant's arguments are its constructor's. */
static void call_constant(Walker *w, const Decl *d) {
    CallFinder *f = w->ctx;
    if (f->call || d->kind != D_CONSTANT || !d->field) return;
    size_t after = (size_t)(d->name.ptr - w->an->files[w->file].src->text) + d->name.len;
    if (after > f->paren || next_paren(f->tokens, after) != f->paren) return;
    const Member *m = d->field->decl;
    if (!m || !m->init) return;
    f->call = m->init;
    f->callees.recv = self_of(w->an, d->field->owner);
    add_ctors(&f->callees, d->field->owner);
}

/* The top-level commas between the '(' at token `open` and token n. */
static size_t count_commas(const Lexed *l, size_t open, size_t n, bool *any) {
    size_t commas = 0, depth = 0, angle = 0;
    *any = false;
    for (size_t i = open + 1; i < n; i++) {
        TokenKind k = tk(l, i);
        if (is_open(k)) depth++;
        else if (is_close(k) && depth) depth--;
        else if (k == TOK_LT && generic_open(l, i)) angle++;
        else if (k == TOK_GT && angle) angle--;
        else if (k == TOK_COMMA && !depth && !angle) commas++;
        *any = true;
    }
    return commas;
}

IdeSignatures *ide_signatures(const IdeFile *files, size_t count, size_t file, size_t offset) {
    if (file >= count) return NULL;
    if (offset > files[file].len) offset = files[file].len;
    Lexed l;
    lex_one(&l, &files[file]);
    IdeSignatures *out = NULL;
    Where where = {0};
    size_t n = tokens_before(&l, offset);
    size_t open = call_paren(&l, n);
    if (open == NONE) goto done;
    open_brackets(&l, n, &where.open);
    where.n = n;
    where.kind = CTX_NAME;
    size_t paren = l.tokens.items[open].offset;
    TokenKind prev = tk(&l, n - 1);
    /* An argument that is not typed yet gets a placeholder. */
    const char *fill = prev == TOK_COMMA || prev == TOK_DOT ? PLACEHOLDER : "";

    Fix order[] = {FIX_NONE, FIX_CLOSE, FIX_CUT};
    for (size_t i = 0; i < 4 && !out; i++) {
        StrBuf b = {0};
        const char *insert = i == 0 ? "" : fill;
        repair(&b, &l, &where, offset, insert, order[i == 0 ? 0 : i - 1]);
        Analysis a;
        analyze(&a, files, count, NULL, file, b.data, b.len, NONE);
        sb_free(&b);
        sema_use(&a.world);
        CallFinder f = {0};
        f.paren = paren;
        f.tokens = &a.files[file].tokens;
        Walker w = {0};
        w.an = &a;
        w.file = file;
        w.ctx = &f;
        w.expr = call_expr;
        w.decl = call_constant;
        walk_file(&w);
        if (f.call && f.callees.list.len) {
            Methods *ms = &f.callees.list;
            bool any;
            size_t commas = count_commas(&l, open, n, &any);
            /* The cursor may be inside a literal that is the first argument. */
            if (n < l.tokens.len && l.tokens.items[n].offset < offset) any = true;
            size_t given = any ? commas + 1 : 0;
            const ExprList *args = f.call->kind == EXPR_CALL ? &f.call->as.call.args : &f.call->as.new_obj.args;
            out = xcalloc(1, sizeof *out);
            IdeSignature *items = arena_alloc(&out->arena, ms->len * sizeof *items);
            int best = -1000000;
            for (size_t k = 0; k < ms->len; k++) {
                MethodSym *m = ms->items[k];
                StrBuf label = {0};
                IdeParam *params = arena_alloc(&out->arena, (m->param_count + 1) * sizeof *params);
                method_text(&a, &label, m, f.callees.recv, f.callees.margs, params);
                items[k].label = arena_strdup(&out->arena, label.data ? label.data : "");
                items[k].params = params;
                items[k].param_count = m->param_count;
                sb_free(&label);
                /* How well it takes the arguments so far. */
                int score = 0;
                bool room = m->param_count >= given || m->varargs || m->variadic;
                if (room) score += 1000;
                for (size_t x = 0; x < args->count && x < given; x++) {
                    Type at = args->items[x]->type;
                    if (at.kind == TY_ERROR || at.kind == TY_LAMBDA) continue;
                    Type pt = ty_kind(TY_ERROR);
                    if (m->varargs && x + 1 >= m->param_count) {
                        Type list = param_type(&f.callees, m, m->param_count - 1);
                        if (list.nargs) pt = list.args[0];
                    } else if (x < m->param_count) {
                        pt = param_type(&f.callees, m, x);
                    }
                    if (pt.kind != TY_ERROR) score += sema_assignable(at, pt) ? 10 : -100;
                }
                score -= (int)(m->param_count > given ? m->param_count - given : given - m->param_count);
                if (score > best) {
                    best = score;
                    out->active = k;
                }
            }
            out->items = items;
            out->count = ms->len;
            out->active_param = commas;
            const MethodSym *m = ms->items[out->active];
            if (m->varargs && m->param_count && commas >= m->param_count) out->active_param = m->param_count - 1;
        }
        vec_free(&f.callees.list);
        analysis_free(&a);
    }
done:
    vec_free(&where.open);
    lexed_free(&l);
    return out;
}

void ide_free_signatures(IdeSignatures *s) {
    if (s) arena_free(&s->arena);
    free(s);
}

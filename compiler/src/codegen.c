#include "coil/codegen.h"

#include "coil/json.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    StrBuf *out;
    const SourceFile *src; /* file of the code being emitted (messages) */
    bool web;              /* classes get coil_json (coil.web) */
    const char *self;      /* "this", or "coil_self" inside a lambda */
    const ClassSym *cls;   /* the class whose code is being emitted */
} Gen;

static const char *self_of(const Gen *g) { return g->self ? g->self : "this"; }

/* ---- Identifiers ---------------------------------------------------------- */

/* C++ keywords and macros from the standard headers the runtime includes.
 * A user identifier that matches gets a trailing '_'. */
static const char *const reserved[] = {
    "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "bool", "break",
    "case", "catch", "char", "char8_t", "char16_t", "char32_t", "class", "compl", "concept",
    "const", "consteval", "constexpr", "constinit", "const_cast", "continue", "co_await",
    "co_return", "co_yield", "decltype", "default", "delete", "do", "double", "dynamic_cast",
    "else", "enum", "explicit", "export", "extern", "false", "float", "for", "friend", "goto",
    "if", "inline", "int", "long", "mutable", "namespace", "new", "noexcept", "not", "not_eq",
    "nullptr", "operator", "or", "or_eq", "private", "protected", "public", "register",
    "reinterpret_cast", "requires", "return", "short", "signed", "sizeof", "static",
    "static_assert", "static_cast", "struct", "switch", "template", "this", "thread_local",
    "throw", "true", "try", "typedef", "typeid", "typename", "union", "unsigned", "using",
    "virtual", "void", "volatile", "wchar_t", "while", "xor", "xor_eq", "final", "override",
    "import", "module",
    /* macros */
    "NULL", "EOF", "BUFSIZ", "FILENAME_MAX", "FOPEN_MAX", "L_tmpnam", "TMP_MAX", "SEEK_SET",
    "SEEK_CUR", "SEEK_END", "EXIT_SUCCESS", "EXIT_FAILURE", "RAND_MAX", "MB_CUR_MAX",
    "CLOCKS_PER_SEC", "SIGINT", "SIGTERM", "SIGABRT", "SIGFPE", "SIGILL", "SIGSEGV", "SIG_DFL",
    "SIG_IGN", "SIG_ERR", "errno", "stdin", "stdout", "stderr", "assert", "offsetof", "setjmp",
    "va_start", "va_end", "va_arg", "va_copy", "major", "minor", "makedev", "unix", "linux",
    "INT8_MIN", "INT8_MAX", "INT16_MIN", "INT16_MAX", "INT32_MIN", "INT32_MAX", "INT64_MIN",
    "INT64_MAX", "UINT8_MAX", "UINT16_MAX", "UINT32_MAX", "UINT64_MAX", "SIZE_MAX", "INTMAX_MAX",
    "INTMAX_MIN", "UINTMAX_MAX", "INTPTR_MAX", "INTPTR_MIN", "UINTPTR_MAX", "PTRDIFF_MAX",
    "PTRDIFF_MIN", "CHAR_BIT", "INT_MAX", "INT_MIN", "LONG_MAX", "LONG_MIN", "EDOM", "ERANGE",
    "EILSEQ",
    /* <windows.h> */
    "near", "far", "small", "hyper", "pascal", "cdecl", "interface", "IN", "OUT", "OPTIONAL", "TRUE", "FALSE",
    "CONST", "VOID", "STRICT", "ERROR", "NO_ERROR", "INFINITE", "IGNORE", "CALLBACK", "WINAPI", "MAX_PATH", /* not DELETE: web.hpp undefines it */
    "ABSOLUTE", "RELATIVE", "TRANSPARENT", "OPAQUE", "ALTERNATE", "WINDING", "DIFFERENCE",
};

static void emit_ident(Gen *g, StrView name) {
    bool escape = false;
    for (size_t i = 0; i < sizeof reserved / sizeof reserved[0] && !escape; i++) {
        escape = sv_eq_cstr(name, reserved[i]);
    }
    /* Identifiers with "__" or a leading "_X" are reserved in C++. */
    bool underscore = (name.len > 1 && name.ptr[0] == '_' && name.ptr[1] >= 'A' && name.ptr[1] <= 'Z');
    for (size_t i = 0; i + 1 < name.len; i++) {
        if (name.ptr[i] == '_' && name.ptr[i + 1] == '_') underscore = true;
    }
    /* "coil_" names belong to generated members (coil_new1, coil_str, ...). */
    if (name.len >= 5 && memcmp(name.ptr, "coil_", 5) == 0) underscore = true;
    if (underscore) sb_append(g->out, "u");
    sb_append_sv(g->out, name);
    if (escape) sb_append(g->out, "_");
}

static void emit_ident_cstr(Gen *g, const char *s, size_t len) {
    StrView v = {s, len};
    emit_ident(g, v);
}

/* ::coil_user::a::b */
static void emit_namespace(Gen *g, const char *package) {
    sb_append(g->out, "::coil_user");
    const char *p = package;
    while (*p) {
        const char *dot = strchr(p, '.');
        size_t n = dot ? (size_t)(dot - p) : strlen(p);
        sb_append(g->out, "::");
        emit_ident_cstr(g, p, n);
        p += n + (dot ? 1 : 0);
    }
}

/* A project class's C++ name: a nested class is flattened into its
 * package's namespace (Outer_coiln_Inner). */
static void emit_cls_ident(Gen *g, const ClassSym *c) {
    if (c->flat) {
        sb_append(g->out, c->flat);
    } else {
        emit_ident(g, c->name);
    }
}

/* A class's name at run time (toString(), messages): coil.lang's exception
 * classes go by their simple name, as the runtime's own messages do. */
static const char *shown_name(const ClassSym *c) { return c->prelude ? c->display : c->binary ? c->binary : c->qualified; }

static void emit_class_name(Gen *g, const ClassSym *c) {
    if (c->cpp_name) {
        sb_append(g->out, c->cpp_name);
        return;
    }
    emit_namespace(g, c->package);
    sb_append(g->out, "::");
    emit_cls_ident(g, c);
}

/* Opens "namespace coil_user::a::b {" (C++17 nested namespace). */
static void open_namespace(Gen *g, const char *package) {
    sb_append(g->out, "namespace ");
    StrBuf ns = {0};
    Gen tmp = {&ns, NULL, false, NULL, NULL};
    emit_namespace(&tmp, package);
    sb_append(g->out, ns.data + 2); /* drop the leading "::" */
    sb_free(&ns);
    sb_append(g->out, " {\n");
}

/* The plain C++ type of a value. */
static void emit_type(Gen *g, Type t) {
    switch (t.kind) {
    case TY_VOID: sb_append(g->out, "void"); break;
    case TY_BOOL: sb_append(g->out, "::coil::Boolean"); break;
    case TY_INT: sb_append(g->out, "::coil::Int"); break;
    case TY_FLOAT: sb_append(g->out, "::coil::Float"); break;
    case TY_DOUBLE: sb_append(g->out, "::coil::Double"); break;
    case TY_CHAR: sb_append(g->out, "::coil::Char"); break;
    case TY_STRING: sb_append(g->out, "::coil::String"); break;
    case TY_OBJECT:
    case TY_CLASS:
        emit_class_name(g, t.cls);
        if (t.nargs) {
            /* ::coil::util::Map<::coil::String, ::coil::Int> */
            sb_append(g->out, "<");
            for (unsigned i = 0; i < t.nargs; i++) {
                if (i) sb_append(g->out, ", ");
                emit_type(g, t.args[i]);
            }
            sb_append(g->out, ">");
        }
        break;
    case TY_PARAM:
        /* coil_tp_T: a class's type parameter; coil_mp_U: a method's. */
        if (t.meth) {
            sb_printf(g->out, "coil_mp_%s", t.meth->tparams[t.param]);
        } else if (t.cls && t.cls->library == LIB_NONE) {
            sb_printf(g->out, "coil_tp_%s", t.cls->tparams[t.param]);
        } else {
            sb_append(g->out, "::coil::Any"); /* an unbound library parameter (unused) */
        }
        break;
    case TY_NULL:
    case TY_LAMBDA:
    case TY_ERROR: sb_append(g->out, "/*error*/ void"); break;
    }
}

/* template <class coil_tp_K, class coil_tp_V> */
static void emit_class_template(Gen *g, const ClassSym *c) {
    if (!c->tparam_count) return;
    sb_append(g->out, "template <");
    for (unsigned i = 0; i < c->tparam_count; i++) sb_printf(g->out, "%sclass coil_tp_%s", i ? ", " : "", c->tparams[i]);
    sb_append(g->out, ">\n");
}

static void emit_method_template(Gen *g, const MethodSym *m) {
    if (!m->tparam_count) return;
    sb_append(g->out, "template <");
    for (unsigned i = 0; i < m->tparam_count; i++) sb_printf(g->out, "%sclass coil_mp_%s", i ? ", " : "", m->tparams[i]);
    sb_append(g->out, "> ");
}

/* Box<coil_tp_T>: a class as named inside its namespace. */
static void emit_self_type(Gen *g, const ClassSym *c) {
    emit_cls_ident(g, c);
    if (!c->tparam_count) return;
    sb_append(g->out, "<");
    for (unsigned i = 0; i < c->tparam_count; i++) sb_printf(g->out, "%scoil_tp_%s", i ? ", " : "", c->tparams[i]);
    sb_append(g->out, ">");
}

/* m<A, B> for a call of a generic method. */
static void emit_margs(Gen *g, const MethodSym *m, const Type *margs) {
    if (!m->tparam_count || !margs) return;
    sb_append(g->out, "<");
    for (unsigned i = 0; i < m->tparam_count; i++) {
        if (i) sb_append(g->out, ", ");
        emit_type(g, margs[i]);
    }
    sb_append(g->out, ">");
}

/* The C++ type of a variable, field, parameter or return value: every Coil
 * value may be null, so all storage is Nullable<T> (void stays void). */
static void emit_storage_type(Gen *g, Type t) {
    if (t.kind == TY_VOID) {
        sb_append(g->out, "void");
        return;
    }
    sb_append(g->out, "::coil::Nullable<");
    emit_type(g, t);
    sb_append(g->out, ">");
}

static void indent(Gen *g, int depth) {
    for (int i = 0; i < depth; i++) sb_append(g->out, "    ");
}

/* C++ name of a method: overloads get distinct names (name_ovl1, name_ovl2,
 * ...), so C++ never has to redo Coil's overload resolution. */
static void emit_method_name(Gen *g, const MethodSym *m) {
    emit_ident(g, m->name);
    if (m->overload) sb_printf(g->out, "_ovl%u", m->overload);
}

/* ---- Expressions ---------------------------------------------------------- */
/* Three ways to emit an expression:
 *   emit_expr   as computed: storage reads stay Nullable<T>, operators give T
 *   emit_value  a plain T, unwrapping storage (NullPointerException if null)
 *   emit_any    for places that accept null (concat, ==, log args, stores):
 *               like emit_expr, with the null literal as ::coil::null */

static void emit_expr(Gen *g, const Expr *e);
static void emit_call(Gen *g, const Expr *e);
static void emit_new(Gen *g, const Expr *e);
static void emit_binary(Gen *g, const Expr *e);

static bool is_builtin_type(Type t);

/* (Double) i, (Int) d, (Char) n: a conversion between numbers. */
static bool is_numeric_cast(const Expr *e) {
    Type from = e->as.cast.operand->type, to = e->type;
    return is_builtin_type(from) && is_builtin_type(to) && from.kind != TY_STRING && to.kind != TY_STRING &&
           from.kind != TY_BOOL && to.kind != TY_BOOL;
}

/* Does emit_expr produce a Nullable<T> rather than a plain T? */
static bool is_stored(const Expr *e) {
    switch (e->kind) {
    case EXPR_NAME:
    case EXPR_MEMBER:
        if (e->ref == REF_LOCAL) return true;
        return e->ref == REF_FIELD && !e->sym.field->is_logger;
    case EXPR_CALL: {
        const MethodSym *m = e->as.call.callee->sym.method;
        return m->owner->library != LIB_LOGGER && m->ret.kind != TY_VOID && m->kind != MK_EQUALS;
    }
    case EXPR_ASSIGN:
    case EXPR_INDEX: return true;
    case EXPR_CAST: return !is_numeric_cast(e);
    case EXPR_COND:
    case EXPR_SWITCH: return e->type.kind != TY_NULL;
    default: return false;
    }
}

/* The expression's Coil source text as a C++ string literal (for messages). */
static void emit_source_text(Gen *g, Span sp) {
    const char *s = g->src->text + sp.offset;
    size_t n = sp.length > 60 ? 57 : sp.length;
    sb_append(g->out, "\"");
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') {
            char esc[2] = {'\\', (char)c};
            sb_append_n(g->out, esc, 2);
        } else if (c < 0x20 || c == 0x7F) {
            sb_append(g->out, " ");
        } else if (c == '?') {
            sb_append(g->out, "\\?"); /* never form a trigraph */
        } else {
            sb_append_n(g->out, (const char *)&c, 1);
        }
    }
    if (n < sp.length) sb_append(g->out, "...");
    sb_append(g->out, "\"");
}

static void emit_value(Gen *g, const Expr *e) {
    if (e->kind == EXPR_CAST && !is_numeric_cast(e)) {
        /* The object itself, as the cast type (NullPointerException if null). */
        sb_append(g->out, "::coil::rt::cast_ref<");
        emit_type(g, e->type);
        sb_append(g->out, ">(");
        emit_expr(g, e->as.cast.operand);
        sb_append(g->out, ", ");
        emit_source_text(g, e->span);
        sb_append(g->out, ", \"");
        sb_append(g->out, type_name(e->type));
        sb_append(g->out, "\")");
        return;
    }
    if (!is_stored(e)) {
        emit_expr(g, e);
        return;
    }
    sb_append(g->out, "(");
    emit_expr(g, e);
    sb_append(g->out, ").get(");
    emit_source_text(g, e->span);
    sb_append(g->out, ")");
}

static void emit_any(Gen *g, const Expr *e) { emit_expr(g, e); }

/* Set while emitting a shared bean's handle (::coil::Shared) rather than the bean. */
static bool raw_shared;

static bool is_shared_field(const FieldSym *f) { return f->autowired || f->shared; }

/* A field's C++ name; renamed when a generated getter (Lombok's isActive()
 * for a Boolean field named isActive) has the same name. */
static void emit_field_name(Gen *g, const FieldSym *f) {
    emit_ident(g, f->name);
    if (f->renamed) sb_append(g->out, "_coilfield");
}

/* A field, read through `object` (NULL: this object). Reading an instance
 * field through a null object throws NullPointerException. */
static void emit_field_ref(Gen *g, const FieldSym *f, const Expr *object) {
    bool is_member = !(f->modifiers & MOD_STATIC);
    if (!is_member) {
        emit_class_name(g, f->owner);
        sb_append(g->out, "::");
    } else if (object && object->kind == EXPR_THIS && !object->outer) {
        sb_printf(g->out, "%s->", self_of(g));
    } else if (object) {
        emit_value(g, object);
        sb_append(g->out, ".");
    } else {
        sb_printf(g->out, "%s->", self_of(g));
    }
    if (is_member && f->owner->is_throwable) {
        /* Another superclass may have a (private) field of that name. */
        emit_class_name(g, f->owner);
        sb_append(g->out, "::");
    }
    emit_field_name(g, f);
    if (is_shared_field(f) && !raw_shared) sb_append(g->out, ".ref()"); /* the container's shared bean */
}

/* "..." Coil string literal -> ::coil::String("...", byte_count). */
static void emit_string(Gen *g, StrView lit) {
    sb_append(g->out, "::coil::String(\"");
    size_t bytes = 0;
    for (size_t i = 1; i + 1 < lit.len; i++) {
        char c = lit.ptr[i];
        if (c == '\\') {
            char n = lit.ptr[++i];
            if (n == '0') {
                sb_append(g->out, "\\000"); /* a following digit must not extend it */
            } else {
                char esc[2] = {'\\', n};
                sb_append_n(g->out, esc, 2);
            }
        } else if (c == '?') {
            sb_append(g->out, "\\?");
        } else {
            sb_append_n(g->out, &c, 1);
        }
        bytes++;
    }
    sb_printf(g->out, "\", %zu)", bytes);
}

static bool is_builtin_type(Type t) {
    return t.kind == TY_BOOL || t.kind == TY_INT || t.kind == TY_FLOAT || t.kind == TY_DOUBLE ||
           t.kind == TY_CHAR || t.kind == TY_STRING;
}

/* Call arguments. In a varargs call the trailing ones are collected into a
 * List: f(1, ::coil::util::List<::coil::Int>::coil_of(2, 3)). Library
 * methods are overloaded in C++ too (Math.abs(Int) / abs(Double)), so an
 * argument for a builtin-typed parameter is converted to exactly that type,
 * and C++ picks the overload sema chose. `recv`, if given, comes first: the
 * receiver of a builtin type's method ("s".length() -> length("s")). */
/* A value for a ::coil::Shared<T>: the same bean when `v` is one (a shared
 * parameter or field), else a copy of it that the handle owns. */
static void emit_shared_value(Gen *g, Type t, const Expr *v) {
    sb_append(g->out, "::coil::Shared<");
    emit_type(g, t);
    sb_append(g->out, ">(");
    bool handle = (v->kind == EXPR_NAME && v->ref == REF_LOCAL && v->shared) ||
                  ((v->kind == EXPR_NAME || v->kind == EXPR_MEMBER) && v->ref == REF_FIELD &&
                   is_shared_field(v->sym.field) &&
                   (v->kind == EXPR_NAME || (v->as.member.object->kind == EXPR_THIS && !v->as.member.object->outer)));
    if (v->kind == EXPR_THIS && !v->outer && g->cls && (g->cls->is_component || g->cls->is_application)) {
        sb_append(g->out, "::coil::Shared<");
        emit_type(g, t);
        sb_append(g->out, ">::borrow(");
        sb_printf(g->out, "%s))", self_of(g));
        return;
    }
    bool saved = raw_shared;
    raw_shared = handle;
    emit_any(g, v);
    raw_shared = saved;
    sb_append(g->out, ")");
}

static void emit_args_with(Gen *g, const Expr *e, const ExprList *args, const Expr *recv) {
    const MethodSym *m = e->kind == EXPR_CALL ? e->as.call.callee->sym.method : e->sym.method;
    bool library = m && m->owner->library != LIB_NONE && m->owner->library != LIB_LOGGER;
    sb_append(g->out, "(");
    if (recv) {
        if (e->kind == EXPR_NEW) sb_append(g->out, "&"); /* the object an inner object keeps */
        emit_value(g, recv);
        if (args->count) sb_append(g->out, ", ");
    }
    size_t fixed = e->packed ? e->pack_from : args->count;
    for (size_t i = 0; i < fixed; i++) {
        if (i) sb_append(g->out, ", ");
        if (m && m->shared_params && i < m->param_count && m->shared_params[i]) {
            emit_shared_value(g, m->params[i], args->items[i]);
        } else if (library && i < m->param_count && is_builtin_type(m->params[i])) {
            emit_storage_type(g, m->params[i]);
            sb_append(g->out, "(");
            emit_any(g, args->items[i]);
            sb_append(g->out, ")");
        } else {
            emit_any(g, args->items[i]);
        }
    }
    if (e->packed) {
        if (fixed) sb_append(g->out, ", ");
        emit_type(g, e->pack);
        sb_append(g->out, "::coil_of(");
        for (size_t i = fixed; i < args->count; i++) {
            if (i > fixed) sb_append(g->out, ", ");
            emit_any(g, args->items[i]);
        }
        sb_append(g->out, ")");
    }
    sb_append(g->out, ")");
}

static void emit_args(Gen *g, const Expr *e, const ExprList *args) { emit_args_with(g, e, args, NULL); }

/* The receiver of an instance call, as a plain object. */
static void emit_receiver(Gen *g, const Expr *callee) {
    if (callee->kind == EXPR_NAME) {
        sb_printf(g->out, "(*%s)", self_of(g));
    } else {
        emit_value(g, callee->as.member.object);
    }
}

static void emit_static_owner(Gen *g, const ClassSym *c, const Type *args, unsigned nargs);

static void emit_call_plain(Gen *g, const Expr *e) {
    const Expr *callee = e->as.call.callee;
    const MethodSym *m = callee->sym.method;
    if (callee->kind == EXPR_THIS) {
        /* this(...): run the other constructor on this object */
        sb_printf(g->out, "this->coil_init%u", m->overload);
        emit_args(g, e, &e->as.call.args);
        return;
    }
    if (callee->kind == EXPR_SUPER) {
        /* super(...): the superclass's constructor, on this object */
        sb_append(g->out, "this->");
        emit_type(g, g->cls->supers[callee->as.super_.index]);
        sb_printf(g->out, "::coil_init%u", m->overload);
        emit_args(g, e, &e->as.call.args);
        return;
    }
    if (m->kind == MK_EQUALS) {
        /* The receiver's equals(Object): its own, or identity. Neither side is copied. */
        sb_append(g->out, "::coil::rt::obj_equals(");
        emit_receiver(g, callee);
        sb_append(g->out, ", ");
        emit_any(g, e->as.call.args.items[0]);
        sb_append(g->out, ").unchecked()");
        return;
    }
    if (m->owner->library == LIB_UTIL && m->owner->cpp_name && strcmp(m->owner->cpp_name, "::coil::Any") == 0) {
        /* Object's methods, on an Object, an interface or a type parameter. */
        if (e->super_call) {
            /* super.toString() etc. in a class without a superclass: Object's own. */
            if (sv_eq_cstr(m->name, "toString")) {
                sb_printf(g->out, "::coil::Nullable<::coil::String>(::coil::rt::concat(::coil::String(\"%s@\"), "
                                  "::coil::rt::hex(static_cast<::coil::Int>(%s->identity()))))",
                          shown_name(g->cls), self_of(g));
            } else if (sv_eq_cstr(m->name, "hashCode")) {
                sb_printf(g->out, "::coil::Nullable<::coil::Int>(static_cast<::coil::Int>(%s->identity()))", self_of(g));
            } else {
                sb_printf(g->out, "::coil::Nullable<::coil::Boolean>(::coil::rt::view(");
                emit_any(g, e->as.call.args.items[0]);
                sb_printf(g->out, ").object() == static_cast<const void *>(static_cast<const ::coil::Object *>(%s)))",
                          self_of(g));
            }
            return;
        }
        sb_printf(g->out, "::coil::rt::obj_%s(", sv_eq_cstr(m->name, "toString") ? "to_string"
                                                 : sv_eq_cstr(m->name, "hashCode") ? "hash_code" : "equals");
        emit_receiver(g, callee);
        if (e->as.call.args.count) {
            sb_append(g->out, ", ");
            emit_any(g, e->as.call.args.items[0]);
        }
        sb_append(g->out, ")");
        return;
    }
    if (m->owner->library == LIB_BUILTIN && !(m->modifiers & MOD_STATIC)) {
        /* "s".length() -> ::coil::lang::StringOps::length("s") */
        emit_class_name(g, m->owner);
        sb_append(g->out, "::");
        emit_method_name(g, m);
        emit_args_with(g, e, &e->as.call.args, callee->as.member.object);
        return;
    }
    if (m->owner->cpp_name && strcmp(m->owner->cpp_name, "::coil::lang::Comparable") == 0 &&
        callee->kind == EXPR_MEMBER && callee->as.member.object->type.kind == TY_PARAM) {
        /* T extends Comparable<T>: T may be a builtin (Int, String, ...). */
        sb_append(g->out, "::coil::rt::comparable_compare(");
        emit_value(g, callee->as.member.object);
        sb_append(g->out, ", ");
        emit_any(g, e->as.call.args.items[0]);
        sb_append(g->out, ")");
        return;
    }
    bool generic = m->tparam_count && e->margs;
    if (m->modifiers & MOD_STATIC) {
        if (e->inst.kind == TY_OBJECT) {
            emit_static_owner(g, e->inst.cls, e->inst.args, e->inst.nargs); /* List<::coil::Int>::of */
        } else if (m->owner->tparam_count && m->owner->library == LIB_NONE) {
            emit_static_owner(g, m->owner, NULL, 0);
        } else {
            emit_class_name(g, m->owner);
        }
        sb_append(g->out, generic ? "::template " : "::");
    } else if (e->super_call) {
        /* super.m(): the superclass's method, without dynamic dispatch. */
        sb_printf(g->out, "%s->", self_of(g));
        emit_type(g, callee->as.member.object->type);
        sb_append(g->out, generic ? "::template " : "::");
    } else if (callee->kind == EXPR_NAME) {
        sb_printf(g->out, "%s->%s", self_of(g), generic ? "template " : "");
    } else {
        emit_value(g, callee->as.member.object);
        sb_append(g->out, generic ? ".template " : ".");
    }
    emit_method_name(g, m);
    emit_margs(g, m, e->margs);
    emit_args(g, e, &e->as.call.args);
}

/* A generic project class's static members: any instantiation has them
 * (static members cannot use the type parameters), so unknown arguments
 * become Object. */
static void emit_static_owner(Gen *g, const ClassSym *c, const Type *args, unsigned nargs) {
    emit_class_name(g, c);
    if (!c->tparam_count) return;
    sb_append(g->out, "<");
    for (unsigned i = 0; i < c->tparam_count; i++) {
        if (i) sb_append(g->out, ", ");
        if (i < nargs && args[i].kind != TY_ERROR) emit_type(g, args[i]);
        else sb_append(g->out, "::coil::Any");
    }
    sb_append(g->out, ">");
}

static const char *int_helper(TokenKind op) {
    switch (op) {
    case TOK_PLUS: return "::coil::rt::iadd";
    case TOK_MINUS: return "::coil::rt::isub";
    case TOK_STAR: return "::coil::rt::imul";
    case TOK_SLASH: return "::coil::rt::idiv";
    case TOK_PERCENT: return "::coil::rt::irem";
    case TOK_SHL: return "::coil::rt::ishl";
    case TOK_SHR: return "::coil::rt::ishr";
    case TOK_USHR: return "::coil::rt::iushr";
    default: return NULL;
    }
}

static const char *op_text(TokenKind op) {
    switch (op) {
    case TOK_PLUS: return "+";
    case TOK_MINUS: return "-";
    case TOK_STAR: return "*";
    case TOK_SLASH: return "/";
    case TOK_PERCENT: return "%";
    case TOK_LT: return "<";
    case TOK_GT: return ">";
    case TOK_LE: return "<=";
    case TOK_GE: return ">=";
    case TOK_EQ: return "==";
    case TOK_NE: return "!=";
    case TOK_AND_AND: return "&&";
    case TOK_OR_OR: return "||";
    case TOK_BANG: return "!";
    case TOK_AMP: return "&";
    case TOK_PIPE: return "|";
    case TOK_CARET: return "^";
    default: return "?";
    }
}

static void emit_binary_plain(Gen *g, const Expr *e) {
    TokenKind op = e->as.binary.op;
    const Expr *l = e->as.binary.lhs, *r = e->as.binary.rhs;
    if ((op == TOK_EQ || op == TOK_NE) && l->type.kind == TY_OBJECT && l->type.cls->is_enum &&
        r->type.kind == TY_OBJECT && r->type.cls->is_enum) {
        /* The same constant (a copy of one is that constant). */
        sb_append(g->out, op == TOK_NE ? "!::coil::rt::enum_eq(" : "::coil::rt::enum_eq(");
        emit_any(g, l);
        sb_append(g->out, ", ");
        emit_any(g, r);
        sb_append(g->out, ")");
        return;
    }
    if (op == TOK_EQ || op == TOK_NE) {
        sb_append(g->out, op == TOK_NE ? "!::coil::rt::eq(" : "::coil::rt::eq(");
        emit_any(g, l);
        sb_append(g->out, ", ");
        emit_any(g, r);
        sb_append(g->out, ")");
        return;
    }
    if (op == TOK_PLUS && e->type.kind == TY_STRING) {
        sb_append(g->out, "::coil::rt::concat(");
        emit_any(g, l);
        sb_append(g->out, ", ");
        emit_any(g, r);
        sb_append(g->out, ")");
        return;
    }
    if (e->type.kind == TY_BOOL && (op == TOK_AMP || op == TOK_PIPE || op == TOK_CARET)) {
        /* Both sides are evaluated (emit_binary orders them). */
        sb_append(g->out, "::coil::Boolean((static_cast<int>(");
        emit_value(g, l);
        sb_printf(g->out, ") %s static_cast<int>(", op_text(op));
        emit_value(g, r);
        sb_append(g->out, ")) != 0)");
        return;
    }
    const char *helper = e->type.kind == TY_INT ? int_helper(op) : NULL;
    if (helper) {
        sb_printf(g->out, "%s(", helper);
        emit_value(g, l);
        sb_append(g->out, ", ");
        emit_value(g, r);
        sb_append(g->out, ")");
        return;
    }
    sb_append(g->out, "(");
    emit_value(g, l);
    sb_printf(g->out, " %s ", op_text(op));
    emit_value(g, r);
    sb_append(g->out, ")");
}

/* ---- Evaluation order -------------------------------------------------------
 * Java evaluates operands left to right; C++ leaves the order of function
 * arguments (and of most operators' operands) unspecified. When it can
 * matter -- an operand with side effects next to another non-constant one --
 * the operands are first evaluated into temporaries, in order, inside an
 * immediately invoked lambda:
 *   [&]() { auto &&coil_t1 = recv; auto coil_t2 = f(); auto coil_t3 = x;
 *           return coil_t1.get("recv").m(coil_t2, coil_t3); }()
 * Receivers are bound by reference (the call may change them); other
 * operands are copied, which is what passing them does anyway. */

typedef struct {
    const Expr *e;
    unsigned id;
} BoundTemp;

static BoundTemp bound[256];
static size_t bound_len;
static unsigned temp_count;
static bool in_function; /* lambdas outside functions cannot capture */

static unsigned bound_id(const Expr *e) {
    for (size_t i = bound_len; i-- > 0;) {
        if (bound[i].e == e) return bound[i].id;
    }
    return 0;
}

/* May evaluating e change state (calls, assignments, new)? */
static bool impure(const Expr *e) {
    switch (e->kind) {
    case EXPR_CALL:
    case EXPR_ASSIGN:
    case EXPR_NEW:
    case EXPR_NEW_ARRAY:
    case EXPR_ARRAY_INIT:
    case EXPR_SWITCH: return true;
    case EXPR_MEMBER: return impure(e->as.member.object);
    case EXPR_INDEX: return impure(e->as.index.object) || impure(e->as.index.index);
    case EXPR_UNARY: return impure(e->as.unary.operand);
    case EXPR_BINARY: return impure(e->as.binary.lhs) || impure(e->as.binary.rhs);
    case EXPR_CAST: return impure(e->as.cast.operand);
    case EXPR_COND: return impure(e->as.cond.cond) || impure(e->as.cond.then) || impure(e->as.cond.else_);
    case EXPR_INSTANCEOF: return true; /* may set a pattern variable */
    default: return false;
    }
}

/* Values that no side effect can change. */
static bool is_constant(const Expr *e) {
    switch (e->kind) {
    case EXPR_INT:
    case EXPR_FLOAT:
    case EXPR_STRING:
    case EXPR_CHAR:
    case EXPR_BOOL:
    case EXPR_NULL:
    case EXPR_THIS: return true;
    case EXPR_NAME:
    case EXPR_MEMBER:
        return e->ref == REF_CLASS || (e->ref == REF_FIELD && e->sym.field->is_logger);
    default: return false;
    }
}

typedef void (*EmitFn)(Gen *, const Expr *);

/* Emitting the target of an assignment: a[i] must stay the element itself. */
static bool lvalue_mode, ordered_ref;

/* A variable, field or element of one: something that outlives the
 * expression, so a reference into it may be returned. */
static bool is_lvalue(const Expr *e) {
    switch (e->kind) {
    case EXPR_THIS: return true;
    case EXPR_NAME: return e->ref == REF_LOCAL || e->ref == REF_FIELD;
    case EXPR_MEMBER: return e->ref == REF_FIELD && ((e->sym.field->modifiers & MOD_STATIC) || is_lvalue(e->as.member.object));
    case EXPR_INDEX: return is_lvalue(e->as.index.object);
    default: return false;
    }
}

/* Emits e with `plain`, first binding ops (in order) if their order matters. */
static void emit_ordered(Gen *g, const Expr *e, const Expr **ops, const bool *by_ref, size_t n, EmitFn plain) {
    size_t impure_n = 0, varying = 0;
    for (size_t i = 0; i < n; i++) {
        if (impure(ops[i])) impure_n++;
        if (!is_constant(ops[i])) varying++;
    }
    if (impure_n == 0 || varying < 2 || bound_len + n > sizeof bound / sizeof bound[0]) {
        plain(g, e);
        return;
    }
    size_t mark = bound_len;
    sb_append(g->out, in_function ? "[&]() " : "[]() ");
    if (ordered_ref) sb_append(g->out, "-> decltype(auto) "); /* an element to assign: the element itself */
    sb_append(g->out, "{ ");
    for (size_t i = 0; i < n; i++) {
        if (is_constant(ops[i])) continue;
        unsigned id = ++temp_count;
        sb_printf(g->out, "%s coil_t%u = ", by_ref[i] ? "auto &&" : "auto", id);
        emit_expr(g, ops[i]);
        sb_append(g->out, "; ");
        bound[bound_len].e = ops[i];
        bound[bound_len].id = id;
        bound_len++;
    }
    sb_append(g->out, "return ");
    plain(g, e);
    sb_append(g->out, "; }()");
    bound_len = mark;
}

/* Receiver (if evaluated) and arguments of a call or new, in order. */
static size_t call_operands(const Expr *e, const Expr **ops, bool *by_ref, size_t cap) {
    size_t n = 0;
    const ExprList *args = &e->as.new_obj.args;
    if (e->kind == EXPR_CALL) {
        const Expr *callee = e->as.call.callee;
        args = &e->as.call.args;
        const MethodSym *m = callee->sym.method;
        if (callee->kind == EXPR_MEMBER && !(m->modifiers & MOD_STATIC) && !e->super_call) {
            ops[n] = callee->as.member.object;
            by_ref[n++] = true;
        }
    }
    for (size_t i = 0; i < args->count && n < cap; i++) {
        ops[n] = args->items[i];
        by_ref[n++] = false;
    }
    return n;
}

static void emit_new_plain(Gen *g, const Expr *e) {
    if (e->type.cls->library == LIB_UTIL) {
        emit_type(g, e->type); /* a library class: a C++ constructor */
    } else {
        emit_type(g, e->type);
        sb_printf(g->out, "::coil_new%u", e->sym.method->overload);
    }
    emit_args_with(g, e, &e->as.new_obj.args, e->as.new_obj.outer);
}

static void emit_with_operands(Gen *g, const Expr *e, EmitFn plain) {
    const Expr *ops[64];
    bool by_ref[64];
    size_t n = call_operands(e, ops, by_ref, 64);
    emit_ordered(g, e, ops, by_ref, n, plain);
}

static void emit_call(Gen *g, const Expr *e) { emit_with_operands(g, e, emit_call_plain); }

/* new X(args) { ... }: the anonymous object gets the creator's object and
 * the locals it uses, then runs X's constructor and its field initializers. */
static void emit_new_anon(Gen *g, const Expr *e) {
    const ClassSym *c = e->type.cls;
    sb_append(g->out, in_function ? "[&]() { " : "[]() { ");
    emit_cls_ident(g, c);
    sb_append(g->out, " coil_o; ");
    if (c->uses_outer) sb_printf(g->out, "coil_o.coil_outer = %s; ", self_of(g));
    for (size_t i = 0; i < c->capture_count; i++) {
        const AnonCapture *k = &c->captures[i];
        sb_append(g->out, "coil_o.coil_cap_");
        emit_ident(g, k->name);
        if (k->local_id) sb_printf(g->out, "_coilp%u", k->local_id);
        sb_append(g->out, " = ");
        emit_expr(g, k->value);
        sb_append(g->out, "; ");
    }
    if (c->superclass && e->sym.method) {
        sb_append(g->out, "coil_o.");
        emit_type(g, *c->superclass);
        sb_printf(g->out, "::coil_init%u", e->sym.method->overload);
        emit_args(g, e, &e->as.new_obj.args);
        sb_append(g->out, "; ");
    }
    sb_append(g->out, "coil_o.coil_fields(); return coil_o; }()");
}

static void emit_new(Gen *g, const Expr *e) {
    if (e->as.new_obj.body) {
        emit_new_anon(g, e);
        return;
    }
    emit_with_operands(g, e, emit_new_plain);
}

static void emit_binary(Gen *g, const Expr *e) {
    TokenKind op = e->as.binary.op;
    if (op == TOK_AND_AND || op == TOK_OR_OR) { /* already ordered (and short-circuit) */
        emit_binary_plain(g, e);
        return;
    }
    const Expr *ops[2] = {e->as.binary.lhs, e->as.binary.rhs};
    /* == on objects compares identity: keep the objects themselves. */
    bool same = (op == TOK_EQ || op == TOK_NE);
    bool by_ref[2] = {same && ops[0]->type.kind == TY_OBJECT, same && ops[1]->type.kind == TY_OBJECT};
    emit_ordered(g, e, ops, by_ref, 2, emit_binary_plain);
}

static void emit_lambda(Gen *g, const Expr *e);
static void emit_storage_type(Gen *g, Type t);

/* One side of ?:. Both get the result's type; a variable that has it stays
 * the variable, so that (c ? a : b).m() is called on a or b itself. */
static void emit_branch(Gen *g, const Expr *cond, const Expr *e) {
    bool as_is = cond->type.kind == TY_NULL || (is_stored(e) && type_eq(e->type, cond->type));
    if (!as_is) {
        emit_storage_type(g, cond->type);
        sb_append(g->out, "(");
    }
    emit_any(g, e);
    if (!as_is) sb_append(g->out, ")");
}

/* a[i]: the element itself (array_at checks the index). The array of an
 * element being assigned is itself kept as is (a[i][j] = v). */
static void emit_index_plain(Gen *g, const Expr *e) {
    bool lv = lvalue_mode, saved_ref = ordered_ref;
    ordered_ref = false;
    sb_append(g->out, "::coil::rt::array_at(");
    emit_value(g, e->as.index.object);
    sb_append(g->out, ", ");
    lvalue_mode = false;
    emit_any(g, e->as.index.index);
    lvalue_mode = lv;
    ordered_ref = saved_ref;
    sb_append(g->out, ")");
}

/* new T[n][m]: ::coil::rt::new_array_n<T[]>(n, m) creates the outer array
 * of arrays and the inner ones. */
static void emit_new_array_plain(Gen *g, const Expr *e) {
    sb_append(g->out, "::coil::rt::new_array_n<");
    emit_type(g, e->type.args[0]);
    sb_append(g->out, ">(");
    for (size_t i = 0; i < e->as.new_array.sizes.count; i++) {
        if (i) sb_append(g->out, ", ");
        sb_append(g->out, "::coil::Nullable<::coil::Int>(");
        emit_any(g, e->as.new_array.sizes.items[i]);
        sb_append(g->out, ")");
    }
    sb_append(g->out, ")");
}

/* {a, b, c}: a braced list evaluates its elements in order. */
static void emit_array_init(Gen *g, const Expr *e) {
    Type elem = e->type.args[0];
    emit_type(g, e->type);
    sb_append(g->out, "(std::vector<");
    emit_storage_type(g, elem);
    sb_append(g->out, ">{");
    for (size_t i = 0; i < e->as.array_init.count; i++) {
        if (i) sb_append(g->out, ", ");
        const Expr *item = e->as.array_init.items[i];
        emit_storage_type(g, elem);
        sb_append(g->out, "(");
        emit_any(g, item);
        sb_append(g->out, ")");
    }
    sb_append(g->out, "})");
}

static void emit_switch(Gen *g, const SwitchBody *sw, int depth);
static void hoist_expr(Gen *g, const Expr *e, int depth);
static int expr_depth; /* indentation of the statement being emitted */

/* A switch expression: an immediately invoked lambda whose `yield`s return. */
static void emit_switch_expr(Gen *g, const Expr *e) {
    const SwitchBody *sw = e->as.switch_;
    int depth = expr_depth + 1;
    sb_append(g->out, in_function ? "[&]() -> " : "[]() -> ");
    emit_storage_type(g, sw->result);
    sb_append(g->out, " {\n");
    indent(g, depth);
    emit_switch(g, sw, depth);
    sb_append(g->out, "\n");
    indent(g, depth);
    sb_append(g->out, "throw ::coil::Panic(\"MatchException\");\n");
    indent(g, depth - 1);
    sb_append(g->out, "}()");
}

static void emit_expr(Gen *g, const Expr *e);

/* The variable, field or element an assignment changes. */
static void emit_target(Gen *g, const Expr *e) {
    bool saved = lvalue_mode;
    lvalue_mode = true;
    emit_expr(g, e);
    lvalue_mode = saved;
}

static void emit_expr(Gen *g, const Expr *e) {
    unsigned id = bound_id(e);
    if (id) {
        sb_printf(g->out, "coil_t%u", id);
        return;
    }
    switch (e->kind) {
    case EXPR_INT: sb_printf(g->out, "::coil::Int(%" PRId64 ")", e->value.i); break;
    case EXPR_FLOAT: sb_append_sv(g->out, e->as.literal); break;
    case EXPR_STRING: emit_string(g, e->as.literal); break;
    case EXPR_CHAR: sb_printf(g->out, "::coil::Char(0x%" PRIX32 ")", e->value.c); break;
    case EXPR_BOOL: sb_append(g->out, e->as.boolean ? "true" : "false"); break;
    case EXPR_NULL: sb_append(g->out, "::coil::null"); break;
    case EXPR_NAME:
        if (e->ref == REF_FIELD) {
            emit_field_ref(g, e->sym.field, NULL);
        } else if (e->ref == REF_CLASS) {
            emit_class_name(g, e->sym.cls);
        } else {
            if (e->anon_capture) sb_printf(g->out, "%s->coil_cap_", self_of(g)); /* a copy the anonymous class keeps */
            emit_ident(g, e->as.name);
            if (e->local_id) sb_printf(g->out, "_coilp%u", e->local_id); /* a pattern variable */
            if (e->shared && !raw_shared) sb_append(g->out, ".ref()"); /* a bean the parameter shares */
        }
        break;
    case EXPR_MEMBER: emit_field_ref(g, e->sym.field, e->as.member.object); break;
    case EXPR_THIS:
        /* An object around this one, which inner and anonymous objects keep. */
        sb_printf(g->out, "(*%s", self_of(g));
        for (unsigned i = 0; i < e->outer; i++) sb_append(g->out, "->coil_outer");
        sb_append(g->out, ")");
        break;
    case EXPR_SUPER: sb_printf(g->out, "(*%s)", self_of(g)); break;
    case EXPR_INSTANCEOF:
        if (e->as.instanceof_.binding.len) {
            sb_append(g->out, "::coil::rt::instance_match(");
            emit_any(g, e->as.instanceof_.object);
            sb_append(g->out, ", ");
            emit_ident(g, e->as.instanceof_.binding);
            sb_printf(g->out, "_coilp%u)", e->as.instanceof_.binding_id);
        } else {
            sb_append(g->out, "::coil::rt::instance_of<");
            emit_type(g, e->inst);
            sb_append(g->out, ">(");
            emit_any(g, e->as.instanceof_.object);
            sb_append(g->out, ")");
        }
        break;
    case EXPR_CAST:
        if (is_numeric_cast(e)) {
            sb_append(g->out, "::coil::rt::num_cast<");
            emit_type(g, e->type);
            sb_append(g->out, ">(");
            emit_value(g, e->as.cast.operand);
            sb_append(g->out, ")");
        } else {
            sb_append(g->out, "::coil::rt::cast<");
            emit_type(g, e->type);
            sb_append(g->out, ">(");
            emit_any(g, e->as.cast.operand);
            sb_append(g->out, ", \"");
            sb_append(g->out, type_name(e->type));
            sb_append(g->out, "\")");
        }
        break;
    case EXPR_LAMBDA: emit_lambda(g, e); break;
    case EXPR_METHOD_REF: emit_lambda(g, e->as.mref.lowered); break;
    case EXPR_NEW: emit_new(g, e); break;
    case EXPR_CALL: emit_call(g, e); break;
    case EXPR_UNARY:
        if (e->as.unary.op == TOK_TILDE) {
            sb_append(g->out, "::coil::rt::inot(");
            emit_value(g, e->as.unary.operand);
            sb_append(g->out, ")");
        } else if (e->as.unary.op == TOK_MINUS && e->type.kind == TY_INT) {
            sb_append(g->out, "::coil::rt::ineg(");
            emit_value(g, e->as.unary.operand);
            sb_append(g->out, ")");
        } else {
            sb_printf(g->out, "(%s", op_text(e->as.unary.op));
            emit_value(g, e->as.unary.operand);
            sb_append(g->out, ")");
        }
        break;
    case EXPR_BINARY: emit_binary(g, e); break;
    case EXPR_COND:
        sb_append(g->out, "(");
        emit_value(g, e->as.cond.cond);
        sb_append(g->out, " ? ");
        emit_branch(g, e, e->as.cond.then);
        sb_append(g->out, " : ");
        emit_branch(g, e, e->as.cond.else_);
        sb_append(g->out, ")");
        break;
    case EXPR_ASSIGN:
        if (e->as.assign.compound && (e->as.assign.postfix || impure(e->as.assign.target)) &&
            bound_len < sizeof bound / sizeof bound[0]) {
            /* list.get(next()).n += 1 evaluates its target once. It is an
             * argument, so that temporaries in it live long enough. */
            unsigned id = ++temp_count;
            sb_printf(g->out, "%s(auto &&coil_t%u) { ", in_function ? "[&]" : "[]", id);
            if (e->as.assign.postfix) sb_printf(g->out, "auto coil_old = coil_t%u; coil_t%u = ", id, id);
            else sb_printf(g->out, "return coil_t%u = ", id);
            bound[bound_len].e = e->as.assign.target;
            bound[bound_len].id = id;
            bound_len++;
            emit_any(g, e->as.assign.value);
            bound_len--;
            sb_append(g->out, e->as.assign.postfix ? "; return coil_old; }(" : "; }(");
            emit_target(g, e->as.assign.target);
            sb_append(g->out, ")");
            break;
        }
        if (e->as.assign.target->kind == EXPR_INDEX && !e->as.assign.compound &&
            (impure(e->as.assign.value) || impure(e->as.assign.target)) &&
            bound_len < sizeof bound / sizeof bound[0]) {
            /* a[i] = v: Java finds the element before computing v (C++17 computes v first). */
            unsigned id = ++temp_count;
            sb_printf(g->out, "%s(auto &&coil_t%u) -> decltype(auto) { return coil_t%u = ", in_function ? "[&]" : "[]",
                      id, id);
            emit_any(g, e->as.assign.value);
            sb_append(g->out, "; }(");
            emit_target(g, e->as.assign.target);
            sb_append(g->out, ")");
            break;
        }
        if ((e->as.assign.target->kind == EXPR_NAME || e->as.assign.target->kind == EXPR_MEMBER) &&
            e->as.assign.target->ref == REF_FIELD && e->as.assign.target->sym.field->shared) {
            /* A constructor sets a shared field: the bean of a shared parameter, or a copy. */
            sb_append(g->out, "(");
            raw_shared = true;
            emit_target(g, e->as.assign.target);
            raw_shared = false;
            sb_append(g->out, " = ");
            emit_shared_value(g, e->as.assign.target->type, e->as.assign.value);
            sb_append(g->out, ").ref()");
            break;
        }
        sb_append(g->out, "(");
        emit_target(g, e->as.assign.target);
        sb_append(g->out, " = ");
        emit_any(g, e->as.assign.value);
        sb_append(g->out, ")");
        break;
    case EXPR_CLASS_LIT:
        emit_type(g, e->type); /* ::coil::lang::Class<X>() */
        sb_append(g->out, "()");
        break;
    case EXPR_INDEX: {
        const Expr *ops[2] = {e->as.index.object, e->as.index.index};
        bool by_ref[2] = {true, false};
        bool lv = lvalue_mode;
        if (lv && !is_lvalue(e->as.index.object)) {
            /* f()[i] = v changes a copy anyway; keep the element in this expression. */
            emit_index_plain(g, e);
            break;
        }
        bool saved = ordered_ref;
        ordered_ref = lv;
        emit_ordered(g, e, ops, by_ref, 2, emit_index_plain);
        ordered_ref = saved;
        break;
    }
    case EXPR_NEW_ARRAY:
        if (e->as.new_array.init) {
            emit_array_init(g, e->as.new_array.init);
        } else {
            const Expr *ops[16];
            bool by_ref[16] = {0};
            size_t n = e->as.new_array.sizes.count < 16 ? e->as.new_array.sizes.count : 16;
            for (size_t i = 0; i < n; i++) ops[i] = e->as.new_array.sizes.items[i];
            emit_ordered(g, e, ops, by_ref, n, emit_new_array_plain);
        }
        break;
    case EXPR_ARRAY_INIT: emit_array_init(g, e); break;
    case EXPR_SWITCH: emit_switch_expr(g, e); break;
    case EXPR_ERROR:
        /* Rejected by sema. */
        sb_append(g->out, "/*unsupported*/");
        break;
    }
}

/* ---- Statements ----------------------------------------------------------- */

/* The project's test files, numbered as they come up; see emit_test_files. */
static const SourceFile **test_files;
static size_t test_file_count;

static unsigned test_file_number(const SourceFile *src) {
    for (size_t i = 0; i < test_file_count; i++) {
        if (test_files[i] == src) return (unsigned)i;
    }
    abort(); /* all are there before any body */
}

static void emit_stmt(Gen *g, const Stmt *s, int depth);

/* A local declaration without the terminator. Without an initializer the
 * local starts as null. */
static void emit_var(Gen *g, const Stmt *s) {
    sb_append(g->out, "[[maybe_unused]] ");
    emit_storage_type(g, s->as.var.resolved);
    sb_append(g->out, " ");
    emit_ident(g, s->as.var.name);
    if (s->as.var.init) {
        sb_append(g->out, " = ");
        emit_any(g, s->as.var.init);
    } else {
        sb_append(g->out, "{}");
    }
}

/* In test files: which statement runs, for the messages of failed tests. */
static void emit_place(Gen *g, const Stmt *s, int depth) {
    if (!g->cls || !g->cls->is_test || !g->src) return;
    indent(g, depth);
    sb_printf(g->out, "::coil::test::at(coil_test_file%u, %u);\n", test_file_number(g->src),
              source_loc(g->src, s->span.offset).line);
}

static void emit_body(Gen *g, const Stmt *s, int depth) {
    sb_append(g->out, "{\n");
    if (s->kind == STMT_BLOCK) {
        for (size_t i = 0; i < s->as.block.count; i++) {
            emit_place(g, s->as.block.items[i], depth + 1);
            emit_stmt(g, s->as.block.items[i], depth + 1);
        }
    } else {
        emit_place(g, s, depth + 1);
        emit_stmt(g, s, depth + 1);
    }
    indent(g, depth);
    sb_append(g->out, "}");
}

static void emit_if(Gen *g, const Stmt *s, int depth) {
    sb_append(g->out, "if (");
    emit_value(g, s->as.if_.cond);
    sb_append(g->out, ") ");
    emit_body(g, s->as.if_.then_branch, depth);
    const Stmt *e = s->as.if_.else_branch;
    if (e) {
        sb_append(g->out, " else ");
        if (e->kind == STMT_IF) {
            emit_if(g, e, depth);
        } else {
            emit_body(g, e, depth);
        }
    }
}

/* Enhanced-for loops in this translation unit, for unique C++ names. */
static unsigned foreach_count;

/* for (T x : xs) walks xs itself through a Cursor: changing xs inside the
 * loop throws ConcurrentModificationException at the next element, as in
 * Java. A null xs throws NullPointerException. */
static unsigned pending_continue; /* `continue name;` targets the loop being emitted */

static void emit_foreach(Gen *g, const Stmt *s, int depth) {
    unsigned cont = pending_continue;
    pending_continue = 0;
    unsigned n = ++foreach_count;
    const Stmt *var = s->as.foreach.var;
    sb_append(g->out, "{\n");
    indent(g, depth + 1);
    sb_printf(g->out, "auto &&coil_src%u = ", n);
    emit_expr(g, s->as.foreach.iterable);
    sb_append(g->out, ";\n");
    indent(g, depth + 1);
    sb_printf(g->out, "auto &coil_seq%u = ::coil::rt::deref(coil_src%u, ", n, n);
    emit_source_text(g, s->as.foreach.iterable->span);
    sb_append(g->out, ");\n");
    indent(g, depth + 1);
    sb_printf(g->out,
              "for (::coil::rt::Cursor<std::decay_t<decltype(coil_seq%u)>> coil_cur%u(coil_seq%u); "
              "coil_cur%u.advance();) {\n",
              n, n, n, n);
    indent(g, depth + 2);
    sb_append(g->out, "[[maybe_unused]] ");
    emit_storage_type(g, var->as.var.resolved);
    sb_append(g->out, " ");
    emit_ident(g, var->as.var.name);
    sb_printf(g->out, " = coil_cur%u.get();\n", n);
    const Stmt *body = s->as.foreach.body;
    if (cont) {
        indent(g, depth + 2);
        emit_body(g, body, depth + 2);
        sb_append(g->out, "\n");
        indent(g, depth + 2);
        sb_printf(g->out, "coil_cont%u:;\n", cont);
    } else if (body->kind == STMT_BLOCK) {
        for (size_t i = 0; i < body->as.block.count; i++) emit_stmt(g, body->as.block.items[i], depth + 2);
    } else {
        emit_stmt(g, body, depth + 2);
    }
    indent(g, depth + 1);
    sb_append(g->out, "}\n");
    indent(g, depth);
    sb_append(g->out, "}");
}

/* try (R r = ...) { body }: a Closer closes each resource when the block
 * ends, in reverse order; after an exception it closes them and drops what
 * close() throws, so the first exception goes on. */
static void emit_resources(Gen *g, const Stmt *s, int depth) {
    static unsigned closer_count;
    sb_append(g->out, "{\n");
    for (size_t i = 0; i < s->as.try_.resource_count; i++) {
        const Stmt *r = s->as.try_.resources[i];
        const MethodSym *close = s->as.try_.closers ? s->as.try_.closers[i] : NULL;
        if (r->kind == STMT_VAR) {
            hoist_expr(g, r->as.var.init, depth + 1);
            indent(g, depth + 1);
            emit_var(g, r);
            sb_append(g->out, ";\n");
        }
        if (!close) continue;
        indent(g, depth + 1);
        sb_printf(g->out, "::coil::rt::Closer coil_close%u([&] { ", ++closer_count);
        if (r->kind == STMT_VAR) {
            sb_append(g->out, "if (!");
            emit_ident(g, r->as.var.name);
            sb_append(g->out, ".is_null()) ");
            emit_ident(g, r->as.var.name);
            sb_append(g->out, ".get(\"");
            sb_append_sv(g->out, r->as.var.name);
            sb_append(g->out, "\").");
        } else {
            sb_append(g->out, "if (!::coil::rt::is_null(");
            emit_expr(g, r->as.expr);
            sb_append(g->out, ")) ");
            emit_value(g, r->as.expr);
            sb_append(g->out, ".");
        }
        emit_method_name(g, close);
        sb_append(g->out, "(); });\n");
    }
    indent(g, depth + 1);
    emit_body(g, s->as.try_.body, depth + 1);
    sb_append(g->out, "\n");
    indent(g, depth);
    sb_append(g->out, "}");
}

/* try / catch. C++ catches everything and finds out what it is: an object or
 * builtin value that Coil code threw, or a runtime error, which becomes an
 * object of its exception class (coil/lang/throwable.hpp). Clauses are tried
 * in order; when none matches, the original exception goes on. */
static void emit_try(Gen *g, const Stmt *s, int depth) {
    static unsigned try_count; /* for unique names */
    unsigned n = ++try_count;
    sb_append(g->out, "try ");
    if (s->as.try_.resource_count) {
        emit_resources(g, s, depth);
    } else {
        emit_body(g, s->as.try_.body, depth);
    }
    sb_append(g->out, " catch (...) {\n");
    indent(g, depth + 1);
    sb_printf(g->out, "const ::coil::rt::Caught coil_caught%u;\n", n);
    indent(g, depth + 1);
    for (size_t i = 0; i < s->as.try_.catch_count; i++) {
        const CatchClause *c = &s->as.try_.catches[i];
        sb_append(g->out, i ? " else if (" : "if (");
        for (size_t k = 0; k < c->type_count; k++) {
            sb_printf(g->out, "%scoil_caught%u.is<", k ? " || " : "", n);
            emit_type(g, c->resolved[k]);
            sb_append(g->out, ">()");
        }
        sb_append(g->out, ") {\n");
        indent(g, depth + 2);
        sb_append(g->out, "[[maybe_unused]] ");
        emit_storage_type(g, c->var_type);
        sb_append(g->out, " ");
        emit_ident(g, c->name);
        sb_printf(g->out, " = coil_caught%u.get<", n);
        emit_type(g, c->var_type);
        sb_append(g->out, ">();\n");
        for (size_t k = 0; k < c->body->as.block.count; k++) emit_stmt(g, c->body->as.block.items[k], depth + 2);
        indent(g, depth + 1);
        sb_append(g->out, "}");
    }
    sb_append(g->out, " else {\n");
    indent(g, depth + 2);
    sb_append(g->out, "throw;\n");
    indent(g, depth + 1);
    sb_append(g->out, "}\n");
    indent(g, depth);
    sb_append(g->out, "}");
}

/* Pattern variables (x instanceof T t) are declared before the statement
 * that tests them, so they stay in scope where Coil's flow rules allow. */
static void hoist_expr(Gen *g, const Expr *e, int depth) {
    if (!e) return;
    switch (e->kind) {
    case EXPR_MEMBER: hoist_expr(g, e->as.member.object, depth); break;
    case EXPR_CALL:
        hoist_expr(g, e->as.call.callee, depth);
        for (size_t i = 0; i < e->as.call.args.count; i++) hoist_expr(g, e->as.call.args.items[i], depth);
        break;
    case EXPR_NEW:
        hoist_expr(g, e->as.new_obj.outer, depth);
        for (size_t i = 0; i < e->as.new_obj.args.count; i++) hoist_expr(g, e->as.new_obj.args.items[i], depth);
        break;
    case EXPR_UNARY: hoist_expr(g, e->as.unary.operand, depth); break;
    case EXPR_BINARY:
        hoist_expr(g, e->as.binary.lhs, depth);
        hoist_expr(g, e->as.binary.rhs, depth);
        break;
    case EXPR_ASSIGN:
        if (!e->as.assign.compound) hoist_expr(g, e->as.assign.target, depth); /* else it is in value */
        hoist_expr(g, e->as.assign.value, depth);
        break;
    case EXPR_CAST: hoist_expr(g, e->as.cast.operand, depth); break;
    case EXPR_INDEX:
        hoist_expr(g, e->as.index.object, depth);
        hoist_expr(g, e->as.index.index, depth);
        break;
    case EXPR_NEW_ARRAY:
        for (size_t i = 0; i < e->as.new_array.sizes.count; i++) hoist_expr(g, e->as.new_array.sizes.items[i], depth);
        hoist_expr(g, e->as.new_array.init, depth);
        break;
    case EXPR_ARRAY_INIT:
        for (size_t i = 0; i < e->as.array_init.count; i++) hoist_expr(g, e->as.array_init.items[i], depth);
        break;
    case EXPR_SWITCH: hoist_expr(g, e->as.switch_->selector, depth); break; /* its cases are statements */
    case EXPR_COND:
        hoist_expr(g, e->as.cond.cond, depth);
        hoist_expr(g, e->as.cond.then, depth);
        hoist_expr(g, e->as.cond.else_, depth);
        break;
    case EXPR_INSTANCEOF:
        hoist_expr(g, e->as.instanceof_.object, depth);
        if (e->as.instanceof_.binding.len) {
            indent(g, depth);
            sb_append(g->out, "[[maybe_unused]] ");
            emit_storage_type(g, e->inst);
            sb_append(g->out, " ");
            emit_ident(g, e->as.instanceof_.binding);
            sb_printf(g->out, "_coilp%u;\n", e->as.instanceof_.binding_id);
        }
        break;
    default: break; /* lambdas declare their own */
    }
}

static void hoist_stmt(Gen *g, const Stmt *s, int depth) {
    switch (s->kind) {
    case STMT_VAR: hoist_expr(g, s->as.var.init, depth); break;
    case STMT_EXPR: hoist_expr(g, s->as.expr, depth); break;
    case STMT_IF:
        for (const Stmt *i = s; i && i->kind == STMT_IF; i = i->as.if_.else_branch) hoist_expr(g, i->as.if_.cond, depth);
        break;
    case STMT_WHILE: hoist_expr(g, s->as.while_.cond, depth); break;
    case STMT_FOR:
        if (s->as.for_.init) hoist_stmt(g, s->as.for_.init, depth);
        hoist_expr(g, s->as.for_.cond, depth);
        hoist_expr(g, s->as.for_.update, depth);
        break;
    case STMT_FOREACH: hoist_expr(g, s->as.foreach.iterable, depth); break;
    case STMT_DO: hoist_expr(g, s->as.do_.cond, depth); break;
    case STMT_SWITCH: hoist_expr(g, s->as.switch_->selector, depth); break;
    case STMT_YIELD: hoist_expr(g, s->as.yielded, depth); break;
    case STMT_LABELED: break; /* its statement hoists its own, inside the label's block */
    case STMT_RETURN: hoist_expr(g, s->as.ret, depth); break;
    case STMT_THROW: hoist_expr(g, s->as.thrown, depth); break;
    case STMT_BREAK:
    case STMT_CONTINUE:
    case STMT_TRY:
    case STMT_BLOCK: break;
    }
}

/* A loop's body; `continue name;` jumps to the label at its end. */
static void emit_loop_body(Gen *g, const Stmt *body, int depth, unsigned cont) {
    if (!cont) {
        emit_body(g, body, depth);
        return;
    }
    sb_append(g->out, "{\n");
    indent(g, depth + 1);
    emit_body(g, body, depth + 1);
    sb_append(g->out, "\n");
    indent(g, depth + 1);
    sb_printf(g->out, "coil_cont%u:;\n", cont);
    indent(g, depth);
    sb_append(g->out, "}");
}

/* A switch on Int, Char, String or an enum: the selector picks a case by
 * number, and a C++ switch runs from there. */
static void emit_switch(Gen *g, const SwitchBody *sw, int depth) {
    unsigned n = sw->id;
    bool is_enum = sw->sel.kind == TY_OBJECT && sw->sel.cls->is_enum;
    sb_append(g->out, "{\n");
    indent(g, depth + 1);
    sb_printf(g->out, "auto &&coil_sw%u = ", n);
    emit_any(g, sw->selector);
    sb_append(g->out, ";\n");
    indent(g, depth + 1);
    sb_printf(g->out, "int coil_case%u = -1;\n", n);
    indent(g, depth + 1);
    sb_printf(g->out, "if (::coil::rt::is_null(coil_sw%u)) {\n", n);
    indent(g, depth + 2);
    int null_case = -1, default_case = -1;
    for (size_t i = 0; i < sw->case_count; i++) {
        if (sw->cases[i].is_default) default_case = (int)i;
        for (size_t k = 0; k < sw->cases[i].label_count; k++) {
            if (sw->cases[i].labels[k]->kind == EXPR_NULL) null_case = (int)i;
        }
    }
    if (null_case >= 0) {
        sb_printf(g->out, "coil_case%u = %d;\n", n, null_case);
    } else {
        sb_append(g->out, "::coil::rt::null_selector(");
        emit_source_text(g, sw->selector->span);
        sb_append(g->out, ");\n");
    }
    indent(g, depth + 1);
    sb_append(g->out, "} else {\n");
    indent(g, depth + 2);
    sb_printf(g->out, "[[maybe_unused]] const auto &coil_sv%u = ::coil::rt::value(coil_sw%u);\n", n, n);
    indent(g, depth + 2);
    for (size_t i = 0; i < sw->case_count; i++) {
        const SwitchCase *c = &sw->cases[i];
        bool any = false;
        for (size_t k = 0; k < c->label_count; k++) {
            const Expr *l = c->labels[k];
            if (l->kind == EXPR_NULL) continue;
            sb_append(g->out, any ? " || " : "if (");
            any = true;
            if (is_enum) {
                sb_printf(g->out, "coil_sv%u.coil_ordinal == %u", n, l->sym.field->ordinal);
            } else {
                sb_printf(g->out, "coil_sv%u == ", n);
                emit_value(g, l);
            }
        }
        if (any) sb_printf(g->out, ") coil_case%u = %zu;\n", n, i);
        if (any) indent(g, depth + 2);
        if (any) sb_append(g->out, "else ");
    }
    if (default_case >= 0) sb_printf(g->out, "coil_case%u = %d;\n", n, default_case);
    else sb_append(g->out, "{}\n");
    indent(g, depth + 1);
    sb_append(g->out, "}\n");
    indent(g, depth + 1);
    sb_printf(g->out, "switch (coil_case%u) {\n", n);
    for (size_t i = 0; i < sw->case_count; i++) {
        indent(g, depth + 1);
        sb_printf(g->out, "case %zu:%s {\n", i, (int)i == default_case ? " default:" : "");
        emit_stmt(g, sw->cases[i].body, depth + 2);
        if (sw->arrow) {
            indent(g, depth + 2);
            sb_append(g->out, "break;\n");
        }
        indent(g, depth + 1);
        sb_append(g->out, "}\n");
        if (!sw->arrow && (i + 1 < sw->case_count || default_case < 0)) {
            indent(g, depth + 1);
            sb_append(g->out, "[[fallthrough]];\n"); /* Java's cases fall through */
        }
    }
    if (default_case < 0) {
        indent(g, depth + 1);
        sb_append(g->out, "default: break;\n");
    }
    indent(g, depth + 1);
    sb_append(g->out, "}\n");
    indent(g, depth);
    sb_append(g->out, "}");
}

static bool is_loop_stmt(const Stmt *s) {
    return s->kind == STMT_WHILE || s->kind == STMT_FOR || s->kind == STMT_FOREACH || s->kind == STMT_DO;
}

static void emit_stmt(Gen *g, const Stmt *s, int depth) {
    expr_depth = depth;
    hoist_stmt(g, s, depth);
    indent(g, depth);
    switch (s->kind) {
    case STMT_BLOCK:
        emit_body(g, s, depth);
        break;
    case STMT_VAR:
        emit_var(g, s);
        sb_append(g->out, ";");
        break;
    case STMT_EXPR:
        emit_expr(g, s->as.expr);
        sb_append(g->out, ";");
        break;
    case STMT_IF: emit_if(g, s, depth); break;
    case STMT_WHILE: {
        unsigned cont = pending_continue;
        pending_continue = 0;
        sb_append(g->out, "while (");
        emit_value(g, s->as.while_.cond);
        sb_append(g->out, ") ");
        emit_loop_body(g, s->as.while_.body, depth, cont);
        break;
    }
    case STMT_DO: {
        unsigned cont = pending_continue;
        pending_continue = 0;
        sb_append(g->out, "do ");
        emit_loop_body(g, s->as.do_.body, depth, cont);
        sb_append(g->out, " while (");
        emit_value(g, s->as.do_.cond);
        sb_append(g->out, ");");
        break;
    }
    case STMT_SWITCH: emit_switch(g, s->as.switch_, depth); break;
    case STMT_YIELD:
        sb_append(g->out, "return ");
        emit_any(g, s->as.yielded);
        sb_append(g->out, ";");
        break;
    case STMT_LABELED: {
        const Stmt *body = s->as.labeled.body;
        sb_append(g->out, "{\n");
        if (s->as.labeled.continues && is_loop_stmt(body)) pending_continue = s->as.labeled.id;
        emit_stmt(g, body, depth + 1);
        pending_continue = 0;
        indent(g, depth);
        sb_append(g->out, "}");
        if (s->as.labeled.breaks) sb_printf(g->out, " coil_brk%u:;", s->as.labeled.id);
        break;
    }
    case STMT_FOR: {
        unsigned cont = pending_continue;
        pending_continue = 0;
        sb_append(g->out, "for (");
        if (s->as.for_.init) {
            if (s->as.for_.init->kind == STMT_VAR) {
                emit_var(g, s->as.for_.init);
            } else {
                emit_expr(g, s->as.for_.init->as.expr);
            }
        }
        sb_append(g->out, "; ");
        if (s->as.for_.cond) emit_value(g, s->as.for_.cond);
        sb_append(g->out, "; ");
        if (s->as.for_.update) emit_expr(g, s->as.for_.update);
        sb_append(g->out, ") ");
        emit_loop_body(g, s->as.for_.body, depth, cont);
        break;
    }
    case STMT_FOREACH: emit_foreach(g, s, depth); break;
    case STMT_BREAK:
        if (s->as.jump.target) sb_printf(g->out, "goto coil_brk%u;", s->as.jump.target);
        else sb_append(g->out, "break;");
        break;
    case STMT_CONTINUE:
        if (s->as.jump.target) sb_printf(g->out, "goto coil_cont%u;", s->as.jump.target);
        else sb_append(g->out, "continue;");
        break;
    case STMT_THROW:
        sb_append(g->out, "throw ::coil::rt::thrown(");
        emit_any(g, s->as.thrown);
        sb_append(g->out, ", ");
        emit_source_text(g, s->as.thrown->span);
        sb_append(g->out, ");");
        break;
    case STMT_TRY:
        if (s->as.try_.catch_count) emit_try(g, s, depth);
        else emit_resources(g, s, depth);
        break;
    case STMT_RETURN:
        sb_append(g->out, "return");
        if (s->as.ret) {
            sb_append(g->out, " ");
            emit_any(g, s->as.ret);
        }
        sb_append(g->out, ";");
        break;
    }
    sb_append(g->out, "\n");
}

/* Code that can run while nobody holds the lock of an object whose fields it
 * uses takes it: a lambda (it may be handed to another thread), or a method of
 * an inner class. The objects around first, as their methods lock. */
static void emit_state_locks(Gen *g, const FieldUses *uses, int depth) {
    unsigned most = 0;
    for (size_t i = 0; i < uses->count; i++) most = uses->items[i].levels > most ? uses->items[i].levels : most;
    for (unsigned level = most + 1; level-- > 0;) {
        const ClassSym *c = g->cls;
        for (unsigned i = 0; i < level && c; i++) c = c->outer;
        bool needed = false;
        for (size_t i = 0; c && c->guarded && i < uses->count; i++) {
            const FieldSym *f = uses->items[i].field;
            needed = needed || (uses->items[i].levels == level && (f->changes || !(f->modifiers & MOD_FINAL)));
        }
        if (!needed) continue;
        indent(g, depth);
        sb_printf(g->out, "::coil::rt::Locked coil_state%u(%s", level, self_of(g));
        for (unsigned i = 0; i < level; i++) sb_append(g->out, "->coil_outer");
        sb_append(g->out, "->coil_monitor);\n");
    }
}

/* A lambda (or a method reference, lowered to one) as its functional
 * interface: I_coil_lambda<args>("pkg.Owner", [=](params) mutable -> R {...}).
 * Captured locals are copied (Coil objects are values; Java requires them to
 * be effectively final anyway); `this` is captured by pointer, so a lambda
 * that outlives its object must not use it. */
static void emit_lambda(Gen *g, const Expr *e) {
    const LambdaInfo *li = e->as.lambda.info;
    emit_class_name(g, li->iface.cls);
    sb_append(g->out, "_coil_lambda");
    if (li->iface.nargs) {
        sb_append(g->out, "<");
        for (unsigned i = 0; i < li->iface.nargs; i++) {
            if (i) sb_append(g->out, ", ");
            emit_type(g, li->iface.args[i]);
        }
        sb_append(g->out, ">");
    }
    sb_printf(g->out, "(\"%s\", ", g->cls ? g->cls->qualified : "Lambda");
    const char *saved = g->self;
    if (!in_function) {
        sb_append(g->out, "[]");
    } else if (li->uses_this && !g->self) {
        sb_append(g->out, "[=, coil_self = this]");
        g->self = "coil_self";
    } else {
        sb_append(g->out, "[=]");
    }
    sb_append(g->out, "(");
    for (size_t i = 0; i < e->as.lambda.param_count; i++) {
        if (i) sb_append(g->out, ", ");
        sb_append(g->out, "[[maybe_unused]] ");
        emit_storage_type(g, li->params[i]);
        sb_append(g->out, " ");
        emit_ident(g, e->as.lambda.params[i].name);
    }
    sb_append(g->out, ") mutable -> ");
    emit_storage_type(g, li->ret);
    sb_append(g->out, " ");
    bool saved_fn = in_function;
    in_function = true;
    if (e->as.lambda.block && li->uses.count) {
        sb_append(g->out, "{\n");
        emit_state_locks(g, &li->uses, 2);
        indent(g, 2);
        emit_body(g, e->as.lambda.block, 2);
        sb_append(g->out, "\n");
        indent(g, 1);
        sb_append(g->out, "}");
    } else if (e->as.lambda.block) {
        emit_body(g, e->as.lambda.block, 1);
    } else {
        sb_append(g->out, "{\n");
        emit_state_locks(g, &li->uses, 2);
        hoist_expr(g, e->as.lambda.expr, 2);
        indent(g, 2);
        if (li->ret.kind == TY_VOID) {
            emit_expr(g, e->as.lambda.expr);
        } else {
            sb_append(g->out, "return ");
            emit_any(g, e->as.lambda.expr);
        }
        sb_append(g->out, ";\n");
        indent(g, 1);
        sb_append(g->out, "}");
    }
    in_function = saved_fn;
    g->self = saved;
    sb_append(g->out, ")");
}

/* ---- Declarations --------------------------------------------------------- */


static bool is_static(unsigned mods) { return (mods & MOD_STATIC) != 0; }

/* Static final fields are C++ const, except objects: final fixes the
 * variable, but the object's methods may still change it, as in Java. */
static bool is_const_field(const FieldSym *f) {
    return is_static(f->modifiers) && (f->modifiers & MOD_FINAL) && f->type.kind != TY_OBJECT;
}

static void emit_param_name(Gen *g, const MethodSym *m, size_t i) {
    if (m->decl) {
        emit_ident(g, m->decl->params[i].name);
    } else if (m->field) {
        emit_ident(g, m->field->name); /* setter */
    } else {
        sb_printf(g->out, "coil_b%zu", i); /* bridge */
    }
}

/* Set while emitting an inner class's coil_newN: it first takes the outer object. */
static const ClassSym *new_outer;

static void emit_params(Gen *g, const MethodSym *m) {
    sb_append(g->out, "(");
    if (new_outer) {
        emit_cls_ident(g, new_outer);
        sb_append(g->out, m->param_count ? " *coil_outer_arg, " : " *coil_outer_arg");
    }
    for (size_t i = 0; i < m->param_count; i++) {
        if (i) sb_append(g->out, ", ");
        sb_append(g->out, "[[maybe_unused]] ");
        if (m->shared_params && m->shared_params[i]) {
            sb_append(g->out, "::coil::Shared<");
            emit_type(g, m->params[i]);
            sb_append(g->out, ">");
        } else {
            emit_storage_type(g, m->params[i]);
        }
        sb_append(g->out, " ");
        emit_param_name(g, m, i);
    }
    sb_append(g->out, ")");
}

/* The rest of retry::run() after the attempt: what is retried, and what
 * happens once it gives up. */
static void emit_retry_end(Gen *g, const MethodSym *m, const RetrySpec *r) {
    sb_append(g->out, ",\n        []([[maybe_unused]] const ::coil::rt::Caught &coil_c) { return (");
    for (size_t i = 0; i < r->retry_count; i++) {
        sb_append(g->out, i ? " || coil_c.is<" : "coil_c.is<");
        emit_type(g, r->retry_for[i]);
        sb_append(g->out, ">()");
    }
    sb_append(g->out, ")");
    for (size_t i = 0; i < r->no_retry_count; i++) {
        sb_append(g->out, " && !coil_c.is<");
        emit_type(g, r->no_retry_for[i]);
        sb_append(g->out, ">()");
    }
    sb_append(g->out, "; },\n        [&]([[maybe_unused]] const ::coil::rt::Caught &coil_c) -> ");
    emit_storage_type(g, m->ret);
    sb_append(g->out, " {\n");
    bool always = false;
    for (size_t i = 0; i < r->recover_count && !always; i++) {
        const MethodSym *rec = r->recovers[i];
        bool takes = r->recover_types[i].kind != TY_VOID;
        always = !takes;
        sb_append(g->out, "            ");
        if (takes) {
            sb_append(g->out, "if (coil_c.is<");
            emit_type(g, r->recover_types[i]);
            sb_append(g->out, ">()) ");
        }
        sb_append(g->out, "return this->");
        emit_method_name(g, rec);
        sb_append(g->out, "(");
        if (takes) {
            sb_append(g->out, "coil_c.get<");
            emit_type(g, r->recover_types[i]);
            sb_append(g->out, ">()");
        }
        for (size_t k = 0; k < m->param_count; k++) {
            if (takes || k) sb_append(g->out, ", ");
            emit_param_name(g, m, k);
        }
        sb_append(g->out, ");\n");
    }
    if (!always) sb_append(g->out, "            throw;\n");
    sb_append(g->out, "        });\n}");
}

/* Implicit equals() has no C++ method: calls compare identities in place. */
static bool has_cpp_method(const MethodSym *m) { return m->kind != MK_EQUALS; }

static bool is_object_t(Type t) {
    return t.kind == TY_OBJECT && t.cls->cpp_name && strcmp(t.cls->cpp_name, "::coil::Any") == 0;
}

/* The class's own equals(Object), if declared. */
static const MethodSym *user_equals(const ClassSym *c) {
    for (size_t i = 0; i < c->method_count; i++) {
        const MethodSym *m = c->methods[i];
        if (m->kind == MK_USER && sv_eq_cstr(m->name, "equals") && m->param_count == 1 && is_object_t(m->params[0])) {
            return m;
        }
    }
    return NULL;
}

/* Hierarchy roots: the first class that derives Object (not an interface). */
static bool is_root(const ClassSym *c) { return !c->is_interface && !c->superclass; }

/* Does the class define coil_equals: every class outside hierarchies; in a
 * hierarchy the root, and classes declaring their own equals(Object). */
static bool defines_coil_equals(const ClassSym *c) {
    if (c->is_interface) return false;
    return !c->in_hierarchy || is_root(c) || user_equals(c);
}

static bool has_body(const MethodSym *m) { return !m->decl || m->decl->body; }

static bool is_bean(const ClassSym *c) { return c->is_application || c->is_component; }

/* Set by codegen_cpp: the program has a database (codegen_uses_data). */
static bool uses_data;

/* The topmost class of c's chain with @Transactional methods, if any: it
 * holds the application's database. */
static const ClassSym *database_holder(const ClassSym *c) {
    const ClassSym *found = NULL;
    for (; uses_data && c; c = c->superclass ? c->superclass->cls : NULL) {
        if (c->transactional) found = c;
    }
    return found;
}

/* The topmost class of c's chain with @Async methods: it holds the
 * application's executor. */
static const ClassSym *executor_holder(const ClassSym *c) {
    const ClassSym *found = NULL;
    for (; c; c = c->superclass ? c->superclass->cls : NULL) {
        if (c->has_async) found = c;
    }
    return found;
}

/* The topmost class of c's chain that has a monitor: it holds it. */
static const ClassSym *monitor_holder(const ClassSym *c) {
    const ClassSym *found = NULL;
    for (; c; c = c->superclass ? c->superclass->cls : NULL) {
        if (c->has_monitor) found = c;
    }
    return found;
}

/* Can the component's methods use the application's database, also through
 * the components it has? Those don't form a circle. */
static bool reaches_database(const ClassSym *c) {
    if (c->is_repository || c->needs_data) return true;
    for (; uses_data && c; c = c->superclass ? c->superclass->cls : NULL) {
        if (c->transactional) return true;
        for (size_t i = 0; i < c->field_count; i++) {
            if (c->fields[i]->type.kind == TY_OBJECT && c->fields[i]->type.cls->needs_data) return true;
            if (is_shared_field(c->fields[i]) && reaches_database(c->fields[i]->type.cls)) return true;
        }
    }
    return false;
}

/* The monitor that calling m locks: the object's, the class's or none. */
static const char *locked_by(const MethodSym *m) {
    if (is_static(m->modifiers)) return m->modifiers & MOD_SYNCHRONIZED ? "coil_class_monitor" : NULL;
    return m->owner->guarded || (m->modifiers & MOD_SYNCHRONIZED) ? "this->coil_monitor" : NULL;
}

static const MethodSym *own_method(const ClassSym *c, const char *name);
static void emit_c_string(Gen *g, const char *s);
static void emit_member_of(Gen *g, const ClassSym *c, const ClassSym *owner);
static bool uses_validation; /* the program has constraints */

/* Classes that get a coil_validate(). */
static bool has_checks(const ClassSym *c) {
    return uses_validation && !c->is_interface && !c->is_enum && !c->prelude && c->library == LIB_NONE;
}

/* The status of the exceptions of coil.web, as Spring's
 * DefaultHandlerExceptionResolver has it; 0: none. */
static bool is_security_error(const ClassSym *c) {
    return c->prelude &&
           (strcmp(c->display, "AuthenticationException") == 0 || strcmp(c->display, "AccessDeniedException") == 0);
}

static int web_status(const ClassSym *c) {
    static const struct {
        const char *name;
        int status;
    } list[] = {
        {"MissingServletRequestParameterException", 400}, {"MissingRequestHeaderException", 400},
        {"HttpMessageNotReadableException", 400}, {"MethodArgumentTypeMismatchException", 400},
        {"MethodArgumentNotValidException", 400}, {"HandlerMethodValidationException", 400},
        {"NoHandlerFoundException", 404}, {"HttpRequestMethodNotSupportedException", 405},
        {"MissingServletRequestPartException", 400}, {"MaxUploadSizeExceededException", 413},
        {"NoResourceFoundException", 404},
    };
    for (size_t i = 0; c->prelude && i < sizeof list / sizeof *list; i++) {
        if (strcmp(c->display, list[i].name) == 0) return list[i].status;
    }
    return 0;
}

static bool has_status(const ClassSym *c) {
    if (c->status.cpp || web_status(c) || (c->prelude && strcmp(c->display, "ResponseStatusException") == 0)) return true;
    for (size_t i = 0; i < c->superclass_count; i++) {
        if (has_status(c->supers[i].cls)) return true;
    }
    return false;
}

/* coil_status(): @ResponseStatus of an exception class, or ResponseStatusException's status. */
static void emit_status_override(Gen *g, const ClassSym *c) {
    const char *head = "    bool coil_status([[maybe_unused]] ::coil::Int &s, [[maybe_unused]] ::coil::String &r) override {";
    if (c->status.cpp) {
        sb_printf(g->out, "%s\n        s = %s;\n        r = ", head, c->status.cpp);
        emit_c_string(g, c->status.reason ? c->status.reason : "");
        sb_append(g->out, ";\n        return true;\n    }\n");
    } else if (web_status(c)) {
        sb_printf(g->out, "%s\n        s = %d;\n        return true;\n    }\n", head, web_status(c));
    } else if (c->prelude && strcmp(c->display, "ResponseStatusException") == 0) {
        sb_printf(g->out, "%s\n        auto status = this->", head);
        emit_method_name(g, own_method(c, "getStatusCode"));
        sb_append(g->out, "();\n        auto reason = this->");
        emit_method_name(g, own_method(c, "getReason"));
        sb_append(g->out, "();\n        if (status.is_null()) return false;\n        s = status.unchecked();\n"
                          "        if (!reason.is_null()) r = reason.unchecked();\n        return true;\n    }\n");
    } else if (c->superclass_count > 1) {
        /* Several superclasses may have one: the first counts. */
        for (size_t i = 0; i < c->superclass_count; i++) {
            if (!has_status(c->supers[i].cls)) continue;
            sb_append(g->out, "    bool coil_status(::coil::Int &s, ::coil::String &r) override { return ");
            emit_class_name(g, c->supers[i].cls);
            sb_append(g->out, "::coil_status(s, r); }\n");
            return;
        }
    }
}

/* The no-argument constructor Jackson creates a request body with, if any. */
static const MethodSym *json_ctor(const ClassSym *c) {
    if (c->is_inner) return NULL; /* it needs an outer object, as in Jackson */
    for (size_t i = 0; i < c->ctor_count; i++) {
        if (c->ctors[i]->param_count == 0) return c->ctors[i];
    }
    return NULL;
}

/* A functional interface's lambda adapter: I_coil_lambda(owner, f) makes an
 * I whose method calls f (see runtime/include/coil/util/function.hpp). */
static void emit_lambda_adapter(Gen *g, const ClassSym *c) {
    const MethodSym *sam = c->sam;
    StrBuf iface = {0}, head = {0}, targs = {0};
    Gen tg = *g;
    tg.out = &iface;
    emit_self_type(&tg, c);
    sb_append(&head, "template <");
    for (unsigned i = 0; i < c->tparam_count; i++) {
        sb_printf(&head, "class coil_tp_%s, ", c->tparams[i]);
        sb_printf(&targs, "coil_tp_%s, ", c->tparams[i]);
    }
    sb_append(&head, "class L>\n");
    sb_append(&targs, "L");
    const char *n = iface.data;
    sb_append(g->out, head.data);
    sb_append(g->out, "class ");
    emit_cls_ident(g, c);
    sb_printf(g->out, "_coil_fn final : public ::coil::rt::LambdaBase<%s> {\npublic:\n    ", n);
    emit_cls_ident(g, c);
    sb_printf(g->out, "_coil_fn(const char *owner, L f) : ::coil::rt::LambdaBase<%s>(owner), f_(std::move(f)) {}\n    ", n);
    Type ret = type_in_class(sam->ret, sam->owner, c);
    emit_storage_type(g, ret);
    sb_append(g->out, " ");
    emit_method_name(g, sam);
    sb_append(g->out, "(");
    for (size_t k = 0; k < sam->param_count; k++) {
        if (k) sb_append(g->out, ", ");
        emit_storage_type(g, type_in_class(sam->params[k], sam->owner, c));
        sb_printf(g->out, " coil_b%zu", k);
    }
    sb_append(g->out, ") override { return f_(");
    for (size_t k = 0; k < sam->param_count; k++) sb_printf(g->out, "%sstd::move(coil_b%zu)", k ? ", " : "", k);
    sb_append(g->out, "); }\n    ");
    emit_cls_ident(g, c);
    sb_append(g->out, "_coil_fn *coil_clone() const override { return new ");
    emit_cls_ident(g, c);
    sb_append(g->out, "_coil_fn(*this); }\n\nprivate:\n    L f_;\n};\n");
    sb_append(g->out, head.data);
    emit_cls_ident(g, c);
    sb_printf(g->out, "_coil_fn<%s> ", targs.data);
    emit_cls_ident(g, c);
    sb_append(g->out, "_coil_lambda(const char *owner, L f) {\n    return ");
    emit_cls_ident(g, c);
    sb_printf(g->out, "_coil_fn<%s>(owner, std::move(f));\n}\n", targs.data);
    sb_free(&iface);
    sb_free(&head);
    sb_free(&targs);
}

/* Set by codegen_cpp: some class has several superclasses, which may share
 * one (a C++ virtual base). A shared one is constructed once, by the first
 * super(...) that reaches it: coil_ready tells. */
static bool multi_super;

static bool has_ready(const ClassSym *c) { return multi_super && c->is_throwable; }

/* Does c declare coil_outer, the object it was created with? (An inner
 * class that extends another inner class uses its superclass's.) */
static bool keeps_outer(const ClassSym *c) {
    if (c->is_anon) return c->uses_outer;
    return c->is_inner && !(c->superclass && c->superclass->cls->is_inner);
}

/* mocked<R>(this->coil_mock, "find(Int)", {arg(id)}): m as class c has it. */
static void emit_mock_call(Gen *g, const MethodSym *m, const ClassSym *c, bool numbered) {
    sb_append(g->out, "::coil::test::mocked<");
    emit_storage_type(g, type_in_class(m->ret, m->owner, c));
    sb_printf(g->out, ">(this->coil_mock, \"" SV_FMT "(", SV_ARG(m->name));
    for (size_t k = 0; k < m->param_count; k++) {
        sb_printf(g->out, "%s%s", k ? ", " : "", type_name(type_in_class(m->params[k], m->owner, c)));
    }
    sb_append(g->out, ")\", {");
    for (size_t k = 0; k < m->param_count; k++) {
        sb_append(g->out, k ? ", ::coil::test::arg(" : "::coil::test::arg(");
        if (numbered) sb_printf(g->out, "coil_b%zu", k);
        else emit_param_name(g, m, k);
        sb_append(g->out, ")");
    }
    sb_append(g->out, "})");
}

/* A default method that c has from an interface: for a mock to answer it, c
 * needs an override. */
static void emit_mocked_default(Gen *g, const ClassSym *c, const MethodSym *m) {
    sb_append(g->out, "    ");
    emit_storage_type(g, type_in_class(m->ret, m->owner, c));
    sb_append(g->out, " ");
    emit_method_name(g, m);
    sb_append(g->out, "(");
    for (size_t k = 0; k < m->param_count; k++) {
        if (k) sb_append(g->out, ", ");
        emit_storage_type(g, type_in_class(m->params[k], m->owner, c));
        sb_printf(g->out, " coil_b%zu", k);
    }
    sb_append(g->out, ") override {\n        if (this->coil_mock) return ");
    emit_mock_call(g, m, c, true);
    sb_append(g->out, ";\n        return this->");
    emit_cls_ident(g, m->owner); /* found as a base class */
    sb_append(g->out, "::");
    emit_method_name(g, m);
    sb_append(g->out, "(");
    for (size_t k = 0; k < m->param_count; k++) sb_printf(g->out, "%scoil_b%zu", k ? ", " : "", k);
    sb_append(g->out, ");\n    }\n");
}

/* Does c hold the state of mocks? The topmost class that has mocks below it does. */
static bool holds_mock(const ClassSym *c) {
    return c->mock_hooks && !(c->superclass && c->superclass->cls->mock_hooks);
}

static void emit_class_def(Gen *g, const ClassSym *c) {
    open_namespace(g, c->package);
    emit_class_template(g, c);
    sb_append(g->out, "class ");
    emit_cls_ident(g, c);
    /* Hierarchy classes derive Poly virtually (interfaces share it), and are
     * held on the heap when a variable may hold a subclass. */
    size_t first_iface = 0;
    if (c->is_throwable && c->superclass_count) {
        /* Virtual bases: classes with several superclasses share Throwable. */
        for (size_t i = 0; i < c->superclass_count; i++) {
            sb_append(g->out, i ? ", public virtual " : " : public virtual ");
            emit_type(g, c->supers[i]);
        }
        first_iface = c->superclass_count;
    } else if (c->is_interface) {
        sb_append(g->out, " : public virtual ::coil::Poly");
    } else if (c->superclass) {
        sb_append(g->out, " : public ");
        emit_type(g, *c->superclass);
        first_iface = 1;
    } else if (c->in_hierarchy) {
        sb_append(g->out, " : public ::coil::Object, public virtual ::coil::Poly");
    } else {
        sb_append(g->out, " : public ::coil::Object");
    }
    for (size_t i = first_iface; i < c->super_count; i++) {
        sb_append(g->out, ", public virtual ");
        emit_type(g, c->supers[i]);
    }
    if (holds_mock(c)) sb_append(g->out, ", public ::coil::test::Mocked");
    sb_append(g->out, " {\npublic:\n");
    if (c->mocked) {
        sb_append(g->out, "    static ::coil::Nullable<");
        emit_cls_ident(g, c);
        sb_append(g->out, "> coil_mock_new();\n");
    }
    if (c->logger) {
        sb_printf(g->out, "    static inline const ::coil::Logger log{\"%s\"};\n", c->qualified);
    }
    /* For Class<X>, coil.boot and ClassCastException messages. */
    sb_printf(g->out, "    static constexpr const char *coil_qualified = \"%s\";\n", shown_name(c));
    sb_printf(g->out, "    static constexpr const char *coil_simple = \"" SV_FMT "\";\n", SV_ARG(c->name));
    if (c->in_hierarchy) {
        sb_append(g->out, "    ");
        emit_cls_ident(g, c);
        if (c->is_abstract) {
            sb_append(g->out, " *coil_clone() const override = 0;\n");
        } else {
            sb_append(g->out, " *coil_clone() const override { return new ");
            emit_cls_ident(g, c);
            sb_append(g->out, "(*this); }\n");
        }
        if (c->prelude) {
            sb_printf(g->out, "    const char *coil_class_name() const override { return this->coil_alias ? "
                              "this->coil_alias : \"%s\"; }\n", c->display);
        } else if (!c->is_interface) {
            sb_printf(g->out, "    const char *coil_class_name() const override { return \"%s\"; }\n", shown_name(c));
        }
        if (is_root(c)) sb_append(g->out, "    const ::coil::Object &coil_obj() const override { return *this; }\n");
    }
    if (has_ready(c)) sb_append(g->out, "    bool coil_ready = false;\n");
    if (c->table && c->entity_root == c) sb_append(g->out, "    bool coil_reference = false; // only the id was loaded\n");
    if (keeps_outer(c)) {
        /* The object it was created with, which it follows when that one is copied. */
        sb_append(g->out, "    ");
        emit_cls_ident(g, c->outer);
        sb_append(g->out, " *coil_outer = nullptr;\n");
        sb_printf(g->out, "    void coil_reparent(const void *coil_old, void *coil_now)%s {\n"
                          "        if (coil_outer == coil_old) coil_outer = static_cast<",
                  c->in_hierarchy ? " override" : "");
        emit_cls_ident(g, c->outer);
        sb_append(g->out, " *>(coil_now);\n    }\n");
    }
    if (c->is_anon) {
        /* What it was created with: copies of the creator's locals. */
        for (size_t i = 0; i < c->capture_count; i++) {
            const AnonCapture *k = &c->captures[i];
            sb_append(g->out, "    ");
            emit_storage_type(g, k->type);
            sb_append(g->out, " coil_cap_");
            emit_ident(g, k->name);
            if (k->local_id) sb_printf(g->out, "_coilp%u", k->local_id);
            sb_append(g->out, ";\n");
        }
    }
    if (c->is_enum) {
        /* Which constant this is: equals, ==, switch and compareTo go by it. */
        sb_append(g->out, "    static constexpr bool coil_enum = true;\n"
                          "    ::coil::Int coil_ordinal = 0;\n"
                          "    const char *coil_name = \"\";\n    ::coil::Int coil_cmp(const ");
        emit_cls_ident(g, c);
        sb_append(g->out, " &o) const { return this->coil_ordinal - o.coil_ordinal; }\n");
    }
    if (c->prelude && !c->superclass) {
        sb_append(g->out, "    ::coil::String coil_trace() override;\n"
                          "    std::shared_ptr<const ::coil::Any> coil_cause() override;\n"
                          "    const char *coil_alias = nullptr; // a runtime error's class, if it is not emitted\n");
    }
    if (c->is_throwable) emit_status_override(g, c);
    if (is_bean(c)) {
        sb_append(g->out, "    static ");
        emit_cls_ident(g, c);
        sb_append(g->out, " coil_boot_new(::coil::boot::Injector &coil_inject);\n"
                          "    void coil_boot_inject(::coil::boot::Injector &coil_inject);\n"
                          "    void coil_boot_init(const ::coil::String &coil_bean);\n"
                          "    void coil_boot_destroy(const ::coil::String &coil_bean);\n");
    }
    if (c->binds) {
        sb_printf(g->out, "    static constexpr bool coil_binds_new = %s;\n", c->is_record ? "true" : "false");
        if (!c->is_record) sb_append(g->out, "    void coil_bind(::coil::boot::Binder &coil_b);\n");
        if (c->is_record || (json_ctor(c) && !c->is_abstract)) {
            sb_append(g->out, "    static ");
            emit_cls_ident(g, c);
            sb_append(g->out, " coil_bind_new(::coil::boot::Binder &coil_b);\n");
        }
    }
    if (database_holder(c) == c) sb_append(g->out, "    std::shared_ptr<::coil::data::Database> coil_db;\n");
    if (monitor_holder(c) == c) sb_append(g->out, "    ::coil::rt::Monitor coil_monitor;\n");
    if (executor_holder(c) == c) {
        sb_append(g->out, "    ::std::shared_ptr<::coil::boot::detail::TaskExecutor> coil_executor;\n");
    }
    if (c->has_class_monitor) sb_append(g->out, "    static inline ::coil::rt::Monitor coil_class_monitor;\n");
    if (c->is_application) sb_append(g->out, "    static void coil_boot_context(::coil::boot::Context &coil_ctx);\n");
    for (size_t i = 0; i < c->method_count; i++) {
        const MethodSym *m = c->methods[i];
        if (!m->route_path && !m->handles_ann) continue;
        sb_printf(g->out, "    static void coil_route%u(", m->route_index);
        emit_cls_ident(g, c);
        sb_printf(g->out, " &coil_bean, ::coil::web::Exchange &coil_x%s);\n",
                  m->handles_ann ? ", const ::coil::web::ErrorChain &coil_e" : "");
    }
    if (c->handled_count) {
        sb_append(g->out, "    static bool coil_handle_error(");
        emit_cls_ident(g, c);
        sb_append(g->out, " &coil_bean, ::coil::web::Exchange &coil_x, const ::coil::web::ErrorChain &coil_e, "
                          "std::size_t coil_level);\n");
    }
    if (has_checks(c)) {
        sb_append(g->out, "    void coil_validate(::coil::validation::Walk &coil_w);\n");
        if (c->in_hierarchy) {
            sb_append(g->out, "    void coil_validate_any(::coil::validation::Walk &coil_w) override { "
                              "coil_validate(coil_w); }\n");
        }
    }
    if (g->web) sb_append(g->out, "    void coil_json(::coil::web::JsonWriter &coil_w);\n");
    if (g->web && c->in_hierarchy && !c->is_interface) {
        sb_append(g->out, "    bool coil_json_any(::coil::web::JsonWriter &coil_w) override {\n"
                          "        coil_json(coil_w);\n        return true;\n    }\n");
    }
    if (g->web) {
        sb_append(g->out, "    void coil_json_read(const ::coil::web::JsonValue &coil_v);\n");
        if ((json_ctor(c) || c->is_record) && !c->is_abstract) {
            sb_append(g->out, "    static ");
            emit_cls_ident(g, c);
            sb_append(g->out, " coil_json_new();\n");
        }
    }
    for (size_t i = 0; i < c->field_count; i++) {
        const FieldSym *f = c->fields[i];
        sb_append(g->out, "    ");
        if (is_static(f->modifiers)) sb_append(g->out, "static ");
        if (is_const_field(f)) sb_append(g->out, "const ");
        if (is_shared_field(f)) {
            sb_append(g->out, "::coil::Shared<");
            emit_type(g, f->type);
            sb_append(g->out, ">");
        } else {
            emit_storage_type(g, f->type);
        }
        sb_append(g->out, " ");
        emit_field_name(g, f);
        sb_append(g->out, ";\n");
    }
    /* Constructor k: coil_newk creates an object and runs coil_initk on it
     * (subclasses run their superclass's coil_init too). */
    for (size_t i = 0; i < c->ctor_count; i++) {
        const MethodSym *m = c->ctors[i];
        if (!c->is_abstract) {
            sb_append(g->out, "    static ");
            emit_cls_ident(g, c);
            sb_printf(g->out, " coil_new%u", m->overload);
            new_outer = c->is_inner ? c->outer : NULL;
            emit_params(g, m);
            new_outer = NULL;
            sb_append(g->out, ";\n");
        }
        sb_printf(g->out, "    void coil_init%u", m->overload);
        emit_params(g, m);
        sb_append(g->out, ";\n");
    }
    if (!c->is_interface) sb_append(g->out, "    void coil_fields();\n");
    const char *ov = c->in_hierarchy ? " override" : "";
    if (!c->in_hierarchy || is_root(c)) {
        sb_printf(g->out, "    ::coil::String coil_str()%s;\n    ::coil::Int coil_hash()%s;\n", ov, ov);
    }
    if (!c->in_hierarchy) {
        sb_append(g->out, "    bool coil_eq(const ");
        emit_cls_ident(g, c);
        sb_append(g->out, " &o);\n");
    }
    if (defines_coil_equals(c)) sb_printf(g->out, "    bool coil_equals(const ::coil::ObjView &o)%s;\n", ov);
    for (size_t i = 0; i < c->method_count; i++) {
        const MethodSym *m = c->methods[i];
        if (!has_cpp_method(m)) continue;
        sb_append(g->out, "    ");
        if (m->kind == MK_BRIDGE) {
            /* Another name (or interface) for the method that implements it. */
            emit_storage_type(g, m->ret);
            sb_append(g->out, " ");
            emit_method_name(g, m);
            emit_params(g, m);
            sb_append(g->out, " override;\n");
            continue;
        }
        emit_method_template(g, m);
        if (is_static(m->modifiers)) sb_append(g->out, "static ");
        if (m->is_virtual) sb_append(g->out, "virtual ");
        emit_storage_type(g, m->ret);
        sb_append(g->out, " ");
        emit_method_name(g, m);
        emit_params(g, m);
        if (m->cpp_override) sb_append(g->out, " override");
        if (!has_body(m)) sb_append(g->out, " = 0");
        sb_append(g->out, ";\n");
    }
    for (size_t i = 0; c->mocked && !c->is_abstract && i < c->vis_count; i++) {
        const MethodSym *m = c->vis[i];
        if (m->owner->is_interface && m->owner->library == LIB_NONE && !m->is_abstract && !is_static(m->modifiers) &&
            m->kind == MK_USER && !m->tparam_count && !(m->modifiers & MOD_PRIVATE)) {
            emit_mocked_default(g, c, m);
        }
    }
    if (c->has_inner && !c->is_interface) {
        /* Last, so that copying the object first copies its fields. */
        sb_append(g->out, "    void coil_adopt(const ");
        emit_cls_ident(g, c);
        sb_append(g->out, " *coil_old);\n    ::coil::rt::OuterSelf<");
        emit_cls_ident(g, c);
        sb_append(g->out, "> coil_self{this};\n");
    }
    sb_append(g->out, "};\n");
    if (c->is_functional && c->sam) emit_lambda_adapter(g, c);
    sb_append(g->out, "}\n\n");
}

static void emit_static_field_def(Gen *g, const FieldSym *f) {
    g->src = f->owner->src;
    open_namespace(g, f->owner->package);
    if (is_const_field(f)) sb_append(g->out, "const ");
    emit_storage_type(g, f->type);
    sb_append(g->out, " ");
    emit_cls_ident(g, f->owner);
    sb_append(g->out, "::");
    emit_field_name(g, f);
    g->cls = f->owner;
    if (f->enum_constant) {
        sb_append(g->out, " = ::coil::rt::enum_constant(");
        emit_any(g, f->decl->init);
        sb_printf(g->out, ", %u, \"" SV_FMT "\");\n}\n", f->ordinal, SV_ARG(f->name));
        return;
    }
    if (f->decl->init) {
        sb_append(g->out, " = ");
        StrBuf decls = {0};
        Gen dg = *g;
        dg.out = &decls;
        hoist_expr(&dg, f->decl->init, 1);
        if (decls.len) {
            /* Pattern variables need a scope: an immediately invoked lambda. */
            sb_append(g->out, "[]() {\n");
            sb_append(g->out, decls.data);
            sb_append(g->out, "    return ");
            emit_storage_type(g, f->type);
            sb_append(g->out, "(");
            emit_any(g, f->decl->init);
            sb_append(g->out, ");\n}()");
        } else {
            emit_any(g, f->decl->init);
        }
        sb_free(&decls);
    } else {
        sb_append(g->out, "{}");
    }
    sb_append(g->out, ";\n}\n");
}

/* "Ret Class::name(params) " */
static void emit_def_head(Gen *g, const ClassSym *c, const char *ret, const char *name, const MethodSym *m) {
    emit_class_template(g, c);
    sb_append(g->out, ret);
    sb_append(g->out, " ");
    emit_self_type(g, c);
    sb_append(g->out, "::");
    sb_append(g->out, name);
    if (m) {
        emit_params(g, m);
    } else {
        sb_append(g->out, "()");
    }
    sb_append(g->out, " ");
}

/* The class's equals(C other): declared, or the implicit one. */
static const MethodSym *find_equals(const ClassSym *c) {
    for (size_t i = 0; i < c->method_count; i++) {
        const MethodSym *m = c->methods[i];
        if (m->kind == MK_EQUALS) return m;
        if (m->kind == MK_USER && sv_eq_cstr(m->name, "equals") && m->param_count == 1 &&
            m->params[0].kind == TY_OBJECT && m->params[0].cls == c) {
            return m;
        }
    }
    return NULL;
}

/* Runs a superclass's constructor: a super(...) statement, or `ctor`. */
static void emit_super_init(Gen *g, const ClassSym *c, const Type *sup, const Stmt *call, const MethodSym *ctor) {
    int depth = 1;
    if (has_ready(c)) {
        sb_append(g->out, "    if (!this->");
        emit_type(g, *sup);
        sb_append(g->out, "::coil_ready) {\n");
        depth = 2;
    }
    if (call) {
        emit_stmt(g, call, depth);
    } else {
        indent(g, depth);
        sb_append(g->out, "this->");
        emit_type(g, *sup);
        sb_printf(g->out, "::coil_init%u();\n", ctor->overload);
    }
    if (has_ready(c)) sb_append(g->out, "    }\n");
}

/* Instance field initializers (declaration order), toString support and
 * the constructors of one class. */
static void emit_object_support(Gen *g, const ClassSym *c) {
    g->src = c->src;
    g->cls = c;
    if (c->is_interface) return;
    open_namespace(g, c->package);

    emit_def_head(g, c, "void", "coil_fields", NULL);
    sb_append(g->out, "{\n");
    for (size_t i = 0; i < c->field_count; i++) {
        const FieldSym *f = c->fields[i];
        if (is_static(f->modifiers) || !f->decl->init) continue;
        hoist_expr(g, f->decl->init, 1);
        sb_append(g->out, "    this->");
        emit_field_name(g, f);
        sb_append(g->out, " = ");
        emit_any(g, f->decl->init);
        sb_append(g->out, ";\n");
    }
    sb_append(g->out, "}\n\n");

    if (c->has_inner) {
        /* Copied or moved from coil_old: the inner objects its fields hold keep this one now. */
        sb_append(g->out, "void ");
        emit_self_type(g, c);
        sb_append(g->out, "::coil_adopt([[maybe_unused]] const ");
        emit_self_type(g, c);
        sb_append(g->out, " *coil_old) {\n");
        for (size_t i = 0; i < c->field_count; i++) {
            const FieldSym *f = c->fields[i];
            if (f->owner != c || is_static(f->modifiers) || is_shared_field(f) || is_builtin_type(f->type)) continue;
            sb_append(g->out, "    ::coil::rt::reparent(this->");
            emit_field_name(g, f);
            sb_append(g->out, ", coil_old, this);\n");
        }
        sb_append(g->out, "}\n\n");
    }

    /* toString() and hashCode() for printing, Set elements and Map keys
     * (hierarchy classes inherit the root's, which call the methods virtually). */
    if (!c->in_hierarchy || is_root(c)) {
        emit_def_head(g, c, "::coil::String", "coil_str", NULL);
        sb_append(g->out, "{\n    return ::coil::rt::str(this->");
        emit_method_name(g, c->to_string);
        sb_append(g->out, "());\n}\n\n");
        emit_def_head(g, c, "::coil::Int", "coil_hash", NULL);
        sb_append(g->out, "{\n    return (this->");
        emit_method_name(g, c->hash_code);
        sb_append(g->out, "()).get(\"hashCode()\");\n}\n\n");
    }
    /* equals(Object) as the runtime calls it: the class's own, the older
     * equals(C), or identity. */
    if (defines_coil_equals(c)) {
        emit_def_head(g, c, "bool", "coil_equals", NULL);
        sb_append(g->out, "\n");
        g->out->len -= 4; /* "() \n": the parameter goes in the parentheses */
        sb_append(g->out, "([[maybe_unused]] const ::coil::ObjView &o) {\n");
        const MethodSym *ue = user_equals(c), *eq = ue ? NULL : find_equals(c);
        if (ue) {
            sb_append(g->out, "    return (this->");
            emit_method_name(g, ue);
            sb_append(g->out, "(::coil::rt::any_of(o))).get(\"equals()\");\n}\n\n");
        } else if (eq && eq->kind != MK_EQUALS) {
            sb_append(g->out, "    const auto *p = o.template as<");
            emit_self_type(g, c);
            sb_append(g->out, ">();\n    return p && (this->");
            emit_method_name(g, eq);
            sb_append(g->out, "(*p)).get(\"equals()\");\n}\n\n");
        } else if (c->is_enum || c->is_record) {
            /* A constant is equal to its copies; a record, to one with equal components. */
            sb_append(g->out, "    const auto *p = o.template as<");
            emit_self_type(g, c);
            sb_append(g->out, ">();\n    return p");
            if (c->is_enum) sb_append(g->out, " && p->coil_ordinal == this->coil_ordinal");
            for (size_t i = 0; c->is_record && i < c->field_count; i++) {
                const FieldSym *f = c->fields[i];
                if (f->modifiers & MOD_STATIC) continue;
                sb_append(g->out, " && ::coil::rt::jeq(this->");
                emit_field_name(g, f);
                sb_append(g->out, ", p->");
                emit_field_name(g, f);
                sb_append(g->out, ")");
            }
            sb_append(g->out, ";\n}\n\n");
        } else {
            sb_append(g->out, "    return o.object() == static_cast<const void *>(static_cast<const ::coil::Object *>(this));\n}\n\n");
        }
    }

    if (!c->in_hierarchy) {
        /* Equality for Set elements and Map keys. */
        emit_def_head(g, c, "bool", "coil_eq", NULL);
        g->out->len -= 3;
        sb_append(g->out, "(const ");
        emit_self_type(g, c);
        sb_append(g->out, " &o) {\n    return this->coil_equals(::coil::rt::view(o));\n}\n\n");
    }

    StrBuf cls = {0};
    Gen cg = *g;
    cg.out = &cls;
    emit_self_type(&cg, c);
    for (size_t i = 0; i < c->ctor_count; i++) {
        const MethodSym *m = c->ctors[i];
        char name[32];
        if (!c->is_abstract) {
            snprintf(name, sizeof name, "coil_new%u", m->overload);
            new_outer = c->is_inner ? c->outer : NULL;
            emit_def_head(g, c, cls.data, name, m);
            new_outer = NULL;
            sb_printf(g->out, "{\n    %s self;\n", cls.data);
            if (c->is_inner) sb_append(g->out, "    self.coil_outer = coil_outer_arg;\n");
            sb_printf(g->out, "    self.coil_init%u(", m->overload);
            for (size_t k = 0; k < m->param_count; k++) {
                sb_append(g->out, k ? ", std::move(" : "std::move(");
                emit_param_name(g, m, k);
                sb_append(g->out, ")");
            }
            sb_append(g->out, ");\n    return self;\n}\n\n");
        }

        snprintf(name, sizeof name, "coil_init%u", m->overload);
        emit_def_head(g, c, "void", name, m);
        sb_append(g->out, "{\n");
        /* As in Java: the superclass's constructor, then the field
         * initializers (unless this(...) runs them), then the body. */
        if (has_ready(c)) {
            sb_append(g->out, "    this->");
            emit_class_name(g, c);
            sb_append(g->out, "::coil_ready = true;\n");
        }
        size_t skip = m->this_call ? 0 : m->lead;
        /* Several superclasses: the calls as written, then the implicit ones,
         * so a written one decides about what the superclasses share. */
        for (size_t k = 0; k < skip; k++) {
            const Stmt *call = m->decl->body->as.block.items[k];
            const Type *sup = &c->supers[call->as.expr->as.call.callee->as.super_.index];
            emit_super_init(g, c, sup, call, NULL);
        }
        for (size_t s = 0; s < c->superclass_count && !m->this_call; s++) {
            if (!m->super_calls[s]) emit_super_init(g, c, &c->supers[s], NULL, m->super_ctors[s]);
        }
        if (!m->this_call) sb_append(g->out, "    this->coil_fields();\n");
        if (m->decl) {
            const StmtList *body = &m->decl->body->as.block;
            for (size_t k = skip; k < body->count; k++) emit_stmt(g, body->items[k], 1);
        }
        sb_append(g->out, "}\n\n");
    }
    sb_free(&cls);
    sb_append(g->out, "}\n\n");
}

/* A C string literal for arbitrary text. Octal escapes are always three
 * digits, so a following digit never extends them. */
static void emit_c_string(Gen *g, const char *s) {
    sb_append(g->out, "\"");
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p == '"' || *p == '\\') {
            char esc[2] = {'\\', (char)*p};
            sb_append_n(g->out, esc, 2);
        } else if (*p == '?') {
            sb_append(g->out, "\\?");
        } else if (*p < 0x20 || *p == 0x7F) {
            sb_printf(g->out, "\\%03o", *p);
        } else {
            sb_append_n(g->out, (const char *)p, 1);
        }
    }
    sb_append(g->out, "\"");
}

/* Where @Profile decides which bean it is: coil_inject.shared_of<D, A, B>(where, "T", name, {"a", "b"}). */
static void emit_choice(Gen *g, const Wire *w, Type t, const char *where, StrView name, bool shared) {
    sb_printf(g->out, "coil_inject.%s<", shared ? "shared_of" : "copy_of");
    emit_type(g, t);
    for (size_t i = 0; i < w->choice_count; i++) {
        sb_append(g->out, ", ");
        emit_type(g, w->choices[i].type);
    }
    sb_printf(g->out, ">(\"%s\", \"%s\", \"" SV_FMT "\", {", where, t.cls->qualified, SV_ARG(name));
    for (size_t i = 0; i < w->choice_count; i++) {
        if (i) sb_append(g->out, ", ");
        emit_c_string(g, w->choices[i].name);
    }
    sb_append(g->out, "})");
}

/* The arguments the container passes to a bean's constructor or a @Bean
 * method: beans, or @Value properties. */
static void emit_injected_args(Gen *g, const MethodSym *m) {
    sb_append(g->out, "(");
    for (size_t k = 0; k < m->param_count; k++) {
        const Wire *w = m->wires ? &m->wires[k] : NULL;
        char where[160];
        if (m->bean_ann) {
            snprintf(where, sizeof where, "method '%.*s' parameter %zu", (int)m->name.len, m->name.ptr, k);
        } else {
            snprintf(where, sizeof where, "constructor parameter %zu", k);
        }
        if (k) sb_append(g->out, ", ");
        if (w && w->builtin) {
            sb_append(g->out, w->builtin);
        } else if (w && w->value) {
            sb_append(g->out, "coil_inject.value<");
            emit_type(g, m->params[k]);
            sb_printf(g->out, ">(\"%s\", ", where);
            emit_c_string(g, w->value);
            sb_append(g->out, ")");
        } else if (w && w->choices) {
            emit_choice(g, w, m->params[k], where, m->decl->params[k].name, m->shared_params && m->shared_params[k]);
        } else if (w && w->bean) {
            bool shared = m->shared_params && m->shared_params[k];
            sb_printf(g->out, "coil_inject.%s<", shared ? "shared" : "copy");
            emit_type(g, w->type);
            sb_append(g->out, ", ");
            emit_type(g, m->params[k]);
            sb_printf(g->out, ">(\"%s\", ", where);
            emit_c_string(g, w->bean);
            sb_append(g->out, ")");
        } else {
            sb_append(g->out, "::coil::null"); /* in no application: never created */
        }
    }
    sb_append(g->out, ")");
}

/* Reads a @ConfigurationProperties bean's settings. */
static void emit_binder(Gen *g, const ClassSym *c) {
    sb_append(g->out, "    ::coil::boot::Binder coil_b(coil_inject.state(), ");
    emit_c_string(g, c->config_prefix ? c->config_prefix : "");
    sb_append(g->out, ", coil_inject.bean());\n");
}

/* coil.boot hooks of an @Application class: create the bean, inject its
 * @Value fields, call its @PostConstruct / @PreDestroy methods. */
static void emit_boot_support(Gen *g, const ClassSym *c) {
    open_namespace(g, c->package);
    StrBuf cls = {0};
    Gen cg = {&cls, NULL, false, NULL, NULL};
    emit_cls_ident(&cg, c);

    emit_class_template(g, c);
    sb_printf(g->out, "%s ", cls.data);
    emit_self_type(g, c);
    sb_append(g->out, "::coil_boot_new([[maybe_unused]] ::coil::boot::Injector &coil_inject) {\n");
    if (c->config_ann && c->is_record) {
        emit_binder(g, c);
        sb_printf(g->out, "    return %s::coil_bind_new(coil_b);\n}\n\n", cls.data);
    } else {
        sb_printf(g->out, "    return %s::coil_new%u", cls.data, c->boot_ctor->overload);
        emit_injected_args(g, c->boot_ctor);
        sb_append(g->out, ";\n}\n\n");
    }
    sb_free(&cls);

    sb_append(g->out, "void ");
    emit_cls_ident(g, c);
    sb_append(g->out, "::coil_boot_inject([[maybe_unused]] ::coil::boot::Injector &coil_inject) {\n");
    if (database_holder(c)) sb_append(g->out, "    this->coil_db = ::coil::boot::database_of(coil_inject.state());\n");
    if (executor_holder(c)) {
        sb_append(g->out, "    this->coil_executor = ::coil::boot::detail::executor_of(coil_inject.state());\n");
    }
    if (monitor_holder(c) && uses_data && reaches_database(c)) {
        sb_append(g->out, "    this->coil_monitor.resource = ::coil::boot::database_of(coil_inject.state());\n");
    }
    for (size_t i = 0; i < c->field_count; i++) {
        const FieldSym *f = c->fields[i];
        if (f->autowired) {
            if (f->wire.builtin) {
                sb_append(g->out, "    this->");
                emit_field_name(g, f);
                sb_append(g->out, " = ::coil::Nullable<");
                emit_type(g, f->type);
                sb_printf(g->out, ">(%s);\n", f->wire.builtin);
                continue;
            }
            if (f->wire.choices) {
                StrBuf where = {0};
                sb_printf(&where, "field '" SV_FMT "'", SV_ARG(f->name));
                sb_append(g->out, "    this->");
                emit_field_name(g, f);
                sb_append(g->out, " = ");
                emit_choice(g, &f->wire, f->type, where.data, f->name, true);
                sb_append(g->out, ";\n");
                sb_free(&where);
                continue;
            }
            if (!f->wire.bean) continue; /* in no application: never created */
            sb_append(g->out, "    coil_inject.autowire<");
            emit_type(g, f->wire.type);
            sb_append(g->out, ", ");
            emit_type(g, f->type);
            sb_printf(g->out, ">(\"" SV_FMT "\", ", SV_ARG(f->name));
            emit_c_string(g, f->wire.bean);
            sb_append(g->out, ", this->");
            emit_field_name(g, f);
            sb_append(g->out, ");\n");
            continue;
        }
        if (!f->value_text) continue;
        sb_printf(g->out, "    coil_inject.field(\"" SV_FMT "\", ", SV_ARG(f->name));
        emit_c_string(g, f->value_text);
        sb_append(g->out, ", this->");
        emit_field_name(g, f);
        sb_append(g->out, ");\n");
    }
    bool checked = c->config_ann && c->validated_ann && has_checks(c);
    if (c->config_ann && (!c->is_record || checked)) {
        emit_binder(g, c);
        if (!c->is_record) sb_append(g->out, "    this->coil_bind(coil_b);\n");
        if (checked) sb_printf(g->out, "    coil_b.check(\"%s\", *this);\n", c->qualified);
    }
    sb_append(g->out, "}\n\n");

    for (int pass = 0; pass < 2; pass++) {
        sb_append(g->out, "void ");
        emit_cls_ident(g, c);
        sb_printf(g->out, "::coil_boot_%s([[maybe_unused]] const ::coil::String &coil_bean) {\n",
                  pass ? "destroy" : "init");
        for (size_t i = 0; i < c->method_count; i++) {
            const MethodSym *m = c->methods[i];
            if (!(pass ? m->pre_destroy : m->post_construct)) continue;
            sb_printf(g->out, "    ::coil::boot::%s(coil_bean, \"" SV_FMT "\", [&] { this->",
                      pass ? "destroy_call" : "init_call", SV_ARG(m->name));
            emit_method_name(g, m);
            sb_append(g->out, "(); });\n");
        }
        sb_append(g->out, "}\n\n");
    }
    sb_append(g->out, "}\n\n");
}

static size_t column_index(const ClassSym *c, const FieldSym *f) {
    size_t n = 0;
    while (n < c->column_count && c->columns[n].path[c->columns[n].depth - 1] != f) n++;
    return n;
}

/* "f", or "::p::Super::f" for a field that c inherits. */
static void emit_member(Gen *g, const ClassSym *c, const FieldSym *f) {
    if (f->owner != c) {
        emit_class_name(g, f->owner);
        sb_append(g->out, "::");
    }
    emit_field_name(g, f);
}

/* &X::f, as a member of c, which may inherit it. */
static void emit_member_pointer(Gen *g, const ClassSym *c, const FieldSym *f) {
    if (f->owner != c) {
        sb_append(g->out, "member_of<");
        emit_class_name(g, c);
        sb_append(g->out, ">(");
    }
    sb_append(g->out, "&");
    emit_class_name(g, f->owner);
    sb_append(g->out, "::");
    emit_field_name(g, f);
    if (f->owner != c) sb_append(g->out, ")");
}

/* The unique constraints and indexes of a table, as with_indexes takes them. */
static void emit_indexes(Gen *g, const TableIndex *all, size_t count) {
    sb_append(g->out, "{");
    for (size_t i = 0; i < count; i++) {
        const TableIndex *x = &all[i];
        sb_append(g->out, "\n        {");
        emit_c_string(g, x->name);
        sb_append(g->out, ", {");
        for (size_t k = 0; k < x->column_count; k++) {
            sb_append(g->out, k ? ", {" : "{");
            emit_c_string(g, x->columns[k]);
            sb_printf(g->out, ", %s}", x->descending[k] ? "true" : "false");
        }
        sb_printf(g->out, "}, %s, %s},", x->unique ? "true" : "false", x->constraint ? "true" : "false");
    }
    sb_append(g->out, "\n    }");
}

/* Tells a visitor (runtime/include/coil/data/relations.hpp) the entity's
 * relations to others, and the tables of those that c declares. */
static void emit_relations(Gen *g, const ClassSym *c, const char *n) {
    sb_printf(g->out, "template <class V>\nvoid Mapping<%s>::visit([[maybe_unused]] V &v) {\n", n);
    for (size_t k = 0; k < c->relation_count; k++) {
        const FieldSym *f = c->relations[k], *m = f->mapped_by;
        static const char *const calls[] = {"", "to_one", "one_to_many", "many_to_many"};
        sb_printf(g->out, "    v.%s(", calls[f->relation]);
        emit_member_pointer(g, c, f);
        if (f->relation == REL_TO_ONE) {
            sb_printf(g->out, ", %zu, \"%s." SV_FMT "\", %u);\n", column_index(c, f), c->qualified, SV_ARG(f->name),
                      f->cascade);
            continue;
        }
        if (f->relation == REL_ONE_TO_MANY) {
            sb_append(g->out, ", ");
            emit_member_pointer(g, f->target, m);
            sb_printf(g->out, ", %zu, %u, %s);\n", column_index(f->target, m), f->cascade,
                      f->orphan_removal ? "true" : "false");
            continue;
        }
        const FieldSym *o = m ? m : f; /* the side that has the table */
        sb_append(g->out, ", JoinTable{");
        emit_c_string(g, o->join_table);
        sb_append(g->out, ", ");
        emit_c_string(g, m ? o->join_target : o->join_owner);
        sb_append(g->out, ", ");
        emit_c_string(g, m ? o->join_owner : o->join_target);
        sb_printf(g->out, "}, %s, \"%s." SV_FMT "\", %u);\n", m ? "false" : "true", c->qualified, SV_ARG(f->name),
                  f->cascade);
    }
    sb_printf(g->out, "}\ninline void Mapping<%s>::join_tables([[maybe_unused]] std::vector<TableDef> &out) {\n", n);
    for (size_t k = 0; k < c->field_count; k++) {
        const FieldSym *f = c->fields[k];
        if (!f->join_table) continue;
        sb_printf(g->out, "    out.push_back(%sjoin_table_def<%s, ", f->join_index_count ? "with_indexes(" : "", n);
        emit_class_name(g, f->target);
        sb_printf(g->out, ">(\"%s." SV_FMT "\", {", c->qualified, SV_ARG(f->name));
        emit_c_string(g, f->join_table);
        sb_append(g->out, ", ");
        emit_c_string(g, f->join_owner);
        sb_append(g->out, ", ");
        emit_c_string(g, f->join_target);
        sb_printf(g->out, "}, %s)", strcmp(f->type.cls->display, "Set") == 0 ? "true" : "false");
        if (f->join_index_count) {
            sb_append(g->out, ", ");
            emit_indexes(g, f->join_indexes, f->join_index_count);
            sb_append(g->out, ")");
        }
        sb_append(g->out, ");\n");
    }
    sb_append(g->out, "}\n");
}

static void emit_table_ref(Gen *g, const ClassSym *c) {
    sb_append(g->out, "&Mapping<");
    emit_class_name(g, c);
    sb_append(g->out, ">::table");
}

static void emit_table_def(Gen *g, const ClassSym *c, const char *n) {
    sb_printf(g->out, "inline const TableDef &Mapping<%s>::table() {\n    static const TableDef t%s{\"%s\", ", n,
              c->index_count ? " = with_indexes(" : "", c->qualified);
    emit_c_string(g, c->table);
    sb_append(g->out, ", {");
    for (size_t k = 0; k < c->column_count; k++) {
        const EntityColumn *col = &c->columns[k];
        const FieldSym *f = col->path[col->depth - 1];
        sb_append(g->out, "\n        {");
        emit_c_string(g, col->name);
        sb_printf(g->out, ", ColumnType::%s, %" PRId64 ", %s, %s, %s, %s, \"%s\", ", col->type, col->length,
                  col->nullable ? "true" : "false", col->unique ? "true" : "false", f->id_ann ? "true" : "false",
                  f->generated_ann ? "true" : "false", col->property);
        if (f->relation == REL_TO_ONE) emit_table_ref(g, f->target);
        else sb_append(g->out, "nullptr");
        sb_append(g->out, ", ");
        emit_c_string(g, c->inheritance == INHERIT_NONE ? "" : col->table);
        sb_append(g->out, "},");
    }
    sb_append(g->out, "\n    }");
    if (c->inheritance != INHERIT_NONE) {
        static const char *const names[] = {"None", "SingleTable", "Joined", "TablePerClass"};
        sb_printf(g->out, ", Strategy::%s, ", names[c->inheritance]);
        emit_c_string(g, c->discriminator);
        sb_append(g->out, ", ");
        emit_c_string(g, c->kind);
        sb_printf(g->out, ", %s, ", c->is_abstract ? "true" : "false");
        if (c->entity_parent) emit_table_ref(g, c->entity_parent);
        else sb_append(g->out, "nullptr");
        sb_append(g->out, ", {");
        for (size_t k = 0; k < c->family_count; k++) {
            if (k) sb_append(g->out, ", ");
            emit_table_ref(g, c->family[k]);
        }
        sb_append(g->out, "}");
    }
    sb_append(g->out, "}");
    if (c->index_count) {
        sb_append(g->out, ", ");
        emit_indexes(g, c->indexes, c->index_count);
        sb_append(g->out, ")");
    }
    sb_append(g->out, ";\n    return t;\n}\n");
}

/* Reads columns [from, to), which are inside the first `depth` fields of
 * their paths: the object that the C++ variable coil_e<depth> is. */
static void emit_read_columns(Gen *g, const ClassSym *c, size_t from, size_t to, size_t depth) {
    const ClassSym *in = depth ? c->columns[from].path[depth - 1]->type.cls : c;
    for (size_t i = from; i < to;) {
        const EntityColumn *col = &c->columns[i];
        const FieldSym *f = col->path[depth];
        if (depth + 1 == col->depth) {
            i++;
            if (f->relation == REL_TO_ONE) continue; /* visit() tells how to load it */
            sb_printf(g->out, "    %s(values[%zu], coil_e%zu.", f->json_type_ann ? "json_from_sql" : "from_sql", i - 1, depth);
            emit_member(g, in, f);
            sb_append(g->out, ");\n");
            continue;
        }
        size_t end = i;
        while (end < to && c->columns[end].depth > depth && c->columns[end].path[depth] == f) end++;
        const ClassSym *e = f->type.cls;
        sb_printf(g->out, "    if (embed(values, %zu, %zu, coil_e%zu.", i, end, depth);
        emit_member(g, in, f);
        sb_append(g->out, ", +[]() -> ::coil::Nullable<");
        emit_class_name(g, e);
        sb_append(g->out, "> { return ");
        emit_class_name(g, e);
        sb_printf(g->out, "::coil_new%u(); })) {\n    auto &coil_e%zu = coil_e%zu.", json_ctor(e)->overload, depth + 1, depth);
        emit_member(g, in, f);
        sb_append(g->out, ".get(\"embedded\");\n");
        emit_read_columns(g, c, i, end, depth + 1);
        sb_append(g->out, "    }\n");
        i = end;
    }
}

/* An entity's table, and how its objects become rows and back: a
 * ::coil::data::Mapping (runtime/include/coil/data/mapping.hpp). First its
 * declaration, then the bodies of its functions. */
static void emit_mapping(Gen *g, const ClassSym *c, bool bodies) {
    StrBuf name = {0};
    Gen ng = *g;
    ng.out = &name;
    emit_class_name(&ng, c);
    const char *n = name.data;
    const FieldSym *id = NULL;
    for (size_t k = 0; k < c->column_count; k++) {
        if (c->columns[k].path[0]->id_ann) id = c->columns[k].path[0];
    }
    if (!bodies) {
        sb_printf(g->out, "template <>\nstruct Mapping<%s> {\n    static constexpr bool entity = true;\n"
                          "    static constexpr bool hierarchy = %s;\n    using classes = Classes<",
                  n, c->inheritance != INHERIT_NONE ? "true" : "false");
        const char *sep = "";
        for (size_t k = 0; k < c->family_count; k++) {
            if (c->family[k]->is_abstract) continue;
            sb_append(g->out, sep);
            emit_class_name(g, c->family[k]);
            sep = ", ";
        }
        sb_append(g->out, ">;\n    static const TableDef &table();\n");
        if (!c->is_abstract) sb_printf(g->out, "    static Nullable<%s> create();\n", n);
        sb_printf(g->out, "    static void write(const %s &e, Row &out);\n    static void read(%s &e, const Row &values);\n"
                          "    static void set_id(%s &e, const SqlValue &id);\n    static SqlValue id(const %s &e);\n"
                          "    static bool is_reference(const %s &e);\n    static void make_reference(%s &e);\n"
                          "    static constexpr bool relations = %s;\n    template <class V>\n    static void visit(V &v);\n"
                          "    static void join_tables(std::vector<TableDef> &out);\n};\n",
                  n, n, n, n, n, n, c->relation_count ? "true" : "false");
        sb_free(&name);
        return;
    }
    emit_table_def(g, c, n);
    if (!c->is_abstract) {
        sb_printf(g->out, "inline Nullable<%s> Mapping<%s>::create() { return %s::coil_new%u(); }\n", n, n, n,
                  json_ctor(c)->overload);
    }
    sb_printf(g->out, "inline void Mapping<%s>::write(const %s &coil_e0, Row &out) {\n    out = {", n, n);
    for (size_t k = 0; k < c->column_count; k++) {
        const EntityColumn *col = &c->columns[k];
        const FieldSym *f = col->path[col->depth - 1];
        const ClassSym *in = c;
        sb_append(g->out, k ? ",\n           " : "");
        for (size_t d = 0; d + 1 < col->depth; d++) {
            sb_printf(g->out, "inside(coil_e%zu.", d);
            emit_member(g, in, col->path[d]);
            sb_printf(g->out, ", [](const auto &coil_e%zu) { return ", d + 1);
            in = col->path[d]->type.cls;
        }
        sb_printf(g->out, "%s(coil_e%zu.", f->json_type_ann ? "json_to_sql" : f->relation == REL_TO_ONE ? "id_of" : "to_sql",
                  col->depth - 1);
        emit_member(g, in, f);
        sb_append(g->out, ")");
        for (size_t d = 0; d + 1 < col->depth; d++) sb_append(g->out, "; })");
    }
    sb_printf(g->out, "};\n}\ninline void Mapping<%s>::read(%s &coil_e0, const Row &values) {\n", n, n);
    emit_read_columns(g, c, 0, c->column_count, 0);
    sb_printf(g->out, "}\ninline void Mapping<%s>::set_id(%s &e, const SqlValue &id) { from_sql(id, e.", n, n);
    if (id) emit_member(g, c, id);
    sb_printf(g->out, "); }\ninline SqlValue Mapping<%s>::id(const %s &e) { return to_sql(e.", n, n);
    if (id) emit_member(g, c, id);
    sb_printf(g->out, "); }\ninline bool Mapping<%s>::is_reference(const %s &e) { return e.coil_reference; }\n"
                      "inline void Mapping<%s>::make_reference(%s &e) { e.coil_reference = true; }\n", n, n, n, n);
    emit_relations(g, c, n);
    sb_free(&name);
}

/* One query of a repository: the Store runs what sema found. */
static void emit_repository_query(Gen *g, const RepositoryQuery *q) {
    const MethodSym *m = q->method;
    sb_append(g->out, "    ");
    emit_storage_type(g, q->ret);
    sb_append(g->out, " ");
    emit_method_name(g, m);
    sb_append(g->out, "(");
    for (size_t k = 0; k < m->param_count; k++) {
        if (k) sb_append(g->out, ", ");
        emit_storage_type(g, q->params[k]);
        sb_printf(g->out, " p%zu", k);
    }
    sb_append(g->out, ") override {\n        static const ::coil::data::");
    if (q->is_native) {
        sb_append(g->out, "Native query{{");
        for (size_t i = 0; i <= q->sql.slot_count; i++) {
            if (i) sb_append(g->out, ", ");
            emit_c_string(g, q->sql.pieces[i]);
        }
        sb_append(g->out, "}, {");
        for (size_t i = 0; i < q->sql.slot_count; i++) sb_printf(g->out, "%s%zu", i ? ", " : "", q->sql.slots[i]);
        sb_append(g->out, "}};\n");
    } else {
        const DerivedQuery *d = &q->derived;
        sb_append(g->out, "Derived query{{");
        for (size_t i = 0; i < d->cond_count; i++) {
            const QueryCond *qc = &d->conds[i];
            sb_append(g->out, i ? ", {" : "{");
            emit_c_string(g, q->props[qc->property].path);
            sb_printf(g->out, ", ::coil::data::Op::%s, %s, %s}", qc->op, qc->ignore_case ? "true" : "false",
                      qc->starts_or ? "true" : "false");
        }
        sb_append(g->out, "}, {");
        for (size_t i = 0; i < d->order_count; i++) {
            sb_append(g->out, i ? ", {" : "{");
            emit_c_string(g, q->props[d->orders[i].property].path);
            sb_printf(g->out, ", %s}", d->orders[i].descending ? "true" : "false");
        }
        sb_printf(g->out, "}, %" PRId64 "};\n", d->limit);
    }
    sb_printf(g->out, "        %sthis->coil_store.%s", q->ret.kind == TY_VOID ? "" : "return ",
              q->result.kind == TY_VOID ? "" : "template ");
    sb_append(g->out, q->call);
    if (q->result.kind != TY_VOID) {
        sb_append(g->out, "<");
        emit_type(g, q->result);
        sb_append(g->out, ">");
    }
    sb_append(g->out, "(query, {");
    for (size_t k = 0; k < q->arg_count; k++) sb_printf(g->out, "%s::coil::data::arg(p%zu)", k ? ", " : "", k);
    sb_append(g->out, "}");
    if (q->arg_count < m->param_count) sb_printf(g->out, ", ::coil::data::Paging(p%zu)", q->arg_count);
    sb_append(g->out, ");\n    }\n");
}

/* The class that implements a repository interface: X_coil_impl. */
static void emit_repository(Gen *g, const ClassSym *c) {
    open_namespace(g, c->package);
    StrBuf name = {0}, base = {0};
    Gen ng = *g;
    ng.out = &name;
    emit_cls_ident(&ng, c);
    sb_append(&name, "_coil_impl");
    ng.out = &base;
    emit_class_name(&ng, c);
    sb_append(&base, ", ");
    emit_type(&ng, c->entity_type);
    sb_append(&base, ", ");
    emit_type(&ng, c->id_type);
    const char *kind = c->is_jpa ? "JpaRepositoryImpl" : "CrudRepositoryImpl";
    sb_printf(g->out, "class %s final : public ::coil::data::%s<%s> {\npublic:\n"
                      "    using ::coil::data::%s<%s>::%s;\n"
                      "    %s *coil_clone() const override { return new %s(*this); }\n",
              name.data, kind, base.data, kind, base.data, kind, name.data, name.data);
    for (size_t i = 0; i < c->query_count; i++) emit_repository_query(g, &c->queries[i]);
    sb_append(g->out, "};\n}\n\n");
    sb_free(&name);
    sb_free(&base);
}

/* Opens the application's database and prepares its entities' tables. */
static void emit_entities(Gen *g, const ClassSym *app) {
    sb_append(g->out, "    ::coil::boot::open_database(coil_ctx.state(), ::coil::data::tables_of<");
    for (size_t i = 0; i < app->entity_count; i++) {
        if (i) sb_append(g->out, ", ");
        emit_class_name(g, app->entities[i]);
    }
    sb_append(g->out, ">());\n");
}

/* An @Application's context: its beans in registration order, then the
 * handler methods of its controllers. */
static void emit_cors_spec(Gen *g, const CorsSpec *spec);

/* The statement that follows is for a bean with @Profile. */
static void emit_if_profile(Gen *g, const char *profile) {
    if (!profile) return;
    sb_append(g->out, "    if (coil_ctx.accepts(");
    emit_c_string(g, profile);
    sb_append(g->out, "))\n    ");
}

static void emit_boot_context(Gen *g, const ClassSym *app, bool data, bool web) {
    open_namespace(g, app->package);
    sb_append(g->out, "void ");
    emit_ident(g, app->name);
    sb_append(g->out, "::coil_boot_context(::coil::boot::Context &coil_ctx) {\n");
    if (app->ipc_service) {
        sb_append(g->out, "    ::coil::ipc::serve(coil_ctx, ");
        emit_c_string(g, app->ipc_service);
        sb_append(g->out, ");\n");
    }
    if (data) emit_entities(g, app);
    for (size_t i = 0; i < app->bean_def_count; i++) {
        const BeanDef *d = &app->bean_defs[i];
        emit_if_profile(g, d->profile);
        if (d->factory) {
            /* A @Bean method, called on its class's bean. */
            const MethodSym *m = d->factory;
            sb_append(g->out, "    coil_ctx.define_factory<");
            emit_type(g, d->type);
            sb_append(g->out, ">(");
            emit_c_string(g, d->name);
            sb_printf(g->out, ", \"%s\", \"" SV_FMT "\", %s,\n        []([[maybe_unused]] ::coil::boot::Context &coil_c, "
                              "[[maybe_unused]] ::coil::boot::Injector &coil_inject) {\n            return ",
                      d->type.cls->qualified, SV_ARG(m->name), d->primary ? "true" : "false");
            if (is_static(m->modifiers)) {
                emit_class_name(g, d->cls);
                sb_append(g->out, "::");
            } else {
                sb_append(g->out, "coil_c.named<");
                emit_class_name(g, d->cls);
                sb_append(g->out, ">(");
                emit_c_string(g, d->cls->bean_name);
                sb_append(g->out, ")->get(\"bean\").");
            }
            emit_method_name(g, m);
            emit_injected_args(g, m);
            sb_append(g->out, ";\n        });\n");
            continue;
        }
        bool repository = d->cls->is_repository;
        sb_append(g->out, repository ? "    ::coil::boot::define_repository<" : "    coil_ctx.define<");
        emit_class_name(g, d->cls);
        if (repository) {
            sb_append(g->out, ", ");
            emit_class_name(g, d->cls);
            sb_append(g->out, "_coil_impl");
        }
        sb_append(g->out, repository ? ">(coil_ctx, " : ">(");
        emit_c_string(g, d->name);
        sb_append(g->out, d->primary && (!repository || d->profile) ? ", true);\n" : ");\n");
    }
    for (size_t i = 0; i < app->bean_count; i++) {
        if (!app->beans[i]->is_advice) continue;
        emit_if_profile(g, app->beans[i]->profile);
        sb_append(g->out, "    coil_ctx.advice<");
        emit_class_name(g, app->beans[i]);
        sb_append(g->out, ">();\n");
    }
    for (size_t i = 0; i < app->bean_count; i++) {
        const ClassSym *b = app->beans[i];
        for (size_t k = 0; b->is_controller && k < b->method_count; k++) {
            const MethodSym *m = b->methods[k];
            if (!m->route_path) continue;
            emit_if_profile(g, b->profile);
            sb_append(g->out, "    coil_ctx.route<");
            emit_class_name(g, b);
            sb_printf(g->out, ">(%s%s%s, ", m->http_method ? "\"" : "", m->http_method ? m->http_method : "nullptr",
                      m->http_method ? "\"" : "");
            emit_c_string(g, m->route_path);
            sb_append(g->out, ", ");
            if (m->produces) {
                emit_c_string(g, m->produces);
            } else {
                sb_append(g->out, "nullptr");
            }
            sb_printf(g->out, ", \"%s." SV_FMT "\", &", b->qualified, SV_ARG(m->name));
            emit_class_name(g, b);
            sb_printf(g->out, "::coil_route%u", m->route_index);
            if (b->cors || m->cors) {
                sb_append(g->out, ",\n        ::coil::web::cors::cross_origin(");
                emit_cors_spec(g, b->cors);
                sb_append(g->out, ", ");
                emit_cors_spec(g, m->cors);
                sb_printf(g->out, ", %s%s%s)", m->http_method ? "\"" : "", m->http_method ? m->http_method : "nullptr",
                          m->http_method ? "\"" : "");
            }
            sb_append(g->out, ");\n");
        }
    }
    for (size_t i = 0; i < app->bean_count; i++) {
        const ClassSym *b = app->beans[i];
        for (size_t k = 0; k < b->method_count; k++) {
            const MethodSym *m = b->methods[k];
            if (!m->schedule) continue;
            emit_if_profile(g, b->profile);
            sb_append(g->out, "    coil_ctx.schedule<");
            emit_class_name(g, b);
            sb_printf(g->out, ">(\"%s." SV_FMT "\", {::coil::boot::ScheduleText::%s, ", b->qualified, SV_ARG(m->name),
                      m->schedule_kind);
            emit_c_string(g, m->schedule);
            sb_append(g->out, ", ");
            if (m->schedule_initial) emit_c_string(g, m->schedule_initial);
            else sb_append(g->out, "nullptr");
            sb_append(g->out, "}, [](");
            emit_class_name(g, b);
            sb_append(g->out, " &coil_bean) { coil_bean.");
            emit_method_name(g, m);
            sb_append(g->out, "(); });\n");
        }
    }
    if (app->websocket) {
        sb_append(g->out, "    ::coil::web::socket::detail::install<::coil_user::coil::lang::Exception>(coil_ctx);\n");
    }
    if (web || app->web_security) {
        sb_printf(g->out, "    ::coil::security::detail::install(coil_ctx, %s);\n", app->web_security ? "true" : "false");
    }
    sb_append(g->out, "}\n}\n\n");
}

/* @CrossOrigin's arguments: a ::coil::web::cors::Spec, or std::nullopt. */
static void emit_cors_spec(Gen *g, const CorsSpec *spec) {
    if (!spec) {
        sb_append(g->out, "std::nullopt");
        return;
    }
    sb_append(g->out, "::coil::web::cors::Spec{");
    for (int k = 0; k < CORS_LISTS; k++) {
        sb_append(g->out, "{");
        for (size_t i = 0; i < spec->counts[k]; i++) {
            if (i) sb_append(g->out, ", ");
            emit_c_string(g, spec->lists[k][i]);
        }
        sb_append(g->out, "}, ");
    }
    sb_printf(g->out, "%d, %" PRId64 "}", spec->credentials, spec->max_age);
}

/* Reports to coil_w what of `value` (a C++ expression) isn't valid. */
static void emit_checks(Gen *g, const Checks *ck, const char *name, const char *value, bool cascade) {
    for (size_t i = 0; i < ck->count; i++) {
        const Constraint *x = &ck->items[i];
        sb_append(g->out, "    coil_w.check(");
        emit_c_string(g, name);
        sb_printf(g->out, ", %s, ", value);
        if (x->regex) {
            sb_append(g->out, "::coil::validation::Pattern([]() -> const coil_regex & {\n"
                              "        static const ::coil::validation::Regex coil_r(");
            emit_c_string(g, x->regex);
            sb_append(g->out, ");\n        return coil_r.re;\n    }())");
        } else {
            sb_printf(g->out, "::coil::validation::%s", x->cpp);
        }
        sb_printf(g->out, ", \"%s\", ", x->code);
        emit_c_string(g, x->message);
        sb_append(g->out, ");\n");
    }
    if (cascade && ck->valid_ann) {
        sb_append(g->out, "    coil_w.cascade(");
        emit_c_string(g, name);
        sb_printf(g->out, ", %s);\n", value);
    }
}

/* coil_validate: the constraints on the superclass's fields, the class's own
 * and its getters. */
static void emit_validate(Gen *g, const ClassSym *c) {
    if (!has_checks(c)) return;
    open_namespace(g, c->package);
    emit_class_template(g, c);
    sb_append(g->out, "void ");
    emit_self_type(g, c);
    sb_append(g->out, "::coil_validate([[maybe_unused]] ::coil::validation::Walk &coil_w) {\n");
    for (size_t i = 0; i < c->superclass_count; i++) {
        if (!has_checks(c->supers[i].cls)) continue;
        sb_append(g->out, "    ");
        emit_member_of(g, c, c->supers[i].cls);
        sb_append(g->out, "coil_validate(coil_w);\n");
    }
    for (int pass = 0; pass < 2; pass++) {
        size_t n = pass ? c->method_count : c->field_count;
        for (size_t i = 0; i < n; i++) {
            const Checks *ck = pass ? &c->methods[i]->checks : &c->fields[i]->checks;
            if (!ck->count && !ck->valid_ann) continue;
            StrBuf value = {0};
            Gen vg = *g;
            vg.out = &value;
            sb_append(&value, "this->");
            if (pass) {
                emit_method_name(&vg, c->methods[i]);
                sb_append(&value, "()");
                emit_checks(g, ck, c->methods[i]->checks_name, value.data, true);
            } else {
                StrBuf name = {0};
                sb_append_sv(&name, c->fields[i]->name);
                emit_field_name(&vg, c->fields[i]);
                emit_checks(g, ck, name.data, value.data, true);
                sb_free(&name);
            }
            sb_free(&value);
        }
    }
    sb_append(g->out, "}\n}\n\n");
}

/* A @Validated component's method: the check of its arguments. Opens a block. */
static void emit_method_validation(Gen *g, const MethodSym *m) {
    sb_append(g->out, "{\n    {\n    ::coil::validation::Walk coil_w{::coil::String()};\n");
    for (size_t k = 0; k < m->param_count; k++) {
        StrBuf name = {0}, value = {0};
        Gen vg = *g;
        vg.out = &value;
        emit_param_name(&vg, m, k);
        sb_printf(&name, SV_FMT "." SV_FMT, SV_ARG(m->name), SV_ARG(m->decl->params[k].name));
        emit_checks(g, &m->param_checks[k], name.data, value.data, true);
        sb_free(&name);
        sb_free(&value);
    }
    sb_append(g->out, "    ::coil::validation::require_valid(coil_w);\n    }\n    ");
}

/* Spring's name for a @RequestBody object: its class's, "orderItem", or
 * "orderItemList" for a List. */
static void emit_object_name(Gen *g, Type t) {
    const char *suffix = "";
    while (t.kind == TY_OBJECT && t.cls->library != LIB_NONE && t.nargs) {
        suffix = sv_eq_cstr(t.cls->name, "Map") ? "Map" : "List";
        t = t.args[t.nargs - 1];
    }
    const char *n = t.kind == TY_OBJECT ? t.cls->qualified : type_name(t);
    const char *dot = strrchr(n, '.');
    if (dot) n = dot + 1;
    bool keep = n[0] >= 'A' && n[0] <= 'Z' && n[1] >= 'A' && n[1] <= 'Z'; /* "URL" stays */
    sb_printf(g->out, "\"%c%s%s\"", !keep && n[0] >= 'A' && n[0] <= 'Z' ? n[0] + 32 : n[0], n + 1, suffix);
}

/* The dispatch to a class's @ExceptionHandler methods. */
static void emit_error_dispatch(Gen *g, const ClassSym *c) {
    if (!c->handled_count) return;
    sb_append(g->out, "bool ");
    emit_cls_ident(g, c);
    sb_append(g->out, "::coil_handle_error(");
    emit_cls_ident(g, c);
    sb_append(g->out, " &coil_bean, ::coil::web::Exchange &coil_x, const ::coil::web::ErrorChain &coil_e, "
                      "std::size_t coil_level) {\n    const ::coil::rt::Caught &coil_c = coil_e.levels[coil_level];\n");
    for (size_t i = 0; i < c->handled_count; i++) {
        sb_append(g->out, "    if (coil_c.is<");
        emit_type(g, c->handled[i].type);
        sb_printf(g->out, ">()) {\n        coil_route%u(coil_bean, coil_x, coil_e);\n        return true;\n    }\n",
                  c->handled[i].method->route_index);
    }
    sb_append(g->out, "    return false;\n}\n\n");
}

/* Whether the parameter is read from the body, which @Valid checks as a whole. */
static bool reads_object(const HandlerParam *hp) {
    return hp->kind == HP_BODY || (hp->kind == HP_PART && hp->part == PART_VALUE);
}

/* A handler method's adapter: gets its arguments from the request, calls
 * it on the controller bean and writes what it returns. */
static void emit_route(Gen *g, const ClassSym *c, const MethodSym *m) {
    sb_printf(g->out, "void ");
    emit_cls_ident(g, c);
    sb_printf(g->out, "::coil_route%u([[maybe_unused]] ", m->route_index);
    emit_cls_ident(g, c);
    sb_append(g->out, " &coil_bean, [[maybe_unused]] ::coil::web::Exchange &coil_x");
    if (m->handles_ann) sb_append(g->out, ", [[maybe_unused]] const ::coil::web::ErrorChain &coil_e");
    sb_append(g->out, ") {\n");
    bool checks = false;
    for (size_t k = 0; k < m->param_count; k++) {
        const HandlerParam *hp = &m->hparams[k];
        sb_printf(g->out, "    auto coil_a%zu = ", k);
        if (hp->kind != HP_AUTHENTICATION && hp->kind != HP_PRINCIPAL && hp->kind != HP_CSRF && hp->kind != HP_ERROR) {
            sb_append(g->out, "coil_x.");
        }
        switch (hp->kind) {
        case HP_REQUEST: sb_append(g->out, "request()"); break;
        case HP_RESPONSE: sb_append(g->out, "response_handle()"); break;
        case HP_BINDING: sb_append(g->out, "binding_result()"); break;
        case HP_ERROR:
            sb_append(g->out, "coil_e.get<");
            emit_type(g, m->params[k]);
            sb_append(g->out, ">()");
            break;
        case HP_CSRF: sb_append(g->out, "::coil::security::detail::csrf_param()"); break;
        case HP_PAGEABLE:
        case HP_SORT:
            if (hp->kind == HP_PAGEABLE) sb_printf(g->out, "pageable_param(%" PRId64 ", %" PRId64 ", ", hp->page, hp->page_size);
            else sb_append(g->out, "sort_param(");
            sb_append(g->out, "::coil::data::Sort::");
            sb_append(g->out, hp->sort_count ? "by(::coil::util::List<::coil::String>::coil_of(" : "unsorted(");
            for (size_t i = 0; i < hp->sort_count; i++) {
                sb_append(g->out, i ? ", ::coil::String(" : "::coil::String(");
                emit_c_string(g, hp->sort[i]);
                sb_append(g->out, ")");
            }
            sb_append(g->out, hp->sort_count ? "))" : ")");
            if (hp->sort_descending) sb_append(g->out, ".get(\"sort\").descending()");
            sb_append(g->out, ")");
            break;
        case HP_AUTHENTICATION:
        case HP_PRINCIPAL:
            sb_printf(g->out, "::coil::security::detail::%s<",
                      hp->kind == HP_PRINCIPAL ? "principal_param" : "authentication_param");
            emit_type(g, m->params[k]);
            sb_append(g->out, ">()");
            break;
        case HP_BODY:
            if (m->params[k].kind == TY_STRING) {
                sb_printf(g->out, "body(%s)", hp->required ? "true" : "false");
            } else {
                sb_append(g->out, "json_body<");
                emit_type(g, m->params[k]);
                sb_printf(g->out, ">(%s)", hp->required ? "true" : "false");
            }
            break;
        case HP_PART:
            if (hp->part == PART_FILE || hp->part == PART_FILES) {
                sb_append(g->out, hp->part == PART_FILE ? "part_file(" : "part_files(");
            } else if (m->params[k].kind == TY_STRING) {
                sb_append(g->out, "part_text(");
            } else {
                sb_append(g->out, "part_json<");
                emit_type(g, m->params[k]);
                sb_append(g->out, ">(");
            }
            emit_c_string(g, hp->name);
            sb_printf(g->out, ", %s)", hp->required ? "true" : "false");
            break;
        case HP_PATH:
        case HP_PARAM:
        case HP_HEADER:
            sb_append(g->out, hp->kind == HP_PATH ? "path_var<" : hp->kind == HP_PARAM ? "param<" : "header<");
            emit_type(g, m->params[k]);
            sb_append(g->out, ">(");
            emit_c_string(g, hp->name);
            sb_append(g->out, ", ");
            emit_c_string(g, type_name(m->params[k]));
            if (hp->kind != HP_PATH) {
                sb_printf(g->out, ", %s, ", hp->required ? "true" : "false");
                if (hp->default_value) {
                    emit_c_string(g, hp->default_value);
                } else {
                    sb_append(g->out, "nullptr");
                }
            }
            sb_append(g->out, ")");
            break;
        }
        sb_append(g->out, ";\n");
        const Checks *ck = m->param_checks ? &m->param_checks[k] : NULL;
        if (ck && ck->valid_ann && reads_object(hp)) {
            sb_printf(g->out, "    coil_x.validate_body(coil_a%zu, ", k);
            /* Spring names a @RequestPart's object after the part. */
            if (hp->kind == HP_PART) emit_c_string(g, hp->name);
            else emit_object_name(g, m->params[k]);
            sb_printf(g->out, ", %zu, \"%s." SV_FMT "\", %s);\n", k, c->qualified, SV_ARG(m->name),
                      k + 1 < m->param_count && m->hparams[k + 1].kind == HP_BINDING ? "true" : "false");
        }
        checks = checks || (ck && (ck->count || (ck->valid_ann && !reads_object(hp))));
    }
    if (checks) {
        sb_printf(g->out, "    {\n    ::coil::validation::Walk coil_w{::coil::String(\"" SV_FMT "\")};\n", SV_ARG(m->name));
        for (size_t k = 0; k < m->param_count; k++) {
            StrBuf name = {0}, value = {0};
            sb_append_sv(&name, m->decl->params[k].name);
            sb_printf(&value, "coil_a%zu", k);
            emit_checks(g, &m->param_checks[k], name.data, value.data, !reads_object(&m->hparams[k]));
            sb_free(&name);
            sb_free(&value);
        }
        sb_append(g->out, "    coil_x.validate_params(coil_w);\n    }\n");
    }
    StrBuf call = {0};
    Gen cg = *g;
    cg.out = &call;
    sb_append(&call, "coil_bean.");
    emit_method_name(&cg, m);
    sb_append(&call, "(");
    for (size_t k = 0; k < m->param_count; k++) sb_printf(&call, "%scoil_a%zu", k ? ", " : "", k);
    sb_append(&call, ")");
    if (m->status.cpp && !m->status.reason) sb_printf(g->out, "    coil_x.status(%s);\n", m->status.cpp);
    if (m->ret.kind == TY_VOID) {
        sb_printf(g->out, "    %s;\n    coil_x.reply_void();\n", call.data);
    } else {
        sb_printf(g->out, "    coil_x.reply(%s);\n", call.data);
    }
    if (m->status.cpp && m->status.reason) {
        sb_printf(g->out, "    coil_x.error(%s, ", m->status.cpp);
        emit_c_string(g, m->status.reason);
        sb_append(g->out, ");\n");
    }
    sb_append(g->out, "}\n\n");
    sb_free(&call);
}

/* this-> for a member of c or of a supertype, whose name c may hide. */
static void emit_member_of(Gen *g, const ClassSym *c, const ClassSym *owner) {
    if (owner == c) {
        sb_append(g->out, "this->");
        return;
    }
    Type args[8] = {0}, self = {0};
    for (unsigned i = 0; i < owner->tparam_count && i < 8; i++) {
        args[i].kind = TY_PARAM;
        args[i].cls = (ClassSym *)owner;
        args[i].param = i;
    }
    self.kind = TY_OBJECT;
    self.cls = (ClassSym *)owner;
    self.nargs = owner->tparam_count;
    self.args = args;
    sb_append(g->out, "static_cast<");
    emit_type(g, type_in_class(self, owner, c));
    sb_append(g->out, " &>(*this).");
}

/* coil_json: the object as Jackson writes it, properties from public
 * getters and public fields. */
static void emit_json(Gen *g, const ClassSym *c) {
    open_namespace(g, c->package);
    emit_class_template(g, c);
    sb_append(g->out, "void ");
    emit_self_type(g, c);
    if (c->is_enum) {
        /* The constant's name, as Jackson writes it. */
        sb_append(g->out, "::coil_json(::coil::web::JsonWriter &coil_w) {\n"
                          "    coil_w.string(::coil::String(this->coil_name));\n}\n}\n\n");
        return;
    }
    sb_append(g->out, "::coil_json([[maybe_unused]] ::coil::web::JsonWriter &coil_w) {\n    coil_w.begin_object();\n");
    size_t count;
    JsonProp *props = json_properties(c, false, &count);
    for (size_t i = 0; i < count; i++) {
        sb_append(g->out, "    coil_w.property(");
        emit_c_string(g, props[i].name);
        sb_append(g->out, ", ");
        if (props[i].method) {
            emit_member_of(g, c, props[i].method->owner);
            emit_method_name(g, props[i].method);
            sb_append(g->out, "()");
        } else {
            emit_member_of(g, c, props[i].field->owner);
            emit_field_name(g, props[i].field);
        }
        sb_append(g->out, ");\n");
    }
    json_free(props, count);
    sb_append(g->out, "    coil_w.end_object();\n}\n}\n\n");
}

/* if (this member of the JSON object is the property) { */
static void emit_json_branch(Gen *g, const JsonProp *p) {
    sb_append(g->out, "        if (coil_p.first == ");
    emit_c_string(g, p->name);
    for (size_t i = 0; i < p->alias_count; i++) {
        sb_append(g->out, " || coil_p.first == ");
        emit_c_string(g, p->aliases[i]);
    }
    sb_append(g->out, ") {\n            ");
}

static void emit_json_setter_branch(Gen *g, const ClassSym *c, const JsonProp *p) {
    const MethodSym *m = p->method;
    const char *prop = p->name;
    emit_json_branch(g, p);
    emit_storage_type(g, type_in_class(m->params[0], m->owner, c));
    sb_printf(g->out, " coil_t;\n            ::coil::web::read_property(coil_p.second, coil_t, \"%s\", ", c->qualified);
    emit_c_string(g, prop);
    sb_append(g->out, ");\n            ");
    emit_member_of(g, c, m->owner);
    emit_method_name(g, m);
    sb_append(g->out, "(std::move(coil_t));\n            continue;\n        }\n");
}

/* coil_json_read: a request body's properties, as Jackson reads them:
 * through public setters, else into public fields; unknown ones are ignored. */
/* A record's canonical constructor: its components, in order. */
static const MethodSym *canonical_ctor(const ClassSym *c) {
    size_t n = 0;
    for (size_t i = 0; i < c->field_count; i++) n += !(c->fields[i]->modifiers & MOD_STATIC);
    for (size_t i = 0; i < c->ctor_count; i++) {
        const MethodSym *m = c->ctors[i];
        if (m->param_count != n) continue;
        bool same = true;
        for (size_t k = 0, f = 0; k < m->param_count && same; k++, f++) {
            while (c->fields[f]->modifiers & MOD_STATIC) f++;
            same = type_eq(m->params[k], c->fields[f]->type);
        }
        if (same) return m;
    }
    return NULL;
}

/* A record from JSON: its components, then its canonical constructor (with
 * its checks), as Jackson creates records. */
static void emit_record_json_read(Gen *g, const ClassSym *c) {
    open_namespace(g, c->package);
    emit_class_template(g, c);
    emit_self_type(g, c);
    sb_append(g->out, " ");
    emit_self_type(g, c);
    sb_append(g->out, "::coil_json_new() {\n    return ");
    emit_self_type(g, c);
    sb_append(g->out, "();\n}\n\n");
    emit_class_template(g, c);
    sb_append(g->out, "void ");
    emit_self_type(g, c);
    sb_append(g->out, "::coil_json_read([[maybe_unused]] const ::coil::web::JsonValue &coil_v) {\n");
    for (size_t i = 0; i < c->field_count; i++) {
        const FieldSym *f = c->fields[i];
        if (f->modifiers & MOD_STATIC) continue;
        sb_append(g->out, "    ");
        emit_storage_type(g, f->type);
        sb_printf(g->out, " coil_c%zu;\n", i);
    }
    sb_append(g->out, "    for ([[maybe_unused]] const auto &coil_p : coil_v.members) {\n");
    size_t count;
    JsonProp *props = json_properties(c, true, &count);
    for (size_t i = 0; i < count; i++) {
        if (!props[i].field) continue;
        emit_json_branch(g, &props[i]);
        sb_printf(g->out, "::coil::web::read_property(coil_p.second, coil_c%zu, \"%s\", ", props[i].field->index,
                  c->qualified);
        emit_c_string(g, props[i].name);
        sb_append(g->out, ");\n            continue;\n        }\n");
    }
    json_free(props, count);
    sb_append(g->out, "    }\n");
    const MethodSym *ctor = canonical_ctor(c);
    if (ctor) {
        /* What the constructor throws is a bad request, as Jackson's
         * ValueInstantiationException is. */
        sb_append(g->out, "    try {\n        *this = ");
        emit_self_type(g, c);
        sb_printf(g->out, "::coil_new%u(", ctor->overload);
        bool first = true;
        for (size_t i = 0; i < c->field_count; i++) {
            if (c->fields[i]->modifiers & MOD_STATIC) continue;
            sb_printf(g->out, "%sstd::move(coil_c%zu)", first ? "" : ", ", i);
            first = false;
        }
        sb_printf(g->out, ");\n    } catch (const ::coil::web::JsonError &) {\n        throw;\n    } catch (const ::coil::Panic &coil_e) {\n"
                  "        throw ::coil::web::detail::cannot_construct(\"%s\", coil_e);\n    }\n", c->qualified);
    }
    sb_append(g->out, "}\n}\n\n");
}

/* maxPoolSize -> "max-pool-size", as Spring writes a property's name. */
static void emit_setting_name(Gen *g, StrView name) {
    sb_append(g->out, "\"");
    for (size_t i = 0; i < name.len; i++) {
        char c = name.ptr[i];
        bool upper = c >= 'A' && c <= 'Z';
        if (c == '_') c = '-';
        if (upper) c = (char)(c - 'A' + 'a');
        if (upper && i) sb_append(g->out, "-");
        sb_append_n(g->out, &c, 1);
    }
    sb_append(g->out, "\"");
}

/* coil_bind: a class of settings, from those under the binder's prefix. A
 * record is created from its components' settings. */
static void emit_bind(Gen *g, const ClassSym *c) {
    if (!c->binds) return;
    open_namespace(g, c->package);
    StrBuf cls = {0};
    Gen cg = *g;
    cg.out = &cls;
    emit_cls_ident(&cg, c);
    if (c->is_record) {
        sb_printf(g->out, "%s %s::coil_bind_new([[maybe_unused]] ::coil::boot::Binder &coil_b) {\n", cls.data, cls.data);
        for (size_t i = 0; i < c->field_count; i++) {
            if (!sema_binds_field(c->fields[i])) continue;
            sb_append(g->out, "    ");
            emit_storage_type(g, c->fields[i]->type);
            sb_printf(g->out, " coil_c%zu;\n    coil_b.bind(", i);
            emit_setting_name(g, c->fields[i]->name);
            sb_printf(g->out, ", coil_c%zu);\n", i);
        }
        const MethodSym *ctor = canonical_ctor(c);
        sb_printf(g->out, "    return %s::coil_new%u(", cls.data, ctor ? ctor->overload : 1);
        const char *sep = "";
        for (size_t i = 0; i < c->field_count; i++) {
            if (!sema_binds_field(c->fields[i])) continue;
            sb_printf(g->out, "%sstd::move(coil_c%zu)", sep, i);
            sep = ", ";
        }
        sb_append(g->out, ");\n}\n");
    } else {
        sb_printf(g->out, "void %s::coil_bind([[maybe_unused]] ::coil::boot::Binder &coil_b) {\n", cls.data);
        if (c->superclass && c->superclass->cls->binds) {
            sb_append(g->out, "    this->");
            emit_type(g, *c->superclass);
            sb_append(g->out, "::coil_bind(coil_b);\n");
        }
        for (size_t i = 0; i < c->field_count; i++) {
            const FieldSym *f = c->fields[i];
            if (!f->bound) continue;
            sb_append(g->out, "    coil_b.bind(");
            emit_setting_name(g, f->name);
            sb_append(g->out, ", this->");
            emit_field_name(g, f);
            sb_append(g->out, ");\n");
        }
        sb_append(g->out, "}\n");
        if (json_ctor(c) && !c->is_abstract) {
            sb_printf(g->out, "\n%s %s::coil_bind_new(::coil::boot::Binder &coil_b) {\n    %s coil_o = %s::coil_new%u();\n"
                              "    coil_o.coil_bind(coil_b);\n    return coil_o;\n}\n",
                      cls.data, cls.data, cls.data, cls.data, json_ctor(c)->overload);
        }
    }
    sb_append(g->out, "}\n\n");
    sb_free(&cls);
}

static void emit_json_read(Gen *g, const ClassSym *c) {
    if (c->is_record) {
        emit_record_json_read(g, c);
        return;
    }
    if (c->is_enum) {
        /* Enums are read by name (runtime/include/coil/web/web.hpp). */
        open_namespace(g, c->package);
        sb_append(g->out, "void ");
        emit_cls_ident(g, c);
        sb_append(g->out, "::coil_json_read(const ::coil::web::JsonValue &) {}\n}\n\n");
        return;
    }
    open_namespace(g, c->package);
    const MethodSym *ctor = json_ctor(c);
    if (ctor && !c->is_abstract) {
        emit_class_template(g, c);
        emit_self_type(g, c);
        sb_append(g->out, " ");
        emit_self_type(g, c);
        sb_append(g->out, "::coil_json_new() {\n    return ");
        emit_self_type(g, c);
        sb_printf(g->out, "::coil_new%u();\n}\n\n", ctor->overload);
    }
    emit_class_template(g, c);
    sb_append(g->out, "void ");
    emit_self_type(g, c);
    sb_append(g->out, "::coil_json_read([[maybe_unused]] const ::coil::web::JsonValue &coil_v) {\n"
                      "    for ([[maybe_unused]] const auto &coil_p : coil_v.members) {\n");
    size_t count;
    JsonProp *props = json_properties(c, true, &count);
    for (size_t i = 0; i < count; i++) {
        if (props[i].method) {
            emit_json_setter_branch(g, c, &props[i]);
            continue;
        }
        emit_json_branch(g, &props[i]);
        sb_append(g->out, "::coil::web::read_property(coil_p.second, ");
        emit_member_of(g, c, props[i].field->owner);
        emit_field_name(g, props[i].field);
        sb_printf(g->out, ", \"%s\", ", c->qualified);
        emit_c_string(g, props[i].name);
        sb_append(g->out, ");\n            continue;\n        }\n");
    }
    json_free(props, count);
    sb_append(g->out, "    }\n}\n}\n\n");
}

static void emit_props(Gen *g, const ConfigProp *props, size_t n) {
    for (size_t i = 0; i < n; i++) {
        sb_append(g->out, "        {");
        emit_c_string(g, props[i].key);
        sb_append(g->out, ", ");
        emit_c_string(g, props[i].value);
        sb_append(g->out, "},\n");
    }
}

/* Is there a setting whose key starts so, in any of the files? */
static bool has_setting(const CodegenApp *app, const char *start) {
    size_t n = strlen(start);
    bool found = false;
    for (size_t i = 0; i < app->prop_count; i++) found = found || strncmp(app->props[i].key, start, n) == 0;
    for (size_t k = 0; k < app->profile_count; k++) {
        for (size_t i = 0; i < app->profiles[k].prop_count; i++) {
            found = found || strncmp(app->profiles[k].props[i].key, start, n) == 0;
        }
    }
    return found;
}

/* The application's settings (application.toml), for coil.boot. */
static void emit_app_info(Gen *g, const CodegenApp *app) {
    sb_append(g->out, "namespace coil::boot {\nconst AppInfo &app_info() {\n    static const AppInfo info{");
    emit_c_string(g, app->name);
    sb_append(g->out, ", ");
    emit_c_string(g, app->version ? app->version : "");
    sb_append(g->out, ", \"" COIL_VERSION "\", {\n");
    /* The root keys name and version, as coil.application.*. */
    sb_append(g->out, "        {\"coil.application.name\", ");
    emit_c_string(g, app->name);
    sb_append(g->out, "},\n");
    if (app->version) {
        sb_append(g->out, "        {\"coil.application.version\", ");
        emit_c_string(g, app->version);
        sb_append(g->out, "},\n");
    }
    emit_props(g, app->props, app->prop_count);
    if (app->profile_count) {
        sb_append(g->out, "    }, {\n");
        for (size_t i = 0; i < app->profile_count; i++) {
            sb_append(g->out, "        {");
            emit_c_string(g, app->profiles[i].name);
            sb_append(g->out, ", {\n");
            emit_props(g, app->profiles[i].props, app->profiles[i].prop_count);
            sb_append(g->out, "        }},\n");
        }
    }
    sb_append(g->out, "    }};\n    return info;\n}\n}\n\n");
}

/* Body of a generated or implicit method. */
static void emit_synthetic_body(Gen *g, const MethodSym *m) {
    sb_append(g->out, "{\n    ");
    switch (m->kind) {
    case MK_GETTER:
        sb_append(g->out, "return ");
        emit_field_ref(g, m->field, NULL);
        break;
    case MK_SETTER:
        raw_shared = true; /* a shared field gets its own copy, and the bean is left alone */
        emit_field_ref(g, m->field, NULL);
        raw_shared = false;
        sb_append(g->out, " = ");
        emit_ident(g, m->field->name);
        break;
    case MK_ENUM_VALUES: {
        const ClassSym *c = m->owner;
        sb_append(g->out, "return ::coil::lang::Array<");
        emit_cls_ident(g, c);
        sb_append(g->out, ">(std::vector<::coil::Nullable<");
        emit_cls_ident(g, c);
        sb_append(g->out, ">>{");
        for (size_t i = 0; i < c->constant_count; i++) {
            if (i) sb_append(g->out, ", ");
            emit_field_ref(g, c->constants[i], NULL);
        }
        sb_append(g->out, "})");
        break;
    }
    case MK_ENUM_VALUE_OF: {
        const ClassSym *c = m->owner;
        sb_append(g->out, "const ::coil::String &coil_n = coil_b0.get(\"name\");\n");
        for (size_t i = 0; i < c->constant_count; i++) {
            sb_printf(g->out, "    if (coil_n == \"" SV_FMT "\") return ", SV_ARG(c->constants[i]->name));
            emit_field_ref(g, c->constants[i], NULL);
            sb_append(g->out, ";\n");
        }
        sb_printf(g->out, "    throw ::coil::Panic(\"IllegalArgumentException: No enum constant %s.\" + coil_n)",
                  c->qualified);
        break;
    }
    case MK_ENUM_NAME: sb_append(g->out, "return ::coil::String(this->coil_name)"); break;
    case MK_ENUM_ORDINAL: sb_append(g->out, "return this->coil_ordinal"); break;
    case MK_ENUM_COMPARE:
        sb_append(g->out, "return this->coil_ordinal - coil_b0.get(\"compareTo() argument\").coil_ordinal");
        break;
    case MK_TO_STRING:
        if (m->owner->is_enum) {
            sb_append(g->out, "return ::coil::String(this->coil_name)");
            break;
        }
        if (m->owner->is_record) {
            /* Point[x=1, y=2] */
            const ClassSym *c = m->owner;
            sb_printf(g->out, "::coil::String s = \"" SV_FMT "[\";\n", SV_ARG(c->name));
            bool first = true;
            for (size_t i = 0; i < c->field_count; i++) {
                const FieldSym *f = c->fields[i];
                if (f->modifiers & MOD_STATIC) continue;
                sb_printf(g->out, "    s += \"%s" SV_FMT "=\";\n    s += ::coil::rt::str(this->", first ? "" : ", ",
                          SV_ARG(f->name));
                emit_field_name(g, f);
                sb_append(g->out, ");\n");
                first = false;
            }
            sb_append(g->out, "    return s + \"]\"");
            break;
        }
        /* Java: getClass().getName() + "@" + Integer.toHexString(hashCode()) */
        if (m->owner->in_hierarchy) {
            sb_append(g->out, "return ::coil::rt::concat(::coil::String(this->coil_class_name()) + \"@\", "
                              "::coil::rt::hex((this->");
        } else {
            sb_printf(g->out, "return ::coil::rt::concat(::coil::String(\"%s@\"), ::coil::rt::hex((this->",
                      shown_name(m->owner));
        }
        emit_method_name(g, m->owner->hash_code);
        sb_append(g->out, "()).get(\"hashCode()\")))");
        break;
    case MK_HASH_CODE:
        if (m->owner->is_enum) {
            sb_append(g->out, "return ::coil::Int(::coil::rt::jhash(::coil::String(this->coil_name)))");
        } else if (m->owner->is_record) {
            sb_append(g->out, "std::uint32_t h = 0;\n");
            for (size_t i = 0; i < m->owner->field_count; i++) {
                const FieldSym *f = m->owner->fields[i];
                if (f->modifiers & MOD_STATIC) continue;
                sb_append(g->out, "    h = 31 * h + static_cast<std::uint32_t>(::coil::rt::jhash(this->");
                emit_field_name(g, f);
                sb_append(g->out, "));\n");
            }
            sb_append(g->out, "    return ::coil::Int(static_cast<std::int32_t>(h))");
        } else {
            sb_append(g->out, "return static_cast<::coil::Int>(this->identity())");
        }
        break;
    default: sb_append(g->out, "/*unreachable*/"); break;
    }
    sb_append(g->out, ";\n}");
}

static const MethodSym *own_method(const ClassSym *c, const char *name) {
    for (size_t i = 0; i < c->method_count; i++) {
        if (c->methods[i]->kind == MK_USER && sv_eq_cstr(c->methods[i]->name, name)) return c->methods[i];
    }
    return NULL;
}

/* Throwable's toString() and printStackTrace(): prelude.c declares them with
 * placeholder bodies, as they need the object's class name and stderr. */
static bool emit_throwable_body(Gen *g, const MethodSym *m) {
    if (!m->owner->prelude || m->owner->superclass) return false;
    if (sv_eq_cstr(m->name, "toString")) {
        /* Java's: the class name, ": " and getLocalizedMessage() */
        sb_append(g->out, "{\n    ::coil::Nullable<::coil::String> msg = this->");
        emit_method_name(g, own_method(m->owner, "getMessage"));
        sb_append(g->out, "();\n    ::coil::String name = this->coil_class_name();\n"
                          "    return msg.is_null() ? name : name + \": \" + msg.unchecked();\n}");
        return true;
    }
    if (sv_eq_cstr(m->name, "printStackTrace")) {
        sb_append(g->out, "{\n    ::coil::rt::print_trace(this->coil_trace());\n}");
        return true;
    }
    return false;
}

/* What ties coil.lang's exception classes to the runtime: describing an
 * exception with its causes, and the object for a runtime error. */
static void emit_throwable_support(Gen *g, const Program *prog) {
    open_namespace(g, prog->throwable->package);
    sb_append(g->out, "::coil::String Throwable::coil_trace() {\n    auto cause = this->");
    emit_method_name(g, own_method(prog->throwable, "getCause"));
    sb_append(g->out, "();\n    ::coil::String s = this->coil_str();\n"
                      "    return cause.is_null() ? s : s + \"\\nCaused by: \" + cause.get(\"cause\").coil_trace();\n}\n\n"
                      "std::shared_ptr<const ::coil::Any> Throwable::coil_cause() {\n    auto cause = this->");
    emit_method_name(g, own_method(prog->throwable, "getCause"));
    sb_append(g->out, "();\n    return cause.is_null() ? nullptr : "
                      "std::make_shared<const ::coil::Any>(::coil::rt::view(cause));\n}\n\n"
                      "static ::coil::Any coil_make_throwable(const ::coil::String &name, "
                      "const ::coil::Nullable<::coil::String> &msg) {\n");
    for (size_t i = 0; i < prog->class_count; i++) {
        const ClassSym *c = prog->classes[i];
        if (!c->prelude) continue;
        const MethodSym *ctor = NULL;
        for (size_t k = 0; k < c->ctor_count; k++) {
            if (c->ctors[k]->param_count == 1 && c->ctors[k]->params[0].kind == TY_STRING) ctor = c->ctors[k];
        }
        if (!ctor) continue; /* ResponseStatusException: only programs throw it */
        /* Also for the classes below it that are left out: the program never
         * names those, so only the name they print as can tell. */
        sb_append(g->out, "    for (const char *n : {");
        const char *sep = "";
        for (size_t k = 0; k < prog->exception_count; k++) {
            const ClassSym *x = prog->exceptions[k];
            while (!x->used) x = x->supers[0].cls;
            if (x != c) continue;
            sb_printf(g->out, "%s\"%s\"", sep, prog->exceptions[k]->display);
            sep = ", ";
        }
        sb_printf(g->out, "}) {\n        if (name != n) continue;\n        %s e = %s::coil_new%u(msg);\n"
                          "        e.coil_alias = n;\n",
                  c->display, c->display, ctor->overload);
        if (strcmp(c->display, "ExecutionException") == 0 || strcmp(c->display, "CompletionException") == 0) {
            sb_append(g->out, "        if (const void *d = ::coil::rt::pending_details()) {\n"
                              "            const auto *t = static_cast<const ::coil::Any *>(d)->view().as<Throwable>();\n"
                              "            if (t) e.cause = ::coil::Nullable<Throwable>(*t);\n"
                              "        }\n");
        }
        sb_append(g->out, "        return ::coil::Any(e);\n    }\n");
    }
    sb_append(g->out, "    return coil_make_throwable(\"RuntimeException\", msg.is_null() ? name : name + \": \" + "
                      "msg.unchecked());\n}\n\n"
                      /* Before the static fields, whose initializers may catch. */
                      "[[maybe_unused]] static const bool coil_throwables = "
                      "::coil::rt::set_make_throwable(&coil_make_throwable);\n\n"
                      /* coil.security asks whether a thrown object is an AuthenticationException, ... */
                      "static bool coil_instance_of(const ::coil::Any &v, const char *cls) {\n"
                      "    [[maybe_unused]] ::coil::ObjView o = v.view();\n");
    for (size_t i = 0; i < prog->class_count; i++) {
        const ClassSym *c = prog->classes[i];
        if (!c->prelude) continue;
        sb_printf(g->out, "    if (std::strcmp(cls, \"%s\") == 0) return o.as<%s>() != nullptr;\n", c->display, c->display);
    }
    sb_append(g->out, "    return false;\n}\n"
                      "[[maybe_unused]] static const bool coil_instance_hook = "
                      "::coil::security::detail::set_instance_of(&coil_instance_of);\n");
    size_t errors = 0;
    for (size_t i = 0; i < prog->class_count; i++) errors += is_security_error(prog->classes[i]);
    if (errors == 2) {
        sb_append(g->out, "[[maybe_unused]] static const bool coil_handler_hook = "
                          "::coil::security::detail::set_handler_calls<AuthenticationException, AccessDeniedException>();\n");
    }
    sb_append(g->out, "}\n\n");
}

/* A @Transactional method's body: returning commits, and so does throwing a
 * checked exception, as in Spring; any other exception rolls back. */
static void emit_transactional(Gen *g, const MethodSym *m, const Program *prog) {
    sb_printf(g->out, "{\n    %s::coil::data::transactional(this->coil_db, ",
              m->ret.kind == TY_VOID ? "" : "return ");
    if (m->throws_count) {
        sb_append(g->out, "[](const ::coil::ObjView &e) {\n        return e.as<");
        emit_class_name(g, prog->throwable);
        sb_append(g->out, ">()");
        for (size_t i = 0; i < prog->exception_count; i++) {
            const char *n = prog->exceptions[i]->display;
            if (strcmp(n, "RuntimeException") != 0 && strcmp(n, "Error") != 0) continue;
            sb_append(g->out, " && !e.as<");
            emit_class_name(g, prog->exceptions[i]);
            sb_append(g->out, ">()");
        }
        sb_append(g->out, ";\n    }, ");
    } else {
        sb_append(g->out, "nullptr, ");
    }
    sb_append(g->out, "[&]() -> ");
    emit_storage_type(g, m->ret);
    sb_append(g->out, " ");
    emit_body(g, m->decl->body, 1);
    sb_append(g->out, ");\n}");
}

/* What a security expression reads: {"order.owner", arg_text(order.get("order").getOwner())}, ... */
static void emit_expression_values(Gen *g, const MethodSym *m, const ExprPath *paths, size_t count) {
    for (size_t i = 0; i < count; i++) {
        const ExprPath *p = &paths[i];
        sb_append(g->out, i ? ", {" : "{");
        emit_c_string(g, p->text);
        sb_append(g->out, ", [&] { return ::coil::security::detail::arg_text(");
        if (p->param < 0) sb_append(g->out, "coil_result");
        else emit_param_name(g, m, (size_t)p->param);
        for (size_t k = 0; k < p->step_count; k++) {
            sb_append(g->out, ".get(");
            emit_c_string(g, p->text);
            sb_append(g->out, ").");
            if (p->steps[k].method) {
                emit_method_name(g, p->steps[k].method);
                sb_append(g->out, "()");
            } else {
                emit_field_name(g, p->steps[k].field);
                if (is_shared_field(p->steps[k].field)) sb_append(g->out, ".ref()");
            }
        }
        sb_append(g->out, "); }}");
    }
}

/* @PreAuthorize, @Secured, @RolesAllowed: the check before the body. Opens a block. */
static void emit_method_security(Gen *g, const MethodSym *m) {
    sb_append(g->out, "{\n    ::coil::security::detail::");
    if (m->pre_authorize) {
        sb_append(g->out, "authorize(");
        emit_c_string(g, m->pre_authorize);
        sb_append(g->out, ", {");
        emit_expression_values(g, m, m->pre_paths, m->pre_path_count);
        sb_append(g->out, "});\n    ");
    } else {
        sb_append(g->out, "secured({");
        for (size_t i = 0; i < m->secured_count; i++) {
            if (i) sb_append(g->out, ", ");
            emit_c_string(g, m->secured[i]);
        }
        sb_append(g->out, "});\n    ");
    }
}

/* A method of a class with mocks that a mock answers itself. */
static bool asks_mock(const MethodSym *m) {
    if (!m->owner->mock_hooks || is_static(m->modifiers) || m->tparam_count) return false;
    if (m->kind != MK_USER && m->kind != MK_GETTER && m->kind != MK_SETTER) return false;
    /* As in Mockito, not these. */
    return !(m->param_count == 0 && (sv_eq_cstr(m->name, "toString") || sv_eq_cstr(m->name, "hashCode"))) &&
           !(m->param_count == 1 && sv_eq_cstr(m->name, "equals"));
}

/* X::coil_mock_new(), and for interfaces and abstract classes the class of
 * its mocks, X_coil_mock. */
static void emit_mock(Gen *g, const ClassSym *c) {
    if (!c->mocked) return;
    open_namespace(g, c->package);
    StrBuf cls = {0};
    Gen cg = *g;
    cg.out = &cls;
    emit_cls_ident(&cg, c);
    const char *n = cls.data;
    if (c->is_abstract) { /* interfaces too */
        sb_printf(g->out, "class %s_coil_mock final : public ", n);
        if (c->is_repository) {
            sb_printf(g->out, "::coil::test::%sRepositoryMock<%s, ", c->is_jpa ? "Jpa" : "Crud", n);
            emit_type(g, c->entity_type);
            sb_append(g->out, ", ");
            emit_type(g, c->id_type);
            sb_append(g->out, ">");
        } else if (c->is_interface) {
            sb_printf(g->out, "::coil::test::MockBase<%s>", n);
        } else {
            sb_append(g->out, n);
        }
        sb_printf(g->out, " {\npublic:\n    %s_coil_mock *coil_clone() const override { return new %s_coil_mock(*this); }\n",
                  n, n);
        for (size_t i = 0; i < c->vis_count; i++) {
            const MethodSym *m = c->vis[i];
            const ClassSym *o = m->owner;
            if (is_static(m->modifiers) || m->tparam_count || m->kind == MK_BRIDGE || (m->modifiers & MOD_PRIVATE)) continue;
            if (!m->is_abstract && (!o->is_interface || o->library != LIB_NONE)) continue; /* it asks itself */
            if (o->library != LIB_NONE && c->is_repository && strncmp(o->qualified, "coil.data.", 10) == 0) continue;
            if ((m->param_count == 0 && (sv_eq_cstr(m->name, "toString") || sv_eq_cstr(m->name, "hashCode"))) ||
                (m->param_count == 1 && sv_eq_cstr(m->name, "equals"))) {
                continue;
            }
            sb_append(g->out, "    ");
            emit_storage_type(g, type_in_class(m->ret, m->owner, c));
            sb_append(g->out, " ");
            emit_method_name(g, m);
            sb_append(g->out, "(");
            for (size_t k = 0; k < m->param_count; k++) {
                if (k) sb_append(g->out, ", ");
                emit_storage_type(g, type_in_class(m->params[k], m->owner, c));
                sb_printf(g->out, " coil_b%zu", k);
            }
            sb_append(g->out, ") override { return ");
            emit_mock_call(g, m, c, true);
            sb_append(g->out, "; }\n");
        }
        sb_append(g->out, "};\n");
    }
    sb_printf(g->out, "::coil::Nullable<%s> %s::coil_mock_new() {\n    %s%s coil_o;\n", n, n, n,
              c->is_abstract ? "_coil_mock" : "");
    if (!c->is_interface) sb_printf(g->out, "    coil_o.coil_mock = std::make_shared<::coil::test::MockState>(%s::coil_simple);\n", n);
    sb_printf(g->out, "    return ::coil::Nullable<%s>(coil_o);\n}\n}\n\n", n);
    sb_free(&cls);
}

/* How the arguments of mocks compare objects without an equals(): by field. */
static void emit_likes(Gen *g, const Program *prog) {
    sb_append(g->out, "namespace {\n");
    for (size_t i = 0; i < prog->class_count; i++) {
        const ClassSym *c = prog->classes[i];
        if (c->is_abstract || c->tparam_count || c->is_enum || c->prelude || c->is_anon || is_bean(c) || user_equals(c)) continue;
        StrBuf cls = {0};
        Gen cg = *g;
        cg.out = &cls;
        emit_class_name(&cg, c);
        sb_printf(g->out, "[[maybe_unused]] const bool coil_like%zu = ::coil::test::like_as<%s>([](const ::coil::ObjView &a, const "
                          "::coil::ObjView &b) {\n    [[maybe_unused]] const auto &x = *a.as<%s>();\n    [[maybe_unused]] const auto "
                          "&y = *b.as<%s>();\n    return true", i, cls.data, cls.data, cls.data);
        sb_free(&cls);
        for (const ClassSym *s = c; s && s->library == LIB_NONE; s = s->superclass ? s->superclass->cls : NULL) {
            for (size_t k = 0; k < s->field_count; k++) {
                const FieldSym *f = s->fields[k];
                if (is_static(f->modifiers) || is_shared_field(f) || f->is_logger) continue;
                sb_append(g->out, " &&\n           ::coil::test::alike(x.");
                emit_cls_ident(g, s); /* found as a base class, generic or not */
                sb_append(g->out, "::");
                emit_field_name(g, f);
                sb_append(g->out, ", y.");
                emit_cls_ident(g, s);
                sb_append(g->out, "::");
                emit_field_name(g, f);
                sb_append(g->out, ")");
            }
        }
        sb_append(g->out, ";\n});\n");
    }
    sb_append(g->out, "}\n\n");
}

/* The calls of a test class's methods with one role. */
static void emit_test_steps(Gen *g, const ClassSym *c, TestRole role, const char *how) {
    for (size_t i = 0; i < c->test_method_count; i++) {
        size_t at = role == TEST_AFTER_EACH ? c->test_method_count - 1 - i : i; /* the subclass's first */
        const MethodSym *m = c->test_methods[at];
        if (m->test_role != role) continue;
        sb_printf(g->out, "            coil_run.%s([&] { coil_t->", how);
        emit_method_name(g, m);
        sb_append(g->out, "(); });\n");
    }
}

/* A test class, as ::coil::test::run() takes it. */
static void emit_suite(Gen *g, const ClassSym *c) {
    StrBuf cls = {0};
    Gen cg = *g;
    cg.out = &cls;
    emit_class_name(&cg, c);
    sb_append(g->out, "        {");
    emit_c_string(g, c->qualified);
    sb_append(g->out, ", ");
    emit_c_string(g, c->test.name ? c->test.name : c->qualified);
    sb_append(g->out, ", ");
    if (c->test.disabled) emit_c_string(g, c->test.disabled);
    else sb_append(g->out, "nullptr");
    for (int pass = 0; pass < 2; pass++) {
        sb_append(g->out, ", {");
        const char *sep = "";
        for (size_t i = 0; i < c->test_method_count; i++) {
            const MethodSym *m = c->test_methods[pass ? c->test_method_count - 1 - i : i];
            if (m->test_role != (pass ? TEST_AFTER_ALL : TEST_BEFORE_ALL)) continue;
            sb_printf(g->out, "%s[] { ", sep);
            emit_class_name(g, m->owner);
            sb_append(g->out, "::");
            emit_method_name(g, m);
            sb_append(g->out, "(); }");
            sep = ", ";
        }
        sb_append(g->out, "}");
    }
    sb_append(g->out, ", {\n");
    for (size_t i = 0; i < c->test_method_count; i++) {
        const MethodSym *m = c->test_methods[i];
        if (m->test_role != TEST_CASE) continue;
        StrBuf name = {0};
        sb_append_sv(&name, m->name);
        sb_append(g->out, "            {");
        emit_c_string(g, name.data);
        sb_append(g->out, ", ");
        emit_c_string(g, m->test.name ? m->test.name : name.data);
        sb_append(g->out, ", ");
        if (m->test.disabled) emit_c_string(g, m->test.disabled);
        else sb_append(g->out, "nullptr");
        sb_append(g->out, ", [](::coil::test::Run &coil_run) {\n");
        sb_free(&name);
        sb_printf(g->out, "            std::unique_ptr<%s> coil_t;\n", cls.data);
        if (c->boot_test_ann) {
            sb_append(g->out, "            ::coil::boot::detail::State *coil_s = nullptr;\n"
                              "            coil_run.step([&] { coil_s = &::coil::test::context<");
            emit_class_name(g, c->test_app);
            sb_append(g->out, ">({");
            for (size_t k = 0; k < c->test_setting_count; k++) {
                sb_append(g->out, k ? ", {" : "{");
                emit_c_string(g, c->test_settings[2 * k]);
                sb_append(g->out, ", ");
                emit_c_string(g, c->test_settings[2 * k + 1]);
                sb_append(g->out, "}");
            }
            sb_append(g->out, "}, {");
            for (size_t k = 0; k < c->test_arg_count; k++) {
                if (k) sb_append(g->out, ", ");
                emit_c_string(g, c->test_args[k]);
            }
            sb_append(g->out, "}, {");
            const char *sep = "";
            for (size_t k = 0; k < c->field_count; k++) {
                const FieldSym *f = c->fields[k];
                if (!f->mock_ann) continue;
                for (size_t n = 0; n < (f->wire.choices ? f->wire.choice_count : 1); n++) {
                    const char *bean = f->wire.choices ? f->wire.choices[n].name : f->wire.bean;
                    sb_printf(g->out, "%s::coil::test::mock_bean<", sep);
                    emit_type(g, f->wire.choices ? f->wire.choices[n].type : f->wire.type);
                    sb_append(g->out, ">(");
                    emit_c_string(g, bean);
                    sb_append(g->out, ")");
                    sep = ", ";
                }
            }
            sb_append(g->out, "}); });\n");
            if (m->transactional_ann && uses_data) {
                /* The test's own transaction, never committed, as in Spring. */
                sb_append(g->out, "            std::shared_ptr<::coil::data::Database> coil_db;\n"
                                  "            std::unique_ptr<::coil::data::Transaction> coil_tx;\n"
                                  "            coil_run.step([&] {\n                coil_db = ::coil::boot::database_of(*coil_s);\n"
                                  "                coil_tx = std::make_unique<::coil::data::Transaction>(*coil_db);\n            });\n");
            }
            sb_printf(g->out, "            coil_run.step([&] { coil_t = ::coil::test::create<%s>(*coil_s); });\n", cls.data);
        } else {
            for (size_t k = 0; k < c->ctor_count; k++) {
                if (c->ctors[k]->param_count) continue;
                sb_printf(g->out, "            coil_run.step([&] { coil_t.reset(new %s(%s::coil_new%u())); });\n", cls.data,
                          cls.data, c->ctors[k]->overload);
            }
        }
        sb_append(g->out, "            if (!coil_t) return;\n");
        emit_test_steps(g, c, TEST_BEFORE_EACH, "step");
        sb_append(g->out, "            coil_run.step([&] { coil_t->");
        emit_method_name(g, m);
        sb_append(g->out, "(); });\n");
        emit_test_steps(g, c, TEST_AFTER_EACH, "always");
        if (c->boot_test_ann) sb_append(g->out, "            ::coil::test::reset_bean_mocks();\n");
        sb_append(g->out, "            }},\n");
    }
    sb_append(g->out, "        }},\n");
    sb_free(&cls);
}

static void emit_test_main(Gen *g, const Program *prog, bool logs) {
    sb_append(g->out, "int main(int argc, char **argv) {\n    return ::coil::rt::run_main([&]() -> int {\n");
    if (logs) sb_printf(g->out, "        ::coil::boot::logs::install(%s);\n", prog->uses_boot ? "true" : "false");
    sb_append(g->out, "        return ::coil::test::run({\n");
    for (size_t i = 0; i < prog->test_count; i++) emit_suite(g, prog->tests[i]);
    sb_printf(g->out, "        }, argc, argv, [] { %s});\n    });\n}\n",
              prog->uses_boot_tests ? "::coil::test::close_contexts(); " : "");
}

static void emit_method_def(Gen *g, const MethodSym *m, const Program *prog) {
    if (!has_cpp_method(m) || !has_body(m)) return;
    g->src = m->owner->src;
    g->cls = m->owner;
    open_namespace(g, m->owner->package);
    emit_class_template(g, m->owner);
    emit_method_template(g, m);
    emit_storage_type(g, m->ret);
    sb_append(g->out, " ");
    emit_self_type(g, m->owner);
    sb_append(g->out, "::");
    emit_method_name(g, m);
    emit_params(g, m);
    sb_append(g->out, " ");
    bool hooked = asks_mock(m);
    if (hooked) {
        sb_append(g->out, "{\n    if (this->coil_mock) {\n        return ");
        emit_mock_call(g, m, m->owner, false);
        sb_append(g->out, ";\n    }\n    ");
    }
    bool framed = m->owner->is_test && m->decl;
    if (framed) sb_append(g->out, "{\n    ::coil::test::Frame coil_frame;\n    ");
    const char *monitor = m->kind == MK_BRIDGE ? NULL : locked_by(m);
    bool secured = m->kind != MK_BRIDGE && m->security_ann && (m->pre_authorize || m->secured_count);
    if (secured) emit_method_security(g, m);
    /* @PostAuthorize: the rest makes the result, which is then checked. */
    bool post = m->kind != MK_BRIDGE && m->post_security_ann && m->post_authorize;
    if (post) {
        sb_append(g->out, m->ret.kind == TY_VOID ? "{\n    [&]() -> " : "{\n    auto coil_result = [&]() -> ");
        emit_storage_type(g, m->ret);
        sb_append(g->out, " {\n    ");
    }
    /* @Async: all of it runs on the executor, as Spring's proxy around the
     * others has it. The parameters are copied. */
    bool async = m->kind != MK_BRIDGE && m->async_ann;
    if (async) {
        sb_append(g->out, "{\n    return ::coil::boot::async(this->coil_executor, \"");
        sb_printf(g->out, "%s." SV_FMT "\", [=]() mutable -> ", m->owner->qualified, SV_ARG(m->name));
        emit_storage_type(g, m->ret);
        sb_append(g->out, " ");
    }
    bool validated = m->kind != MK_BRIDGE && m->validated;
    /* @Retryable: each try takes its own locks and transaction. Arguments that
     * don't pass validation are not tried again. */
    const RetrySpec *retry = m->kind != MK_BRIDGE ? m->retry : NULL;
    if (retry) {
        if (validated) emit_method_validation(g, m); /* opens a block */
        sb_printf(g->out, "{\n    return ::coil::boot::retry::run(::coil::boot::retry::Policy{%" PRId64 ", %" PRId64 ", %.6f, %" PRId64 "},\n"
                          "        [=]() mutable -> ", retry->attempts, retry->delay, retry->multiplier, retry->max_delay);
        emit_storage_type(g, m->ret);
        sb_append(g->out, " ");
    }
    bool state_locks = m->outer_uses.count > 0;
    if (state_locks) {
        sb_append(g->out, "{\n");
        emit_state_locks(g, &m->outer_uses, 1);
    }
    if (validated && !retry) emit_method_validation(g, m);
    if (monitor) sb_printf(g->out, "{\n    ::coil::rt::Locked coil_locked(%s);\n    ", monitor);
    if (m->kind == MK_BRIDGE) {
        sb_append(g->out, "{\n    return this->");
        emit_method_name(g, m->target);
        sb_append(g->out, "(");
        for (size_t k = 0; k < m->param_count; k++) sb_printf(g->out, "%scoil_b%zu", k ? ", " : "", k);
        sb_append(g->out, ");\n}");
    } else if (emit_throwable_body(g, m)) {
        /* done */
    } else if (m->transactional_ann && uses_data && !m->test_role) { /* a test's is rolled back: emit_suite */
        emit_transactional(g, m, prog);
    } else if (m->decl) {
        emit_body(g, m->decl->body, 0);
    } else {
        emit_synthetic_body(g, m);
    }
    if (monitor) sb_append(g->out, "\n}");
    if (validated && !retry) sb_append(g->out, "\n}");
    if (post) {
        sb_append(g->out, "\n    }();\n    ::coil::security::detail::authorize(");
        emit_c_string(g, m->post_authorize);
        sb_append(g->out, ", {");
        emit_expression_values(g, m, m->post_paths, m->post_path_count);
        sb_append(g->out, m->ret.kind == TY_VOID ? "});\n}" : "});\n    return coil_result;\n}");
    }
    if (secured) sb_append(g->out, "\n}");
    if (state_locks) sb_append(g->out, "\n}");
    if (retry) {
        emit_retry_end(g, m, retry);
        if (validated) sb_append(g->out, "\n}");
    }
    if (async) sb_append(g->out, ");\n}");
    if (framed) sb_append(g->out, "\n}");
    if (hooked) sb_append(g->out, "\n}");
    sb_append(g->out, "\n}\n\n");
}

static void emit_main(Gen *g, const Program *prog, bool logs) {
    const MethodSym *m = prog->entry_main;
    bool returns_int = m->ret.kind == TY_INT;
    if (m->param_count) {
        /* As in Java, the arguments exclude the program name. */
        sb_append(g->out, "int main(int argc, char **argv) {\n"
                          "    return ::coil::rt::run_main([&]() -> int {\n"
                          "        auto coil_args = ::coil::rt::program_args(argc, argv);\n");
    } else {
        sb_append(g->out, "int main() {\n    return ::coil::rt::run_main([]() -> int {\n");
    }
    if (logs) {
        sb_printf(g->out, "        ::coil::boot::logs::install(%s);\n", prog->uses_boot ? "true" : "false");
    }
    StrBuf call = {0};
    Gen cg = {&call, NULL, false, NULL, NULL};
    if (is_static(m->modifiers)) {
        emit_class_name(&cg, prog->entry);
        sb_append(&call, "::");
    } else {
        sb_append(g->out, "        auto app = ");
        emit_class_name(g, prog->entry);
        sb_printf(g->out, "::coil_new%u();\n", prog->entry_ctor->overload);
        sb_append(&call, "app.");
    }
    emit_method_name(&cg, m);
    sb_append(&call, m->param_count == 2   ? "(::coil::Int(argc - 1), coil_args)"
                     : m->param_count == 1 ? "(coil_args)"
                                           : "()");
    if (returns_int) {
        sb_printf(g->out, "        return static_cast<int>((%s).get(\"main()\"));\n", call.data);
    } else {
        sb_printf(g->out, "        %s;\n        return 0;\n", call.data);
    }
    sb_free(&call);
    sb_append(g->out, "    });\n}\n");
}

bool codegen_uses_data(const Program *prog, const CodegenApp *app) {
    bool used = prog->uses_jdbc || has_setting(app, "database.url");
    for (size_t i = 0; i < prog->class_count; i++) {
        const ClassSym *c = prog->classes[i];
        used = used || c->entity_count > 0 || c->is_repository || c->transactional;
    }
    return used && prog->uses_boot;
}

void codegen_cpp(const Program *prog, const CodegenApp *app, StrBuf *out) {
    Gen g = {out, NULL, prog->uses_web || prog->uses_json, NULL, NULL};
    foreach_count = 0;
    multi_super = prog->multi_super;
    uses_validation = prog->uses_validation;
    temp_count = 0;
    bound_len = 0;
    sb_append(out, "// Generated by coil " COIL_VERSION ". Do not edit.\n"
                   "#include <coil/runtime.hpp>\n");
    /* Applications can also get their [logs] settings when they start. */
    bool logs = prog->uses_boot || has_setting(app, "logs.");
    if (logs) sb_append(out, "#include <coil/boot/logs.hpp>\n");
    bool data = uses_data = codegen_uses_data(prog, app);
    if (data) sb_append(out, "#include <coil/boot/database.hpp>\n");
    if (data && prog->uses_json) sb_append(out, "#include <coil/data/json.hpp>\n");
    if (prog->uses_mapper) sb_append(out, "#include <coil/json/mapper.hpp>\n");
    if (prog->uses_concurrent) sb_append(out, "#include <coil/util/concurrent.hpp>\n");
    if (prog->uses_tasks) sb_append(out, "#include <coil/boot/tasks.hpp>\n");
    if (prog->uses_client) sb_append(out, "#include <coil/web/client.hpp>\n");
    if (prog->uses_ipc) sb_append(out, "#include <coil/ipc/ipc.hpp>\n");
    if (prog->uses_retry) sb_append(out, "#include <coil/boot/retry.hpp>\n");
    if (prog->uses_relay) sb_append(out, "#include <coil/relay/relay.hpp>\n");
    if (prog->uses_websocket) sb_append(out, "#include <coil/web/websocket.hpp>\n");
    if (prog->uses_binding) sb_append(out, "#include <coil/boot/binder.hpp>\n");
    test_file_count = 0;
    if (prog->has_tests) {
        sb_append(out, "#include <coil/test/test.hpp>\n");
        if (prog->uses_boot_tests) sb_append(out, "#include <coil/test/boot.hpp>\n");
        if (prog->uses_test_client) sb_append(out, "#include <coil/test/client.hpp>\n");
        test_files = xcalloc(prog->class_count + 1, sizeof *test_files);
        for (size_t i = 0; i < prog->class_count; i++) {
            const ClassSym *c = prog->classes[i];
            if (!c->is_test) continue;
            bool have = false;
            for (size_t k = 0; k < test_file_count; k++) have = have || test_files[k] == c->src;
            if (have) continue;
            /* From the project's directory: test/shop/CartTest.cl. */
            const char *path = c->src->path;
            for (const char *p = path; (p = strstr(p, "test/")) != NULL; p++) {
                if (p == c->src->path || p[-1] == '/') path = p;
            }
            sb_printf(out, "%s[[maybe_unused]] static constexpr const char *coil_test_file%zu = ", test_file_count ? "" : "\n", test_file_count);
            emit_c_string(&g, path);
            sb_append(out, ";\n");
            test_files[test_file_count++] = c->src;
        }
    }
    sb_append(out, "\n");

    for (size_t i = 0; i < prog->class_count; i++) {
        open_namespace(&g, prog->classes[i]->package);
        emit_class_template(&g, prog->classes[i]);
        sb_append(out, "class ");
        emit_cls_ident(&g, prog->classes[i]);
        sb_append(out, ";\n}\n");
    }
    sb_append(out, "\n");
    /* Variables of a class with subclasses (or an interface) hold their
     * object on the heap: Nullable<T, true>. */
    bool any_poly = false;
    for (size_t i = 0; i < prog->class_count; i++) any_poly = any_poly || prog->classes[i]->is_poly;
    if (any_poly) {
        sb_append(out, "namespace coil {\n");
        for (size_t i = 0; i < prog->class_count; i++) {
            const ClassSym *c = prog->classes[i];
            if (!c->is_poly || is_security_error(c)) continue; /* those: the runtime's (handlers.hpp) */
            if (prog->uses_websocket && c->prelude && strcmp(c->display, "Exception") == 0) continue; /* websocket.hpp's */
            if (c->tparam_count) emit_class_template(&g, c);
            else sb_append(out, "template <>\n");
            sb_append(out, "struct is_poly<");
            emit_class_name(&g, c);
            if (c->tparam_count) {
                sb_append(out, "<");
                for (unsigned k = 0; k < c->tparam_count; k++) sb_printf(out, "%scoil_tp_%s", k ? ", " : "", c->tparams[k]);
                sb_append(out, ">");
            }
            sb_append(out, "> : std::true_type {};\n");
        }
        sb_append(out, "}\n\n");
    }

    /* A class holding another by value needs that one defined first. */
    for (size_t i = 0; i < prog->class_count; i++) emit_class_def(&g, prog->def_order[i]);

    if (prog->throwable) emit_throwable_support(&g, prog);

    for (int bodies = 0; data && bodies < 2; bodies++) { /* they refer to each other */
        for (size_t i = 0; i < prog->class_count; i++) {
            if (!prog->classes[i]->table) continue;
            sb_append(out, "namespace coil::data {\n");
            emit_mapping(&g, prog->classes[i], bodies);
            sb_append(out, "}\n\n");
        }
    }
    for (size_t i = 0; data && i < prog->class_count; i++) {
        if (prog->classes[i]->is_repository) emit_repository(&g, prog->classes[i]);
    }

    in_function = false;
    for (size_t i = 0; i < prog->static_field_count; i++) emit_static_field_def(&g, prog->static_fields[i]);
    in_function = true;
    if (prog->static_field_count) sb_append(out, "\n");

    for (size_t i = 0; i < prog->class_count; i++) {
        const ClassSym *c = prog->classes[i];
        emit_object_support(&g, c);
        for (size_t k = 0; k < c->method_count; k++) emit_method_def(&g, c->methods[k], prog);
        if (is_bean(c)) emit_boot_support(&g, c);
        emit_bind(&g, c);
        if (c->is_application) emit_boot_context(&g, c, data, prog->uses_web || prog->mvc_configurer);
        if (g.web) {
            emit_json(&g, c);
            emit_json_read(&g, c);
        }
        bool routes = false;
        for (size_t k = 0; k < c->method_count; k++) routes = routes || c->methods[k]->route_path || c->methods[k]->handles_ann;
        if (routes) {
            open_namespace(&g, c->package);
            for (size_t k = 0; k < c->method_count; k++) {
                if (c->methods[k]->route_path || c->methods[k]->handles_ann) emit_route(&g, c, c->methods[k]);
            }
            emit_error_dispatch(&g, c);
            sb_append(out, "}\n\n");
        }
    }
    for (size_t i = 0; i < prog->class_count; i++) emit_validate(&g, prog->classes[i]);
    if (logs) emit_app_info(&g, app);
    if (!prog->has_tests) {
        emit_main(&g, prog, logs);
        return;
    }
    for (size_t i = 0; i < prog->class_count; i++) emit_mock(&g, prog->classes[i]);
    emit_likes(&g, prog);
    emit_test_main(&g, prog, logs);
    free(test_files);
    test_files = NULL;
}

#include "coil/parser.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Recursive-descent parser. Error handling is panic-mode: the first error
 * sets `panic`, which suppresses further reports until the parser resyncs at
 * a statement, member or top-level boundary. */

#define MAX_DEPTH 512

typedef struct {
    const SourceFile *src;
    const Token *toks;
    size_t count;
    size_t pos;
    Arena *arena;
    Diag *diag;
    bool panic;
    bool eof_reported; /* one "found end of file" is enough */
    bool had_error;
    unsigned depth;
    bool no_lambda; /* case labels: `case A -> x` is not a lambda */
} Parser;

typedef Vec(Expr *) ExprVec;
typedef Vec(Stmt *) StmtVec;
typedef Vec(TypeRef *) TypeVec;
typedef Vec(StrView) NameVec;
typedef Vec(Annotation) AnnotationVec;
typedef Vec(AnnotationArg) AnnotationArgVec;
typedef Vec(Param) ParamVec;
typedef Vec(Member) MemberVec;
typedef Vec(ClassDecl) ClassVec;
typedef Vec(Import) ImportVec;
typedef Vec(TypeParam) TypeParamVec;
typedef Vec(LambdaParam) LambdaParamVec;
typedef Vec(CatchClause) CatchVec;
typedef Vec(SwitchCase) CaseVec;
typedef Vec(EnumConstant) ConstantVec;

/* Moves a heap Vec into the arena. */
#define FINISH_LIST(p, vec, items_out, count_out)                                          \
    do {                                                                                   \
        (items_out) = arena_memdup((p)->arena, (vec).items, (vec).len * sizeof *(vec).items); \
        (count_out) = (vec).len;                                                           \
        vec_free(&(vec));                                                                  \
    } while (0)

#define NEW_NODE(p, T) ((T *)new_node((p), sizeof(T)))

static void *new_node(Parser *p, size_t size) {
    void *n = arena_alloc(p->arena, size);
    memset(n, 0, size);
    return n;
}

/* ---- Token access --------------------------------------------------------- */

static const Token *peek(const Parser *p) { return &p->toks[p->pos]; }

static TokenKind kind_at(const Parser *p, size_t ahead) {
    size_t i = p->pos + ahead;
    return p->toks[i < p->count ? i : p->count - 1].kind;
}

static bool at(const Parser *p, TokenKind k) { return peek(p)->kind == k; }

static const Token *advance(Parser *p) {
    const Token *t = peek(p);
    if (t->kind != TOK_EOF) p->pos++;
    return t;
}

static bool match(Parser *p, TokenKind k) {
    if (!at(p, k)) return false;
    advance(p);
    return true;
}

static TokenKind prev_kind(const Parser *p) { return p->pos ? p->toks[p->pos - 1].kind : TOK_EOF; }

static bool sv_eq(StrView a, StrView b) { return a.len == b.len && memcmp(a.ptr, b.ptr, a.len) == 0; }

static StrView tok_text(const Parser *p, const Token *t) {
    StrView v = {p->src->text + t->offset, t->length};
    return v;
}

/* Span from the token at `start` through the last consumed token. */
static Span span_from(const Parser *p, size_t start) {
    size_t off = p->toks[start].offset;
    size_t end = off;
    if (p->pos > start) {
        const Token *last = &p->toks[p->pos - 1];
        end = last->offset + last->length;
    }
    Span s = {off, end - off};
    return s;
}

static Span tok_span(const Token *t) {
    Span s = {t->offset, t->length};
    return s;
}

/* ---- Diagnostics ---------------------------------------------------------- */

static void error_at(Parser *p, size_t offset, size_t length, const char *fmt, ...) COIL_PRINTF(4, 5);

static void error_at(Parser *p, size_t offset, size_t length, const char *fmt, ...) {
    p->had_error = true;
    if (p->panic) return;
    if (at(p, TOK_EOF)) {
        if (p->eof_reported) return;
        p->eof_reported = true;
    }
    p->panic = true;
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    diag_at(p->diag, DIAG_ERROR, p->src, offset, length, "%s", msg);
}

static void describe(const Parser *p, const Token *t, char *buf, size_t n) {
    if (t->kind == TOK_IDENT) {
        int len = t->length > 40 ? 40 : (int)t->length;
        snprintf(buf, n, "identifier '%.*s'", len, p->src->text + t->offset);
    } else {
        snprintf(buf, n, "%s", token_kind_desc(t->kind));
    }
}

/* "expected <what>, found <current token>" */
static void error_expected(Parser *p, const char *what) {
    char found[96];
    describe(p, peek(p), found, sizeof found);
    error_at(p, peek(p)->offset, peek(p)->length, "expected %s, found %s", what, found);
}

static bool expect(Parser *p, TokenKind k, const char *context) {
    if (match(p, k)) return true;
    char found[96];
    describe(p, peek(p), found, sizeof found);
    if (k == TOK_SEMI && p->pos > 0) {
        /* Point just past the previous token, where the ';' belongs. */
        const Token *prev = &p->toks[p->pos - 1];
        error_at(p, prev->offset + prev->length, 1, "expected %s %s, found %s", token_kind_desc(k),
                 context, found);
    } else {
        error_at(p, peek(p)->offset, peek(p)->length, "expected %s %s, found %s",
                 token_kind_desc(k), context, found);
    }
    return false;
}

static bool enter(Parser *p) {
    if (p->depth >= MAX_DEPTH) {
        error_at(p, peek(p)->offset, peek(p)->length, "nesting too deep");
        return false;
    }
    p->depth++;
    return true;
}

static void leave(Parser *p) { p->depth--; }

/* ---- Recovery ------------------------------------------------------------- */

typedef enum { SYNC_STMT, SYNC_MEMBER, SYNC_TOP } SyncLevel;

static bool is_modifier(TokenKind k) {
    return k == TOK_KW_PUBLIC || k == TOK_KW_PRIVATE || k == TOK_KW_PROTECTED ||
           k == TOK_KW_STATIC || k == TOK_KW_FINAL || k == TOK_KW_ABSTRACT || k == TOK_KW_DEFAULT;
}

static bool starts_construct(TokenKind k, SyncLevel level) {
    switch (level) {
    case SYNC_STMT:
        return k == TOK_KW_IF || k == TOK_KW_WHILE || k == TOK_KW_FOR || k == TOK_KW_RETURN || k == TOK_KW_TRY ||
               k == TOK_KW_THROW || k == TOK_KW_BREAK || k == TOK_KW_CONTINUE || k == TOK_KW_DO ||
               k == TOK_KW_SWITCH;
    case SYNC_MEMBER:
        return k == TOK_AT || is_modifier(k) || k == TOK_KW_VOID || k == TOK_KW_CLASS || k == TOK_KW_INTERFACE ||
               k == TOK_KW_ENUM;
    case SYNC_TOP:
        return k == TOK_AT || is_modifier(k) || k == TOK_KW_CLASS || k == TOK_KW_INTERFACE || k == TOK_KW_IMPORT ||
               k == TOK_KW_ENTRY || k == TOK_KW_MODULE || k == TOK_KW_ENUM;
    }
    return false;
}

static void skip_balanced_braces(Parser *p) {
    size_t depth = 0;
    while (!at(p, TOK_EOF)) {
        TokenKind k = advance(p)->kind;
        if (k == TOK_LBRACE) depth++;
        if (k == TOK_RBRACE && --depth == 0) return;
    }
}

/* After a construct that began at token `start`: if an error occurred, skip
 * to the next plausible boundary. Always leaves the parser past `start`. */
static void sync(Parser *p, size_t start, SyncLevel level) {
    if (p->panic) {
        p->panic = false;
        bool ended = p->pos > start && (prev_kind(p) == TOK_SEMI || prev_kind(p) == TOK_RBRACE);
        while (!ended && !at(p, TOK_EOF)) {
            TokenKind k = peek(p)->kind;
            if (k == TOK_SEMI) {
                advance(p);
                break;
            }
            if (k == TOK_RBRACE) {
                if (level == SYNC_TOP) advance(p); /* stray '}' at top level */
                break;
            }
            if (k == TOK_LBRACE) {
                skip_balanced_braces(p);
                break;
            }
            if (p->pos > start && starts_construct(k, level)) break;
            advance(p);
        }
    }
    if (p->pos == start && !at(p, TOK_EOF) && !(at(p, TOK_RBRACE) && level != SYNC_TOP)) {
        advance(p);
    }
}

/* ---- Names and types ------------------------------------------------------ */

static QualName parse_qualname(Parser *p, const char *what) {
    size_t start = p->pos;
    QualName q = {0};
    NameVec parts = {0};
    if (!at(p, TOK_IDENT)) {
        error_expected(p, what);
    } else {
        vec_push(&parts, tok_text(p, advance(p)));
        while (match(p, TOK_DOT)) {
            if (!at(p, TOK_IDENT)) {
                error_expected(p, "identifier after '.'");
                break;
            }
            vec_push(&parts, tok_text(p, advance(p)));
        }
    }
    FINISH_LIST(p, parts, q.parts, q.count);
    q.span = span_from(p, start);
    return q;
}

/* `[]` pairs after a type: Int[][] */
static unsigned parse_dims(Parser *p) {
    unsigned n = 0;
    while (at(p, TOK_LBRACKET) && kind_at(p, 1) == TOK_RBRACKET) {
        p->pos += 2;
        n++;
    }
    return n;
}

static TypeRef *parse_type_base(Parser *p);

static TypeRef *parse_type(Parser *p) {
    size_t start = p->pos;
    TypeRef *t = parse_type_base(p);
    t->dims = parse_dims(p);
    t->span = span_from(p, start);
    return t;
}

/* A type without trailing []: new Int[n] has a size in them. */
static TypeRef *parse_type_base(Parser *p) {
    size_t start = p->pos;
    TypeRef *t = NEW_NODE(p, TypeRef);
    if (!enter(p)) {
        t->span = span_from(p, start);
        return t;
    }
    t->name = parse_qualname(p, "type name");
    if (t->name.count > 0 && match(p, TOK_LT)) {
        if (match(p, TOK_GT)) {
            t->diamond = true;
            t->span = span_from(p, start);
            leave(p);
            return t;
        }
        TypeVec args = {0};
        do {
            vec_push(&args, parse_type(p));
        } while (match(p, TOK_COMMA));
        expect(p, TOK_GT, "to close type argument list");
        FINISH_LIST(p, args, t->args, t->arg_count);
    }
    t->span = span_from(p, start);
    leave(p);
    return t;
}

/* <T, U extends A & B>: at '<'. */
static void parse_type_params(Parser *p, TypeParam **out, size_t *count) {
    advance(p); /* '<' */
    TypeParamVec list = {0};
    do {
        size_t start = p->pos;
        TypeParam tp = {0};
        if (!at(p, TOK_IDENT)) {
            error_expected(p, "type parameter name");
            break;
        }
        tp.name = tok_text(p, advance(p));
        if (match(p, TOK_KW_EXTENDS)) {
            TypeVec bounds = {0};
            do {
                vec_push(&bounds, parse_type(p));
            } while (match(p, TOK_AMP));
            FINISH_LIST(p, bounds, tp.bounds, tp.bound_count);
        }
        tp.span = span_from(p, start);
        vec_push(&list, tp);
    } while (match(p, TOK_COMMA));
    expect(p, TOK_GT, "to close type parameter list");
    FINISH_LIST(p, list, *out, *count);
}

/* Token-level lookahead: does `Type name` start at token i? Pure; no reports. */
static bool skip_type(const Parser *p, size_t *i, int depth) {
    if (depth > 64 || p->toks[*i].kind != TOK_IDENT) return false;
    (*i)++;
    while (p->toks[*i].kind == TOK_DOT && p->toks[*i + 1].kind == TOK_IDENT) *i += 2;
    if (p->toks[*i].kind == TOK_LT) {
        (*i)++;
        for (;;) {
            if (!skip_type(p, i, depth + 1)) return false;
            if (p->toks[*i].kind != TOK_COMMA) break;
            (*i)++;
        }
        if (p->toks[*i].kind != TOK_GT) return false;
        (*i)++;
    }
    while (p->toks[*i].kind == TOK_LBRACKET && p->toks[*i + 1].kind == TOK_RBRACKET) *i += 2;
    return true;
}

static bool looks_like_var_decl(const Parser *p) {
    if (at(p, TOK_KW_FINAL)) return true;
    size_t i = p->pos;
    return skip_type(p, &i, 0) && p->toks[i].kind == TOK_IDENT;
}

/* `[final] Type name :` starts an enhanced for. */
static bool looks_like_foreach(const Parser *p) {
    size_t i = p->pos + (at(p, TOK_KW_FINAL) ? 1 : 0);
    return skip_type(p, &i, 0) && p->toks[i].kind == TOK_IDENT && p->toks[i + 1].kind == TOK_COLON;
}

/* At '(': does a parenthesized lambda parameter list `(...) ->` start here? */
static bool looks_like_lambda(const Parser *p) {
    size_t depth = 0;
    for (size_t i = p->pos; i < p->count; i++) {
        TokenKind k = p->toks[i].kind;
        if (k == TOK_LPAREN) depth++;
        else if (k == TOK_RPAREN && --depth == 0) return p->toks[i + 1 < p->count ? i + 1 : i].kind == TOK_ARROW;
        else if (k == TOK_EOF || k == TOK_SEMI || k == TOK_LBRACE || k == TOK_RBRACE) return false;
    }
    return false;
}

static bool is_builtin_name(const Parser *p, const Token *t) {
    static const char *const names[] = {"Int", "Float", "Double", "Boolean", "Char", "String"};
    StrView v = tok_text(p, t);
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        if (sv_eq_cstr(v, names[i])) return true;
    }
    return false;
}

/* At '(': is this a cast `(Type) operand`? As in Java, a cast to a class type
 * must be followed by something that cannot continue a binary expression
 * (so `(a) - b` subtracts); a cast to a builtin type may also take '-'. */
static bool looks_like_cast(const Parser *p) {
    size_t i = p->pos + 1;
    if (!skip_type(p, &i, 0) || p->toks[i].kind != TOK_RPAREN) return false;
    switch (p->toks[i + 1].kind) {
    case TOK_IDENT: case TOK_INT: case TOK_FLOAT: case TOK_STRING: case TOK_CHAR: case TOK_KW_TRUE:
    case TOK_KW_FALSE: case TOK_KW_NULL: case TOK_KW_THIS: case TOK_KW_NEW: case TOK_KW_SUPER: case TOK_LPAREN:
    case TOK_BANG:
        return true;
    case TOK_MINUS: case TOK_INC: case TOK_DEC:
        return i == p->pos + 2 && is_builtin_name(p, &p->toks[p->pos + 1]);
    default: return false;
    }
}

/* ---- Expressions ---------------------------------------------------------- */

static Expr *parse_expr(Parser *p);
static Stmt *parse_block(Parser *p, const char *open_context);
static SwitchBody *parse_switch(Parser *p, bool expr);
static ClassDecl *parse_anon_body(Parser *p);
static Expr *parse_array_init(Parser *p);

static Expr *new_expr(Parser *p, ExprKind kind) {
    Expr *e = NEW_NODE(p, Expr);
    e->kind = kind;
    return e;
}

static Expr *error_expr(Parser *p) {
    Expr *e = new_expr(p, EXPR_ERROR);
    e->span = tok_span(peek(p));
    e->span.length = 0;
    return e;
}

/* Arguments after '(' up to and including ')'. */
static void parse_args(Parser *p, ExprList *out) {
    ExprVec args = {0};
    if (!at(p, TOK_RPAREN)) {
        do {
            vec_push(&args, parse_expr(p));
        } while (match(p, TOK_COMMA));
    }
    expect(p, TOK_RPAREN, "to close argument list");
    FINISH_LIST(p, args, out->items, out->count);
}

/* After the parameters, at '->'. */
static Expr *finish_lambda(Parser *p, size_t start, LambdaParamVec *params) {
    Expr *e = new_expr(p, EXPR_LAMBDA);
    FINISH_LIST(p, *params, e->as.lambda.params, e->as.lambda.param_count);
    expect(p, TOK_ARROW, "after lambda parameters");
    if (at(p, TOK_LBRACE)) {
        e->as.lambda.block = parse_block(p, "to begin lambda body");
    } else {
        e->as.lambda.expr = parse_expr(p);
    }
    e->span = span_from(p, start);
    return e;
}

/* (a, b) -> ..., (Int a, Int b) -> ..., () -> ... */
static Expr *parse_paren_lambda(Parser *p) {
    size_t start = p->pos;
    advance(p); /* '(' */
    LambdaParamVec params = {0};
    if (!at(p, TOK_RPAREN)) {
        do {
            size_t ps = p->pos;
            LambdaParam lp = {0};
            match(p, TOK_KW_FINAL);
            if (at(p, TOK_IDENT) && (kind_at(p, 1) == TOK_COMMA || kind_at(p, 1) == TOK_RPAREN)) {
                lp.name = tok_text(p, advance(p));
            } else {
                lp.type = parse_type(p);
                if (at(p, TOK_IDENT)) {
                    lp.name = tok_text(p, advance(p));
                } else {
                    error_expected(p, "lambda parameter name");
                    lp.name = sv_from_cstr("");
                }
            }
            lp.span = span_from(p, ps);
            vec_push(&params, lp);
        } while (match(p, TOK_COMMA));
    }
    expect(p, TOK_RPAREN, "to close lambda parameters");
    return finish_lambda(p, start, &params);
}

static Expr *parse_primary(Parser *p) {
    size_t start = p->pos;
    const Token *t = peek(p);
    Expr *e;
    if (t->kind == TOK_IDENT && kind_at(p, 1) == TOK_ARROW && !p->no_lambda) {
        LambdaParamVec params = {0};
        LambdaParam lp = {0};
        lp.name = tok_text(p, advance(p));
        lp.span = tok_span(t);
        vec_push(&params, lp);
        return finish_lambda(p, start, &params);
    }
    if (t->kind == TOK_LPAREN && !p->no_lambda && looks_like_lambda(p)) return parse_paren_lambda(p);
    switch (t->kind) {
    case TOK_INT:
    case TOK_FLOAT:
    case TOK_STRING:
    case TOK_CHAR:
        advance(p);
        e = new_expr(p, t->kind == TOK_INT     ? EXPR_INT
                        : t->kind == TOK_FLOAT ? EXPR_FLOAT
                        : t->kind == TOK_STRING ? EXPR_STRING
                                                : EXPR_CHAR);
        e->as.literal = tok_text(p, t);
        break;
    case TOK_KW_TRUE:
    case TOK_KW_FALSE:
        advance(p);
        e = new_expr(p, EXPR_BOOL);
        e->as.boolean = t->kind == TOK_KW_TRUE;
        break;
    case TOK_KW_NULL:
        advance(p);
        e = new_expr(p, EXPR_NULL);
        break;
    case TOK_KW_THIS:
        advance(p);
        e = new_expr(p, EXPR_THIS);
        break;
    case TOK_KW_SUPER:
        advance(p);
        e = new_expr(p, EXPR_SUPER);
        if (!at(p, TOK_DOT) && !at(p, TOK_LPAREN) && !at(p, TOK_COLONCOLON)) {
            error_expected(p, "'.', '(' or '::' after 'super'");
        }
        break;
    case TOK_IDENT:
        advance(p);
        e = new_expr(p, EXPR_NAME);
        e->as.name = tok_text(p, t);
        break;
    case TOK_LPAREN:
        advance(p);
        e = parse_expr(p);
        expect(p, TOK_RPAREN, "to close parenthesized expression");
        return e;
    case TOK_KW_NEW: {
        advance(p);
        TypeRef *type = parse_type_base(p);
        if (at(p, TOK_LBRACKET)) {
            /* new Int[n][m][], new Int[]{...} */
            e = new_expr(p, EXPR_NEW_ARRAY);
            e->as.new_array.elem = type;
            ExprVec sizes = {0};
            while (at(p, TOK_LBRACKET) && kind_at(p, 1) != TOK_RBRACKET) {
                advance(p);
                vec_push(&sizes, parse_expr(p));
                expect(p, TOK_RBRACKET, "after array size");
            }
            FINISH_LIST(p, sizes, e->as.new_array.sizes.items, e->as.new_array.sizes.count);
            e->as.new_array.dims = (unsigned)e->as.new_array.sizes.count + parse_dims(p);
            if (!e->as.new_array.sizes.count) {
                if (at(p, TOK_LBRACE)) e->as.new_array.init = parse_array_init(p);
                else error_expected(p, "'{' with the elements, or a size in '[]'");
            }
            break;
        }
        e = new_expr(p, EXPR_NEW);
        e->as.new_obj.type = type;
        if (expect(p, TOK_LPAREN, "after type in 'new' expression")) {
            parse_args(p, &e->as.new_obj.args);
            if (at(p, TOK_LBRACE)) e->as.new_obj.body = parse_anon_body(p);
        }
        break;
    }
    case TOK_KW_SWITCH:
        e = new_expr(p, EXPR_SWITCH);
        e->as.switch_ = parse_switch(p, true);
        break;
    default:
        error_expected(p, "expression");
        return error_expr(p);
    }
    e->span = span_from(p, start);
    return e;
}

static bool is_type_path(const Expr *e) {
    while (e->kind == EXPR_MEMBER) e = e->as.member.object;
    return e->kind == EXPR_NAME;
}

static Expr *parse_postfix(Parser *p) {
    size_t start = p->pos;
    Expr *e = parse_primary(p);
    for (;;) {
        Expr *next;
        if (match(p, TOK_DOT)) {
            if (match(p, TOK_KW_CLASS)) {
                if (!is_type_path(e)) {
                    error_at(p, e->span.offset, e->span.length, "'.class' must follow a class name");
                }
                next = new_expr(p, EXPR_CLASS_LIT);
                next->as.class_lit.type = e;
            } else if (at(p, TOK_KW_SUPER)) {
                /* Name.super(...), Name.super.m(): one of several superclasses. */
                const Token *t = advance(p);
                if (!is_type_path(e)) error_at(p, t->offset, t->length, "'.super' must follow a class name");
                next = new_expr(p, EXPR_SUPER);
                next->as.super_.qual = e;
                if (!at(p, TOK_DOT) && !at(p, TOK_LPAREN)) error_expected(p, "'.' or '(' after 'super'");
            } else if (at(p, TOK_KW_THIS)) {
                /* Outer.this: the object of a class around an inner class. */
                const Token *t = advance(p);
                if (!is_type_path(e)) error_at(p, t->offset, t->length, "'.this' must follow a class name");
                next = new_expr(p, EXPR_THIS);
                next->as.this_.qual = e;
            } else if (match(p, TOK_KW_NEW)) {
                /* o.new Inner(...): an inner object of o. */
                next = new_expr(p, EXPR_NEW);
                next->as.new_obj.type = parse_type_base(p);
                next->as.new_obj.outer = e;
                if (expect(p, TOK_LPAREN, "after type in 'new' expression")) {
                    parse_args(p, &next->as.new_obj.args);
                    if (at(p, TOK_LBRACE)) next->as.new_obj.body = parse_anon_body(p);
                }
            } else if (at(p, TOK_IDENT)) {
                const Token *name = advance(p);
                next = new_expr(p, EXPR_MEMBER);
                next->as.member.object = e;
                next->as.member.name = tok_text(p, name);
                next->as.member.name_span = tok_span(name);
            } else {
                error_expected(p, "member name after '.'");
                return e;
            }
        } else if (match(p, TOK_LPAREN)) {
            next = new_expr(p, EXPR_CALL);
            next->as.call.callee = e;
            parse_args(p, &next->as.call.args);
        } else if (match(p, TOK_COLONCOLON)) {
            next = new_expr(p, EXPR_METHOD_REF);
            next->as.mref.object = e;
            if (at(p, TOK_IDENT) || at(p, TOK_KW_NEW)) {
                const Token *name = advance(p);
                if (name->kind == TOK_IDENT) next->as.mref.name = tok_text(p, name);
                next->as.mref.name_span = tok_span(name);
            } else {
                error_expected(p, "method name or 'new' after '::'");
                return e;
            }
        } else if (match(p, TOK_LBRACKET)) {
            next = new_expr(p, EXPR_INDEX);
            next->as.index.object = e;
            next->as.index.index = parse_expr(p);
            expect(p, TOK_RBRACKET, "to close index expression");
        } else {
            return e;
        }
        next->span = span_from(p, start);
        e = next;
    }
}

static void check_target(Parser *p, const Expr *target, const Token *op) {
    if (target->kind != EXPR_NAME && target->kind != EXPR_MEMBER && target->kind != EXPR_INDEX &&
        target->kind != EXPR_ERROR) {
        error_at(p, op->offset, op->length, "invalid assignment target");
    }
}

/* e is target op= rhs: its value is the binary target op rhs. */
static void set_compound(Parser *p, Expr *e, Expr *target, TokenKind op, Expr *rhs) {
    Expr *v = new_expr(p, EXPR_BINARY);
    v->as.binary.op = op;
    v->as.binary.lhs = target;
    v->as.binary.rhs = rhs;
    v->span = e->span;
    e->as.assign.target = target;
    e->as.assign.value = v;
    e->as.assign.compound = true;
}

/* ++x, --x, x++ or x--, whose operator is `op`. */
static Expr *step_expr(Parser *p, size_t start, Expr *target, const Token *op, bool postfix) {
    check_target(p, target, op);
    Expr *e = new_expr(p, EXPR_ASSIGN);
    e->span = span_from(p, start);
    Expr *one = new_expr(p, EXPR_INT);
    one->as.literal = sv_from_cstr("1");
    one->span = tok_span(op);
    set_compound(p, e, target, op->kind == TOK_INC ? TOK_PLUS : TOK_MINUS, one);
    e->as.assign.step = op->kind;
    e->as.assign.postfix = postfix;
    return e;
}

static Expr *parse_unary(Parser *p) {
    size_t start = p->pos;
    if (!enter(p)) return error_expr(p);
    Expr *e;
    if (at(p, TOK_BANG) || at(p, TOK_MINUS) || at(p, TOK_TILDE)) {
        TokenKind op = advance(p)->kind;
        e = new_expr(p, EXPR_UNARY);
        e->as.unary.op = op;
        e->as.unary.operand = parse_unary(p);
        e->span = span_from(p, start);
    } else if (at(p, TOK_INC) || at(p, TOK_DEC)) {
        const Token *op = advance(p);
        Expr *target = parse_unary(p);
        e = step_expr(p, start, target, op, false);
    } else if (at(p, TOK_LPAREN) && !looks_like_lambda(p) && looks_like_cast(p)) {
        advance(p); /* '(' */
        e = new_expr(p, EXPR_CAST);
        e->as.cast.type = parse_type(p);
        expect(p, TOK_RPAREN, "to close cast");
        e->as.cast.operand = parse_unary(p);
        e->span = span_from(p, start);
    } else {
        e = parse_postfix(p);
        while (at(p, TOK_INC) || at(p, TOK_DEC)) {
            const Token *op = advance(p);
            e = step_expr(p, start, e, op, true);
        }
    }
    leave(p);
    return e;
}

/* Binary precedence, higher binds tighter; 0 for non-operators. */
static int binary_prec(TokenKind k) {
    switch (k) {
    case TOK_OR_OR: return 1;
    case TOK_AND_AND: return 2;
    case TOK_PIPE: return 3;
    case TOK_CARET: return 4;
    case TOK_AMP: return 5;
    case TOK_EQ:
    case TOK_NE: return 6;
    case TOK_LT:
    case TOK_GT:
    case TOK_LE:
    case TOK_GE:
    case TOK_KW_INSTANCEOF: return 7;
    case TOK_SHL:
    case TOK_SHR:
    case TOK_USHR: return 8;
    case TOK_PLUS:
    case TOK_MINUS: return 9;
    case TOK_STAR:
    case TOK_SLASH:
    case TOK_PERCENT: return 10;
    default: return 0;
    }
}

/* Do tokens i and i + 1 touch, as the '>'s of '>>' do? */
static bool touching(const Parser *p, size_t ahead) {
    size_t i = p->pos + ahead;
    if (i + 1 >= p->count) return false;
    return p->toks[i].offset + p->toks[i].length == p->toks[i + 1].offset;
}

/* The operator here, with '>>' and '>>>' made of adjacent '>'s; `*len` is
 * how many tokens it has. '>>=' and '>>>=' are assignments: TOK_EOF. */
static TokenKind peek_operator(const Parser *p, size_t *len) {
    *len = 1;
    TokenKind k = peek(p)->kind;
    if (k != TOK_GT || !touching(p, 0)) return k;
    TokenKind k1 = kind_at(p, 1);
    if (k1 == TOK_GE) return TOK_EOF; /* >>= */
    if (k1 != TOK_GT) return k;
    if (touching(p, 1) && kind_at(p, 2) == TOK_GE) return TOK_EOF; /* >>>= */
    if (touching(p, 1) && kind_at(p, 2) == TOK_GT) {
        *len = 3;
        return TOK_USHR;
    }
    *len = 2;
    return TOK_SHR;
}

static Expr *parse_binary(Parser *p, int min_prec) {
    size_t start = p->pos;
    Expr *lhs = parse_unary(p);
    for (;;) {
        size_t len;
        TokenKind op = peek_operator(p, &len);
        int prec = binary_prec(op);
        if (prec == 0 || prec < min_prec) return lhs;
        p->pos += len;
        if (op == TOK_KW_INSTANCEOF) {
            /* x instanceof Type, or with a pattern variable: x instanceof Type name */
            Expr *e = new_expr(p, EXPR_INSTANCEOF);
            e->as.instanceof_.object = lhs;
            match(p, TOK_KW_FINAL);
            e->as.instanceof_.type = parse_type(p);
            if (at(p, TOK_IDENT)) {
                const Token *name = advance(p);
                e->as.instanceof_.binding = tok_text(p, name);
                e->as.instanceof_.binding_span = tok_span(name);
            }
            e->span = span_from(p, start);
            lhs = e;
            continue;
        }
        Expr *rhs = parse_binary(p, prec + 1); /* left-associative */
        Expr *e = new_expr(p, EXPR_BINARY);
        e->as.binary.op = op;
        e->as.binary.lhs = lhs;
        e->as.binary.rhs = rhs;
        e->span = span_from(p, start);
        lhs = e;
    }
}

/* The operator of op=, or TOK_EOF. */
static TokenKind compound_op(TokenKind k) {
    switch (k) {
    case TOK_PLUS_ASSIGN: return TOK_PLUS;
    case TOK_MINUS_ASSIGN: return TOK_MINUS;
    case TOK_STAR_ASSIGN: return TOK_STAR;
    case TOK_SLASH_ASSIGN: return TOK_SLASH;
    case TOK_PERCENT_ASSIGN: return TOK_PERCENT;
    case TOK_AMP_ASSIGN: return TOK_AMP;
    case TOK_PIPE_ASSIGN: return TOK_PIPE;
    case TOK_CARET_ASSIGN: return TOK_CARET;
    case TOK_SHL_ASSIGN: return TOK_SHL;
    default: return TOK_EOF;
    }
}

/* At '>': the shift of '>>=' or '>>>=', and how many tokens it has. */
static TokenKind shift_assign(const Parser *p, size_t *len) {
    if (!at(p, TOK_GT) || !touching(p, 0)) return TOK_EOF;
    if (kind_at(p, 1) == TOK_GE) {
        *len = 2;
        return TOK_SHR;
    }
    if (kind_at(p, 1) == TOK_GT && touching(p, 1) && kind_at(p, 2) == TOK_GE) {
        *len = 3;
        return TOK_USHR;
    }
    return TOK_EOF;
}

/* cond ? a : b, which groups from the right. */
static Expr *parse_conditional(Parser *p) {
    size_t start = p->pos;
    Expr *e = parse_binary(p, 1);
    if (match(p, TOK_QUESTION)) {
        if (!enter(p)) return error_expr(p);
        Expr *c = new_expr(p, EXPR_COND);
        c->as.cond.cond = e;
        c->as.cond.then = parse_expr(p);
        if (expect(p, TOK_COLON, "between the two values of '?:'")) c->as.cond.else_ = parse_conditional(p);
        else c->as.cond.else_ = error_expr(p);
        c->span = span_from(p, start);
        e = c;
        leave(p);
    }
    return e;
}

static Expr *parse_assign(Parser *p) {
    size_t start = p->pos;
    if (!enter(p)) return error_expr(p);
    Expr *lhs = parse_conditional(p);
    TokenKind compound = compound_op(peek(p)->kind);
    size_t len = 1;
    if (compound == TOK_EOF) compound = shift_assign(p, &len);
    if (at(p, TOK_ASSIGN) || compound != TOK_EOF) {
        const Token *op = peek(p);
        p->pos += len;
        check_target(p, lhs, op);
        Expr *e = new_expr(p, EXPR_ASSIGN);
        e->as.assign.target = lhs;
        e->as.assign.value = parse_assign(p); /* right-associative */
        e->span = span_from(p, start);
        if (compound != TOK_EOF) set_compound(p, e, lhs, compound, e->as.assign.value);
        lhs = e;
    }
    leave(p);
    return lhs;
}

static Expr *parse_expr(Parser *p) { return parse_assign(p); }

/* ---- Statements ----------------------------------------------------------- */

static Stmt *parse_stmt(Parser *p);

static Stmt *new_stmt(Parser *p, StmtKind kind) {
    Stmt *s = NEW_NODE(p, Stmt);
    s->kind = kind;
    return s;
}

static Stmt *parse_block(Parser *p, const char *open_context) {
    size_t start = p->pos;
    Stmt *s = new_stmt(p, STMT_BLOCK);
    if (!expect(p, TOK_LBRACE, open_context)) {
        s->span = span_from(p, start);
        return s;
    }
    StmtVec items = {0};
    while (!at(p, TOK_RBRACE) && !at(p, TOK_EOF)) {
        size_t before = p->pos;
        vec_push(&items, parse_stmt(p));
        sync(p, before, SYNC_STMT);
    }
    expect(p, TOK_RBRACE, "to close block");
    FINISH_LIST(p, items, s->as.block.items, s->as.block.count);
    s->span = span_from(p, start);
    return s;
}

/* `[final] Type name [= init]` without the terminator. */
static Stmt *parse_var_decl(Parser *p) {
    size_t start = p->pos;
    Stmt *s = new_stmt(p, STMT_VAR);
    s->as.var.is_final = match(p, TOK_KW_FINAL);
    s->as.var.type = parse_type(p);
    if (at(p, TOK_IDENT)) {
        const Token *name = advance(p);
        s->as.var.name = tok_text(p, name);
        s->as.var.name_span = tok_span(name);
        if (match(p, TOK_ASSIGN)) s->as.var.init = at(p, TOK_LBRACE) ? parse_array_init(p) : parse_expr(p);
    } else {
        error_expected(p, "variable name");
        s->as.var.name = sv_from_cstr("");
        s->as.var.name_span = tok_span(peek(p));
    }
    s->span = span_from(p, start);
    return s;
}

/* An expression used as a statement, without the terminator. */
static Stmt *parse_expr_stmt(Parser *p) {
    size_t start = p->pos;
    Stmt *s = new_stmt(p, STMT_EXPR);
    Expr *e = parse_expr(p);
    if (e->kind != EXPR_CALL && e->kind != EXPR_ASSIGN && e->kind != EXPR_NEW &&
        e->kind != EXPR_ERROR) {
        error_at(p, e->span.offset, e->span.length, "expression result is unused; not a statement");
    }
    s->as.expr = e;
    s->span = span_from(p, start);
    return s;
}

/* Coil has no `finally` (an ordinary identifier): say so where one starts. */
static bool at_finally(const Parser *p) {
    return at(p, TOK_IDENT) && sv_eq_cstr(tok_text(p, peek(p)), "finally") && kind_at(p, 1) == TOK_LBRACE;
}

/* {a, b, {c}}: at '{'. */
static Expr *parse_array_init(Parser *p) {
    size_t start = p->pos;
    advance(p);
    Expr *e = new_expr(p, EXPR_ARRAY_INIT);
    ExprVec items = {0};
    while (!at(p, TOK_RBRACE) && !at(p, TOK_EOF)) {
        vec_push(&items, at(p, TOK_LBRACE) ? parse_array_init(p) : parse_expr(p));
        if (!match(p, TOK_COMMA)) break;
    }
    expect(p, TOK_RBRACE, "to close the array's elements");
    FINISH_LIST(p, items, e->as.array_init.items, e->as.array_init.count);
    e->span = span_from(p, start);
    return e;
}

static bool is_ident(const Parser *p, size_t ahead, const char *text) {
    const Token *t = &p->toks[p->pos + ahead < p->count ? p->pos + ahead : p->count - 1];
    return t->kind == TOK_IDENT && sv_eq_cstr(tok_text(p, t), text);
}

/* `yield v;` in a switch expression: `yield` followed by something that
 * doesn't use a variable named yield (yield = 1, yield.m(), ...). */
static bool at_yield(const Parser *p) {
    if (!is_ident(p, 0, "yield")) return false;
    switch (kind_at(p, 1)) {
    case TOK_ASSIGN: case TOK_DOT: case TOK_LBRACKET: case TOK_INC: case TOK_DEC: case TOK_COLONCOLON:
    case TOK_SEMI: case TOK_COLON: case TOK_GT:
        return false;
    default: return compound_op(kind_at(p, 1)) == TOK_EOF;
    }
}

/* The cases of a switch, after the selector: at '{'. In a switch
 * expression, `case A -> value;` yields the value. */
static SwitchBody *parse_switch(Parser *p, bool expr) {
    size_t start = p->pos;
    advance(p); /* 'switch' */
    SwitchBody *sw = NEW_NODE(p, SwitchBody);
    expect(p, TOK_LPAREN, "after 'switch'");
    sw->selector = parse_expr(p);
    expect(p, TOK_RPAREN, "after the 'switch' value");
    expect(p, TOK_LBRACE, "to begin the 'switch' body");
    CaseVec cases = {0};
    bool decided = false;
    while ((at(p, TOK_KW_CASE) || at(p, TOK_KW_DEFAULT)) && !p->panic) {
        size_t cstart = p->pos;
        SwitchCase c = {0};
        ExprVec labels = {0};
        if (match(p, TOK_KW_DEFAULT)) {
            c.is_default = true;
        } else {
            advance(p); /* 'case' */
            bool saved = p->no_lambda;
            p->no_lambda = true;
            do {
                if (match(p, TOK_KW_DEFAULT)) {
                    c.is_default = true; /* case null, default */
                } else {
                    vec_push(&labels, parse_conditional(p));
                }
            } while (match(p, TOK_COMMA));
            p->no_lambda = saved;
        }
        FINISH_LIST(p, labels, c.labels, c.label_count);
        bool arrow = at(p, TOK_ARROW);
        if (!arrow && !at(p, TOK_COLON)) {
            error_expected(p, "':' or '->' after the case");
            vec_free(&cases);
            break;
        }
        if (decided && arrow != sw->arrow) {
            error_at(p, peek(p)->offset, peek(p)->length, "a switch cannot mix 'case ... ->' and 'case ...:'");
        }
        decided = true;
        sw->arrow = arrow;
        advance(p);
        if (arrow) {
            size_t bstart = p->pos;
            if (at(p, TOK_LBRACE)) {
                c.body = parse_block(p, "to begin the case");
            } else if (at(p, TOK_KW_THROW)) {
                c.body = parse_stmt(p);
            } else if (expr) {
                c.body = new_stmt(p, STMT_YIELD);
                c.body->as.yielded = parse_expr(p);
                expect(p, TOK_SEMI, "after the case's value");
                c.body->span = span_from(p, bstart);
            } else {
                c.body = parse_expr_stmt(p);
                expect(p, TOK_SEMI, "after the case's statement");
                c.body->span = span_from(p, bstart);
            }
        } else {
            /* The statements up to the next case. */
            size_t bstart = p->pos;
            Stmt *b = new_stmt(p, STMT_BLOCK);
            StmtVec items = {0};
            while (!at(p, TOK_KW_CASE) && !at(p, TOK_KW_DEFAULT) && !at(p, TOK_RBRACE) && !at(p, TOK_EOF)) {
                size_t before = p->pos;
                vec_push(&items, parse_stmt(p));
                sync(p, before, SYNC_STMT);
            }
            FINISH_LIST(p, items, b->as.block.items, b->as.block.count);
            b->span = span_from(p, bstart);
            c.body = b;
        }
        c.span = span_from(p, cstart);
        vec_push(&cases, c);
    }
    if (!at(p, TOK_RBRACE)) error_expected(p, "'case', 'default' or '}' in the switch");
    for (size_t depth = 0; !at(p, TOK_EOF) && (depth || !at(p, TOK_RBRACE));) {
        TokenKind k = advance(p)->kind;
        if (k == TOK_LBRACE) depth++;
        if (k == TOK_RBRACE) depth--;
    }
    expect(p, TOK_RBRACE, "to close the 'switch' body");
    FINISH_LIST(p, cases, sw->cases, sw->case_count);
    sw->span = span_from(p, start);
    return sw;
}

/* try { } catch (A | B e) { } ...: at 'try'. With resources:
 * try (R r = ...; S s = ...; t) { } */
static Stmt *parse_try(Parser *p) {
    advance(p);
    Stmt *s = new_stmt(p, STMT_TRY);
    if (match(p, TOK_LPAREN)) {
        StmtVec res = {0};
        while (!at(p, TOK_RPAREN) && !at(p, TOK_EOF)) {
            size_t rstart = p->pos;
            Stmt *r;
            if (looks_like_var_decl(p)) {
                r = parse_var_decl(p);
                if (!r->as.var.init && !p->panic) {
                    error_at(p, r->span.offset, r->span.length, "a resource needs a value: R r = ...");
                }
            } else {
                r = new_stmt(p, STMT_EXPR);
                r->as.expr = parse_expr(p);
                r->span = span_from(p, rstart);
            }
            vec_push(&res, r);
            if (!match(p, TOK_SEMI)) break;
        }
        expect(p, TOK_RPAREN, "to close the resources");
        FINISH_LIST(p, res, s->as.try_.resources, s->as.try_.resource_count);
    }
    s->as.try_.body = parse_block(p, "after 'try'");
    CatchVec list = {0};
    while (at(p, TOK_KW_CATCH)) {
        size_t start = p->pos;
        CatchClause c = {0};
        advance(p);
        expect(p, TOK_LPAREN, "after 'catch'");
        c.is_final = match(p, TOK_KW_FINAL);
        TypeVec types = {0};
        do {
            vec_push(&types, parse_type(p));
        } while (match(p, TOK_PIPE));
        FINISH_LIST(p, types, c.types, c.type_count);
        if (at(p, TOK_IDENT)) {
            const Token *name = advance(p);
            c.name = tok_text(p, name);
            c.name_span = tok_span(name);
        } else {
            error_expected(p, "exception variable name");
            c.name = sv_from_cstr("");
            c.name_span = tok_span(peek(p));
        }
        expect(p, TOK_RPAREN, "after 'catch' parameter");
        c.body = parse_block(p, "to begin 'catch' body");
        c.span = span_from(p, start);
        vec_push(&list, c);
    }
    if (at_finally(p)) {
        const Token *t = advance(p);
        error_at(p, t->offset, t->length, "Coil has no 'finally'; put the code after the try statement");
    } else if (!list.len && !s->as.try_.resource_count) {
        error_expected(p, "'catch' after 'try' block");
    }
    FINISH_LIST(p, list, s->as.try_.catches, s->as.try_.catch_count);
    return s;
}

static Stmt *parse_stmt(Parser *p) {
    size_t start = p->pos;
    if (!enter(p)) {
        Stmt *s = new_stmt(p, STMT_BLOCK);
        s->span = span_from(p, start);
        return s;
    }
    Stmt *s;
    switch (peek(p)->kind) {
    case TOK_LBRACE:
        s = parse_block(p, "to open block");
        break;
    case TOK_KW_IF:
        advance(p);
        s = new_stmt(p, STMT_IF);
        expect(p, TOK_LPAREN, "after 'if'");
        s->as.if_.cond = parse_expr(p);
        expect(p, TOK_RPAREN, "after 'if' condition");
        s->as.if_.then_branch = parse_stmt(p);
        if (match(p, TOK_KW_ELSE)) s->as.if_.else_branch = parse_stmt(p);
        break;
    case TOK_KW_WHILE:
        advance(p);
        s = new_stmt(p, STMT_WHILE);
        expect(p, TOK_LPAREN, "after 'while'");
        s->as.while_.cond = parse_expr(p);
        expect(p, TOK_RPAREN, "after 'while' condition");
        s->as.while_.body = parse_stmt(p);
        break;
    case TOK_KW_FOR:
        advance(p);
        expect(p, TOK_LPAREN, "after 'for'");
        if (looks_like_foreach(p)) {
            s = new_stmt(p, STMT_FOREACH);
            s->as.foreach.var = parse_var_decl(p);
            expect(p, TOK_COLON, "after enhanced 'for' variable");
            s->as.foreach.iterable = parse_expr(p);
            expect(p, TOK_RPAREN, "after enhanced 'for' clause");
            s->as.foreach.body = parse_stmt(p);
            break;
        }
        s = new_stmt(p, STMT_FOR);
        if (!at(p, TOK_SEMI)) {
            s->as.for_.init = looks_like_var_decl(p) ? parse_var_decl(p) : parse_expr_stmt(p);
        }
        expect(p, TOK_SEMI, "after 'for' initializer");
        if (!at(p, TOK_SEMI)) s->as.for_.cond = parse_expr(p);
        expect(p, TOK_SEMI, "after 'for' condition");
        if (!at(p, TOK_RPAREN)) s->as.for_.update = parse_expr(p);
        expect(p, TOK_RPAREN, "after 'for' clauses");
        s->as.for_.body = parse_stmt(p);
        break;
    case TOK_KW_RETURN:
        advance(p);
        s = new_stmt(p, STMT_RETURN);
        if (!at(p, TOK_SEMI)) s->as.ret = parse_expr(p);
        expect(p, TOK_SEMI, "after return statement");
        break;
    case TOK_KW_BREAK:
    case TOK_KW_CONTINUE: {
        bool brk = advance(p)->kind == TOK_KW_BREAK;
        s = new_stmt(p, brk ? STMT_BREAK : STMT_CONTINUE);
        if (at(p, TOK_IDENT)) {
            const Token *t = advance(p);
            s->as.jump.label = tok_text(p, t);
            s->as.jump.label_span = tok_span(t);
        }
        expect(p, TOK_SEMI, brk ? "after 'break'" : "after 'continue'");
        break;
    }
    case TOK_KW_DO:
        advance(p);
        s = new_stmt(p, STMT_DO);
        s->as.do_.body = parse_stmt(p);
        expect(p, TOK_KW_WHILE, "after the body of 'do'");
        expect(p, TOK_LPAREN, "after 'while'");
        s->as.do_.cond = parse_expr(p);
        expect(p, TOK_RPAREN, "after 'while' condition");
        expect(p, TOK_SEMI, "after 'do ... while (...)'");
        break;
    case TOK_KW_SWITCH:
        s = new_stmt(p, STMT_SWITCH);
        s->as.switch_ = parse_switch(p, false);
        break;
    case TOK_KW_THROW:
        advance(p);
        s = new_stmt(p, STMT_THROW);
        if (at(p, TOK_SEMI)) {
            error_at(p, peek(p)->offset, peek(p)->length, "'throw' needs a value; rethrow a caught one by name");
        }
        s->as.thrown = parse_expr(p);
        expect(p, TOK_SEMI, "after throw statement");
        break;
    case TOK_KW_TRY: s = parse_try(p); break;
    case TOK_KW_CATCH:
        error_at(p, peek(p)->offset, peek(p)->length, "'catch' without a matching 'try'");
        advance(p);
        s = new_stmt(p, STMT_BLOCK);
        break;
    case TOK_KW_ELSE:
        error_at(p, peek(p)->offset, peek(p)->length, "'else' without a matching 'if'");
        advance(p);
        s = new_stmt(p, STMT_BLOCK);
        break;
    default:
        if (at(p, TOK_IDENT) && kind_at(p, 1) == TOK_COLON) {
            const Token *t = advance(p);
            advance(p); /* ':' */
            s = new_stmt(p, STMT_LABELED);
            s->as.labeled.name = tok_text(p, t);
            s->as.labeled.body = parse_stmt(p);
        } else if (at_yield(p)) {
            advance(p);
            s = new_stmt(p, STMT_YIELD);
            s->as.yielded = parse_expr(p);
            expect(p, TOK_SEMI, "after the value of 'yield'");
        } else if (looks_like_var_decl(p)) {
            s = parse_var_decl(p);
            expect(p, TOK_SEMI, "after variable declaration");
        } else {
            s = parse_expr_stmt(p);
            expect(p, TOK_SEMI, "after expression");
        }
        break;
    }
    s->span = span_from(p, start);
    leave(p);
    return s;
}

/* ---- Declarations --------------------------------------------------------- */

static Annotation parse_annotation(Parser *p);

/* An annotation argument's value: an expression, an annotation, or a list
 * of those in braces. */
static void parse_annotation_value(Parser *p, AnnotationArg *arg, bool in_list) {
    if (at(p, TOK_AT)) {
        arg->value = new_expr(p, EXPR_ERROR);
        arg->nested = NEW_NODE(p, Annotation);
        *arg->nested = parse_annotation(p);
        if (!arg->nested->name.count) arg->nested = NULL;
    } else if (at(p, TOK_LBRACE) && !in_list) {
        arg->value = new_expr(p, EXPR_ERROR);
        arg->is_list = true;
        advance(p);
        AnnotationArgVec items = {0};
        while (!at(p, TOK_RBRACE) && !at(p, TOK_EOF)) {
            size_t start = p->pos;
            AnnotationArg item = {0};
            parse_annotation_value(p, &item, true);
            item.span = span_from(p, start);
            vec_push(&items, item);
            if (!match(p, TOK_COMMA)) break;
        }
        expect(p, TOK_RBRACE, "to close the list");
        FINISH_LIST(p, items, arg->list, arg->list_count);
    } else {
        arg->value = parse_expr(p);
    }
}

static Annotation parse_annotation(Parser *p) {
    size_t start = p->pos;
    Annotation a = {0};
    advance(p); /* '@' */
    a.name = parse_qualname(p, "annotation name");
    if (match(p, TOK_LPAREN)) {
        AnnotationArgVec args = {0};
        if (at(p, TOK_IDENT) && kind_at(p, 1) == TOK_ASSIGN) {
            do {
                size_t arg_start = p->pos;
                AnnotationArg arg = {0};
                if (!at(p, TOK_IDENT)) {
                    error_expected(p, "annotation parameter name");
                    break;
                }
                arg.name = tok_text(p, advance(p));
                expect(p, TOK_ASSIGN, "after annotation parameter name");
                parse_annotation_value(p, &arg, false);
                arg.span = span_from(p, arg_start);
                vec_push(&args, arg);
            } while (match(p, TOK_COMMA));
        } else if (!at(p, TOK_RPAREN)) {
            size_t arg_start = p->pos;
            AnnotationArg arg = {0};
            parse_annotation_value(p, &arg, false);
            arg.span = span_from(p, arg_start);
            vec_push(&args, arg);
        }
        expect(p, TOK_RPAREN, "to close annotation arguments");
        FINISH_LIST(p, args, a.args, a.arg_count);
    }
    a.span = span_from(p, start);
    return a;
}

static unsigned modifier_bit(TokenKind k) {
    switch (k) {
    case TOK_KW_PUBLIC: return MOD_PUBLIC;
    case TOK_KW_PRIVATE: return MOD_PRIVATE;
    case TOK_KW_PROTECTED: return MOD_PROTECTED;
    case TOK_KW_STATIC: return MOD_STATIC;
    case TOK_KW_FINAL: return MOD_FINAL;
    case TOK_KW_ABSTRACT: return MOD_ABSTRACT;
    case TOK_KW_DEFAULT: return MOD_DEFAULT;
    case TOK_KW_SYNCHRONIZED: return MOD_SYNCHRONIZED;
    default: return 0;
    }
}

#define MOD_ACCESS (MOD_PUBLIC | MOD_PRIVATE | MOD_PROTECTED)

/* Annotations and modifiers, in any order. */
static void parse_prefix(Parser *p, Annotation **annots, size_t *annot_count, unsigned *mods) {
    AnnotationVec list = {0};
    *mods = 0;
    for (;;) {
        if (at(p, TOK_AT)) {
            Annotation a = parse_annotation(p);
            if (a.name.count) vec_push(&list, a); /* without a name: reported */
            continue;
        }
        unsigned bit = modifier_bit(peek(p)->kind);
        if (!bit) break;
        const Token *t = advance(p);
        if (*mods & bit) {
            error_at(p, t->offset, t->length, "duplicate modifier '%.*s'", (int)t->length,
                     p->src->text + t->offset);
        } else if ((bit & MOD_ACCESS) && (*mods & MOD_ACCESS)) {
            error_at(p, t->offset, t->length, "conflicting access modifier '%.*s'",
                     (int)t->length, p->src->text + t->offset);
        }
        *mods |= bit;
    }
    FINISH_LIST(p, list, *annots, *annot_count);
}

static Param parse_param(Parser *p) {
    size_t start = p->pos;
    Param prm = {0};
    AnnotationVec annots = {0};
    while (at(p, TOK_AT)) {
        Annotation a = parse_annotation(p);
        if (a.name.count) vec_push(&annots, a);
    }
    FINISH_LIST(p, annots, prm.annotations, prm.annotation_count);
    prm.is_final = match(p, TOK_KW_FINAL);
    prm.type = parse_type(p);
    prm.is_varargs = match(p, TOK_ELLIPSIS);
    if (at(p, TOK_IDENT)) {
        prm.name = tok_text(p, advance(p));
    } else {
        error_expected(p, "parameter name");
        prm.name = sv_from_cstr("");
    }
    prm.span = span_from(p, start);
    return prm;
}

static void parse_type_list(Parser *p, TypeRef ***out, size_t *count) {
    TypeVec list = {0};
    do {
        vec_push(&list, parse_type(p));
    } while (match(p, TOK_COMMA));
    FINISH_LIST(p, list, *out, *count);
}

/* Does a class, interface, enum or record declaration start here? */
static bool at_type_decl(const Parser *p) {
    if (at(p, TOK_KW_CLASS) || at(p, TOK_KW_INTERFACE) || at(p, TOK_KW_ENUM)) return true;
    return is_ident(p, 0, "record") && kind_at(p, 1) == TOK_IDENT && (kind_at(p, 2) == TOK_LPAREN || kind_at(p, 2) == TOK_LT);
}

static void parse_class(Parser *p, ClassDecl *c, size_t start);

/* Returns false if no member could be built. */
static bool parse_member(Parser *p, Member *m, StrView class_name) {
    size_t start = p->pos;
    memset(m, 0, sizeof *m);
    parse_prefix(p, &m->annotations, &m->annotation_count, &m->modifiers);

    if (at_type_decl(p)) {
        m->kind = MEMBER_CLASS;
        ClassDecl *c = NEW_NODE(p, ClassDecl);
        c->annotations = m->annotations;
        c->annotation_count = m->annotation_count;
        c->modifiers = m->modifiers;
        parse_class(p, c, start);
        m->nested = c;
        m->name = c->name;
        m->name_span = c->name_span;
        m->span = span_from(p, start);
        return true;
    }
    if (at(p, TOK_LT)) parse_type_params(p, &m->tparams, &m->tparam_count);
    if (at(p, TOK_IDENT) && kind_at(p, 1) == TOK_LBRACE && sv_eq(tok_text(p, peek(p)), class_name)) {
        /* A record's compact constructor: Point { ... } */
        const Token *name = advance(p);
        m->kind = MEMBER_CONSTRUCTOR;
        m->compact = true;
        m->name = tok_text(p, name);
        m->name_span = tok_span(name);
        m->body = parse_block(p, "to begin the constructor's body");
        m->span = span_from(p, start);
        return true;
    }
    bool is_ctor = false;
    if (at(p, TOK_IDENT) && kind_at(p, 1) == TOK_LPAREN) {
        const Token *t = peek(p);
        StrView n = tok_text(p, t);
        if (n.len != class_name.len || memcmp(n.ptr, class_name.ptr, n.len) != 0) {
            error_at(p, t->offset, t->length, "invalid method declaration; return type required");
            return false;
        }
        is_ctor = true;
    } else if (!match(p, TOK_KW_VOID)) {
        if (!at(p, TOK_IDENT)) {
            error_expected(p, "member declaration");
            return false;
        }
        m->type = parse_type(p);
    }
    if (!at(p, TOK_IDENT)) {
        error_expected(p, "member name");
        return false;
    }
    const Token *name = advance(p);
    m->name = tok_text(p, name);
    m->name_span = tok_span(name);

    if (match(p, TOK_LPAREN)) {
        m->kind = is_ctor ? MEMBER_CONSTRUCTOR : MEMBER_METHOD;
        ParamVec params = {0};
        if (!at(p, TOK_RPAREN)) {
            do {
                vec_push(&params, parse_param(p));
            } while (match(p, TOK_COMMA));
        }
        expect(p, TOK_RPAREN, "to close parameter list");
        FINISH_LIST(p, params, m->params, m->param_count);
        for (size_t i = 0; i + 1 < m->param_count; i++) {
            if (m->params[i].is_varargs) {
                error_at(p, m->params[i].span.offset, m->params[i].span.length,
                         "only the last parameter can be varargs ('...')");
            }
        }
        if (match(p, TOK_KW_THROWS)) parse_type_list(p, &m->throws, &m->throws_count);
        if (!is_ctor && match(p, TOK_SEMI)) {
            m->body = NULL; /* abstract: sema checks where that is allowed */
        } else if (!is_ctor && peek(p)->kind != TOK_LBRACE) {
            /* Where the ';' of an abstract method belongs, after the header. */
            char found[96];
            describe(p, peek(p), found, sizeof found);
            const Token *prev = &p->toks[p->pos - 1];
            error_at(p, prev->offset + prev->length, 1, "expected '{' or ';' after the method header, found %s",
                     found);
            m->body = NULL;
        } else {
            m->body = parse_block(p, "to begin method body");
        }
    } else {
        if (m->tparam_count) {
            error_at(p, name->offset, name->length, "a field cannot have type parameters");
        }
        m->kind = MEMBER_FIELD;
        if (!m->type) {
            error_at(p, name->offset, name->length, "field '%.*s' cannot have type 'void'",
                     (int)name->length, p->src->text + name->offset);
            m->type = NEW_NODE(p, TypeRef); /* an unknown type, for sema */
            m->type->span = tok_span(name);
        }
        if (match(p, TOK_ASSIGN)) m->init = at(p, TOK_LBRACE) ? parse_array_init(p) : parse_expr(p);
        expect(p, TOK_SEMI, "after field declaration");
    }
    m->span = span_from(p, start);
    return true;
}

/* The members of a class body, after '{', up to and including '}'. */
static void parse_members(Parser *p, ClassDecl *c, const char *close) {
    MemberVec members = {0};
    while (!at(p, TOK_RBRACE) && !at(p, TOK_EOF)) {
        size_t before = p->pos;
        Member m;
        if (parse_member(p, &m, c->name)) vec_push(&members, m);
        sync(p, before, SYNC_MEMBER);
    }
    expect(p, TOK_RBRACE, close);
    FINISH_LIST(p, members, c->members, c->member_count);
}

/* new X(...) { ... }: at '{'. */
static ClassDecl *parse_anon_body(Parser *p) {
    size_t start = p->pos;
    ClassDecl *c = NEW_NODE(p, ClassDecl);
    c->anonymous = true;
    c->name_span = tok_span(peek(p));
    advance(p);
    parse_members(p, c, "to close the anonymous class");
    c->span = span_from(p, start);
    return c;
}

/* An enum's constants, after '{': RED, GREEN(1), BLUE; */
static void parse_enum_constants(Parser *p, ClassDecl *c) {
    ConstantVec list = {0};
    while (at(p, TOK_IDENT) || at(p, TOK_AT)) {
        size_t start = p->pos;
        EnumConstant k = {0};
        while (at(p, TOK_AT)) parse_annotation(p); /* @JsonProperty("red") RED: not used */
        if (!at(p, TOK_IDENT)) {
            error_expected(p, "enum constant");
            break;
        }
        k.name = tok_text(p, advance(p));
        if (match(p, TOK_LPAREN)) {
            k.has_args = true;
            parse_args(p, &k.args);
        }
        if (at(p, TOK_LBRACE)) {
            error_at(p, peek(p)->offset, peek(p)->length,
                     "an enum constant cannot have a body of its own; give the enum a field or method instead");
            skip_balanced_braces(p);
        }
        k.span = span_from(p, start);
        vec_push(&list, k);
        if (!match(p, TOK_COMMA)) break;
    }
    FINISH_LIST(p, list, c->constants, c->constant_count);
    if (!match(p, TOK_SEMI) && !at(p, TOK_RBRACE)) error_expected(p, "',', ';' or '}' after the enum's constants");
}

/* After the annotations/modifiers prefix, at 'class', 'interface', 'enum'
 * or 'record'. */
static void parse_class(Parser *p, ClassDecl *c, size_t start) {
    TokenKind kw = advance(p)->kind;
    bool iface = kw == TOK_KW_INTERFACE;
    c->kind = iface ? CLASS_INTERFACE : kw == TOK_KW_ENUM ? CLASS_ENUM : kw == TOK_IDENT ? CLASS_RECORD : CLASS_PLAIN;
    const char *what = iface ? "interface" : c->kind == CLASS_ENUM ? "enum" : c->kind == CLASS_RECORD ? "record" : "class";
    if (at(p, TOK_IDENT)) {
        const Token *name = advance(p);
        c->name = tok_text(p, name);
        c->name_span = tok_span(name);
    } else {
        char want[32];
        snprintf(want, sizeof want, "%s name", what);
        error_expected(p, want);
        c->name = sv_from_cstr(""); /* sema goes on: no NULL names */
        c->name_span = tok_span(peek(p));
    }
    if (at(p, TOK_LT)) parse_type_params(p, &c->tparams, &c->tparam_count);
    if (c->kind == CLASS_RECORD) {
        ParamVec comps = {0};
        if (expect(p, TOK_LPAREN, "after the record's name")) {
            if (!at(p, TOK_RPAREN)) {
                do {
                    vec_push(&comps, parse_param(p));
                } while (match(p, TOK_COMMA));
            }
            expect(p, TOK_RPAREN, "to close the record's components");
        }
        FINISH_LIST(p, comps, c->components, c->component_count);
    }
    if (at(p, TOK_KW_EXTENDS) && (c->kind == CLASS_ENUM || c->kind == CLASS_RECORD)) {
        const Token *t = advance(p);
        error_at(p, t->offset, t->length, "%s %s cannot extend a class; it can implement interfaces",
                 c->kind == CLASS_ENUM ? "an" : "a", what);
    }
    if (match(p, TOK_KW_EXTENDS)) {
        if (iface) {
            parse_type_list(p, &c->implements, &c->implement_count); /* interface I extends A, B */
        } else {
            parse_type_list(p, &c->extends, &c->extend_count); /* several: sema allows exception classes */
        }
    }
    if (at(p, TOK_KW_IMPLEMENTS)) {
        const Token *t = advance(p);
        if (iface) {
            error_at(p, t->offset, t->length, "an interface cannot implement; use 'extends' for its superinterfaces");
        } else {
            parse_type_list(p, &c->implements, &c->implement_count);
        }
    }
    char ctx[40];
    snprintf(ctx, sizeof ctx, "to begin %s body", what);
    if (!expect(p, TOK_LBRACE, ctx)) {
        c->span = span_from(p, start);
        return;
    }
    if (c->kind == CLASS_ENUM) parse_enum_constants(p, c);
    snprintf(ctx, sizeof ctx, "to close %s body", what);
    parse_members(p, c, ctx);
    c->span = span_from(p, start);
}

static Import parse_import(Parser *p) {
    size_t start = p->pos;
    Import imp = {0};
    advance(p); /* 'import' */
    imp.name = parse_qualname(p, "name to import");
    expect(p, TOK_SEMI, "after import");
    imp.span = span_from(p, start);
    return imp;
}

bool parse_unit(const SourceFile *src, const TokenList *tokens, Arena *arena, Diag *diag,
                CompilationUnit **out) {
    Parser p = {0};
    p.src = src;
    p.toks = tokens->items;
    p.count = tokens->len;
    p.arena = arena;
    p.diag = diag;

    CompilationUnit *unit = NEW_NODE(&p, CompilationUnit);
    unit->src = src;
    *out = unit;

    if (at(&p, TOK_KW_ENTRY) || at(&p, TOK_KW_MODULE)) {
        size_t start = p.pos;
        bool entry = advance(&p)->kind == TOK_KW_ENTRY;
        unit->header_kind = entry ? HEADER_ENTRY : HEADER_MODULE;
        unit->header = parse_qualname(&p, entry ? "entry class name" : "module name");
        expect(&p, TOK_SEMI, entry ? "after entry declaration" : "after module declaration");
        unit->header_span = span_from(&p, start);
        sync(&p, start, SYNC_TOP);
    }

    ImportVec imports = {0};
    while (at(&p, TOK_KW_IMPORT)) {
        size_t before = p.pos;
        vec_push(&imports, parse_import(&p));
        sync(&p, before, SYNC_TOP);
    }
    FINISH_LIST(&p, imports, unit->imports, unit->import_count);

    ClassVec classes = {0};
    while (!at(&p, TOK_EOF)) {
        size_t before = p.pos;
        const Token *t = peek(&p);
        if (t->kind == TOK_KW_IMPORT) {
            error_at(&p, t->offset, t->length, "imports must come before class declarations");
            parse_import(&p);
        } else if (t->kind == TOK_KW_ENTRY || t->kind == TOK_KW_MODULE) {
            error_at(&p, t->offset, t->length, "'%s' declaration must come first in the file",
                     t->kind == TOK_KW_ENTRY ? "entry" : "module");
        } else {
            ClassDecl c = {0};
            parse_prefix(&p, &c.annotations, &c.annotation_count, &c.modifiers);
            if (at_type_decl(&p)) {
                parse_class(&p, &c, before);
                vec_push(&classes, c);
            } else {
                error_expected(&p, "class, interface, enum or record declaration");
            }
        }
        sync(&p, before, SYNC_TOP);
    }
    FINISH_LIST(&p, classes, unit->classes, unit->class_count);

    return !p.had_error;
}

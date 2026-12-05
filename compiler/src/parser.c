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
           k == TOK_KW_STATIC || k == TOK_KW_FINAL;
}

static bool starts_construct(TokenKind k, SyncLevel level) {
    switch (level) {
    case SYNC_STMT:
        return k == TOK_KW_IF || k == TOK_KW_WHILE || k == TOK_KW_FOR || k == TOK_KW_RETURN;
    case SYNC_MEMBER:
        return k == TOK_AT || is_modifier(k) || k == TOK_KW_VOID || k == TOK_KW_CLASS;
    case SYNC_TOP:
        return k == TOK_AT || is_modifier(k) || k == TOK_KW_CLASS || k == TOK_KW_IMPORT ||
               k == TOK_KW_ENTRY || k == TOK_KW_MODULE;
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

static TypeRef *parse_type(Parser *p) {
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

/* ---- Expressions ---------------------------------------------------------- */

static Expr *parse_expr(Parser *p);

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

static Expr *parse_primary(Parser *p) {
    size_t start = p->pos;
    const Token *t = peek(p);
    Expr *e;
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
    case TOK_KW_NEW:
        advance(p);
        e = new_expr(p, EXPR_NEW);
        e->as.new_obj.type = parse_type(p);
        if (expect(p, TOK_LPAREN, "after type in 'new' expression")) {
            parse_args(p, &e->as.new_obj.args);
        }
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

static Expr *parse_unary(Parser *p) {
    size_t start = p->pos;
    if (!enter(p)) return error_expr(p);
    Expr *e;
    if (at(p, TOK_BANG) || at(p, TOK_MINUS)) {
        TokenKind op = advance(p)->kind;
        e = new_expr(p, EXPR_UNARY);
        e->as.unary.op = op;
        e->as.unary.operand = parse_unary(p);
        e->span = span_from(p, start);
    } else {
        e = parse_postfix(p);
    }
    leave(p);
    return e;
}

/* Binary precedence, higher binds tighter; 0 for non-operators. */
static int binary_prec(TokenKind k) {
    switch (k) {
    case TOK_OR_OR: return 1;
    case TOK_AND_AND: return 2;
    case TOK_EQ:
    case TOK_NE: return 3;
    case TOK_LT:
    case TOK_GT:
    case TOK_LE:
    case TOK_GE: return 4;
    case TOK_PLUS:
    case TOK_MINUS: return 5;
    case TOK_STAR:
    case TOK_SLASH:
    case TOK_PERCENT: return 6;
    default: return 0;
    }
}

static Expr *parse_binary(Parser *p, int min_prec) {
    size_t start = p->pos;
    Expr *lhs = parse_unary(p);
    for (;;) {
        int prec = binary_prec(peek(p)->kind);
        if (prec == 0 || prec < min_prec) return lhs;
        TokenKind op = advance(p)->kind;
        Expr *rhs = parse_binary(p, prec + 1); /* left-associative */
        Expr *e = new_expr(p, EXPR_BINARY);
        e->as.binary.op = op;
        e->as.binary.lhs = lhs;
        e->as.binary.rhs = rhs;
        e->span = span_from(p, start);
        lhs = e;
    }
}

static Expr *parse_assign(Parser *p) {
    size_t start = p->pos;
    if (!enter(p)) return error_expr(p);
    Expr *lhs = parse_binary(p, 1);
    if (at(p, TOK_ASSIGN)) {
        const Token *op = advance(p);
        if (lhs->kind != EXPR_NAME && lhs->kind != EXPR_MEMBER && lhs->kind != EXPR_INDEX &&
            lhs->kind != EXPR_ERROR) {
            error_at(p, op->offset, op->length, "invalid assignment target");
        }
        Expr *e = new_expr(p, EXPR_ASSIGN);
        e->as.assign.target = lhs;
        e->as.assign.value = parse_assign(p); /* right-associative */
        e->span = span_from(p, start);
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
        if (match(p, TOK_ASSIGN)) s->as.var.init = parse_expr(p);
    } else {
        error_expected(p, "variable name");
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
    case TOK_KW_ELSE:
        error_at(p, peek(p)->offset, peek(p)->length, "'else' without a matching 'if'");
        advance(p);
        s = new_stmt(p, STMT_BLOCK);
        break;
    default:
        if (looks_like_var_decl(p)) {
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
                arg.value = parse_expr(p);
                arg.span = span_from(p, arg_start);
                vec_push(&args, arg);
            } while (match(p, TOK_COMMA));
        } else if (!at(p, TOK_RPAREN)) {
            size_t arg_start = p->pos;
            AnnotationArg arg = {0};
            arg.value = parse_expr(p);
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
            vec_push(&list, parse_annotation(p));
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
    while (at(p, TOK_AT)) vec_push(&annots, parse_annotation(p));
    FINISH_LIST(p, annots, prm.annotations, prm.annotation_count);
    prm.is_final = match(p, TOK_KW_FINAL);
    prm.type = parse_type(p);
    prm.is_varargs = match(p, TOK_ELLIPSIS);
    if (at(p, TOK_IDENT)) {
        prm.name = tok_text(p, advance(p));
    } else {
        error_expected(p, "parameter name");
    }
    prm.span = span_from(p, start);
    return prm;
}

/* Returns false if no member could be built. */
static bool parse_member(Parser *p, Member *m, StrView class_name) {
    size_t start = p->pos;
    memset(m, 0, sizeof *m);
    parse_prefix(p, &m->annotations, &m->annotation_count, &m->modifiers);

    if (at(p, TOK_KW_CLASS)) {
        error_at(p, peek(p)->offset, peek(p)->length, "nested classes are not supported");
        return false;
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
        m->body = parse_block(p, "to begin method body");
    } else {
        m->kind = MEMBER_FIELD;
        if (!m->type) {
            error_at(p, name->offset, name->length, "field '%.*s' cannot have type 'void'",
                     (int)name->length, p->src->text + name->offset);
        }
        if (match(p, TOK_ASSIGN)) m->init = parse_expr(p);
        expect(p, TOK_SEMI, "after field declaration");
    }
    m->span = span_from(p, start);
    return true;
}

/* After the annotations/modifiers prefix, at 'class'. */
static void parse_class(Parser *p, ClassDecl *c, size_t start) {
    advance(p); /* 'class' */
    if (at(p, TOK_IDENT)) {
        const Token *name = advance(p);
        c->name = tok_text(p, name);
        c->name_span = tok_span(name);
    } else {
        error_expected(p, "class name");
    }
    if (!expect(p, TOK_LBRACE, "to begin class body")) {
        c->span = span_from(p, start);
        return;
    }
    MemberVec members = {0};
    while (!at(p, TOK_RBRACE) && !at(p, TOK_EOF)) {
        size_t before = p->pos;
        Member m;
        if (parse_member(p, &m, c->name)) vec_push(&members, m);
        sync(p, before, SYNC_MEMBER);
    }
    expect(p, TOK_RBRACE, "to close class body");
    FINISH_LIST(p, members, c->members, c->member_count);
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
            if (at(&p, TOK_KW_CLASS)) {
                parse_class(&p, &c, before);
                vec_push(&classes, c);
            } else {
                error_expected(&p, "class declaration");
            }
        }
        sync(&p, before, SYNC_TOP);
    }
    FINISH_LIST(&p, classes, unit->classes, unit->class_count);

    return !p.had_error;
}

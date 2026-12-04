#ifndef COIL_AST_H
#define COIL_AST_H

#include <stdio.h>

#include "coil/common.h"
#include "coil/source.h"
#include "coil/token.h"

/* Syntax tree for one .cl file. Every node and array lives in the parser's
 * arena; names and literals are views into the SourceFile text. */

typedef struct {
    size_t offset;
    size_t length;
} Span;

/* a.b.c */
typedef struct {
    StrView *parts;
    size_t count;
    Span span;
} QualName;

typedef struct TypeRef TypeRef;
struct TypeRef {
    QualName name;
    TypeRef **args; /* generic arguments: List<String> */
    size_t arg_count;
    Span span;
};

typedef struct Expr Expr;
typedef struct Stmt Stmt;

typedef struct {
    Expr **items;
    size_t count;
} ExprList;

typedef struct {
    Stmt **items;
    size_t count;
} StmtList;

typedef enum {
    EXPR_ERROR, /* placeholder after a syntax error */
    EXPR_INT,
    EXPR_FLOAT,
    EXPR_STRING,
    EXPR_CHAR,
    EXPR_BOOL,
    EXPR_NULL,
    EXPR_NAME,
    EXPR_MEMBER,    /* object.name */
    EXPR_CLASS_LIT, /* Type.class */
    EXPR_CALL,
    EXPR_INDEX,
    EXPR_NEW,
    EXPR_UNARY,
    EXPR_BINARY,
    EXPR_ASSIGN,
} ExprKind;

struct Expr {
    ExprKind kind;
    Span span;
    union {
        StrView literal; /* INT FLOAT STRING CHAR: raw lexeme, quotes included */
        bool boolean;
        StrView name;
        struct {
            Expr *object;
            StrView name;
            Span name_span;
        } member;
        struct {
            Expr *type; /* NAME or MEMBER chain */
        } class_lit;
        struct {
            Expr *callee;
            ExprList args;
        } call;
        struct {
            Expr *object;
            Expr *index;
        } index;
        struct {
            TypeRef *type;
            ExprList args;
        } new_obj;
        struct {
            TokenKind op;
            Expr *operand;
        } unary;
        struct {
            TokenKind op;
            Expr *lhs;
            Expr *rhs;
        } binary;
        struct {
            Expr *target;
            Expr *value;
        } assign;
    } as;
};

typedef enum {
    STMT_BLOCK,
    STMT_VAR,
    STMT_EXPR,
    STMT_IF,
    STMT_WHILE,
    STMT_FOR,
    STMT_RETURN,
} StmtKind;

struct Stmt {
    StmtKind kind;
    Span span;
    union {
        StmtList block;
        struct {
            bool is_final;
            TypeRef *type;
            StrView name;
            Span name_span;
            Expr *init; /* may be NULL */
        } var;
        Expr *expr;
        struct {
            Expr *cond;
            Stmt *then_branch;
            Stmt *else_branch; /* may be NULL */
        } if_;
        struct {
            Expr *cond;
            Stmt *body;
        } while_;
        struct {
            Stmt *init;   /* STMT_VAR or STMT_EXPR, may be NULL */
            Expr *cond;   /* may be NULL */
            Expr *update; /* may be NULL */
            Stmt *body;
        } for_;
        Expr *ret; /* may be NULL */
    } as;
};

/* @Name or @Name(expr) or @Name(key = expr, ...) */
typedef struct {
    StrView name; /* empty for a positional argument */
    Expr *value;
    Span span;
} AnnotationArg;

typedef struct {
    QualName name;
    AnnotationArg *args;
    size_t arg_count;
    Span span;
} Annotation;

typedef enum {
    MOD_PUBLIC = 1u << 0,
    MOD_PRIVATE = 1u << 1,
    MOD_PROTECTED = 1u << 2,
    MOD_STATIC = 1u << 3,
    MOD_FINAL = 1u << 4,
} Modifier;

typedef struct {
    Annotation *annotations;
    size_t annotation_count;
    bool is_final;
    TypeRef *type;
    StrView name;
    Span span;
} Param;

typedef enum {
    MEMBER_FIELD,
    MEMBER_METHOD,
} MemberKind;

typedef struct {
    MemberKind kind;
    Annotation *annotations;
    size_t annotation_count;
    unsigned modifiers;
    TypeRef *type; /* NULL means void (methods only) */
    StrView name;
    Span name_span;
    Span span;
    /* MEMBER_FIELD */
    Expr *init; /* may be NULL */
    /* MEMBER_METHOD */
    Param *params;
    size_t param_count;
    Stmt *body; /* STMT_BLOCK */
} Member;

typedef struct {
    Annotation *annotations;
    size_t annotation_count;
    unsigned modifiers;
    StrView name;
    Span name_span;
    Span span;
    Member *members;
    size_t member_count;
} ClassDecl;

typedef enum {
    HEADER_NONE,
    HEADER_ENTRY,  /* entry pkg.Class; */
    HEADER_MODULE, /* module pkg; */
} HeaderKind;

typedef struct {
    QualName name;
    Span span;
} Import;

typedef struct {
    const SourceFile *src;
    HeaderKind header_kind;
    QualName header;
    Span header_span;
    Import *imports;
    size_t import_count;
    ClassDecl *classes;
    size_t class_count;
} CompilationUnit;

/* Writes an indented tree, one node per line with its line:col. Used by
 * `coil parse` and the parser golden tests. */
void ast_dump(FILE *out, const CompilationUnit *unit);

#endif

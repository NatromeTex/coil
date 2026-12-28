#ifndef COIL_AST_H
#define COIL_AST_H

#include <stdint.h>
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
    bool diamond;   /* new List<>() */
    unsigned dims;  /* Int[][]: 2 */
    Span span;
};

typedef struct Expr Expr;
typedef struct Stmt Stmt;

/* ---- Semantic annotations (filled in by sema, see sema.h) ----------------- */

typedef struct ClassSym ClassSym;
typedef struct FieldSym FieldSym;
typedef struct MethodSym MethodSym;

typedef enum {
    TY_ERROR, /* already reported; suppresses follow-on errors */
    TY_VOID,
    TY_NULL, /* the `null` literal: assignable to every value type */
    TY_BOOL, /* spelled Boolean */
    TY_INT,
    TY_FLOAT,
    TY_DOUBLE,
    TY_CHAR,
    TY_STRING,
    TY_OBJECT, /* instance of `cls` */
    TY_CLASS,  /* the class `cls` itself, as in Calculator.square(7) */
    TY_PARAM,  /* type parameter `param` of class `cls`, or of generic method `meth` */
    TY_LAMBDA, /* a lambda or method reference before its target type is known */
} TypeKind;

typedef struct Type Type;
struct Type {
    TypeKind kind;
    ClassSym *cls;
    const Type *args; /* TY_OBJECT of a generic class: its type arguments */
    unsigned nargs;
    unsigned param;   /* TY_PARAM: index into cls's (or meth's) type parameters;
                         TY_LAMBDA: the lambda's parameter count, or ~0u for any */
    MethodSym *meth;  /* TY_PARAM of a generic method */
};

typedef enum {
    REF_NONE,
    REF_LOCAL,  /* a local variable or parameter */
    REF_FIELD,  /* sym.field */
    REF_METHOD, /* sym.method; only as a call's callee */
    REF_CLASS,  /* sym.cls */
} RefKind;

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
    EXPR_THIS,
    EXPR_NAME,
    EXPR_MEMBER,    /* object.name */
    EXPR_CLASS_LIT, /* Type.class */
    EXPR_CALL,
    EXPR_INDEX,
    EXPR_NEW,
    EXPR_UNARY,
    EXPR_BINARY,
    EXPR_ASSIGN,
    EXPR_SUPER,      /* `super` as a call's receiver or callee: super.m(), super(...) */
    EXPR_INSTANCEOF, /* x instanceof T [name] */
    EXPR_CAST,       /* (T) x */
    EXPR_COND,       /* cond ? then : else_ */
    EXPR_LAMBDA,     /* (a, b) -> body */
    EXPR_METHOD_REF, /* X::m, x::m, X::new */
    EXPR_SWITCH,     /* switch (x) { case A -> v; ... } as a value */
    EXPR_NEW_ARRAY,  /* new Int[n], new Int[n][], new Int[]{...} */
    EXPR_ARRAY_INIT, /* {a, b}: initializes an array */
} ExprKind;

typedef struct SwitchBody SwitchBody;
typedef struct ClassDecl ClassDecl;

typedef struct LambdaInfo LambdaInfo; /* sema's view of a lambda (sema.h) */

/* A lambda parameter: `x` or `Type x`. */
typedef struct {
    TypeRef *type; /* NULL: inferred from the target type */
    StrView name;
    Span span;
} LambdaParam;

struct Expr {
    ExprKind kind;
    Span span;
    /* Set by sema. */
    Type type;
    RefKind ref;
    /* Calls and new: `inst` is the class of a static call (with inferred type
     * arguments). When `packed`, the trailing arguments from `pack_from` on
     * are collected into a List of type `pack` (a varargs call). */
    Type inst;
    Type pack;
    bool packed;
    size_t pack_from;
    union {
        FieldSym *field;
        MethodSym *method;
        ClassSym *cls;
    } sym;
    /* REF_LOCAL: nonzero for a pattern variable or lambda local, which codegen
     * names uniquely (x_coilp3). */
    unsigned local_id;
    /* Inside an anonymous class: the name is a local of the method that
     * created it (copied into a field), or a member of that method's object
     * (`outer` levels out). */
    bool anon_capture;
    unsigned char outer;
    /* REF_LOCAL: a parameter that shares a bean (a ::coil::Shared). */
    bool shared;
    /* REF_LOCAL: the declared name, a view into the source (ide.c). */
    const char *local_decl;
    /* Calls: the inferred type arguments of a generic method; super.m() calls. */
    const Type *margs;
    bool super_call;
    union {
        int64_t i;  /* EXPR_INT */
        uint32_t c; /* EXPR_CHAR: code point */
    } value;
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
            ClassDecl *body; /* new X(...) { ... }: an anonymous class */
            Expr *outer;     /* o.new Inner(...): the object o; sema sets it for new Inner(...) */
        } new_obj; /* sema: sym.method is the constructor */
        SwitchBody *switch_;
        struct {
            TypeRef *elem; /* the element type, without the brackets */
            ExprList sizes; /* new Int[2][3]: 2, 3 */
            unsigned dims;  /* all of them: new Int[2][] has 2 */
            Expr *init;     /* new Int[]{...}: an EXPR_ARRAY_INIT, or NULL */
        } new_array;
        ExprList array_init;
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
            bool compound; /* target op= x: value is the binary target op x, sharing target */
            TokenKind step; /* TOK_INC or TOK_DEC: x++ is the compound x += 1, with ... */
            bool postfix;   /* ... the value that x had before */
        } assign;
        struct {
            Expr *cond;
            Expr *then;
            Expr *else_;
        } cond;
        struct {
            Expr *object;
            TypeRef *type;
            StrView binding; /* empty: no pattern variable */
            Span binding_span;
            unsigned binding_id; /* sema: the pattern variable's unique number */
        } instanceof_;
        struct {
            TypeRef *type;
            Expr *operand;
        } cast;
        struct {
            LambdaParam *params;
            size_t param_count;
            Expr *expr;  /* expression body, or NULL */
            Stmt *block; /* block body, or NULL */
            LambdaInfo *info; /* set by sema */
        } lambda;
        struct {
            Expr *object; /* a NAME/MEMBER chain (maybe a type), `this` or `super`, or any expression */
            StrView name; /* empty for ::new */
            Span name_span;
            Expr *lowered; /* set by sema: the equivalent lambda */
        } mref;
        struct {
            Expr *qual; /* Outer in Outer.this, or NULL */
        } this_;
        struct {
            Expr *qual;     /* Name in Name.super(...) / Name.super.m(), or NULL */
            unsigned index; /* set by sema: which superclass (supers[index]) */
        } super_;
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
    STMT_FOREACH, /* for (Type name : iterable) */
    STMT_BREAK,
    STMT_CONTINUE,
    STMT_THROW, /* throw expr */
    STMT_TRY,   /* try { } catch (A | B e) { } ... */
    STMT_DO,      /* do body while (cond); */
    STMT_SWITCH,  /* switch (x) { ... } */
    STMT_LABELED, /* name: statement */
    STMT_YIELD,   /* yield value; (in a switch expression) */
} StmtKind;

/* One `case A, B:` / `case A, B ->` / `default` of a switch. */
typedef struct {
    Expr **labels; /* none: default */
    size_t label_count;
    bool is_default; /* `default`, or `case null, default` */
    Stmt *body;      /* arrow: the statement; colon: a STMT_BLOCK of the statements up to the next case */
    Span span;
} SwitchCase;

struct SwitchBody {
    Expr *selector;
    SwitchCase *cases;
    size_t case_count;
    bool arrow; /* the cases use '->': no fall-through */
    Span span;
    /* Set by sema. */
    Type sel;         /* the selector's type */
    bool has_null;    /* a `case null` */
    Type result;      /* a switch expression's type */
    unsigned id;      /* unique number, for codegen */
};

/* catch (A | B name) { body } */
typedef struct {
    bool is_final;
    TypeRef **types; /* one, or the alternatives of a multi-catch */
    size_t type_count;
    StrView name;
    Span name_span;
    Span span;
    Stmt *body;
    Type *resolved; /* set by sema: per alternative */
    Type var_type;  /* set by sema: the variable's type */
} CatchClause;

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
            Type resolved; /* set by sema */
            bool inferred; /* `var x = ...`: the type comes from init */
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
        struct {
            Stmt *var; /* STMT_VAR without initializer */
            Expr *iterable;
            Stmt *body;
            Type elem; /* set by sema: the iterable's element type */
        } foreach;
        Expr *thrown;
        struct {
            Stmt *body;
            CatchClause *catches;
            size_t catch_count;
            Stmt **resources; /* try (R r = ...; s): STMT_VAR with an initializer, or a STMT_EXPR naming a variable */
            size_t resource_count;
            MethodSym **closers; /* set by sema: each resource's close() */
        } try_;
        struct {
            Stmt *body;
            Expr *cond;
        } do_;
        SwitchBody *switch_;
        struct {
            StrView name;
            Stmt *body;
            unsigned id; /* set by sema: unique number, for codegen */
            bool breaks, continues; /* set by sema: break name; / continue name; use it */
        } labeled;
        struct {
            StrView label; /* break name; / continue name;: empty for none */
            Span label_span;
            unsigned target; /* set by sema: the STMT_LABELED's id, or 0 */
        } jump;
        Expr *yielded;
    } as;
};

/* @Name or @Name(expr) or @Name(key = expr, ...) */
typedef struct AnnotationArg {
    StrView name; /* empty for a positional argument */
    Expr *value;  /* EXPR_ERROR for the two other forms: */
    struct Annotation *nested;  /* joinColumns = @JoinColumn(...) */
    struct AnnotationArg *list; /* cascade = {A, B}; its items have no name */
    size_t list_count;
    bool is_list;
    Span span;
} AnnotationArg;

typedef struct Annotation {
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
    MOD_ABSTRACT = 1u << 5,
    MOD_DEFAULT = 1u << 6, /* interface default method */
    MOD_SYNCHRONIZED = 1u << 7,
} Modifier;

/* <T extends A & B>: a type parameter of a class or method. */
typedef struct {
    StrView name;
    TypeRef **bounds;
    size_t bound_count;
    Span span;
} TypeParam;

typedef struct {
    Annotation *annotations;
    size_t annotation_count;
    bool is_final;
    bool is_varargs; /* Type... name: the parameter is a List<Type> */
    TypeRef *type;
    StrView name;
    Span span;
} Param;

/* RED, or RED(255, 0, 0): a constant of an enum. */
typedef struct {
    StrView name;
    Span span;
    ExprList args;
    bool has_args;
} EnumConstant;

typedef enum {
    MEMBER_FIELD,
    MEMBER_METHOD,
    MEMBER_CONSTRUCTOR, /* type is NULL; name is the class name */
    MEMBER_CLASS,       /* a nested class, interface, enum or record */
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
    TypeParam *tparams; /* generic method: <T> T first(List<T> xs) */
    size_t tparam_count;
    Param *params;
    size_t param_count;
    TypeRef **throws; /* throws A, B */
    size_t throws_count;
    Stmt *body; /* STMT_BLOCK; NULL for an abstract method (declared with ';') */
    bool compact; /* a record's compact constructor: Point { ... } */
    /* Set by sema, which writes out what enums and records declare: */
    const EnumConstant *constant; /* an enum constant, as a static final field */
    bool synthetic;               /* a record's field, accessor or constructor */
    /* MEMBER_CLASS */
    ClassDecl *nested;
} Member;

typedef enum {
    CLASS_PLAIN,
    CLASS_INTERFACE,
    CLASS_ENUM,
    CLASS_RECORD,
} ClassKind;


struct ClassDecl {
    ClassKind kind;
    Annotation *annotations;
    size_t annotation_count;
    unsigned modifiers;
    StrView name;
    Span name_span;
    Span span;
    TypeParam *tparams;
    size_t tparam_count;
    TypeRef **extends;    /* class: its superclass; exception classes: one or more */
    size_t extend_count;
    TypeRef **implements; /* class: implements ...; interface: extends ... */
    size_t implement_count;
    Member *members;
    size_t member_count;
    EnumConstant *constants; /* enums */
    size_t constant_count;
    Param *components; /* records: record Point(Int x, Int y) */
    size_t component_count;
    bool anonymous; /* the body of new X(...) { ... } */
};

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

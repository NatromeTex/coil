#ifndef COIL_TOKEN_H
#define COIL_TOKEN_H

#include <stddef.h>

/* X(NAME, description) — NAME becomes TOK_NAME and is printed by `coil lex`. */
#define COIL_TOKEN_KINDS(X)                     \
    X(EOF, "end of file")                       \
    X(ERROR, "invalid token")                   \
    X(IDENT, "identifier")                      \
    X(INT, "integer literal")                   \
    X(FLOAT, "floating-point literal")          \
    X(STRING, "string literal")                 \
    X(CHAR, "character literal")                \
    X(AT, "'@'")                                \
    X(DOT, "'.'")                               \
    X(ELLIPSIS, "'...'")                        \
    X(COLON, "':'")                             \
    X(COLONCOLON, "'::'")                       \
    X(ARROW, "'->'")                            \
    X(COMMA, "','")                             \
    X(SEMI, "';'")                              \
    X(LPAREN, "'('")                            \
    X(RPAREN, "')'")                            \
    X(LBRACE, "'{'")                            \
    X(RBRACE, "'}'")                            \
    X(LBRACKET, "'['")                          \
    X(RBRACKET, "']'")                          \
    X(LT, "'<'")                                \
    X(GT, "'>'")                                \
    X(LE, "'<='")                               \
    X(GE, "'>='")                               \
    X(ASSIGN, "'='")                            \
    X(EQ, "'=='")                               \
    X(NE, "'!='")                               \
    X(PLUS, "'+'")                              \
    X(MINUS, "'-'")                             \
    X(STAR, "'*'")                              \
    X(SLASH, "'/'")                             \
    X(PERCENT, "'%'")                           \
    X(PLUS_ASSIGN, "'+='")                      \
    X(MINUS_ASSIGN, "'-='")                     \
    X(STAR_ASSIGN, "'*='")                      \
    X(SLASH_ASSIGN, "'/='")                     \
    X(PERCENT_ASSIGN, "'%='")                   \
    X(AMP_ASSIGN, "'&='")                       \
    X(PIPE_ASSIGN, "'|='")                      \
    X(CARET_ASSIGN, "'^='")                     \
    X(SHL_ASSIGN, "'<<='")                      \
    X(INC, "'++'")                              \
    X(DEC, "'--'")                              \
    X(QUESTION, "'?'")                          \
    X(BANG, "'!'")                              \
    X(AND_AND, "'&&'")                          \
    X(AMP, "'&'")                               \
    X(PIPE, "'|'")                              \
    X(OR_OR, "'||'")                            \
    X(CARET, "'^'")                             \
    X(TILDE, "'~'")                             \
    X(SHL, "'<<'")                              \
    /* The parser makes these of adjacent '>' tokens: */ \
    X(SHR, "'>>'")                              \
    X(USHR, "'>>>'")

/* K(NAME, spelling) — NAME becomes TOK_KW_NAME. */
#define COIL_KEYWORDS(K)        \
    K(ENTRY, "entry")           \
    K(MODULE, "module")         \
    K(IMPORT, "import")         \
    K(PUBLIC, "public")         \
    K(PRIVATE, "private")       \
    K(PROTECTED, "protected")   \
    K(CLASS, "class")           \
    K(STATIC, "static")         \
    K(FINAL, "final")           \
    K(VOID, "void")             \
    K(RETURN, "return")         \
    K(NEW, "new")               \
    K(IF, "if")                 \
    K(ELSE, "else")             \
    K(WHILE, "while")           \
    K(FOR, "for")               \
    K(TRUE, "true")             \
    K(FALSE, "false")           \
    K(NULL, "null")             \
    K(THIS, "this")             \
    K(INTERFACE, "interface")   \
    K(ABSTRACT, "abstract")     \
    K(EXTENDS, "extends")       \
    K(IMPLEMENTS, "implements") \
    K(SUPER, "super")           \
    K(INSTANCEOF, "instanceof") \
    K(DEFAULT, "default")       \
    K(BREAK, "break")           \
    K(CONTINUE, "continue")     \
    K(TRY, "try")               \
    K(CATCH, "catch")           \
    K(THROW, "throw")           \
    K(THROWS, "throws")         \
    K(SYNCHRONIZED, "synchronized") \
    K(DO, "do")                     \
    K(SWITCH, "switch")             \
    K(CASE, "case")                 \
    K(ENUM, "enum")

#define COIL_TOK_ENUM_(name, desc) TOK_##name,
#define COIL_KW_ENUM_(name, spelling) TOK_KW_##name,

typedef enum {
    COIL_TOKEN_KINDS(COIL_TOK_ENUM_)
    COIL_KEYWORDS(COIL_KW_ENUM_)
    TOK_COUNT
} TokenKind;

#undef COIL_TOK_ENUM_
#undef COIL_KW_ENUM_

typedef struct {
    TokenKind kind;
    size_t offset;  /* byte offset of the lexeme in its SourceFile */
    size_t length;  /* byte length of the lexeme */
    unsigned line;  /* 1-based */
    unsigned col;   /* 1-based, in bytes */
} Token;

/* "IDENT", "KW_CLASS", ... */
const char *token_kind_name(TokenKind kind);
/* "identifier", "'class'", ... for diagnostics */
const char *token_kind_desc(TokenKind kind);
/* Keyword kind for the given spelling, or TOK_IDENT. */
TokenKind token_keyword_lookup(const char *text, size_t len);

#endif

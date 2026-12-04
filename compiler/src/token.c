#include "coil/token.h"

#include <string.h>

#define NAME_(name, desc) #name,
#define KW_NAME_(name, spelling) "KW_" #name,
static const char *const kind_names[TOK_COUNT] = {
    COIL_TOKEN_KINDS(NAME_)
    COIL_KEYWORDS(KW_NAME_)
};
#undef NAME_
#undef KW_NAME_

#define DESC_(name, desc) desc,
#define KW_DESC_(name, spelling) "'" spelling "'",
static const char *const kind_descs[TOK_COUNT] = {
    COIL_TOKEN_KINDS(DESC_)
    COIL_KEYWORDS(KW_DESC_)
};
#undef DESC_
#undef KW_DESC_

typedef struct {
    const char *spelling;
    size_t len;
    TokenKind kind;
} Keyword;

#define KW_ENTRY_(name, spelling) {spelling, sizeof(spelling) - 1, TOK_KW_##name},
static const Keyword keywords[] = {
    COIL_KEYWORDS(KW_ENTRY_)
};
#undef KW_ENTRY_

const char *token_kind_name(TokenKind kind) {
    return (unsigned)kind < TOK_COUNT ? kind_names[kind] : "?";
}

const char *token_kind_desc(TokenKind kind) {
    return (unsigned)kind < TOK_COUNT ? kind_descs[kind] : "?";
}

TokenKind token_keyword_lookup(const char *text, size_t len) {
    for (size_t i = 0; i < sizeof keywords / sizeof keywords[0]; i++) {
        if (keywords[i].len == len && memcmp(keywords[i].spelling, text, len) == 0) {
            return keywords[i].kind;
        }
    }
    return TOK_IDENT;
}

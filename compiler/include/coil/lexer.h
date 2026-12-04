#ifndef COIL_LEXER_H
#define COIL_LEXER_H

#include "coil/common.h"
#include "coil/diag.h"
#include "coil/source.h"
#include "coil/token.h"

typedef Vec(Token) TokenList;

/* Tokenizes `src` and appends to `out`. The list always ends with TOK_EOF.
 * Invalid lexemes are reported to `diag` and emitted as TOK_ERROR.
 * Returns true if no errors were reported. */
bool lex_source(const SourceFile *src, Diag *diag, TokenList *out);

#endif

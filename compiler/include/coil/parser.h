#ifndef COIL_PARSER_H
#define COIL_PARSER_H

#include "coil/ast.h"
#include "coil/common.h"
#include "coil/diag.h"
#include "coil/lexer.h"
#include "coil/source.h"

/* Parses the tokens of `src` (which must end with TOK_EOF) into a syntax tree
 * allocated from `arena`. Syntax errors are reported to `diag`; the parser
 * recovers at statement and member boundaries, so `*out` is always set to a
 * (possibly partial) tree. Returns true if no errors were reported. */
bool parse_unit(const SourceFile *src, const TokenList *tokens, Arena *arena, Diag *diag,
                CompilationUnit **out);

#endif

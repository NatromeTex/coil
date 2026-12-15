#include "coil/lexer.h"

typedef struct {
    const SourceFile *src;
    Diag *diag;
    const char *s;
    size_t len;
    size_t pos;
    TokenList *out;
} Lexer;

static bool at_end(const Lexer *lx) { return lx->pos >= lx->len; }

/* Byte at pos + ahead, or '\0' past the end. Pair with at_end() where an
 * embedded NUL must not be mistaken for end of input. */
static char peek(const Lexer *lx, size_t ahead) {
    size_t i = lx->pos + ahead;
    return i < lx->len ? lx->s[i] : '\0';
}

static bool is_digit(char c) { return c >= '0' && c <= '9'; }
static bool is_hex_digit(char c) {
    return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
static bool is_ident_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
static bool is_ident_char(char c) { return is_ident_start(c) || is_digit(c); }

/* Length of the UTF-8 sequence starting at pos, clamped to the input. */
static size_t utf8_len(const Lexer *lx) {
    unsigned char c = (unsigned char)lx->s[lx->pos];
    size_t n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
    size_t left = lx->len - lx->pos;
    return n < left ? n : left;
}

static void emit(Lexer *lx, TokenKind kind, size_t start) {
    SrcLoc loc = source_loc(lx->src, start);
    Token t = {kind, start, lx->pos - start, loc.line, loc.col};
    vec_push(lx->out, t);
}

#define LEX_ERROR(lx, offset, length, ...) \
    diag_at((lx)->diag, DIAG_ERROR, (lx)->src, (offset), (length), __VA_ARGS__)

static void skip_trivia(Lexer *lx) {
    while (!at_end(lx)) {
        char c = lx->s[lx->pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v') {
            lx->pos++;
        } else if (c == '/' && peek(lx, 1) == '/') {
            while (!at_end(lx) && lx->s[lx->pos] != '\n') lx->pos++;
        } else if (c == '/' && peek(lx, 1) == '*') {
            size_t start = lx->pos;
            lx->pos += 2;
            bool closed = false;
            while (!at_end(lx)) {
                if (lx->s[lx->pos] == '*' && peek(lx, 1) == '/') {
                    lx->pos += 2;
                    closed = true;
                    break;
                }
                lx->pos++;
            }
            if (!closed) LEX_ERROR(lx, start, 2, "unterminated block comment");
        } else {
            return;
        }
    }
}

static bool is_bin_digit(char c) { return c == '0' || c == '1'; }

static void lex_number(Lexer *lx) {
    size_t start = lx->pos;
    TokenKind kind = TOK_INT;

    /* Underscores may separate digits (1_000_000), as in Java. */
#define DIGITS(test)                                                                                               \
    while ((test)(peek(lx, 0)) || (peek(lx, 0) == '_' && lx->pos > start &&                                \
                                   ((test)(lx->s[lx->pos - 1]) || lx->s[lx->pos - 1] == '_') &&            \
                                   (peek(lx, 1) == '_' || (test)(peek(lx, 1)))))                                   \
    lx->pos++
    if (peek(lx, 0) == '0' && (peek(lx, 1) == 'x' || peek(lx, 1) == 'X')) {
        lx->pos += 2;
        size_t digits = lx->pos;
        DIGITS(is_hex_digit);
        if (lx->pos == digits) {
            LEX_ERROR(lx, start, lx->pos - start, "hexadecimal literal has no digits");
            kind = TOK_ERROR;
        }
    } else if (peek(lx, 0) == '0' && (peek(lx, 1) == 'b' || peek(lx, 1) == 'B')) {
        lx->pos += 2;
        size_t digits = lx->pos;
        DIGITS(is_bin_digit);
        if (lx->pos == digits) {
            LEX_ERROR(lx, start, lx->pos - start, "binary literal has no digits");
            kind = TOK_ERROR;
        } else if (is_digit(peek(lx, 0))) {
            size_t bad = lx->pos;
            while (is_digit(peek(lx, 0))) lx->pos++;
            LEX_ERROR(lx, bad, lx->pos - bad, "a binary literal has only the digits 0 and 1");
            kind = TOK_ERROR;
        }
    } else {
        DIGITS(is_digit);
        if (peek(lx, 0) == '.' && is_digit(peek(lx, 1))) {
            kind = TOK_FLOAT;
            lx->pos++;
            DIGITS(is_digit);
        }
        char e = peek(lx, 0), s1 = peek(lx, 1);
        if ((e == 'e' || e == 'E') &&
            (is_digit(s1) || ((s1 == '+' || s1 == '-') && is_digit(peek(lx, 2))))) {
            kind = TOK_FLOAT;
            lx->pos += is_digit(s1) ? 1 : 2;
            while (is_digit(peek(lx, 0))) lx->pos++;
        }
    }

    if (is_ident_char(peek(lx, 0))) {
        size_t suffix = lx->pos;
        while (is_ident_char(peek(lx, 0))) lx->pos++;
        if (kind != TOK_ERROR) {
            LEX_ERROR(lx, suffix, lx->pos - suffix, "invalid suffix '%.*s' on numeric literal",
                      (int)(lx->pos - suffix), lx->s + suffix);
        }
        kind = TOK_ERROR;
    }
    emit(lx, kind, start);
}

/* At a backslash. Consumes the escape. A backslash at end of line is left for
 * the caller to report as unterminated. Returns false on an invalid escape. */
static bool lex_escape(Lexer *lx) {
    size_t start = lx->pos++;
    if (at_end(lx) || lx->s[lx->pos] == '\n') return true;
    switch (lx->s[lx->pos]) {
    case 'n': case 't': case 'r': case '0': case '\\': case '"': case '\'':
        lx->pos++;
        return true;
    default: {
        size_t n = utf8_len(lx);
        lx->pos += n;
        LEX_ERROR(lx, start, 1 + n, "invalid escape sequence '\\%.*s'", (int)n, lx->s + start + 1);
        return false;
    }
    }
}

static void lex_string(Lexer *lx) {
    size_t start = lx->pos++;
    bool ok = true;
    for (;;) {
        if (at_end(lx) || lx->s[lx->pos] == '\n') {
            LEX_ERROR(lx, start, 1, "unterminated string literal");
            emit(lx, TOK_ERROR, start);
            return;
        }
        char c = lx->s[lx->pos];
        if (c == '"') {
            lx->pos++;
            break;
        }
        if (c == '\\') {
            if (!lex_escape(lx)) ok = false;
        } else {
            lx->pos++;
        }
    }
    emit(lx, ok ? TOK_STRING : TOK_ERROR, start);
}

static void lex_char(Lexer *lx) {
    size_t start = lx->pos++;
    if (at_end(lx) || lx->s[lx->pos] == '\n') {
        LEX_ERROR(lx, start, 1, "unterminated character literal");
        emit(lx, TOK_ERROR, start);
        return;
    }
    if (lx->s[lx->pos] == '\'') {
        lx->pos++;
        LEX_ERROR(lx, start, 2, "empty character literal");
        emit(lx, TOK_ERROR, start);
        return;
    }

    bool ok = true;
    if (lx->s[lx->pos] == '\\') {
        ok = lex_escape(lx);
    } else {
        lx->pos += utf8_len(lx);
    }

    if (!at_end(lx) && lx->s[lx->pos] == '\'') {
        lx->pos++;
        emit(lx, ok ? TOK_CHAR : TOK_ERROR, start);
        return;
    }

    size_t p = lx->pos;
    while (p < lx->len && lx->s[p] != '\n' && lx->s[p] != '\'') p++;
    if (p < lx->len && lx->s[p] == '\'') {
        lx->pos = p + 1;
        LEX_ERROR(lx, start, lx->pos - start, "character literal must contain exactly one character");
    } else {
        LEX_ERROR(lx, start, 1, "unterminated character literal");
    }
    emit(lx, TOK_ERROR, start);
}

static void lex_stray(Lexer *lx, size_t start) {
    lx->pos = start;
    size_t n = utf8_len(lx);
    unsigned char c = (unsigned char)lx->s[start];
    lx->pos += n;
    if (c >= 0x21 && c <= 0x7E) {
        LEX_ERROR(lx, start, 1, "unexpected character '%c'", c);
    } else if (n > 1) {
        LEX_ERROR(lx, start, n, "unexpected non-ASCII character '%.*s'", (int)n, lx->s + start);
    } else {
        LEX_ERROR(lx, start, 1, "unexpected byte 0x%02X", c);
    }
    emit(lx, TOK_ERROR, start);
}

bool lex_source(const SourceFile *src, Diag *diag, TokenList *out) {
    size_t errors_before = diag->errors;
    Lexer lx = {src, diag, src->text, src->len, 0, out};

    for (;;) {
        skip_trivia(&lx);
        size_t start = lx.pos;
        if (at_end(&lx)) {
            emit(&lx, TOK_EOF, start);
            break;
        }

        char c = lx.s[lx.pos];
        if (is_ident_start(c)) {
            while (is_ident_char(peek(&lx, 0))) lx.pos++;
            emit(&lx, token_keyword_lookup(lx.s + start, lx.pos - start), start);
            continue;
        }
        if (is_digit(c)) {
            lex_number(&lx);
            continue;
        }
        if (c == '"') {
            lex_string(&lx);
            continue;
        }
        if (c == '\'') {
            lex_char(&lx);
            continue;
        }

        lx.pos++;
        char next = peek(&lx, 0);
        TokenKind kind;
        switch (c) {
        case '@': kind = TOK_AT; break;
        case '.':
            if (next == '.' && peek(&lx, 1) == '.') {
                lx.pos += 2;
                kind = TOK_ELLIPSIS;
            } else {
                kind = TOK_DOT;
            }
            break;
        case ':': kind = next == ':' ? TOK_COLONCOLON : TOK_COLON; break;
        case ',': kind = TOK_COMMA; break;
        case ';': kind = TOK_SEMI; break;
        case '(': kind = TOK_LPAREN; break;
        case ')': kind = TOK_RPAREN; break;
        case '{': kind = TOK_LBRACE; break;
        case '}': kind = TOK_RBRACE; break;
        case '[': kind = TOK_LBRACKET; break;
        case ']': kind = TOK_RBRACKET; break;
        case '+': kind = next == '=' ? TOK_PLUS_ASSIGN : next == '+' ? TOK_INC : TOK_PLUS; break;
        case '-':
            kind = next == '>' ? TOK_ARROW : next == '=' ? TOK_MINUS_ASSIGN : next == '-' ? TOK_DEC : TOK_MINUS;
            break;
        case '?': kind = TOK_QUESTION; break;
        case '*': kind = next == '=' ? TOK_STAR_ASSIGN : TOK_STAR; break;
        case '/': kind = next == '=' ? TOK_SLASH_ASSIGN : TOK_SLASH; break;
        case '%': kind = next == '=' ? TOK_PERCENT_ASSIGN : TOK_PERCENT; break;
        /* '<' and '>' stay single so `List<List<String>>` needs no splitting. */
        case '<':
            if (next == '<') {
                lx.pos++;
                kind = peek(&lx, 0) == '=' ? TOK_SHL_ASSIGN : TOK_SHL;
                if (kind == TOK_SHL_ASSIGN) lx.pos++;
                emit(&lx, kind, start);
                continue;
            }
            kind = next == '=' ? TOK_LE : TOK_LT;
            break;
        case '>': kind = next == '=' ? TOK_GE : TOK_GT; break;
        case '=': kind = next == '=' ? TOK_EQ : TOK_ASSIGN; break;
        case '!': kind = next == '=' ? TOK_NE : TOK_BANG; break;
        case '&': kind = next == '&' ? TOK_AND_AND : next == '=' ? TOK_AMP_ASSIGN : TOK_AMP; break;
        case '|': kind = next == '|' ? TOK_OR_OR : next == '=' ? TOK_PIPE_ASSIGN : TOK_PIPE; break;
        case '^': kind = next == '=' ? TOK_CARET_ASSIGN : TOK_CARET; break;
        case '~': kind = TOK_TILDE; break;
        default:
            lex_stray(&lx, start);
            continue;
        }
        if (kind == TOK_LE || kind == TOK_GE || kind == TOK_EQ || kind == TOK_NE ||
            kind == TOK_AND_AND || kind == TOK_OR_OR || kind == TOK_ARROW || kind == TOK_COLONCOLON ||
            (kind >= TOK_PLUS_ASSIGN && kind <= TOK_DEC) || kind == TOK_AMP_ASSIGN || kind == TOK_PIPE_ASSIGN ||
            kind == TOK_CARET_ASSIGN) {
            lx.pos++;
        }
        emit(&lx, kind, start);
    }

    return diag->errors == errors_before;
}

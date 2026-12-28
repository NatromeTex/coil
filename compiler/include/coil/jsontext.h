#ifndef COIL_JSONTEXT_H
#define COIL_JSONTEXT_H

#include "coil/common.h"

/* JSON text, read and written, for `coil lsp`. (coil/json.h is about Coil
 * classes as JSON.) */

typedef enum { JT_NULL, JT_BOOL, JT_NUMBER, JT_STRING, JT_ARRAY, JT_OBJECT } JtKind;

typedef struct Jt Jt;
struct Jt {
    JtKind kind;
    bool boolean;
    const char *str; /* a string's UTF-8, or a number as written */
    size_t len;
    const char *key; /* in an object */
    size_t key_len;
    const Jt *first, *next; /* an array's or object's values */
};

/* NULL: not JSON, or nested or numerous beyond reason. Values live in the arena. */
const Jt *jt_parse(Arena *arena, const char *text, size_t len);

/* All accept NULL and values of the wrong kind. */
const Jt *jt_get(const Jt *object, const char *key);
const char *jt_str(const Jt *value); /* NULL if not a string */
/* A number from 0 to 2^31-1, clamped; `fallback` if not a number. */
long jt_int(const Jt *value, long fallback);
bool jt_true(const Jt *value);

/* The length of the UTF-8 character at s, of `len` bytes. 0: not UTF-8. */
size_t jt_utf8(const char *s, size_t len);

/* A quoted string; bytes that aren't UTF-8 become U+FFFD. */
void jt_put_string_n(StrBuf *sb, const char *s, size_t len);
void jt_put_string(StrBuf *sb, const char *s);

#endif

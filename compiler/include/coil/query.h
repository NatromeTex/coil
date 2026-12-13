#ifndef COIL_QUERY_H
#define COIL_QUERY_H

#include <stdint.h>

#include "coil/common.h"

/* The queries of repository methods: those derived from a method's name
 * (Spring Data's PartTree), and the parameters in the SQL of a @Query. */

typedef enum {
    QUERY_FIND,
    QUERY_COUNT,
    QUERY_EXISTS,
    QUERY_DELETE,
} QueryAction;

/* What a condition compares its property with. */
typedef enum {
    OPERAND_NONE,
    OPERAND_VALUE,   /* one parameter of the property's type */
    OPERAND_RANGE,   /* two of them */
    OPERAND_TEXT,    /* one String; the property is a String */
    OPERAND_LIST,    /* a collection of the property's type */
    OPERAND_BOOLEAN, /* none; the property is a Boolean */
} QueryOperand;

typedef struct {
    size_t property; /* index into the names given to derive_query */
    const char *op;  /* a ::coil::data::Op: "Is", "LessThan", ... */
    QueryOperand operand;
    bool ignore_case;
    bool starts_or; /* Or comes before it, rather than And */
} QueryCond;

typedef struct {
    size_t property;
    bool descending;
} QueryOrder;

typedef struct {
    QueryAction action;
    int64_t limit; /* First10, Top: the number of rows; -1: all */
    QueryCond *conds;
    size_t cond_count;
    QueryOrder *orders;
    size_t order_count;
    bool all_ignore_case; /* AllIgnoreCase: only the String properties do */
} DerivedQuery;

/* Parses a method name such as findByAgeGreaterThanOrderByName. `names` are
 * the entity's properties. Returns NULL, or what is wrong with the name. */
const char *derive_query(Arena *arena, StrView method, const StrView *names, size_t name_count, DerivedQuery *out);

/* SQL split at its parameters, :name or ?1: pieces[0] slots[0] pieces[1] ... */
typedef struct {
    const char **pieces; /* slot_count + 1 */
    size_t *slots;       /* indices of method parameters */
    size_t slot_count;
} SqlPieces;

/* Returns NULL, or what is wrong with the SQL. `params` are the names of the
 * method's parameters, and lists[i] tells which are collections: those get
 * parentheses, unless the SQL has them. */
const char *split_sql(Arena *arena, const char *sql, const StrView *params, const bool *lists, size_t param_count,
                      SqlPieces *out);

#endif

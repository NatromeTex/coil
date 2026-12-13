/* The properties that a class has in JSON, by Jackson's rules. */
#ifndef COIL_JSON_H
#define COIL_JSON_H

#include "coil/sema.h"

typedef struct {
    char *name;
    const MethodSym *method; /* the getter or setter, or NULL: */
    const FieldSym *field;
    const char **aliases; /* other names it is read by */
    size_t alias_count;
} JsonProp;

/* Can a @JsonProperty method be a getter or setter? */
bool json_accessor_shape(const MethodSym *m);

/* What is written (or read) for an object of class c, in order. Two have the
 * same name only if annotations give it to both. Free with json_free. */
JsonProp *json_properties(const ClassSym *c, bool reading, size_t *count);
void json_free(JsonProp *props, size_t count);

#endif

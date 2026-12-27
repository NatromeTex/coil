#ifndef COIL_TAG_H
#define COIL_TAG_H

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { TAG_ERROR, TAG_WARNING, TAG_INFO } Tag;

/* Starts a message of coil's own: "[ERROR] ", in colour if f is a terminal
 * and $NO_COLOR isn't set. */
void print_tag(FILE *f, Tag tag);

#ifdef __cplusplus
}
#endif

#endif

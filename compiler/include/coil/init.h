#ifndef COIL_INIT_H
#define COIL_INIT_H

#include "coil/diag.h"

typedef struct {
    const char *dir; /* created if it doesn't exist */
    bool web;        /* start with a web application */
    bool git;        /* run git init, unless dir is in a repository already */
} InitOptions;

/* Writes a new project. Existing files are never replaced. Returns false,
 * having reported why, if there is no new project. */
bool init_project(const InitOptions *opt, Diag *diag);

#endif

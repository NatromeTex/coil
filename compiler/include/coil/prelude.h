#ifndef COIL_PRELUDE_H
#define COIL_PRELUDE_H

#include "coil/ast.h"
#include "coil/common.h"
#include "coil/diag.h"

/* coil.lang's exception classes (Throwable, Exception, Error, ...), written in
 * Coil. Sema checks them with every project, and codegen emits them when the
 * project uses one. */
#define PRELUDE_PATH "coil/lang/Throwable.cl"

const CompilationUnit *prelude_unit(Arena *arena, Diag *diag);

#endif

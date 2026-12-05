#ifndef COIL_CODEGEN_H
#define COIL_CODEGEN_H

#include "coil/common.h"
#include "coil/sema.h"

/* Emits a single C++ translation unit for a checked program. It includes
 * <coil/runtime.hpp> and defines main(). User code lives in namespace
 * ::coil_user::<package>, and every reference is fully qualified. */
void codegen_cpp(const Program *prog, StrBuf *out);

#endif

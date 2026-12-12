#ifndef COIL_TOOLCHAIN_H
#define COIL_TOOLCHAIN_H

#include <stdbool.h>

/* The bundled Clang and LLD (`make LLVM=1`; see docs/toolchain.md). Only
 * builds with COIL_BUNDLED_LLVM have the functions below. */

#ifdef __cplusplus
extern "C" {
#endif

/* `coil clang <args>` runs Clang, as the `clang` command would. */
#define TOOLCHAIN_CLANG "clang"

/* If this process was started as one of the bundled tools, runs it, stores its
 * exit code in *code and returns true. Call it first thing in main. */
bool toolchain_main(int argc, char **argv, int *code);

#ifdef __cplusplus
}
#endif

#endif

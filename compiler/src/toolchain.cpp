/* The bundled Clang and LLD, behind a C interface. coil runs itself to use
 * them, so they get a fresh process and a crash in them can't take the driver
 * down:
 *
 *   coil build -> coil clang <args> -> coil clang -cc1 <args>   (compile)
 *                                   -> coil <linker args>       (link)
 *
 * Clang starts the linker with nothing but its arguments, so COIL_AS_LINKER,
 * set by the Clang process, tells that coil what it is. */
#include "coil/toolchain.h"

#include <cstdlib>
#include <cstring>

#include "llvm/ADT/SmallVector.h"
#include "llvm/Support/InitLLVM.h"
#include "llvm/Support/LLVMDriver.h"

/* From clang/tools/driver and lld/tools/lld (libcoilTools.a). */
int clang_main(int argc, char **argv, const llvm::ToolContext &context);
int lld_main(int argc, char **argv, const llvm::ToolContext &context);

static const char AS_LINKER[] = "COIL_AS_LINKER";

static void mark_children_as_linker() {
#ifdef _WIN32
    _putenv_s(AS_LINKER, "1");
#else
    setenv(AS_LINKER, "1", 1);
#endif
}

bool toolchain_main(int argc, char **argv, int *code) {
    /* First: Clang's own children have COIL_AS_LINKER set too. */
    if (argc >= 2 && std::strcmp(argv[1], TOOLCHAIN_CLANG) == 0) {
        llvm::InitLLVM init(argc, argv);
        mark_children_as_linker();
        *code = clang_main(argc - 1, argv + 1, {argv[0], TOOLCHAIN_CLANG, true});
        return true;
    }
    if (std::getenv(AS_LINKER)) {
        llvm::InitLLVM init(argc, argv);
        /* LLD picks the kind of linker from its name. ld.lld also links
         * Windows programs, going by its -m argument. */
#ifdef __APPLE__
        char name[] = "ld64.lld";
#else
        char name[] = "ld.lld";
#endif
        llvm::SmallVector<char *, 256> args(argv, argv + argc);
        args[0] = name;
        args.push_back(nullptr);
        *code = lld_main(argc, args.data(), {name, nullptr, false});
        return true;
    }
    return false;
}

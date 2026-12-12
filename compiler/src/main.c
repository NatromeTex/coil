#include "coil/driver.h"
#include "coil/toolchain.h"

int main(int argc, char **argv) {
#ifdef COIL_BUNDLED_LLVM
    int code;
    if (toolchain_main(argc, argv, &code)) return code;
#endif
    return coil_main(argc, argv);
}

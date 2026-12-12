#include "coil/driver.h"
#include "coil/toolchain.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#endif

int main(int argc, char **argv) {
#ifdef COIL_BUNDLED_LLVM
    int code;
    if (toolchain_main(argc, argv, &code)) return code;
#endif
#ifdef _WIN32
    /* The same output on every platform: no \r\n. */
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#endif
    return coil_main(argc, argv);
}

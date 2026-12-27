/* The bundled Clang and LLD, behind a C interface. coil runs itself to use
 * them, so they get a fresh process and a crash in them can't take the driver
 * down:
 *
 *   coil build -> coil c++ <args> -> coil clang -cc1 <args>   (compile)
 *                                 -> coil <linker args>       (link)
 *
 * Clang starts the linker with nothing but its arguments, so COIL_AS_LINKER,
 * set by the Clang process, tells that coil what it is. */
#include "coil/toolchain.h"

#include "coil/tag.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include "llvm/ADT/SmallVector.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/InitLLVM.h"
#include "llvm/Support/LLVMDriver.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/TargetParser/Host.h"
#include "llvm/TargetParser/Triple.h"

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

/* Runs Clang on args[1..]; args[0] is the name it goes by. */
static int run_clang(const char *exe, std::vector<std::string> &args) {
    mark_children_as_linker();
    std::vector<char *> ptrs;
    for (std::string &a : args) ptrs.push_back(&a[0]);
    ptrs.push_back(nullptr);
    return clang_main(static_cast<int>(args.size()), ptrs.data(), {exe, TOOLCHAIN_CLANG, true});
}

#ifdef __linux__
/* <major> * 1000 + <minor> of the glibc whose headers are in dir, or 0. */
static int glibc_version(const std::string &dir) {
    auto file = llvm::MemoryBuffer::getFile(dir + "/features.h");
    if (!file) return 0;
    int major = 0, minor = 0;
    std::istringstream in((*file)->getBuffer().str());
    for (std::string line; std::getline(in, line);) {
        std::sscanf(line.c_str(), " # define __GLIBC__ %d", &major);
        std::sscanf(line.c_str(), " # define __GLIBC_MINOR__ %d", &minor);
    }
    return major * 1000 + minor;
}

/* Can programs be built with this machine's glibc? That takes its headers and
 * startup files (libc6-dev, glibc-devel), and a glibc no older than the one
 * coil's own libraries for it were built with. */
static bool glibc_available(const std::string &lib, const std::string &arch) {
    std::string target = arch + "-linux-gnu";
    auto built = llvm::MemoryBuffer::getFile(lib + "/" + target + "/glibc-version");
    if (!built) return false;
    int need = std::atoi((*built)->getBuffer().str().c_str());
    int have = glibc_version("/usr/include");
    if (have == 0) have = glibc_version("/usr/include/" + target);
    if (have < need || have == 0) return false;
    for (const std::string &dir : {"/usr/lib/" + target, std::string("/usr/lib64"), std::string("/usr/lib"), "/lib/" + target})
        if (llvm::sys::fs::exists(dir + "/crt1.o") || llvm::sys::fs::exists(dir + "/Scrt1.o")) return true;
    return false;
}
#endif

/* Clang's options for compiling and linking with what is in coil's lib/.
 * Returns false, with a message, if $COIL_LIBC can't be used. */
static bool target_options(const char *argv0, bool cxx, std::vector<std::string> &o) {
    std::string exe = llvm::sys::fs::getMainExecutable(argv0, reinterpret_cast<void *>(&toolchain_main));
    std::string lib = (llvm::sys::path::parent_path(llvm::sys::path::parent_path(exe)) + "/lib").str();
    o.insert(o.end(), {
        "--no-default-config", /* ignore clang.cfg files */
        "--start-no-unused-arguments", /* some are only for compiling or only for linking */
        "-resource-dir=" + lib + "/clang",
        "-fuse-ld=lld",
        "--ld-path=" + exe,
    });
    if (cxx) o.push_back("--driver-mode=g++");
#ifdef __APPLE__
    /* Apple's SDK has the headers and libraries. */
    if (!std::getenv("SDKROOT")) {
        std::string sdk;
        if (FILE *p = popen("xcrun --show-sdk-path", "r")) {
            for (int c; (c = std::fgetc(p)) != EOF && c != '\n';) sdk += static_cast<char>(c);
            pclose(p);
        }
        if (!sdk.empty()) o.insert(o.end(), {"-isysroot", sdk});
    }
#else
    std::string arch = llvm::Triple(llvm::sys::getDefaultTargetTriple()).getArchName().str();
    std::string target;
#ifdef _WIN32
    /* UCRT, part of Windows 10 and later; everything else is linked statically. */
    target = arch + "-w64-mingw32";
    o.insert(o.end(), {"--sysroot=" + lib + "/" + target, "-static"});
#else
    const char *env = std::getenv("COIL_LIBC");
    std::string libc = env ? env : "";
    if (!libc.empty() && libc != "glibc" && libc != "musl") {
        print_tag(stderr, TAG_ERROR);
        std::fprintf(stderr, "COIL_LIBC is '%s'; use glibc or musl\n", env);
        return false;
    }
    bool glibc = libc != "musl" && glibc_available(lib, arch);
    if (libc == "glibc" && !glibc) {
        print_tag(stderr, TAG_ERROR);
        std::fprintf(stderr, "COIL_LIBC is glibc, but this machine's glibc headers are missing or too old\n");
        return false;
    }
    if (glibc) {
        /* The machine's glibc, shared; libc++ and the rest are ours, static. */
        target = arch + "-linux-gnu";
        o.insert(o.end(), {"-pie", "-static-libgcc", "-L" + lib + "/" + target + "/lib"});
    } else {
        /* Static programs, which run on any distribution. */
        target = arch + "-linux-musl";
        o.insert(o.end(), {
            "--sysroot=" + lib + "/" + target,
            "-static-pie",
            /* musl's threads get 128 KB of stack unless the program asks for
             * more. 8 MB is the most it allows, and glibc's usual size. */
            "-Wl,-z,stack-size=8388608",
        });
    }
#endif
    o.insert(o.end(), {
        "--target=" + target,
        "--rtlib=compiler-rt",
        "--unwindlib=libunwind",
        "-ffunction-sections",
        "-fdata-sections",
        "-Wl,--gc-sections",
    });
    if (cxx) {
        o.push_back("-stdlib=libc++");
        /* Otherwise Clang looks beside bin/ first, e.g. in /usr/local/include. */
        o.push_back("-stdlib++-isystem" + lib + "/" + target + "/include/c++/v1");
    }
#endif
    o.push_back("--end-no-unused-arguments");
    return true;
}

bool toolchain_main(int argc, char **argv, int *code) {
    /* First: Clang's own children have COIL_AS_LINKER set too. */
    if (argc >= 2 && std::strcmp(argv[1], TOOLCHAIN_CLANG) == 0) {
        llvm::InitLLVM init(argc, argv);
        std::vector<std::string> args(argv + 1, argv + argc);
        *code = run_clang(argv[0], args);
        return true;
    }
    bool cxx = argc >= 2 && std::strcmp(argv[1], TOOLCHAIN_CXX) == 0;
    if (cxx || (argc >= 2 && std::strcmp(argv[1], TOOLCHAIN_CC) == 0)) {
        llvm::InitLLVM init(argc, argv);
        std::vector<std::string> args = {TOOLCHAIN_CLANG};
        if (!target_options(argv[0], cxx, args)) {
            *code = 1;
            return true;
        }
        args.insert(args.end(), argv + 2, argv + argc);
        *code = run_clang(argv[0], args);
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

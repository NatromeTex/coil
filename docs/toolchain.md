# Bundled Toolchain — Clang & LLD inside `coil`

**Status: steps 1–3 complete (2026-12-13), and the native Windows build of step 5. Open:
`coil build --target` (4), CI and release packages (5), macOS is untested.**

**Goal.** `coil build` needs no system compiler: every release of `coil` compiles with the
Clang, linker, C++ library and libc it was shipped with, and can target other platforms.

| Step | What |
| --- | --- |
| 1 | Pin, fetch and build LLVM under `vendor/` |
| 2 | Link Clang and LLD into `coil`, still using the system's headers and libraries |
| 3 | Linux programs: libc++, with glibc or musl. Tested in a root directory without GCC or any system headers |
| 4 | `coil build --target`: Windows programs from Linux, and the reverse |
| 5 | `setup.sh` / `setup.bat`; native Windows and macOS builds of `coil`; CI, release packages |

## Decisions (2026-12-12)

- **Coil still generates C++.** The runtime is C++ templates, so emitting LLVM IR directly
  would mean rewriting it.
- **Clang and LLD are linked into `coil`**, which runs itself as a hidden subcommand to
  compile and link. A Clang crash can't take the driver down. Headers and target
  libraries stay on disk beside the binary.
- **`CXX` stays** as an override, along with a slim `coil` built without LLVM, for quick
  compiler work and sanitizer builds.
- **Linux programs use the machine's glibc if they can, else the bundled musl**
  (2026-12-13; until then musl was to be the default). glibc is faster; musl needs nothing
  installed. glibc itself isn't bundled: it is LGPL, and linking it statically would put
  conditions on everyone who distributes a Coil program.
- **Windows programs use UCRT**, which every Windows 10 and 11 has. There is no musl for
  Windows.
- **macOS programs are built on a Mac**, because Apple's SDK can't be redistributed.
- **Pin files, not git submodules.** Coil's repository uses SHA-256 object ids, and git
  can't record a commit of a SHA-1 repository (LLVM's) in one.

## Vendored sources

| File | Role |
| --- | --- |
| `setup.sh`, `setup.bat` | Everything below, then `make LLVM=1`. `setup.bat` runs `setup.sh` with Git for Windows' Bash |
| `vendor/llvm.pin`, `vendor/musl.pin` | Repository, tag and commit. musl is pinned on its master branch: 1.2.6, the latest release, lacks later fixes for memory errors |
| `vendor/llvm.sparse` | The parts of LLVM that are checked out |
| `vendor/fetch.sh` | Fetches the pinned commits into `vendor/llvm` (about 400 MB) and `vendor/musl`, both git-ignored |
| `vendor/windows-tools.pin`, `.sh` | Windows only: downloads llvm-mingw (compiler, make, Python, UCRT headers and libraries), ninja and, if missing, cmake, and checks their SHA-256 |
| `vendor/patches/{llvm,musl}/*.patch` | Local changes, applied in name order to a copy at build time. None yet |
| `vendor/build-llvm.sh` | Builds LLVM, Clang and LLD |
| `vendor/build-targets.sh` | Puts together `lib/`. On Linux it builds musl, then compiler-rt's builtins, libunwind, libc++abi and libc++ for musl and, if its headers are there, glibc, in a few minutes. On Windows these come from llvm-mingw |

Everything is built in `~/.cache/coil/llvm` (`COIL_LLVM_DIR` overrides), and only when its
inputs change. Building LLVM needs CMake 3.20+ (LLVM 24 will need 3.31), Ninja, Python 3 and
a C++17 compiler.
Clang's largest files need over 1.1 GB of memory each, so the script limits parallel jobs
by available memory.

## The bundled build

`make LLVM=1` links Clang and LLD into `bin/coil` (127 MB) and copies the headers and
libraries for programs to `lib/` (60 MB on Linux, 180 MB on Windows: Clang's headers and builtins in
`lib/clang`, one directory per target such as `lib/x86_64-linux-musl`, and the licenses).
An installation is `bin/coil`, `lib/` and `runtime/`, and can be moved.
Plain `make` gives the slim `coil` (316 KB), which uses `g++`; it is also the one to use
with `DEBUG=1`, as the LLVM libraries are built without sanitizers.

`compiler/src/toolchain.cpp` is the only C++ file. `coil` runs itself to use the tools:

```
coil build -> coil c++ <args> -> coil clang -cc1 <args>   (compile)
                              -> coil <linker args>       (link)
```

Clang starts the linker with nothing but its arguments, so the Clang process sets
`COIL_AS_LINKER` to tell that `coil` what it is. `clang_main` and `lld_main` come from
`libcoilTools.a`, which `build-llvm.sh` makes from the objects of LLVM's own `clang` and
`lld` programs. `coil c++` and `coil cc` are Clang with the options for `lib/`;
`coil clang` is Clang without them. All three can be used directly.

## Linux programs

`coil` looks for a C library each time it compiles (`glibc_available` in `toolchain.cpp`):

| | glibc | musl |
| --- | --- | --- |
| Used when | `features.h` and `crt1.o` are installed, and glibc isn't older than the one `lib/` was built with | otherwise, or with `COIL_LIBC=musl` |
| Linking | glibc shared; libc++ and the rest static | all static (`-static-pie`) |
| Runs on | distributions with the same glibc or newer | any, even an empty root directory |

- musl's threads get 128 KB of stack by default, which deep recursion in a request handler
  would overflow. Programs ask for 8 MB with `-z stack-size`.
- `bin/coil` itself is linked against the build machine's glibc.

## Windows programs

One `.exe` that needs only Windows' own DLLs. `coil.exe` uses UTF-8 for paths
(`compiler/coil.manifest`). Windows can't replace a process, so `coil run` waits for the
program, passes Ctrl+C on, and exits with its code.

To run the tests there, in Git Bash: `. vendor/common.sh; COIL=bin/coil.exe bash tests/run.sh`.
Shutdown is not tested, as there is no `SIGTERM` to send.

## musl's allocator

musl's allocator is slow, and gets slower with more threads. Measured on 2026-12-13,
12 cores, under WSL:

| | glibc, g++ | musl, libc++ |
| --- | --- | --- |
| Allocations per second, 1 thread | 35.8 M | 15.5 M |
| Allocations per second, 8 threads | 127.3 M | 1.5 M |
| `tests/run/web_json`, `POST /person` (one object) | 13,200 req/s | 11,600 req/s |
| `tests/run/web_json`, `POST /people` (200 objects) | 1,017 req/s | 435 req/s |
| Peak memory, same web test | 5.2 MB | 1.8 MB |

The allocator is the cause: with a simple free list in front of it, `/people` reaches
946 req/s. With glibc as the default this only affects programs built with musl. The web
server uses one thread, so the collapse under threads doesn't affect it yet. If it starts to
matter, musl's allocator can be replaced (mimalloc is a candidate).

Generated code has to be free of warnings in both g++ and Clang (`-Wall -Wextra -Wpedantic`):
run `make test`, `make test LLVM=1` and `COIL_LIBC=musl make test LLVM=1`.

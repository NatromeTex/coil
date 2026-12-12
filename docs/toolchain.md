# Bundled Toolchain — Clang & LLD inside `coil`

**Status: steps 1 and 2 complete (2026-12-12); steps 3–5 planned.** Until step 3, building
Coil projects still needs the system's C and C++ headers and libraries.

**Goal.** `coil build` needs no system compiler: every release of `coil` compiles with the
Clang, linker, C++ library and libc it was shipped with, and can target other platforms.

| Step | What |
| --- | --- |
| 1 | Pin, fetch and build LLVM under `vendor/` |
| 2 | Link Clang and LLD into `coil`, still using the system's headers and libraries |
| 3 | Linux target: libc++ and musl. Tested in a container without GCC |
| 4 | Windows target: libc++ and mingw-w64. `coil build --target` |
| 5 | Native Windows and macOS builds of `coil`, CI, release packages |

## Decisions (2026-12-12)

- **Coil still generates C++.** The runtime is C++ templates, so emitting LLVM IR directly
  would mean rewriting it.
- **Clang and LLD are linked into `coil`**, which runs itself as a hidden subcommand to
  compile and link. A Clang crash can't take the driver down. Headers and target
  libraries stay on disk beside the binary.
- **`CXX` stays** as an override, along with a slim `coil` built without LLVM, for quick
  compiler work and sanitizer builds.
- **Linux programs are static musl binaries** by default, so they run on any
  distribution. musl's allocator is slow under threads: benchmark it in step 3.
- **macOS programs are built on a Mac**, because Apple's SDK can't be redistributed.
- **Pin files, not git submodules.** Coil's repository uses SHA-256 object ids, and git
  can't record a commit of a SHA-1 repository (LLVM's) in one.

## Vendored sources

| File | Role |
| --- | --- |
| `vendor/llvm.pin` | Repository, tag and commit |
| `vendor/llvm.sparse` | The parts that are checked out |
| `vendor/setup.sh`, `vendor/setup.bat` | Fetch the pinned commit into `vendor/llvm` (git-ignored, about 400 MB). Linux/macOS and Windows; keep them in step |
| `vendor/patches/llvm/*.patch` | Local changes, applied in name order to a copy at build time. None yet |
| `vendor/build-llvm.sh` | `make llvm`: builds into `~/.cache/coil/llvm` (`COIL_LLVM_DIR` overrides) |

```sh
wsl bash vendor/setup.sh   # or vendor\setup.bat on Windows
wsl make llvm         # once, and after the pin, patches or build options change
```

`make llvm` needs CMake 3.20+ (LLVM 24 will need 3.31), Ninja, Python 3 and a C++17 compiler. It does nothing if
the installed build is up to date.
Clang's largest files need over 1.1 GB of memory each, so the script limits parallel jobs
by available memory.

## The bundled build

`make LLVM=1` links Clang and LLD into `bin/coil` (127 MB) and copies Clang's own headers
to `lib/clang`. An installation is `bin/coil`, `lib/` and `runtime/`, and can be moved.
Plain `make` gives the slim `coil` (316 KB), which uses `g++`; it is also the one to use
with `DEBUG=1`, as the LLVM libraries are built without sanitizers.

`compiler/src/toolchain.cpp` is the only C++ file. `coil` runs itself to use the tools:

```
coil build -> coil clang <args> -> coil clang -cc1 <args>   (compile)
                                -> coil <linker args>       (link)
```

Clang starts the linker with nothing but its arguments, so the Clang process sets
`COIL_AS_LINKER` to tell that `coil` what it is. `clang_main` and `lld_main` come from
`libcoilTools.a`, which `build-llvm.sh` makes from the objects of LLVM's own `clang` and
`lld` programs. `coil clang` can be used directly, for debugging.

Generated code has to be free of warnings in both g++ and Clang (`-Wall -Wextra -Wpedantic`):
run `make test` and `make test LLVM=1`.

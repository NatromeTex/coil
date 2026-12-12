# Coil: A framework for backend development in C++

[![My Skills](https://skillicons.dev/icons?i=cpp,linux,windows)](https://skillicons.dev) <br>

## Contents
- [About](#about)
- [Features](#features)
- [Development](#development)
- [Updating](#updating)
- [Installation](#installation)
- [Documentation](#documentation) 

> Why run virtualisation and garbage collectors when you can whisper to the metal?

## About
`Coil` is a Backend development framework and utility library that gets its inspiration from the spring framework while writing and compiling to a native executable. <br>
It allows you to write annotated C++ code while statically linking methods and providing common backend development utilities.

## Features

- Use C++ to write native backend programs.
- Pre-processors convert annotated code into native programs
- A robust collection of backend utilities so you don't have to implement them yourself.
- Comes with its own Clang, linker and C++ library: no C++ compiler to install

## Installation
There are no release packages yet. Clone the repository and run one script:

| Platform | Run | Needs |
| --- | --- | --- |
| Windows 10/11 (x86_64) | `setup.bat` | Git for Windows; the script downloads the rest into `~/.cache/coil` |
| Linux, WSL | `./setup.sh` | git, cmake, ninja, python3, make, gcc and g++; the script says how to install what is missing |
| macOS (untested) | `./setup.sh` | Xcode's command line tools, cmake, ninja |

The first run compiles LLVM: about 40 minutes on 12 cores, longer on smaller machines. The result is `bin/coil`, with Clang
built in. It needs `lib/` and `runtime/` beside `bin/`, and no C++ compiler. Add `bin/` to
`PATH`, then in a project directory:

```sh
coil run      # build and run, like mvn spring-boot:run
coil build    # build/<name>
```

On Linux programs use the machine's glibc if its headers are installed (`libc6-dev`,
`glibc-devel`), and otherwise the musl that comes with `coil`, which gives static programs.
`COIL_LIBC=musl` or `COIL_LIBC=glibc` chooses. On Windows they use UCRT, which is part of Windows.

## Updating
Pull the latest sources and run the script again.

## Development
The compiler is written in C17. `make` builds it without Clang, in seconds; that `coil` uses
`g++` (or `$CXX`) and is the one for working on the compiler itself.

```sh
wsl make              # release build -> bin/coil
wsl make LLVM=1       # the same with Clang, LLD and the target libraries: see docs/toolchain.md
wsl make DEBUG=1      # debug build with ASan/UBSan
wsl make test         # lexer/parser/sema goldens, codegen golden, run tests (needs g++)
wsl -u root bash tests/data/setup-servers.sh   # once: local PostgreSQL/MySQL for the coil.data tests
wsl ./bin/coil run examples/01_basics     # build to examples/01_basics/build/ and run
wsl ./bin/coil check examples/02_modules   # type-check only
wsl ./bin/coil build examples/00_hello --emit-cpp   # just write the generated C++
wsl ./bin/coil lex examples/00_hello/src/hello/Hello.cl
wsl ./bin/coil parse examples/00_hello/src/hello/Hello.cl
```

Roadmap: see `docs/phase-0.md` (lexer), `docs/phase-1.md` (parser), `docs/phase-2.md` (sema, C++ codegen, runtime), `docs/phase-3.md` (objects, generics, `coil.util`) `docs/phase-4.md` (`coil.boot`: applications, lifecycle, configuration), `docs/phase-5.md` (components, DI, `coil.web`), `docs/phase-6.md` (interfaces, inheritance, `Object`, generics, lambdas) and `docs/phase-7.md` (`coil.data`: database drivers, JDBC, repositories). `examples/` is a ladder of apps (`00_hello` → `example_coil_app`),
and each phase targets the next rung.

The bundled toolchain is described in `docs/toolchain.md`.

## Documentation
There is no user guide yet. The documents in `docs/` describe each phase: its features, behaviour and what is still missing.

## License

This project is licensed under Apache v2.0.

See the full text in LICENSE
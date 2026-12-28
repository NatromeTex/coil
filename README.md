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
`PATH`, then:

```sh
coil init my-service --web   # a new project, in a new git repository
cd my-service
coil run      # build and run, like mvn spring-boot:run
coil test     # run the tests in test/, like mvn test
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
wsl make LLVM=1       # the same with Clang, LLD and the target libraries: see docs/internals.md
wsl make DEBUG=1      # debug build with ASan/UBSan
wsl make test         # lexer/parser/sema goldens, codegen golden, run tests (needs g++)
wsl -u root bash tests/data/setup-servers.sh   # once: local PostgreSQL/MySQL for the coil.data tests
wsl ./bin/coil run examples/01_basics     # build to examples/01_basics/build/ and run
wsl ./bin/coil check examples/02_modules   # type-check only
wsl ./bin/coil build examples/00_hello --emit-cpp   # just write the generated C++
wsl ./bin/coil lex examples/00_hello/src/hello/Hello.cl
wsl ./bin/coil parse examples/00_hello/src/hello/Hello.cl
```

The examples go from `examples/00_hello` to `examples/example_coil_app`. The compiler, the bundled
toolchain and the tests are described in [docs/internals.md](docs/internals.md).

## Documentation
Start at [docs/Docs.md](docs/Docs.md). It links to:

- [Getting started](docs/getting-started.md): a first program and a small REST service
- [Coming from Java and Spring](docs/coming-from-spring.md): what differs and what is missing
- Reference: [language](docs/language.md), [standard library](docs/standard-library.md), [applications](docs/applications.md), [web](docs/web.md), [projects and the `coil` command](docs/cli.md)

## License

This project is licensed under Apache v2.0.

See the full text in LICENSE
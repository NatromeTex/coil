# Coil: A framework for backend development in C++

[![My Skills](https://skillicons.dev/icons?i=cpp,linux,windows)](https://skillicons.dev) <br>

## Contents
- [About](#about)
- [Features](#features)
- [Development](#Development)
- [Updating](#updating)
- [Installation](#Installation)
- [Documentation](#documentation) 

> Why run virtualisation and garbage collectors when you can whisper to the metal?

## About
`Coil` is a Backend development framework and utility library that gets its inspiration from the spring framework while writing and compiling to a native executable. <br>
It allows you to write annotated C++ code while statically linking methods and providing common backend development utilities.

## Features

- Use C++ to write native backend programs.
- Pre-processors convert annotated code into native programs
- A robust collection of backend utilities so you don't have to implement them yourself.
- Backed by `gcc`

## Installation

## Updating

## Development
The compiler is written in C17 and, for now, builds under WSL/Linux with `gcc` and `make`
(a native Windows build is planned).

```sh
wsl make              # release build -> bin/coil
wsl make DEBUG=1      # debug build with ASan/UBSan
wsl make test         # lexer/parser golden tests, diagnostics tests, example smoke tests
wsl ./bin/coil build examples/00_hello
wsl ./bin/coil lex examples/00_hello/src/hello/Hello.cl
wsl ./bin/coil parse examples/00_hello/src/hello/Hello.cl
```

Roadmap: see `docs/phase-0.md` (lexer) and `docs/phase-1.md` (parser). `examples/` is a ladder of apps (`00_hello` → `example_coil_app`),
and each phase targets the next rung.

## Documentation
Refer `Docs.md` for complete documentation about this project

## License

This project is licensed under Apache v2.0.

See the full text in LICENSE
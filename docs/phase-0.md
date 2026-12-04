# Phase 0 — Toolchain & Lexer Foundation

**Status: complete (2026-12-05).** `wsl make test`: 23/23 passing in both the release
and `DEBUG=1` (ASan/UBSan) builds. All six example apps lex cleanly.

Goal: a correctly built `coil` compiler binary (C17) that can find a project's `.cl`
sources, report diagnostics with file:line:col, and tokenize every example app.
No parsing, semantics, codegen or runtime yet.

**Build environment:** WSL (Linux gcc/make) for now. A native Windows C++ build
comes later, so keep code portable but don't add MinGW/`.exe` handling yet.

**Example ladder** (`examples/`). Each later phase makes the next rung compile and run:
`00_hello` → `01_basics` → `02_modules` → `03_generics` → `04_boot` → `example_coil_app`.

## Starting state (before Phase 0)

- `compiler/src/main.c` only prints "Coil app initialised".
- `Makefile` passes `compiler/src/main.c` twice and has no `clean`/`test` targets.
- `compiler/include/` and `runtime/` are empty. Repo has no commits yet.

## Work items

1. **Build system**
   - Fix the duplicate source in the `Makefile`; compile every `compiler/src/*.c`
     with object files in `build/`.
   - Flags: `-std=c17 -Wall -Wextra -Wpedantic -Werror`; a `DEBUG=1` mode with
     `-g -O0 -fsanitize=address,undefined` (where gcc supports it).
   - Targets: `all` (default), `clean`, `test`. Run via `wsl make`.
   - Add a `.gitignore` for `build/` and `bin/`.

2. **Compiler layout** (`compiler/include/coil/*.h`, `compiler/src/*.c`)
   - `common`: arena allocator, string view, growable array.
   - `source`: load a file into memory, map byte offset → line/col.
   - `diag`: errors/warnings as `file:line:col: error: msg` plus a source line
     with a caret; error count drives the exit code.
   - `token` / `lexer`: described below.
   - `driver` / `main`: CLI.

3. **CLI**
   - `coil --version`, `coil --help`.
   - `coil lex <file.cl>...` prints one token per line (`line:col KIND 'text'`).
     This is the debug and test hook.
   - `coil build <project-dir>` finds `src/**/*.cl` recursively and lexes them all.
     For now it reports diagnostics only; later phases add parse, check and emit.

4. **Lexer**. It must cover everything the example app uses.
   - Keywords: `entry module import public private protected class static final
     void return new if else while for true false null`.
   - Builtin type names (`Int Float Double String Char`) lex as ordinary
     identifiers. Sema resolves them later as implicit builtins.
   - Identifiers; integer, float, string and char literals with escapes.
   - Annotations: the `@` token comes before an identifier, so `@Logger` becomes `AT IDENT`.
   - Punctuation/operators: `. , ; ( ) { } [ ] < > = == != <= >= + - * / % ! && ||`.
     `<` and `>` stay single-character tokens so `List<List<String>>` parses later.
   - `//` and `/* */` comments are skipped. An unterminated string or comment is a
     diagnostic, not a crash.
   - `X.class` lexes as `IDENT DOT KW_CLASS`. The parser handles it.

5. **Tests**
   - `tests/lexer/*.cl` with golden `*.tokens` files; `make test` runs
     `coil lex` and diffs the output.
   - Smoke test: `coil build examples/<app>` exits 0 for every example app.
   - Negative cases: unterminated string, stray character, unterminated block comment.

## Exit criteria

- `wsl make` builds warning-free with gcc.
- `coil build` tokenizes every `.cl` file in all six example apps with no errors.
- `make test` passes, and the negative tests produce the expected diagnostics.

## Out of scope (Phase 1+)

Parser/AST, `application.toml` loading, sema (imports, `@Logger` implicit `log`,
builtins, generics), C++ codegen (main wrapper, route handlers), runtime library.

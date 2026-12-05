# Phase 1 — Parser & Syntax Tree

**Status: complete (2026-12-05).** `wsl make test`: 42/42 passing in both the release
and `DEBUG=1` (ASan/UBSan) builds. All six example apps parse cleanly. 400 mutated
inputs (shuffled, truncated, lines dropped) under ASan gave no crashes or hangs.

Goal: turn the token stream into a syntax tree for every rung of the example ladder,
with good syntax errors and recovery. No name resolution, type checking or codegen yet.

## What was built

- `compiler/include/coil/ast.h`, `compiler/src/ast.c`
  - The tree: `CompilationUnit` → header (`entry`/`module`), imports, classes →
    members (fields, methods) → statements → expressions.
  - Nodes live in the arena; names and literals are views into the source text.
    Literals keep their raw lexeme (escapes are decoded later).
  - `ast_dump` prints one node per line with `@line:col`.
- `compiler/include/coil/parser.h`, `compiler/src/parser.c`
  - Hand-written recursive descent; binary operators use precedence climbing.
- CLI:
  - `coil parse <file.cl>...` dumps the tree.
  - `coil build` now lexes and parses every `src/**/*.cl` file.

## Grammar covered

```
unit       := [('entry' | 'module') qualname ';'] import* class*
import     := 'import' qualname ';'
class      := prefix 'class' IDENT '{' member* '}'
prefix     := (annotation | 'public' | 'private' | 'protected' | 'static' | 'final')*
annotation := '@' qualname ['(' [expr | IDENT '=' expr (',' IDENT '=' expr)*] ')']
member     := prefix ('void' | type) IDENT ( '(' params ')' block | ['=' expr] ';' )
param      := annotation* ['final'] type IDENT
type       := qualname ['<' type (',' type)* '>']
stmt       := block | if | while | for | 'return' [expr] ';'
            | ['final'] type IDENT ['=' expr] ';' | expr ';'
expr       := assignment (right-assoc) > || > && > == != > < > <= >= > + - > * / % > ! -
            > postfix: .name  .class  (args)  [index] > literal | name | (expr) | new type(args)
```

- **Declarations vs expressions.** `Type name` is told apart from an expression by
  token lookahead, so `List<List<String>> x` is a declaration while `a < b` stays a
  comparison.
- **Statement expressions.** Only calls, assignments and `new` may be used as statements.
  Anything else (`a + b;`) is reported as "not a statement".

## Errors and recovery

- **Panic mode.** The first error in a construct is reported. The parser then skips to
  the next statement, member or top-level boundary, so one typo gives one error
  instead of a cascade.
- **Placement.** "expected ';'" points just after the previous token. A missing `}` at
  end of file is reported once.
- **Nesting limit.** Nesting depth is capped at 512, so a pathological input gives the
  error "nesting too deep" instead of a stack overflow.
- **Unsupported syntax.** These are reported as errors:
  - constructors
  - nested classes
  - `extends`/`implements`
  - `void` fields
  - `.class` on a non-name
  - an invalid assignment target
  - duplicate or conflicting modifiers
  - `import`/`entry`/`module` out of place

## Tests

- `tests/parser/*.cl`: valid input, checked against `.ast` goldens. Covers expressions,
  statements, declarations and an empty file.
- `tests/parser/errors/*.cl`: invalid input, checked against `.err` goldens (15 cases,
  including recovery and deep nesting).
- Smoke test: `coil build` exits 0 for every example app.

## Out of scope (Phase 2+, see phase-2.md)

These are the next steps toward making `00_hello` and `01_basics` compile and run:

- Loading `application.toml`.
- Sema:
  - check `entry`/`module` against the file path
  - resolve imports
  - implicit builtins
  - the `@Logger` → `log` member
  - static calls within the same class
  - types and `String + Int`
- C++ codegen and the `main` wrapper.
- The runtime library (logger first).

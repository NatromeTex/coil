# Phase 2 — Semantics, C++ Codegen & Runtime

**Status: complete (2026-12-05).** `wsl make test`: 74/74 passing in both the release
and `DEBUG=1` (ASan/UBSan) builds.

- `00_hello`, `01_basics` and `02_modules` build and run. Their generated C++ compiles
  with `-Wall -Wextra -Wpedantic -Werror`.
- The later rungs still parse but fail `check` with "not supported yet" errors. They
  need `coil.util.List`, `new` and `coil.boot`.

## Pipeline

```
coil run examples/01_basics
  application.toml → config   (compiler/src/config.c)
  src/**/*.cl      → lex, parse (Phase 0–1)
                   → sema     (compiler/src/sema.c)    checks and annotates the AST
                   → codegen  (compiler/src/codegen.c) one C++17 file:
                                build/gen/<name>.cpp
                   → g++ -std=<compiler.std> -O2 -I runtime/include
                                → build/<name>
                   → exec build/<name> [args after --]
```

### CLI

| Command | What it does |
| --- | --- |
| `coil check [dir]` | Parse and type-check only. |
| `coil build [dir] [--emit-cpp]` | Build the binary. `--emit-cpp` stops after writing the C++ file. |
| `coil run [dir] [-- args]` | Build quietly, then exec the binary. |

The binary name is `name` from `application.toml`, or the project directory's name.

### Environment

| Variable | Purpose |
| --- | --- |
| `CXX` | C++ compiler (default `g++`). |
| `COIL_CXXFLAGS` | Extra C++ compiler flags. The tests use `-Wall -Wextra -Wpedantic -Werror`. |
| `COIL_RUNTIME` | Runtime directory. Defaults to `<coil binary>/../runtime`. |

## application.toml

- **Compiler keys.** The compiler reads `name`, `version` and `[compiler] std`. `std`
  accepts `C++17`, `C++20` and `C++23`.
- **Unknown keys.** An unknown key at the root or in `[compiler]` gives a warning.
- **Application sections.** Other sections (`[server]`, `[database]`, …) belong to the
  application and are accepted without checks.
- **Supported values.** Strings, integers, booleans and single-line arrays.

## Language rules enforced by sema

### Files and packages

- **Package from the directory.** A file's package comes from its directory under
  `src/`.
- **Headers.** `entry a.b.C;` or `module a.b;` must match that package. A file with no
  header is an error.
- **Public class names.** A public class must live in a file with the same name.
- **Entry class.** There must be exactly one entry class. Its `main` is `void main()` or
  `Int main()`, either static or instance. An instance `main` runs on a fresh instance of
  the entry class.
- **Reserved package.** The `coil` package is reserved for the library.

### Names

- **Imports.** Imports resolve to project classes or library classes (only
  `coil.Logger` so far).
- **Lookup order.** A simple name is looked up as:
  1. local or parameter
  2. field of the current class
  3. imported class
  4. class in the same package
- **Unqualified static calls.** A class's own static methods can be called without a
  qualifier: `add(2, 3)`.
- **Static context.** A static method cannot use instance fields or call instance
  methods.

### Access

- `private` members are visible only in their own class.
- Members with no modifier or `protected` are visible within their package.
- `public` members are visible everywhere.
- A class that isn't public cannot be imported from another package.

### Builtin types

| Type | C++ type |
| --- | --- |
| `Int` | int64, wraps on overflow |
| `Float` | `float` |
| `Double` | `double` |
| `Boolean` | `bool` |
| `Char` | Unicode code point |
| `String` | `std::string`, value semantics |

- **Everything is nullable (Java-style).** Every variable, field, parameter and return
  value may be `null`, with no extra syntax. That lets code tell "absent" (an empty
  request field) from `0` or `""`.
  - Fields and locals without an initializer start as `null`.
  - `x == null` and `x != null` test for it. `==`/`!=` never throw: `null == null` is
    true, and `null` equals nothing else.
  - Concatenation and `log` arguments print `null` as `"null"`.
  - Using `null` as a value throws `NullPointerException` and ends the program with exit
    code 1. That covers arithmetic, comparisons, conditions and returning it from
    `Int main()`. The message quotes the source: `NullPointerException:
    'lookup("unknown")' is null`.
  - The literal `null` is rejected where it can never work, such as `null + 1` or
    `if (null)`.
- **Conversions.** Implicit widening: `Int → Float/Double` and `Float → Double`. A Double
  literal may initialise a `Float`.

### Operators

- **Concatenation.** `String + x` concatenates when `x` is any builtin type. Numbers are
  formatted like Java (`5.0`, `1.0E-7`).
- **Arithmetic.** `+ - * /` take numeric operands. `%` is `Int` only.
- **Division by zero.** Integer `/` or `%` by zero throws `ArithmeticException`, which
  ends the program with exit code 1.
- **Comparisons.**
  - `< > <= >=` compare numbers or `Char`s.
  - `== !=` compare numbers, `null`, or two values of the same type among `Boolean`,
    `Char` and `String`. String comparison is by value.
- **Logical.** `&& || !` take `Boolean`.

### Fields

- **Final fields.** `final` fields must be initialised, and nothing may assign to them
  afterwards. The same applies to `final` locals and parameters.
- **Instance initializers.** An instance field initializer cannot read a field declared
  after it.
- **Static initialization order.** Statics initialize in dependency order, not source
  order. A cycle between static initializers is an error.

### Methods, locals and flow

- **Returns.** A method that returns a value must return on every path. Returning a
  value from a `void` method is an error.
- **Unique local names.** Local variable names must be unique within a method.
- **Overloading.** Methods may be overloaded by parameter count and types, using Java's
  rules:
  - Only overloads that accept the arguments (after widening) are candidates.
  - The most specific candidate wins. If none is most specific, the call is ambiguous,
    e.g. `pick(Int, Double)` vs `pick(Double, Int)` called with `(1, 2)`, or `null`
    against `one(Int)`/`one(String)`.
  - Two methods with identical parameter types are an error, even if their return types
    differ.
  - In C++, overloads get distinct names (`show_ovl1`, `show_ovl2`, �), so C++ never
    re-resolves them.

### `@Logger`

`@Logger` (which needs `import coil.Logger;`) adds a private static `log` with `debug`,
`info`, `warn` and `error`.

These use SLF4J-style placeholders and take a variable number of arguments:
`log.info("{} of {} done", i, n)`.
- Each `{}` takes the next argument.
- A placeholder with no argument left stays as `{}`.
- Extra arguments are ignored.

Lines look like:

```
2026-12-05 14:03:07.123  INFO hello.Hello : message
```

They go to stdout and are flushed one line at a time.

### Not supported yet (clear errors)

- `new`
- `.class`
- indexing
- class-typed variables, fields and parameters (Phase 3: value semantics, where
  assignment copies)
- `main` with parameters
- annotations on members and parameters

## Generated C++

- **Namespaces.** User code lives in `::coil_user::<package>`, and every reference is
  fully qualified, so user names can't collide with `std` or the runtime.
- **Identifier escaping.** Identifiers that are C++ keywords or common libc macros get a
  trailing `_`.
- **One translation unit.** Output is a single file, in this order:
  1. forward declarations
  2. class definitions
  3. static field definitions, in dependency order
  4. constructors (instance field initializers)
  5. method definitions
  6. `main()`, which calls `coil::rt::run_main`

  `run_main` installs SIGINT/SIGTERM handlers and turns uncaught exceptions into exit
  code 1.
- **Storage.** Every variable, field, parameter and return value is stored as
  `::coil::Nullable<T>`. Expressions compute on plain `T`, and `.get("<source>")`
  unwraps a value, throwing `NullPointerException` on `null`.
- **Int arithmetic.** It goes through `coil::rt::iadd`/`isub`/`imul`/`idiv`/`irem`/`ineg`,
  so overflow wraps instead of being undefined behaviour.

The runtime is header-only for now: `runtime/include/coil/runtime.hpp`.

## Tests

| Location | What it covers |
| --- | --- |
| `tests/sema/errors/<case>/` | 19 small projects, checked against `<case>.err` goldens. Covers type errors, scoping, static context, access, finals, returns, packages, entry/main, duplicates, overloads (ambiguous, no match, duplicate signature), misuse of `null`, static cycles, unsupported features and TOML errors. |
| `tests/run/<case>/` | Programs run against `<case>.expected` (stdout with timestamps stripped, stderr, exit code). `semantics` covers wide-ranging behaviour, `nulls_overloads` covers null handling, overload resolution and log placeholders, `npe` covers NullPointerException, `panic` covers division by zero, and `exit_code` covers `Int main()`. |
| `tests/examples/*.expected` | Run goldens for rungs 00–02. |
| `tests/codegen/02_modules.cpp` | Golden for the generated C++. |

**Fuzzing:**
- **Sema.** 300 mutated programs under ASan gave no crashes.
- **Codegen.** 50 mutated programs that passed `check`, from `semantics` and
  `nulls_overloads`, all compiled warning-free.

## Next: Phase 3 (03_generics)

- `coil.util.List<T>`: `new`, `size`, `get`, `add`.
- Generic type arguments.
- `void main(Int argc, List<String> argv)`.
- Class-typed values with value semantics: `App second = first;` copies, and each copy
  is destroyed when its own scope ends. This needs `new` and constructors.

# Projects and the `coil` command

## Project layout

```
my-service/
├── application.toml        required
├── src/                    required: one directory per package
│   └── shop/
│       ├── ShopApp.cl      entry shop.ShopApp;
│       └── orders/
│           └── Order.cl    module shop.orders;
└── build/                  created by coil
    ├── my-service          the program (my-service.exe on Windows)
    └── gen/my-service.cpp  the generated C++
```

`coil init` creates this for you, with `build/` in `.gitignore`.

## Commands

Commands that take a directory use the current one if you leave it out.

| Command | What it does |
| --- | --- |
| `coil init [dir]` | [Creates a project](#coil-init) |
| `coil run [dir] [-- args]` | Builds and runs the project. Everything after `--` goes to the program |
| `coil build [dir]` | Builds `build/<name>` |
| `coil build [dir] --emit-cpp` | Stops after writing the generated C++ |
| `coil check [dir]` | Reports errors without building |
| `coil lex <file.cl>...` | Prints the tokens of each file (for work on the compiler) |
| `coil parse <file.cl>...` | Prints the syntax tree of each file (for work on the compiler) |
| `coil --help`, `coil --version` | |

To pass arguments to a project in the current directory, write `coil run -- args` or
`coil run . -- args`.

`coil` itself exits with 1 for errors in your code, and 2 for a wrong command line or a
directory that isn't a project. `coil run` exits with the program's own code.

Messages from `coil` start with `[ERROR]`, `[WARNING:]` or `[INFO]`, in colour in a terminal.
Set `NO_COLOR=1` to turn the colours off. Errors in your code start with their position
instead: `src/shop/ShopApp.cl:7:9: error: ...`.

### `coil init`

`coil init my-service` creates a project in `my-service/`, making the directory if there is
none. Without a directory it uses the current one.

```
my-service/
├── application.toml        name = "my-service", version = "0.1.0"
├── .gitignore              /build/
├── .git/
└── src/
    └── myservice/
        └── MyServiceApp.cl
```

| Option | Effect |
| --- | --- |
| `--web` | Starts with a web server on port 8080 that answers `GET /hello` |
| `--no-git`, `-ng` | Doesn't run `git init` |

- The names come from the directory's: the package is in lower case without punctuation, and
  the class ends in `App`. If a name has to change more than that, `coil init` warns you: a
  package can't start with a digit, for example, so `2048` gets the package `app2048`.
- A directory whose package would be a keyword, such as `class` or `new`, is refused.
- `git init` is also skipped inside an existing git repository. If git isn't installed, you get
  a warning and a project without a repository.
- Your files are never replaced. If the directory already has an `application.toml`, or `.cl`
  files under `src/`, `coil init` stops with an error. An existing `.gitignore` gets a line
  added.

## `application.toml`

The compiler reads these keys. All are optional.

| Key | Meaning | Default |
| --- | --- | --- |
| `name` | Name of the executable. Letters, digits, `.`, `_` and `-` | The directory's name |
| `version` | Your application's version, shown in the startup log | |
| `compiler.std` | C++ standard for the generated code: `C++17`, `C++20` or `C++23` | `C++17` |

Every other section holds your application's own settings, which are compiled into the
executable. [Configuration](applications.md#configuration) explains how to read and override
them.

```toml
name = "shop"
version = "1.2.0"

[server]
port = 8080

[shop]
currency = "EUR"
regions = ["eu", "us"]

[logs]
file = true
rotation = "daily"
retention = "30d"

[logging.level]
root = "INFO"
"shop.orders" = "DEBUG"

[compiler]
std = "C++17"
```

Coil reads a subset of TOML: strings, integers, floats, booleans, single-line arrays of
those, comments, and dotted or quoted keys. Inline tables, nested arrays, multi-line values
and dates are errors.

## Environment variables

These affect `coil`. For variables your program reads, see
[Configuration](applications.md#configuration).

| Variable | Purpose |
| --- | --- |
| `CXX` | Use this C++ compiler instead of the bundled Clang |
| `COIL_CXXFLAGS` | Extra flags for the C++ compiler, separated by spaces |
| `COIL_LIBC` | Linux: `glibc` or `musl` |
| `COIL_RUNTIME` | The runtime directory, if it isn't `../runtime` beside the `coil` binary |

## What the executable needs

| Built on | Needs |
| --- | --- |
| Windows | Nothing beyond Windows 10 or 11 |
| Linux with glibc's headers installed (`libc6-dev`, `glibc-devel`) | The same glibc version or newer |
| Linux without them, or with `COIL_LIBC=musl` | Nothing: the program is static and runs on any distribution |

musl programs are the easiest to deploy, for example in an empty container image. glibc
programs allocate memory faster, which shows in handlers that build many objects.

Coil builds programs only for the platform it runs on.

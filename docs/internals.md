# Compiler internals

For people working on Coil itself. To use Coil, start at [Docs.md](Docs.md).

- [How a build works](#how-a-build-works)
- [Generated code](#generated-code)
- [Working on the compiler](#working-on-the-compiler)
- [The bundled toolchain](#the-bundled-toolchain)
- [Database drivers](#database-drivers)
- [Design rules](#design-rules)

## How a build works

```
src/**/*.cl ─── lexer.c ── parser.c ── sema.c ──┐
application.toml ── config.c ───────────────────┴─ codegen.c ── build/gen/<name>.cpp ──┐
runtime/include/coil/*.hpp ────────────────────────────────────────────────────────────┴─ C++ compiler ── build/<name>
```

| Path | Contents |
| --- | --- |
| `compiler/src/` | The compiler, in C17. Only `toolchain.cpp`, which links Clang and LLD, is C++ |
| `runtime/include/coil/` | The runtime and standard library, as C++17 headers |
| `runtime/vendor/sqlite3/` | SQLite's source |
| `vendor/` | Scripts and pinned commits for the bundled toolchain |
| `tests/` | The test suite |
| `examples/` | Small programs, which the tests also use |

- **`sema.c`** does all checking: names, types, overloads, components, routes. It also
  declares the library's classes, as lists of signatures such as `"T set(Int, T)"`.
- **`codegen.c`** assumes a valid program and writes one C++ file. If the C++ compiler reports
  an error in it, that is a bug in `coil`.
- **`lsp.c`** is the language server, `coil lsp`: the protocol, the editor's unsaved files and
  the projects they are in. It asks **`ide.c`**, which knows no protocol, what is at a place.
  For completion, `ide.c` puts a placeholder name at the cursor, repairs the code around it
  until it parses, and has `sema.c` note what is in scope where it checks that name.
- **The runtime** implements the library classes that `sema.c` declares.

To add a library method, add its signature to the table in `sema.c`, implement it in the
runtime header, and cover it in `tests/run/`.

## Generated code

Look at it with `coil build --emit-cpp`. The main ideas:

- Your classes live in `::coil_user::<package>`, and every name is fully qualified, so they
  can't clash with `std` or the runtime. Generated helpers start with `coil_`.
- Every variable is a `::coil::Nullable<T>`. Reading one as a value calls
  `.get("<source text>")`, which raises `NullPointerException` with that text.
- A variable whose type can hold a subclass keeps its object on the heap and clones it when
  copied. Other objects are stored inline.
- Overloads get distinct names (`show_ovl1`), so that C++ never picks a different one.
- Generic classes and methods become templates. Calls state their type arguments.
- `Int` arithmetic goes through functions such as `coil::rt::iadd`, which wrap on overflow.
- Runtime errors are C++ exceptions of type `coil::Panic`, with the text `Type: message`. What
  Coil code throws is a `coil::rt::Thrown`, a `Panic` that holds the object or builtin value. A
  `try` becomes a `catch (...)` that tests each clause in turn. `coil::rt::Caught` turns a
  runtime error into an object of its exception class.
- The exception classes are Coil source, in `prelude.c`, and are compiled like your own. Only
  those a program names are generated, with their superclasses. An exception class that the
  runtime throws must be in the table there.
- Exception classes use virtual inheritance, so one with several superclasses has a single
  `Throwable`.
- `coil test` compiles `src/` and `test/` to one program, whose `main` runs the tests
  (`runtime/include/coil/test/`). A class that a test mocks gets a `coil_mock` member, which its
  methods ask first. Interfaces and abstract classes get a subclass, `X_coil_mock`. None of this is
  in what `coil build` generates.

## Working on the compiler

Plain `make` takes seconds. It builds a `coil` without Clang, which calls `g++` (or `$CXX`).

```sh
make              # bin/coil, using g++
make LLVM=1       # with Clang and LLD built in, as setup.sh does
make DEBUG=1      # with ASan and UBSan
make test         # build and run the tests
```

On Windows, run these in WSL, or natively in Git Bash after loading the tools that `setup.bat`
downloaded:

```sh
. vendor/common.sh
make LLVM=1
COIL=bin/coil.exe bash tests/run.sh
```

### Tests

`tests/run.sh` compares output with files in the repository.

| Directory | Checks |
| --- | --- |
| `tests/lexer`, `tests/parser` | Tokens, syntax trees and syntax errors |
| `tests/sema/errors/<case>/` | Small projects that must fail with the errors in `<case>.err` |
| `tests/ide/*.ide` | What the editor is told: a project, and queries with the cursor at `\|` |
| `tests/lsp/lsp.py` | The language server, over its pipes |
| `tests/ide/fuzz.py` | Broken code at every query; not part of `make test`. Run it after changing the parser or `sema.c`, with a `make DEBUG=1` build |
| `tests/codegen` | Generated C++ |
| `tests/run/<case>/` | Programs, with their output and exit code in `<case>.expected` |
| `tests/test/<case>/` | Projects for `coil test`, with its output in `<case>.expected` |
| `tests/examples` | The output of programs in `examples/` |
| `tests/data` | The database drivers and the schema tool. `run.sh` also runs `tests/run/repositories` on each server |

Next to `<case>.expected`, a run test can have `.args` (arguments), `.env` (environment
variables), `.http` (requests to send, with `PARALLEL` at the same time) and `.signal` (a signal to send).

```sh
ONLY=web bash tests/run.sh      # only run tests with "web" in their name
UPDATE=1 bash tests/run.sh      # accept the new output: review the diff
JOBS=4 bash tests/run.sh        # split the tests between 4 processes
```

Generated code must compile without warnings in both g++ and Clang, so check changes to
`codegen.c` and the runtime with `make test`, `make test LLVM=1` and
`COIL_LIBC=musl make test LLVM=1`. Shutdown isn't tested on Windows, which has no `SIGTERM`.

The driver tests always run on SQLite. They use PostgreSQL and MySQL if those listen on
`127.0.0.1`, and print `SKIP` otherwise. `sudo bash tests/data/setup-servers.sh` sets both up
on Ubuntu. `COIL_TEST_PG_URL` and `COIL_TEST_MYSQL_URL` select other servers.

## The bundled toolchain

`make LLVM=1` links Clang and LLD into `coil`, so that users need no C++ compiler. An
installation is `bin/coil`, `lib/` (headers and libraries for programs) and `runtime/`. It can
be moved as long as the three stay together.

### Building it

`setup.sh` runs these steps, and each does nothing if its inputs haven't changed. `setup.bat`
runs `setup.sh` with Git for Windows' Bash.

| Step | Does |
| --- | --- |
| `vendor/windows-tools.sh` | Windows only: downloads llvm-mingw, ninja and, if missing, cmake |
| `vendor/fetch.sh` | Fetches LLVM and musl at the commits in `vendor/*.pin`. `vendor/llvm.sparse` lists the parts of LLVM to check out |
| `vendor/build-llvm.sh` | Builds LLVM, Clang and LLD |
| `vendor/build-targets.sh` | Puts together `lib/` |
| `make LLVM=1` | Builds `bin/coil` and copies `lib/` |

Everything is built in `~/.cache/coil/llvm`, or `COIL_LLVM_DIR`. Local changes to LLVM or musl
go in `vendor/patches/<name>/*.patch`. Some of Clang's files need over 1.1 GB of memory to
compile, so the script limits parallel jobs by the memory available.

### How `coil` runs Clang

`coil` starts itself again to compile and link, so that a crash in Clang can't take it down:

```
coil build ── coil c++ <args> ─┬─ coil clang -cc1 <args>    compile
                               └─ coil <linker args>        link
```

`coil c++` and `coil cc` are Clang with the options for `lib/`, and `coil clang` is Clang
without them. You can use all three directly. Clang passes the linker only its arguments, so
the environment variable `COIL_AS_LINKER` tells that process what it is.

### C libraries

- **Linux** programs use glibc if its headers are installed and it isn't older than the one
  `lib/` was built with. Otherwise they use the bundled musl and are fully static.
- **Windows** programs use UCRT, which is part of Windows 10 and 11.
- musl's allocator is slow. In one test that returned 200 objects per request, the musl
  program handled 435 requests a second and the glibc one 1,017.
- musl gives threads a 128 KB stack by default, so Coil asks for 8 MB.

### Why it is built this way

- **Coil generates C++ rather than LLVM IR** because the runtime is made of C++ templates.
- **glibc isn't bundled.** It is LGPL, and linking it statically would put conditions on
  everyone who distributes a Coil program.
- **macOS programs can only be built on a Mac**, because Apple's SDK can't be redistributed.
- **LLVM and musl are pinned in files, not git submodules.** This repository uses SHA-256
  object ids, and git can't record a submodule from a SHA-1 repository in one.

## JSON

In programs with web handlers or JSON columns, and those that name `coil.json`, codegen gives each class a `coil_json` that writes its properties and a
`coil_json_read` that sets them. `json.c` finds them, in superclasses too, and applies the annotations. Classes in a hierarchy
also override `Poly::coil_json_any`, and `AnyOps` has a `json` entry, so that `write` in
`web/web.hpp` follows the object's own class.

`coil.json` is `json/mapper.hpp`, which a program includes only if it names one of its classes. It
reads and writes through `JsonParser`, `JsonWriter` and `read` of `web/web.hpp`. A `JsonNode` shares
its `JsonValue` tree with its copies, and copies it before a change.

## Database drivers

`runtime/include/coil/data/` holds drivers for SQLite, PostgreSQL and MySQL behind one C++
interface. `schema.hpp` there creates the tables of entities, `relations.hpp` loads, saves and
deletes entities with what they refer to, `store.hpp` runs the queries of repositories, and
`boot/database.hpp` connects an application.

- `DriverManager::getConnection(url, user, password)` takes JDBC URLs such as
  `jdbc:postgresql://localhost/shop` or `jdbc:sqlite::memory:`. Parameters are `?` on every
  database.
- The PostgreSQL and MySQL drivers speak the wire protocols themselves, so programs need no
  client library. They don't support TLS.
- SQLite is compiled from source, and also serves as the in-memory database. `coil build` keeps
  the object file in the user's cache directory, under a hash of the source and the compiler.
- Sema finds the entities (`fold_entity`, `scan_entities`). An `@Application`'s generated
  `coil_boot_context` passes their tables to `open_database`, before any component is created.
- `query.c` parses the names of repository methods and the parameters of `@Query`. Sema checks them
  against the entity (`fold_repository`). Codegen emits a `Mapping` for each entity and a class
  `X_coil_impl` for each repository, whose methods call a `Store`.
- `fold_table_indexes` checks the column names of `@UniqueConstraint` and `@Index` and makes their
  names, after the columns are known. Codegen adds them to the `TableDef`, and `Schema` adds those
  that the database's catalog doesn't have.
- Relations are checked after all entities (`fold_relations`). `Mapping::visit` tells a visitor
  each one. A load remembers the entities it came through (`Path`), which ends it.
- A `@Transactional` method's body is wrapped in `data::transactional`. Its component has a hidden
  field with the application's `data::Database`.
- Only programs that have entities, repositories or `@Transactional`, or set `database.url` in
  `application.toml`, include the drivers.
- `BurnBabyBurn` in `pool.hpp` is the connection pool. A thread reserves a place, then takes a
  connection if it needs one. `data::Database` in `session.hpp` holds each thread's connection and
  open transaction.
- Messages and SQLStates follow the JDBC driver of each database.

- An entity's columns are flat (`gather_columns`): inherited ones first, and those of `@Embedded`
  objects with the path to them. `Mapping::read` and `write` follow the paths.
- `hierarchy.hpp` has the SQL for entities that extend others. Queries read a hierarchy from a
  subselect that has the columns of all its classes and `dtype`, whatever the strategy, so `Store`
  needn't know. `Table<T>` loads, saves and deletes each object by its own class (`each_class`).
- `jdbc.hpp` is `JdbcTemplate`. Injecting one makes a program include the drivers.

## Files and response bodies

`io/io.hpp` is `coil.io`. Streams are handles to shared state with a mutex, over two small
interfaces, `Source::read` and `Sink::write`. Processes, uploads or sockets can supply others.
A handle's methods don't change the component that holds it, so they cause no lock.

A `Response` has a text body or a `Payload` (`web/web.hpp`): a file or a stream.

- A worker answers a request. A stream runs there, after the filters, and `BodySink` sends what it
  writes, as chunks for HTTP/1.1. Nothing is sent before its buffer fills, so until then an
  exception can still become an error response.
- A file response goes back to the server thread as headers and an open file, in the
  connection's queue of `Outgoing`. The server thread sends a piece at a time when the socket
  accepts it, and only then reads the connection's next request. The queue is meant for other
  output that the server sends by itself.
- `Filter`s and the security chain see the `Response` before it is sent. Code that wraps a
  handler must keep its `payload`; `keep_context` in `security/filterchain.hpp` also gives a
  stream the handler's `SecurityContext`.
- `tests/net/files.py` checks slow downloads, clients that leave and files over 4 GB.

## Request bodies and uploads

The server thread reads a small body whole before a worker gets the request. A multipart body,
or one over 64 KB (`Server::buffered_body`), is submitted after its head: `Server::Incoming` is
the `BodySource` that the worker reads from once `RequestData::load` is called, after the
filters. It sends `100 Continue` at the first read and applies the stall timeouts.

- Call `load()` or `try_load()` before using a request's body or form parameters.
- At most half the workers read bodies at once; the server thread queues the others.
- What a handler doesn't read is dropped by the server thread up to
  `server.tomcat.max-swallow-size`, and the connection is kept. Otherwise it closes after
  lingering, so that the client gets the response and not a reset.
- `web/multipart.hpp` has the chunk decoder, the multipart parser, the temporary files and
  `MultipartFile`. On Linux the files have no name (`O_TMPFILE`) and on Windows they are
  deleted on close, so a crash leaves none.
- `tests/net/multipart_test.cpp` splits the parser's input at every offset, and
  `tests/net/uploads.py` checks a running server. To run the latter with a sanitizer, build
  `tests/net/uploads` with `COIL_CXXFLAGS=-fsanitize=address CXX=g++` and set
  `UPLOADS_SANITIZED=1`, which skips the memory check.

## Processes and static folders

`lang/process.hpp` is `ProcessBuilder` and `Process`, `util/semaphore.hpp` is `Semaphore`.

- On Linux and macOS a child is made with `fork` and `execve`, with only async-signal-safe calls
  between them. It closes every descriptor above 2, whoever opened it, and reports a failed
  `execve` through a close-on-exec pipe. On Windows, `CreateProcessW` gets a handle list, so that
  only the three standard streams are inherited.
- A thread per process waits for its end. It owns the pipes while the process runs.
- The first start ignores `SIGPIPE`, as the JVM does. Children get it back.

`web/resources.hpp` has `ResourceHandlerRegistry` and turns a path into a file. `dispatch()` asks it
only when no route has the path. It matches the decoded segments that security rules see, refuses
those that could mean something else, and checks each name against the directory's own spelling.
`tests/net/static.py` attacks it; add a case there for any change.

## WebSockets

`web/websocket.hpp` has `coil.web.socket`; sema's `socket_defs` declare it, and a program that
names one of its classes includes the header. An application with `WebSocketConfigurer` beans
calls `socket::detail::install`, which adds a route per path (`Route::websocket`: a pattern,
without CORS). The handshake is that route's handler, so it goes through the filters.

- After the `101`, the connection is a `web::detail::Upgraded` that the server thread keeps. It
  is polled apart from the HTTP connections; on Linux through an epoll set, so that idle
  connections cost nothing per wake-up.
- The server thread reads and parses frames and writes what is queued. Complete messages and
  closing become events of the session, which workers run one at a time and in order. Callbacks
  are never made on the stack of `send` or `close`, which may hold a component's lock.
- Lock order: a session's mutex, then the server's `UpgradeHost`, then the workers.
- A handler or interceptor is shared between threads whether it is a bean or not, so
  `find_monitors` treats it as a component. A library parameter written `shared T` takes the
  bean itself rather than a copy.
- `tests/net/websocket.py` speaks the protocol over plain sockets. `WEBSOCKET_SANITIZED=1`
  drops its memory limit for runs under a sanitizer.

## TLS and OAuth2

`net/tls.hpp` is a TLS 1.3 client, `net/x509.hpp` checks certificates (on Windows with the system's
`crypt32`), and `net/http_client.hpp` sends requests. They use the ciphers and curves of `security/`,
and no other library. `tests/net/https.sh` runs them against OpenSSL's server, also with bad
certificates. `security/oauth2.hpp` has the login, discovery and remote JWK sets.

## Threads

The server thread in `web/web.hpp` reads requests and gives them to `web/workers.hpp`, whose
threads run the handlers. `boot/scheduling.hpp` runs `@Scheduled` methods and the timers of
`TaskScheduler`; `boot/tasks.hpp` has that class and the executor of `@Async`.

- A component is created once and shared, so a race on its fields would corrupt memory. Sema
  notes each field that a method changes (`note_change`). `find_monitors` marks the components
  that have one, and codegen starts all their methods with `rt::Locked` (`lang/monitor.hpp`).
- Components can't depend on each other in a circle, so threads lock them in the same order and
  can't deadlock. A component that can reach the database reserves a place in the pool before it
  locks (`reaches_database`), or a thread with the lock could wait for one that wants it.
- A lambda can run on another thread, outside its component's methods. Sema records the fields
  that can change which it uses (`note_state_use`), and codegen locks at the start of its body;
  an inner class's methods do the same for the objects around them.
- A thread that waits for a `CompletableFuture` lends its monitors to the thread that runs the
  task (`rt::Lending`). If the task still waits in the queue, it gets a thread of its own, as
  every pool thread may be waiting for what the caller holds.
- `boot/cron.h` is C and C++: sema checks cron expressions with the parser that runs them.
- Try changes with ThreadSanitizer: `COIL_CXXFLAGS=-fsanitize=thread CXX=g++ coil build`, on
  `tests/run/web_parallel`.

`web/client.hpp` is `RestClient` over `net/http_client.hpp`, which keeps idle connections per
origin (`tests/net/pool_test.cpp`).

## Design rules

1. A decision recorded in these docs wins, such as value objects or `run` not blocking.
2. Otherwise do what Java does for the language, and Spring Boot for the framework, including
   the wording of messages.
3. Report mistakes at compile time where Spring would report them at startup.

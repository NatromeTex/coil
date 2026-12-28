# Getting started

This page takes you from a fresh clone to a running REST service.

## Install

There are no release packages yet. Clone the repository and run one script:

| Platform | Run | Needs |
| --- | --- | --- |
| Windows 10/11 (x86_64) | `setup.bat` | Git for Windows |
| Linux, WSL | `./setup.sh` | git, cmake, ninja, python3, make, gcc, g++ |
| macOS (untested) | `./setup.sh` | Xcode's command line tools, cmake, ninja |

The first run compiles LLVM, which takes about 40 minutes on 12 cores. Later runs take
seconds. When it finishes, add the repository's `bin/` directory to your `PATH` and check:

```sh
coil --version
```

You don't need a C++ compiler to use Coil, because Clang is built in.

## Your first program

`coil init hello` creates a project like the one below, and `coil init hello --web` one with a
web server ([options](cli.md#coil-init)). To see what is in it, this page writes the files by
hand.

A project is a directory with an `application.toml` and a `src/` directory:

```
hello/
├── application.toml
└── src/
    └── hello/
        └── Hello.cl
```

`application.toml`:

```toml
version = "0.1.0"
```

`src/hello/Hello.cl`:

```java
// src/hello/Hello.cl
entry hello.Hello;

import coil.Logger;

@Logger
public class Hello {

    void main() {
        log.info("Hello from Coil");
    }
}
```

Three things to notice:

- `entry hello.Hello;` names the class whose `main` starts the program. Every other file
  starts with `module <package>;` instead.
- The package must match the directory: `src/hello/` is package `hello`.
- `@Logger` gives the class a `log` object. Annotations are imported, like classes.

Run it from the project directory:

```sh
coil run
```

```
2026-12-13 14:03:07.123  INFO hello.Hello : Hello from Coil
```

`coil build` leaves the executable in `build/`. `coil check` only looks for errors, so it is
much faster.

## A REST service

Next, a service that stores notes in memory. Create this project:

```
notes/
├── application.toml
└── src/
    └── notes/
        ├── NotesApp.cl
        ├── Note.cl
        ├── NoteService.cl
        └── NoteController.cl
```

**`application.toml`**: sections other than `[compiler]` are your application's settings.

```toml
name = "notes"
version = "0.1.0"

[server]
port = 8080

[notes]
max-length = 200
```

**`NotesApp.cl`**: `run` starts the application and returns. The web server keeps the process
alive until you press Ctrl+C.

```java
// src/notes/NotesApp.cl
entry notes.NotesApp;

import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.util.List;

@Application
public class NotesApp {

    void main(Int argc, List<String> argv) {
        CoilApplication.run(NotesApp.class, argc, argv);
    }
}
```

**`Note.cl`**: used for both requests and responses. `@Getter` and `@Setter` generate the
accessors that JSON reading and writing use.

```java
// src/notes/Note.cl
module notes;

import coil.Getter;
import coil.Setter;

@Getter
@Setter
public class Note {
    Int id;
    String text;
}
```

**`NoteService.cl`**: a component. The application creates one and shares it.

```java
// src/notes/NoteService.cl
module notes;

import coil.boot.Service;
import coil.boot.Value;
import coil.util.List;
import coil.util.Map;

@Service
public class NoteService {
    @Value("${notes.max-length}")
    Int maxLength;

    Map<Int, Note> notes = new Map<>();
    Int nextId = 1;

    public Boolean isValid(Note note) {
        return note.getText() != null && note.getText().length() <= maxLength;
    }

    public Note add(Note note) {
        note.setId(nextId);
        notes.put(nextId, note);
        nextId = nextId + 1;
        return note;
    }

    public Note find(Int id) {
        return notes.get(id);
    }

    public List<Note> all() {
        return new List<>(notes.values());
    }
}
```

**`NoteController.cl`**:

```java
// src/notes/NoteController.cl
module notes;

import coil.Logger;
import coil.boot.Autowired;
import coil.http.HttpStatus;
import coil.http.ResponseEntity;
import coil.util.List;
import coil.web.PathVariable;
import coil.web.RequestBody;
import coil.web.RestController;
import coil.web.RouteMapping;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@Logger
@RestController
@RouteMapping("/notes")
public class NoteController {
    @Autowired
    NoteService service;

    @Get
    List<Note> list() {
        return service.all();
    }

    @Get("/{id}")
    ResponseEntity<Note> get(@PathVariable Int id) {
        Note note = service.find(id);
        if (note == null) {
            return ResponseEntity.notFound();
        }
        return ResponseEntity.ok(note);
    }

    @Post
    ResponseEntity<Note> create(@RequestBody Note note) {
        if (!service.isValid(note)) {
            return ResponseEntity.badRequest();
        }
        Note saved = service.add(note);
        log.info("created note {}", saved.getId());
        return new ResponseEntity<>(saved, HttpStatus.CREATED);
    }
}
```

Start it with `coil run`, then from another terminal (Git Bash on Windows):

```sh
curl -d '{"text":"buy milk"}' http://localhost:8080/notes    # {"id":1,"text":"buy milk"}
curl http://localhost:8080/notes                             # [{"id":1,"text":"buy milk"}]
curl -i http://localhost:8080/notes/7                        # HTTP/1.1 404 Not Found
```

To change a setting without rebuilding, pass it on the command line after `--`, or set an
environment variable:

```sh
coil run . -- --server.port=9000
SERVER_PORT=9000 ./build/notes
```

### One line that would fail silently in Coil

`NoteService.find` returns a *copy* of the stored note. This would compile and do nothing:

```java
service.find(1).setText("changed");   // changes a copy, then throws it away
```

To change a stored object, put the changed copy back, as `add` does with `notes.put`.
[Coming from Java and Spring](coming-from-spring.md#objects-are-values) explains when copies
are made.

## Where to go next

- [Coming from Java and Spring](coming-from-spring.md): the differences in one place.
- [Applications](applications.md) and [Web](web.md): everything the service above used.
- [Testing](testing.md): `coil test`, mocks, and requests to the service from a test.
- `examples/` in the repository: small programs, from `00_hello` to `example_coil_app`.

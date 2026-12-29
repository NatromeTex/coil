# Web

A class with `@RestController` answers HTTP requests. If an [application](applications.md)
has one, it starts a web server, which is part of the runtime.

- [Routes](#routes)
- [Parameters](#parameters)
- [Responses](#responses)
- [JSON](#json)
- [Validation](#validation)
- [Errors](#errors)
- [CORS](#cors)
- [Calling other services](#calling-other-services)
- [RelayClient](#relayclient)
- [WebSockets](#websockets)
- [The server](#the-server)

```java
// src/library/BookController.cl
module library;

import coil.boot.Autowired;
import coil.http.HttpStatus;
import coil.http.ResponseEntity;
import coil.util.List;
import coil.web.PathVariable;
import coil.web.RequestBody;
import coil.web.RequestParam;
import coil.web.RestController;
import coil.web.RouteMapping;
import coil.web.httpMethod.Delete;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
@RouteMapping("/books")
public class BookController {
    @Autowired
    BookService books;

    @Get
    List<Book> search(@RequestParam(defaultValue = "") String title) {
        return books.search(title);
    }

    @Get("/{id}")
    ResponseEntity<Book> get(@PathVariable Int id) {
        Book book = books.find(id);
        if (book == null) {
            return ResponseEntity.notFound();
        }
        return ResponseEntity.ok(book);
    }

    @Post
    ResponseEntity<Book> add(@RequestBody Book book) {
        return new ResponseEntity<>(books.add(book), HttpStatus.CREATED);
    }

    @Delete("/{id}")
    void delete(@PathVariable Int id) {
        books.remove(id);
    }
}
```

[Getting started](getting-started.md#a-rest-service) builds a complete service like this one.

## Routes

| Annotation | Maps |
| --- | --- |
| `@Get`, `@Post`, `@Put`, `@Delete`, `@Patch` (in `coil.web.httpMethod`) | One HTTP method |
| `@RouteMapping` (in `coil.web`) on a method | Every HTTP method |
| `@RouteMapping` on the class | A prefix for all of its routes |

- The path is the annotation's argument, also spelled `value = "/x"` or `path = "/x"`. It must
  be a constant: a literal or a `static final String`, possibly joined with `+`.
- A path consists of segments of literal text and `{name}` variables. There are no wildcards
  and no regular expressions such as `{id:[0-9]+}`: give the parameter the type you expect.
- A segment can mix both, as in `/movie/{id}/segment-{n}.ts`. Two variables need text between
  them.
- A route for `/books` doesn't match `/books/`.
- Two handlers for the same route are a compile error.
- `GET` routes also answer `HEAD`, and every route answers `OPTIONS`.
- `produces = MediaType.TEXT_HTML_VALUE` sets the response's `Content-Type`. The request's
  `Accept` header is ignored.

A variable stands for one or more characters, never a `/` (not even one sent as `%2F`).
Variables take as much as they can: for `{name}-{version}.{ext}`, the path `my-app-2.tar.gz`
gives `my-app`, `2.tar` and `gz`.

```java
@RestController
class MovieController {
    @Get("/movie/{id}/segment-{n}.ts")
    String segment(@PathVariable String id, @PathVariable Int n) {
        return id + " " + n;
    }

    @Get("/static/poster/{id}.avif")
    String poster(@PathVariable Int id) {
        return "poster " + id;
    }
}
```

When several routes match a path, the most specific one handles it, wherever it is declared,
as in Spring:

1. The one with fewer variables. `/books/count` wins over `/books/{id}`.
2. Then the longer one, counting a variable as one character. `/poster/{id}.avif` wins over
   `/poster/{file}`.

So `/dl/{file}` wins over `/dl/{name}.{ext}`, which has more variables. A handler for one method
wins over a `@RouteMapping` for all of them.

Handler methods can't be static.

## Parameters

| Parameter | Receives |
| --- | --- |
| `@PathVariable Int id` | `{id}` from the path |
| `@RequestParam String q` | `q` from the query string or a submitted form |
| `String q`, without an annotation | The same, but `null` if missing. Builtin types only |
| `@RequestHeader("X-Trace") String trace` | A header |
| `@RequestBody Book book` | The body, read as [JSON](#json) |
| `@RequestBody String text` | The body as it is |
| `@RequestParam("file") MultipartFile file`, `@RequestPart("meta") Meta meta` | A [part of an upload](#file-uploads) |
| `Request request` | The whole request |
| `Response response` | The response, to set headers or the status: see [Filters](security.md#filters) |
| `Authentication auth`, `Principal user`, `@AuthenticationPrincipal UserDetails user` | Who is calling: see [Web security](security.md#who-is-calling) |

The name defaults to the parameter's name. Give another one as the argument:
`@PathVariable("id") Int bookId`.

`@RequestParam`, `@RequestHeader` and `@RequestBody` are required unless you say otherwise:

```java
@RestController
class SearchController {
    @Get("/search")
    String search(
            @RequestParam String q,
            @RequestParam(required = false) Int year,
            @RequestParam(defaultValue = "20") Int limit,
            @RequestParam(required = false) List<String> tag) {
        return q + " " + year + " " + limit + " " + tag;
    }
}
```

A `List` collects a repeated parameter: `?tag=a&tag=b`. Values convert to the parameter's
type, and a missing or unconvertible one answers `400` before your method runs.

### `Pageable` and `Sort`

A handler can take a `Pageable` or `Sort` for a [repository](database.md#sorting-and-pages). It is
read from the query string, as in `/books?page=2&size=10&sort=title,desc&sort=id`:

```java
@Get("/books")
public Page<Book> list(@PageableDefault(size = 10, sort = "title") Pageable page) {
    return books.findAll(page);
}
```

- `page` counts from 0 and `size` is 20 by default. A value that isn't a number is ignored.
- `sort` has fields, then `asc` or `desc`. It can be repeated.
- `@PageableDefault(page, size, sort, direction)` gives the values for a request without them.
  `@SortDefault(sort, direction)` does so for a `Sort`.
- **Clients can sort by any field.** A name that the entity doesn't have throws
  `PropertyReferenceException`.

| Setting | Default | Meaning |
| --- | --- | --- |
| `coil.data.web.pageable.default-page-size` | `20` | The size if the request has none |
| `coil.data.web.pageable.max-page-size` | `2000` | The largest that a request can ask for |
| `coil.data.web.pageable.one-indexed-parameters` | `false` | `page` counts from 1 |

They are in `coil.data`.

### `Request`

`coil.http.Request` has `getMethod()`, `getRequestURI()`, `getQueryString()`,
`getParameter(name)`, `getParameterValues(name)`, `getParameterNames()`, `getHeader(name)`,
`getHeaderNames()`, `getContentType()`, `getContentLength()`, `getRemoteAddr()`,
`getBody()`, `getServletPath()`, and `getAttribute(name)`, `setAttribute(name, value)` and
`removeAttribute(name)` for values that [filters](security.md#filters) pass along.
In a [multipart](#file-uploads) request, the parameters include the fields of the body, and
`getBody()` is empty.

## File uploads

A `multipart/form-data` request, as a browser's `<form enctype="multipart/form-data">` or
`curl -F` sends, gives a handler its files as `coil.web.MultipartFile`s:

```java
// src/shop/UploadController.cl
module shop;

import coil.io.Files;
import coil.io.Path;
import coil.lang.IOException;
import coil.util.List;
import coil.util.UUID;
import coil.validation.NotBlank;
import coil.validation.Valid;
import coil.web.MultipartFile;
import coil.web.RequestParam;
import coil.web.RequestPart;
import coil.web.RestController;
import coil.web.httpMethod.Post;

record Details(@NotBlank String title, Int year) {}

@RestController
public class UploadController {
    @Post("/posters")
    public String poster(@RequestParam("file") MultipartFile file) throws IOException {
        if (file.isEmpty()) return "no file";
        Path directory = Files.createDirectories(Path.of("posters"));
        String name = UUID.randomUUID().toString();
        file.transferTo(directory.resolve(name));
        return name;
    }

    @Post("/films")
    public String film(@Valid @RequestPart("meta") Details meta,
                       @RequestPart("stills") List<MultipartFile> stills) {
        return meta.title() + " with " + stills.size() + " stills";
    }
}
```

| `MultipartFile` | |
| --- | --- |
| `getName()` | The name of the part |
| `getOriginalFilename()` | The name of the file as the client sent it |
| `getContentType()` | The type that the client named, or `null` |
| `getSize()`, `isEmpty()` | Its length in bytes. A file input with no file chosen is empty, with the name `""` |
| `getInputStream()` | A new [`InputStream`](standard-library.md#files-and-streams) on the content |
| `transferTo(path)` | Saves it, replacing a file that is there. Its directory must exist |

**Don't use `getOriginalFilename()` in a path.** The client can send any text, such as
`../../application.toml`. Make a name of your own, as above, and keep the client's name as data
if you want to show it. `getContentType()` isn't checked against the content either.

- A large upload doesn't fill the memory: parts are written to temporary files as they arrive.
  `transferTo` moves that file where it can, and otherwise copies it.
- Temporary files are removed when the request ends. A `MultipartFile` kept longer can't be
  read any more, so save what you need in the handler.
- Like Spring's, a `MultipartFile` is moved once: a second `transferTo` of one that was in a
  temporary file raises `IllegalStateException`. There is no `getBytes()`.

### Parts and fields

- A `MultipartFile` without an annotation is the same as `@RequestParam`.
  `List<MultipartFile>` gets all files of one name.
- A file is required unless you say `required = false`; then it is `null` when it is missing.
- Ordinary form fields of the body are parameters, so `@RequestParam` and
  `request.getParameter` read them as they read the query string.
- `@RequestPart` with any other type reads the part as [JSON](#json), and `@Valid` checks it.
  A `String` gets the text as it is. A [`BindingResult`](#using-the-errors) can follow it.

| The request | Answer | Exception |
| --- | --- | --- |
| A required part is missing | `400` | `MissingServletRequestPartException` |
| It isn't multipart, but the handler needs a part | `500` | `MultipartException` |
| The body is malformed | `400` | `MultipartException` |
| Over a limit | `413` | `MaxUploadSizeExceededException`, a `MultipartException` |

[`@ExceptionHandler`](#exceptionhandler) methods get these. As in Spring, the body is read
before the handler method is chosen, so for a malformed or too large body only a
`@RestControllerAdvice` is asked, not the controller.

### Limits

| Setting | Default | Limit on |
| --- | --- | --- |
| `coil.servlet.multipart.max-file-size` | `1MB` | Each part |
| `coil.servlet.multipart.max-request-size` | `10MB` | The whole body |
| `coil.servlet.multipart.file-size-threshold` | `0B` | How much of a file is kept in memory before it goes to disk |
| `coil.servlet.multipart.location` | the system's | The directory for temporary files |
| `server.tomcat.max-part-count` | `50` | Files and fields in one request |
| `server.tomcat.max-part-header-size` | `512B` | The headers of one part |
| `server.tomcat.max-http-form-post-size` | `2MB` | All fields that aren't files, together. Also any body that isn't multipart |
| `server.tomcat.max-swallow-size` | `2MB` | How much of a refused body is read and dropped to keep the connection |
| `server.tomcat.connection-timeout` | `60s` | How long an upload may stall before it is answered `408` |

Sizes are written as Spring's `DataSize`: `512KB`, `500MB`, `2GB`, or a number of bytes.
`-1` means no limit. To accept videos:

```toml
[coil.servlet.multipart]
max-file-size = "2GB"
max-request-size = "2GB"
location = "uploads-tmp"
```

`transferTo` can only move a file within one file system, so put `location` on the same one as
the place where you save the files. The directory must exist.

## Responses

| The method returns | The client gets |
| --- | --- |
| `void` or `null` | `200` with an empty body |
| `String` | `200`, `text/plain;charset=UTF-8` |
| Anything else | `200`, `application/json` |
| `ResponseEntity<T>` | The status, headers and body you set |
| `Resource`, `FileSystemResource` | [The file](#files), in pieces or in whole |
| `StreamingResponseBody` | [What your code writes](#streaming), as it writes it |

### `ResponseEntity`

```java
ResponseEntity<String> a = ResponseEntity.ok("saved");
ResponseEntity<String> b = ResponseEntity.notFound();
ResponseEntity<String> c = new ResponseEntity<>("queued", HttpStatus.ACCEPTED);
ResponseEntity<String> d = new ResponseEntity<>("made", 201).header("Location", "/books/1");
```

- `ok(body)`, `ok()`, `noContent()`, `notFound()`, `badRequest()`, `internalServerError()` and
  `status(code)` return a finished response. There is no `.build()`.
- `.header(name, value)` and `.body(value)` return a changed copy, so use the result.
- `HttpStatus` holds status codes as `Int` constants, such as `HttpStatus.CONFLICT`.

A handler has one type of body. If failures need a body too, such as an error message, return
a class with fields for both cases. `ResponseEntity<Object>` doesn't work for this, as the
next section explains.

### Files

Return a `Resource` to send a file. `FileSystemResource` is the one in
[`coil.io`](standard-library.md#files-and-streams), and you can implement `Resource` yourself.

```java
// src/shop/VideoController.cl
module shop;

import coil.io.FileSystemResource;
import coil.io.Path;
import coil.io.Resource;
import coil.web.PathVariable;
import coil.web.RestController;
import coil.web.httpMethod.Get;

@RestController
public class VideoController {
    private Path videos = Path.of("videos");

    @Get("/videos/{name}")
    public Resource video(@PathVariable String name) {
        return new FileSystemResource(videos.resolve(name));
    }
}
```

**Check a name that comes from the client** before you use it in a path: with `..` it can leave
your directory. Compare `path.normalize().startsWith(directory)`.

`ResponseEntity<Resource>` adds a status and headers:

```java
Resource report = new FileSystemResource("report.pdf");
return ResponseEntity.ok(report).header("Content-Disposition", "attachment");
```

- **`Content-Type`** comes from `produces`, else from a `Content-Type` header that you set, else
  from the extension of the file name. An unknown extension gives `application/octet-stream`.
- **Ranges** work, so that players can seek. `Range: bytes=0-99`, `bytes=100-` and `bytes=-100`
  are answered with `206` and `Content-Range`. A range outside the file, or one that can't be
  read, gets `416`. A request for several ranges gets the whole file with `200`. Ranges apply
  only to responses with status `200`.
- **`HEAD`** gets the headers without the body.
- **Caching**: with `.eTag(version)` or `.lastModified(instant)`, a request whose
  `If-None-Match` or `If-Modified-Since` matches gets `304`, and `If-Range` is honoured. Without
  them, every request gets the file.
- **A missing file** throws `FileNotFoundException` before anything is sent. It is handled like
  [any exception](#errors), so by default the answer is `500`. Check `exists()` to answer `404`.
- The file is read as it is sent, never all at once, and sending it doesn't keep a
  [thread](#threads) busy.

### Static folders

A [`WebMvcConfigurer`](#global-mappings) can serve a folder, as in Spring:

```java
// src/shop/MediaConfig.cl
module shop;

import coil.boot.Configuration;
import coil.web.ResourceHandlerRegistry;
import coil.web.WebMvcConfigurer;

@Configuration
public class MediaConfig implements WebMvcConfigurer {
    @Override
    public void addResourceHandlers(ResourceHandlerRegistry registry) {
        registry.addResourceHandler("/media/**")
            .addResourceLocations("file:/srv/media/")
            .setCachePeriod(3600);
    }
}
```

`GET /media/films/a.mp4` now sends `/srv/media/films/a.mp4`.

- **Locations** are `file:` URLs or plain paths; a relative one is relative to the working
  directory. There is no `classpath:`: it stops the application at startup. With several
  locations, the first that has the file answers.
- **Patterns**: what the first wildcard and everything after it matched is the file's path.
  `addResourceHandler` takes several patterns. Of two handlers that match, the one with the longer
  literal start wins.
- **Controllers win.** A folder is used only for paths that no route has.
- Only files are served, to `GET` and `HEAD`. Other methods on a file get `405`, a directory or a
  missing file `404` (`NoResourceFoundException`).
- Files are sent [as other files are](#files): with `Content-Type` from the extension, ranges,
  `Last-Modified` and `If-Modified-Since`, without keeping a thread busy.
- `setCachePeriod(seconds)` sends `Cache-Control: max-age=`*seconds*, or `no-store` for `0`.
  Without it, no `Cache-Control` is sent, unless [web security](security.md) adds its own.
- [Security rules](security.md) and [CORS](#cors) apply to these paths as to any other.

**The path of a file must be written exactly.** So that a rule for `/media/private/**` can't be
passed by naming a file in another way, Coil answers `404` to:

- `.` and `..`, also percent-encoded, and encoded `/` and `\`;
- a name in another case than the folder has it, also on Windows and macOS, where the file system
  ignores case;
- on Windows, short names (`PRIVAT~1`), names that end in a dot or a space, `:` (drives and
  alternate data streams), wildcards and device names such as `NUL` or `CON.txt`.

**Symbolic links and junctions are followed**, as Spring follows them, also out of the folder.
Don't serve a folder that others can create links in. A link also gets no protection from a rule
for where it leads: the rules see the path in the request.

### Streaming

A `StreamingResponseBody` writes the body itself, for content that is made as it is sent or is
too large to hold in memory.

```java
// src/shop/ExportController.cl
module shop;

import coil.web.RestController;
import coil.web.StreamingResponseBody;
import coil.web.httpMethod.Get;

@RestController
public class ExportController {
    @Get(value = "/numbers.csv", produces = "text/csv")
    public StreamingResponseBody numbers() {
        return out -> {
            for (Int i = 0; i < 1000000; i++) out.write(i + "\n");
        };
    }
}
```

- It runs after your handler and the [filters](security.md#filters) have returned, on the same
  thread, with the same user. It keeps that thread until it is done. The lock of a
  [component](#threads) isn't held while it runs.
- Data is sent in chunks of about 8 KB, and whenever you call `out.flush()`.
- **An exception before the first chunk is sent** gives a normal error response, so
  `@ExceptionHandler` applies. **A later one** closes the connection with the response unfinished,
  and the client can tell.
- **When the client has gone**, `write` throws `IOException`. Let it leave your method, or use
  [`try` with resources](language.md#try-with-resources), to close what you have opened.
- `HEAD` doesn't run it.

#### A process's output

To send what another program writes while it writes it, [start it](standard-library.md#processes)
in the body and copy its output with `transferTo`:

```java
// src/shop/LiveController.cl
module shop;

import coil.Logger;
import coil.lang.IOException;
import coil.lang.Process;
import coil.lang.ProcessBuilder;
import coil.util.concurrent.Permit;
import coil.util.concurrent.Semaphore;
import coil.web.PathVariable;
import coil.web.RestController;
import coil.web.StreamingResponseBody;
import coil.web.httpMethod.Get;

@Logger
@RestController
public class LiveController {
    private final Semaphore transcodes = new Semaphore(2);

    @Get(value = "/live/{id}", produces = "video/mp4")
    public StreamingResponseBody live(@PathVariable Int id) {
        return out -> {
            ProcessBuilder ffmpeg = new ProcessBuilder("ffmpeg", "-v", "error", "-nostdin",
                "-i", "videos/" + id + ".mkv", "-c:v", "libx264", "-c:a", "aac",
                "-movflags", "frag_keyframe+empty_moov", "-f", "mp4", "pipe:1");
            ffmpeg.redirectError(ProcessBuilder.Redirect.DISCARD);
            try (Permit permit = transcodes.acquirePermit(); Process p = ffmpeg.start()) {
                p.getInputStream().transferTo(out);
            } catch (Exception e) {
                log.info("stream {} ended: {}", id, e.getMessage());
            }
        };
    }
}
```

When the client goes away, the next write throws `IOException`. `try` with resources then ends
ffmpeg and gives the permit back before the `catch` runs, and the thread is free again. A client
that leaves is noticed only when something is written to it.

Take the permit in the body, as here, and not before it: the body doesn't run for a `HEAD` request,
and a permit taken earlier would never be given back.

## JSON

### Writing

| Type | JSON |
| --- | --- |
| `Int`, `Double`, `Float`, `Boolean` | Number, `true`, `false` |
| `String`, `Char` | String |
| `List`, `Set` | Array |
| `Map` | Object |
| Your classes | Object, see below |
| `Date`, `DateTime`, `Instant`, `Duration`, `UUID` | String, such as `"2026-12-05"` |
| `null` | `null` |

An object has a property for each public getter (`getTitle()`, `isRead()`, including those
from `@Getter`) and each public field, in the order they are declared. A field with neither is
left out, which is how you keep a password out of a response.

- **Inherited properties are included,** and come first.
- **What counts is the object, not the declared type.** A `Dog` in a `List<Animal>` or in an `Object`
  is written with all its properties. So use `Map<String, Object>` or `ResponseEntity<Object>` for
  answers without a class of their own:

```java
@Get("/books/{id}")
public ResponseEntity<Object> get(@PathVariable Int id) {
    Book book = books.get(id);
    if (book == null) return new ResponseEntity<>(Map.of("error", "no such book"), 404);
    return new ResponseEntity<>(book, 200);
}
```

- An `Object` that holds a `String` is sent as plain text, like a handler that returns a `String`.
- JSON has no `NaN` or infinity. They are written as strings.

### Annotations

They are in `coil.json`, and go on a field, its getter or its setter. Each counts for the whole
property.

```java
// src/library/User.cl
module library;

import coil.Getter;
import coil.Setter;
import coil.json.JsonAlias;
import coil.json.JsonIgnore;
import coil.json.JsonProperty;

@Getter
@Setter
public class User {
    @JsonProperty("user_name")
    private String name;

    @JsonAlias({"mail", "e-mail"})
    private String email;

    @JsonProperty(access = JsonProperty.Access.WRITE_ONLY)
    private String password;

    @JsonIgnore
    private Int failedLogins;
}
```

| Annotation | Meaning |
| --- | --- |
| `@JsonIgnore` | The property is neither written nor read |
| `@JsonProperty("name")` | Its name in JSON. A field or method that isn't `public` counts, too |
| `@JsonProperty(access = ...)` | `JsonProperty.Access.READ_ONLY`: only in responses. `WRITE_ONLY`: only in requests, as for a password |
| `@JsonAlias("name")`, `@JsonAlias({"a", "b"})` | More names by which it is read. It is written with its own |

`{"user_name": "ann", "mail": "ann@example.com", "password": "x"}` is read into a `User`, which is then
written as `{"user_name":"ann","email":"ann@example.com"}`.

With [related entities](database.md#relations), `@JsonIgnore` on the field that leads back, such as
`Order.customer`, leaves it out of a customer's JSON.

### Reading

`@RequestBody` reads a builtin type, one of your classes, a date or time, a `UUID`, an `Object`, or a
`List`, `Set` or `Map` of those. A class needs a no-argument constructor. Each property, also an
inherited one, is set with its public setter (including `@Setter`'s), or its public field.

```java
// src/library/Book.cl
module library;

import coil.Getter;
import coil.Setter;
import coil.util.List;

@Getter
@Setter
public class Book {
    Int id;
    String title;
    List<String> authors;
}
```

- **Missing properties stay `null`** (or keep the field's initial value), and unknown ones are
  ignored. Check for `null` where you need a value.
- Values convert as Jackson does: `"5"` is accepted for an `Int`, and `2.9` becomes `2`.
- Dates and times have the form in which they are written: `"2026-12-05"`, `"2026-12-05T10:15:30"`
  for a `DateTime`, `"2026-12-05T10:15:30Z"` for an `Instant`, and `"PT1H30M"` for a `Duration`. The
  last two can also be a number of seconds. An empty string is `null`.
- An `Object` becomes a `Map<String, Object>`, `List<Object>`, `String`, `Int`, `Double` or `Boolean`,
  whichever the JSON is.
- A property whose type is an abstract class or interface can't be read, and answers `400`.
- Invalid JSON, or a value of the wrong type, answers `400`. The reason is logged but not
  sent.
- The `Content-Type` of the request isn't checked.

`@RequestBody JsonNode` reads a body of any shape, and a handler can return a `JsonNode`, `ObjectNode`
or `ArrayNode`. See [`ObjectMapper`](standard-library.md#json) for them, and for reading and writing
JSON yourself.

## Validation

Constraints on the fields of a class say which values are valid. With `@Valid`, a request's body
is checked before your method is called, and an invalid one answers `400`.

```java
public class Registration {
    @NotBlank
    @Size(max = 50)
    public String name;
    @NotNull
    @Email
    public String email;
    @Min(18)
    public Int age;
    @Pattern(regexp = "[A-Z]{2}\\d{4}", message = "must look like AB1234")
    public String code;
    @Valid
    public List<Address> addresses;
}
```

```java
@Post("/register")
String register(@Valid @RequestBody Registration r) {
    return "welcome " + r.name;
}
```

They are in the package `coil.validation`:

| Constraint | On | Valid if |
| --- | --- | --- |
| `@NotNull`, `@Null` | anything | It isn't, or is, `null` |
| `@NotBlank` | `String` | It has a character that isn't whitespace |
| `@NotEmpty` | `String`, `List`, `Set`, `Map`, arrays | It isn't empty |
| `@Size(min = 1, max = 5)` | the same | Its size is in the range. Both ends are optional |
| `@Min(1)`, `@Max(5)` | numbers | It is at least, or at most, the value |
| `@DecimalMin("0.5")`, `@DecimalMax("9.5")` | numbers | The same. `inclusive = false` leaves out the value itself |
| `@Positive`, `@PositiveOrZero`, `@Negative`, `@NegativeOrZero` | numbers | It has this sign |
| `@Digits(integer = 3, fraction = 2)` | numbers | It has no more digits than this before and after the point |
| `@Email` | `String` | It looks like an email address |
| `@Pattern(regexp = "[a-z]+")` | `String` | All of it matches the regular expression |
| `@Past`, `@PastOrPresent`, `@Future`, `@FutureOrPresent` | `Date`, `DateTime`, `Instant` | It is before, or after, now |
| `@AssertTrue`, `@AssertFalse` | `Boolean` | It is this value |

- **`null` is valid** for all of them except `@NotNull`, `@NotBlank` and `@NotEmpty`. Add
  `@NotNull` if there must be a value.
- `@Valid` on a field also checks the object in it, or each one in a `List`, `Set` or `Map`.
- Every constraint takes a `message`. In it, `{min}`, `{value}` and so on stand for the arguments.
- A getter can have constraints, too, for checks that need several fields:
  `@AssertTrue public Boolean isPasswordRepeated() { ... }` checks the property `passwordRepeated`.
- The components of a record can have them as well.
- A constraint on a type that it can't check, or an invalid regular expression, is an error when
  you compile. Regular expressions have Java's syntax, without back references.
- Groups and constraints of your own aren't supported.

### Parameters

A handler's other parameters can have constraints directly:

```java
@Get("/page/{n}")
Int page(@PathVariable @Min(1) Int n, @RequestParam(defaultValue = "20") @Max(100) Int size) {
    return n * size;
}
```

### Using the errors

To answer with the errors, [handle](#exceptionhandler) the exception. It is a
`MethodArgumentNotValidException` for a body, and a `HandlerMethodValidationException`, which has
`getAllErrors()`, for constraints on parameters:

```java
@RestControllerAdvice
public class InvalidInput {
    @ExceptionHandler(MethodArgumentNotValidException.class)
    @ResponseStatus(HttpStatus.BAD_REQUEST)
    public Map<String, String> invalid(MethodArgumentNotValidException e) {
        Map<String, String> errors = new Map<String, String>();
        for (FieldError f : e.getBindingResult().getFieldErrors()) {
            errors.put(f.getField(), f.getDefaultMessage());
        }
        return errors;
    }
}
```

This answers `{"name":"must not be blank","addresses[0].street":"must not be blank"}`. A
`FieldError` also has `getObjectName()`, `getRejectedValue()` and `getCode()`, the constraint's name.

Or take a `BindingResult` right after the body. Your method is then called for invalid bodies,
too:

```java
@Post("/try")
String attempt(@Valid @RequestBody Registration r, BindingResult result) {
    return result.hasErrors() ? result.getErrorCount() + " errors" : "fine";
}
```

### Outside of controllers

In a component with `@Validated`, the parameters of public methods are checked on every call:

```java
@Component
@Validated
public class Mailer {
    public void send(@NotBlank @Email String to, @Valid Registration about) {}
}
```

An invalid argument throws a `ConstraintViolationException`. Its `getConstraintViolations()` have
`getPropertyPath()` (`"send.to"`), `getMessage()` and `getInvalidValue()`. If it leaves a web
handler, the answer is `500`, unless you handle it. [Entities](database.md#saving) are checked when
you save them, and throw the same exception.

## Errors

Errors have Spring Boot's body:

```json
{"timestamp":"2026-12-13T09:20:34.003+00:00","status":404,"error":"Not Found","path":"/nope"}
```

| Status | When |
| --- | --- |
| `400` | A parameter or body is missing or invalid |
| `404` | No route has this path |
| `405` | The path exists, for another method |
| `413` | The body is larger than 2 MB |
| `500` | An [exception](language.md#exceptions) left your handler. It is logged, and the server keeps running |

With [web security](security.md) on, its own `401` and `403` answers have this body only for
users who logged in.

A response you build yourself, such as `ResponseEntity.notFound()`, has only the body you give
it.

The body doesn't say what went wrong, because that can reveal how your program works. Two
[settings](applications.md#settings-that-coil-reads) add it: `server.error.include-message` adds
`message`, and `server.error.include-binding-errors` adds `errors`, the result of
[validation](#validation). Each is `never` (the default), `always` or `on_param`, which adds it
only to requests with the parameter `?message` or `?errors`.

### Choosing the status

Put `@ResponseStatus` on an exception class to give its responses another status than `500`, or
throw a `ResponseStatusException`, which needs no import:

```java
@ResponseStatus(HttpStatus.NOT_FOUND)
public class NoSuchBook extends RuntimeException {
    public NoSuchBook(String message) { super(message); }
}
```

```java
throw new ResponseStatusException(HttpStatus.CONFLICT, "already lent");
```

- Subclasses have the status, too, and so does an exception whose cause has one.
- On a handler method, `@ResponseStatus(HttpStatus.CREATED)` sets the status of its normal
  responses. A `ResponseEntity` has its own status, which wins.
- With `reason = "..."`, the response is an error with the body above, and what a handler method
  returns is dropped.

### `@ExceptionHandler`

A method with `@ExceptionHandler` answers the requests that failed with an exception. In a
controller it does so for that controller; in a class with `@RestControllerAdvice`, for all of
them.

```java
@RestControllerAdvice
public class Errors {
    @ExceptionHandler(NoSuchBook.class)
    @ResponseStatus(HttpStatus.NOT_FOUND)
    public Map<String, String> missing(NoSuchBook e) {
        return Map.of("problem", e.getMessage());
    }

    @ExceptionHandler({IllegalArgumentException.class, ArithmeticException.class})
    public ResponseEntity<String> wrong(RuntimeException e, Request request) {
        return new ResponseEntity<String>(request.getRequestURI() + ": " + e.getMessage(), 400);
    }
}
```

- Without an argument, it handles the exceptions among its parameters.
- Parameters can be the exception, `Request`, `Response` and `Authentication` or `Principal`.
- It returns what a [handler method](#responses) can. The status is `200` unless you set one.
- The controller's own methods come first, then the advice classes. In one class, the method
  for the closest superclass of the exception is called. If none fits the exception, its causes
  are tried.
- `@RestControllerAdvice` and `@ControllerAdvice` do the same. They are
  [components](applications.md#components), so `@Autowired` works in them. They apply to every
  controller: arguments that select some aren't supported.
- If the method itself throws, the request is answered as if there were no handler.

An advice class can also handle the errors that Coil finds before your method is called:

| Exception | Status | When |
| --- | --- | --- |
| `MissingServletRequestParameterException`, `MissingRequestHeaderException` | `400` | A required parameter or header is missing |
| `MethodArgumentTypeMismatchException` | `400` | A value can't be converted. It is an `IllegalArgumentException`, so a handler for those gets it as well |
| `HttpMessageNotReadableException` | `400` | The body is missing or can't be read |
| `MethodArgumentNotValidException`, `HandlerMethodValidationException` | `400` | [Validation](#validation) failed |
| `NoHandlerFoundException` | `404` | No route has this path |
| `HttpRequestMethodNotSupportedException` | `405` | The path exists, for another method |

## CORS

A browser lets a page call another origin (scheme, host and port) only if that origin's
responses allow it. Coil answers these cross-origin requests as Spring does. A request is
cross-origin if its `Origin` header names an origin other than the server's.

### `@CrossOrigin`

`@CrossOrigin` on a handler method allows other origins to call it. On a `@RestController`
class, it applies to every handler of the class, and a method's own `@CrossOrigin` adds to it.

```java
import coil.http.HttpMethod;
import coil.web.CrossOrigin;

@RestController
@RouteMapping("/books")
@CrossOrigin(origins = "https://shop.example.com", maxAge = 3600)
public class BookController {
    @Get
    List<Book> search() { ... }

    @CrossOrigin(origins = "https://admin.example.com", allowedHeaders = "X-Token",
                 exposedHeaders = "X-Total", allowCredentials = "true")
    @Delete("/{id}")
    void delete(@PathVariable Int id) { ... }
}
```

| Argument | Default |
| --- | --- |
| `origins` (or `value`): origins, `"*"` for any | Any origin, unless `originPatterns` is given |
| `originPatterns`: such as `"https://*.example.com"` or `"https://*.example.com:[8080,8443]"` | None |
| `methods`: `HttpMethod` constants | The handler's own method; `GET`, `HEAD` and `POST` for `@RouteMapping` |
| `allowedHeaders`: request headers a page may send | Any |
| `exposedHeaders`: response headers a page may read | None |
| `allowCredentials`: `"true"` lets the browser send cookies and `Authorization` | Not sent |
| `maxAge`: seconds the browser may keep a preflight answer | 1800 |

Every argument but `allowCredentials` and `maxAge` takes one value or a list, `{"a", "b"}`.
`allowCredentials = "true"` needs the origins listed: with `"*"` or no origins, it is a
compile error.

### Global mappings

A `@Configuration` class that implements `WebMvcConfigurer` sets CORS for paths, whichever
handler serves them (it can also serve [static folders](#static-folders)):

```java
import coil.boot.Configuration;
import coil.web.CorsRegistry;
import coil.web.WebMvcConfigurer;

@Configuration
public class WebConfig implements WebMvcConfigurer {
    @Override
    public void addCorsMappings(CorsRegistry registry) {
        registry.addMapping("/api/**")
            .allowedOrigins("https://shop.example.com")
            .allowedMethods("GET", "POST", "PUT")
            .allowCredentials(true);
    }
}
```

A mapping starts from Spring's defaults: any origin, `GET`, `HEAD` and `POST`, any header,
and 1800 seconds. Each method replaces one of them. The first mapping whose pattern
matches the path is used. A handler's `@CrossOrigin` adds to it.

### What the client gets

- An allowed request gets `Access-Control-Allow-Origin` and the other `Access-Control-*`
  headers. A request from an origin, with a method or with headers that are not allowed
  gets `403` with the text `Invalid CORS request`, and its handler doesn't run.
- A preflight request (an `OPTIONS` request with `Access-Control-Request-Method`) is answered
  for the handler of the method it asks about. Coil answers it without running a handler.
  Without a CORS configuration for that handler, the answer is `403`.
- Responses of handlers that have a CORS configuration carry `Vary: Origin`,
  `Vary: Access-Control-Request-Method` and `Vary: Access-Control-Request-Headers`.

With [web security](security.md#cors), configure CORS there too, as preflight requests don't
log in.

## Calling other services

`coil.web.RestClient` sends HTTP and HTTPS requests, as Spring's does.

```java
// src/shop/Stock.cl
module shop;

import coil.boot.Autowired;
import coil.boot.Component;
import coil.json.TypeReference;
import coil.util.Duration;
import coil.util.List;
import coil.util.Map;
import coil.web.MediaType;
import coil.web.RestClient;

record Item(String name, Int count) {}

@Component
public class Stock {
    private final RestClient client;

    @Autowired
    public Stock(RestClient.Builder builder) {
        this.client = builder
            .baseUrl("https://stock.example.com/api")
            .defaultHeader("X-Shop", "north")
            .readTimeout(Duration.ofSeconds(5))
            .build();
    }

    public List<Item> items(String shelf) {
        return client.get()
            .uri("/shelves/{shelf}/items", shelf)
            .retrieve()
            .body(new TypeReference<List<Item>>() {});
    }

    public Item add(Item item, String token) {
        return client.post()
            .uri("/items")
            .header("Authorization", "Bearer " + token)
            .body(item)
            .retrieve()
            .body(Item.class);
    }

    public Int order(String name) {
        return client.post()
            .uri("/orders")
            .contentType(MediaType.APPLICATION_FORM_URLENCODED_VALUE)
            .body(Map.of("item", name))
            .retrieve()
            .toBodilessEntity()
            .getStatusCode();
    }

    public Item find(String name) {
        try {
            return client.get().uri("/items/{name}", name).retrieve().body(Item.class);
        } catch (HttpClientErrorException e) {
            if (e.getStatusCode() == 404) {
                return null;
            }
            throw e;
        }
    }
}
```

- **Making one.** `RestClient.create()`, `RestClient.create(baseUrl)`, or
  `RestClient.builder()` with `baseUrl`, `defaultHeader`, `connectTimeout`, `readTimeout`,
  `maxResponseSize` and `build`. A component can have a `RestClient.Builder` injected. A
  `RestClient` never changes, and calls through it run at the same time.
- **Requests** start with `get`, `head`, `post`, `put`, `patch`, `delete` or
  `method(HttpMethod)`, then `uri`, `header`, `accept`, `contentType` and `body`. Each `{name}`
  in `uri` is filled with the next argument, percent-encoded, so a value can't add to the path
  or the query.
- **Bodies.** A `String` is sent as it is, with `text/plain` unless you give a content type. A
  `Map<String, String>` with the form content type is sent as a form. Anything else is written
  as [JSON](#json).
- **Answers.** `retrieve()` sends the request when you then call `body`, `toEntity` or
  `toBodilessEntity`. Name a class, `Item.class`, or a generic type with
  `new TypeReference<List<Item>>() {}`. An empty body is `null`.
- **A 4xx or 5xx answer** throws `HttpClientErrorException` or `HttpServerErrorException`.
  Both are `RestClientResponseException`s, with `getStatusCode()`,
  `getResponseBodyAsString()` and `getResponseHeaders()`.
  `onStatus(status -> status == 404, answer -> ...)` handles a status yourself: if the handler
  returns, the call goes on with the answer.
- **No answer** (no connection, a timeout, a certificate that doesn't check out) throws
  `ResourceAccessException`. A body that can't be read as asked throws `RestClientException`,
  the parent of them all. None of these is checked.
- **Limits.** Connecting and reading time out after 30 seconds, and an answer may have 16 MB.
- **Connections** are kept open for up to 30 seconds and used again. A request is sent a second
  time only if a kept connection was closed and the server can't have acted on it, or the
  method may be repeated.
- **Redirects** are followed for `GET`, but never from `https` to `http`, and no header goes
  to another origin.
- HTTPS needs TLS 1.3. The system's certificate authorities are trusted, or those in the file
  that `SSL_CERT_FILE` names.

## RelayClient

`coil.relay` has a second client, `RelayClient`, for code that works with requests and answers
as they are. It works as [OkHttp](https://square.github.io/okhttp/)'s client does. It uses the same connections, TLS and
`ipc://` as `RestClient`.

```java
// src/shop/Rates.cl
module shop;

import coil.boot.Component;
import coil.relay.RelayClient;
import coil.relay.Request;
import coil.relay.RequestBody;
import coil.relay.Response;
import coil.util.Duration;

@Component
public class Rates {
    private final RelayClient client = new RelayClient.Builder()
        .readTimeout(Duration.ofSeconds(5))
        .addInterceptor(chain -> chain.proceed(
            chain.request().newBuilder().header("X-Shop", "north").build()))
        .build();

    public String send(String json) throws IOException {
        Request request = new Request.Builder()
            .url("https://rates.example.com/api/rates")
            .post(RequestBody.create(json, "application/json"))
            .build();
        try (Response response = client.newCall(request).execute()) {
            if (!response.isSuccessful()) {
                throw new IOException("rates answered " + response.code());
            }
            return response.body().string();
        }
    }
}
```

| Class | What it has |
| --- | --- |
| `RelayClient` | `new RelayClient()`, `newCall(request)`, `newBuilder()` |
| `RelayClient.Builder` | `connectTimeout`, `readTimeout`, `followRedirects`, `maxResponseSize`, `addInterceptor`, `build` |
| `Request.Builder` | `url`, `header`, `addHeader`, `removeHeader`, `get`, `head`, `post`, `put`, `patch`, `delete`, `method`, `build` |
| `RequestBody` | `RequestBody.create(content, contentType)` |
| `FormBody.Builder` | `add(name, value)`, `build()`: a `RequestBody` |
| `Call` | `execute()`, once; `request()` |
| `Response` | `code`, `message`, `isSuccessful`, `header`, `headers`, `body`, `request`, `close` |
| `ResponseBody` | `string`, `contentType`, `contentLength`, `close` |
| `Interceptor` | `intercept(chain)`, with `chain.request()` and `chain.proceed(request)`; a class or a lambda |

- **Every status is an answer.** A 404 or 500 doesn't throw: check `isSuccessful()` or
  `code()`. `execute()` throws `IOException` when there is no answer at all, which
  [`@Retryable`](applications.md#retrying) can retry with `retryFor = IOException.class`.
- **Timeouts** for connecting and reading are 10 seconds, as in OkHttp. Redirects are followed
  for `GET`, never from `https` to `http` or between `ipc://` and the network.
- `Request` and `Response` share their names with [`coil.http`](#request)'s: a file imports
  one or the other.
- **Not there:** `enqueue` and `Callback` (use [`@Async`](applications.md#asynchronous-methods)
  with `execute()`), streaming bodies, `MediaType` and `HttpUrl` (content types and URLs are
  `String`s), multipart, caching and cookies.

## WebSockets

`coil.web.socket` has Spring's raw WebSocket API: a handler for the messages, and a
`WebSocketConfigurer` that gives it a path. There is no `@EnableWebSocket`; a component that
implements `WebSocketConfigurer` is enough. This is a chat in which everyone sees every message:

```java
// src/shop/ChatConfig.cl
module shop;

import coil.boot.Autowired;
import coil.boot.Configuration;
import coil.web.socket.WebSocketConfigurer;
import coil.web.socket.WebSocketHandlerRegistry;

@Configuration
public class ChatConfig implements WebSocketConfigurer {
    @Autowired
    private ChatHandler chat;

    @Autowired
    private NameInterceptor names;

    @Override
    public void registerWebSocketHandlers(WebSocketHandlerRegistry registry) {
        registry.addHandler(chat, "/chat")
            .addInterceptors(names)
            .setAllowedOrigins("https://shop.example.com");
    }
}
```

```java
// src/shop/NameInterceptor.cl
module shop;

import coil.boot.Component;
import coil.http.Request;
import coil.http.Response;
import coil.lang.Exception;
import coil.web.socket.HandshakeInterceptor;
import coil.web.socket.WebSocketAttributes;
import coil.web.socket.WebSocketHandler;

// The handshake is an HTTP request: /chat?name=ann
@Component
public class NameInterceptor implements HandshakeInterceptor {
    public Boolean beforeHandshake(Request request, Response response, WebSocketHandler handler,
                                   WebSocketAttributes attributes) throws Exception {
        String name = request.getParameter("name");
        if (name == null || name.isBlank()) {
            response.setStatus(401);
            return false;
        }
        attributes.put("name", name);
        return true;
    }

    public void afterHandshake(Request request, Response response, WebSocketHandler handler, Exception exception)
            throws Exception {}
}
```

```java
// src/shop/ChatHandler.cl
module shop;

import coil.boot.Component;
import coil.lang.Exception;
import coil.lang.IOException;
import coil.util.Map;
import coil.web.socket.CloseStatus;
import coil.web.socket.ConcurrentWebSocketSessionDecorator;
import coil.web.socket.TextMessage;
import coil.web.socket.TextWebSocketHandler;
import coil.web.socket.WebSocketSession;

@Component
public class ChatHandler extends TextWebSocketHandler {
    private Map<String, WebSocketSession> sessions = new Map<>();

    @Override
    public void afterConnectionEstablished(WebSocketSession session) throws Exception {
        // At most 10 seconds and 256 KB behind, or the client is disconnected.
        sessions.put(session.getId(), new ConcurrentWebSocketSessionDecorator(session, 10000, 256 * 1024));
        broadcast(name(session) + " joined");
    }

    @Override
    protected void handleTextMessage(WebSocketSession session, TextMessage message) throws Exception {
        if (message.getPayload().equals("/quit")) {
            session.close(CloseStatus.NORMAL.withReason("bye"));
            return;
        }
        broadcast(name(session) + ": " + message.getPayload());
    }

    @Override
    public void afterConnectionClosed(WebSocketSession session, CloseStatus status) throws Exception {
        sessions.remove(session.getId());
        broadcast(name(session) + " left (" + status.getCode() + ")");
    }

    private String name(WebSocketSession session) {
        return "" + session.getAttributes().get("name");
    }

    private void broadcast(String line) {
        for (WebSocketSession session : sessions.values()) {
            try {
                if (session.isOpen()) session.sendMessage(new TextMessage(line));
            } catch (IOException e) {
                sessions.remove(session.getId()); // gone; afterConnectionClosed follows
            }
        }
    }
}
```

### Registering handlers

- `registry.addHandler(handler, "/path", ...)` takes one or more paths. They may have `*` and
  `**`, as in `"/rooms/*"`. A handler or interceptor that is a component is the component itself,
  not a copy.
- `addInterceptors` takes up to four `HandshakeInterceptor`s at a time.
  `beforeHandshake` returning `false` refuses the client, with the status that it set on the
  `response`. What it puts in `attributes` is in `session.getAttributes()`.
- **Origin.** Browsers don't apply [CORS](#cors) to WebSockets, so the server checks the
  `Origin` header itself. By default only pages of the server's own origin may connect, and
  others get `403`. `setAllowedOrigins("https://shop.example.com")` or
  `setAllowedOriginPatterns("https://*.example.com")` let others in besides; `"*"` allows any
  page. A client that sends no `Origin`, as programs other than browsers don't, is let in.
- A handler that implements `SubProtocolCapable` has `getSubProtocols()`; the first that the
  client offers is used, and `session.getAcceptedProtocol()` names it.

### Handlers

Extend `TextWebSocketHandler` and override what you need: `afterConnectionEstablished`,
`handleTextMessage`, `handlePongMessage`, `handleTransportError` and `afterConnectionClosed`.
Or implement `WebSocketHandler`, which has `handleMessage` in place of the two `handle...Message`
methods. All of them may throw. An exception is logged and closes the session with `1011`.
`afterConnectionClosed` is called exactly once for every session that was established.

There are no byte arrays in Coil, so a binary message closes the session with `1003`.

### Sessions

A `WebSocketSession` is a handle: copies are the same session, and it can be a map value, a
field, or used by a lambda on any thread, such as one of a [timer](applications.md#timers) or an
[`@Async` method](applications.md#asynchronous-methods).

| Method | |
| --- | --- |
| `getId()`, `getUri()`, `getRemoteAddress()` | `getUri` is the path with the query |
| `getHandshakeHeaders()`, `getHandshakeHeader(name)` | The headers of the handshake |
| `getPrincipal()` | Who [logged in](security.md#websockets), or `null` |
| `getAttributes()` | The session's own `WebSocketAttributes`: `get`, `getOrDefault`, `put`, `remove`, `containsKey`, `size`, `isEmpty`, `keySet`. It is shared, not a `Map` copy, and safe to use from several threads |
| `sendMessage(message)` | A `TextMessage`, `PingMessage` or `PongMessage`. Throws `IOException` if the connection is broken, and `IllegalStateException` once the session is closed |
| `isOpen()`, `close()`, `close(status)` | `afterConnectionClosed` is called afterwards, on another thread |
| `setTextMessageSizeLimit(n)` | The largest message this session accepts, in bytes |

### Slow clients

`sendMessage` on a plain session returns when the message is handed to the network. A client
that doesn't read makes it wait, for up to 20 seconds, after which the session is closed and
`IOException` thrown, as with Tomcat. In a broadcast that holds up everyone else.

`new ConcurrentWebSocketSessionDecorator(session, sendTimeLimit, bufferSizeLimit)` is a session
whose `sendMessage` never waits: messages queue until the client takes them. When a send has
taken longer than `sendTimeLimit` milliseconds, or more than `bufferSizeLimit` bytes are queued,
the session is closed with `CloseStatus.SESSION_NOT_RELIABLE` (4500) and `sendMessage` throws
`SessionLimitExceededException`, which needs no `catch`. With a fourth argument,
`ConcurrentWebSocketSessionDecorator.OverflowStrategy.DROP`, a full buffer drops the oldest
queued messages and keeps the session; the time limit still applies. The limits are checked when
a message is sent.

### Close codes

`CloseStatus` has Spring's constants, and `new CloseStatus(4001, "reason")` makes your own.
`afterConnectionClosed` gets these from the server:

| Code | When |
| --- | --- |
| `1000` and others | What the client, or your `close`, sent |
| `1001` | The server is shutting down |
| `1002`, `1007` | The client broke the protocol, or sent text that isn't UTF-8 |
| `1003` | A binary message |
| `1005` | The client closed without a code |
| `1006` | The connection was lost, or a plain send gave up; `handleTransportError` is called first |
| `1009` | A message over the size limit |
| `1011` | A handler threw |
| `4500` | A decorator's limit |

### Limits

- A message may have **8192 bytes**, as in Tomcat. Raise it for a session with
  `session.setTextMessageSizeLimit`, or for all of them with
  `server.servlet.context-parameters.org.apache.tomcat.websocket.textBufferSize`.
- A handler that falls behind doesn't make the server store more and more: after 64 waiting
  messages, or 64 KB (twice the size limit, if that is more), the server stops reading from that
  client until the handler catches up.
- Extensions, such as compression, aren't negotiated.
- The server sends no pings by itself. `session.sendMessage(new PingMessage())`, for instance
  from a [`@Scheduled` method](applications.md#scheduled-methods), finds clients that have gone
  without closing.
- On shutdown every session is closed with `1001`.

### WebSockets and threads

- An open connection holds no thread, so thousands of idle ones are cheap.
- Callbacks run on the [request threads](#threads). Those of one session run one at a time and
  in order; those of different sessions run at the same time. A handler that blocks keeps its
  thread until it returns.
- A handler or interceptor whose methods change its fields, such as the map of sessions above,
  is [locked like a component](#threads): its callbacks for all sessions run one at a time. Keep
  them short, and send through a decorator, or one slow client holds up all the others.
- `close()` and a failing `sendMessage` don't call your callbacks on the calling thread, so they
  are safe to use while iterating over your sessions.

## The server

- It speaks HTTP/1.1 with keep-alive. There is no HTTPS, so put a reverse proxy such as nginx
  in front of it.
- **Uploads and large bodies are read after the filters.** A multipart body, or one over
  64 KB, is read only when the [security chain and the filters](security.md#filters) have let
  the request through, so a client without access gets `401`, `403` or `404` and nothing is
  written. `Expect: 100-continue` is answered when the body is wanted.
- Such a body is read by the thread that handles the request. At most half of
  [`server.threads.max`](#threads) read one at the same time, so slow uploads can't use every
  thread. Others wait, and get `503` after 60 seconds. An upload that stalls for
  `server.tomcat.connection-timeout`, or stays under 1 KB a second after the first minute, gets
  `408`. Bodies that have arrived in whole don't wait.
- A [`FileSystemResource`](#files) and a file of a [static folder](#static-folders) are sent by the
  server itself, so slow downloads don't keep threads busy. A stream, or a `Resource` of your own,
  holds its thread until it ends. A client that accepts no data for 60 seconds is disconnected.
- Set the port and address with `server.port` and `server.address`. See
  [all settings](applications.md#settings-that-coil-reads).
- Ctrl+C or `SIGTERM` lets the current requests and downloads finish, for up to 30 seconds, then
  closes the application.

### Threads

Requests are handled **at the same time**, each on a thread of its own. `server.threads.max`
is the limit, 200 by default. More requests than that wait.

All of them share your components. You can still keep data in a component's fields:

```java
// src/shop/Visits.cl
module shop;

import coil.boot.Component;
import coil.util.Map;

@Component
public class Visits {
    private Map<String, Int> counts = new Map<>();

    public Int add(String page) {
        counts.put(page, counts.getOrDefault(page, 0) + 1);
        return counts.get(page);
    }
}
```

- **If a component's methods change its fields, Coil runs its methods one at a time.** A thread
  that calls one waits until the others are done with that component, as if every method were
  `synchronized`. Spring doesn't do this.
- Components that only read their fields don't wait. Most controllers, and services that only
  use repositories, are like that. Neither injected components nor what `@PostConstruct` sets
  count as changes.
- So keep fields that change in a small component of their own. In a controller, they would make
  all its requests wait for each other.
- Two calls are two steps. Between `visits.has(x)` and `visits.add(x)`, another request can run.
  Write one method that does both.
- The lock covers methods, not fields. Don't read or write another component's fields directly.

Static fields aren't protected. Change and read them in
[`static synchronized` methods](language.md#synchronized-methods). `coil` warns if a component
changes one elsewhere.

[`@Scheduled` methods](applications.md#scheduled-methods) and `main`, which continues after
`run` returns, have threads of their own, and the same rules apply.

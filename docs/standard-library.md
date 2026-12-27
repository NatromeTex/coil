# Standard library

The library follows `java.lang`, `java.util` and `java.time`, with the same method names and
behaviour. This page lists what exists. `coil.boot` is described in
[Applications](applications.md), `coil.web`, `coil.http` and `coil.json` in [Web](web.md), `coil.data` in
[Databases](database.md), and the logins and access rules of `coil.security` in
[Web security](security.md).

| Package | Contents |
| --- | --- |
| no import needed | `String`, `Int`, `Double`, `Float`, `Boolean`, `Char`, `Object`, `Class`, `Runnable`, `Comparable` |
| `coil` | `Logger`, `Getter`, `Setter`, `AccessLevel` |
| `coil.util` | `List`, `Set`, `Map`, `Collection`, `Iterable`, `Comparator`, `Math`, `Objects`, `Optional`, `Random`, `UUID`, `Date`, `DateTime`, `Instant`, `Duration` |
| `coil.json` | `ObjectMapper`, `ObjectWriter`, `TypeReference`, `JsonNode`, `ObjectNode`, `ArrayNode`; the [annotations](web.md#annotations) |
| `coil.security` | `PasswordEncoder`, `BCryptPasswordEncoder`, `Pbkdf2PasswordEncoder`, `SCryptPasswordEncoder`, `Argon2PasswordEncoder`, `DelegatingPasswordEncoder`, `NoOpPasswordEncoder`, `PasswordEncoderFactories`, `Encryptors`, `TextEncryptor`, `KeyGenerators`, `StringKeyGenerator`, `DigestUtils`, `HmacUtils`, `SecureRandom`, `Base64`, `Hex` |
| `coil.security.jwt` | `JwtEncoder`, `JwtDecoder`, `NimbusJwtEncoder`, `NimbusJwtDecoder`, `JwtClaimsSet`, `JwsHeader`, `JwtEncoderParameters`, `Jwt`, `MacAlgorithm`, `SignatureAlgorithm`; `JwtValidators`, `JWKSet`, `JwtDecoders` and [what goes with them](#more-checks); for resource servers `JwtAuthenticationToken`, `JwtAuthenticationConverter`, `JwtGrantedAuthoritiesConverter` |
| `coil.io` | `Path`, `Files`, `InputStream`, `OutputStream`, `BufferedReader`, `Resource`, `FileSystemResource` |
| `coil.lang` | [`ProcessBuilder`, `Process`](#processes); the exception classes |
| `coil.util.concurrent` | [`Semaphore`, `Permit`](#semaphores) |
| `coil.util.function` | `Function`, `BiFunction`, `Supplier`, `Consumer`, `BiConsumer`, `Predicate` |

Values of the builtin, collection, date and helper types also have `toString()`,
`equals(...)` and `hashCode()`.

## Strings and builtin types

### `String`

| Methods | |
| --- | --- |
| Inspect | `length()`, `isEmpty()`, `isBlank()`, `charAt(i)`, `indexOf(s[, from])`, `lastIndexOf(s)`, `contains(s)`, `startsWith(s)`, `endsWith(s)` |
| Compare | `equals(s)`, `equalsIgnoreCase(s)`, `compareTo(s)` |
| Derive | `substring(from[, to])`, `replace(a, b)`, `repeat(n)`, `trim()`, `strip()`, `toUpperCase()`, `toLowerCase()`, `split(separator)` |
| Static | `String.join(delimiter, ...)`, `String.valueOf(x)`, `String.format(format, ...)` |

`indexOf`, `lastIndexOf` and `replace` also take `Char`s.

Differences from Java:

- `split` takes plain text, not a regular expression, and returns a `List<String>`.
- Lengths and indexes count Unicode code points, so an emoji such as 🙂 has length 1.
- `"a".equals(5)` is a compile error.
- `format` supports `%s %S %d %x %X %f %e %E %c %b %B %n %%` with flags, width and precision.
- Upper and lower case cover Latin, Greek and Cyrillic letters.

```java
List<String> parts = "a,b,c".split(",");
log.info(String.join("-", parts));                          // a-b-c
log.info(String.format("%05.2f|%-4s|", 3.14159, "x"));      // 03.14|x   |
```

### Numbers, `Boolean` and `Char`

| Type | Static | Instance |
| --- | --- | --- |
| `Int` | `parseInt(s)`, `compare(a, b)`, `MAX_VALUE`, `MIN_VALUE` | `compareTo(n)` |
| `Double` | `parseDouble(s)`, `compare(a, b)`, `MAX_VALUE`, `MIN_VALUE`, `POSITIVE_INFINITY`, `NEGATIVE_INFINITY`, `NaN` | `compareTo(n)`, `isNaN()`, `isInfinite()` |
| `Float` | `parseFloat(s)`, `compare(a, b)`, `MAX_VALUE`, `MIN_VALUE` | `compareTo(n)`, `isNaN()`, `isInfinite()` |
| `Boolean` | `parseBoolean(s)`, `compare(a, b)` | `compareTo(b)` |
| `Char` | `isDigit(c)`, `isLetter(c)`, `isLetterOrDigit(c)`, `isWhitespace(c)`, `isUpperCase(c)`, `isLowerCase(c)`, `toUpperCase(c)`, `toLowerCase(c)`, `compare(a, b)` | `compareTo(c)` |

`parseInt`, `parseDouble` and `parseFloat` throw `NumberFormatException` for invalid text. In a
web handler, a typed [request parameter](web.md#parameters) answers `400` for you.

## Collections

`List`, `Set` and `Map` are classes, not interfaces. `Set` and `Map` keep the order in which
elements were added.

```java
List<String> names = new List<>();
names.add("ann");

Set<Int> ids = Set.of(1, 2, 3);
Map<String, Int> ages = Map.of("ann", 30, "bob", 41);

for (Map.Entry<String, Int> e : ages.entrySet()) {
    log.info("{} is {}", e.getKey(), e.getValue());
}
```

**Collections are values.** Assigning one copies it and everything in it, and `get` returns a
copy of the element. [Changes that get lost](coming-from-spring.md#changes-that-get-lost)
shows what that means in practice.

| Type | Methods |
| --- | --- |
| All three | `size()`, `isEmpty()`, `clear()`, `forEach(action)` |
| `List<T>` | `get(i)`, `set(i, x)`, `add(x)`, `add(i, x)`, `addAll(c)`, `remove(i)`, `removeIf(test)`, `contains(x)`, `indexOf(x)`, `lastIndexOf(x)`, `subList(from, to)`, `sort()`, `sort(comparator)` |
| `Set<T>` | `add(x)`, `addAll(c)`, `remove(x)`, `removeIf(test)`, `contains(x)` |
| `Map<K, V>` | `get(k)`, `getOrDefault(k, v)`, `put(k, v)`, `putIfAbsent(k, v)`, `putAll(m)`, `remove(k)`, `containsKey(k)`, `containsValue(v)`, `keySet()`, `values()`, `entrySet()` |
| `Map.Entry<K, V>` | `getKey()`, `getValue()` |

- **Create** with `new List<>()`, from another collection with `new List<>(c)` or
  `new Set<>(c)`, from another map with `new Map<>(m)`, or with `List.of(...)`,
  `Set.of(...)` and `Map.of(k, v, ...)` (up to 10 pairs). The `of` methods reject `null`, and
  for `Set` and `Map` also duplicates. Their results can be modified.
- **`Collection<T>`** is the common supertype of `List` and `Set`, useful as a parameter type.
  `map.values()` returns one: copy it with `new List<>(map.values())` to get a list.
- **`keySet()`, `values()`, `entrySet()` and `subList()`** return copies, so changing them
  doesn't change the original.
- **`list.remove(i)`** takes an index. Remove by value with `list.removeIf(x -> x == value)`.
- **`sort()`** needs elements with a natural order: builtins, date and time types, or your
  own classes that implement `Comparable`.
- **Your own classes** need `equals(Object)` and `hashCode()` to work as `Map` keys, as `Set`
  elements, or with `contains` and `indexOf`.

## Functional interfaces

| Interface | Method | Also has |
| --- | --- | --- |
| `Function<T, R>` | `R apply(T)` | |
| `BiFunction<T, U, R>` | `R apply(T, U)` | |
| `Supplier<T>` | `T get()` | |
| `Consumer<T>` | `void accept(T)` | |
| `BiConsumer<T, U>` | `void accept(T, U)` | |
| `Predicate<T>` | `Boolean test(T)` | `negate()` |
| `Runnable` | `void run()` | |
| `AutoCloseable` | `void close() throws Exception` | Resources of [`try`](language.md#try-with-resources) |
| `Comparable<T>` | `Int compareTo(T)` | |
| `Comparator<T>` (in `coil.util`) | `Int compare(T, T)` | `reversed()`, `thenComparing(other)` |

## Dates and times

| Type | In Java | Is |
| --- | --- | --- |
| `Date` | `LocalDate` | A day: `2026-12-05` |
| `DateTime` | `LocalDateTime` | A day and time, without a zone: `2026-12-05T14:03:07` |
| `Instant` | `Instant` | A point in time, in UTC: `2026-12-05T14:03:07Z` |
| `Duration` | `Duration` | A length of time: `PT8H6M` |

```java
Date due = Date.of(2026, 1, 31).plusMonths(1);              // 2026-02-28
DateTime start = DateTime.parse("2026-12-05T14:03:07");
log.info(start.format("dd MMM yyyy, HH:mm"));               // 05 Dec 2026, 14:03

Duration took = Duration.between(start, start.plusMinutes(90));
log.info("{} = {} minutes, due {}", took, took.toMinutes(), due);
```

Every type has `compareTo` and `parse(text)`, and all but `Duration` have `now()`, `isBefore`
and `isAfter`.

| Type | Create | Read | Change (returns a new value) |
| --- | --- | --- | --- |
| `Date` | `of(y, m, d)`, `ofEpochDay(n)` | `getYear`, `getMonthValue`, `getDayOfMonth`, `getDayOfYear`, `getDayOfWeek`, `lengthOfMonth`, `lengthOfYear`, `isLeapYear`, `toEpochDay`, `format(pattern)` | `plus…`/`minus…` with `Days`, `Weeks`, `Months`, `Years`; `atStartOfDay()`, `atTime(h, m[, s])` |
| `DateTime` | `of(y, m, d, h, min[, s[, nanos]])` | `getYear`, `getMonthValue`, `getDayOfMonth`, `getDayOfYear`, `getDayOfWeek`, `getHour`, `getMinute`, `getSecond`, `getNano`, `toDate`, `format(pattern)` | `plus…`/`minus…` with `Years`, `Months`, `Weeks`, `Days`, `Hours`, `Minutes`, `Seconds`, `Nanos`; `plus(duration)`, `minus(duration)` |
| `Instant` | `ofEpochMilli(n)`, `ofEpochSecond(n[, nanos])`, `EPOCH` | `toEpochMilli`, `getEpochSecond`, `getNano` | `plus…`/`minus…` with `Seconds`, `Millis`, `Nanos`; `plus(duration)`, `minus(duration)` |
| `Duration` | `ofDays`, `ofHours`, `ofMinutes`, `ofSeconds`, `ofMillis`, `ofNanos`, `parse("PT1H30M")`, `between(a, b)`, `ZERO` | `toDays`, `toHours`, `toMinutes`, `toSeconds`, `toMillis`, `toNanos`, `getSeconds`, `getNano`, `isZero`, `isNegative` | `plus`, `minus`, `multipliedBy(n)`, `negated()`, `abs()` |

- `now()` for `Date` and `DateTime` uses the system's time zone. There are no types with a
  time zone yet.
- `parse` accepts ISO-8601 only. An `Instant` must end in `Z`.
- `Duration.between` takes two `Instant`s or two `DateTime`s.
- `getDayOfWeek()` returns a `String`, such as `"SATURDAY"`.
- `format` patterns accept the letters `y u M L d D E a H h k K m s S`, and text in single
  quotes. Names are in English.

## `Optional`

`Optional<T>` is a value that may be missing, as [repositories](database.md#repositories) return.

```java
Optional<Customer> found = customers.findByEmail("ann@example.org");
String name = found.map(c -> c.getFullName()).orElse("nobody");
Customer c = found.orElseThrow(() -> new IllegalArgumentException("no such customer"));
```

| | Members |
| --- | --- |
| Create | `of(x)`, `ofNullable(x)`, `empty()` |
| Read | `isPresent()`, `isEmpty()`, `get()`, `orElse(x)`, `orElseGet(supplier)`, `orElseThrow([supplier])` |
| Use | `ifPresent(consumer)`, `ifPresentOrElse(consumer, runnable)`, `filter(predicate)`, `map(function)`, `flatMap(function)` |

A web handler that returns an empty `Optional` answers `null`.

## Helpers

| Class | Members |
| --- | --- |
| `Math` | `abs`, `min`, `max`, `pow`, `sqrt`, `floor`, `ceil`, `round`, `PI`, `E` |
| `Objects` | `equals(a, b)`, `hash(...)`, `hashCode(x)`, `isNull(x)`, `nonNull(x)`, `requireNonNull(x[, message])`, `toString(x[, default])` |
| `Random` | `new Random([seed])`, `nextInt([bound])`, `nextInt(from, to)`, `nextDouble()`, `nextBoolean()`, `setSeed(n)` |
| `UUID` | `randomUUID()`, `fromString(s)`, `compareTo(u)` |
| `Arrays` | `toString(a)`, `deepToString(a)`, `sort(a[, comparator])`, `fill(a, x)`, `asList(a)`, `copyOf(a, n)`, `copyOfRange(a, from, to)`, `equals(a, b)`, `hashCode(a)` |

`Random` is not suitable for passwords or tokens: use [`SecureRandom`](#security). With the same
seed it gives the same numbers as Java's.

## JSON

`coil.json.ObjectMapper` is Jackson's, for any program, with or without a web server. It converts
values as [responses and request bodies](web.md#json) do, with the same annotations.

```java
// src/demo/Main.cl
entry demo.Main;

import coil.Logger;
import coil.json.JsonNode;
import coil.json.ObjectMapper;
import coil.json.ObjectNode;
import coil.json.TypeReference;
import coil.util.List;
import coil.util.Map;

record Movie(String title, Int year) {}

@Logger
public class Main {
    static void main() throws JsonProcessingException {
        ObjectMapper mapper = new ObjectMapper();

        String json = mapper.writeValueAsString(new Movie("Heat", 1995));
        Movie movie = mapper.readValue(json, Movie.class);
        List<Movie> movies = mapper.readValue("[" + json + "]", new TypeReference<List<Movie>>() {});
        Map<String, String> names = mapper.readValue("{\"en\":\"Heat\"}",
                new TypeReference<Map<String, String>>() {});
        log.info("{} {} {}", movie.title(), movies.size(), names.get("en"));

        // Without a class.
        ObjectNode message = mapper.createObjectNode();
        message.put("type", "state");
        message.put("seq", 1);
        JsonNode received = mapper.readTree(message.toString());
        log.info("{} {}", received.path("type").asText(), received.path("missing").asInt(-1));
    }
}
```

In a component, `@Autowired ObjectMapper mapper;` or a constructor parameter gets one, without a
`@Bean` method.

| | Methods |
| --- | --- |
| `ObjectMapper` | `writeValueAsString(x)`, `readValue(text, X.class)`, `readValue(text, typeReference)`, `readTree(text)`, `valueToTree(x)`, `treeToValue(node, X.class)`, `createObjectNode()`, `createArrayNode()`, `writerWithDefaultPrettyPrinter()` |
| `JsonNode` | `get(name)`, `get(index)`, `path(name)`, `path(index)`, `has(name)`, `has(index)`, `size()`, `isEmpty()`, `fieldNames()`, `elements()`, `toString()`, `toPrettyString()` |
| Its kind | `isObject()`, `isArray()`, `isTextual()`, `isNumber()`, `isBoolean()`, `isNull()`, `isMissingNode()` |
| Its value | `asText([default])`, `asInt([default])`, `asDouble([default])`, `asBoolean([default])` |
| `ObjectNode` | `put(name, value)`, `set(name, node)`, `putNull(name)`, `remove(name)` |
| `ArrayNode` | `add(value or node)`, `addNull()`, `remove(index)` |

- **Generic types** are named with `new TypeReference<List<Movie>>() {}`. `X.class` is for the others.
- `get` returns `null` for what isn't there. `path` returns a missing node instead, so calls can be
  chained: `node.path("a").path("b").asInt()`. `fieldNames()` and `elements()` are `List`s.
- **Nodes are values,** like other objects. `set` and `add` put in a copy, and changing a copy
  leaves the original as it was. `put`, `set` and `add` return nothing, so they can't be chained.
- **Failures** throw `JsonProcessingException`, a checked `IOException`, whose message says what
  was wrong and at which line and column. Documents nested more than 512 deep are refused.

## Files and streams

`coil.io` follows `java.io` and `java.nio.file`.

```java
// src/demo/Main.cl
entry demo.Main;

import coil.Logger;
import coil.io.BufferedReader;
import coil.io.Files;
import coil.io.OutputStream;
import coil.io.Path;
import coil.lang.IOException;

@Logger
public class Main {
    public static void main() throws IOException {
        Path dir = Files.createDirectories(Path.of("data", "notes"));
        Path file = dir.resolve("today.txt");

        try (OutputStream out = Files.newOutputStream(file)) {
            out.write("first\n");
            out.write("second\n");
        }
        try (BufferedReader reader = new BufferedReader(Files.newInputStream(file))) {
            String line = reader.readLine();
            while (line != null) {
                log.info("{}", line);
                line = reader.readLine();
            }
        }
        log.info("{} bytes in {}", Files.size(file), Files.list(dir));
    }
}
```

| Class | Members |
| --- | --- |
| `Path` | `Path.of(first, more...)`, `resolve(name or path)`, `getParent()`, `getFileName()`, `toAbsolutePath()`, `normalize()`, `startsWith(path)`, `toString()`, `equals`, `hashCode()`, `compareTo(p)` |
| `Files` | `exists`, `isDirectory`, `isRegularFile`, `size`, `getLastModifiedTime`; `readString`, `readAllLines`, `writeString`; `newInputStream`, `newOutputStream`; `createDirectory`, `createDirectories`, `delete`, `deleteIfExists`, `move`, `copy`; `list`, `walk` |
| `InputStream` | `read()` (`-1` at the end), `transferTo(out)`, `close()` |
| `OutputStream` | `write(Int)` (one byte), `write(String)` (as UTF-8), `flush()`, `close()` |
| `BufferedReader` | `new BufferedReader(in)`, `readLine()` (`null` at the end), `readAllAsString()`, `close()` |
| `Resource` | `exists()`, `contentLength()`, `lastModified()`, `getFilename()`, `getInputStream()` |
| `FileSystemResource` | `new FileSystemResource(name or path)` |

- **Streams and readers are not copied.** Unlike [other objects](coming-from-spring.md#objects-are-values),
  every variable that holds one refers to the same stream. Close them with
  [`try` with resources](language.md#try-with-resources).
- There are **no byte arrays**. Move binary data with `transferTo` and `Files.copy`.
- A `Path` separates names with `/` on every system, and Windows accepts it.
- `Files.move(from, to)` **replaces** the target, like Java's `REPLACE_EXISTING`.
  `Files.copy(from, to)` and `Files.copy(in, to)` fail if the target exists.
- `list` and `walk` return a sorted `List<Path>`. `walk` includes the directory it starts at, and
  doesn't follow links to directories.
- Failures throw `IOException`. Its subclasses in `coil.lang` are `NoSuchFileException`,
  `FileAlreadyExistsException`, `DirectoryNotEmptyException`, `NotDirectoryException` and
  `FileSystemException`, for example when access is denied.

## Processes

`ProcessBuilder` and `Process` of `coil.lang` run other programs, as Java's do. A program is
started directly, **never through a shell**, so no argument is read as a command.

```java
// src/demo/Probe.cl
module demo;

import coil.io.Path;
import coil.lang.IOException;
import coil.lang.InterruptedException;
import coil.lang.Process;
import coil.lang.ProcessBuilder;

public class Probe {
    public static String describe(Path video) throws IOException, InterruptedException {
        ProcessBuilder command = new ProcessBuilder("ffprobe", "-v", "error", "-of", "json",
            "-show_format", "-show_streams", video.toString());
        command.redirectError(ProcessBuilder.Redirect.DISCARD);
        try (Process p = command.start()) {
            String json = p.inputReader().readAllAsString();
            p.waitFor();
            return json;
        }
    }
}
```

| `ProcessBuilder` | |
| --- | --- |
| `new ProcessBuilder(program, arguments...)`, or with a `List<String>` | The command. `command(...)` replaces it, `command()` returns it |
| `directory(path)` | The working directory. By default this program's |
| `putEnvironment(name, value)`, `removeEnvironment(name)`, `clearEnvironment()` | Changes to the environment, which starts as this program's. In place of Java's `environment()` map |
| `redirectErrorStream(true)` | Error output goes to the same stream as the other output |
| `redirectOutput(to)`, `redirectError(to)` | `ProcessBuilder.Redirect.PIPE` (the default), `INHERIT` (this program's own output) or `DISCARD` |
| `start()` | Throws `IOException`, `Cannot run program "x": ...`, if it can't be started |

A `ProcessBuilder` is a value, like [other objects](coming-from-spring.md#objects-are-values).
Its setters change it and return a **copy** to chain on. So
`new ProcessBuilder("x").directory(dir).start()` works, but in a statement of its own, such as
`command.directory(dir).redirectErrorStream(true);`, only the first call changes `command`. Call
the setters one at a time there.

| `Process` | |
| --- | --- |
| `inputReader()`, `getInputStream()` | What the program writes: as a [`BufferedReader` or an `InputStream`](#files-and-streams) |
| `errorReader()`, `getErrorStream()` | Its error output |
| `getOutputStream()` | Its input. `close()` it to end the input |
| `waitFor()` | Waits for the end, returns the exit code |
| `waitFor(duration)` | Waits that long at most; `false` if it is still running |
| `exitValue()`, `isAlive()`, `pid()` | `exitValue()` throws `IllegalThreadStateException` while it runs |
| `destroy()`, `destroyForcibly()` | Asks it to end (`SIGTERM`), or kills it. Windows can only kill |
| `close()` | Ends it if it is still running: `SIGTERM`, then `SIGKILL` after 2 seconds. Closes its streams |

- **A `Process` is not copied**: every variable that holds one means the same process.
- **Use `try` with resources.** Coil has no `finally`, and `close()` is what makes sure that a
  program ends when an exception leaves the block.
- A `Process` that you drop without `close()` goes on running.
- **Read what it writes, or discard it.** As in Java, a program that writes more than a pipe
  holds (some 64 KB) waits until it is read. If you read only its output, use
  `redirectError(ProcessBuilder.Redirect.DISCARD)` or `redirectErrorStream(true)`.
- A child gets only its three standard streams, not this program's files or connections.
- The exit code of a program that a signal ended is 128 plus the signal's number, on Linux and
  macOS. On Windows, a destroyed program's is 1.
- Ctrl+C in a terminal reaches child processes too, as with Java.
- The program is looked for on this program's `PATH`, also when you change the child's.
- **Windows batch files (`.bat`, `.cmd`) are refused** with an `IOException`. Windows runs them
  with `cmd.exe`, which would read parts of their arguments as commands. Start `cmd.exe` yourself
  if you need that, and never with text from a client.

## Semaphores

`Semaphore` of `coil.util.concurrent` limits how many threads do something at once, such as how
many videos are converted at the same time. It works as Java's: `new Semaphore(permits)` or
`new Semaphore(permits, true)` for a fair one, `acquire()`, `acquire(n)`, `tryAcquire()`,
`tryAcquire(n)`, `tryAcquire(duration)`, `release()`, `release(n)`, `availablePermits()`,
`getQueueLength()`, `hasQueuedThreads()` and `isFair()`. `acquire` and `tryAcquire(duration)`
throw `InterruptedException`.

Java releases a permit in `finally`. Coil has none, so it **adds** `Permit`, which
[`try` with resources](language.md#try-with-resources) releases:

| Method | Returns |
| --- | --- |
| `acquirePermit()` | A `Permit`, after waiting for one |
| `tryAcquirePermit()`, `tryAcquirePermit(duration)` | A `Permit`, or `null` if none is free (in time) |

```java
// src/demo/Converter.cl
module demo;

import coil.lang.InterruptedException;
import coil.util.concurrent.Permit;
import coil.util.concurrent.Semaphore;

public class Converter {
    private final Semaphore slots = new Semaphore(2);

    public Boolean convert() throws InterruptedException {
        try (Permit permit = slots.tryAcquirePermit()) {
            if (permit == null) return false; // too busy
            // ... the work ...
            return true;
        }
    }
}
```

Closing a `Permit` twice releases it once. `Semaphore`s and `Permit`s are not copied, and a
component that holds one is not [locked](web.md#threads) for calls on it, so other requests go on
while one waits.

## Security

`coil.security` works with texts, which it hashes, encrypts and encodes as UTF-8. Its classes
are Spring Security's and Commons Codec's, and what they store can be read by them. Securing
an application's requests is described in [Web security](security.md).

### Passwords

Store what `encode` returns, and check a login with `matches`:

```java
// src/shop/Logins.cl
module shop;

import coil.boot.Component;
import coil.security.PasswordEncoder;
import coil.security.PasswordEncoderFactories;
import coil.security.SecureRandom;

@Component
public class Logins {
    private PasswordEncoder encoder = PasswordEncoderFactories.createDelegatingPasswordEncoder();

    public String register(String password) {
        return encoder.encode(password);        // {bcrypt}$2a$10$...
    }

    public Boolean login(String password, String stored) {
        return encoder.matches(password, stored);
    }

    public Boolean needsNewHash(String stored) {
        return encoder.upgradeEncoding(stored); // made by an older encoder, or with lower costs
    }

    public String newToken() {
        return SecureRandom.nextToken(32);
    }
}
```

Each encoder is a `PasswordEncoder`, with `encode(password)`, `matches(password, stored)` and
`upgradeEncoding(stored)`. Your own classes can implement it too.

| Class | Creating one | Stores |
| --- | --- | --- |
| `BCryptPasswordEncoder` | `new BCryptPasswordEncoder([strength])` | `$2a$10$...` |
| `Pbkdf2PasswordEncoder` | `new Pbkdf2PasswordEncoder([secret[, saltLength, iterations]])`, `defaultsForSpringSecurity_v5_5()`, `defaultsForSpringSecurity_v5_8()` | Hex digits |
| `SCryptPasswordEncoder` | `new SCryptPasswordEncoder(cpuCost, memoryCost, parallelization, keyLength, saltLength)`, `defaultsForSpringSecurity_v4_1()`, `defaultsForSpringSecurity_v5_8()` | `$e0801$...` |
| `Argon2PasswordEncoder` | `new Argon2PasswordEncoder(saltLength, hashLength, parallelism, memory, iterations)`, `defaultsForSpringSecurity_v5_2()`, `defaultsForSpringSecurity_v5_8()` | `$argon2id$v=19$m=16384,t=2,p=1$...` |
| `DelegatingPasswordEncoder` | `new DelegatingPasswordEncoder(idForEncode, encoders)`, `setDefaultPasswordEncoderForMatches(encoder)` | `{id}` and what that encoder stores |
| `NoOpPasswordEncoder` | `getInstance()` | The password itself. Only for tests |
| `PasswordEncoderFactories` | `createDelegatingPasswordEncoder()` | Spring Security's default: `{bcrypt}` for new passwords |

- `PasswordEncoderFactories.createDelegatingPasswordEncoder()` checks passwords stored by
  Spring Security with the ids `bcrypt`, `noop`, `pbkdf2`, `scrypt` and `argon2`, also with
  `@SpringSecurity_v5_8`. It has no `ldap`, `MD4`, `MD5`, `SHA-1` or `SHA-256` encoders, so
  `matches` throws an `IllegalArgumentException` for them, as for any unknown id.
- `strength` of bcrypt is 4 to 31, 10 by default, and each step takes twice as long. bcrypt
  takes passwords of up to 72 bytes. `encode` throws an `IllegalArgumentException` for longer
  ones.
- The `memory` of Argon2 is in KiB. With the default, each `encode` and `matches` uses 16 MiB,
  and scrypt's default uses 64 MiB. That is what makes them hard to guess, so size your server
  for the logins that run at the same time.
- `cpuCost` of scrypt must be a power of 2. `memoryCost` and `parallelization` are at most 255,
  so that they fit Spring Security's format.

### Hashes and encodings

| Class | Members |
| --- | --- |
| `DigestUtils` | `md5Hex(s)`, `sha1Hex(s)`, `sha224Hex(s)`, `sha256Hex(s)`, `sha384Hex(s)`, `sha512Hex(s)`, `sha3_224Hex(s)`, `sha3_256Hex(s)`, `sha3_384Hex(s)`, `sha3_512Hex(s)`, `isEqual(a, b)` |
| `HmacUtils` | `hmacMd5Hex(key, s)`, `hmacSha1Hex`, `hmacSha256Hex`, `hmacSha384Hex`, `hmacSha512Hex`, `hmacSha256Base64`, `hmacSha512Base64` |
| `SecureRandom` | `nextInt([bound])`, `nextHex(bytes)`, `nextToken(bytes)`, which is URL-safe. All static |
| `Base64` | `encode(s)`, `decode(s)`, `encodeUrlSafe(s)`, `decodeUrlSafe(s)` |
| `Hex` | `encode(s)`, `decode(s)` |

- MD5 and SHA-1 are broken. Use them only where another system asks for them, and none of
  `DigestUtils` for passwords.
- Compare tokens and signatures with `DigestUtils.isEqual`, whose time doesn't tell how much was
  right.

### Encryption

`Encryptors` makes a `TextEncryptor` from a password and a salt. It encrypts with AES-256, and
writes hex digits:

```java
String salt = KeyGenerators.string().generateKey();     // 16 hex digits: store it with the data
TextEncryptor encryptor = Encryptors.delux("a long password", salt);
String sealed = encryptor.encrypt("4111 1111 1111 1111");
String card = encryptor.decrypt(sealed);
```

| Member | |
| --- | --- |
| `Encryptors.delux(password, salt)` | AES-256-GCM. A changed text fails to decrypt. Prefer it |
| `Encryptors.text(password, salt)` | AES-256-CBC, which doesn't notice changes |
| `Encryptors.noOpText()` | Changes nothing. Only for tests |
| `TextEncryptor` | `encrypt(text)`, `decrypt(encrypted)`. Your own classes can implement it |
| `KeyGenerators.string()` | A `StringKeyGenerator`, whose `generateKey()` gives 8 random bytes as hex digits |

- The salt must be hex digits. The key is made from the password and the salt as in Spring
  Security, so Spring and Coil can read each other's texts.
- Each `encrypt` uses a new random IV, so the same text gives a different result each time.
- `decrypt` throws an `IllegalStateException` for a wrong password or a changed text.

### Key pairs, signatures and key exchange

`coil.security` has the classes of `java.security` and `javax.crypto`. **RSA**, **ECDSA** and
**ML-DSA** sign, and **ML-KEM** agrees on a secret with someone whose public key you have. ML-DSA
and ML-KEM are the post-quantum standards: they are meant to resist quantum computers, unlike RSA
and elliptic curves.

```java
KeyPair keys = KeyPairGenerator.getInstance("ML-DSA-65").generateKeyPair();

Signature signer = Signature.getInstance("ML-DSA");
signer.initSign(keys.getPrivate());
signer.update("pay 5 euros");
String signature = signer.sign();

Signature verifier = Signature.getInstance("ML-DSA");
verifier.initVerify(keys.getPublic());
verifier.update("pay 5 euros");
Boolean genuine = verifier.verify(signature);
```

RSA and elliptic curve keys sign with a hash, which is part of the name:

```java
KeyPairGenerator generator = KeyPairGenerator.getInstance("EC");
generator.initialize(new ECGenParameterSpec("secp256r1"));
KeyPair pair = generator.generateKeyPair();

Signature ecdsa = Signature.getInstance("SHA256withECDSA");
ecdsa.initSign(pair.getPrivate());
ecdsa.update("pay 5 euros");
String signed = ecdsa.sign();
```

With ML-KEM, the sender gets a secret and an encapsulation of it. Only the receiver's private key
turns the encapsulation into the same secret:

```java
KeyPair receiver = KeyPairGenerator.getInstance("ML-KEM-768").generateKeyPair();

// The sender, who has receiver.getPublic()
KEM.Encapsulated sent = KEM.getInstance("ML-KEM").newEncapsulator(receiver.getPublic()).encapsulate();
String salt = KeyGenerators.string().generateKey();
String sealed = Encryptors.delux(sent.key().getEncoded(), salt).encrypt("hello");

// The receiver, who gets sent.encapsulation(), salt and sealed
SecretKey secret = KEM.getInstance("ML-KEM").newDecapsulator(receiver.getPrivate())
    .decapsulate(sent.encapsulation());
String text = Encryptors.delux(secret.getEncoded(), salt).decrypt(sealed);
```

| Algorithm | Names | Without a size |
| --- | --- | --- |
| RSA | `RSA`, and `initialize(bits)` with 2048 to 8192 | 3072 bits |
| Elliptic curves | `EC`, and `initialize` with `new ECGenParameterSpec("secp256r1")`, `secp384r1` or `secp521r1`, or with 256, 384 or 521 | `secp384r1` |
| ML-DSA (FIPS 204) | `ML-DSA-44`, `ML-DSA-65`, `ML-DSA-87` | `ML-DSA` makes keys for `ML-DSA-65` |
| ML-KEM (FIPS 203) | `ML-KEM-512`, `ML-KEM-768`, `ML-KEM-1024` | `ML-KEM` makes keys for `ML-KEM-768` |

A `Signature` is named after the algorithm for ML-DSA. For the others it is `SHA256withRSA` or
`SHA256withECDSA`, also with `SHA384` and `SHA512`. `SHA256withECDSAinP1363Format` gives the two
numbers of the signature one after the other, as JWTs and browsers do.

| Class | Members |
| --- | --- |
| `KeyPairGenerator` | `getInstance(name)`, `initialize(params)` or `initialize(size)`, `generateKeyPair()` |
| `KeyPair` | `new KeyPair(publicKey, privateKey)`, `getPublic()`, `getPrivate()` |
| `PublicKey`, `PrivateKey` | `getAlgorithm()`, `getParams()`, `getFormat()`, `getEncoded()` |
| `KeyFactory` | `getInstance(name)`, `generatePublic(X509EncodedKeySpec)`, `generatePrivate(PKCS8EncodedKeySpec)` |
| `Signature` | `getInstance(name)`, `initSign(key)`, `initVerify(key)`, `update(text)`, `sign()`, `verify(signature)` |
| `KEM` | `getInstance(name)`, `newEncapsulator(publicKey)`, `newDecapsulator(privateKey)` |
| `KEM.Encapsulator`, `KEM.Encapsulated`, `KEM.Decapsulator` | `encapsulate()`; `key()` and `encapsulation()`; `decapsulate(text)` |
| `SecretKey` | `getEncoded()`, 32 bytes |

- **Where Java has a `byte[]`, Coil has a `String` in Base64**: `getEncoded()`, signatures and
  encapsulations. `update` takes text, and signs its UTF-8 bytes.
- To load a key, give its Base64 or the whole text of a PEM file to a key spec:
  `KeyFactory.getInstance("ML-DSA").generatePrivate(new PKCS8EncodedKeySpec(text))`. The formats
  are those of Java and OpenSSL (3.5 for ML-DSA and ML-KEM), so
  `openssl genpkey -algorithm ML-DSA-65` makes a key you can use. A file that starts with
  `BEGIN RSA PRIVATE KEY` or `BEGIN EC PRIVATE KEY` has an older format:
  `openssl pkcs8 -topk8 -nocrypt -in old.pem` converts it.
- `verify` returns `false` for anything that isn't the key's signature of the text, and then
  starts over.
- **`decapsulate` doesn't fail for a forged encapsulation.** It gives a different secret, so what
  you decrypt with it fails.
- `getEncoded()` of a private key or `SecretKey` is the secret itself: don't log it.
  `toString()` doesn't show it.
- Errors are `GeneralSecurityException`s, such as `InvalidKeyException`. Unlike in Java, you don't
  have to catch or declare them.
- ML-DSA signatures are long: 3228, 4412 or 6172 characters.
- Making an RSA key can take a few seconds. Load a saved one instead of making one at every start.
- `SHA1` and `MD5` signatures, RSA keys below 2048 bits and RSA encryption aren't available. For
  RSA-PSS, use [JWTs](#with-a-key-pair).

### JWT

`coil.security.jwt` makes and checks JSON Web Tokens signed with a secret or a
[key pair](#with-a-key-pair), with Spring Security's classes:

```java
// src/shop/Tokens.cl
module shop;

import coil.boot.Component;
import coil.security.jwt.Jwt;
import coil.security.jwt.JwtClaimsSet;
import coil.security.jwt.JwtDecoder;
import coil.security.jwt.JwtEncoder;
import coil.security.jwt.JwtEncoderParameters;
import coil.security.jwt.NimbusJwtDecoder;
import coil.security.jwt.NimbusJwtEncoder;
import coil.util.Instant;
import coil.util.List;

@Component
public class Tokens {
    private static final String SECRET = "at least 32 bytes of secret, for HS256";
    private JwtEncoder encoder = NimbusJwtEncoder.withSecretKey(SECRET).build();
    private JwtDecoder decoder = NimbusJwtDecoder.withSecretKey(SECRET).build();

    public String issue(String user) {
        Instant now = Instant.now();
        JwtClaimsSet claims = JwtClaimsSet.builder()
            .issuer("shop")
            .subject(user)
            .audience(List.of("web"))
            .issuedAt(now)
            .expiresAt(now.plusSeconds(3600))
            .claim("scope", "orders")
            .build();
        return encoder.encode(JwtEncoderParameters.from(claims)).getTokenValue();
    }

    public String user(String token) {
        Jwt jwt = decoder.decode(token);       // BadJwtException if it isn't valid
        return jwt.getSubject();
    }
}
```

| Class | Members |
| --- | --- |
| `NimbusJwtEncoder` | `withSecretKey(secret)`, then `.algorithm(MacAlgorithm)` and `.build()`; `withKeyPair(publicKey, privateKey)`, then `.algorithm(SignatureAlgorithm)` and `.build()`; `encode(parameters)` |
| `NimbusJwtDecoder` | `withSecretKey(secret)`, then `.macAlgorithm(MacAlgorithm)` and `.build()`; `withPublicKey(publicKey)`, then `.signatureAlgorithm(SignatureAlgorithm)` and `.build()`; `decode(token)` |
| `JwtEncoder`, `JwtDecoder` | Interfaces with `encode` and `decode`. A lambda or your own class can be one |
| `JwtClaimsSet.builder()` | `issuer`, `subject`, `audience(list)`, `issuedAt`, `expiresAt`, `notBefore`, `id`, `claim(name, value)`, `claims(map)`, `build()` |
| `JwsHeader.with(algorithm)` | `type`, `keyId`, `contentType`, `header(name, value)`, `build()` |
| `JwtEncoderParameters` | `from(claims)`, `from(header, claims)` |
| `Jwt` and `JwtClaimsSet` | `getSubject`, `getIssuer`, `getAudience`, `getIssuedAt`, `getExpiresAt`, `getNotBefore`, `getId`, `getClaims`, `getClaim(name)`, `getClaimAsString`, `getClaimAsBoolean`, `getClaimAsInstant`, `getClaimAsStringList`, `getClaimAsMap`, `hasClaim`. `Jwt` also has `getTokenValue` and `getHeaders` |
| `MacAlgorithm` | `HS256` (the default), `HS384`, `HS512` |
| `SignatureAlgorithm` | `RS256`, `RS384`, `RS512`, `PS256`, `PS384`, `PS512`, `ES256`, `ES384`, `ES512`, `ML_DSA_44`, `ML_DSA_65`, `ML_DSA_87` |

- The secret is a `String`, used as its UTF-8 bytes. It must have at least as many bits as the
  algorithm: 32 bytes for HS256, 48 for HS384 and 64 for HS512. `build()` throws an
  `IllegalArgumentException` otherwise.
- `claims(map)` takes a `Map<Object, Object>`, and names each claim by its key's `toString()`.
- Times are `Instant`s in Coil and seconds in the token. When a token is read, `aud` becomes a
  `List<String>`, and other numbers `Int` or `Double`, lists `List<Object>` and objects
  `Map<String, Object>`.
- `decode` checks the signature and the algorithm, and then `exp` and `nbf` with 60 seconds of
  leeway, as Spring does. It throws a `BadJwtException`, or for the times a
  `JwtValidationException`. `encode` throws a `JwtEncodingException`. All three are
  `JwtException`s.
- `JwsHeader.getAlgorithm()` is `null` for a `SignatureAlgorithm`. `getHeader("alg")` has the name
  of either.
- `setJwtValidator(validator)` on a `NimbusJwtDecoder` replaces the checks of `exp` and `nbf`: see
  below.

#### More checks

```java
NimbusJwtDecoder decoder = NimbusJwtDecoder.withSecretKey(SECRET).build();
decoder.setJwtValidator(JwtValidators.createDefaultWithValidators(
    new JwtIssuerValidator("https://login.example.com"),
    new JwtAudienceValidator("shop"),
    new JwtClaimValidator<Int>("level", level -> level != null && level > 2)));
```

| Validator | Checks |
| --- | --- |
| `JwtValidators.createDefault()` | `exp` and `nbf`, as a decoder does by itself |
| `JwtValidators.createDefaultWithIssuer(issuer)` | Those and `iss` |
| `JwtValidators.createDefaultWithValidators(validators...)` | Those and what you give it |
| `JwtTimestampValidator(leeway)` | `exp` and `nbf`, with this `Duration` instead of 60 seconds |
| `JwtIssuerValidator`, `JwtAudienceValidator`, `JwtClaimValidator<T>(name, test)` | One claim |
| `DelegatingOAuth2TokenValidator<Jwt>(validators...)` | All of these |

A lambda `Jwt -> OAuth2TokenValidatorResult` can be one too. A token that fails throws a
`JwtValidationException`. `DelegatingOAuth2TokenValidator` and the `OAuth2...` classes are in
`coil.security.oauth2`, the others in `coil.security.jwt`.

#### Sets of keys

A JWK set publishes public keys as JSON, so that others can check your tokens, and so that you can
change keys. Each has an id, which the token's `kid` header names:

```java
ECKey current = new ECKey.Builder(keys.getPublic()).privateKey(keys.getPrivate()).keyID("2026-12").build();
JWKSet set = new JWKSet(current);
JwtEncoder encoder = new NimbusJwtEncoder(new ImmutableJWKSet(set));
String json = set.toString();          // only the public keys

JwtDecoder decoder = NimbusJwtDecoder.withJwkSource(new ImmutableJWKSet(JWKSet.parse(json))).build();
```

- There are `RSAKey`, `ECKey` and, for ML-DSA, `AKPKey`.
- An encoder picks the key that fits the `JwsHeader`. If several do, give the header a `keyId`.
- A key's `toJSONString()` **includes the private key**. A `JWKSet`'s `toString()` doesn't.
- `NimbusJwtDecoder.withJwkSetUri(url).build()` loads the set from a server, and again when a token
  names a new key. `JwtDecoders.fromIssuerLocation(issuer)` finds it by OpenID Connect discovery, and
  also checks the issuer. See [HTTPS](security.md#https-to-other-servers) for the servers it reaches.

#### With a key pair

Only the holder of the private key can make tokens, and other services check them with the public
key:

```java
@Configuration
public class TokenConfig {
    @Bean
    public KeyPair keys(@Value("${jwt.public-key}") String pub, @Value("${jwt.private-key}") String priv) {
        KeyFactory factory = KeyFactory.getInstance("EC");
        return new KeyPair(factory.generatePublic(new X509EncodedKeySpec(pub)),
            factory.generatePrivate(new PKCS8EncodedKeySpec(priv)));
    }

    @Bean
    public JwtEncoder encoder(KeyPair keys) {
        return NimbusJwtEncoder.withKeyPair(keys.getPublic(), keys.getPrivate()).build();
    }

    @Bean
    public JwtDecoder decoder(KeyPair keys) {
        return NimbusJwtDecoder.withPublicKey(keys.getPublic()).build();
    }
}
```

| Key | Algorithms |
| --- | --- |
| RSA | `RS256`, which is the default, `RS384`, `RS512`, `PS256`, `PS384`, `PS512` |
| `secp256r1`, `secp384r1`, `secp521r1` | `ES256`, `ES384`, `ES512`: one for each curve |
| ML-DSA | `ML-DSA-44`, `ML-DSA-65`, `ML-DSA-87`: the key's own |

- For an RSA key, choose another algorithm on both sides: `.algorithm(SignatureAlgorithm.PS256)`
  for the encoder, and `.signatureAlgorithm(SignatureAlgorithm.PS256)` for the decoder.
- The decoder takes only its own algorithm. A token that names another one is refused.
- **ML-DSA tokens are long:** about 3300, 4500 or 6300 characters, for `ML-DSA-44`, `65` and `87`.
  A cookie holds 4096 characters. All headers of a request together may have 8 KB, unless you
  raise [`server.max-http-request-header-size`](applications.md#settings-that-coil-reads); a proxy
  in front of the server has a limit of its own.
- Spring Security has no ML-DSA of its own, so check
  that other readers of your tokens support it.

## Logging

`@Logger` on a class adds a `log` with `debug`, `info`, `warn` and `error`:

```java
log.info("{} of {} done", 3, 10);       // 3 of 10 done
```

Each `{}` takes the next argument. The first argument must be a `String`, so log a single
value with `log.info("{}", value)`. [Applications](applications.md#logging) explains how to
set levels and write [log files](applications.md#log-files).

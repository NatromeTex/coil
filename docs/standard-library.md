# Standard library

The library follows `java.lang`, `java.util` and `java.time`, with the same method names and
behaviour. This page lists what exists. `coil.boot` is described in
[Applications](applications.md), `coil.web`, `coil.http` and `coil.json` in [Web](web.md), and `coil.data` in
[Databases](database.md).

| Package | Contents |
| --- | --- |
| no import needed | `String`, `Int`, `Double`, `Float`, `Boolean`, `Char`, `Object`, `Class`, `Runnable`, `Comparable` |
| `coil` | `Logger`, `Getter`, `Setter`, `AccessLevel` |
| `coil.util` | `List`, `Set`, `Map`, `Collection`, `Iterable`, `Comparator`, `Math`, `Objects`, `Optional`, `Random`, `UUID`, `Date`, `DateTime`, `Instant`, `Duration` |
| `coil.security` | `BCryptPasswordEncoder`, `Pbkdf2PasswordEncoder`, `DigestUtils`, `HmacUtils`, `SecureRandom`, `Base64`, `Hex` |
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

## Security

`coil.security` works with texts, which it hashes and encodes as UTF-8.

**Passwords.** Store what `encode` returns, and check a login with `matches`:

```java
// src/shop/Logins.cl
module shop;

import coil.boot.Component;
import coil.security.BCryptPasswordEncoder;
import coil.security.SecureRandom;

@Component
public class Logins {
    private BCryptPasswordEncoder encoder = new BCryptPasswordEncoder();

    public String register(String password) {
        return encoder.encode(password);        // $2a$10$...
    }

    public Boolean login(String password, String stored) {
        return encoder.matches(password, stored);
    }

    public String newToken() {
        return SecureRandom.nextToken(32);
    }
}
```

| Class | Members |
| --- | --- |
| `BCryptPasswordEncoder` | `new BCryptPasswordEncoder([strength])`, `encode(password)`, `matches(password, encoded)`, `upgradeEncoding(encoded)` |
| `Pbkdf2PasswordEncoder` | `new Pbkdf2PasswordEncoder([secret[, saltLength, iterations]])`, `encode(password)`, `matches(password, encoded)` |
| `DigestUtils` | `md5Hex(s)`, `sha1Hex(s)`, `sha224Hex(s)`, `sha256Hex(s)`, `sha384Hex(s)`, `sha512Hex(s)`, `isEqual(a, b)` |
| `HmacUtils` | `hmacMd5Hex(key, s)`, `hmacSha1Hex`, `hmacSha256Hex`, `hmacSha384Hex`, `hmacSha512Hex`, `hmacSha256Base64`, `hmacSha512Base64` |
| `SecureRandom` | `nextInt([bound])`, `nextHex(bytes)`, `nextToken(bytes)`, which is URL-safe. All static |
| `Base64` | `encode(s)`, `decode(s)`, `encodeUrlSafe(s)`, `decodeUrlSafe(s)` |
| `Hex` | `encode(s)`, `decode(s)` |

- The encoders are Spring Security's: each can check what the other framework stored.
  `strength` is 4 to 31, 10 by default, and each step takes twice as long.
- bcrypt takes passwords of up to 72 bytes. `encode` throws an `IllegalArgumentException` for
  longer ones.
- MD5 and SHA-1 are broken. Use them only where another system asks for them, and none of
  `DigestUtils` for passwords.
- Compare tokens and signatures with `DigestUtils.isEqual`, whose time doesn't tell how much was
  right.
- There is no encryption, such as AES, and no JWT yet.

## Logging

`@Logger` on a class adds a `log` with `debug`, `info`, `warn` and `error`:

```java
log.info("{} of {} done", 3, 10);       // 3 of 10 done
```

Each `{}` takes the next argument. The first argument must be a `String`, so log a single
value with `log.info("{}", value)`. [Applications](applications.md#logging) explains how to
set levels and write [log files](applications.md#log-files).

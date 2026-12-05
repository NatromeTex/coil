# Phase 3 — Objects, Generics & the `coil.util` Library

**Status: Phase 3 done (3a–3d, 2026-12-05).** `wsl make test`: 91/91 passing in both
the release and `DEBUG=1` (ASan/UBSan) builds.

**Goal.** `03_generics` compiles and runs. Coil ships a standard utils library in the
spirit of `java.util` and `java.time`: collections, dates and times, and common helpers.

**Ground rules.**
- Undecided questions follow Java/Spring behaviour (see the memory note "default to
  Spring").
- Explicit Coil decisions override that. These are listed below under "Coil-specific
  rules".

Phase 3 has four steps. Each one ends with green tests and one rung or feature
working.

## 3a. Objects

| Feature | Java/Spring behaviour, as it applies to Coil |
| --- | --- |
| `new C(args)` | Creates an object. |
| Constructors | `public App(Int port) { this.port = port; }`. They can be overloaded and chained with `this(...)`. A class with no constructor gets an implicit no-argument one. Field initializers run before the constructor body. |
| `this` | Becomes a keyword. `this.x` refers to a field, and `this` alone to the current object. |
| Class-typed values | Variables, fields, parameters and returns of type `App`, which may be `null`. |
| **Value semantics** (Coil decision) | `App b = a;` copies the object. Passing an object as an argument or returning it also copies. Each copy is destroyed when its own scope ends. There is no GC and no shared references. |
| Member access | `obj.field` and `obj.method()`. Accessing through `null` throws `NullPointerException`. |
| `toString()` | Used by concatenation and `log`. The default is `app.App@<n>`, like Java. |
| `equals()` / `==` | As in Java, `==` on objects is identity, so separate copies are never `==`. `a.equals(b)` uses the class's own `equals`, or identity if it has none. |
| `@Getter` / `@Setter` | Lombok semantics, imported as `coil.Getter` / `coil.Setter`. On a field they generate one accessor; on a class they cover every non-static field. Getters are `getName()`, or `isActive()` for `Boolean`. Setters are `setName(v)`, and `final` fields get no setter. Accessors are `public` unless `@Getter(AccessLevel.X)` says otherwise. A method you write by hand with the same name wins. |
| Recursive containment | A field like `Node next;` inside `Node` gives the object infinite size under value semantics, so it is a compile error. Use a collection instead. |

### 3a as built

**Constructors.**
- **Java rules.** Constructors use Java's overload resolution and access checks. A
  constructor named differently from its class gets "invalid method declaration; return
  type required". `static` and `final` are rejected on constructors.
- **`this(...)`.** It must be the first statement. A delegation cycle gives "recursive
  constructor invocation".
- **Blank finals.** As in Spring constructor injection, a `final` instance field without
  an initializer is allowed if every non-delegating constructor assigns it
  (`x = v` or `this.x = v`) as a top-level statement. Nothing else may assign it. A
  `static final` field always needs an initializer.
- **Instance `main`.** It needs a no-argument constructor, either implicit or declared.

**Object methods.** Every class has `toString()`, `equals(C other)` and `hashCode()`.
- **Signatures.** Coil has no `Object` type yet, so `equals` takes the class itself. A
  declared version must be `public` and keep the return type (`String`, `Boolean`,
  `Int`).
- **Defaults.** The default `hashCode()` is the object's identity number. Numbers are
  handed out on first use (1, 2, …), so output is deterministic. The default
  `toString()` is `pkg.Class@<hex hashCode()>`, like Java, and uses a declared
  `hashCode()` if there is one.
- **Default `equals`.** It compares identities in place, so `a.equals(a)` is true. It
  never copies its argument.

**`@Getter` / `@Setter`.**
- **Imports.** They need `import coil.Getter;` / `import coil.Setter;`. The argument is
  `AccessLevel.PUBLIC | PROTECTED | PACKAGE | PRIVATE | NONE`, which needs
  `import coil.AccessLevel;`.
- **Precedence.** A field annotation overrides the class one, and `NONE` suppresses an
  accessor.
- **Final fields.** A field-level `@Setter` on a `final` field is an error. A class-level
  one skips `final` fields.
- **Boolean naming.** A `Boolean` field named `isOpen` gets `isOpen()` and `setOpen()`,
  as in Lombok.

**Containment.** Instance fields of class type are held by value. A class that contains
itself, directly or through other classes, is an error. Generated C++ defines classes in
containment order.

**Generated C++.**
- **Base class.** Every class derives from `::coil::Object`, which holds the lazy
  identity. A copy gets a new identity, and a move keeps it.
- **Constructors.** Constructor *k* becomes `static C coil_new<k>(…)`, which
  default-constructs an object with all fields null and calls `coil_init<k>(…)`.
  `coil_init<k>` runs `coil_fields()` (the instance initializers, in order) unless it
  starts with `this(...)`, then runs the body.
- **Field access.** `obj.f` and `obj.m()` unwrap the object with `.get(…)`, which throws
  `NullPointerException` on `null`. A non-const `get` allows mutation.
- **`static final` objects.** They are not C++ `const`, so their methods can still change
  them, as in Java.
- **Reserved names.** User identifiers starting with `coil_` get a `u` prefix.

**Tests.**

| Test | Covers |
| --- | --- |
| `tests/run/objects` | Constructors, initializer order, value copies (assignment, arguments, returns, nested objects), identity, `toString`/`equals`/`hashCode`, accessors and access levels, cross-package classes |
| `tests/run/object_npe` | NullPointerException through an object |
| `tests/sema/errors/objects` | 27 diagnostics |

The parser tests now cover constructors and `this`.

## 3b. Generics and collections (makes `03_generics` run)

**Language features:**
- **Generic types.** `List<String>`, `Map<String, List<Int>>`.
- **Diamond.** `new List<>()` infers its type arguments from the declaration, as in Java.
- **Enhanced for.** `for (String s : names) { ... }` works over any `Iterable`.
- **Varargs.** `static Int sum(Int... xs)` gives `xs` the type `List<Int>`. A
  fixed-arity overload is preferred over a varargs one.
- **Entry `main` with arguments.** `void main(Int argc, List<String> argv)` becomes
  legal.
- **Library supertypes.** `Collection<T>` and `Iterable<T>` are library supertypes, so a
  `List<T>` or `Set<T>` can be passed where a `Collection<T>` is expected. User-defined
  interfaces and inheritance are not part of this phase (see "Later" below).

**`coil.util` collections.** Each one is a value type, so assigning it copies it.

| Type | Constructor | Methods (Java names) |
| --- | --- | --- |
| `List<T>` | `new List<T>()`, `List.of(a, b, ...)` | `size`, `isEmpty`, `get`, `set`, `add`, `add(i, x)`, `remove(i)`, `contains`, `indexOf`, `clear`, `addAll`, `subList`, `sort` (natural order) |
| `Set<T>` | `new Set<T>()`, `Set.of(...)` | `size`, `isEmpty`, `add`, `remove`, `contains`, `clear`, `addAll` |
| `Map<K, V>` | `new Map<K, V>()`, `Map.of(k, v, ...)` | `size`, `isEmpty`, `get` (`null` if missing), `getOrDefault`, `put`, `putIfAbsent`, `remove`, `containsKey`, `containsValue`, `keySet`, `values`, `entrySet` (`Map.Entry<K, V>` with `getKey`/`getValue`), `clear` |
| `Collection<T>` | (supertype only) | `size`, `isEmpty`, `contains`, iteration |

**Behaviour:**
- **Concrete classes.** `List`, `Set` and `Map` are concrete classes, following your
  `new List<T>()` decision. Java would use `ArrayList`/`HashSet`/`HashMap` here.
- **Iteration order.** `Set` and `Map` iterate in insertion order, like Java's
  `LinkedHashSet`/`LinkedHashMap`. This keeps output and JSON stable.
- **Exceptions.** Out-of-range indices throw `IndexOutOfBoundsException`. Changing a
  collection while iterating over it throws `ConcurrentModificationException`.
- **Printing.** Collections print like Java: `[a, b]` and `{k=v}`.
- **Equality.** `equals` and `hashCode` work as in Java. `Map` keys and `Set` elements
  need builtins or user classes with `equals`/`hashCode`.

### 3b as built

**Compiler.**
- **Types.** `Type` carries type arguments (`args`/`nargs`); `TY_PARAM` is a class's
  type parameter. Generics are invariant (`List<Int>` is not a `List<Double>`).
  `List`/`Set` are subtypes of `Collection`, which is a subtype of `Iterable`.
- **The library is declared as signature strings** in `sema.c` (`util_defs`), such as
  `"T set(Int, T)"` or `"static List<T> of(T...)"`, and parsed when sema starts.
  `Map.of` is generated for 0–10 pairs.
- **Inference.** Generic static methods and diamond constructors infer their type
  arguments by unifying the arguments with the parameters, then the target type
  (variable, field, assignment, return). Numeric arguments widen (`List<Double> ds =
  List.of(1, 2.5)`). If nothing fixes a type argument (`log.info("{}", List.of())`), the error
  asks for a declared type.
- **Overloads.** Fixed arity is tried first, then variable arity, as in Java.
- **Varargs.** `T... xs` is a `List<T>`. A variable-arity call packs the trailing
  arguments into a new list. Passing a `List<T>` directly uses the fixed-arity form.
- **`main`.** `main()`, `main(List<String> args)` and `main(Int argc, List<String>
  argv)` are accepted. The arguments exclude the program name, as in Java.
- **Evaluation order.** Operands and arguments are evaluated left to right, as in
  Java. When the order can matter (an operand with side effects next to another
  non-constant one), codegen binds them to temporaries in an immediately invoked
  lambda. Otherwise the plain C++ expression is emitted.

**Runtime** (`runtime/include/coil/util/collections.hpp`).
- **Storage.** Collections hold `Nullable` elements in a vector. `Set` and `Map` add
  a hash index and use Java's `hashCode` rules (UTF-16 `String` hashes, `Double` bits,
  `Boolean` 1231/1237), so `hashCode()` values match Java.
- **User classes.** Each user class gets `coil_eq`/`coil_hash`, which call its
  `equals(C)`/`hashCode()` (identity by default), so it can be a `Set` element or a
  `Map` key.
- **Enhanced for.** It walks the collection through `rt::Cursor`. A structural change
  during the loop throws `ConcurrentModificationException` at the next element, as
  Java's iterator does. A null collection throws `NullPointerException`.
- **`sort()`** is stable and uses natural order. Sema allows it only for builtin
  element types, and a null element throws `NullPointerException`.

**Choices made (Java behaviour adapted to value semantics):**
- **Copies, not views.** `keySet()`, `values()`, `entrySet()` and `subList()` return
  copies rather than views, and `get()` returns a copy of the element.
- **`of()` results are mutable.** `List.of`, `Set.of` and `Map.of` still reject
  nulls (NPE), and `Set.of`/`Map.of` reject duplicates (`IllegalArgumentException`),
  but the results can be modified. Java's would be immutable; immutable collections
  can come later.
- **Varargs copy.** `List.of(list)` passed one list copies it.
- **Construction from a collection.** `new List<>(c)` and `new Set<>(c)` copy from any
  `Collection`.

**Tests.**
- **Run tests:** `collections` (every List/Set/Map method, diamond, nested generics,
  varargs, user-class keys, a self-referential tree, program arguments via
  `collections.args`), `eval_order`, `list_index` (IOOBE) and `concurrent_mod` (CME).
- **Sema errors:** `sema/errors/generics`.
- **Example:** `examples/03_generics`, run with arguments.

## 3c. Methods on builtins and small utilities

**String methods** (Java names):
- `length`, `charAt`, `substring`, `indexOf`, `lastIndexOf`
- `contains`, `startsWith`, `endsWith`
- `toUpperCase`, `toLowerCase`, `trim`, `strip`, `isEmpty`, `isBlank`
- `replace`, `split` (literal separator, returns `List<String>`), `equals`,
  `equalsIgnoreCase`, `compareTo`
- `String.join`, `String.valueOf`, `String.format` (`%s %d %f`)

**Parsing.** Java uses `Integer.parseInt`, `Double.parseDouble` and
`Boolean.parseBoolean`. Coil keeps those method names on its own type names:
`Int.parseInt("42")`, `Double.parseDouble`, `Boolean.parseBoolean`. Invalid input
throws `NumberFormatException`.

**Helper classes:**

| Class | Contents |
| --- | --- |
| `coil.util.Math` | `abs`, `min`, `max`, `pow`, `sqrt`, `floor`, `ceil`, `round`, `PI`, `E` |
| `coil.util.Objects` | `equals`, `hash`, `requireNonNull`, `isNull`, `nonNull`, `toString(o, default)` |
| `coil.util.Random` | `nextInt(bound)`, `nextDouble()`, `nextBoolean()`; can be seeded |
| `coil.util.UUID` | `randomUUID()`, `toString()`, `fromString(s)` |

### 3c as built

**Compiler.**
- **Builtin types have library classes** (`LIB_BUILTIN`), declared as signatures like
  the collections. They are reached through the type, never imported: `"s".length()`
  and `Int.parseInt(s)`, unless a variable named `Int` hides the type.
- **Library constants.** Library classes can declare `static final` constants
  (`Math.PI`, `Int.MAX_VALUE`). They are read-only and take no part in static
  initialization order.
- **Static-only classes.** `Math`, `Objects` and the builtin-type classes cannot be
  instantiated or used as types. Their type parameters belong to their static
  methods, so `Objects.equals(T, T)` infers `T` per call.
- **Inference.** A type parameter that a method's signature does not use no longer
  needs to be inferred.
- **`Object...` in a library signature** (`String.format`, `Objects.hash`) accepts any
  further values that can be printed, like `log.info`'s arguments.
- **Codegen.**
  - A builtin's instance method becomes a static C++ call with the receiver first:
    `::coil::lang::StringOps::length(s)`.
  - Arguments to builtin-typed parameters of library methods are converted to exactly
    the parameter type, so C++ picks the overload sema chose (`Math.abs(Int)` vs
    `abs(Double)`).

**Runtime.**
- **`runtime/include/coil/lang/builtins.hpp`** holds `StringOps`, `IntOps`,
  `DoubleOps`, `FloatOps`, `BooleanOps`, `CharOps`, `String.format` and number parsing.
- **`runtime/include/coil/util/helpers.hpp`** holds `Math`, `Objects`, `Random` and
  `UUID`.
- **Checked against a JDK:** seeded `Random` sequences (java.util.Random's LCG),
  `String`/`UUID`/`Double` hash codes, `String.format` output (Java rounds the shortest
  decimal half-up: `%.2f` of 1.005 is `1.01`), `split`, and `Math.round`.

**Beyond the plan's list (Java API):**
- `String`: `repeat`, `indexOf(s, from)`, `replace(Char, Char)`, `join(delim, Iterable)`.
- Builtin types: `compareTo`, `equals`, `hashCode`, `toString`, `compare`,
  `Float.parseFloat`, and `MAX_VALUE`/`MIN_VALUE` (plus `NaN` and the infinities on
  `Double`).
- `Double`/`Float`: `isNaN`, `isInfinite`.
- `Char`: `isDigit`, `isLetter`, `isLetterOrDigit`, `isWhitespace`, `isUpperCase`,
  `isLowerCase`, `toUpperCase`, `toLowerCase`.
- `Random`: `nextInt(origin, bound)` and `setSeed`. `UUID`: `compareTo`.

**Choices made:**
- **Indices count code points.** Strings are UTF-8, and `length`, `charAt`,
  `substring` and `indexOf` count Unicode code points (one `Char` each). This is the
  same as Java's UTF-16 indices for all BMP text.
- **Case mapping** covers ASCII, Latin-1, Latin Extended-A, Greek and Cyrillic
  (`"straße".toUpperCase()` is `STRASSE`). Final-sigma context and other scripts come
  later. `Char.isLetter`/`isDigit` cover the major scripts, not the full Unicode
  tables.
- **`equals` takes the receiver's type.** `"a".equals(5)` is a compile error, not
  `false`. `Objects.equals(1, "a")` is rejected the same way. Values of different
  numeric types are never equal (`Objects.equals(1, 1.0)` is false, as in Java).
- **`format` supports** `%s %S %d %x %X %f %e %E %c %b %B %n %%`, flags `- 0 + space , #`,
  width, precision and `n$`. Java's exception names and messages are kept
  (`IllegalFormatConversionException: d != String`, `MissingFormatArgumentException`,
  `UnknownFormatConversionException`), using Coil type names.
- **Imports.** `Math` and `Objects` live in `coil.util` and must be imported, like
  `List`.
- **`Random`** has value semantics: a copy continues the same sequence. Unseeded ones
  are seeded from `std::random_device`. `nextInt(bound)` takes a 32-bit bound, as in
  Java.
- **`UUID`** has no public constructor; use `randomUUID()` and `fromString()`.
  `compareTo` is unsigned (Java 20+).

**Tests.**
- **Run tests:** `builtins` (every method above, with JDK-verified values),
  `number_format`, `string_index` and `format_error`.
- **Sema errors:** `sema/errors/builtins`.

## 3d. Date and time (`coil.util`)

| Coil type | Java equivalent | Methods |
| --- | --- | --- |
| `Date` | `LocalDate` | `now()`, `of(y, m, d)`, `parse("2026-12-05")`, `getYear/getMonthValue/getDayOfMonth/getDayOfWeek`, `plusDays/Weeks/Months/Years`, `minus…`, `isBefore/isAfter/equals`, `toString()` (ISO-8601) |
| `DateTime` | `LocalDateTime` | `now()`, `of(...)`, `parse("2026-12-05T14:03:07")`, getters, `plusHours/Minutes/Seconds/…`, `toDate()`, `format(pattern)` (`yyyy-MM-dd HH:mm:ss`) |
| `Instant` | `Instant` | `now()`, `toEpochMilli()`, `ofEpochMilli()`, `parse` (UTC, ISO-8601) |
| `Duration` | `Duration` | `ofSeconds/Millis/Minutes/Hours/Days`, `between(a, b)`, `toMillis/getSeconds`, `plus/minus` |

- **Time zones.** `Date` and `DateTime` have no time zone, like Java's `Local*` types.
  `now()` uses the system zone.
- **Formatting.** `toString()` and `parse()` use ISO-8601. Invalid input throws
  `DateTimeParseException`.
- **Later.** Zoned types (`ZonedDateTime`, `ZoneId`) come later.

### 3d as built

**Compiler.** `Date`, `DateTime`, `Instant` and `Duration` are four more signature tables
in `sema.c`. The only other change: `sort()` now accepts library types with a natural
order (`List<Date>`, `List<Duration>`, ...), as Java's `Comparable` does.

**Runtime** (`runtime/include/coil/util/time.hpp`).
- **Calendar arithmetic** is proleptic Gregorian on plain integers (Hinnant's
  algorithms), because C++17 has no `std::chrono` calendar. Year range is
  ±999,999,999, as in Java.
- **Follows the JDK's algorithms:**
  - month-end clamping (`Jan 31 + 1 month = Feb 29/28`)
  - `LocalDateTime.plusWithOverflow` for time units
  - exact `Duration` arithmetic (overflow throws `ArithmeticException`)
  - `toString` forms (`14:03` without seconds, fractions in groups of 3, `PT8H6M12.345S`)
  - hash codes and `compareTo` results (`LocalDate.compareTo` returns the field
    difference, not -1/1)
- **Checked against a JDK:** a Java mirror of `tests/run/datetime` and of every parse
  and validation error produces identical output.

**API, beyond the plan's table:**
- `Date`: `ofEpochDay`, `toEpochDay`, `getDayOfYear`, `lengthOfMonth`/`lengthOfYear`,
  `isLeapYear`, `atStartOfDay`, `atTime`, `compareTo`, `format`.
- `DateTime`: `of` with 5, 6 or 7 fields (to the nanosecond), `getNano`, `plus`/`minus`
  for every unit and for a `Duration`, `compareTo`.
- `Instant`: `ofEpochSecond`, `getEpochSecond`, `getNano`, `plus`/`minus`
  (`Duration`, seconds, millis, nanos), `EPOCH`.
- `Duration`: `ofNanos`, `between` for both `Instant`s and `DateTime`s, `toNanos`,
  `toSeconds`, `multipliedBy`, `negated`, `abs`, `isZero`, `isNegative`, `ZERO`.

**Choices made:**
- **`getDayOfWeek()` returns a String** (`"SATURDAY"`), because Coil has no enums yet.
  It prints the same as Java's `DayOfWeek`.
- **`format(pattern)`** supports the letters `y u M L d D E a H h k K m s S`, quoted
  literals and `[ ]`, with English names. It is called on the value, which needs no
  `DateTimeFormatter`. Other letters throw `IllegalArgumentException: Unknown pattern
  letter`. A time letter on a `Date` throws `UnsupportedTemporalTypeException`.
- **Parsing is ISO-8601 only:** `Date.parse("2026-12-05")`,
  `DateTime.parse("2026-12-05T14:03[:07[.5]]")`, `Instant.parse("...T14:03:07Z")`.
  Instants must end in `Z`; offsets and parsing with a pattern come with zoned types.
- **`now()`** uses the system time zone for `Date`/`DateTime` and has microsecond
  precision, as Java on Linux does.
- **No constructors:** these classes are created through their static methods, like
  `UUID`.

**Tests.**
- **Run tests:** `datetime` (all four classes, JDK-verified) and `date_parse`.
- **Sema errors:** `sema/errors/datetime`.

## Implementation notes

**Runtime.** Library classes live in `runtime/include/coil/util/*.hpp` as C++ classes,
built on `std::vector`, an insertion-ordered hash map, and `std::chrono` (C++17-safe
date algorithms). Values stay `Nullable<T>`.

**Compiler.**
- **Library symbol table.** The hard-coded Logger entry becomes a declarative table of
  library classes. It records each class's type parameters, supertypes, constructors,
  methods and static methods, the overloads of each, and the C++ name of each.
- **Sema.** Adds type parameters and substitution, plus subtyping for library
  supertypes. It also checks constructors, `this`, and the recursive containment rule.
- **Parser.** Adds:
  - `this`, `T...` varargs and enhanced `for`
  - generic arguments in `new`
  - diamond `<>`
  - constructors (Phase 1 rejected these on purpose)

**Tests.** Every library class gets a run test: output goldens plus exception cases.
`03_generics` gets an example golden.

## Later (not in Phase 3)

- **User-defined interfaces, inheritance and abstract classes.** Spring relies on these
  heavily, so they will be needed for `04_boot`.
- **User-defined generic classes and methods.** Phase 3 makes only library classes
  generic.
- **Lambdas and streams** (`list.forEach(x -> ...)`, `stream().map(...)`).
- **Zoned date-time, `BigDecimal`, and JSON** (JSON arrives with `coil.web`).

## Coil-specific rules (override Java/Spring)

- **Value-copy objects.** There are no shared references.
- **Concrete collections.** `List`, `Set` and `Map` are concrete classes:
  `new List<T>()`.
- **Everything nullable.** No primitives exist, and `null` is allowed everywhere.
- **`void main()` / `void main(Int argc, List<String> argv)`.**
- **SLF4J `{}` placeholders in `log`.**

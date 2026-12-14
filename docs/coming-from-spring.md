# Coming from Java and Spring

Most Java and Spring Boot habits carry over to Coil. This page lists the ones that don't.

## Objects are values

In Java a variable refers to an object. In Coil a variable *is* the object, so each of these
makes an independent copy:

- assigning: `Account b = a;`
- passing an argument and returning a result
- reading from a collection: `list.get(0)`, `map.get(key)`, `map.values()`
- looping: `for (Account x : accounts)`
- capturing a variable in a lambda

```java
class Account {
    Int balance = 0;
}
```

```java
Account a = new Account();
Account b = a;
b.balance = 100;
log.info("{} {}", a.balance, b.balance);    // 0 100
```

### Changes that get lost

These compile, and change only a temporary copy:

```java
List<Account> accounts = List.of(new Account());

accounts.get(0).balance = 5;
for (Account x : accounts) {
    x.balance = 5;
}
accounts.forEach(x -> x.balance = 5);

log.info("{}", accounts.get(0).balance);    // 0
```

Put the changed copy back instead:

```java
List<Account> accounts = List.of(new Account());

Account first = accounts.get(0);
first.balance = 5;
accounts.set(0, first);
```

A method that should change an object must either belong to that object or return the new
version. Calling a method on a variable or field does act on the object itself, so
`account.deposit(5)` and `this.account.balance = 5` work as you expect.

### What is shared

| Shared, not copied | Because |
| --- | --- |
| `@Autowired` fields | Every component that injects `NoteService` sees the same one |
| `ApplicationContext`, `Environment`, `Request`, `Class` | They are handles to something the runtime owns |

Only the `@Autowired` field itself is shared. `NoteService s = this.service;` copies the
whole service, including its data, so call methods on the field directly.

### What follows from this

- **`==` on objects is identity**, as in Java, so a copy is never `==` to the original. Use
  `equals`, and declare `equals(Object)` and `hashCode()` for classes you compare.
- **A class can't contain itself.** `class Node { Node next; }` is a compile error, because
  the object would be infinitely large. Use a collection of children, or a field whose type is
  an interface.
- **Lambdas can't collect into a local.** `items.forEach(x -> out.add(x))` adds to the
  lambda's own copy of `out`. Use a `for` loop.
- **Objects are destroyed at the end of their scope.** There is no garbage collector and no
  pause.

## Exceptions

`throw`, `try`/`catch`, `throws`, checked exceptions and Java's familiar exception classes all
work. [Exceptions](language.md#exceptions) has the details. The differences are:

- **There is no `finally`**, and no `try` with resources.
- **An exception class can extend several exception classes.**
- **Builtin values can be thrown**: `throw 404;` is caught by `catch (Int e)`, not by
  `catch (Throwable e)`. `catch (Object e)` catches everything.
- **There are no stack traces.** `printStackTrace()` prints the exception and its causes.

There is no `@ExceptionHandler` yet, so an exception that leaves a web handler always answers
`500`. Catch it in the handler to send another status:

```java
@Get("/orders/{id}")
public ResponseEntity<Order> one(@PathVariable Int id) {
    try {
        return ResponseEntity.ok(orders.find(id));
    } catch (NoSuchOrder e) {
        return ResponseEntity.notFound();
    }
}
```

## Types

| Java | Coil |
| --- | --- |
| `int`, `long`, `Integer`, `Long` | `Int`, always 64 bits |
| `float`, `double`, `boolean`, `char` | `Float`, `Double`, `Boolean`, `Char` |
| `String` | `String`, the same methods. `==` compares the text |
| `int[]`, `String[]` | `List<Int>`, `List<String>`. There are no arrays |
| `ArrayList`, `LinkedHashSet`, `LinkedHashMap` | `List`, `Set`, `Map`, which are classes: `new List<String>()` |
| `LocalDate`, `LocalDateTime` | `Date`, `DateTime` |
| `Integer.parseInt(s)` | `Int.parseInt(s)` |

There are no primitives: **every** variable can be `null`, including an `Int`, and a field or
local without an initializer starts as `null`, not `0`.

`List.of`, `Set.of` and `Map.of` return collections you can modify.

## Syntax that doesn't exist yet

| Java | Write in Coil |
| --- | --- |
| `break outer;` | Move the loops to a method and `return` |
| `finally` | The code after the `try` statement |
| `switch` | `if` / `else if` |
| `do { } while (c)` | `while` |
| `list[0]` | `list.get(0)` |
| `var x = ...` | The type: `Int x = ...` |
| `int a = 1, b = 2;` | Two declarations |
| `1_000`, `1L` | `1000`, `1` |
| `enum` | A class of `public static final` constants |
| Nested and anonymous classes | Separate classes (a file can hold several), or a lambda |
| Streams | `for` loops, `forEach`, `removeIf`, `sort` |
| `List<? extends T>`, raw types | Full type arguments: `List<T>` |
| `&`, `\|`, `^`, `<<`, `>>` | No equivalent |
| `synchronized (x) { }` | A [`synchronized` method](language.md#synchronized-methods) |

## Spring Boot equivalents

| Spring Boot | Coil | Notes |
| --- | --- | --- |
| `package a.b;` | `module a.b;`, or `entry a.b.Main;` in the main file | |
| `@SpringBootApplication` | `@Application` | |
| `SpringApplication.run` | `CoilApplication.run` | Also returns immediately. One program can run several applications |
| `@Component`, `@Service`, `@Repository`, `@Value`, `@PostConstruct`, `@PreDestroy` | The same names in `coil.boot` | |
| `@Autowired` | `@Autowired` | Fields only, and the field's type must be the component class or a repository, not another interface |
| `application.properties` | `application.toml` | Compiled into the executable |
| `spring.application.name`, `spring.main.*` | `coil.application.name`, `coil.main.*` | |
| `logging.file.name`, `logging.logback.rollingpolicy.*` | [`[logs]`](applications.md#log-files) | `%d` works as in Logback. Rotation is by time, not by size |
| `@RequestMapping` | `@RouteMapping` | |
| `@GetMapping`, `@PostMapping`, ... | `@Get`, `@Post`, `@Put`, `@Delete`, `@Patch` | |
| `HttpServletRequest` | `coil.http.Request` | |
| `ResponseEntity`, `@RequestParam`, `@PathVariable`, `@RequestHeader`, `@RequestBody` | The same names | Builders differ: `ResponseEntity.notFound()` needs no `.build()` |
| `@Entity`, `@Table`, `@Id`, `@GeneratedValue`, `@Column`, `@Transient` | The same names in `coil.data` | See [Databases](database.md) |
| `JpaRepository`, `CrudRepository`, `Page`, `Pageable`, `PageRequest`, `Sort` | The same names in `coil.data` | Queries from method names are checked when you compile |
| `@Query`, `@Modifying`, `@Param`, `@Transactional` | The same names in `coil.data` | SQL only, with `nativeQuery = true`. `@Transactional` has only `readOnly` |
| `spring.datasource.*`, `spring.jpa.hibernate.ddl-auto` | `database.*` | `ddl-auto` is `update` by default, and never drops anything |
| HikariCP, `spring.datasource.hikari.*` | [BurnBabyBurn](database.md#the-connection-pool), `database.pool.*` | |
| `@Scheduled`, `spring.task.scheduling.pool.size` | [`@Scheduled`](applications.md#scheduled-methods) in `coil.boot`, `coil.task.scheduling.pool.size` | |
| `BCryptPasswordEncoder`, `Pbkdf2PasswordEncoder` | The same names in [`coil.security`](standard-library.md#security) | |
| `DigestUtils`, `HmacUtils` of Commons Codec | The same names in `coil.security` | Texts only, as there are no byte arrays |
| Lombok's `@Getter`, `@Setter`, `@Slf4j` | `@Getter`, `@Setter`, `@Logger` | |

### Behaves differently

- **Wiring mistakes are compile errors.** A missing component, a circular dependency, a
  duplicate bean name or a duplicate route fails `coil check`, not startup.
- **Components are thread-safe.** Requests run at the same time, as in Spring. But if a
  component's methods change its fields, Coil lets only one thread at a time into them. See
  [Threads](web.md#threads).
- **Scheduling is always on.** There is no `@EnableScheduling`.
- **A `void` handler answers an empty `200`.**
- **Entities are copies.** `save` returns the entity with its new id, and doesn't change the one
  you passed. There is no dirty checking: changes are stored only when you call `save`. See
  [Use what `save` returns](database.md#use-what-save-returns).
- **Relations are always loaded with the entity,** but a collection that leads back to where you
  came from is `null`. See [Relations](database.md#relations).

### Not available yet

- Constructor injection, `@Bean`, `@Qualifier`, `@Primary`, injection by interface, `ctx.getBean`
- Profiles, `@ConfigurationProperties`, configuration files read at run time, SpEL
- `@ExceptionHandler`, `@ResponseStatus`, validation, filters, Spring Security's logins and access rules, HTTPS, context paths
- Inheritance between entities, `@Embedded`, and lazy loading
- JPQL, `JdbcTemplate`, `@Version`, and `Pageable` parameters of handlers
- `@Async`, AOP, testing support
- `zone` and `timeUnit` of `@Scheduled`

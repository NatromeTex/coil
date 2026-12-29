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
| `@Autowired` fields, constructor and `@Bean` parameters of component types, and the fields a constructor sets from them | Every component that injects `NoteService` sees the same one |
| `ApplicationContext`, `Environment`, `Request`, `Class` | They are handles to something the runtime owns |

Only the injected field or parameter itself is shared. `NoteService s = this.service;` copies the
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

- **There is no `finally`.** Use [`try` with resources](language.md#try-with-resources).
- **An exception class can extend several exception classes.**
- **Builtin values can be thrown**: `throw 404;` is caught by `catch (Int e)`, not by
  `catch (Throwable e)`. `catch (Object e)` catches everything.
- **There are no stack traces.** `printStackTrace()` prints the exception and its causes.

`@ExceptionHandler`, `@RestControllerAdvice`, `@ResponseStatus` and `ResponseStatusException`
work as in Spring: see [Errors](web.md#errors). So do `@Valid`, `@Validated` and the
[constraints](web.md#validation), which are in the package `coil.validation`. An advice class
applies to all controllers, and there are no validation groups or constraints of your own.

## Types

| Java | Coil |
| --- | --- |
| `int`, `long`, `Integer`, `Long` | `Int`, always 64 bits |
| `float`, `double`, `boolean`, `char` | `Float`, `Double`, `Boolean`, `Char` |
| `String` | `String`, the same methods. `==` compares the text |
| `int[]`, `String[]` | `Int[]`, `String[]`. Arrays are copied on assignment, like objects |
| `ArrayList`, `LinkedHashSet`, `LinkedHashMap` | `List`, `Set`, `Map`, which are classes: `new List<String>()` |
| `LocalDate`, `LocalDateTime` | `Date`, `DateTime` |
| `Integer.parseInt(s)` | `Int.parseInt(s)` |

There are no primitives: **every** variable can be `null`, including an `Int`, and a field or
local without an initializer starts as `null`, not `0`.

`List.of`, `Set.of` and `Map.of` return collections you can modify.

## Syntax that doesn't exist yet

| Java | Write in Coil |
| --- | --- |
| `finally` | The code after the `try` statement |
| `list[0]` | `list.get(0)` (`[ ]` is for arrays) |
| `int a = 1, b = 2;` | Two declarations |
| `1L` | `1` |
| `RED { ... }` (a body on an enum constant) | A field or a method of the enum |
| `case null`, patterns in `case` | An `if` before the `switch` |
| Streams | `for` loops, `forEach`, `removeIf`, `sort` |
| `List<? extends T>`, raw types | Full type arguments: `List<T>` |
| `synchronized (x) { }` | A [`synchronized` method](language.md#synchronized-methods) |

## Spring Boot equivalents

| Spring Boot | Coil | Notes |
| --- | --- | --- |
| `package a.b;` | `module a.b;`, or `entry a.b.Main;` in the main file | |
| `@SpringBootApplication` | `@Application` | |
| `SpringApplication.run` | `CoilApplication.run` | Also returns immediately. One program can run several applications |
| `@Component`, `@Service`, `@Repository`, `@Value`, `@PostConstruct`, `@PreDestroy` | The same names in `coil.boot` | |
| `@Autowired`, constructor injection | The same | Fields and constructors. Library-typed parameters get a copy of the bean |
| `@Configuration`, `@Bean`, `@Qualifier`, `@Primary` | The same names in `coil.boot` | Calling a `@Bean` method directly creates a new object |
| `ctx.getBean(Type.class)` | The same | Also `getBean(name, Type.class)`; not `getBean(name)` |
| `application.properties` | `application.toml` | Compiled into the executable, and [replaced by files beside it](applications.md#files-beside-the-program) |
| `@Profile`, `application-dev.properties`, `spring.profiles.*`, `spring.config.*` | [The same](applications.md#profiles), `application-dev.toml`, `coil.profiles.*`, `coil.config.*` | No `spring.config.import` or `spring.config.name`, and no `@Profile` of your own |
| `@ConfigurationProperties` | [The same](applications.md#settings-as-an-object) in `coil.boot` | Always a bean, on classes and records but not on `@Bean` methods. No `@DefaultValue` |
| JUnit's `@Test`, `@BeforeEach`, `Assertions`, ... | The same names in [`coil.test`](testing.md) | `coil test` runs them |
| `Mockito`, `ArgumentCaptor`, `ArgumentMatchers`, `@MockBean` | [The same names](testing.md#mocks) in `coil.test` | `argThat` takes the class too. No spies |
| `@SpringBootTest`, `@ActiveProfiles`, `RestTestClient` | [`@CoilBootTest`](testing.md#testing-the-application), the same in `coil.test` | The server always runs, on a free port. No `MockMvc` |
| `spring.application.name`, `spring.main.*` | `coil.application.name`, `coil.main.*` | |
| `logging.file.name`, `logging.logback.rollingpolicy.*` | [`[logs]`](applications.md#log-files) | `%d` works as in Logback. Rotation is by time, not by size |
| `@RequestMapping` | `@RouteMapping` | |
| `@GetMapping`, `@PostMapping`, ... | `@Get`, `@Post`, `@Put`, `@Delete`, `@Patch` | |
| `HttpServletRequest` | `coil.http.Request` | |
| `ObjectMapper`, `JsonNode`, `ObjectNode`, `ArrayNode`, `TypeReference`, `JsonProcessingException` | The same names in [`coil.json`](standard-library.md#json); the exception needs no import | No modules or settings. `fieldNames()` and `elements()` are `List`s, `put`, `set` and `add` return nothing, and nodes are copied, not shared |
| `@GetMapping("/poster/{id}.avif")`, `{id:[0-9]+}` | [The same](web.md#routes), without regular expressions | |
| `ResponseEntity`, `@RequestParam`, `@PathVariable`, `@RequestHeader`, `@RequestBody` | The same names | Builders differ: `ResponseEntity.notFound()` needs no `.build()` |
| `MultipartFile`, `@RequestPart`, `spring.servlet.multipart.*` | [The same names](web.md#file-uploads) in `coil.web`, `coil.servlet.multipart.*` | No `getBytes()` or `getResource()`. `transferTo` takes a `Path` |
| `@Entity`, `@Table`, `@Id`, `@GeneratedValue`, `@Column`, `@Transient`, `@UniqueConstraint`, `@Index` | The same names in `coil.data` | See [Databases](database.md) |
| `JpaRepository`, `CrudRepository`, `Page`, `Pageable`, `PageRequest`, `Sort` | The same names in `coil.data` | Queries from method names are checked when you compile |
| `@Query`, `@Modifying`, `@Param`, `@Transactional` | The same names in `coil.data` | SQL only, with `nativeQuery = true`. `@Transactional` has only `readOnly` |
| `spring.datasource.*`, `spring.jpa.hibernate.ddl-auto` | `database.*` | `ddl-auto` is `update` by default, and never drops anything |
| HikariCP, `spring.datasource.hikari.*` | [BurnBabyBurn](database.md#the-connection-pool), `database.pool.*` | |
| `@Scheduled`, `spring.task.scheduling.pool.size` | [`@Scheduled`](applications.md#scheduled-methods) in `coil.boot`, `coil.task.scheduling.pool.size` | |
| `RestClient`, `RestClient.Builder` | The same names in [`coil.web`](web.md#calling-other-services) | `toBodilessEntity()` is a `ResponseEntity<Object>`. No `exchange`, interceptors or `RestTemplate` |
| `@Async`, `CompletableFuture` | [`@Async`](applications.md#asynchronous-methods) in `coil.boot`, `coil.util.concurrent` | No `@EnableAsync`, and no chaining but `thenAccept` |
| `@Retryable`, `@Recover` | [The same names](applications.md#retrying) in `coil.boot` | No `@EnableRetry` or `@Backoff`: `delay` and `multiplier` are on `@Retryable`. On methods only |
| `TaskScheduler`, `CronTrigger`, `ScheduledFuture` | [The same names](applications.md#timers) in `coil.boot` and `coil.util.concurrent` | |
| `PasswordEncoder` and its encoders, `PasswordEncoderFactories`, `Encryptors`, `TextEncryptor`, `KeyGenerators` | The same names in [`coil.security`](standard-library.md#security) | No ldap, MD4, MD5 or SHA encoders. The stored passwords and encrypted texts are Spring Security's |
| `JwtEncoder`, `JwtDecoder`, `NimbusJwtEncoder`, `NimbusJwtDecoder`, `JwtClaimsSet`, `JwsHeader`, `Jwt` | The same names in [`coil.security.jwt`](standard-library.md#jwt) | HMAC (HS256, HS384, HS512), where `withSecretKey` takes the secret as a `String`, and RSA, EC and ML-DSA keys with [`withKeyPair` and `withPublicKey`](standard-library.md#with-a-key-pair) |
| `KeyPairGenerator`, `KeyFactory`, `Signature`, `KEM` | The same names in [`coil.security`](standard-library.md#key-pairs-signatures-and-key-exchange) | RSA, ECDSA, ML-DSA and ML-KEM. Keys and signatures are Base64 `String`s, not `byte[]` |
| `DigestUtils`, `HmacUtils` of Commons Codec | The same names in `coil.security` | Texts only, as there are no byte arrays |
| `SecurityFilterChain`, `HttpSecurity` and its configurers, `UserDetailsService`, `User`, `InMemoryUserDetailsManager`, `AuthenticationManager`, `SecurityContextHolder` | The same names in [`coil.security`](security.md) | The starter alone doesn't turn security on: see [Turning it on](security.md#turning-it-on) |
| `@EnableMethodSecurity`, `@PreAuthorize`, `@Secured`, `@RolesAllowed`, `@AuthenticationPrincipal` | The same names in `coil.security` | `@PreAuthorize` has a [part of SpEL](security.md#method-security) |
| `spring.security.user.*`, `server.servlet.session.timeout` | `coil.security.user.*`, the same | |
| `@CrossOrigin`, `CorsConfiguration`, `CorsConfigurationSource`, `UrlBasedCorsConfigurationSource`, `WebMvcConfigurer`, `CorsRegistry` | The same names in [`coil.web`](web.md#cors) | `methods` takes `HttpMethod` constants. `http.cors()` is in [`coil.security`](security.md#cors) |
| `WebSocketConfigurer`, `WebSocketHandlerRegistry`, `TextWebSocketHandler`, `WebSocketSession`, `TextMessage`, `CloseStatus`, `HandshakeInterceptor`, `ConcurrentWebSocketSessionDecorator` | The same names in [`coil.web.socket`](web.md#websockets) | No `@EnableWebSocket`. `getAttributes()` is a shared object, not a `Map`, and `beforeHandshake` gets the same. `handleMessage` takes a `TextMessage` |
| `HttpServletResponse`, `Filter`, `FilterChain`, `OncePerRequestFilter`, `HttpMethod` | `Response`, `Filter`, `FilterChain`, `HttpMethod` in `coil.http`; `OncePerRequestFilter` in `coil.web` | See [Filters](security.md#filters) |
| `java.io`, `java.nio.file.Path` and `Files` | `InputStream`, `OutputStream`, `BufferedReader`, `Path`, `Files` in [`coil.io`](standard-library.md#files-and-streams) | No byte arrays, `Reader` or `Writer` |
| `ProcessBuilder`, `Process` | The same names in [`coil.lang`](standard-library.md#processes) | `putEnvironment` in place of the `environment()` map; no `ProcessHandle`; batch files are refused |
| `Semaphore` | [`coil.util.concurrent`](standard-library.md#semaphores) | Adds `acquirePermit()`, as there is no `finally` |
| `WebMvcConfigurer.addResourceHandlers` | [The same](web.md#static-folders) | `file:` locations and `setCachePeriod` only |
| `Resource`, `FileSystemResource`, `StreamingResponseBody` | [`coil.io`](web.md#files) and [`coil.web`](web.md#streaming) | Several ranges in one request get the whole file |
| Lombok's `@Getter`, `@Setter`, `@Slf4j` | `@Getter`, `@Setter`, `@Logger` | |

### Behaves differently

- **Wiring mistakes are compile errors.** A missing component, a circular dependency, a
  duplicate bean name or a duplicate route fails `coil check`, not startup.
- **Components are thread-safe.** Requests run at the same time, as in Spring. But if a
  component's methods change its fields, Coil lets only one thread at a time into them. See
  [Threads](web.md#threads).
- **Scheduling is always on.** There is no `@EnableScheduling`.
- **Web security is on only when you configure it**, with `@EnableWebSecurity` or a
  security bean. `@PreAuthorize` also checks calls from within the same class.
- **A `void` handler answers an empty `200`.**
- **Entities are copies.** `save` returns the entity with its new id, and doesn't change the one
  you passed. There is no dirty checking: changes are stored only when you call `save`. See
  [Use what `save` returns](database.md#use-what-save-returns).
- **Relations are always loaded with the entity, one level deep.** The entities in them have only
  ids in their own relations, and `null` collections. See [Loading](database.md#loading).

### Not available yet

- Injecting `List<T>` of all beans, `Optional` dependencies, `@Lazy`, scopes other than singleton, `@Bean(initMethod/destroyMethod)`
- SpEL
- Advice for some controllers only, validation groups, your own constraints, an injectable `Validator`
- Byte arrays, `ClassPathResource`, `ResourceLoader`
- Static content from `classpath:` (such as `src/main/resources/static`), `setCacheControl`, resource chains
- HTTPS, context paths
- STOMP and `@MessageMapping`, SockJS, binary WebSocket messages, partial messages, a WebSocket client
- `@PreFilter` and `@PostFilter`, OAuth2 clients other than the login
- Lazy loading, composite keys
- JPQL, `@Version`, `NamedParameterJdbcTemplate`
- AOP
- `zone` and `timeUnit` of `@Scheduled`

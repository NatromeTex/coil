# Phase 5 — Components, Dependency Injection & `coil.web`

**Status: complete (5a–5c, 2026-12-07).**

**Goal.** `example_coil_app`, the last rung, compiles and runs.
`CoilApplication.run(CoilExampleService.class, argc, argv)` finds `HealthController`,
creates it as a shared bean, starts an HTTP server on `server.port` and returns. `main`
logs its line and returns, and the server keeps the process up until SIGINT/SIGTERM.
`GET /health/shallowCheck` logs `Shallow health check successful` and answers an empty
`200`.

**Ground rules.** As in Phases 3 and 4: undecided questions follow Spring Boot (and Java
for language questions). Recorded Coil decisions override that and are listed at the end.

Phase 5 has three steps. Each ends with green tests.

## 5a. Components and dependency injection

| Feature | Spring behaviour, as it applies to Coil |
| --- | --- |
| `@Component`, `@Service`, `@Repository` | Stereotypes (`coil.boot.*`), each marking a class as a component. An optional `value` names the bean: `@Service("users")`. The default name is the decapitalized simple name (`userService`). A class takes at most one stereotype. `@Application` and `@RestController` classes are components too. |
| Component scanning | `CoilApplication.run(App.class)` registers `App` first, then every component in `App`'s package and its subpackages, in Spring's scan order (path order, `Bar.class` before `b/`). Other `@Application` classes are never beans of this context. |
| Singletons | Each context has one instance of each of its components. Two applications that scan the same component each get their own instance. |
| `@Autowired` field injection | `coil.boot.Autowired`. The field's type must be a component that the application scans. A component that is not scanned is a compile error that uses Spring's wording: `Field 'repo' in 'a.Ctrl' required a bean of type 'x.Repo' that could not be found`. |
| Shared, final fields | **Coil decision.** An `@Autowired` field refers to the one container-owned bean, not a copy. It is final once injected, so assigning to it is a compile error. `Repo r = this.repo;` still copies, and so does passing it or returning it. Copying a component copies its references, so the copy shares the same dependencies. |
| Creation order | Spring's order. Beans are created in registration order. Injecting an `@Autowired` field creates its dependency first (constructor, injection, `@PostConstruct`). Fields are injected in declaration order, with `@Value` and `@Autowired` interleaved, as Spring's `AutowiredAnnotationBeanPostProcessor` does. |
| Cycles | Spring Boot 2.6+ forbids circular references. Coil reports them at compile time: `circular dependency between components: a.A -> a.B -> a.A`. |
| `@Value`, `@PostConstruct`, `@PreDestroy` | Now allowed in every component, not only the `@Application` class. |
| Shutdown | Closing a context destroys its beans in reverse creation order, so dependents go before their dependencies. A failed start destroys the beans already created, then reports `Application run failed`. |
| `ApplicationContext` | Adds `containsBean(String)`, `getBeanDefinitionCount()` and `getBeanDefinitionNames()` (a `List<String>` in registration order). |

**Compile-time checks** (Spring would only fail at startup):
- A component needs a no-argument constructor, because constructor injection comes later.
- An `@Autowired` field must be an instance field without an initializer, typed with a
  component class. It is only allowed in a component.
- Bean names must be unique within each application. A clash reports Spring's
  `ConflictingBeanDefinitionException` wording.

## 5b. `coil.web`: REST controllers and the HTTP server

| Feature | Spring behaviour, as it applies to Coil |
| --- | --- |
| `@RestController` | `coil.web.RestController`. A component whose handler methods answer HTTP requests. A context with at least one controller is a *web application*. Setting `coil.main.web-application-type = none` turns that off. |
| `@RouteMapping` | `@RequestMapping`, using `value` or `path`. On the class it sets a prefix (`/health`). On a method it maps every HTTP method. |
| `@Get` `@Post` `@Put` `@Delete` `@Patch` | `coil.web.httpMethod.*`, Spring's `@GetMapping` etc. |
| `produces` | Sets the response's `Content-Type` (`produces = MediaType.TEXT_PLAIN_VALUE`). `coil.web.MediaType` holds Spring's `*_VALUE` constants. Coil does not negotiate on `Accept`. |
| Annotation arguments | Constant `String`s, folded as `@Value`'s are, so `RouteConstants.SHALLOW_HEALTH_CHECK` works. |
| Paths | Spring's `PathPattern` subset: literal segments and `{name}` variables. The class and method paths are joined with a single `/`. A trailing slash does not match (Spring 6). A literal match beats a variable match. Duplicate mappings within one application are compile errors (Spring's "Ambiguous mapping"). |
| Handler parameters | `Request` (`coil.http.Request`). `@PathVariable`. `@RequestParam` (`required`, `defaultValue`; a repeated parameter fills a `List`). `@RequestHeader`. `@RequestBody String`. Names default to the parameter's name. A parameter without an annotation and of a builtin type is an optional `@RequestParam`, as in Spring. Values are converted as `@Value`'s are. |
| Return values | `void` and `null` give an empty `200` (Coil decision for `void`; Spring for `null`). `String` gives `text/plain;charset=UTF-8`. Anything else is serialized to `application/json`. `ResponseEntity<T>` sets the status, headers and body. |
| JSON | Jackson's defaults. Builtins become JSON scalars. `List` and `Set` become arrays and `Map` becomes an object. A user class becomes an object of its properties: public getters (`getX()`, or `isX()` for a `Boolean`, including `@Getter`'s) and public fields, in field declaration order, then getter-only properties. `null` is written. Library values (`Date`, `UUID`, ...) are written as their `toString()`. |
| Errors | Spring Boot's `BasicErrorController` body: `{"timestamp":"…","status":404,"error":"Not Found","path":"/x"}`. Unknown path: 404. Wrong method: 405 with `Allow`. Missing or unconvertible argument: 400, logged at WARN as `Resolved [MissingServletRequestParameterException: …]`. An exception in a handler: 500, logged at ERROR. |
| `HEAD` / `OPTIONS` | `HEAD` runs the `GET` handler and drops the body. `OPTIONS` answers `200` with `Allow`. |
| Server | `server.port` (default 8080; `0` picks a free port) and `server.address` (default every interface). It speaks HTTP/1.1 with keep-alive, `Content-Length` and chunked request bodies, and a 2 MB body limit (413). It logs `Coil web server initialized with port 8080 (http)` before the beans and `Coil web server started on port 8080 (http) with context path '/'` after them. A port already in use fails the start: `Web server failed to start. Port 8080 was already in use.` The property `local.server.port` holds the bound port. |
| Keep-alive | A running web server keeps the process up after `main` returns, as Tomcat's non-daemon thread keeps the JVM alive. SIGINT/SIGTERM close every context, stopping its server (`Commencing graceful shutdown…`, `Graceful shutdown complete`), and exit 130/143. |
| `coil.http` | `Request` is a handle: `getMethod`, `getRequestURI`, `getQueryString`, `getParameter`, `getParameterValues`, `getParameterNames`, `getHeader`, `getHeaderNames`, `getContentType`, `getContentLength`, `getRemoteAddr`, `getBody`. `ResponseEntity<T>` has constructors `(Int status)` and `(T body, Int status)`; statics `ok(T)`, `ok()`, `status(Int)`, `noContent()`, `notFound()`, `badRequest()`, `internalServerError()`; and `getStatusCode`, `getBody`, `hasBody`, `getHeaders`, `header(String, String)`, `body(T)` (both return a changed copy). `HttpStatus` holds `Int` constants (`HttpStatus.CREATED` is 201), because Coil has no enums yet. |

**Threading.** Each application's server runs on its own thread, and requests to one
application are handled one at a time. Coil has no synchronization yet, so this keeps
handler code free of data races within an application. `main` and other applications
still run concurrently. Logging, identity numbers and log levels are thread-safe.

**Tests.** `tests/run.sh` gains `<dir>.http`: the runner starts the program, waits for
startup, sends each request over `/dev/tcp` and records the responses, then sends the
signal. Ports come from `server.port = 0` and are read from the startup log. Ports and
timestamps are masked.

## 5c. JSON request bodies

| Feature | Spring behaviour, as it applies to Coil |
| --- | --- |
| `@RequestBody T` | Any type but `String` (raw text) is read as JSON: builtins, project classes (not beans), and `List`/`Set`/`Map` of those (`Map` keys are builtins). `required = false` lets a missing body be `null`. |
| Classes | Jackson's defaults: created with the no-argument constructor, then each property is set through a public setter (`setX`, including `@Setter`'s; property `x`), else written to a public non-final field. Unknown properties are ignored (Spring Boot turns `FAIL_ON_UNKNOWN_PROPERTIES` off). A class without a no-argument constructor fails at request time: `Cannot construct instance of ...`. |
| Coercion | Jackson's: `"5"` to `Int`, `2.9` to `Int` (truncated), numbers and booleans to `String`, `"true"`/`"false"` to `Boolean` (numbers are rejected), JSON `null` to `null`. |
| Errors | 400, logged at WARN as `Resolved [HttpMessageNotReadableException: JSON parse error: ...]`, with Jackson's wording, `[line: L, column: C]` for syntax errors and `(through reference chain: t.Person["address"]->t.Address["zip"])` for property errors. An empty required body: `Required request body is missing`. |

Generated code: every class of a web program gets `coil_json_read(const JsonValue &)` and, when it has a no-argument constructor, `coil_json_new()`. The runtime (`coil/web/web.hpp`) has the parser (`JsonParser`, `JsonValue`) and `read` overloads. Tests: `tests/run/web_json`.

## Later (not in Phase 5)

- Constructor injection, `@Qualifier`/`@Primary`, `@Bean` methods, `ctx.getBean(...)`
  (needs generic instance methods), interfaces (beans by supertype).
- `@ResponseStatus`, `@ExceptionHandler`,
  content negotiation, `server.servlet.context-path`, HTTPS, wildcard patterns.
- Profiles and external config files (from Phase 4's list).

## Coil-specific rules (override Spring)

- **`@Autowired` fields are shared and final**; everything else is copied.
- **`void` handlers answer an empty `200`.**
- **`run` does not block**; a running web server keeps the process up.
- **One request at a time per application** (until Coil has synchronization).
- Scanning and wiring errors are **compile errors** instead of startup failures.

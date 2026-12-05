# Phase 4 — `coil.boot`: Applications, Lifecycle & Configuration

**Status: complete (4a–4b, 2026-12-05).** `wsl make test`: 99/99 passing in both the
release and `DEBUG=1` (ASan/UBSan) builds. `04_boot` builds and runs; its output is
golden-tested.

**Goal.** `04_boot` compiles and runs. `CoilApplication.run(BootApp.class, argc, argv)`
starts an application context the way `SpringApplication.run` does, then returns
without blocking, so the statements after it run (a recorded Coil decision: several
services can be started from one program). The application reads its settings from
`application.toml`, overridable from the environment and the command line.

**Ground rules.** As in Phase 3: undecided questions follow Spring Boot (and Java for
language questions); recorded Coil decisions override that and are listed at the end.

Phase 4 has two steps. Each ends with green tests.

## 4a. Applications and their lifecycle

| Feature | Spring behaviour, as it applies to Coil |
| --- | --- |
| `X.class` | A class literal of type `Class<X>` (Java's `java.lang.Class`, implicitly imported). `getName()` is `"boot.BootApp"`, `getSimpleName()` is `"BootApp"`, `toString()` is `"class boot.BootApp"`. `X.class == X.class` is true. |
| `@Application` | `@SpringBootApplication`. Marks a class that `CoilApplication.run` can start. It needs a no-argument constructor. |
| `CoilApplication.run(X.class[, argc], argv)` | `SpringApplication.run`. Prints the banner, creates the application's bean (a new `X`, separate from the instance running `main`, as in Spring), injects its `@Value` fields, calls its `@PostConstruct` methods, logs the startup lines and returns an `ApplicationContext`. It does not block. |
| Startup log | `Starting BootApp v0.1.0 with PID 4242` and `Started BootApp in 0.003 seconds (process running for 0.004)`, logged under the application class. |
| Banner | Printed to stdout before the startup log. `coil.main.banner-mode` is `console` (default), `log` or `off`. |
| `ApplicationContext` | `getId()`, `getEnvironment()`, `isActive()`, `isRunning()`, `getStartupDate()`, `close()`. `CoilApplication.exit(ctx)` closes it and returns exit code 0. |
| `@PostConstruct` / `@PreDestroy` | Jakarta lifecycle callbacks: no-argument instance methods, called after injection and when the context closes. |
| Shutdown | When `main` returns, open contexts are closed, newest first (Spring's shutdown hook). A context with `coil.main.keep-alive = true` keeps the process running until SIGINT/SIGTERM, which close every context and exit with 128 + signal (130 / 143, as the JVM does). |
| Startup failure | An exception during `run` logs `Application run failed` (ERROR, `coil.boot.CoilApplication`), closes the context and propagates, so the program exits with code 1. |

**Value semantics.** `ApplicationContext`, `Environment` and `Class` are *handles*:
copying one copies the handle, not the application, so `ctx2 = ctx; ctx2.close()`
closes the one application. `==` and `equals` compare what the handles point to.

## 4b. Externalized configuration

| Feature | Spring behaviour, as it applies to Coil |
| --- | --- |
| Properties | Every application setting in `application.toml` becomes a property named by its table path: `[server] port = 8080` is `server.port`. Root `name` / `version` become `coil.application.name` / `coil.application.version` (Spring's `spring.application.name`). They are compiled into the binary, like `application.properties` on the classpath. |
| Arrays | `ports = [8000, 8001]` gives `database.ports[0]`, `database.ports[1]`, and `database.ports` = `"8000,8001"` (Spring converts comma lists to collections). |
| TOML | Adds dotted keys (`server.port = 8080`), quoted keys (`"boot.service" = "DEBUG"`), floats and dotted table names (`[logging.level]`). |
| Precedence | Highest first: command-line `--key=value` arguments passed to `run`; OS environment, with relaxed names (`SERVER_PORT` for `server.port`); `application.toml`. |
| Placeholders | `${key}` and `${key:default}` in values, resolved when read. `${env.NAME}` reads environment variable `NAME` (Coil spelling, used by `example_coil_app`). An unresolvable placeholder throws `IllegalArgumentException: Could not resolve placeholder 'x' in value "${x}"`; a cycle is reported too. |
| `Environment` | `ctx.getEnvironment()`: `getProperty(key)` (`null` if absent), `getProperty(key, default)`, `containsProperty`, `getRequiredProperty` (`IllegalStateException` if absent), `resolvePlaceholders`, `resolveRequiredPlaceholders`. |
| `@Value("${server.port}")` | Field injection, converted to the field's type: `String`, `Int`, `Double`, `Float`, `Boolean`, `Char`, `List<…>`/`Set<…>` of those (comma-separated). `""` converts to `null` for non-`String` types, as Spring does. The argument must be a constant `String` (a literal, a `static final String`, or `+` of those). |
| Logging | `logging.level.root` and `logging.level.<prefix>` (`TRACE`, `DEBUG`, `INFO`, `WARN`, `ERROR`, `OFF`). As in Spring Boot, the root level becomes `INFO` once an application starts; before that every level prints (Logback's default). |

## As built

**Compiler.**
- **Config** (`config.c`). Every setting outside the compiler's keys becomes a
  flattened `ConfigProp` (`AppConfig.props`), in file order; the driver hands them, the
  project name and version to codegen (`CodegenApp`). The TOML subset gains dotted and
  quoted keys, floats (`0.75`, `1.5e3`, `1_000`), and real array parsing: elements are
  strings or scalars; nested arrays and inline tables are errors.
- **Library tables** (`sema.c`). `Class<T>` (`coil.lang`, visible without an import) and
  `CoilApplication`, `ApplicationContext`, `Environment` (`coil.boot`) are signature
  tables like `coil.util`. A library class's package now comes from its qualified name.
- **`X.class`** works for project classes. Builtin types and library classes are errors,
  and `Class<T>`'s argument must be a project class.
- **Annotations.** `@Application` (class, no arguments, needs a no-argument
  constructor). `@Value` (instance, non-final field of a convertible type). `@PostConstruct`
  / `@PreDestroy` (non-static, no parameters; several are allowed and run in declaration
  order). All three member annotations work only inside an `@Application` class for
  now. Their misuse and missing imports have their own messages.
- **Constant folding.** `@Value`'s argument is checked like a static initializer, then
  folded: string literals, `static final String` fields with constant initializers, and
  `+` of those. This also serves `coil.web`'s route annotations later.
- **`CoilApplication.run(X.class, ...)`** is an error unless `X` is `@Application`.
- **Codegen.** `X.class` is `::coil::lang::Class<X>()`. Classes used in `.class` or
  annotated `@Application` get `coil_qualified` / `coil_simple`. An `@Application` class
  gets `coil_boot_new` (its no-argument constructor), `coil_boot_inject` (one
  `field("port", "${server.port}", this->port)` per `@Value`), `coil_boot_init` and
  `coil_boot_destroy`. The program gets `::coil::boot::app_info()` with the properties.
  Programs without `@Application` generate exactly what they did before (the
  `02_modules` codegen golden is unchanged).
- **Driver.** Programs link with `-pthread`.

**Runtime.**
- **`coil/lang/class.hpp`**: `Class<T>`. Hash code is `getName().hashCode()`.
- **`coil/boot/boot.hpp`**:
  - **Property sources** per context: `--key=value` arguments (Spring's
    `SimpleCommandLineArgsParser`: `--flag` is `""`, repeats join with `,`, `--=x` is
    `IllegalArgumentException: Invalid argument syntax`), then environment variables
    (`server.port`, `server_port`, `SERVER.PORT`, `SERVER_PORT`; `a.b[0]` as `A_B_0`),
    then `application.toml`.
  - **Placeholders** follow Spring's `PropertyPlaceholderHelper`: nested `${a:${b}}`,
    defaults, cycle detection, strict or lenient.
  - **Conversions** follow Spring's defaults: numbers trimmed; booleans accept
    `true/on/yes/1` and `false/off/no/0`; empty text is `null` except for `String`;
    collections split on `,` and trim each element.
  - **Startup.** `run` installs the shutdown machinery once, applies the log levels,
    prints the banner, logs `Starting`, creates the bean, injects it, calls
    `@PostConstruct`, registers the context and logs `Started`. On an exception it logs
    `Application run failed` and rethrows. Failures are wrapped as Spring does:
    `BeanCreationException: Error creating bean with name 'app': Injection of @Value
    field 'port' failed; ...` or `Invocation of init method 'start' failed; ...`.
  - **Shutdown.** The first `run` blocks SIGINT/SIGTERM and starts a `sigwait` thread.
    `rt::run_main` calls the boot hook after `main` (also after an uncaught exception):
    it waits while keep-alive contexts are open, then closes all contexts newest first.
    A signal closes them from the signal thread and exits 128 + signal. A failing
    `@PreDestroy` logs `WARN ... Invocation of destroy method 'stop' failed on bean
    with name 'app': ...` and shutdown continues.
- **`runtime.hpp`**: log levels (`rt::log_levels`, longest-prefix match per logger), the
  `after_main` hook, `==` for handle types (`coil_handle`), and `rt::str(const char *)`
  (a runtime literal used to print as `true`).

**Choices made:**
- **Bean name** is the decapitalized simple class name (`bootApp`), as in Spring.
- **App name.** `coil.application.name` is the project name (or `application.toml`'s
  `name`). Root keys are not properties themselves, so an environment variable such as
  `NAME` cannot override them by accident.
- **Context id** is `coil.application.name`. `ApplicationContext.toString()` is
  `ApplicationContext[id=lifecycle, application=t.App, active=true]`.
- **No "No active profile" line**: profiles come later.
- **Banner** prints Coil's version: `:: Coil ::  (v0.1.0)`. `coil.main.log-startup-info =
  false` turns off the Starting/Started lines.
- **`run` holds the lifecycle lock** while it starts an application, so a signal during
  startup waits for it before closing everything.

**Tests.**

| Test | Covers |
| --- | --- |
| `tests/run/boot_lifecycle` | Two applications, `Class` methods and `==`, every `@Value` type, placeholders, arrays, dotted/quoted keys, environment (`boot_lifecycle.env`) and command-line (`boot_lifecycle.args`) overrides, `Environment` and `ApplicationContext` methods, handle copies, `close`/`exit`, log levels, close at the end of `main` |
| `tests/run/boot_fail` | A conversion failure in the second application; the first is still closed; failing `@PreDestroy` |
| `tests/run/boot_init_fail` | An unresolvable placeholder; `banner-mode = "log"`; `log-startup-info = false` |
| `tests/run/boot_post_construct_fail` | An exception in `@PostConstruct` |
| `tests/run/boot_signal` | `keep-alive`, SIGTERM (`boot_signal.signal`), exit 143, close order |
| `tests/sema/errors/boot` | 25 diagnostics for `.class`, `Class<T>` and the boot annotations |
| `tests/sema/errors/bad_toml_values` | Nested arrays, inline tables, bad separators and floats, duplicate dotted keys |
| `tests/examples/04_boot.expected` | The rung itself |

`tests/run.sh` now masks PIDs and startup times. It also supports `<dir>.env`
(environment variables) and `<dir>.signal` (start the program in the background and
signal it once it logs `waiting for a signal`).

## Later (not in Phase 4)

- **Components and dependency injection** (`@Component`, `@Service`, `@Autowired`),
  following the rule under "Dependency injection" below.
- **`coil.web`** (`@RestController`, routes, the HTTP server) for `example_coil_app`.
- Profiles (`application-dev.toml`, `coil.profiles.active`), external config files
  next to the binary, `@ConfigurationProperties`, custom banners, SpEL `#{...}`.

## Dependency injection (decided, for the next phase)

Assignment makes full, independent copies, but injected dependencies are shared:

- **`@Autowired` fields are shared.** Components are injected with `@Autowired`. Such
  a field refers to the one shared, container-owned component, not a copy, so two
  controllers that autowire a repository see the same repository.
- **They are final after injection.** An `@Autowired` field is implicitly final once
  the container has injected it; assigning to it is a compile error.
- **Ordinary assignment still copies.** `Repo r = this.repo;` gives `r` an independent
  copy. Only the `@Autowired` field itself is shared.

Phase 4 did not need this; components and `coil.web` will.

## Coil-specific rules (override Spring)

- **`run` does not block**; the process stays up only for keep-alive contexts.
- **Value-copy objects**, except the library handles above and (next phase)
  `@Autowired` fields.
- **`${env.NAME}`** placeholders for environment variables.
- **`void main(Int argc, List<String> argv)`**; `argc` is accepted by `run` and ignored.

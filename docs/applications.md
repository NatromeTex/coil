# Applications

`coil.boot` does the job of Spring Boot's core: it starts an application, creates its
components, connects them and gives them their settings. For HTTP, see [Web](web.md).

- [Starting an application](#starting-an-application)
- [Components](#components)
- [Scheduled methods](#scheduled-methods)
- [Timers](#timers)
- [Asynchronous methods](#asynchronous-methods)
- [Retrying](#retrying)
- [Configuration](#configuration)
- [Logging](#logging)

## Starting an application

```java
// src/shop/ShopApp.cl
entry shop.ShopApp;

import coil.Logger;
import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.util.List;

@Logger
@Application
public class ShopApp {

    void main(Int argc, List<String> argv) {
        CoilApplication.run(ShopApp.class, argc, argv);
        log.info("started");
    }
}
```

`run` prints the banner, creates every component and returns. It doesn't block, so the code
after it runs. Pass it `main`'s arguments so that settings can be given on the command line.

**When the program ends.** Once `main` returns, the program closes its applications and
exits, unless one of them has a web server, has `@Scheduled` methods or sets
`coil.main.keep-alive = true`. Those keep running until Ctrl+C or `SIGTERM`. The exit code is then 130 or 143, as with a JVM.

**Several applications.** A program can call `run` for more than one `@Application` class.
Each has its own components and, if it has controllers, its own web server. They share
`application.toml`, so two web applications need different ports. Give one of them its own
arguments: `CoilApplication.run(AdminApp.class, List.of("--server.port=8081"))`.

**If startup fails**, the log shows `Application run failed`, components that were already
created are closed, and the program exits with code 1.

### `ApplicationContext`

`run` returns the running application:

| Method | Purpose |
| --- | --- |
| `getEnvironment()` | The settings, see [Configuration](#configuration) |
| `close()` | Stops the application |
| `isActive()`, `isRunning()`, `getId()`, `getStartupDate()` | Its state, name and start time (milliseconds) |
| `containsBean(name)`, `getBeanDefinitionCount()`, `getBeanDefinitionNames()` | Which beans it has |
| `getBean(Type.class)`, `getBean(name, Type.class)` | A bean, see [Getting a bean in code](#getting-a-bean-in-code) |

`CoilApplication.exit(ctx)` closes the application and returns `0`.

## Components

Annotate a class to have the application create one instance of it:

| Annotation | For |
| --- | --- |
| `@Component` | Anything |
| `@Service`, `@Repository` | The same, named for their role |
| `@RestController` | HTTP endpoints, see [Web](web.md) |
| `@Application` | The application class is a component too |

The application finds components in **its own package and the packages below it**. With
`shop.ShopApp` as the application, `shop.orders.OrderService` is found and
`billing.InvoiceService` is not.

A component must be a concrete class. The exception is an interface that extends
`JpaRepository`, which Coil [implements for you](database.md#repositories).

### Constructor injection

Give a component a constructor that takes the components it needs:

```java
// src/shop/OrderRepository.cl
module shop;

import coil.boot.Repository;
import coil.util.List;

@Repository
public class OrderRepository {
    private List<String> orders = new List<>();

    public void save(String order) {
        orders.add(order);
    }

    public Int count() {
        return orders.size();
    }
}
```

```java
// src/shop/OrderService.cl
module shop;

import coil.boot.Service;

@Service
public class OrderService {
    private final OrderRepository repository;

    public OrderService(OrderRepository repository) {
        this.repository = repository;
    }

    public Int place(String order) {
        repository.save(order);
        return repository.count();
    }
}
```

- The parameter refers to the application's one `OrderRepository`, which everything that
  injects it shares. This is the exception to Coil's rule that
  [objects are copied](coming-from-spring.md#objects-are-values).
- A field that the constructor sets from such a parameter (`this.repository = repository;`)
  shares the component too. Only constructors can assign it.
- Call methods on the field directly. `OrderRepository r = repository;` makes a separate
  copy, and orders saved to `r` are lost.
- The container calls the constructor marked `@Autowired`. Without one it calls the only
  constructor, or else the one without parameters.
- A parameter of a builtin type needs [`@Value`](#reading-settings-with-value):
  `OrderService(@Value("${shop.limit}") Int limit, OrderRepository repository)`.
- This works for any class's constructor. `new OrderService(repository)` in a
  [`@Bean` method](#bean-methods) shares `repository` too. A parameter shares when its type
  is a component's class, an interface or superclass of one, or a type a `@Bean` method
  returns.

### Field injection with `@Autowired`

```java
@Service
public class OrderService {
    @Autowired
    OrderRepository repository;
}
```

- The field shares the component, like a constructor parameter does.
- The field can't be assigned, can't be static and can't have an initializer.
- Injected fields are still `null` in the constructor. Use `@PostConstruct` for work that
  needs them.

### Which bean is injected

The type can be the component's class, an interface it implements, a superclass, a
[repository](database.md#repositories) interface, or the type that a `@Bean` method returns.
When several beans have that type:

1. `@Qualifier("name")` on the field or parameter chooses one by name.
2. Otherwise the bean marked `@Primary` is used.
3. Otherwise the one whose name is the field's or parameter's name is used.

```java
// src/shop/Notifier.cl
module shop;

public interface Notifier {
    String send(String text);
}
```

```java
// src/shop/MailNotifier.cl
module shop;

import coil.boot.Component;
import coil.boot.Primary;

@Component
@Primary
public class MailNotifier implements Notifier {
    public String send(String text) {
        return "mail: " + text;
    }
}
```

```java
// src/shop/SmsNotifier.cl
module shop;

import coil.boot.Component;

@Component
public class SmsNotifier implements Notifier {
    public String send(String text) {
        return "sms: " + text;
    }
}
```

```java
// src/shop/Alerts.cl
module shop;

import coil.boot.Qualifier;
import coil.boot.Service;

@Service
public class Alerts {
    private final Notifier usual;
    private final Notifier urgent;

    public Alerts(Notifier usual, @Qualifier("smsNotifier") Notifier urgent) {
        this.usual = usual;   // MailNotifier: @Primary
        this.urgent = urgent; // SmsNotifier
    }
}
```

Components are named after their class: `orderService`. Use `@Service("orders")` to choose
another name, which you need when two components have the same simple name.

### `@Bean` methods

A `@Configuration` class creates beans from methods. That's useful for library classes, which
you can't annotate:

```java
// src/shop/SecurityConfig.cl
module shop;

import coil.boot.Bean;
import coil.boot.Configuration;
import coil.security.BCryptPasswordEncoder;
import coil.security.PasswordEncoder;

@Configuration
public class SecurityConfig {
    @Bean
    public PasswordEncoder passwordEncoder() {
        return new BCryptPasswordEncoder();
    }
}
```

```java
// src/shop/Accounts.cl
module shop;

import coil.boot.Service;
import coil.security.PasswordEncoder;

@Service
public class Accounts {
    private final PasswordEncoder encoder;

    public Accounts(PasswordEncoder encoder) {
        this.encoder = encoder;
    }

    public String hash(String password) {
        return encoder.encode(password);
    }
}
```

- The bean is named after the method (`passwordEncoder`). Use `@Bean("name")` to choose
  another name. `@Primary` works on the method too.
- A `@Bean` method's parameters are injected like a constructor's.
- Any component can have `@Bean` methods, and they can be `static`.
- A parameter or field of a library type such as `PasswordEncoder` gets its own copy of the
  bean. Only project classes and interfaces are shared.
- Unlike Spring, calling one `@Bean` method from another creates a second object. Take the
  bean as a parameter instead.

### Getting a bean in code

`ctx.getBean(OrderService.class)` and `ctx.getBean("orderService", OrderService.class)` return
the application's bean. Methods you call on the result change the bean, and a variable you store
it in has a copy. An interface or superclass works too; if several beans have it, the
`@Primary` one is returned, else `NoUniqueBeanDefinitionException` is thrown.

### Checked when you compile

`coil check` reports wiring mistakes that Spring reports at startup:

```
Field 'far' in 'g.Main' required a bean of type 'far.Far' that could not be found: application 'g.Main' scans package 'g' and its subpackages
Parameter 0 of constructor in 'g.Alerts' required a single bean of type 'g.Notifier', but 2 were found: 'mailNotifier', 'smsNotifier'; mark one with @Primary, or choose one with @Qualifier("name")
circular dependency between beans of application 'g.Main': repo -> loop -> repo
bean name 'dup' for class 'g.DupB' conflicts with class 'g.DupA' in application 'g.Main'; name one with @Service("...")
```

### Lifecycle methods

```java
// src/shop/Cache.cl
module shop;

import coil.Logger;
import coil.boot.Component;
import coil.boot.PostConstruct;
import coil.boot.PreDestroy;

@Logger
@Component
public class Cache {

    @PostConstruct
    void load() {
        log.info("loading");
    }

    @PreDestroy
    void flush() {
        log.info("flushing");
    }
}
```

`@PostConstruct` runs after injection, and `@PreDestroy` when the application closes. Both
take no parameters and can't be static. Dependencies are created first and destroyed last.

## Scheduled methods

`@Scheduled` runs a component's method again and again. There is nothing to switch on: Coil has
no `@EnableScheduling`.

```java
// src/shop/Cleanup.cl
module shop;

import coil.Logger;
import coil.boot.Component;
import coil.boot.Scheduled;

@Logger
@Component
public class Cleanup {

    @Scheduled(fixedRate = 5000)
    void heartbeat() {
        log.info("still here");
    }

    @Scheduled(fixedDelayString = "${cleanup.pause:10m}", initialDelayString = "30s")
    void removeOldCarts() {
        log.info("removing old carts");
    }

    @Scheduled(cron = "0 0 3 * * MON-FRI")
    void report() {
        log.info("it is 3 o'clock on a weekday");
    }
}
```

| Argument | The method runs |
| --- | --- |
| `fixedRate` | Every so many milliseconds, counted from start to start |
| `fixedDelay` | Again so many milliseconds after it has ended |
| `cron` | At the times that a cron expression gives |
| `initialDelay` | For the first time after so many milliseconds. Not with `cron` |

Give one of the first three. `fixedRate`, `fixedDelay` and `initialDelay` are constants, such as
`60 * 1000`. `fixedRateString`, `fixedDelayString` and `initialDelayString` take text instead:
`"1500"`, `"30s"`, `"5m"`, `"2h"`, `"PT30S"`, or a [setting](#configuration), `"${key}"`.

**Cron expressions** have Spring's six fields: second, minute, hour, day of the month, month and
day of the week, in local time. Each is `*`, a number, a range `9-17`, a list `1,15` or steps
`*/10`. Months and weekdays can be names, such as `JAN` and `MON`, and 0 and 7 are both Sunday.
`L` is the last day of the month, `5L` its last Friday, `MON#2` its second Monday, and `15W` the
weekday nearest to the 15th. `@hourly`, `@daily`, `@weekly`, `@monthly` and `@yearly` work too.
`"-"` means never, so a setting can turn a method off. Mistakes are compile errors, unless the
expression comes from a setting.

- The method takes no parameters and can't be static. What it returns is ignored.
- A method never overlaps itself. If a run takes longer than its `fixedRate`, the next one
  starts late.
- All scheduled methods of an application share **one thread**, so a slow one delays the others.
  `coil.task.scheduling.pool.size` sets the number of threads.
- An exception is logged, and the method runs again next time.
- Scheduled methods run at the same time as web requests. See [Threads](web.md#threads).
- They keep the program running, as a web server does. When the application closes, it waits for
  those that are running.

## Timers

`coil.boot.TaskScheduler` runs a `Runnable` later or again and again, at times that the program
chooses while it runs. A component can have one injected.

```java
// src/shop/Reservations.cl
module shop;

import coil.boot.Autowired;
import coil.boot.Component;
import coil.boot.CronTrigger;
import coil.boot.PostConstruct;
import coil.boot.TaskScheduler;
import coil.util.Duration;
import coil.util.Instant;
import coil.util.Map;
import coil.util.concurrent.ScheduledFuture;

@Component
public class Reservations {
    @Autowired
    private TaskScheduler scheduler;

    private Map<String, ScheduledFuture> expiring = new Map<>();
    private Map<String, Int> held = new Map<>();

    @PostConstruct
    void start() {
        scheduler.scheduleWithFixedDelay(() -> held.clear(), Duration.ofHours(24));
        scheduler.schedule(() -> held.clear(), new CronTrigger("0 0 3 * * *"));
    }

    public void hold(String item) {
        held.put(item, held.getOrDefault(item, 0) + 1);
        expiring.put(item, scheduler.schedule(() -> held.remove(item), Instant.now().plusSeconds(600)));
    }

    public Boolean confirm(String item) {
        ScheduledFuture timer = expiring.remove(item);
        return timer != null && timer.cancel(false);
    }
}
```

- `schedule(task, instant)` runs once, `schedule(task, new CronTrigger(expression))` at the
  times of a cron expression. `scheduleAtFixedRate(task, duration)` and
  `scheduleWithFixedDelay(task, duration)` repeat, and both take a first `Instant` before the
  duration.
- `ScheduledFuture` has `cancel(Boolean)`, `isDone()` and `isCancelled()`. `cancel` returns
  `true` if it kept the task from running again; a task that runs now finishes. Copies of a
  future are the same timer, so it can be kept in a field or a `Map`.
- The tasks share the threads of [`@Scheduled` methods](#scheduled-methods):
  `coil.task.scheduling.pool.size`, one by default.
- A lambda that reads or changes its component's fields takes the component's lock while it
  runs, as the component's methods do, so it waits for a method that is running to end.
- A lambda that uses `this` must be scheduled by a component, and not from its constructor.
  Anywhere else, copy what it needs into local variables.
- An exception is logged, and a repeating task runs again.
- Waiting timers don't keep a program running. When the application closes, they are dropped,
  and tasks that are running finish first.

## Asynchronous methods

`@Async` on a component's method runs it on another thread. The caller goes on at once. There
is nothing to switch on: Coil has no `@EnableAsync`.

```java
// src/shop/Mail.cl
module shop;

import coil.Logger;
import coil.boot.Async;
import coil.boot.Autowired;
import coil.boot.Component;
import coil.util.Duration;
import coil.util.concurrent.CompletableFuture;

@Component
@Logger
public class Mail {
    @Async
    public void send(String to) {
        log.info("sending to {}", to);
    }

    @Async
    public CompletableFuture<String> render(String template) {
        return CompletableFuture.completedFuture("<p>" + template + "</p>");
    }
}

@Component
@Logger
public class Orders {
    @Autowired
    private Mail mail;

    public void place(String customer) throws InterruptedException, ExecutionException, TimeoutException {
        CompletableFuture<String> page = mail.render("thanks");
        mail.send(customer);
        log.info("{}", page.get(Duration.ofSeconds(5)));
    }
}
```

- The method returns `void` or `CompletableFuture<T>`. It can't be static, and can't be a
  handler or a lifecycle method. It can have `@Transactional` or `@Scheduled` too.
- The arguments are copied, as everywhere in Coil: what the method does to them doesn't reach
  the caller.
- A call from within the same class is asynchronous too. In Spring it isn't.
- The method takes its component's lock when it runs, if the component has one. A thread that
  waits for a future lends the locks that it holds to the task, so waiting while holding one
  doesn't deadlock.
- The caller's transaction and security context are not carried over, as in Spring.
- `CompletableFuture<T>` has `completedFuture(x)`, `get()`, `get(Duration)`, `join()`,
  `isDone()`, `isCompletedExceptionally()` and `thenAccept(x -> ...)`, which runs on the thread
  that completes the future. When the method throws, `get()` throws a checked
  `ExecutionException` and `join()` a `CompletionException`, both with the exception as the
  cause. An exception from a `void` method is logged.
- Up to `coil.task.execution.pool.max-size` methods run at once, 8 by default. The others wait
  in a queue, which has no limit unless `coil.task.execution.pool.queue-capacity` gives one; a
  full queue throws `TaskRejectedException`.
- When the application closes, new calls are refused, and those that run or wait finish first,
  for up to 30 seconds (`coil.task.execution.shutdown.await-termination-period`).
- An object that you made with `new` runs its `@Async` methods at once, as in Spring.

## Retrying

`@Retryable` from `coil.boot` calls a component's method again when it throws, as Spring
Retry does. `@Recover` says what to do once it gives up.

```java
// src/shop/Stock.cl
module shop;

import coil.boot.Component;
import coil.boot.Recover;
import coil.boot.Retryable;
import coil.web.RestClient;

@Component
public class Stock {

    @Retryable(retryFor = ResourceAccessException.class, maxAttempts = 3, delay = 200, multiplier = 2)
    public String find(String name) {
        return RestClient.create("ipc://stock-service").get().uri("/items/{name}", name)
            .retrieve().body(String.class);
    }

    @Recover
    public String unknown(ResourceAccessException e, String name) {
        return "no stock figure for " + name;
    }
}
```

| Argument | Meaning | Default |
| --- | --- | --- |
| `retryFor` | An exception class, or `{A.class, B.class}`: what is worth another try, with subclasses | `Exception.class` |
| `noRetryFor` | What is not, even if `retryFor` covers it | none |
| `maxAttempts` | How many calls in all, the first included (1 to 100) | 3 |
| `delay` | Milliseconds between tries | 1000 |
| `multiplier` | What the delay is multiplied by after each try | 1 |
| `maxDelay` | Where the growing delay stops, in milliseconds | 30000 |

**Only retry what is safe to repeat.** A request that failed may still have been carried out:
retrying "create an order" can create two.

- A `@Recover` method is in the same class, has the same return type, and takes the same
  parameters, with the exception before them if it wants it. When several fit, the one for the
  most specific exception runs. It also runs for an exception that isn't retried. One that fits
  no `@Retryable` method is a compile error.
- With no `@Recover` method for it, the last exception reaches the caller.
- Every try gets the arguments as they were passed, and its own `@Transactional` transaction
  and `synchronized` lock. Arguments that `@Validated` refuses aren't retried.
- The thread waits during the delay. In a request handler that is one of
  [`server.threads.max`](web.md#threads). With `@Async`, the retries run on the executor.
- Unlike Spring, there is no `@EnableRetry`, a call from the same class is retried too, and
  `@Retryable` goes on a method, not a class.

## Configuration

Settings come from these places. The first that has a key wins:

1. **Command line**: `--server.port=9000`, if you passed the arguments to `run`
2. **Environment variables**: `SERVER_PORT=9000`
3. **[Files beside the program](#files-beside-the-program)**, read when it starts
4. **`application.toml`**, compiled into the executable

If a [profile](#profiles) is active, its files win over those without a profile, wherever they are.

A setting's name is its path in the file: `port` under `[server]` is `server.port`. For the
environment variable, replace dots with `_`, drop dashes and use upper case:
`shop.max-items` is `SHOP_MAXITEMS`.

The project's `application.toml` is read when you build. To change a setting of a built program, use
the command line, the environment or a file beside the program.

```toml
[shop]
name = "Corner shop"
max-items = 50
regions = ["eu", "us"]
api-key = "${env.SHOP_API_KEY:none}"
title = "${shop.name} (${server.port:8080})"
```

| Placeholder | Is replaced by |
| --- | --- |
| `${key}` | Another setting |
| `${key:default}` | The same, or `default` if there is none |
| `${env.NAME}`, `${env.NAME:default}` | An environment variable |

**Keep secrets out of `application.toml`**, because its values can be read from the
executable. Refer to them with `${env.NAME}`.

### Files beside the program

When an application starts, it looks in the directory it is run from for `application.toml` and
`config/application.toml`. Settings in them replace those that were compiled in, and
`config/` wins. The program doesn't need either file.

```toml
# config/application.toml on the server
[database]
url = "jdbc:postgresql://db.internal/shop"
```

`name`, `version` and `[compiler]` are ignored there. A mistake in a file stops startup, with its
line: `InvalidConfigDataException: config/application.toml:3: unterminated string`.

Two settings change where files are looked for. Set them on the command line or in the environment
(`COIL_CONFIG_ADDITIONALLOCATION`):

| Setting | Meaning |
| --- | --- |
| `coil.config.additional-location` | More places. They win over the usual ones |
| `coil.config.location` | The places to use instead. `classpath:/` is what was compiled in |

Both take files, and directories that contain an `application.toml`, separated by commas. A later one
wins. The program stops if one is missing, unless you put `optional:` in front:
`--coil.config.additional-location=/etc/shop/,optional:/run/secrets/shop.toml`.

### Profiles

A profile is a name for a way to run the program, such as `dev` or `prod`. Activate profiles with
`coil.profiles.active`:

```
./shop --coil.profiles.active=prod,metrics
COIL_PROFILES_ACTIVE=prod ./shop
```

**Settings.** A file `application-prod.toml` is used only if `prod` is active, and wins over
`application.toml`. It can be in the project, where it is compiled in, or
[beside the program](#files-beside-the-program). If several active profiles have a setting, the last
one wins. These files can't contain `name`, `version`, `[compiler]` or `coil.profiles.active`.

**Beans.** `@Profile` on a component, a `@Configuration` class or a `@Bean` method leaves it out
unless the profile is active:

```java
// src/shop/DiskStorage.cl
module shop;

import coil.boot.Component;
import coil.boot.Profile;

@Component
@Profile("prod")
public class DiskStorage implements Storage {
    public String place() {
        return "disk";
    }
}
```

```java
// src/shop/MemoryStorage.cl
module shop;

import coil.boot.Component;
import coil.boot.Profile;

@Component
@Profile("!prod")
public class MemoryStorage implements Storage {
    public String place() {
        return "memory";
    }
}
```

| `@Profile` | Active with |
| --- | --- |
| `"prod"`, `"!prod"` | The profile, or without it |
| `{"prod", "staging"}` | Any of them |
| `"eu & (prod \| staging)"` | An expression with `&`, `\|`, `!` and parentheses |

It works on controllers, advice classes and classes with `@Scheduled` methods too. If a missing or
second bean depends on the profile, you learn of it at startup, not when you compile.

| Setting | Default | Meaning |
| --- | --- | --- |
| `coil.profiles.active` | none | The active profiles, separated by commas |
| `coil.profiles.default` | `default` | The profiles to use if none is active. So `application-default.toml` and `@Profile("default")` are for running without one |
| `coil.profiles.include` | none | Profiles to activate in addition |
| `coil.profiles.group.<name>` | none | Profiles that `<name>` activates too: `production = ["prod", "metrics"]` |

In code, `Environment` has `getActiveProfiles()`, `getDefaultProfiles()` and
`matchesProfiles("prod & !eu")`.

### Reading settings with `@Value`

```java
// src/shop/ShopSettings.cl
module shop;

import coil.boot.Component;
import coil.boot.Value;
import coil.util.List;

@Component
public class ShopSettings {
    @Value("${shop.name}")
    String name;

    @Value("${shop.max-items:10}")
    Int maxItems;

    @Value("${shop.regions}")
    List<String> regions;
}
```

The field can be a `String`, `Int`, `Double`, `Float`, `Boolean` or `Char`, or a `List` or
`Set` of those, read from a TOML array or comma-separated text. `Boolean` accepts `true`,
`yes`, `on`, `1` and their opposites. `@Value` works in components only, on fields that are
neither static nor final.

A missing setting without a default, or a value that doesn't convert, stops startup:

```
BeanCreationException: Error creating bean with name 'main': Injection of @Value field 'greeting' failed; IllegalArgumentException: Could not resolve placeholder 'missing.key' in value "${missing.key}"
```

### Settings as an object

`@ConfigurationProperties` makes a bean of all settings with a prefix:

```java
// src/shop/MailProperties.cl
module shop;

import coil.Getter;
import coil.Setter;
import coil.boot.ConfigurationProperties;
import coil.util.Duration;
import coil.util.List;
import coil.util.Map;
import coil.validation.NotBlank;
import coil.validation.Validated;

@Getter
@Setter
@Validated
@ConfigurationProperties("mail")
public class MailProperties {
    @NotBlank
    private String host;
    private Int maxSize = 10;
    private Duration retryDelay;
    private List<MailServer> servers = List.of();
    private Map<String, String> headers;
}
```

```java
// src/shop/MailServer.cl
module shop;

public record MailServer(String host, Int port) {}
```

```toml
[mail]
host = "smtp.example.org"
max-size = 25
retry-delay = "30s"

[[mail.servers]]
host = "one"
port = 25

[[mail.servers]]
host = "two"

[mail.headers]
X-Sender = "shop"
```

Inject it like any component; it needs no `@Component`, and no `@EnableConfigurationProperties`.

- `maxSize` is `max-size` in a file. `maxSize`, `max_size` and `MAIL_MAX_SIZE` work too.
- A field without a setting keeps its value. In a class, the fields with a setter are filled; in a
  record, all components are.
- A field can be a builtin type, a `Duration`, an enum, another class or record, or a `List`, `Set`
  or `Map<String, ...>` of those.
- With `@Validated`, [constraints](web.md#validation) are checked at startup.
- A value that doesn't convert stops startup, and names the setting.

### Reading settings in code

`ctx.getEnvironment()` returns an `Environment`:

| Method | If the setting is missing |
| --- | --- |
| `getProperty(key)` | Returns `null` |
| `getProperty(key, default)` | Returns `default` |
| `getRequiredProperty(key)` | Raises `IllegalStateException` |
| `containsProperty(key)` | Returns `false` |
| `resolvePlaceholders(text)` | Leaves the placeholder as it is |
| `resolveRequiredPlaceholders(text)` | Raises `IllegalArgumentException` |

It also knows the active [profiles](#profiles).

An element of an array is `shop.regions[0]`.

### Settings that Coil reads

| Setting | Default | Meaning |
| --- | --- | --- |
| `server.port` | `8080` | Port to listen on. `0` picks a free one |
| `server.address` | every interface | Address to listen on, such as `127.0.0.1` |
| `server.max-http-request-header-size` | `8KB` | Limit for all headers of a request, such as `16KB`. Longer ones answer `400` |
| `server.error.include-message` | `never` | Whether [error responses](web.md#errors) have a `message`: `never`, `always` or `on_param` |
| `server.error.include-binding-errors` | `never` | The same for the `errors` of [validation](web.md#validation) |
| `server.threads.max` | `200` | How many requests are handled [at the same time](web.md#threads) |
| `coil.servlet.multipart.*` | | [Upload limits](web.md#limits) and temporary files |
| `server.tomcat.max-http-form-post-size` | `2MB` | Limit for a body that isn't multipart, and for the fields of one that is |
| `server.tomcat.max-part-count`, `max-part-header-size` | `50`, `512B` | Limits for [multipart](web.md#limits) requests |
| `server.tomcat.max-swallow-size` | `2MB` | How much of a refused body is read and dropped |
| `server.tomcat.connection-timeout` | `60s` | How long a body that a request thread reads may stall |
| `server.servlet.context-parameters.org.apache.tomcat.websocket.textBufferSize` | `8192` | Largest [WebSocket](web.md#websockets) message, in bytes |
| `logging.level.root` | `INFO` | Lowest level to log |
| `logging.level.<package or class>` | root's | The same, for part of the program. See [Logging](#logging) |
| `database.*` | no database | See [Databases](database.md#connecting) |
| `logs.*` | console only | Where the log goes. See [Log files](#log-files) |
| `coil.profiles.*` | | See [Profiles](#profiles) |
| `coil.config.location`, `.additional-location` | | [Where files are read from](#files-beside-the-program) |
| `coil.main.banner-mode` | `console` | `console`, `log` or `off` |
| `coil.main.log-startup-info` | `true` | Log the `Starting` and `Started` lines |
| `coil.main.keep-alive` | `false` | Keep running without a web server |
| `coil.task.scheduling.pool.size` | `1` | Threads for [`@Scheduled` methods](#scheduled-methods) and [timers](#timers) |
| `coil.task.execution.pool.max-size` | `8` | Threads for [`@Async` methods](#asynchronous-methods) |
| `coil.task.execution.pool.queue-capacity` | no limit | How many `@Async` calls can wait for a thread |
| `coil.task.execution.shutdown.await-termination-period` | `30s` | How long closing waits for `@Async` methods |
| `coil.main.web-application-type` | `servlet` | `none` starts no web server |
| `coil.security.user.name`, `.password`, `.roles` | `user`, generated | The [generated user](security.md#turning-it-on) |
| `server.servlet.session.timeout` | `30m` | How long an idle [login session](security.md#sessions) lasts |

Coil sets `coil.application.name` and `coil.application.version` from the `name` and `version`
in `application.toml`, and `local.server.port` to the port in use.

## Logging

`@Logger` gives a class a [`log`](standard-library.md#logging). Lines go to standard output,
unless you [choose otherwise](#log-files):

```
2026-12-13 14:03:07.123  INFO shop.OrderService : placed order 17
```

Set levels in `application.toml`. The most specific name wins:

```toml
[logging.level]
root = "WARN"
shop = "INFO"
"shop.orders" = "DEBUG"
```

The levels are `TRACE`, `DEBUG`, `INFO`, `WARN`, `ERROR` and `OFF`. They take effect when
`run` is called. Before that, and in programs without an application, everything is logged.

### Log files

`[logs]` in `application.toml` sets where the lines go:

```toml
[logs]
console = true
file = true
file-name = "logs/${coil.application.name}.%d.log"
rotation = "daily"
retention = "30d"
```

| Setting | Default | Meaning |
| --- | --- | --- |
| `logs.console` | `true` | Print the log to standard output |
| `logs.file` | `false` | Write the log to a file |
| `logs.file-name` | `logs/<application name>.%d.log` | The file's name, with its directory. Without rotation the default has no `.%d` |
| `logs.rotation` | `daily`, or `never` if the name has no `%d` | When a new file starts: `never`, `hourly`, `daily`, `weekly` (on Mondays) or `monthly` |
| `logs.retention` | `forever` | How long to keep old files: hours, days or weeks, such as `12h`, `30d` or `8w` |

In the file name:

| Write | For |
| --- | --- |
| `%d` | The date the file started: `2026-12-13`, `2026-12-13-14` if hourly, `2026-12` if monthly |
| `%d{yyyyMMdd}` | The date in your own format, of `yyyy`, `yy`, `MM`, `dd`, `HH`, `mm`, `ss` and punctuation other than `:` |
| `${key}` | Another [setting](#configuration) |
| `%%` | A percent sign |

- A relative name starts at the directory the program is run from. Missing directories are
  created, and `logs/%d{yyyy-MM}/%d{dd}.log` gives each month its own.
- The date must be exact enough to give each file its own name: daily files need the year, the
  month and the day.
- A program that starts again adds to the file that is there.
- Old files are deleted when the program starts and whenever a new file does. These are the
  files that **fit the name** and were last written longer ago than `retention`. Nothing else in
  the directory is touched, so give programs that share one different names.
- If the file can't be opened at startup, the program stops. If writing fails later, Coil says so
  once on standard error and prints the lines to standard output instead.
- `console = false` doesn't hide the banner. Use `coil.main.banner-mode` for that.

`[logs]` also works in programs without an application, from the start of `main`. The
[command line](#configuration) can change it only once `run` is called, as with any setting:
`--logs.file=false`. The environment can always: `LOGS_FILE=false`. An application reads those
variables even if `application.toml` has no `[logs]`.

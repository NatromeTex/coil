# Applications

`coil.boot` does the job of Spring Boot's core: it starts an application, creates its
components, connects them and gives them their settings. For HTTP, see [Web](web.md).

- [Starting an application](#starting-an-application)
- [Components](#components)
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
| `containsBean(name)`, `getBeanDefinitionCount()`, `getBeanDefinitionNames()` | Which components it has |

There is no `getBean`. `CoilApplication.exit(ctx)` closes the application and returns `0`.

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

A component must be a concrete class with a no-argument constructor. The exception is an interface
that extends `JpaRepository`, which Coil [implements for you](database.md#repositories).

### Injection with `@Autowired`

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

import coil.boot.Autowired;
import coil.boot.Service;

@Service
public class OrderService {
    @Autowired
    OrderRepository repository;

    public Int place(String order) {
        repository.save(order);
        return repository.count();
    }
}
```

- The field refers to the application's one `OrderRepository`, which everything that injects
  it shares. This is the exception to Coil's rule that
  [objects are copied](coming-from-spring.md#objects-are-values).
- Call methods on the field directly. `OrderRepository r = repository;` makes a separate
  copy, and orders saved to `r` are lost.
- The field can't be assigned, can't be static and can't have an initializer.
- Its type must be the component's class, or a [repository](database.md#repositories) interface.
  Other interfaces can't be injected yet.
- Injected fields are still `null` in the constructor. Use `@PostConstruct` for work that
  needs them.

Components are named after their class: `orderService`. Use `@Service("orders")` to choose
another name, which you need when two components have the same simple name.

### Checked when you compile

`coil check` reports wiring mistakes that Spring reports at startup:

```
Field 'far' in 'g.Main' required a bean of type 'far.Far' that could not be found: application 'g.Main' scans package 'g' and its subpackages
circular dependency between components: g.Repo -> g.Loop -> g.Repo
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

## Configuration

Settings come from three places. The first that has a key wins:

1. **Command line**: `--server.port=9000`, if you passed the arguments to `run`
2. **Environment variables**: `SERVER_PORT=9000`
3. **`application.toml`**, compiled into the executable

A setting's name is its path in the file: `port` under `[server]` is `server.port`. For the
environment variable, replace dots with `_`, drop dashes and use upper case:
`shop.max-items` is `SHOP_MAXITEMS`.

`application.toml` is read when you build. To change a setting of a built program, use the
command line or the environment.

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

An element of an array is `shop.regions[0]`.

### Settings that Coil reads

| Setting | Default | Meaning |
| --- | --- | --- |
| `server.port` | `8080` | Port to listen on. `0` picks a free one |
| `server.address` | every interface | Address to listen on, such as `127.0.0.1` |
| `server.threads.max` | `200` | How many requests are handled [at the same time](web.md#threads) |
| `logging.level.root` | `INFO` | Lowest level to log |
| `logging.level.<package or class>` | root's | The same, for part of the program. See [Logging](#logging) |
| `database.*` | no database | See [Databases](database.md#connecting) |
| `logs.*` | console only | Where the log goes. See [Log files](#log-files) |
| `coil.main.banner-mode` | `console` | `console`, `log` or `off` |
| `coil.main.log-startup-info` | `true` | Log the `Starting` and `Started` lines |
| `coil.main.keep-alive` | `false` | Keep running without a web server |
| `coil.task.scheduling.pool.size` | `1` | Threads for [`@Scheduled` methods](#scheduled-methods) |
| `coil.main.web-application-type` | `servlet` | `none` starts no web server |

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

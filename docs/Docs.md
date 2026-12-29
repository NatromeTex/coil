# Coil documentation

Coil is a language and framework for backend services. You write classes and annotations
much as you would in Java with Spring Boot, and the `coil` compiler turns them into a
native executable. There is no virtual machine and no garbage collector.

```java
// src/hello/HelloApp.cl
entry hello.HelloApp;

import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.util.List;
import coil.web.RestController;
import coil.web.httpMethod.Get;

@Application
@RestController
public class HelloApp {

    @Get("/hello")
    String hello(String name) {
        return "Hello " + name;
    }

    void main(Int argc, List<String> argv) {
        CoilApplication.run(HelloApp.class, argc, argv);
    }
}
```

Coil looks like Java, but it is not Java. The biggest difference is that **objects are
values: assigning, passing or returning one copies it**. If you know Spring Boot, read
[Coming from Java and Spring](coming-from-spring.md) before you write anything larger than
the example above.

## Guides

| Page | Read it to |
| --- | --- |
| [Getting started](getting-started.md) | Install Coil, run a first program and build a small REST service |
| [Coming from Java and Spring](coming-from-spring.md) | Learn what differs, what is missing and what to write instead |

## Reference

| Page | Covers |
| --- | --- |
| [Language](language.md) | Files and packages, types, `null`, objects, classes, interfaces, generics, lambdas |
| [Standard library](standard-library.md) | Strings and numbers, collections, dates and times, functional interfaces, helpers, passwords and hashes, signatures and key exchange, JWTs |
| [Applications](applications.md) | `@Application`, configuration and profiles, components and dependency injection, lifecycle, `@Scheduled`, logging |
| [Web](web.md) | Controllers, routes, parameters, JSON, responses, errors, the HTTP server |
| [Services over IPC](ipc.md) | `coil.ipc`: services that talk over Unix domain sockets |
| [Web security](security.md) | Logins by form, HTTP Basic, JWT or OAuth2, remember-me, access rules, CSRF, sessions, method security, filters |
| [Databases](database.md) | Connecting to SQLite, PostgreSQL or MySQL, entities, relations, inheritance, repositories, `JdbcTemplate`, transactions, the connection pool |
| [Testing](testing.md) | `coil test`, assertions, mocks, testing an application and its HTTP endpoints |
| [Projects and the `coil` command](cli.md) | Project layout, `application.toml`, commands, environment variables |

## For contributors

[Compiler internals](internals.md) describes how the compiler and runtime are put together,
the bundled Clang toolchain, and how to run the tests.

## Project status

Coil is at version 0.1.0 and still changing. The language, dependency injection,
configuration, scheduled methods, testing, the web server and its security, and repositories on SQLite, PostgreSQL or MySQL, with relations
between entities, work today.

When these pages don't mention a case, expect Coil to do what Java or Spring Boot does. That
is the rule the project follows for undecided questions.

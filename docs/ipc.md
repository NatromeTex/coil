# Services over IPC

`coil.ipc` lets the parts of a backend talk over Unix domain sockets instead of TCP ports.
One application, the orchestrator, listens to the network. The others listen only on a socket
file on the same machine, so nothing outside can reach them.

```
web ──TCP──▶ orchestrator ──ipc──▶ order-service ──ipc──▶ auth-service
```

It works the same on Linux, macOS and Windows 10 1803 or later. Your code never names a
socket file or a platform.

**What there is so far:** a service that listens at `ipc://<name>`, and `RestClient` calling
it. Starting each service as a process of its own is not there yet: see
[What is not there yet](#what-is-not-there-yet).

## A service

`@IpcService` on an `@Application` class gives it a name. Its web server then listens at
`ipc://<name>` instead of on a port. Controllers, JSON, validation, exception handlers and
security work as in [any web application](web.md).

```java
// src/shop/auth/AuthService.cl
module shop.auth;

import coil.boot.Application;
import coil.ipc.IpcService;

@Application
@IpcService("auth-service")
public class AuthService {}
```

A name is up to 63 lower-case letters, digits and `-`, starting with a letter and not ending
with `-`. Two applications can't have the same one. Both rules are checked when you compile.

## Calling a service

Use [`RestClient`](web.md#calling-other-services) with an `ipc://` URL. The part after
`ipc://` is the service's name, and the rest is the path. There is no port.

```java
RestClient auth = RestClient.create("ipc://auth-service");
String answer = auth.get().uri("/auth/check/{user}", user).retrieve().body(String.class);
```

Any service can call any other: calls don't go through the orchestrator. A service that isn't
listening throws `ResourceAccessException`, and a 4xx or 5xx answer throws as it does over
HTTP.

A redirect from an `http` or `https` address to an `ipc` one is refused, and so is the
reverse. Still, never build a URL from what a client sends: a whole URL taken from a request
could name a service inside.

To try again when a service is briefly away, use [`@Retryable`](applications.md#retrying).

## The orchestrator

It is an ordinary application, without `@IpcService`, so it listens on `server.port`. Nothing
of the other services is public: what the web may use, the orchestrator has a controller for.

```java
// src/shop/gateway/GatewayController.cl
module shop.gateway;

import coil.web.PathVariable;
import coil.web.RestClient;
import coil.web.RestController;
import coil.web.httpMethod.Get;

@RestController
public class GatewayController {

    @Get("/orders/{user}")
    public String orders(@PathVariable String user) {
        return RestClient.create("ipc://order-service").get().uri("/orders/{user}", user)
            .retrieve().body(String.class);
    }
}
```

## Running them

Give each service a package of its own, next to the others: an application finds the
components [in its package and below](applications.md#components).

```
src/shop/
├── ShopApp.cl       entry shop.ShopApp;
├── gateway/         the orchestrator
├── auth/            @IpcService("auth-service")
└── orders/          @IpcService("order-service")
```

For now one `main` starts them all, in one process. The calls between them already go over
the sockets.

```java
void main() {
    CoilApplication.run(AuthService.class);
    CoilApplication.run(OrderService.class);
    CoilApplication.run(Gateway.class);
}
```

## The socket folder

The sockets are in a folder that only the user who runs the program can open:

| Platform | Folder |
| --- | --- |
| Linux, macOS | `$XDG_RUNTIME_DIR/coil-ipc/<project>`, or `/tmp/coil-ipc-<user id>/<project>` if that isn't set |
| Windows | `%TEMP%\coil-ipc\<project>` |

`<project>` is the `name` in `application.toml`. The environment variable `COIL_IPC_DIR` names
another folder. Programs that are built separately find each other only if they use the same
one.

- On Linux and macOS a folder that another user owns or can open is refused. On Windows the
  folder has the permissions of where it is, so keep `COIL_IPC_DIR` inside your profile.
- A socket path can have about 100 characters. A longer one is an error that says so.
- Beside `<name>.sock` is `<name>.sock.lock`. The service that runs holds the lock, so a second
  one can't take its name, and a socket left by a process that was killed is replaced.

**What this protects against.** Other machines can't connect, and neither can other users of
this one. Programs that run as the same user can.

## Testing

In a [`@CoilBootTest`](testing.md) an `@IpcService` application listens on a random TCP port
like any other, so `RestTestClient` works with it. Its calls to other services still go to
`ipc://`.

## What is not there yet

- A supervisor that starts each service in its own process, restarts it and stops it.
- A secret for each launch, which services ask of their callers.
- A compile error when one service imports another's classes, or calls a name that no
  service has.
- `[services.<name>]` settings. All services read the same `application.toml`.
- WebSockets over `ipc://`, and several instances of one service.

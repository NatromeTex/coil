module ipc;

import coil.boot.Application;
import coil.boot.Component;
import coil.ipc.IpcService;

@Application
@IpcService("auth-service")
class Taken {}

@Application
@IpcService("Auth_Service")
class BadName {}

@Application
@IpcService("../escape")
class Escape {}

@Application
@IpcService
class NoName {}

@Component
@IpcService("worker")
class NotAnApplication {}

@Application
class OnAMember {
    @IpcService("member")
    void f() {}
}

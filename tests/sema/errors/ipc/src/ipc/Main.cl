entry ipc.Main;

import coil.boot.Application;
import coil.boot.Component;
import coil.ipc.IpcService;

@Application
@IpcService("auth-service")
public class Main {
    void main() {}
}

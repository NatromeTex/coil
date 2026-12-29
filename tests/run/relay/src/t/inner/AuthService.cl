module t.inner;

import coil.boot.Application;
import coil.ipc.IpcService;

@Application
@IpcService("ok-service")
public class AuthService {}

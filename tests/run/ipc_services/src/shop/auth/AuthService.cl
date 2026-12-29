module shop.auth;

import coil.boot.Application;
import coil.ipc.IpcService;

@Application
@IpcService("auth-service")
public class AuthService {}

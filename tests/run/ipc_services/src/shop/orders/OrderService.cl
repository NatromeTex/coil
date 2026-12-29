module shop.orders;

import coil.boot.Application;
import coil.ipc.IpcService;

@Application
@IpcService("order-service")
public class OrderService {}

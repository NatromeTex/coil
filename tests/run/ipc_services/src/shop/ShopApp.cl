entry shop.ShopApp;

import coil.boot.CoilApplication;
import coil.boot.ApplicationContext;
import coil.Logger;
import coil.web.RestClient;

import shop.auth.AuthService;
import shop.gateway.Gateway;
import shop.orders.OrderService;

@Logger
public class ShopApp {

    void main() {
        ApplicationContext auth = CoilApplication.run(AuthService.class);
        ApplicationContext orders = CoilApplication.run(OrderService.class);
        ApplicationContext gateway = CoilApplication.run(Gateway.class);

        String port = gateway.getEnvironment().getProperty("local.server.port");
        RestClient web = RestClient.create("http://127.0.0.1:" + port);

        // web -> gateway (TCP) -> orders (IPC) -> auth (IPC)
        log.info("{}", web.get().uri("/orders/{user}", "ada").retrieve().body(String.class));

        // What the gateway has no route for isn't reachable from outside.
        try {
            web.get().uri("/auth/check/{user}", "ada").retrieve().body(String.class);
        } catch (HttpClientErrorException e) {
            log.info("{}", e.getStatusCode());
        }

        RestClient direct = RestClient.create("ipc://auth-service");
        log.info("{}", direct.get().uri("/auth/check/{user}", "bob").retrieve().body(String.class));
        log.info("{}", direct.get().uri("/auth/check/{user}", "again").retrieve().body(String.class));

        try {
            RestClient.create("ipc://no-such-service").get().uri("/x").retrieve().body(String.class);
        } catch (ResourceAccessException e) {
            log.info("not listening");
        }

        auth.close();
        try {
            direct.get().uri("/auth/check/{user}", "bob").retrieve().body(String.class);
        } catch (ResourceAccessException e) {
            log.info("closed");
        }
        orders.close();
        gateway.close();
    }
}

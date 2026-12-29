module shop.orders;

import coil.web.PathVariable;
import coil.web.RestClient;
import coil.web.RestController;
import coil.web.httpMethod.Get;

@RestController
public class OrderController {

    @Get("/orders/{user}")
    public String orders(@PathVariable String user) {
        String auth = RestClient.create("ipc://auth-service").get().uri("/auth/check/{user}", user)
            .retrieve().body(String.class);
        return "2 orders; " + auth;
    }
}

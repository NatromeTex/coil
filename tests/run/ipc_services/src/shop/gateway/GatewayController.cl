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

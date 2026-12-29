module t.inner;

import coil.web.RestController;
import coil.web.httpMethod.Get;

@RestController
public class Ping {
    @Get("/ping")
    public String ping() {
        return "pong over ipc";
    }
}

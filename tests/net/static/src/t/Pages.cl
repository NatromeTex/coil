module t;

import coil.web.RestController;
import coil.web.httpMethod.Get;

@RestController
public class Pages {
    @Get("/ping")
    String ping() { return "pong"; }

    @Get("/media/route.txt")
    String route() { return "from the controller"; }
}

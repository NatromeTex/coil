module t;

import coil.web.PathVariable;
import coil.web.RestController;
import coil.web.httpMethod.Get;

@RestController
public class Routes {
    @Get("/a/{id}.avif")
    String one(@PathVariable String id) { return id; }

    @Get("/a/{name}.avif")
    String two(@PathVariable String name) { return name; }

    @Get("/a/{x}-{y}")
    String three(@PathVariable String x) { return x; }

    @Get("/a/{y}-{x}")
    String four(@PathVariable String x) { return x; }
}

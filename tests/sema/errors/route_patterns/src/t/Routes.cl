module t;

import coil.web.PathVariable;
import coil.web.RestController;
import coil.web.httpMethod.Get;

@RestController
public class Routes {
    @Get("/a/{x}{y}")
    String adjacent(@PathVariable String x) { return x; }

    @Get("/b/{n:\\d+}")
    String regex(@PathVariable Int n) { return "" + n; }

    @Get("/c/{x}.{x}")
    String twice(@PathVariable String x) { return x; }

    @Get("/d/{x.json")
    String open() { return ""; }

    @Get("/e/x}-{y}")
    String close() { return ""; }

    @Get("/f/*.ts")
    String star() { return ""; }

    @Get("/g/v{}")
    String unnamed() { return ""; }

    @Get("/h/{id}.avif")
    String missing(@PathVariable String name) { return name; }
}

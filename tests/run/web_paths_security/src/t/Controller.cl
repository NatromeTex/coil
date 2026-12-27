module t;

import coil.web.PathVariable;
import coil.web.RestController;
import coil.web.httpMethod.Get;

@RestController
public class Controller {
    @Get("/admin/{name}")
    String admin(@PathVariable String name) {
        return "admin " + name;
    }

    @Get("/poster/{file}")
    String poster(@PathVariable String file) {
        return "poster " + file;
    }

    @Get("/movie/{id}/{file}")
    String movie(@PathVariable String id, @PathVariable String file) {
        return "movie " + id + " " + file;
    }
}

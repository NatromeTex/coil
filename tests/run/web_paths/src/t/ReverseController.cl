module t;

import coil.web.PathVariable;
import coil.web.RouteMapping;
import coil.web.RestController;
import coil.web.httpMethod.Get;

@RestController
@RouteMapping("/r")
public class ReverseController {
    @Get("/{id}.avif")
    String poster(@PathVariable String id) {
        return "poster " + id;
    }

    @Get("/{file}")
    String file(@PathVariable String file) {
        return "file " + file;
    }

    @Get("/index.avif")
    String index() {
        return "index";
    }
}

module t;

import coil.web.PathVariable;
import coil.web.RequestBody;
import coil.web.RequestHeader;
import coil.web.RestController;
import coil.web.httpMethod.Delete;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class Api {

    @Get("/hello/{name}")
    public String hello(@PathVariable String name, @RequestHeader("X-Trace") String trace) {
        return "hello " + name + " " + trace;
    }

    @Post("/echo")
    public String echo(@RequestBody String body, @RequestHeader("Content-Type") String type) {
        return type + " | " + body;
    }

    @Delete("/thing")
    public String remove() {
        return "removed";
    }
}

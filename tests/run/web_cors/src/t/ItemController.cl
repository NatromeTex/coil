module t;

import coil.http.HttpMethod;
import coil.http.ResponseEntity;
import coil.web.CrossOrigin;
import coil.web.RestController;
import coil.web.httpMethod.Delete;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;
import coil.web.httpMethod.Put;

@RestController
public class ItemController {
    // No @CrossOrigin: only same-origin requests, and the global mappings.
    @Get("/plain")
    public String plain() {
        return "plain";
    }

    // Every origin, the mapped method, every header, 30 minutes.
    @CrossOrigin
    @Get("/open")
    public String open() {
        return "open";
    }

    @CrossOrigin(origins = {"http://one.example", "http://two.example/"}, methods = {HttpMethod.POST, HttpMethod.DELETE},
                 allowedHeaders = "X-Custom", exposedHeaders = {"X-Id", "X-Version"}, maxAge = 60,
                 allowCredentials = "true")
    @Post("/items")
    public String add() {
        return "added";
    }

    @CrossOrigin(originPatterns = "https://*.example.org:[8080,8443]")
    @Delete("/items/{id}")
    public String remove() {
        return "removed";
    }

    @CrossOrigin(origins = "http://one.example")
    @Get("/fail")
    public String fail() {
        throw new IllegalStateException("broken");
    }

    // Combined with the /api/** mapping: its origins and methods are added.
    @CrossOrigin(origins = "http://one.example", methods = HttpMethod.POST)
    @Post("/api/orders")
    public ResponseEntity<String> order() {
        return ResponseEntity.ok("ordered").header("X-Total", "1");
    }

    @Get("/api/orders")
    public String orders() {
        return "orders";
    }

    @Put("/api/orders")
    public String update() {
        return "updated";
    }
}

module t;

import coil.web.CrossOrigin;
import coil.web.RestController;
import coil.web.RouteMapping;
import coil.web.httpMethod.Get;

// On the class: for each of its handlers, with the method's own added.
@RestController
@RouteMapping("/admin")
@CrossOrigin(origins = "http://admin.example", maxAge = 120)
public class AdminController {
    @Get("/stats")
    public String stats() {
        return "stats";
    }

    @CrossOrigin(origins = "http://ops.example", allowedHeaders = "X-Ops")
    @Get("/ops")
    public String ops() {
        return "ops";
    }
}

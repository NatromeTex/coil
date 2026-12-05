module admin;

import coil.Logger;
import coil.boot.Application;
import coil.boot.PreDestroy;
import coil.web.RestController;
import coil.web.httpMethod.Get;

// An application class can be a controller too.
@Logger
@Application
@RestController
public class AdminApp {
    @Get("/admin/health")
    String health() {
        return "UP";
    }

    @PreDestroy
    void stop() {
        log.info("AdminApp.stop");
    }
}

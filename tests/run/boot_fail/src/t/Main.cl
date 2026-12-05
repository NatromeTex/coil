entry t.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.boot.PostConstruct;
import coil.boot.PreDestroy;
import coil.boot.Value;

// The first application starts; the second fails to convert its @Value,
// so run() logs "Application run failed" and main ends with the exception.
// The first one is still closed (its @PreDestroy fails, which is a warning).
@Logger
@Application
public class Main {

    void main() {
        CoilApplication.run(Main.class);
        log.info("first started");
        CoilApplication.run(Broken.class);
        log.info("not reached");
    }

    @PreDestroy
    void stop() {
        String s = null;
        log.info("stopping {}", s.length());
    }
}

@Logger
@Application
class Broken {
    @Value("${app.port}") Int port;

    @PostConstruct
    void start() {
        log.info("not reached either");
    }
}

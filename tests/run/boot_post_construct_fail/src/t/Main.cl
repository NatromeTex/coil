entry t.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.boot.PostConstruct;
import coil.boot.PreDestroy;

@Logger
@Application
public class Main {

    static void main() {
        CoilApplication.run(Main.class);
    }

    @PostConstruct
    void start() {
        Int zero = 0;
        log.info("{}", 1 / zero);
    }

    @PreDestroy
    void stop() {
        log.info("never started, so never stopped");
    }
}

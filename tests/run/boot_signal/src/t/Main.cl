entry t.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.boot.PreDestroy;

// keep-alive: the process stays up after main returns, until SIGTERM closes
// the applications (newest first) and exits with 143.
@Logger
@Application
public class Main {

    static void main() {
        CoilApplication.run(Main.class);
        CoilApplication.run(Other.class);
        log.info("main returned; waiting for a signal");
    }

    @PreDestroy
    void stop() {
        log.info("Main closed");
    }
}

@Logger
@Application
class Other {
    @PreDestroy
    void stop() {
        log.info("Other closed");
    }
}

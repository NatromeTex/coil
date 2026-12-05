entry t.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.boot.PostConstruct;
import coil.boot.Value;

@Logger
@Application
public class Main {
    @Value("${greeting:hello} ${missing.key}") String greeting;

    static void main() {
        CoilApplication.run(Main.class);
    }

    @PostConstruct
    void start() {
        log.info("not reached");
    }
}

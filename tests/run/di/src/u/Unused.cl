module u;

import coil.Logger;
import coil.boot.Component;

// Outside every application's packages: never created.
@Logger
@Component
public class Unused {
    public Unused() {
        log.info("Unused constructed");
    }
}

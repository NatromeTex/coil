module one;

import coil.Logger;
import coil.boot.Application;
import coil.boot.PostConstruct;

@Logger
@Application
public class OneApp {
    @PostConstruct
    void ready() {
        log.info("components come after the tables");
    }
}

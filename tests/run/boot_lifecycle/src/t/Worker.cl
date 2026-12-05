module t;

import coil.Logger;
import coil.boot.Application;
import coil.boot.PostConstruct;
import coil.boot.PreDestroy;

@Logger
@Application
public class Worker {

    @PostConstruct
    void up() {
        log.info("Worker started");
    }

    @PreDestroy
    void down() {
        log.info("Worker stopped");
    }
}

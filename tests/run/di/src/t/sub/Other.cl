module t.sub;

import coil.Logger;
import coil.boot.Application;
import coil.boot.Autowired;
import coil.boot.PostConstruct;
import coil.boot.PreDestroy;

// A second application scanning t.sub: its own Counter, and t.Main's
// context does not include it.
@Logger
@Application
public class Other {
    @Autowired Counter counter;

    @PostConstruct
    void start() {
        counter.increment();
        log.info("Other's counter: {}", counter.get());
    }

    @PreDestroy
    void stop() {
        log.info("Other.stop");
    }
}

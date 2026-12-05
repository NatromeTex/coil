module t.sub;

import coil.Logger;
import coil.boot.PreDestroy;
import coil.boot.Service;

@Logger
@Service("sharedCounter")
public class Counter {
    Int n = 0;

    public Counter() {
        log.info("Counter constructed");
    }

    public void increment() {
        n = n + 1;
    }

    public Int get() {
        return n;
    }

    @PreDestroy
    void stop() {
        log.info("Counter.stop: {}", n);
    }
}

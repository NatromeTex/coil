module t;

import coil.Logger;
import coil.boot.Autowired;
import coil.boot.Component;
import coil.util.Instant;

// Waits without the lock of Timers, and prints nothing that depends on timing.
@Component
@Logger
public class Driver {
    @Autowired
    private Timers timers;

    @Autowired
    private Counter counter;

    private Int value(Int which) {
        if (which == 0) return timers.firedCount();
        if (which == 1) return timers.rateCount();
        if (which == 2) return timers.delayCount();
        return timers.cronCount();
    }

    private void until(Int which, Int wanted) {
        Instant limit = Instant.now().plusSeconds(10);
        while (this.value(which) < wanted) {
            if (Instant.now().isAfter(limit)) {
                log.info("gave up waiting for {}", which);
                return;
            }
            Instant end = Instant.now().plusMillis(2);
            while (Instant.now().isBefore(end)) {
            }
        }
    }

    public void run() {
        timers.once();
        this.until(0, 1);
        timers.cancelBeforeItRuns();
        timers.startRepeating();
        this.until(1, 3);
        this.until(2, 3);
        this.until(3, 1);
        timers.stopRepeating();
        timers.thousands();
        this.until(0, 2000);
        log.info("fired {}", timers.firedCount());
        timers.race();
        this.until(0, 1);
        log.info("raced {}", timers.racedCount());
        counter.start(500);
        Instant limit = Instant.now().plusSeconds(10);
        while ((counter.totalCount() < 500 || counter.seenCount() < 500) && Instant.now().isBefore(limit)) {
        }
        log.info("counted {} {}", counter.totalCount(), counter.seenCount());
        timers.leaveOne();
    }
}

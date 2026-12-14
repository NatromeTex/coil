module s;

import coil.Logger;
import coil.boot.Autowired;
import coil.boot.Component;
import coil.boot.PreDestroy;
import coil.boot.Scheduled;
import coil.util.List;

@Logger
@Component
public class Jobs {
    static final Int HOUR = 60 * 60 * 1000;

    @Autowired
    Ticks ticks;

    @Scheduled(fixedRateString = "${jobs.rate}")
    void rate() {
        ticks.add("rate");
    }

    @Scheduled(fixedDelay = 15, initialDelay = 5)
    void delay() {
        ticks.add("delay");
    }

    @Scheduled(cron = "* * * * * *")
    void everySecond() {
        ticks.add("cron");
    }

    @Scheduled(cron = "${jobs.off}")
    void off() {
        log.error("a disabled method ran");
    }

    @Scheduled(fixedRate = HOUR, initialDelay = HOUR)
    void later() {
        log.error("ran too early");
    }

    @Scheduled(fixedRate = 2 * HOUR, initialDelay = 300)
    Int fails() {
        List<Int> none = new List<>();
        return none.get(0);
    }

    @PreDestroy
    void stop() {
        log.info("stopping");
    }
}

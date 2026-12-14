module s;

import coil.Logger;
import coil.boot.Autowired;
import coil.boot.Component;
import coil.boot.Scheduled;

@Logger
@Component
public class Ender {
    private Boolean told = false;

    @Autowired
    Ticks ticks;

    @Scheduled(fixedDelayString = "PT0.01S")
    void check() {
        if (told || ticks.of("rate") < 3 || ticks.of("delay") < 3 || ticks.of("cron") < 2) return;
        told = true;
        log.info("waiting for a signal");
    }
}

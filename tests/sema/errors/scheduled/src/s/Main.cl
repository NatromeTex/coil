entry s.Main;

import coil.boot.Application;
import coil.boot.Component;
import coil.boot.Scheduled;

@Application
public class Main {
    static Int count = 0;
    static Int interval = 5;

    static void main() {
        count++;
    }

    @Scheduled
    void none() {}

    @Scheduled(fixedRate = 5, cron = "0 0 * * * *")
    void both() {}

    @Scheduled(cron = "0 0 * * *")
    void fiveFields() {}

    @Scheduled(cron = "0 60 * * * *")
    void minute() {}

    @Scheduled(cron = "0 0 0 * * FOO")
    void weekday() {}

    @Scheduled(cron = "0 0 12 L * MON#2", initialDelay = 3)
    void cronDelay() {}

    @Scheduled(fixedRate = 0)
    void zero() {}

    @Scheduled(fixedRate = interval)
    void variable() {}

    @Scheduled(fixedRate = "5s")
    void text() {}

    @Scheduled(fixedDelay = 5, every = 3)
    void unknown() {}

    @Scheduled(fixedDelay = 5)
    void params(Int n) {}

    @Scheduled(fixedDelay = 5)
    static void shared() {}

    @Scheduled(fixedDelay = 5)
    Int field;

    synchronized Int value;

    synchronized Main() {}
}

class Plain {
    @Scheduled(fixedDelay = 5)
    void run() {}
}

interface Locked {
    synchronized void run();
}

synchronized class Odd {}

@Component
class Counter {
    static Int total = 0;

    void add() {
        total += 1;
    }
}

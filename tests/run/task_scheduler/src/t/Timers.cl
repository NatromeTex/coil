module t;

import coil.Logger;
import coil.boot.Autowired;
import coil.boot.Component;
import coil.boot.CronTrigger;
import coil.boot.TaskScheduler;
import coil.util.Duration;
import coil.util.Instant;
import coil.util.List;
import coil.util.Map;
import coil.util.concurrent.ScheduledFuture;

// Its lambdas change its fields from the scheduler's threads, so they take its lock.
@Component
@Logger
public class Timers {
    @Autowired
    private TaskScheduler scheduler;

    private Map<String, ScheduledFuture> pending = Map.of();
    private Int fired = 0;
    private Int rate = 0;
    private Int delay = 0;
    private Int cron = 0;
    private Int racedRan = 0;
    private Int prevented = 0;

    public synchronized Int firedCount() { return this.fired; }
    public synchronized Int rateCount() { return this.rate; }
    public synchronized Int delayCount() { return this.delay; }
    public synchronized Int cronCount() { return this.cron; }
    public synchronized Int racedCount() { return this.racedRan + this.prevented; }

    public void once() {
        scheduler.schedule(() -> {
            this.fired++;
            log.info("once");
        }, Instant.now().plusMillis(20));
    }

    public void cancelBeforeItRuns() {
        ScheduledFuture never = scheduler.schedule(() -> log.info("never"), Instant.now().plusSeconds(3600));
        this.pending.put("call", never);
        log.info("cancel {} again {} done {} cancelled {}", this.pending.get("call").cancel(false),
            never.cancel(false), never.isDone(), never.isCancelled());
    }

    public void startRepeating() {
        this.pending.put("rate", scheduler.scheduleAtFixedRate(() -> this.rate++, Duration.ofMillis(5)));
        this.pending.put("delay", scheduler.scheduleWithFixedDelay(() -> {
            this.delay++;
            if (this.delay == 1) {
                throw new IllegalStateException("the first run fails");
            }
        }, Duration.ofMillis(5)));
        this.pending.put("cron", scheduler.schedule(() -> this.cron++, new CronTrigger("* * * * * *")));
    }

    public void stopRepeating() {
        for (String name : List.of("rate", "delay", "cron")) {
            ScheduledFuture f = this.pending.get(name);
            log.info("{} done {} stopped {} done {}", name, f.isDone(), f.cancel(name == "delay"), f.isDone());
        }
    }

    // Thousands of timers, most cancelled.
    public void thousands() {
        this.fired = 0;
        List<ScheduledFuture> many = List.of();
        for (Int i = 0; i < 5000; i++) {
            many.add(scheduler.schedule(() -> this.fired++, Instant.now().plusSeconds(1000 + i)));
        }
        for (Int i = 0; i < 2000; i++) {
            scheduler.schedule(() -> this.fired++, Instant.now());
        }
        for (ScheduledFuture f : many) {
            f.cancel(false);
        }
    }

    // Cancelling while it runs or just before: it ran, or cancel() says that it did not.
    public void race() {
        for (Int i = 0; i < 200; i++) {
            ScheduledFuture f = scheduler.schedule(() -> this.racedRan++, Instant.now());
            if (f.cancel(false)) {
                this.prevented++;
            }
        }
        this.fired = 0;
        scheduler.schedule(() -> this.fired++, Instant.now().plusMillis(50));
    }

    public void leaveOne() {
        scheduler.schedule(() -> log.info("not after close"), Instant.now().plusSeconds(3600));
    }

    public void afterClose() {
        try {
            scheduler.schedule(() -> this.fired++, Instant.now());
        } catch (TaskRejectedException e) {
            log.info("{}", e.getMessage());
        }
    }
}

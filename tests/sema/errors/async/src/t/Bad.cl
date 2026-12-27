module t;

import coil.boot.Async;
import coil.boot.Autowired;
import coil.boot.Component;
import coil.boot.CronTrigger;
import coil.boot.PostConstruct;
import coil.boot.TaskScheduler;
import coil.util.Instant;
import coil.util.concurrent.CompletableFuture;

@Component
@Async
class OnClass {}

@Component
class Bad {
    @Autowired
    private TaskScheduler scheduler;
    private Int count = 0;

    Bad() {
        scheduler.schedule(() -> this.count++, Instant.now());
    }

    @Async
    public Int number() { return 1; }

    @Async
    public static void shared() {}

    @Async("pool")
    public void named() {}

    @Async
    @PostConstruct
    public void setUp() {}

    public void waits(CompletableFuture<Int> f) {
        f.get();
    }

    public void cron() {
        scheduler.schedule(() -> {}, new CronTrigger("every day"));
    }
}

class Plain {
    private Int count = 0;

    @Async
    public void later() {}

    public void start(TaskScheduler scheduler) {
        scheduler.schedule(() -> this.count++, Instant.now());
        scheduler.schedule(this::later, Instant.now());
        CompletableFuture.completedFuture(1).thenAccept(n -> this.count++);
    }
}

module t;

import coil.Logger;
import coil.boot.Autowired;
import coil.boot.Component;
import coil.util.Duration;
import coil.util.List;
import coil.util.concurrent.CompletableFuture;

@Component
@Logger
public class Runner {
    @Autowired
    private Mailer mailer;

    public void run() throws Exception {
        List<String> lines = List.of("hi");
        CompletableFuture<String> f = mailer.send("ann", lines);
        lines.add("later"); // the task has its own copy
        log.info("{}", f.get(Duration.ofSeconds(10)));
        log.info("done {} failed {} lines {}", f.isDone(), f.isCompletedExceptionally(), lines);

        CompletableFuture<String> bad = mailer.fail("boom");
        try {
            bad.get();
        } catch (ExecutionException e) {
            log.info("get: {} / cause {}", e.getMessage(), e.getCause().getMessage());
            if (e.getCause() instanceof IllegalStateException) {
                log.info("cause is an IllegalStateException");
            }
        }
        try {
            bad.join();
        } catch (CompletionException e) {
            log.info("join: {}", e.getMessage());
        }
        log.info("failed {}", bad.isCompletedExceptionally());
        log.info("null future: {}", mailer.fail("").join());

        log.info("{}", mailer.sendAndWait());
        log.info("chain {}", mailer.chain(5).join());
        log.info("count {}", mailer.count().get());

        CompletableFuture.completedFuture("ready").thenAccept(s -> log.info("then: {}", s));

        // An object that the container didn't make runs them at once, as in Spring.
        Mailer own = new Mailer();
        own.later();
        log.info("own {}", own.count().isDone());

        mailer.broken("no such address");
        mailer.later();
    }

    public void afterClose() {
        try {
            mailer.later();
        } catch (TaskRejectedException e) {
            log.info("{}", e.getMessage());
        }
    }
}

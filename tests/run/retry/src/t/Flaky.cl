module t;

import coil.Logger;
import coil.boot.Async;
import coil.boot.Component;
import coil.boot.Recover;
import coil.boot.Retryable;
import coil.util.concurrent.CompletableFuture;
import coil.web.RestClient;

@Logger
@Component
public class Flaky {
    private Int tries = 0;

    @Retryable(delay = 10, multiplier = 2)
    public String succeedsOnThird(String name) {
        tries++;
        log.info("succeedsOnThird try {}", tries);
        if (tries < 3) {
            throw new IllegalStateException("not yet");
        }
        return "ok " + name;
    }

    @Retryable(retryFor = {IllegalStateException.class, UnsupportedOperationException.class}, maxAttempts = 2, delay = 0)
    public String givesUp(String name, Int n) {
        log.info("givesUp try");
        throw new IllegalStateException("never");
    }

    @Recover
    public String anything(RuntimeException e, String name, Int n) {
        return "the wrong one";
    }

    @Recover
    public String fallback(IllegalStateException e, String name, Int n) {
        return "recovered " + name + " " + n + " from " + e.getMessage();
    }

    @Retryable(maxAttempts = 2, delay = 0)
    public void noRecovery() {
        log.info("noRecovery try");
        throw new IllegalStateException("still failing");
    }

    @Retryable(retryFor = IllegalStateException.class, delay = 0)
    public void notListed() {
        log.info("notListed try");
        throw new IllegalArgumentException("not listed");
    }

    @Retryable(noRetryFor = IllegalArgumentException.class, delay = 0)
    public void excluded() {
        log.info("excluded try");
        throw new IllegalArgumentException("excluded");
    }

    @Retryable
    public void nothing() {
        log.info("nothing to retry");
    }

    private Int again = 0;

    @Retryable(delay = 0)
    public Int changesArgument(Counter c) {
        c.value = c.value + 1;
        again++;
        if (again < 3) {
            throw new IllegalStateException("again");
        }
        return c.value;
    }

    private Int held = 0;

    @Retryable(delay = 0)
    public synchronized Int locked() {
        held++;
        if (held < 2) {
            throw new IllegalStateException("again");
        }
        return held;
    }

    @Retryable(retryFor = ResourceAccessException.class, maxAttempts = 3, delay = 10)
    public String call(String base) {
        log.info("calling");
        return RestClient.create(base).get().uri("/x").retrieve().body(String.class);
    }

    @Recover
    public String unavailable(ResourceAccessException e, String base) {
        return "unavailable: " + base;
    }

    private Int queued = 0;

    @Async
    @Retryable(delay = 0)
    public CompletableFuture<String> later() {
        queued++;
        if (queued < 2) {
            throw new IllegalStateException("again");
        }
        return CompletableFuture.completedFuture("later, on try " + queued);
    }
}

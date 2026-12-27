module t;

import coil.Logger;
import coil.boot.Async;
import coil.boot.Component;
import coil.boot.PreDestroy;
import coil.util.List;
import coil.util.concurrent.CompletableFuture;

@Component
@Logger
public class Mailer {
    private Int sent = 0;
    private Int slow = 0;

    @Async
    public CompletableFuture<String> send(String to, List<String> lines) {
        this.sent++;
        lines.add("signed");
        return CompletableFuture.completedFuture(to + ": " + String.join(",", lines));
    }

    @Async
    public CompletableFuture<Int> count() {
        return CompletableFuture.completedFuture(this.sent);
    }

    @Async
    public CompletableFuture<String> fail(String why) {
        if (!why.isEmpty()) {
            throw new IllegalStateException(why);
        }
        return null;
    }

    @Async
    public void broken(String why) {
        throw new IllegalArgumentException(why);
    }

    // The task needs the lock that the caller holds while it waits.
    public synchronized String sendAndWait() throws Exception {
        List<String> lines = List.of();
        CompletableFuture<String> first = this.send("a", lines);
        CompletableFuture<String> second = this.send("b", lines);
        CompletableFuture<String> third = this.send("c", lines);
        CompletableFuture<String> fourth = this.send("d", lines);
        return fourth.get() + " " + third.join() + " " + second.get() + " " + first.join();
    }

    // Each task waits for another, with fewer threads than tasks.
    @Async
    public CompletableFuture<Int> chain(Int depth) {
        this.slow++;
        if (depth == 0) {
            return CompletableFuture.completedFuture(0);
        }
        return CompletableFuture.completedFuture(this.chain(depth - 1).join() + 1);
    }

    @Async
    public void later() {
        this.sent++;
    }

    @PreDestroy
    public void report() {
        log.info("sent {} before closing", this.sent);
    }
}

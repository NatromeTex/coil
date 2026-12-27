module t;

import coil.boot.Autowired;
import coil.boot.Component;
import coil.boot.TaskScheduler;
import coil.util.Instant;
import coil.util.List;

// Its fields change only in code that runs later: that code still locks it.
@Component
public class Counter {
    @Autowired
    private TaskScheduler scheduler;

    private Int total = 0;
    private List<Int> seen = List.of();

    public void start(Int tasks) {
        for (Int i = 0; i < tasks; i++) {
            Int n = i;
            scheduler.schedule(() -> seen.add(n), Instant.now());
            scheduler.schedule(new Runnable() {
                public void run() {
                    total++;
                }
            }, Instant.now());
        }
    }

    public Int totalCount() {
        return this.total;
    }

    public Int seenCount() {
        return this.seen.size();
    }
}

module t;

import coil.boot.PostConstruct;
import coil.boot.Service;
import coil.boot.Value;
import coil.lang.IOException;
import coil.lang.InterruptedException;
import coil.lang.Process;
import coil.lang.ProcessBuilder;
import coil.util.concurrent.Permit;
import coil.util.concurrent.Semaphore;

// Holds a Semaphore and a Process: waiting on them must not make other
// requests wait for this component.
@Service
public class Gate {
    private final Semaphore slots = new Semaphore(0);
    private final Semaphore streams = new Semaphore(1);
    private Process helper;
    @Value("${env.COIL_TEST_PYTHON}")
    private String python;

    @PostConstruct
    void start() throws IOException {
        helper = new ProcessBuilder(python, "-c", "import time; time.sleep(60)").start();
    }

    public String enter() throws InterruptedException {
        try (Permit p = slots.acquirePermit()) {
            return "entered";
        }
    }
    public Int queued() { return slots.getQueueLength(); }
    public void open() { slots.release(); }

    public Int join() throws InterruptedException { return helper.waitFor(); }
    public Boolean alive() { return helper.isAlive(); }
    public void end() { helper.destroy(); }

    public Permit streamPermit() { return streams.tryAcquirePermit(); }
    public Int freeStreams() { return streams.availablePermits(); }
}

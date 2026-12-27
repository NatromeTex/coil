entry t.Main;

import coil.Logger;
import coil.lang.IllegalArgumentException;
import coil.lang.InterruptedException;
import coil.util.Duration;
import coil.util.concurrent.Permit;
import coil.util.concurrent.Semaphore;

@Logger
public class Main {
    static void counting() throws InterruptedException {
        Semaphore s = new Semaphore(3);
        Semaphore same = s;
        s.acquire();
        same.acquire(2);
        log.info("{} {} {}", s.availablePermits(), s.equals(same), s.isFair());
        log.info("{} {}", s.tryAcquire(), s.tryAcquire(Duration.ofMillis(20)));
        log.info("{} {}", s.getQueueLength(), s.hasQueuedThreads());
        s.release(2);
        log.info("{} {} {}", s.tryAcquire(3), s.tryAcquire(2), s.availablePermits());
        s.release();
        log.info("{} {}", s.tryAcquire(Duration.ZERO), s.availablePermits());
        Semaphore fair = new Semaphore(1, true);
        log.info("{} {} {}", fair.isFair(), fair.tryAcquire(Duration.ofSeconds(1)), fair.tryAcquire(Duration.ofMillis(10)));
        // As in Java, a count may start below zero.
        Semaphore owing = new Semaphore(-1);
        log.info("{}", owing.tryAcquire());
        owing.release(2);
        log.info("{} {}", owing.tryAcquire(), owing.availablePermits());
        try {
            s.release(-1);
        } catch (IllegalArgumentException e) {
            log.info("{}", e.getMessage());
        }
    }

    static void permits() throws InterruptedException {
        Semaphore s = new Semaphore(1);
        try (Permit p = s.acquirePermit()) {
            log.info("{}", s.availablePermits());
            try (Permit none = s.tryAcquirePermit()) {
                log.info("{}", none == null);
            }
            try (Permit none = s.tryAcquirePermit(Duration.ofMillis(10))) {
                log.info("{}", none == null);
            }
            p.close();
            log.info("{}", s.availablePermits());
        }
        log.info("{}", s.availablePermits());
        try (Permit p = s.tryAcquirePermit()) {
            Permit copy = p;
            log.info("{} {}", p != null, s.availablePermits());
            copy.close();
        }
        log.info("{}", s.availablePermits());
        try (Permit p = s.acquirePermit()) {
            throw new IllegalArgumentException("thrown while held");
        } catch (IllegalArgumentException e) {
            log.info("{} {}", e.getMessage(), s.availablePermits());
        }
    }

    static void main() throws InterruptedException {
        counting();
        permits();
    }
}

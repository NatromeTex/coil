entry t.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.ApplicationContext;
import coil.boot.Autowired;
import coil.boot.CoilApplication;
import coil.boot.PostConstruct;
import coil.boot.PreDestroy;
import t.sub.Counter;
import t.sub.Other;

// Field injection: creation order, shared beans, copies, scanning, names and
// the destroy order.
@Logger
@Application
public class Main {
    @Autowired Greeter greeter;
    @Autowired Counter counter;

    public Main() {
        log.info("Main constructed");
    }

    static void main() {
        ApplicationContext ctx = CoilApplication.run(Main.class);
        log.info("beans: {} {}", ctx.getBeanDefinitionCount(), ctx.getBeanDefinitionNames());
        log.info("containsBean sharedCounter={} greeter={} unused={} counter={}", ctx.containsBean("sharedCounter"),
                 ctx.containsBean("greeter"), ctx.containsBean("unused"), ctx.containsBean("counter"));
        ApplicationContext other = CoilApplication.run(Other.class);
        log.info("other beans: {}", other.getBeanDefinitionNames());

        // Not created by the container: its @Autowired fields stay null.
        Greeter loose = new Greeter();
        log.info("loose greeter has no repository: {}", loose.hasRepository());
    }

    @PostConstruct
    void start() {
        log.info("Main.start: {}", greeter.greet("main"));
        counter.increment();
        counter.increment();
        log.info("count seen by greeter: {}", greeter.count());
        Counter copy = counter;
        copy.increment();
        log.info("after incrementing a copy: shared={} copy={}", counter.get(), copy.get());
        Main twin = this;
        twin.counter.increment();
        log.info("a copy of Main shares its dependencies: {}", greeter.count());
    }

    @PreDestroy
    void stop() {
        log.info("Main.stop");
    }
}

entry t.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.Autowired;
import coil.boot.CoilApplication;
import coil.boot.Component;
import coil.boot.PostConstruct;
import coil.boot.PreDestroy;

// A dependency's @PostConstruct fails: the beans created so far are
// destroyed, and the failure names the injection path.
@Logger
@Application
public class Main {
    @Autowired A a;

    static void main() {
        CoilApplication.run(Main.class);
        log.info("not reached");
    }
}

@Logger
@Component
class A {
    @Autowired B b;
    @Autowired C c;

    @PreDestroy
    void stop() {
        log.info("A.stop");
    }
}

@Logger
@Component
class B {
    @PostConstruct
    void init() {
        log.info("B.init");
    }

    @PreDestroy
    void stop() {
        log.info("B.stop");
    }
}

@Logger
@Component
class C {
    @PostConstruct
    void init() {
        String s = null;
        log.info("C.init {}", s.length());
    }
}

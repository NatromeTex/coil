module t;

import coil.Logger;
import coil.boot.Autowired;
import coil.boot.Component;
import coil.boot.PostConstruct;
import coil.boot.PreDestroy;
import t.repo.UserRepository;
import t.sub.Counter;

@Logger
@Component
public class Greeter {
    @Autowired UserRepository repo;
    @Autowired Counter counter;

    public Greeter() {
        log.info("Greeter constructed");
    }

    @PostConstruct
    void init() {
        log.info("Greeter.init: repository {}", repo.getName());
    }

    public String greet(String who) {
        return "hello " + who + " from " + repo.getName();
    }

    public Int count() {
        return counter.get();
    }

    public Boolean hasRepository() {
        return repo != null;
    }

    @PreDestroy
    void stop() {
        log.info("Greeter.stop");
    }
}

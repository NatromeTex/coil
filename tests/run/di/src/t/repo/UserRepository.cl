module t.repo;

import coil.Logger;
import coil.boot.PostConstruct;
import coil.boot.PreDestroy;
import coil.boot.Repository;
import coil.boot.Value;

@Logger
@Repository
public class UserRepository {
    @Value("${repo.name}") String name;

    public UserRepository() {
        log.info("UserRepository constructed");
    }

    @PostConstruct
    void init() {
        log.info("UserRepository.init: {}", name);
    }

    public String getName() {
        return name;
    }

    @PreDestroy
    void stop() {
        log.info("UserRepository.stop");
    }
}

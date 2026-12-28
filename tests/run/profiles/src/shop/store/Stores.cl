module shop.store;

import coil.Logger;
import coil.boot.Bean;
import coil.boot.Component;
import coil.boot.Configuration;
import coil.boot.PostConstruct;
import coil.boot.Primary;
import coil.boot.Profile;

@Component
@Profile("!prod")
class MemoryStore implements Store {
    public String describe() { return "memory"; }
}

@Logger
@Component
@Profile({"prod", "staging & eu"})
class DiskStore implements Store {
    @PostConstruct
    void open() { log.info("{}", "disk opened"); }

    public String describe() { return "disk"; }
}

class NamedStore implements Store {
    private final String name;

    NamedStore(String name) { this.name = name; }

    public String describe() { return name; }
}

@Configuration
@Profile("extra")
class ExtraStores {
    @Bean
    public Store second() { return new NamedStore("second"); }

    @Bean
    @Primary
    @Profile("first")
    public Store third() { return new NamedStore("third"); }
}

@Configuration
class Clocks {
    @Bean("greeting")
    @Profile("prod")
    public Greeting loud() { return new Greeting("HELLO"); }

    @Bean("greeting")
    @Profile("!prod")
    public Greeting quiet() { return new Greeting("hello"); }
}

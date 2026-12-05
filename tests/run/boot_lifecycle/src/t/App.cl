module t;

import coil.Logger;
import coil.boot.Application;
import coil.boot.Value;
import coil.boot.PostConstruct;
import coil.boot.PreDestroy;
import coil.util.List;
import coil.util.Set;

@Logger
@Application
public class App {
    static final String PREFIX = "${server.";

    @Value("${server.port}") Int port;
    @Value(PREFIX + "host}") String host;
    @Value(value = "${server.url}") String url;
    @Value("${app.ratio}") Double ratio;
    @Value("${app.ratio}") Float ratioF;
    @Value("${app.enabled}") Boolean enabled;
    @Value("${app.tags}") List<String> tags;
    @Value("${app.ports}") Set<Int> ports;
    @Value("${app.initial}") Char initial;
    @Value("${app.empty}") Int empty;
    @Value("${app.empty}") String emptyText;
    @Value("${app.missing:42}") Int fallback;
    @Value("mode is ${app.mode}!") String mixed;
    @Value("${env.COIL_TEST_UNSET_VAR:unset}") String envDefault;
    Int created = 0;

    public App() {
        created = created + 1;
        log.info("constructor: port={} created={}", port, created);
    }

    @PostConstruct
    void start() {
        log.info("start: port={} host={} url={}", port, host, url);
        log.info("start: ratio={} ratioF={} enabled={}", ratio, ratioF, enabled);
        log.info("start: tags={} size={} ports={}", tags, tags.size(), ports);
        log.info("start: initial={} empty={} emptyText='{}' fallback={}", initial, empty, emptyText, fallback);
        log.info("start: mixed={} envDefault={}", mixed, envDefault);
    }

    @PostConstruct
    private void second() {
        log.info("second @PostConstruct");
    }

    @PreDestroy
    void stop() {
        log.info("App stopping");
    }
}

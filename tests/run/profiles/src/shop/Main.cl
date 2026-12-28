entry shop.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.ApplicationContext;
import coil.boot.Autowired;
import coil.boot.CoilApplication;
import coil.boot.Environment;
import coil.boot.Value;
import coil.util.List;
import shop.store.Greeting;
import shop.store.Store;

@Logger
@Application
public class Main {
    @Autowired
    private Store store;
    @Autowired
    private Service service;
    @Autowired
    private MailProperties mail;
    @Autowired
    private Limits limits;
    @Value("${shop.title} ${shop.region} ${shop.from} ${coil.application.name}")
    private String title;

    void show() {
        log.info("{}", title + ": " + store.describe() + " " + service.greet());
        log.info("{}", mail.show());
        log.info("{}", limits);
    }

    static void start(String... args) {
        log.info("{}", "-- " + args);
        try {
            ApplicationContext context = CoilApplication.run(Main.class, args);
            Environment env = context.getEnvironment();
            log.info("{}", env.getActiveProfiles() + " " + env.getDefaultProfiles() + " " + env.matchesProfiles("prod & !eu", "none")
                + " " + context.containsBean("diskStore"));
            context.getBean(Main.class).show();
            context.close();
        } catch (Exception e) {
            log.info("{}", e.getMessage());
        }
    }

    public static void main() {
        String deploy = "tests/run/profiles/deploy/";
        start();
        start("--coil.profiles.active=production", "--coil.config.additional-location=" + deploy);
        start("--coil.profiles.active=prod,eu");
        start("--coil.profiles.active=eu", "--coil.profiles.include=staging");
        start("--coil.profiles.active=extra", "--mail.max-size=11", "--limits.names=p,q");
        start("--coil.profiles.active=extra,first", "--mail.level=HIGH", "--mail.servers[0].host=arg", "--mail.zones.us.host=us");
        start("--coil.profiles.active=metrics,prod,extra");
        start("--coil.profiles.default=prod");
        start("--coil.config.location=" + deploy + "nested.toml", "--coil.main.banner-mode=off");
        start("--coil.config.location=classpath:/," + deploy + "nested.toml");
        start("--coil.config.location=" + deploy + "missing.toml");
        start("--coil.config.location=classpath:/,optional:" + deploy + "missing.toml", "--limits.per-user=6");
        start("--coil.config.additional-location=" + deploy + "bad.toml");
        start("--coil.config.additional-location=" + deploy + "nested.toml", "--coil.profiles.active=eu");
        start("--coil.profiles.active=../x");
        start("--mail.max-size=many");
        start("--mail.retry-delay=${nothing}");
    }
}

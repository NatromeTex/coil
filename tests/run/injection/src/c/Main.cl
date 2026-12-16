entry c.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.ApplicationContext;
import coil.boot.CoilApplication;
import coil.boot.PostConstruct;

// Constructor injection, interfaces, @Primary, @Qualifier, @Bean methods and getBean.
@Logger
@Application
public class Main {
    private final Orders orders;
    private final Store store;

    public Main(Orders orders, Store store) {
        this.orders = orders;
        this.store = store;
        log.info("Main constructed");
    }

    @PostConstruct
    void start() {
        log.info("placed: {} {}", orders.place("tea"), orders.place("cake"));
        log.info("store sees: {}", store.count());
        Store copy = store;
        copy.save("copy only");
        log.info("after a copy: store={} copy={}", store.count(), copy.count());
    }

    static void main() {
        ApplicationContext ctx = CoilApplication.run(Main.class);
        log.info("beans: {}", ctx.getBeanDefinitionNames());
        log.info("by class: {}", ctx.getBean(Store.class).count());
        ctx.getBean(Store.class).save("through getBean");
        log.info("orders see it: {}", ctx.getBean("orders", Orders.class).count());
        log.info("by interface: {}", ctx.getBean(Notifier.class).send("hi"));
        log.info("by name: {}", ctx.getBean("smsNotifier", Notifier.class).send("hi"));
        Accounts accounts = ctx.getBean(Accounts.class);
        log.info("encoder: {}", accounts.check("pw", accounts.hash("pw")));
        log.info("label: {}", ctx.getBean("label", Label.class).getText());
        try {
            ctx.getBean("store", Notifier.class);
        } catch (RuntimeException e) {
            log.info("{}", e.getMessage());
        }
        try {
            ctx.getBean(Label.class);
        } catch (RuntimeException e) {
            log.info("{}", e.getMessage());
        }

        // Outside the container a constructor parameter is a copy of what is passed.
        Store mine = new Store();
        Orders loose = new Orders(mine, new MailNotifier(), new MailNotifier(), 5);
        loose.place("loose");
        log.info("loose: {} {}", loose.count(), mine.count());
        ctx.close();
    }
}

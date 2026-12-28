module shop;

import coil.boot.Component;
import coil.boot.Qualifier;
import shop.store.Greeting;
import shop.store.Store;

@Component
public class Service {
    private final Greeting greeting;
    private final Store store;
    private final MailProperties mail;

    public Service(@Qualifier("greeting") Greeting greeting, Store memoryStore, MailProperties mail) {
        this.greeting = greeting;
        this.store = memoryStore;
        this.mail = mail;
    }

    public String greet() { return greeting.getText() + " from " + store.describe() + " to " + mail.getTo(); }
}

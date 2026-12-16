module c;

import coil.Logger;
import coil.boot.Autowired;
import coil.boot.Qualifier;
import coil.boot.Service;
import coil.boot.Value;

@Logger
@Service
public class Orders {
    private final Store store;
    private final Notifier usual;
    private final Notifier urgent;
    private final Int limit;

    public Orders() {
        this(new Store(), new MailNotifier(), new SmsNotifier(), 1);
    }

    @Autowired
    public Orders(Store store, Notifier usual, @Qualifier("smsNotifier") Notifier urgent,
                  @Value("${shop.limit}") Int limit) {
        this.store = store;
        this.usual = usual;
        this.urgent = urgent;
        this.limit = limit;
    }

    public String place(String item) {
        store.save(item);
        return store.count() >= limit ? urgent.send(item) : usual.send(item);
    }

    public Int count() {
        return store.count();
    }
}

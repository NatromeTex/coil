module shop;

import coil.Logger;
import coil.boot.Autowired;
import coil.boot.Component;
import coil.boot.PostConstruct;
import coil.boot.Value;
import coil.util.List;

@Logger
@Component
public class Check {
    @Autowired
    private AccountRepository accounts;
    @Autowired
    private UserRepository users;
    @Autowired
    private ChatRepository chats;
    @Autowired
    private ChatService service;
    @Autowired
    private LabelRepository labels;
    @Autowired
    private PhotoRepository photos;
    @Autowired
    private ShapeRepository shapes;
    @Value("${step}")
    private String step;

    User user(String nick, String city, String street) {
        User u = new User();
        u.setDisplayName(nick);
        Home h = new Home();
        h.setCity(city);
        h.setStreet(street);
        u.setHome(h);
        return users.save(u);
    }

    void account(Int id, String tenant, String email) {
        Account a = new Account();
        a.setId(id);
        a.setTenant(tenant);
        a.setEmail(email);
        accounts.save(a);
    }

    void photo(Int room, Int number) {
        Photo p = new Photo();
        p.setRoom(room);
        p.setNumber(number);
        p.setUrl("a.png");
        photos.save(p);
    }

    void circle(Int radius) {
        Circle c = new Circle();
        c.setRadius(radius);
        shapes.save(c);
    }

    @PostConstruct
    void run() {
        if (!step.equals("save")) {
            log.info("{}: {} chats", step, chats.count());
            return;
        }
        try {
            account(3, "a", "x@y");
        } catch (DataIntegrityViolationException e) {
            log.info("account: refused");
        }
        account(3, "b", "x@y");

        User ann = user("ann", "Oslo", "Main 1");
        User ben = user("ben", "Oslo", "Side 2");
        User cat = user("cat", null, null);
        try {
            user("dan", "Oslo", "Main 1");
        } catch (DataIntegrityViolationException e) {
            log.info("embedded columns: refused");
        }
        try {
            user("ann", "Bergen", "Main 1");
        } catch (DataIntegrityViolationException e) {
            log.info("renamed column: refused");
        }

        service.add(ann, ben);
        try {
            service.open(ann, ben, cat);
        } catch (DataIntegrityViolationException e) {
            log.info("join columns: refused, {} chats after the rollback", chats.count());
        }
        service.add(ann, cat);
        service.add(ben, ann);
        log.info("{} chats", chats.count());

        Label red = labels.save(new Label());
        Chat first = chats.findAll().get(0);
        first.setLabels(List.of(red, red));
        try {
            chats.save(first);
        } catch (DataIntegrityViolationException e) {
            log.info("join table: refused");
        }

        photo(1, 1);
        try {
            photo(1, 1);
        } catch (DataIntegrityViolationException e) {
            log.info("joined, the parent's columns: refused, {} photos", photos.count());
        }
        circle(2);
        try {
            circle(2);
        } catch (DataIntegrityViolationException e) {
            log.info("single table, a subclass's column: refused");
        }
    }
}

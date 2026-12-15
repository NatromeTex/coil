entry shop.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.Autowired;
import coil.boot.CoilApplication;
import coil.boot.PostConstruct;
import coil.data.Sort;
import coil.util.Date;
import coil.util.List;
import coil.util.Set;
import coil.util.UUID;
import shop.data.Country;
import shop.data.CountryRepository;
import shop.data.Customer;
import shop.data.CustomerRepository;
import shop.data.Line;
import shop.data.LineRepository;
import shop.data.Order;
import shop.data.OrderRepository;
import shop.data.Receipt;
import shop.data.ReceiptRepository;
import shop.data.Tag;
import shop.data.TagRepository;

@Logger
@Application
public class Main {
    @Autowired
    private CustomerRepository customers;
    @Autowired
    private CountryRepository countries;
    @Autowired
    private OrderRepository orders;
    @Autowired
    private LineRepository lines;
    @Autowired
    private TagRepository tags;
    @Autowired
    private ReceiptRepository receipts;

    static void main() { CoilApplication.run(Main.class).close(); }

    @PostConstruct
    void run() {
        saving();
        loading();
        queries();
        updating();
        failures();
        deleting();
        orders.drop(); // run.sh also runs this on PostgreSQL and MySQL
        lines.drop();
        orders.drop2();
        tags.drop();
        receipts.drop();
        customers.drop();
        countries.drop();
    }

    void counts() {
        log.info("{} customers, {} orders, {} lines, {} tags, {} receipts", customers.count(), orders.count(),
                 lines.count(), tags.count(), receipts.count());
    }

    void saving() {
        log.info("-- saving");
        Country de = countries.save(new Country("DE", "Germany"));
        Country fr = countries.save(new Country("FR", "France"));
        Tag gift = tags.save(new Tag("gift"));
        Tag rush = tags.save(new Tag("rush"));

        Customer ann = new Customer("Ann", de);
        Order books = new Order("books");
        books.lines.add(new Line("novel", 2));
        books.lines.add(new Line("atlas", 1));
        books.tags.add(gift);
        books.tags.add(rush);
        books.receipt = new Receipt(UUID.fromString("00000000-0000-0000-0000-000000000001"), Date.of(2026, 12, 1));
        receipts.save(books.receipt);
        ann.orders.add(books);
        ann.orders.add(new Order("tea"));
        ann = customers.save(ann);
        log.info("{}", ann);
        log.info("{}", ann.orders.get(0).customer.id == ann.id);
        log.info("{}", ann.orders.get(0).customer.orders == null);

        Customer bob = customers.save(new Customer("Bob", fr));
        Order wine = new Order("wine");
        wine.customer = bob;
        wine.tags.add(gift);
        log.info("{}", orders.save(wine));
        customers.save(new Customer("Cid", null));
        counts();
    }

    void loading() {
        log.info("-- loading");
        for (Customer c : customers.findAll(Sort.by("name"))) log.info("{}", c);
        Order wine = orders.findByCustomerId(2).get(0);
        log.info("{} {} {}", wine.customer.name, wine.customer.country, wine.customer.orders == null);
        Tag gift = tags.findByLabel("gift");
        log.info("{}", gift.orders);
        log.info("{} {}", gift.orders.get(0).customer.name, gift.orders.get(0).tags == null);
        log.info("{}", customers.like("A%"));
    }

    void queries() {
        log.info("-- queries");
        Customer ann = customers.findByCountry_NameOrderByName("Germany").get(0);
        log.info("{}", ann.name);
        log.info("{}", orders.findByCustomerOrderById(ann));
        log.info("{}", orders.findByCustomerInAndTitleNot(List.of(ann), "tea"));
        log.info("{}", orders.countByCustomerCountryNameStartingWith("Fra"));
        log.info("{}", orders.existsByReceiptIsNull());
        log.info("{}", lines.findByOrderCustomerCountryNameOrderByOrderTitleDescIdAsc("Germany"));
        for (Order o : orders.findAll(Sort.by("customer.name").descending().and(Sort.by("title")))) {
            log.info("{} {}", o.customer.name, o.title);
        }
    }

    void updating() {
        log.info("-- updating");
        Customer ann = customers.findById(1).get();
        ann.orders.remove(1); // an orphan
        ann.orders.add(new Order("cake"));
        Order books = ann.orders.get(0);
        books.title = "more books";
        books.tags = Set.of(tags.findByLabel("rush"));
        ann.orders.set(0, books);
        customers.save(ann);
        log.info("{}", customers.findById(1).get());
        counts();

        Order loaded = orders.findByCustomerOrderById(ann).get(0);
        customers.save(loaded.customer); // its orders weren't loaded, so they stay
        counts();

        Order kept = customers.findById(1).get().orders.get(0); // its customer and receipt are references
        log.info("{} {}", kept.customer.name, kept.receipt.paid);
        orders.save(kept); // only their ids are stored, even with cascade
        Order again = orders.findById(kept.id).get();
        log.info("{} {}", again.customer.name, again.receipt.paid != null);

        Tag rush = tags.findByLabel("rush");
        rush.orders = new List<>(); // not the side that is stored
        tags.save(rush);
        log.info("{}", tags.findByLabel("rush").orders);
    }

    void failures() {
        log.info("-- failures");
        try {
            customers.save(new Customer("Dan", new Country()));
        } catch (InvalidDataAccessApiUsageException e) {
            log.info("{}", e.getMessage());
        }
        try {
            countries.save(orders.findByCustomerId(2).get(0).customer.country);
        } catch (InvalidDataAccessApiUsageException e) {
            log.info("{}", e.getMessage());
        }
        try {
            orders.findByCustomerOrderById(new Customer());
        } catch (InvalidDataAccessApiUsageException e) {
            log.info("{}", e.getMessage());
        }
        try {
            orders.findAll(Sort.by("customer.nope"));
        } catch (PropertyReferenceException e) {
            log.info("{}", e.getMessage());
        }
        try {
            countries.deleteById("DE");
        } catch (DataIntegrityViolationException e) {
            log.info("still used");
        }
        try {
            orders.save(new Order("nobody's"));
        } catch (DataIntegrityViolationException e) {
            log.info("needs a customer");
        }
        Order unsaved = new Order("x");
        unsaved.tags.add(new Tag("new"));
        Customer eve = new Customer("Eve", null);
        eve.orders.add(unsaved);
        try {
            customers.save(eve); // rolls back all of it
        } catch (InvalidDataAccessApiUsageException e) {
            log.info("{}", e.getMessage());
        }
        counts();
    }

    void deleting() {
        log.info("-- deleting");
        customers.deleteById(1);
        counts();
        log.info("{}", orders.deleteByCustomerNameIgnoreCase("BOB"));
        counts();
        customers.deleteAll();
        tags.deleteAll();
        countries.deleteAll();
        counts();
    }
}

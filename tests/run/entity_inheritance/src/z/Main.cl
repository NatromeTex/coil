entry z.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.Autowired;
import coil.boot.CoilApplication;
import coil.boot.PostConstruct;
import coil.data.JdbcTemplate;
import coil.data.PageRequest;
import coil.util.Date;
import coil.util.DateTime;
import coil.util.List;

@Logger
@Application
public class Main {
    @Autowired
    private JdbcTemplate jdbc;
    @Autowired private AnimalRepository animals;
    @Autowired private DogRepository dogs;
    @Autowired private KeeperRepository keepers;
    @Autowired private PaymentRepository payments;
    @Autowired private CardPaymentRepository cards;
    @Autowired private ReceiptRepository receipts;
    @Autowired private LineRepository lines;
    @Autowired private ShapeRepository shapes;
    @Autowired private CircleRepository circles;

    static void show(String what, List<Animal> found) {
        String s = "";
        for (Animal a : found) s = s + " " + a.getName() + ":" + a.sound();
        log.info(what + s);
    }

    void single() {
        Keeper k = new Keeper("Kim");
        List<Animal> all = new List<Animal>();
        all.add(new Dog("Rex", 5));
        all.add(new Puppy("Bit", "ball"));
        all.add(new Cat("Tom", 3));
        k.setAnimals(all);
        k = keepers.save(k);
        animals.save(new Cat("Alone", 9));

        show("all", animals.findAll());
        show("named o", animals.findByNameContainingOrderById("o"));
        show("Kim's", animals.findByKeeperName("Kim"));
        show("query", animals.named("Bit"));
        show("backwards", animals.backwards());
        log.info("dogs " + dogs.count() + " of " + animals.count() + ", young " + dogs.findByAgeLessThanOrderById(5).size());
        Animal a = animals.findById(k.getAnimals().get(1).getId()).get();
        if (a instanceof Puppy p) log.info(p.getName() + " has a " + p.getToy() + ", age " + p.getAge());
        log.info("a cat among dogs: " + dogs.existsById(k.getAnimals().get(2).getId()));
        show("page", animals.findAll(PageRequest.of(1, 2)).getContent());
        k = keepers.findById(k.getId()).get();
        show("loaded with keeper", k.getAnimals());
        Dog rex = dogs.findById(k.getAnimals().get(0).getId()).get();
        rex.setTrained(true);
        rex.setAge(6);
        animals.save(rex);
        log.info(dogs.findById(rex.getId()).get().getAge() + " " + dogs.findById(rex.getId()).get().getKeeper().getName());
        log.info("removed " + dogs.deleteByAge(0));
        keepers.deleteById(k.getId());
        show("left", animals.findAll());
        dogs.deleteAll();
        log.info("cats stay: " + animals.count());
    }

    void joined() {
        Keeper k = keepers.save(new Keeper("Ann"));
        Payment plain = new Payment();
        plain.setAmount(1.0);
        payments.save(plain);
        CardPayment card = new CardPayment();
        card.setAmount(20.0);
        card.setNumber("42");
        card.setOwner(k);
        card = cards.save(card);
        GiftCard gift = new GiftCard();
        gift.setAmount(30.0);
        gift.setNumber("77");
        gift.setGiver("Bo");
        Receipt r = new Receipt(gift);
        r.setLines(List.of(new Line("one"), new Line("two")));
        r = receipts.save(r);
        CashPayment cash = new CashPayment();
        cash.setAmount(5.0);
        payments.save(cash);

        String s = "";
        for (Payment p : payments.findByAmountGreaterThanOrderByAmountDesc(0.5)) s = s + " " + p.getAmount() + "=" + p.how() + ";";
        log.info("payments" + s);
        log.info("cards " + cards.count() + ", 77: " + cards.findByNumber("77").get(0).how() + ", Ann's: " +
                 cards.findByOwnerName("Ann").get(0).getOwner().getName());
        r = receipts.findByPaymentAmount(30.0).get(0);
        log.info(r.getPayment().how() + ", lines " + r.getLines().size());
        Payment far = lines.findAll().get(0).getReceipt().getPayment();
        log.info("a gift card, only its id: " + (far instanceof GiftCard) + " " + (far.getAmount() == null));
        gift.setId(r.getPayment().getId());
        gift.setGiver("Cy");
        gift.setAmount(31.0);
        payments.save(gift);
        log.info(payments.findById(gift.getId()).get().how() + " " + cards.findById(gift.getId()).get().getAmount());
        receipts.deleteAll();
        log.info("left " + payments.count() + ", cards " + cards.count());
        payments.deleteAll();
        log.info("left " + payments.count() + ", cards " + cards.count());
    }

    void perClass() {
        Circle c = new Circle();
        c.setLabel("round");
        c.setRadius(2.0);
        c.setDrawn(Date.of(2026, 3, 4));
        shapes.save(c);
        Square q = new Square();
        q.setLabel("round");
        q.setSide(3.0);
        q.setCut(DateTime.of(2026, 1, 2, 3, 4));
        shapes.save(q);
        Double total = 0.0;
        for (Shape s : shapes.findByLabelOrderByLabel("round")) total = total + s.area();
        log.info("area " + total + ", shapes " + shapes.count() + ", circles " + circles.count());
        Shape back = shapes.findById(q.getId()).get();
        if (back instanceof Square sq) log.info(sq.getSide() + " " + sq.getCut() + " " + sq.getDrawn());
        c.setRadius(1.0);
        circles.save(c);
        log.info(circles.findById(c.getId()).get().getDrawn() + " " + shapes.findById(c.getId()).get().area());
        shapes.deleteById(c.getId());
        log.info("shapes " + shapes.count());
    }

    @PostConstruct
    void run() {
        single();
        joined();
        perClass();
        try {
            animals.save(new Wolf());
        } catch (InvalidDataAccessApiUsageException e) {
            log.info(e.getMessage());
        }
        // run.sh also runs this on PostgreSQL and MySQL
        for (String table : List.of("line", "receipt", "gift_card", "cards", "cash_payment", "payment", "animal", "keeper", "circle", "square")) jdbc.execute("drop table " + table);
    }

    static void main() {
        CoilApplication.run(Main.class);
    }
}

entry shop.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.Autowired;
import coil.boot.CoilApplication;
import coil.boot.PostConstruct;
import coil.data.Page;
import coil.data.CrudRepository;
import coil.data.PageRequest;
import coil.data.Pageable;
import coil.data.Sort;
import coil.util.Date;
import coil.util.DateTime;
import coil.util.Instant;
import coil.util.List;
import coil.util.Set;
import coil.util.UUID;
import shop.data.Country;
import shop.data.CountryRepository;
import shop.data.Customer;
import shop.data.CustomerRepository;

@Logger
@Application
public class Main {
    @Autowired
    private CustomerRepository customers;
    @Autowired
    private CountryRepository countries;
    @Autowired
    private Bank bank;

    static void main() { CoilApplication.run(Main.class).close(); }

    @PostConstruct
    void run() {
        crud();
        derived();
        pages();
        queries();
        assignedIds();
        transactions();
        failures();
        fake(new FakeCountries());
        customers.drop(); // run.sh also runs this on PostgreSQL and MySQL
        countries.drop();
    }

    void fake(CrudRepository<Country, String> repository) {
        log.info("-- a class of our own");
        repository.saveAll(List.of(new Country("DE", "Germany"), new Country("FR", "France")));
        repository.delete(new Country("DE", ""));
        log.info("{} {} {}", repository.count(), repository.findById("FR"), repository.existsById("DE"));
        repository.deleteAll();
        log.info("{}", repository.findAll());
    }

    void crud() {
        log.info("-- crud");
        Customer ann = new Customer("ann@x.org", "Ann", 30);
        ann.setBalance(12.5);
        ann.setGrade('ä');
        ann.setBirthday(Date.of(1994, 2, 28));
        ann.setLastSeen(DateTime.of(2026, 12, 13, 10, 11, 12));
        ann.setJoined(Instant.parse("2020-01-02T03:04:05.678Z"));
        ann.setToken(UUID.fromString("123e4567-e89b-12d3-a456-426614174000"));
        ann.setScore(1.5);
        Customer saved = customers.save(ann);
        log.info("passed {}, returned {}", ann.getId(), saved.getId());
        Customer back = customers.findById(1).get();
        log.info("{} {} {} {} {}", back, back.getBalance(), back.isActive(), back.getGrade(), back.getBirthday());
        log.info("{} {} {} {}", back.getLastSeen(), back.getJoined(), back.getToken(), back.getScore());

        List<Customer> more = customers.saveAll(List.of(new Customer("bob@x.org", "Bob", 25),
            new Customer("cy@y.org", "Cy_100%", 41), new Customer("dan@y.org", "dan", 41)));
        log.info("saved {}", more);
        log.info("nulls {} {} {}", more.get(0).getBalance(), more.get(0).getBirthday(), more.get(0).getToken());

        saved.setAge(31);
        customers.save(saved);
        log.info("updated {}, count {}", customers.findById(1), customers.count());
        log.info("exists {} {}", customers.existsById(1), customers.existsById(99));
        log.info("by ids {}", customers.findAllById(List.of(2, 4, 99)));
        log.info("sorted {}", customers.findAll(Sort.by("age").descending().and(Sort.by("name"))));
        log.info("missing {}", customers.findById(99).isPresent());
        try {
            customers.require(99);
        } catch (IllegalArgumentException e) {
            log.info("require: {}", e.getMessage());
        }
    }

    void derived() {
        List<Int> none = List.of();
        log.info("-- derived");
        log.info("{}", customers.findByEmail("bob@x.org").map(c -> c.getName()).orElse("nobody"));
        log.info("{}", customers.findByEmail("no@x.org").map(c -> c.getName()).orElse("nobody"));
        log.info("{} {}", customers.findByNameIgnoreCase("ANN"), customers.findByNameIgnoreCase("zed"));
        log.info("{}", customers.findByAgeGreaterThanEqualOrderByNameDesc(31));
        log.info("{}", customers.findByAgeBetweenAndActiveTrue(26, 40));
        log.info("{} {}", customers.findByNameContaining("_1"), customers.findByNameContaining("0%"));
        log.info("{}", customers.findByNameContaining("da"));
        log.info("{}", customers.findByNameStartingWithOrEmailEndsWithOrderById("A", "@y.org"));
        log.info("{}", customers.findByNameLikeOrderById("%n"));
        log.info("{} {}", customers.findByAgeInOrderById(List.of(25, 31)),
            customers.findByAgeInOrderById(none));
        log.info("{}", customers.findByNameNotInOrderById(Set.of("Ann", "Bob")));
        log.info("{}", customers.findByBirthday(Date.of(1994, 2, 28)));
        log.info("{}", customers.findByBirthday(null).size());
        log.info("{}", customers.findByLastSeenAfter(DateTime.of(2026, 12, 13, 10, 11, 11)));
        log.info("{}", customers.findByTokenIsNotNull());
        log.info("{}", customers.findByActive(true, Sort.by("name")));
        log.info("{} {}", customers.findFirst2ByOrderByAgeDesc().size(), customers.findTopByOrderByAge());
        log.info("{} {}", customers.countByAgeLessThan(41), customers.existsByEmail("cy@y.org"));
    }

    void pages() {
        log.info("-- pages");
        Page<Customer> page = customers.findAll(PageRequest.of(0, 3, Sort.by("id")));
        log.info("{}: {} of {}, next {}", page, page.getNumberOfElements(), page.getTotalElements(), page.hasNext());
        page = customers.findAll(page.nextPageable());
        log.info("{}: {} last {}", page, page.getContent(), page.isLast());
        log.info("{}", customers.findByActiveTrueOrderById(PageRequest.of(1, 2)).map(c -> c.getId()).getContent());
        log.info("{}", customers.findAll(PageRequest.of(7, 3)).getTotalPages());
        log.info("{}", customers.findAll(Pageable.unpaged()).getTotalElements());
    }

    void queries() {
        List<Int> none = List.of();
        log.info("-- queries");
        log.info("{} {}", customers.olderThan(30), customers.averageAge());
        log.info("{} {}", customers.names(List.of(3, 1)), customers.names(none));
        log.info("{} {}", customers.lastSeen("ann@x.org"), customers.lastSeen("bob@x.org"));
        log.info("changed {}, active {}", customers.setActive(40, false), customers.findByActive(true, Sort.unsorted()));
        log.info("deleted {}", customers.deleteByAgeGreaterThan(40));
        customers.removeByEmail("bob@x.org");
        customers.deleteById(99);
        log.info("left {}", customers.findAll());
        customers.delete(customers.findAll().get(0));
        log.info("left {}", customers.count());
    }

    void assignedIds() {
        log.info("-- assigned ids");
        countries.save(new Country("DE", "Germany"));
        countries.save(new Country("DE", "Deutschland"));
        countries.saveAll(List.of(new Country("FR", "France"), new Country("IT", "Italy")));
        log.info("{} {}", countries.findAll(), countries.findByNameOrderByName("Italy"));
        countries.deleteAllById(List.of("IT", "XX"));
        countries.deleteAll(List.of(new Country("FR", "")));
        log.info("{}", countries.findAll());
        countries.deleteAll();
    }

    void transactions() {
        log.info("-- transactions");
        try {
            bank.addThenFail("A");
        } catch (IllegalStateException e) {
            log.info("{}: kept {}", e.getMessage(), bank.has("A"));
        }
        try {
            bank.addThenChecked("B");
        } catch (OutOfStock e) {
            log.info("{}: kept {}", e.getMessage(), bank.has("B"));
        }
        log.info("count {}", bank.addAndCount("C"));
        try {
            bank.nested();
        } catch (UnexpectedRollbackException e) {
            log.info("{}: kept {} {}", e.getMessage(), bank.has("N1"), bank.has("N2"));
        }
        try {
            countries.saveAll(List.of(new Country("D", "x"), new Country(null, "x")));
        } catch (InvalidDataAccessApiUsageException e) {
            log.info("{}: kept {}", e.getMessage(), bank.has("D"));
        }
    }

    void failures() {
        log.info("-- failures");
        customers.save(new Customer("a@x.org", "A", 1));
        customers.save(new Customer("b@x.org", "B", 1));
        try {
            customers.save(new Customer("a@x.org", "C", 1));
        } catch (DataIntegrityViolationException e) {
            log.info("{}", e.getMessage());
        }
        try {
            customers.findByAge(1);
        } catch (DataAccessException e) {
            log.info("{}", e);
        }
        try {
            customers.findAll(Sort.by("nope"));
        } catch (PropertyReferenceException e) {
            log.info("{}", e.getMessage());
        }
        try {
            customers.findById(null);
        } catch (InvalidDataAccessApiUsageException e) {
            log.info("{}", e.getMessage());
        }
        try {
            customers.findByAgeBetweenAndActiveTrue(1, null);
        } catch (InvalidDataAccessApiUsageException e) {
            log.info("{}", e.getMessage());
        }
        Customer gone = customers.findByNameIgnoreCase("a");
        customers.delete(gone);
        try {
            customers.save(gone);
        } catch (ObjectOptimisticLockingFailureException e) {
            log.info("{}", e.getMessage());
        }
    }
}

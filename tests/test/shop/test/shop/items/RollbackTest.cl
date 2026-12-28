module shop.items;

import coil.boot.Autowired;
import coil.data.Transactional;
import coil.test.ActiveProfiles;
import coil.test.Assertions;
import coil.test.BeforeEach;
import coil.test.CoilBootTest;
import coil.test.RestTestClient;
import coil.test.Test;

@CoilBootTest
@ActiveProfiles("test")
@Transactional
class RollbackTest {
    private final ItemRepository items;

    RollbackTest(ItemRepository items) { this.items = items; }

    @BeforeEach
    void one() { items.save(new Item("one", 1.0)); }

    @Test
    void two() {
        items.save(new Item("two", 2.0));
        Assertions.assertEquals(2, items.count());
    }

    @Test
    void onlyOne() { Assertions.assertEquals(1, items.count()); }

    @Test
    void failing() {
        Assertions.assertThrows(Exception.class, () -> items.save(null));
        Assertions.assertEquals(1, items.count());
    }
}

@CoilBootTest
@ActiveProfiles("test")
class UnchangedTest {
    @Autowired
    private RestTestClient client;
    @Autowired
    private ItemRepository items;

    @Test
    void lenientJson() {
        Assertions.assertEquals(0, items.count());
        items.save(new Item("one", 1.0));
        items.save(new Item("two", 2.0));
        String swapped = "[{\"name\": \"two\"}, {\"name\": \"one\"}]";
        client.get().uri("/items").exchange().expectBody().json(swapped);
        Assertions.assertThrows(AssertionError.class,
            () -> client.get().uri("/items").exchange().expectBody().json(swapped, true));
        items.deleteAll();
    }
}

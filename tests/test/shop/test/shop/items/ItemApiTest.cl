module shop.items;

import coil.boot.Autowired;
import coil.boot.Value;
import coil.data.Transactional;
import coil.test.ActiveProfiles;
import coil.test.Assertions;
import coil.test.CoilBootTest;
import coil.test.RestTestClient;
import coil.test.Test;

@CoilBootTest
@ActiveProfiles("test")
class ItemApiTest {
    @Autowired
    private RestTestClient client;
    @Autowired
    private ItemRepository items;
    @Autowired
    private ItemService service;
    @Value("${shop.greeting}")
    private String greeting;

    @Test
    void settings() { Assertions.assertEquals("hello, test", greeting); }

    @Test
    void addsAndFinds() {
        Item added = client.post().uri("/items").body(new Item("cup", 3.0)).exchange()
            .expectStatus().isCreated()
            .expectHeader().contentType("application/json")
            .expectBody(Item.class).returnResult().getResponseBody();
        client.get().uri("/items/{id}", added.getId()).exchange()
            .expectStatus().isOk()
            .expectBody()
            .jsonPath("$.name").isEqualTo("cup")
            .jsonPath("$.price").isEqualTo(3)
            .jsonPath("$.missing").doesNotExist()
            .json("{\"name\": \"cup\"}");
        client.get().uri("/items").exchange().expectBodyList(Item.class).isEqualTo(service.all());
        client.get().uri("/items").exchange().expectBody().jsonPath("$[0].id").isEqualTo(added.getId())
            .jsonPath("$").hasSize(1);
        client.get().uri("/items/99").exchange().expectStatus().isNotFound().expectBody().isEmpty();
        items.deleteAll();
    }

    @Test
    @Transactional
    void rolledBack() {
        service.add("gone", 1.0);
        Assertions.assertEquals(1, items.count());
    }

    @Test
    void nothingLeft() { Assertions.assertEquals(0, items.count()); }

    @Test
    void realRates() {
        Item pen = items.save(new Item("pen", 4.0));
        Assertions.assertEquals(2.0, service.priceIn(pen.getId(), "EUR"));
        NoSuchCurrency e = Assertions.assertThrows(NoSuchCurrency.class, () -> service.priceIn(pen.getId(), "XXX"));
        Assertions.assertEquals("no rate for XXX", e.getMessage());
        items.deleteAll();
    }
}

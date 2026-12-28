module shop.items;

import coil.boot.Autowired;
import coil.test.CoilBootTest;
import coil.test.MockBean;
import coil.test.Mockito;
import coil.test.RestTestClient;
import coil.test.Test;
import coil.util.Optional;

@CoilBootTest(properties = {"shop.greeting=hi", "logging.level.shop=INFO"})
class MockBeanTest {
    @Autowired
    private RestTestClient client;
    @MockBean
    private ItemRepository items;
    @MockBean
    private Mailer mailer;
    @MockBean
    private Rates rates;

    @Test
    void servedByTheMock() {
        Mockito.when(items.findById(4)).thenReturn(Optional.of(new Item("mocked", 1.5)));
        client.get().uri("/items/4").exchange().expectStatus().isOk().expectBody().jsonPath("$.name").isEqualTo("mocked");
        Mockito.verify(items).findById(4);
    }

    @Test
    void resetBetweenTests() {
        client.get().uri("/items/4").exchange().expectStatus().isNotFound();
        client.post().uri("/items").body(new Item("a", 1.0)).exchange().expectStatus().isCreated();
        Mockito.verify(mailer).send("shop@x.org", "hi: a");
    }
}

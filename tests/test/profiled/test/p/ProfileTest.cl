module p;

import coil.boot.Autowired;
import coil.test.ActiveProfiles;
import coil.test.Assertions;
import coil.test.CoilBootTest;
import coil.test.MockBean;
import coil.test.Mockito;
import coil.test.RestTestClient;
import coil.test.Test;

@CoilBootTest
class DefaultTest {
    @Autowired
    private RestTestClient client;

    @Test
    void name() { client.get().uri("/name").exchange().expectBody(String.class).isEqualTo("hello base [1, 2]"); }

    @Test
    void noBetaController() { client.get().uri("/beta").exchange().expectStatus().isNotFound(); }

    @Test
    void noAdvice() { client.get().uri("/fail").exchange().expectStatus().is5xxServerError(); }
}

@CoilBootTest(properties = "app.sizes=3,4,5")
@ActiveProfiles("beta")
class BetaTest {
    @Autowired
    private RestTestClient client;

    @Test
    void name() { client.get().uri("/name").exchange().expectBody(String.class).isEqualTo("hey beta [3, 4, 5]"); }

    @Test
    void controller() { client.get().uri("/beta").exchange().expectStatus().isOk(); }

    @Test
    void advice() {
        client.get().uri("/fail").exchange().expectStatus().isEqualTo(409).expectBody(String.class).isEqualTo("advised: failed");
    }

    @Test
    void scheduled() {
        for (Int i = 0; i < 100000; i++) {
            if (client.get().uri("/ticks").exchange().expectBody(Boolean.class).returnResult().getResponseBody()) return;
        }
        Assertions.fail("no tick");
    }
}

@CoilBootTest
@ActiveProfiles({"beta", "quiet"})
class QuietTest {
    @Autowired
    private RestTestClient client;
    @MockBean
    private Greeting greeting;

    @Test
    void noAdvice() { client.get().uri("/fail").exchange().expectStatus().is5xxServerError(); }

    @Test
    void mockOfAnyProfile() {
        Mockito.when(greeting.text()).thenReturn("mocked");
        client.get().uri("/name").exchange().expectBody(String.class).isEqualTo("mocked beta [1, 2]");
    }
}

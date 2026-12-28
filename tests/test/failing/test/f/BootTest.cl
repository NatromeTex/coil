module f;

import coil.boot.Autowired;
import coil.boot.Environment;
import coil.test.ActiveProfiles;
import coil.test.Assertions;
import coil.test.CoilBootTest;
import coil.test.MockBean;
import coil.test.Mockito;
import coil.test.Test;
import coil.util.List;

@CoilBootTest
class NoContextTest {
    @Test
    void a() {}

    @Test
    void b() {}
}

@CoilBootTest(properties = "must.be.set=yes")
class MemoryTest {
    @Autowired
    private Store store;

    @Test
    void real() { Assertions.assertEquals("memory", store.get("k", null)); }
}

@CoilBootTest(value = "must.be.set=yes", args = {"--some.arg=1"}, classes = Main.class)
@ActiveProfiles({"disk", "other"})
class DiskTest {
    @MockBean
    private Store store;
    private final Store sameStore;

    DiskTest(Store store) { sameStore = store; }

    @Test
    void mocked() {
        Assertions.assertNull(sameStore.get("k", null));
        Mockito.when(store.get("k", List.of(1))).thenReturn("mocked");
        Assertions.assertEquals("mocked", sameStore.get("k", List.of(1)));
        Mockito.verify(store).get("k", null);
    }
}

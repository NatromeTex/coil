module t;

import coil.boot.Autowired;
import coil.boot.Component;
import coil.test.ActiveProfiles;
import coil.test.Assertions;
import coil.test.BeforeAll;
import coil.test.BeforeEach;
import coil.test.CoilBootTest;
import coil.test.Disabled;
import coil.test.DisplayName;
import coil.test.MockBean;
import coil.test.Mockito;
import coil.test.RestTestClient;
import coil.test.Test;
import coil.util.List;

class BadTest {
    @MockBean
    private Real real;

    BadTest(Int x) {}

    @Test
    static void isStatic() {}

    @BeforeAll
    void notStatic() {}

    @Test
    private void hidden() {}

    @Test
    void parameter(Int a) {}

    @Test
    Int result() { return 1; }

    @Test
    @BeforeEach
    void both() {}

    @Test("name")
    void argument() {}

    @DisplayName("helper")
    void notATest() {}

    @Test
    @DisplayName
    void noName() {}

    @Test
    void mocks() {
        Mockito.mock(String.class);
        Mockito.mock(List.class);
        Mockito.mock(Pair.class);
        Mockito.mock(Color.class);
        Mockito.mock(Box.class);
        Mockito.mock(Main.class);
        Mockito.when(1).thenReturn("x");
    }
}

@ActiveProfiles("a")
class PlainTest {
    @Test
    void a() {}
}

@CoilBootTest(properties = {"a", "b=c"}, classes = Real.class)
class ArgumentsTest {
    @Test
    void a() {}
}

@CoilBootTest(web = "x")
class NameTest {
    @Test
    void a() {}
}

@Component
@CoilBootTest
class ComponentTest {
    @Test
    void a() {}
}

@CoilBootTest
class BeansTest {
    @Autowired
    private Missing missing;
    @MockBean
    private Missing other;
    @MockBean
    private RestTestClient client;
    @MockBean
    private Real real;

    @Test
    void a() {}
}

@CoilBootTest
class EmptyTest {}

interface Missing {}

@Test
class OnClassTest {}

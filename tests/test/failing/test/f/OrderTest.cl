module f;

import coil.test.AfterEach;
import coil.test.BeforeEach;
import coil.test.Disabled;
import coil.test.Test;

class OrderTest extends BaseTest {
    @BeforeEach
    void second() { step("second"); }

    @AfterEach
    void cleanup() { step("cleanup"); }

    @Test
    void x() { step("x"); }

    @Test
    @Disabled("not today")
    void off() { step("off"); }

    @Test
    @Disabled
    void offToo() { step("off"); }

    @Test
    void inherited() { step("inherited"); }
}

@Disabled("the whole class")
class OffTest {
    @Test
    void a() {}
}

module f;

import coil.test.AfterAll;
import coil.test.AfterEach;
import coil.test.BeforeAll;
import coil.test.BeforeEach;
import coil.test.Test;
import coil.util.List;

abstract class BaseTest {
    static List<String> steps = List.of("start");

    @BeforeAll
    static void open() { steps = List.of("open"); }

    @BeforeEach
    void first() { steps.add("first"); }

    @AfterEach
    void last() { steps.add("last"); }

    @AfterAll
    static void close() throws Exception {
        String all = String.join(",", steps);
        if (!all.equals("open,first,second,x,cleanup,last,first,second,inherited,cleanup,last")) throw new Exception(all);
    }

    void step(String s) { steps.add(s); }
}

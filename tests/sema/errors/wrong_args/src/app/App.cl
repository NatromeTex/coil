entry app.App;

import coil.Logger;

@Logger
public class App {
    static Int add(Int a, Int b) {
        return a + b;
    }

    void main() {
        add(1);
        add(1, 2, 3);
        add("1", 2.5);
        log.info("a", "b");
        log.trace("x");
        Double d = add(1, 2);
    }
}

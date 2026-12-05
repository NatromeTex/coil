entry p.Panic;

import coil.Logger;

@Logger
public class Panic {

    static Int divide(Int a, Int b) {
        return a / b;
    }

    void main() {
        log.info("before");
        log.info("result: " + divide(1, 0));
        log.info("not reached");
    }
}

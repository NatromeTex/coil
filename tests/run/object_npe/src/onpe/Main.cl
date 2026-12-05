entry onpe.Main;

import coil.Logger;

class Box {
    Int value = 7;

    Int get() {
        return value;
    }
}

@Logger
public class Main {
    static void main() {
        Box box = new Box();
        log.info("box: {}", box.get());
        box = null;
        log.info("field: {}", box == null);
        log.info("not reached {}", box.get());
    }
}

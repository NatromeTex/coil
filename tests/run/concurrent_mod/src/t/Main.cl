entry t.Main;

import coil.Logger;
import coil.util.List;

@Logger
public class Main {
    static void main() {
        List<Int> xs = List.of(1, 2, 3);
        for (Int x : xs) {
            log.info("visit {}", x);
            if (x == 2) xs.add(4);
        }
        log.info("not reached");
    }
}

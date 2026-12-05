entry t.Main;

import coil.Logger;
import coil.util.List;

@Logger
public class Main {
    static void main() {
        List<String> xs = List.of("a", "b");
        log.info("get(1) = {}", xs.get(1));
        log.info("not reached {}", xs.get(2));
    }
}
